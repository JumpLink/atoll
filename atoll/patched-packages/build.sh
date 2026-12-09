#!/bin/sh
# build.sh SOURCE [OUTDIR]: builds the patched package sets.list names for SOURCE, in a Debian sid container or chroot
# with build-essential, devscripts, equivs, curl and jq installed (the workflow's job does). OUTDIR (./out by default) gets the
# binary packages, and the patched source package (.dsc, .orig, .debian.tar.*), which the GPL and LGPL ask for.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tree=$(cd "$here/../.." && pwd)
src=${1:?usage: build.sh SOURCE [OUTDIR]}
mkdir -p "${2:-out}"
out=$(cd "${2:-out}" && pwd)

set -- $(awk -v s="$src" '$1 == s' "$here/sets.list")
[ $# = 5 ] || { echo "build.sh: $src is not in sets.list (or twice)" >&2; exit 1; }
dver=$2 bver=$3 pdir=$tree/patches/$4 dsc_sha=$5
[ -f "$pdir/series" ] || { echo "build.sh: no $pdir/series" >&2; exit 1; }

case $src in
lib?*) pre=$(echo "$src" | cut -c1-4) ;;
*) pre=$(echo "$src" | cut -c1-1) ;;
esac
base=${DEBIAN_MIRROR:-http://deb.debian.org/debian}/pool/main/$pre/$src
dsc=${src}_$dver.dsc

work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"

# get NAME: from Debian's mirror, or, once sid has moved past DEBIAN-VERSION and the mirror no longer has it, from
# snapshot.debian.org by the file's SHA-1 there. Either way the SHA-256 checks below decide.
snap=${DEBIAN_SNAPSHOT:-https://snapshot.debian.org}
get() {
	curl -fsSLO "$base/$1" 2> /dev/null && return
	[ -s snap.json ] || curl -fsSL "$snap/mr/package/$src/$dver/srcfiles?fileinfo=1" > snap.json
	h=$(jq -r --arg n "$1" '.fileinfo | to_entries[] | select(any(.value[]; .name == $n)) | .key' snap.json | head -n 1)
	[ -n "$h" ] || { echo "build.sh: $1 is neither on $base nor on $snap" >&2; return 1; }
	echo "build.sh: $1 from $snap" >&2
	curl -fsSL -o "$1" "$snap/file/$h"
}
get "$dsc"
echo "$dsc_sha  $dsc" | sha256sum -c -
awk '/^Checksums-Sha256:/ { f = 1; next } /^[^ ]/ { f = 0 } f { print $1 "  " $3 }' "$dsc" > sums
[ -s sums ] || { echo "build.sh: no Checksums-Sha256 in $dsc" >&2; exit 1; }
while read -r _ name; do get "$name"; done < sums
sha256sum -c sums

dpkg-source --no-check -x --skip-patches "$dsc" tree > /dev/null
cd tree
mkdir -p debian/patches
# Debian's own series may lack a final newline, and modemmanager has none at all
[ ! -s debian/patches/series ] || [ -z "$(tail -c1 debian/patches/series)" ] || echo >> debian/patches/series
cp "$pdir"/*.patch debian/patches/
cat "$pdir/series" >> debian/patches/series
DEBEMAIL='Pascal Garber <pascal@artandcode.studio>' DEBFULLNAME='Pascal Garber' \
	dch -v "$bver" -D unstable "Atoll: Debian's $dver with patches/$4 of the source tree" > /dev/null 2>&1
mk-build-deps -i -r -t 'apt-get -y -qq --no-install-recommends' debian/control > "$work/deps.log" 2>&1 ||
	{ tail -30 "$work/deps.log"; exit 1; }

# source and binaries: the patched source package is what the licences ask to be published
DEB_BUILD_OPTIONS="nocheck parallel=$(nproc)" DEB_BUILD_PROFILES=nocheck dpkg-buildpackage -us -uc > "$work/build.log" 2>&1 ||
	{ tail -40 "$work/build.log"; exit 1; }
cd ..
cp ./*.deb ./*.dsc ./*.orig.tar.* ./*.debian.tar.* "$out/" 2> /dev/null || true
rm -f "$out"/*-dbgsym_*.deb "$out"/*-dbgsym_*.ddeb
for f in "${src}_$bver.dsc" "${src}_$bver.debian.tar.xz"; do
	[ -f "$out/$f" ] || { echo "build.sh: $f is missing from the build" >&2; exit 1; }
done
ls "$out"
