#!/bin/sh
# vibeos-default-face on made-up homes: Debian's copy of the skeleton's picture, no picture at all, a copy of the
# VibeOS picture, and a link to a picture the faces folder no longer has (an earlier release's default) become a link
# to the VibeOS picture; the user's own picture, a link of the user's (into the faces folder, or elsewhere and gone), a
# directory, and a home that has the link already are left as they are; with no VibeOS picture nothing changes.
# $1: the session project's source directory
set -u
src=$1
t=$(mktemp -d)
trap 'rm -rf "$t"' EXIT
fail=0
# the faces folder: the VibeOS picture and another one
mkdir -p "$t/faces"
printf 'vibeos' > "$t/faces/vibeos.png"
printf 'another face' > "$t/faces/other.png"
printf 'a later skeleton picture' > "$t/skel"
# a file of desktop-base's sha (the Debian swirl) is not at hand here: the skeleton's own copy stands in for it
mkdir -p "$t/debian" "$t/none" "$t/own" "$t/link" "$t/dir/.face" "$t/again" "$t/nopic" "$t/earlier" "$t/copy" \
	"$t/card" "$t/chosen"
cp "$t/skel" "$t/debian/.face"
printf 'the user chose this' > "$t/own/.face"
printf 'x' > "$t/elsewhere"; ln -s "$t/elsewhere" "$t/link/.face"
ln -s "$t/faces/vibeos.png" "$t/again/.face"
cp "$t/skel" "$t/nopic/.face"
ln -s "$t/faces/earlier.png" "$t/earlier/.face"		# the earlier release's picture, gone with its name
cp "$t/faces/vibeos.png" "$t/copy/.face"
ln -s "$t/media/card/me.png" "$t/card/.face"		# the user's, on a memory card not there now
ln -s "$t/faces/other.png" "$t/chosen/.face"
run() { env HOME="$t/$1" VIBEOS_FACE="${2:-$t/faces/vibeos.png}" VIBEOS_SKEL_FACE="$t/skel" \
	sh "$src/vibeos-default-face"; }
check() {	# HOME WHAT EXPECTED
	if [ "$2" = "link" ]; then got=$(readlink "$t/$1/.face"); else got=$(cat "$t/$1/.face" 2>/dev/null || echo "(a directory)"); fi
	[ "$got" = "$3" ] && echo "ok: $1" || { echo "FAIL: $1: $got, not $3"; fail=1; }
}
for h in debian none own link dir again earlier copy card chosen; do run $h; done
run nopic "$t/faces/missing.png"
check debian link "$t/faces/vibeos.png"
check none link "$t/faces/vibeos.png"
check own file 'the user chose this'
check link link "$t/elsewhere"
check dir file '(a directory)'
check again link "$t/faces/vibeos.png"
check nopic file 'a later skeleton picture'
check earlier link "$t/faces/vibeos.png"
check copy link "$t/faces/vibeos.png"
check card link "$t/media/card/me.png"
check chosen link "$t/faces/other.png"
run debian; check debian link "$t/faces/vibeos.png"	# twice: the same
[ -z "$(find "$t" -name '.face.vibeos-*')" ] || { echo "FAIL: a temporary link left behind"; fail=1; }
exit $fail
