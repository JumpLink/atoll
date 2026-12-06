#!/bin/sh
# full-device.sh DEVICE OUT: the device folder of a one-zip install (build-zips.sh full DEVICE with DEV_DIR=OUT), made
# from a device package as the archive published it (not built again), the way build-device.sh lays one out:
# debs/, payload.tar, boot/, SHA256SUMS.
#   FULL_DEB      the archive's vibeos-device-DEVICE .deb (its version is the release's)
#   GNSS_DEBS     optional: a folder with vibeos-gnss_*.deb and vibeos-gnss-box-DEVICE_*.deb (the 0.1.6 zips'), into debs/
#   FULL_BOOT     a folder with the boot pieces: uboot.img (S10e) or boot.img (S20 FE), s10e-logo, boot-logo/*.jpg
#   FULL_OVERLAY  optional: a root tree the zip adds over the package's files (newer copies, firmware, unit masks:
#                 what the release's phones run and the package lacks). A path the package ships too goes into
#                 /etc/vibeos/zip-divert.list, and vibeos-zip-divert (zip/full/, ordered before the first boot's
#                 vibeos-device-setup) gives it a local dpkg diversion: the overlay's copy stays, the package's goes
#                 beside it as PATH.vibeos-deb (see that script)
#   FULL_REMOVE   optional: paths of the package the zip leaves out (space-separated), such as /etc/vibeos/android
#                 where Android is gone: not in payload.tar, and listed in /etc/vibeos/zip-remove.list, which
#                 vibeos-zip-divert diverts with a rename, so the setup's dpkg -i puts the package's copy at
#                 PATH.vibeos-deb and PATH stays absent
# payload.tar: the package's files, then the overlay's, owned by root. Every file of debs/, the overlay and boot/ is
# checked for the names no image may have (FORBID) and for this machine's home paths.
# The POCO X3 NFC (DEVICE poco) instead starts from the release's own POCO device folder as published:
#   FULL_SRC      that folder (payload.tar: the package's files, modules, firmware, sensor registry; debs/: the
#                 package and the device's own builds of what Debian lacks; boot/: esp.img, boot.img (U-Boot),
#                 dtbo.img, vbmeta.img, oldrecovery.sum), checked against its SHA256SUMS and copied as it is
#   FULL_OVERLAY  optional: appended to payload.tar. No path in it may be in payload.tar or in the device package
#                 (no diversions here), so the first boot's dpkg -i replaces nothing of it
set -eu
umask 022
DEV=${1:?s10e|s20} OUT=${2:?OUT}
T=$(cd "$(dirname "$0")" && pwd)
[ ! -f "$T/local.conf" ] || . "$T/local.conf"
FORBID="gsm2sip waydroid ${FORBID_EXTRA:-}"
case $DEV in s10e) BP=uboot.img ;; s20) BP=boot.img ;; poco) BP= ;; *) echo "DEVICE: s10e, s20 or poco" >&2; exit 1 ;; esac
if [ $DEV = poco ]; then
	SRC=${FULL_SRC:?FULL_SRC: the POCO device folder of the release}
	OV=${FULL_OVERLAY:-}
	[ ! -e "$OUT" ] || { echo "$OUT exists" >&2; exit 1; }
	[ -s "$SRC/payload.tar" ] && [ -d "$SRC/debs" ] && [ -s "$SRC/SHA256SUMS" ] || { echo "$SRC: no payload.tar, debs/ or SHA256SUMS" >&2; exit 1; }
	for f in esp.img boot.img dtbo.img vbmeta.img oldrecovery.sum; do [ -s "$SRC/boot/$f" ] || { echo "no $SRC/boot/$f" >&2; exit 1; }; done
	set -- "$SRC"/debs/vibeos-device-poco_*_arm64.deb
	[ $# = 1 ] && [ -f "$1" ] || { echo "not one vibeos-device-poco in $SRC/debs" >&2; exit 1; }
	DEB=$1
	(cd "$SRC" && sha256sum --quiet -c SHA256SUMS) || { echo "$SRC does not match its SHA256SUMS" >&2; exit 1; }
	W=$(mktemp -d "${TMPDIR:-/tmp}/full-device.XXXXXX")
	trap 'rm -rf "${W:?}"' EXIT
	mkdir "$W/o"
	cp -r "$SRC/debs" "$SRC/boot" "$W/o/"; cp "$SRC/payload.tar" "$W/o/payload.tar"
	if [ -n "$OV" ]; then
		[ -d "$OV" ] || { echo "no $OV" >&2; exit 1; }
		(cd "$OV" && find . ! -type d | LC_ALL=C sort) > "$W/ov.txt"
		[ -s "$W/ov.txt" ] || { echo "$OV is empty" >&2; exit 1; }
		! grep -q "[^A-Za-z0-9_./+@:= -]" "$W/ov.txt" || { echo "an overlay path has odd characters" >&2; exit 1; }
		for t in $(cd "$OV" && ls -A); do
			case $t in etc|usr|var|opt|root) [ -d "$OV/$t" ] && [ ! -L "$OV/$t" ] || { echo "overlay: /$t is not a directory" >&2; exit 1; } ;;
			*) echo "overlay: /$t at the top (only etc usr var opt root)" >&2; exit 1 ;; esac
		done
		tar -tf "$W/o/payload.tar" | sed -e 's|/$||' | LC_ALL=C sort -u > "$W/pl.txt"
		dpkg-deb --fsys-tarfile "$DEB" | tar -tf - | sed -e 's|/$||' | LC_ALL=C sort -u > "$W/deb.txt"
		if LC_ALL=C comm -12 "$W/ov.txt" "$W/pl.txt" | grep . || LC_ALL=C comm -12 "$W/ov.txt" "$W/deb.txt" | grep .; then
			echo "overlay paths the payload or the package has already (above)" >&2; exit 1
		fi
		if for w in $FORBID; do grep -i "$w" "$W/ov.txt"; done | grep .; then echo "forbidden names in the overlay" >&2; exit 1; fi
		for u in $(ls /home); do
			! grep -rIlF -e "/home/$u/" -e "/media/$u/" "$OV" | grep . || { echo "this machine's /home/$u or /media/$u in the overlay" >&2; exit 1; }
		done
		(cd "$OV" && tar --owner=0 --group=0 --numeric-owner -rf "$W/o/payload.tar" $(cat "$W/ov.txt"))
		echo "overlay: $(wc -l < "$W/ov.txt") paths appended to payload.tar: $(tr '\n' ' ' < "$W/ov.txt")"
	fi
	mkdir -p "$OUT"
	mv "$W/o/debs" "$W/o/boot" "$W/o/payload.tar" "$OUT/"
	chmod -R a+rX "$OUT"
	(cd "$OUT" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum) > "$OUT/SHA256SUMS"
	echo "done: $OUT ($(du -sh "$OUT" | cut -f1)), payload $(tar -tf "$OUT/payload.tar" | grep -vc '/$') files"
	exit 0
fi
DEB=${FULL_DEB:?FULL_DEB: vibeos-device-$DEV .deb as the archive has it}
BOOTD=${FULL_BOOT:?FULL_BOOT: the boot pieces}
OV=${FULL_OVERLAY:-} RM=${FULL_REMOVE:-}
[ "$(dpkg-deb -f "$DEB" Package)" = vibeos-device-$DEV ] || { echo "$DEB is not vibeos-device-$DEV" >&2; exit 1; }
[ ! -e "$OUT" ] || { echo "$OUT exists" >&2; exit 1; }
for f in "$BOOTD/$BP" "$BOOTD/s10e-logo" "$BOOTD/boot-logo/logo.jpg" "$BOOTD/boot-logo/svb_orange.jpg" "$BOOTD/boot-logo/booting_warning.jpg"; do
	[ -s "$f" ] || { echo "no $f" >&2; exit 1; }
done
W=$(mktemp -d "${TMPDIR:-/tmp}/full-device.XXXXXX")
trap 'rm -rf "${W:?}"' EXIT
mkdir -p "$W/debs" "$W/boot/boot-logo" "$W/x"
cp "$DEB" "$W/debs/"
if [ -n "${GNSS_DEBS:-}" ]; then
	set -- "$GNSS_DEBS"/vibeos-gnss_*.deb; [ $# = 1 ] && [ -f "$1" ] || { echo "$GNSS_DEBS: not one vibeos-gnss" >&2; exit 1; }
	cp "$1" "$W/debs/"
	set -- "$GNSS_DEBS"/vibeos-gnss-box-${DEV}_*.deb; [ $# = 1 ] && [ -f "$1" ] || { echo "$GNSS_DEBS: not one vibeos-gnss-box-$DEV" >&2; exit 1; }
	cp "$1" "$W/debs/"
fi
cp "$BOOTD/$BP" "$BOOTD/s10e-logo" "$W/boot/"
cp "$BOOTD"/boot-logo/logo.jpg "$BOOTD"/boot-logo/svb_orange.jpg "$BOOTD"/boot-logo/booting_warning.jpg "$W/boot/boot-logo/"
# no path in two of the debs (dpkg -i of them all at once would stop)
for f in "$W"/debs/*.deb; do dpkg-deb -c "$f" | awk '$1 !~ /^d/ { n = $6; sub(/^\./, "", n); print n }'; done | LC_ALL=C sort | uniq -d > "$W/shared.txt"
[ ! -s "$W/shared.txt" ] || { echo "paths in more than one deb: $(head -n 3 "$W/shared.txt" | tr '\n' ' ')" >&2; exit 1; }
X=$W/x
dpkg-deb -x "$DEB" "$X"
dpkg-deb --fsys-tarfile "$DEB" | tar -tf - | sed -n -e '/\/$/d' -e 's|^\./|/|p' | LC_ALL=C sort > "$W/deb-files.txt"
: > "$W/divert.txt"; : > "$W/remove.txt"
for r in $RM; do
	grep -qxF "$r" "$W/deb-files.txt" || { echo "FULL_REMOVE: $r is not a file of $DEB" >&2; exit 1; }
	[ -f "$X$r" ] && [ ! -L "$X$r" ] || { echo "FULL_REMOVE: $r is not a plain file" >&2; exit 1; }
	rm -f "${X:?}$r"; echo "$r" >> "$W/remove.txt"
done
LC_ALL=C sort -u -o "$W/remove.txt" "$W/remove.txt"
if [ -n "$OV" ]; then
	[ -d "$OV" ] || { echo "no $OV" >&2; exit 1; }
	(cd "$OV" && find . ! -type d | sed 's|^\.||' | LC_ALL=C sort) > "$W/ov-files.txt"
	! grep -q "[^A-Za-z0-9_./+@:= -]" "$W/ov-files.txt" || { echo "an overlay path has odd characters" >&2; exit 1; }
	for t in $(cd "$OV" && ls -A); do
		case $t in etc|usr|var|opt|root) [ -d "$OV/$t" ] && [ ! -L "$OV/$t" ] || { echo "overlay: /$t is not a directory" >&2; exit 1; } ;;
		*) echo "overlay: /$t at the top (only etc usr var opt root)" >&2; exit 1 ;; esac
	done
	LC_ALL=C comm -12 "$W/deb-files.txt" "$W/ov-files.txt" > "$W/divert.txt"
	(cd "$OV" && tar -cf - .) | (cd "$X" && tar -xpf -)
	LC_ALL=C comm -12 "$W/remove.txt" "$W/ov-files.txt" | grep . && { echo "FULL_REMOVE paths in the overlay" >&2; exit 1; }
	[ -s "$W/divert.txt" ] && echo "diverted (the overlay's copy kept over the package's): $(tr '\n' ' ' < "$W/divert.txt")"
	echo "overlay: $(wc -l < "$W/ov-files.txt") paths, $(($(wc -l < "$W/ov-files.txt") - $(wc -l < "$W/divert.txt"))) the package does not have"
fi
[ ! -s "$W/remove.txt" ] || echo "left out (diverted with a rename): $(tr '\n' ' ' < "$W/remove.txt")"
if [ -s "$W/divert.txt" ] || [ -s "$W/remove.txt" ]; then
	[ ! -s "$W/divert.txt" ] || install -D -m 644 "$W/divert.txt" "$X/etc/vibeos/zip-divert.list"
	[ ! -s "$W/remove.txt" ] || install -D -m 644 "$W/remove.txt" "$X/etc/vibeos/zip-remove.list"
	install -D -m 755 "$T/zip/full/vibeos-zip-divert" "$X/usr/local/sbin/vibeos-zip-divert"
	install -D -m 644 "$T/zip/full/vibeos-zip-divert.service" "$X/etc/systemd/system/vibeos-zip-divert.service"
	mkdir -p "$X/etc/systemd/system/vibeos-device-setup.service.wants"
	ln -s /etc/systemd/system/vibeos-zip-divert.service "$X/etc/systemd/system/vibeos-device-setup.service.wants/vibeos-zip-divert.service"
fi
for t in $(cd "$X" && ls -A); do
	case $t in boot|etc|usr|var|opt|root) [ -d "$X/$t" ] && [ ! -L "$X/$t" ] || { echo "payload: /$t is not a directory" >&2; exit 1; } ;;
	*) echo "payload: /$t at the top" >&2; exit 1 ;; esac
done
# no forbidden names and no home paths of this machine, in the payload, the debs' contents or the boot pieces
if for w in $FORBID; do find "$X" "$W/boot" -iname "*$w*"; done | grep .; then echo "forbidden file names" >&2; exit 1; fi
for u in $(ls /home); do
	! grep -rIlF -e "/home/$u/" -e "/media/$u/" "$X" | grep . || { echo "this machine's /home/$u or /media/$u in these files" >&2; exit 1; }
done
(cd "$X" && tar --owner=0 --group=0 --numeric-owner --sort=name -cf "$W/payload.tar" .)
mkdir -p "$OUT"
mv "$W/debs" "$W/payload.tar" "$W/boot" "$OUT/"
chmod -R a+rX "$OUT"
(cd "$OUT" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum) > "$OUT/SHA256SUMS"
echo "done: $OUT ($(du -sh "$OUT" | cut -f1)), payload $(tar -tf "$OUT/payload.tar" | grep -vc '/$') files"
