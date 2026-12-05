#!/bin/sh
# mutter-patches-marker-test.sh: the list of mutter patches a build installs with its mutter
# (mutter-patches-marker.sh), on records made the way build-mobile.sh and dpkg-source (build-mutter.sh) make them, with
# this repository's patches/mutter; and both build scripts install it where the shell reads it. On the desk, as any
# user: nothing is built.
#   mobile    every patch recorded as build-mobile.sh records it, among patch(1)'s own lines and the shell's patches:
#             the list is patches/mutter's names in name order, 0007 among them, mode 644
#   debian    the same from dpkg-source's "applying vibeos/NAME"
#   missing   0007 not applied: no list (and no half-written one), and the build fails
#   other     0007 only in the other tree's record, or as part of a longer name: not applied
#   none      no patches, or no record: no list
#   exists    a list already there is not written over
#   builds    build-mobile.sh writes /opt/gnome-mobile/share/vibeos/mutter-patches from its record of mutter-mobile's
#             patches, build-mutter.sh /usr/share/vibeos/mutter-patches in libmutter-51-0 and checks the .deb has it
set -eu
here=$(cd "$(dirname "$0")" && pwd)
M=$here/../mutter-patches-marker.sh
PD=$here/../../patches/mutter
T0007=0007-wayland-a-toplevel-tag-for-a-toplevel-without-a-window-is-ignored.patch
t=$(mktemp -d)
trap 'rm -rf "${t:?}"' EXIT
failures=0
check() {	# NAME: the last command's status, 0 to pass
	if [ "$2" = 0 ]; then echo "PASS $1"; else echo "FAIL $1"; failures=$((failures + 1)); fi
}
fails() {	# NAME MARKER ARGS...: the writer fails and leaves no list
	n=$1 m=$2; shift 2
	if "$M" "$@" "$m" 2> "$t/err"; then check "$n" 1; return; fi
	[ ! -e "$m" ] && [ ! -e "$m.new" ]; check "$n ($(head -1 "$t/err" | sed "s#$t/##g"))" $?
}
names=$(cd "$PD" && ls 0*.patch)
[ -n "$names" ] && echo "$names" | grep -qx "$T0007"; check "patches/mutter has $T0007" $?

# ---- build-mobile.sh's record: patch's own lines, then "TREE: NAME" ------------------------------------------------
for f in $names; do
	printf 'patching file src/a.c\nHunk #1 succeeded at 12 (offset 3 lines).\nmutter-mobile: %s\n' "$f"
done > "$t/mobile.txt"
printf 'patching file js/ui/b.js\ngnome-shell-mobile: 0001-a-shell-patch.patch\n' >> "$t/mobile.txt"
"$M" "$PD" "$t/mobile.txt" "mutter-mobile: " "$t/mobile-list"; check "mobile: written" $?
[ "$(cat "$t/mobile-list")" = "$names" ]; check "mobile: patches/mutter's names, in name order" $?
grep -qx "$T0007" "$t/mobile-list"; check "mobile: 0007 listed, by its whole name" $?
[ "$(stat -c %a "$t/mobile-list")" = 644 ] && [ ! -e "$t/mobile-list.new" ]; check "mobile: mode 644, nothing left over" $?

# ---- dpkg-source's record ------------------------------------------------------------------------------------------
{ echo "dpkg-source: info: using patch list from debian/patches/series"
  for f in $names; do echo "dpkg-source: info: applying vibeos/$f"; done; } > "$t/debian.txt"
"$M" "$PD" "$t/debian.txt" vibeos/ "$t/debian-list"; check "debian: written" $?
[ "$(cat "$t/debian-list")" = "$names" ]; check "debian: the same list" $?

# ---- not applied -----------------------------------------------------------------------------------------------
grep -v "$T0007" "$t/mobile.txt" > "$t/no0007.txt"
fails "missing: 0007 not applied, no list" "$t/missing-list" "$PD" "$t/no0007.txt" "mutter-mobile: "
{ grep -v "$T0007" "$t/mobile.txt"; echo "gnome-shell-mobile: $T0007"; } > "$t/other.txt"
fails "other: 0007 in the shell's record only" "$t/other-list" "$PD" "$t/other.txt" "mutter-mobile: "
{ grep -v "$T0007" "$t/debian.txt"; echo "dpkg-source: info: applying vibeos/1$T0007"; } > "$t/longer.txt"
fails "other: 0007 as part of a longer name" "$t/longer-list" "$PD" "$t/longer.txt" vibeos/
{ grep -v "$T0007" "$t/debian.txt"; echo "dpkg-source: info: applying vibeos/$T0007.orig"; } > "$t/orig.txt"
fails "other: 0007's name with more after it" "$t/orig-list" "$PD" "$t/orig.txt" vibeos/

# ---- nothing to list -------------------------------------------------------------------------------------------
mkdir "$t/empty"
fails "none: no patches" "$t/none-list" "$t/empty" "$t/mobile.txt" "mutter-mobile: "
fails "none: no record" "$t/norecord-list" "$PD" "$t/no-such-record.txt" "mutter-mobile: "

# ---- a list already there ----------------------------------------------------------------------------------------
echo "0001-old.patch" > "$t/old-list"
if "$M" "$PD" "$t/mobile.txt" "mutter-mobile: " "$t/old-list" 2> /dev/null; then r=1; else [ "$(cat "$t/old-list")" = 0001-old.patch ]; r=$?; fi
check "exists: not written over" $r

# ---- the build scripts ---------------------------------------------------------------------------------------
B=$here/..
sh -n "$B/build-mobile.sh" && sh -n "$B/build-mutter.sh"; check "builds: both scripts parse" $?
grep -qF '"$T/mutter-patches-marker.sh" "$T/../patches/mutter" "$L/patches.txt" "mutter-mobile: " "$W/root$PREFIX/share/vibeos/mutter-patches"' "$B/build-mobile.sh" &&
	grep -qF 'echo "${p#*:}: ${f##*/}" >> "$L/patches.txt"' "$B/build-mobile.sh" && grep -q '^PREFIX=/opt/gnome-mobile$' "$B/build-mobile.sh"
check "builds: build-mobile.sh lists mutter-mobile's patches as applied, in /opt/gnome-mobile/share/vibeos/mutter-patches" $?
# the list goes into the tree before the tree is hashed and packed
[ "$(grep -n '^"$T/mutter-patches-marker.sh"' "$B/build-mobile.sh" | cut -d: -f1)" -lt "$(grep -n '> "$L/files.sha256"$' "$B/build-mobile.sh" | cut -d: -f1)" ]
check "builds: build-mobile.sh writes it before the tar" $?
grep -qF '"$T/mutter-patches-marker.sh" "$PD" "$L/patches.txt" vibeos/ "$S/debian/vibeos/mutter-patches"' "$B/build-mutter.sh" &&
	grep -qF "printf '\\ndebian/vibeos/mutter-patches usr/share/vibeos\\n' >> \"\$IN\"" "$B/build-mutter.sh" &&
	grep -qF 'IN=$S/debian/libmutter-51-0.install' "$B/build-mutter.sh" &&
	grep -qF 'tar -xO ./usr/share/vibeos/mutter-patches' "$B/build-mutter.sh"
check "builds: build-mutter.sh installs it in libmutter-51-0 as /usr/share/vibeos/mutter-patches and checks the .deb" $?

echo "$( [ $failures = 0 ] && echo 'ALL PASSED' || echo "FAILED $failures")"
[ $failures = 0 ]
