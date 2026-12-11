#!/bin/sh
# release-assets.sh SYSTEM_ZIP DEVICE_DIR SYSTEM_INPUTS OUT TAG: what the GitHub release of an image/fajita/ tag gets, in
# OUT (new): the system zip as atoll-VERSION-system.zip, the files of DEVICE_DIR (device-zip.sh's output), INSTALL-fajita.txt,
# SHA256SUMS and release-notes.md (release-notes-fajita.md with the inputs filled in). VERSION is TAG without
# "image/fajita/". SYSTEM_INPUTS is the system image's inputs.txt (fetch.sh).
# GitHub takes assets of less than 2 GiB. A system zip over that limit is cut in parts of 1900 MiB
# (atoll-VERSION-system.zip.000, .001, ...), and the INSTALL file says how to join them; SHA256SUMS then lists the whole
# zip too (check it after joining: sha256sum -c --ignore-missing SHA256SUMS).
# Prints "prerelease" or "draft" on the last line of stdout: the state release-create should use (-rc in the tag: draft).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
SYS=${1:?usage: release-assets.sh SYSTEM_ZIP DEVICE_DIR SYSTEM_INPUTS OUT TAG}
DEV=${2:?}
SIN=${3:?}
OUT=${4:?}
TAG=${5:?}
V=${TAG#image/fajita/}
[ "$V" != "$TAG" ] && [ -n "$V" ] || { echo "release-assets: the tag is image/fajita/VERSION, not $TAG" >&2; exit 1; }
for f in "$SYS" "$SIN" "$DEV/atoll-$V-device-fajita.zip" "$DEV/atoll-$V-device-fajita-boot.img" "$DEV/device-inputs.txt"; do
	[ -s "$f" ] || { echo "release-assets: no $f" >&2; exit 1; }
done
[ ! -e "$OUT" ] || { echo "release-assets: $OUT exists" >&2; exit 1; }
mkdir -p "$OUT"
OUT=$(cd "$OUT" && pwd)
LIMIT=2147483647

mv "$SYS" "$OUT/atoll-$V-system.zip"
cp "$DEV/atoll-$V-device-fajita.zip" "$DEV/atoll-$V-device-fajita-boot.img" "$OUT/"
cp "$here/INSTALL-fajita.txt" "$OUT/"
size=$(stat -c %s "$OUT/atoll-$V-system.zip")
{
	echo "system zip: $size bytes (GitHub's limit per asset: 2 GiB = 2147483648)"
} > "$OUT/system-size.txt"
(
	cd "$OUT"
	sha256sum "atoll-$V-system.zip" > SHA256SUMS
	if [ "$size" -gt "$LIMIT" ]; then
		split -d -a 3 -b 1900M "atoll-$V-system.zip" "atoll-$V-system.zip."
		rm "atoll-$V-system.zip"
		echo "split: yes, in parts of 1900 MiB (join them before the sideload)" >> system-size.txt
		SPLIT="The system zip is over GitHub's limit of 2 GiB per file, so it comes in parts: join them first (INSTALL-fajita.txt, \"Get the files\")."
		sha256sum atoll-$V-system.zip.* >> SHA256SUMS
	else
		echo "split: no" >> system-size.txt
		SPLIT="The system zip fits in one file."
	fi
	echo "$SPLIT" > split.txt
	sha256sum "atoll-$V-device-fajita.zip" "atoll-$V-device-fajita-boot.img" INSTALL-fajita.txt >> SHA256SUMS
)

# the notes: the template with its @PLACEHOLDERS@ replaced (a placeholder alone on its line is replaced by a file)
awk -v v="$V" -v tag="$TAG" -v sys="$SIN" -v dev="$DEV/device-inputs.txt" -v sums="$OUT/SHA256SUMS" -v spl="$OUT/split.txt" '
	function cat(f,   l) { while ((getline l < f) > 0) print l; close(f) }
	$0 == "@SYSTEM_INPUTS@" { cat(sys); next }
	$0 == "@DEVICE_INPUTS@" { cat(dev); next }
	$0 == "@SHA256SUMS@"    { cat(sums); next }
	$0 == "@SPLIT@"         { cat(spl); next }
	{ gsub(/@VERSION@/, v); gsub(/@TAG@/, tag); print }
' "$here/release-notes-fajita.md" > "$OUT/release-notes.md"
rm "$OUT/split.txt"
grep -n '@[A-Z_]*@' "$OUT/release-notes.md" && { echo "release-assets: a placeholder is left in the notes" >&2; exit 1; }
cat "$OUT/system-size.txt" >&2
case $TAG in *-rc*) echo draft ;; *) echo prerelease ;; esac
