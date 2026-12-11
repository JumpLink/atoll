#!/bin/sh
# lineage-fetch.sh DIR update-binary|recovery: what the zips and their tests need from LineageOS (Apache-2.0, so not in
# this repository), from the newest nightly the LineageOS API lists, with its sha256 appended to DIR/lineage-inputs.txt:
#   update-binary  DIR/update-binary: the recovery updater, out of the newest SURYA nightly (the A-only builds carry it
#                  as META-INF/com/google/android/update-binary; the fajita builds are A/B payload.bin zips without
#                  one). image/get-update-binary.sh says whether it is the tested one (3748b295..., from 20261102).
#   recovery       DIR/fajita-boot.img: the newest fajita nightly's boot.img, which holds the recovery of an A/B phone;
#                  image/nura/test/recovery-chroot.py unpacks it for zip-test.sh.
# Needs curl and python3; unzip for update-binary.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
DIR=${1:?usage: lineage-fetch.sh DIR update-binary|recovery}
WHAT=${2:?update-binary|recovery}
mkdir -p "$DIR"
DIR=$(cd "$DIR" && pwd)
newest() {
	curl -fsSL "https://download.lineageos.org/api/v1/$1/nightly/x" |
		python3 -I -c 'import json,sys; print(json.load(sys.stdin)["response"][0]["url"])'
}
case $WHAT in
update-binary)
	url=$(newest surya)
	curl -fsSL -o "$DIR/lineage.zip" "$url"
	sh "$here/../../image/get-update-binary.sh" "$DIR/lineage.zip" "$DIR/update-binary"
	rm -f "$DIR/lineage.zip"
	echo "update-binary $(sha256sum < "$DIR/update-binary" | cut -d' ' -f1) (from $(basename "$url"))" >> "$DIR/lineage-inputs.txt"
	;;
recovery)
	url=$(newest fajita)
	curl -fsSL -o "$DIR/fajita-boot.img" "${url%/*}/boot.img"
	echo "fajita-boot.img $(sha256sum < "$DIR/fajita-boot.img" | cut -d' ' -f1) (boot.img next to $(basename "$url"))" >> "$DIR/lineage-inputs.txt"
	;;
*) echo "update-binary or recovery" >&2; exit 1 ;;
esac
