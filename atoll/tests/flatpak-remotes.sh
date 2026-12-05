#!/bin/sh
# atoll-flatpak-defaults: Flathub and FlatPark reach a system Flatpak installation the way flatpak itself adds them,
# from /usr/share/flatpak/remotes.d, and a remote the user deletes stays deleted.
#
# flatpak applies a .flatpakrepo in remotes.d to the default system installation once, names the remote after the
# file, and records it in the repo's core.xa.applied-remotes, so it does not come back after a remote-delete. The
# checks run the real flatpak on an installation of their own: FLATPAK_DATA_DIR, FLATPAK_CONFIG_DIR and
# FLATPAK_SYSTEM_DIR point it into a temporary directory, and `unshare -r` makes the caller uid 0 there, so flatpak
# writes the installation itself instead of asking its system helper (which would act on /var/lib/flatpak). Run as
# root (a CI container, where unshare may be refused) it needs no unshare.
#
# flatpak-remotes.sh --check-files DIR  only the files in DIR: each a [Flatpak Repo] with Url, Title and GPGKey
#                                       (the package build's test: no flatpak, no network)
# flatpak-remotes.sh [DIR|PKG.deb]      the files, then flatpak on them; DIR is flatpak/ next to tests/ by default,
#                                       a .deb is unpacked first (ar and tar, no dpkg needed), and its postinst
#                                       must add the remotes by itself
# flatpak-remotes.sh --online [...]     also: each remote's file still matches what the remote publishes, and each
#                                       remote lists an aarch64 app
set -eu

here=$(cd "$(dirname "$0")" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

online=0
files_only=0
case "${1:-}" in
--online) online=1; shift ;;
--check-files) files_only=1; shift ;;
esac
src=${1:-$here/../flatpak}

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT

unpack() { # member of the .deb, into the current directory
	m=$(ar t "$src" | grep "^$1\.tar")
	case $m in
	*.xz) ar p "$src" "$m" | tar -xJ ;;
	*.zst) ar p "$src" "$m" | zstd -dc | tar -x ;;
	*) ar p "$src" "$m" | tar -x ;;
	esac
}
postinst=
case "$src" in
*.deb)
	src=$(cd "$(dirname "$src")" && pwd)/$(basename "$src")
	mkdir "$t/deb" "$t/control"
	(cd "$t/deb" && unpack data)
	(cd "$t/control" && unpack control)
	dir=$t/deb/usr/share/flatpak/remotes.d
	postinst=$t/control/postinst
	;;
*) dir=$src ;;
esac

REMOTES="flathub flatpark"

echo "the .flatpakrepo files ($dir):"
for r in $REMOTES; do
	f=$dir/$r.flatpakrepo
	if [ ! -f "$f" ]; then
		fail "$r.flatpakrepo missing"
		continue
	fi
	[ "$(head -n 1 "$f")" = "[Flatpak Repo]" ] && ok "$r: [Flatpak Repo]" || fail "$r: first line is not [Flatpak Repo]"
	for key in Url Title GPGKey; do
		grep -q "^$key=." "$f" && ok "$r: $key" || fail "$r: no $key"
	done
	grep -q '^Url=https://' "$f" && ok "$r: Url is https" || fail "$r: Url is not https"
done
n=$(find "$dir" -name '*.flatpakrepo' | wc -l)
[ "$n" -eq 2 ] && ok "two remotes, no other" || fail "$n .flatpakrepo files, expected 2"

if [ $files_only -eq 1 ]; then
	[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
	exit $FAILS
fi

command -v flatpak >/dev/null || { echo "flatpak is not installed"; exit 1; }
mkdir -p "$t/data/remotes.d" "$t/etc" "$t/sys"
cp "$dir"/*.flatpakrepo "$t/data/remotes.d/"
asroot() {
	if [ "$(id -u)" -eq 0 ]; then
		FLATPAK_DATA_DIR=$t/data FLATPAK_CONFIG_DIR=$t/etc FLATPAK_SYSTEM_DIR=$t/sys "$@"
	else
		FLATPAK_DATA_DIR=$t/data FLATPAK_CONFIG_DIR=$t/etc FLATPAK_SYSTEM_DIR=$t/sys unshare -r "$@"
	fi
}
fp() { asroot flatpak --system "$@"; }
remotes() { fp remotes --columns=name | sort | tr '\n' ' '; }

echo "flatpak $(flatpak --version | cut -d' ' -f2) on a new system installation:"
if [ -n "$postinst" ]; then
	# as on the 6T: the installation was made before the package's files were there, and nothing opens it as root
	mv "$t/data/remotes.d" "$t/data/remotes.d.later"
	fp remotes >/dev/null
	mv "$t/data/remotes.d.later" "$t/data/remotes.d"
	grep -q '^xa.applied-remotes=' "$t/sys/repo/config" && fail "the installation had remotes before the postinst" ||
		ok "flatpak's installation exists, no remote yet"
	[ -f "$postinst" ] &&
		asroot sh "$postinst" configure ''
	grep -qx 'xa.applied-remotes=flatpark;flathub;\|xa.applied-remotes=flathub;flatpark;' "$t/sys/repo/config" &&
		ok "the postinst added both remotes" || fail "the postinst did not add the remotes"
fi
got=$(remotes)
[ "$got" = "flathub flatpark " ] && ok "remotes: $got" || fail "remotes: '$got', expected 'flathub flatpark '"
for r in $REMOTES; do
	url=$(grep '^Url=' "$dir/$r.flatpakrepo" | cut -d= -f2-)
	fp remotes --columns=name,url | grep -qx "$r	$url" && ok "$r: $url" || fail "$r: not at $url"
	opts=$(fp remotes --columns=name,options | grep "^$r	" | cut -f2)
	case ",$opts," in
	*,no-gpg-verify,*) fail "$r: signatures are not checked" ;;
	*) ok "$r: signatures are checked" ;;
	esac
done
grep -q '^xa.applied-remotes=' "$t/sys/repo/config" && ok "applied-remotes recorded" || fail "no xa.applied-remotes"

echo "the user deletes FlatPark:"
fp remote-delete flatpark
got=$(remotes)
[ "$got" = "flathub " ] && ok "remotes: $got" || fail "remotes: '$got'"
echo "flatpak runs again (as after an upgrade of the package):"
got=$(remotes)
[ "$got" = "flathub " ] && ok "FlatPark stays deleted" || fail "remotes: '$got', FlatPark came back"

if [ $online -eq 1 ]; then
	echo "online:"
	for r in $REMOTES; do
		case $r in
		flathub) pub=https://dl.flathub.org/repo/flathub.flatpakrepo ;;
		flatpark) pub=https://dl.flatpark.org/flatpark.flatpakrepo ;;
		esac
		curl -fsSL "$pub" -o "$t/$r.pub"
		cmp -s "$t/$r.pub" "$dir/$r.flatpakrepo" && ok "$r: same as $pub" ||
			fail "$r: differs from $pub (a new key or address?)"
	done
	fp remote-add --if-not-exists --from flatpark "$dir/flatpark.flatpakrepo"
	for r in $REMOTES; do
		n=$(fp remote-ls "$r" --arch=aarch64 --app --columns=application | wc -l)
		[ "$n" -gt 0 ] && ok "$r: $n aarch64 apps" || fail "$r: no aarch64 app"
	done
fi

[ $FAILS -eq 0 ] && echo "all ok" || echo "$FAILS failed"
exit $FAILS
