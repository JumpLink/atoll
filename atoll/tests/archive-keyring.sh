#!/bin/sh
# atoll-archive-keyring: the key in the package is the archive's (its fingerprint, pinned here), it can sign, and
# the apt source names exactly that keyring file.
#
# archive-keyring.sh [DIR|PKG.deb]  the files in DIR (archive/ next to tests/ by default), or as the .deb installs
#                                   them (unpacked with ar and tar, no dpkg needed)
# archive-keyring.sh --online [...] also: apt, on a root of its own, fetches and verifies the published archive
#                                   with this keyring and this source
set -eu

FPR=C4AB74CB3D5F2A7DBA7D114070F77380A110F811
KEYRING=/usr/share/keyrings/atoll-archive-keyring.gpg

here=$(cd "$(dirname "$0")" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

online=0
[ "${1:-}" = --online ] && { online=1; shift; }
src=${1:-$here/../archive}

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT

case $src in
*.deb)
	src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
	mkdir "$t/root"
	(cd "$t/root" && m=$(ar t "$src" | grep '^data\.tar') && case $m in
		*.xz) ar p "$src" "$m" | tar -xJ ;;
		*.zst) ar p "$src" "$m" | zstd -dc | tar -x ;;
		*) ar p "$src" "$m" | tar -x ;;
		esac)
	key=$t/root$KEYRING
	sources=$t/root/etc/apt/sources.list.d/atoll.sources
	;;
*)
	key=$src/atoll-archive-keyring.gpg
	sources=$src/atoll.sources
	;;
esac

echo "atoll-archive-keyring ($src)"
[ -f "$key" ] && ok "the keyring is there" || fail "no keyring at $key"
[ -f "$sources" ] && ok "the apt source is there" || fail "no apt source at $sources"

export GNUPGHOME="$t/gnupg"
mkdir -m 700 "$GNUPGHOME"
keys=$(gpg --batch --with-colons --show-keys "$key" 2>/dev/null || true)
[ "$(printf '%s\n' "$keys" | grep -c '^pub:')" = 1 ] && ok "one key" || fail "not exactly one key in the keyring"
printf '%s\n' "$keys" | awk -F: '/^fpr:/ { print $10; exit }' | grep -qx "$FPR" &&
	ok "the archive's key, $FPR" || fail "the key is not $FPR"
printf '%s\n' "$keys" | awk -F: '/^pub:/ { print $12 }' | grep -q '[sS]' && ok "it can sign" || fail "the key cannot sign"
# armored keys are not read by apt from Signed-By with a .gpg name
head -c 5 "$key" | grep -q -- '-----' && fail "the keyring is armored, apt wants it binary" || ok "binary, as apt reads it"

field() { sed -n "s/^$1: *//p" "$sources"; }
[ "$(field Signed-By)" = "$KEYRING" ] && ok "Signed-By is $KEYRING" || fail "Signed-By is '$(field Signed-By)'"
[ "$(field Types)" = deb ] && ok "Types: deb" || fail "Types is '$(field Types)'"
case $(field URIs) in https://*) ok "the archive over https" ;; *) fail "URIs is '$(field URIs)'" ;; esac

if [ $online = 1 ]; then
	a=$t/apt
	mkdir -p "$a/etc/apt/sources.list.d" "$a/var/lib/apt/lists/partial" "$a/var/cache/apt/archives/partial"
	: > "$a/var/lib/dpkg-status"
	sed "s|^Signed-By: .*|Signed-By: $key|" "$sources" > "$a/etc/apt/sources.list.d/atoll.sources"
	if apt-get -q -o Dir="$a" -o Dir::State::status="$a/var/lib/dpkg-status" -o Dir::Etc::sourcelist=/dev/null \
		-o Dir::Etc::sourceparts="$a/etc/apt/sources.list.d" -o Debug::NoLocking=1 -o APT::Sandbox::User=root update > "$t/apt.log" 2>&1 &&
		! grep -qE '^(W|E):' "$t/apt.log"; then
		ok "apt fetches and verifies the published archive"
		apt-cache -o Dir="$a" -o Dir::State::status="$a/var/lib/dpkg-status" -o Dir::Etc::sourcelist=/dev/null \
			-o Dir::Etc::sourceparts="$a/etc/apt/sources.list.d" policy atoll-archive-keyring | grep -q 'jumplink.github.io' &&
			ok "the archive has atoll-archive-keyring" || fail "the archive has no atoll-archive-keyring"
	else
		fail "apt update on the archive:"
		cat "$t/apt.log"
	fi
fi

[ $FAILS = 0 ] || { echo "$FAILS failed"; exit 1; }
echo "all passed"
