#!/bin/sh
# mutter-patches-marker.sh PATCHDIR APPLIED PREFIX MARKER: the list of VibeOS's mutter patches a build applied, which
# the build installs with its mutter: build-mutter.sh in libmutter-51-0 as /usr/share/vibeos/mutter-patches,
# build-mobile.sh as /opt/gnome-mobile/share/vibeos/mutter-patches. One file name a line, in name order.
#
# The shell reads the list beside the libmutter it runs on (extension/rotation.js): Android apps' orientation tags are
# on only when it lists 0007, as a mutter without 0007 crashes on a tag set on a toplevel that has no window. A mutter
# without a list (any build before this one) has no tags.
#
# APPLIED is the build's own record of what applied: a patch counts when a line of it ends in PREFIX and the patch's
# name, compared as text (build-mobile.sh records "mutter-mobile: NAME", dpkg-source "... applying vibeos/NAME").
# Every 0*.patch of PATCHDIR must be there, or no list is written and this fails. MARKER (new) is written whole or not
# at all.
set -eu
PD=${1:?PATCHDIR} APPLIED=${2:?APPLIED} PREFIX=${3:?PREFIX} MARKER=${4:?MARKER}
[ ! -e "$MARKER" ] || { echo "$MARKER exists" >&2; exit 1; }
[ -f "$APPLIED" ] || { echo "$APPLIED: no record of the patches applied" >&2; exit 1; }
ls "$PD"/0*.patch > /dev/null 2>&1 || { echo "no patches in $PD" >&2; exit 1; }
tmp=$MARKER.new
trap 'rm -f "$tmp"' EXIT
: > "$tmp"
for p in "$PD"/0*.patch; do
	name=${p##*/}
	awk -v want="$PREFIX$name" 'length($0) >= length(want) && substr($0, length($0) - length(want) + 1) == want { found = 1 }
		END { exit !found }' "$APPLIED" || { echo "$name was not applied (see $APPLIED)" >&2; exit 1; }
	echo "$name" >> "$tmp"
done
chmod 644 "$tmp"
mv "$tmp" "$MARKER"
