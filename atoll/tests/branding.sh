#!/bin/sh
# atoll-branding and atoll-os-release: the SVGs are well-formed and carry no bitmap, os-release has the keys and keeps
# ID_LIKE=debian, the Plymouth theme names a module, a script and an image that exist.
#
# branding.sh [DIR]           the sources (branding/ next to tests/ by default)
# branding.sh --deb BRANDING.deb OSRELEASE.deb
#                             the packages as they install: files unpacked with ar and tar (no dpkg needed)
# branding.sh --install BRANDING.deb OSRELEASE.deb
#                             as root on a throw-away system with base-files: dpkg -i, /etc/os-release says atoll,
#                             purging the package gives base-files' file back (it changes the system it runs on)
set -eu

here=$(cd "$(dirname "$0")" && pwd)
FAILS=0
ok() { echo "  ok: $*"; }
fail() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

mode=src
case ${1:-} in
--deb | --install) mode=${1#--}; shift ;;
esac

t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT

unpack() { # DEB DIR
	mkdir -p "$2"
	(cd "$2" && m=$(ar t "$1" | grep '^data\.tar') && case $m in
		*.xz) ar p "$1" "$m" | tar -xJ ;;
		*.zst) ar p "$1" "$m" | zstd -dc | tar -x ;;
		*) ar p "$1" "$m" | tar -x ;;
		esac)
}
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }

case $mode in
src)
	src=${1:-$here/../branding}
	svgdir=$src
	osr=$src/os-release
	themedir=$src/plymouth
	haslogo=0
	;;
*)
	[ $# -eq 2 ] || { echo "usage: branding.sh --$mode BRANDING.deb OSRELEASE.deb" >&2; exit 2; }
	unpack "$(abs "$1")" "$t/root"
	unpack "$(abs "$2")" "$t/root"
	svgdir=$t/root/usr/share/icons/hicolor/scalable/apps
	osr=$t/root/usr/lib/os-release
	themedir=$t/root/usr/share/plymouth/themes/atoll
	haslogo=1
	;;
esac

echo "atoll branding ($mode)"

# --- the logo
sym=$svgdir/atoll-logo-symbolic.svg
[ "$mode" = src ] || sym=$t/root/usr/share/icons/hicolor/symbolic/apps/atoll-logo-symbolic.svg
for f in "$svgdir/atoll-logo.svg" "$sym"; do
	n=$(basename "$f")
	[ -f "$f" ] || { fail "$n is missing"; continue; }
	xmllint --noout "$f" 2>/dev/null && ok "$n is well-formed" || fail "$n is not well-formed XML"
	grep -q -E '<image|data:image|base64' "$f" && fail "$n embeds a bitmap" || ok "$n has no bitmap"
done
[ "$(xmllint --xpath 'string(/*/@viewBox)' "$svgdir/atoll-logo.svg" 2>/dev/null)" = "0 0 128 128" ] &&
	ok "the full-colour icon is 128x128, as GNOME's app icons are" || fail "atoll-logo.svg: viewBox is not 0 0 128 128"
[ "$(xmllint --xpath 'string(/*/@viewBox)' "$sym" 2>/dev/null)" = "0 0 16 16" ] &&
	ok "the symbolic icon is 16x16" || fail "atoll-logo-symbolic.svg: viewBox is not 0 0 16 16"
# symbolic icons are recoloured by the theme: one colour, no gradients
grep -q -E 'gradient|opacity' "$sym" && fail "the symbolic icon has a gradient or opacity" || ok "the symbolic icon is flat"

# --- os-release, read as systemd reads it: KEY=value or KEY="value" lines, comments and blank lines
[ -f "$osr" ] || fail "no os-release at $osr"
bad=$(grep -v -E '^[[:space:]]*(#.*)?$|^[A-Z][A-Z0-9_]*=("[^"]*"|[^"[:space:]]*)$' "$osr" || true)
[ -z "$bad" ] && ok "every line is KEY=value" || fail "lines systemd does not read: $bad"
val() { (. "$osr" >/dev/null 2>&1; eval "printf '%s' \"\${$1:-}\""); }
[ "$(val ID)" = atoll ] && ok "ID=atoll" || fail "ID is '$(val ID)'"
[ "$(val ID_LIKE)" = debian ] && ok "ID_LIKE=debian" || fail "ID_LIKE is '$(val ID_LIKE)'"
for k in NAME PRETTY_NAME HOME_URL BUG_REPORT_URL LOGO; do
	[ -n "$(val $k)" ] && ok "$k is set" || fail "$k is not set"
done
[ "$(val LOGO)" = atoll-logo ] && [ -f "$svgdir/atoll-logo.svg" ] && ok "LOGO names the icon the package installs" || fail "LOGO is not atoll-logo"
for k in ID NAME; do
	[ "$(grep -c "^$k=" "$osr")" = 1 ] && ok "$k once" || fail "$k not exactly once"
done

# --- the Plymouth theme
pl=$themedir/atoll.plymouth
[ -f "$pl" ] || fail "no $pl"
grep -q '^\[Plymouth Theme\]' "$pl" && ok "the theme file has its header" || fail "no [Plymouth Theme] header"
mod=$(sed -n 's/^ModuleName=//p' "$pl")
[ "$mod" = script ] && ok "ModuleName=script" || fail "ModuleName is '$mod'"
grep -q "^\[$mod\]" "$pl" && ok "the [$mod] section is there" || fail "no [$mod] section"
[ "$(sed -n 's/^ImageDir=//p' "$pl")" = /usr/share/plymouth/themes/atoll ] && ok "ImageDir is the theme's folder" || fail "ImageDir"
sf=$(sed -n 's/^ScriptFile=//p' "$pl")
[ "$sf" = /usr/share/plymouth/themes/atoll/atoll.script ] && ok "ScriptFile is the theme's script" || fail "ScriptFile is '$sf'"
[ -s "$themedir/atoll.script" ] && ok "the script is there" || fail "no atoll.script"
img=$(sed -n 's/.*Image("\([^"]*\)").*/\1/p' "$themedir/atoll.script")
[ -n "$img" ] && ok "the script loads $img" || fail "the script loads no image"
if [ "$haslogo" = 1 ]; then
	f=$themedir/$img
	[ -s "$f" ] && ok "$img is in the package" || fail "$img is not in the package"
	[ "$(head -c 8 "$f" | od -An -tx1 | tr -d ' \n')" = 89504e470d0a1a0a ] && ok "$img is a PNG" || fail "$img is not a PNG"
fi

# --- not in use by installing
if [ "$haslogo" = 1 ]; then
	[ ! -e "$t/root/etc/plymouth/plymouthd.conf" ] && ok "the packages do not write plymouthd.conf: no theme is chosen" ||
		fail "a package ships plymouthd.conf"
fi

# --- diversion of base-files' file, as dpkg does it
if [ "$mode" = install ]; then
	[ "$(id -u)" = 0 ] || { echo "--install needs root" >&2; exit 2; }
	b=$(abs "$1") o=$(abs "$2")
	before=$(cat /etc/os-release)
	echo "$before" | grep -q '^ID=atoll' && fail "the system is Atoll already, nothing to test"
	dpkg -i "$b" "$o" >"$t/dpkg.log" 2>&1 && ok "dpkg -i" || { fail "dpkg -i: $(tail -5 "$t/dpkg.log")"; }
	[ "$(. /etc/os-release; echo "$ID")" = atoll ] && ok "/etc/os-release says atoll" || fail "/etc/os-release does not say atoll"
	[ "$(. /usr/lib/os-release.debian; echo "$ID")" != atoll ] && ok "base-files' file is kept as /usr/lib/os-release.debian" || fail "no diverted original"
	dpkg -s base-files >/dev/null 2>&1 && ok "base-files is still installed" || fail "base-files is gone"
	# an upgrade of base-files writes to the side
	dpkg-divert --list | grep -q '^diversion of /usr/lib/os-release to /usr/lib/os-release.debian by atoll-os-release$' && ok "the diversion is listed for atoll-os-release" || fail "no diversion"
	dpkg -P atoll-os-release >"$t/purge.log" 2>&1 && ok "dpkg -P atoll-os-release" || fail "purge: $(tail -5 "$t/purge.log")"
	[ "$(cat /etc/os-release)" = "$before" ] && ok "base-files' os-release is back, byte for byte" || fail "os-release differs after removal"
	[ ! -e /usr/lib/os-release.debian ] && ok "no leftover of the diversion" || fail "os-release.debian is left"
fi

[ "$FAILS" = 0 ] && echo "all ok" || { echo "$FAILS failed"; exit 1; }
