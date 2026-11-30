#!/bin/sh
# esp-splash-test.sh [INITRD]: the POCO's boot splash in its ESP initrd (poco/vibeos-initrd-theme,
# poco/vibeos-esp-splash, build-device.sh's ESP step), on a loop disk laid out as the POCO's "linux" partition (a GPT
# of 4096-byte sectors: a FAT ESP labelled pmOS_boot, an ext4 root labelled vibeos; losetup -P as its initramfs does).
# INITRD: a real initrd to work on (the k22 ROM's, from an esp.img); without it, one made here as initramfs-tools
# makes them (a plain cpio, then a zstd one with Plymouth: debian-swirl, script.so, text). Run as root, in a mount
# namespace of its own (it starts one); nothing outside its temporary folder is touched.
#   the hook finds the ESP beside the root, gives the initrd the theme plymouthd.conf chooses, keeps the old one
#   (initrd-mobian.vibeos-prev on the ESP, the first one on the root), leaves nothing mounted or half-written; every
#   other file of the initrd stays (unmkinitramfs and diff); a second run changes nothing; a user's own script theme
#   goes in; a theme whose plugin the initrd lacks, and an ESP without room, change nothing (exit 1); a root with no
#   ESP beside it is not an error (exit 0); and build-device.sh's step gives an esp.img's initrd the vibeos theme.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root (sudo)" >&2; exit 1; }
[ -n "${ESP_TEST_NS:-}" ] || exec env ESP_TEST_NS=1 unshare --mount --propagation private sh "$0" "$@"
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
here=$(cd "$(dirname "$0")" && pwd); I=$(dirname "$here")
TOOL=$I/poco/vibeos-initrd-theme; HOOK=$I/poco/vibeos-esp-splash; SPL=$I/splash/vibeos
t=$(mktemp -d "${TMPDIR:-/tmp}/esp-splash.XXXXXX")
cleanup() {
	for m in $(findmnt -n -l -o TARGET | grep -F "$t/" | sort -r); do umount "$m" 2> /dev/null || true; done
	for l in $(cat "$t/loops" 2> /dev/null); do losetup -d "$l" 2> /dev/null || true; done
	rm -rf "$t"
}
trap cleanup EXIT
fail=0
ok() { echo "ok: $*"; }
bad() { echo "FAIL: $*"; fail=$((fail + 1)); }
export PYTHONDONTWRITEBYTECODE=1

# the initrd
if [ -n "${1:-}" ]; then
	cp "$1" "$t/initrd.orig"
else
	d=$t/ird; mkdir -p "$d/early/usr/lib/firmware/qcom" "$d/main/etc/plymouth" "$d/main/usr/lib/aarch64-linux-gnu/plymouth" \
		"$d/main/usr/share/plymouth/themes/debian-swirl" "$d/main/usr/share/plymouth/themes/text" \
		"$d/main/usr/lib/modules/7.2.15-surya/kernel"
	head -c 300000 /dev/urandom > "$d/early/usr/lib/firmware/qcom/a630_sqe.fw"
	printf '[Daemon]\nTheme=debian-swirl\nDeviceScale=1\n' > "$d/main/etc/plymouth/plymouthd.conf"
	printf '[Plymouth Theme]\nName=Debian swirl\nModuleName=script\n\n[script]\nImageDir=/usr/share/plymouth/themes/debian-swirl\nScriptFile=/usr/share/plymouth/themes/debian-swirl/debian-swirl.script\n' \
		> "$d/main/usr/share/plymouth/themes/debian-swirl/debian-swirl.plymouth"
	echo 'Window.SetBackgroundTopColor(0, 0, 0);' > "$d/main/usr/share/plymouth/themes/debian-swirl/debian-swirl.script"
	head -c 20000 /dev/urandom > "$d/main/usr/share/plymouth/themes/debian-swirl/boot.png"
	printf '[Plymouth Theme]\nName=Text\nModuleName=text\n' > "$d/main/usr/share/plymouth/themes/text/text.plymouth"
	head -c 5000 /dev/urandom > "$d/main/usr/lib/aarch64-linux-gnu/plymouth/script.so"
	head -c 5000 /dev/urandom > "$d/main/usr/lib/aarch64-linux-gnu/plymouth/text.so"
	head -c 2000000 /dev/urandom > "$d/main/usr/lib/modules/7.2.15-surya/kernel/modem.ko"
	ln -s usr/lib "$d/main/lib"
	(cd "$d/early" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) > "$t/initrd.orig"
	(cd "$d/main" && find . | LC_ALL=C sort | cpio -o -H newc -R 0:0 --quiet) | zstd -q -9 >> "$t/initrd.orig"
fi
ORIG=$(sha256sum < "$t/initrd.orig" | cut -d' ' -f1)

# the disk: GPT, 4096-byte sectors, ESP + root, as the POCO's "linux" partition
disk() {	# disk NAME ESP_MIB: a disk image NAME with an ESP of ESP_MIB and a 64 MiB root; prints its loop device
	truncate -s $(($2 + 72))M "$t/$1.img"
	l=$(losetup -b 4096 -f --show "$t/$1.img")
	printf 'label: gpt\nsize=%dMiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name=esp\ntype=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name=root\n' "$2" |
		sfdisk -q --no-reread --no-tell-kernel "$l" > /dev/null
	losetup -d "$l"
	l=$(losetup -P -b 4096 -f --show "$t/$1.img")
	echo "$l" >> "$t/loops"
	udevadm settle 2> /dev/null || true
	mkfs.vfat -n pmOS_boot "${l}p1" > /dev/null
	mkfs.ext4 -q -L vibeos "${l}p2"
	udevadm settle 2> /dev/null || true
	echo "$l"
}
# root DIR: a root's splash files: the vibeos theme (the POCO's pictures) chosen, a script theme "mine", a two-step
# theme "spin" (a plugin the initrd has not)
root() {
	r=$1
	install -D -m 644 "$SPL/plymouthd.conf" "$r/etc/plymouth/plymouthd.conf"
	install -D -m 644 "$SPL/vibeos.plymouth" "$r/usr/share/plymouth/themes/vibeos/vibeos.plymouth"
	install -m 644 "$SPL/vibeos.script" "$SPL/poco/boot.png" "$SPL/poco/logo.png" "$r/usr/share/plymouth/themes/vibeos/"
	mkdir -p "$r/usr/share/plymouth/themes/mine" "$r/usr/share/plymouth/themes/spin"
	sed 's/vibeos/mine/g' "$SPL/vibeos.plymouth" > "$r/usr/share/plymouth/themes/mine/mine.plymouth"
	cp "$SPL/vibeos.script" "$r/usr/share/plymouth/themes/mine/mine.script"
	cp "$SPL/poco/logo.png" "$r/usr/share/plymouth/themes/mine/logo.png"
	printf '[Plymouth Theme]\nName=Spin\nModuleName=two-step\n\n[two-step]\nImageDir=/usr/share/plymouth/themes/spin\n' \
		> "$r/usr/share/plymouth/themes/spin/spin.plymouth"
}
theme() { sed -i "s/^Theme=.*/Theme=$2/" "$1/etc/plymouth/plymouthd.conf"; }
# esp L: the ESP of loop L, read-only at $t/espro (unmounted by esp_done)
esp() { mkdir -p "$t/espro"; mount -o ro "${1}p1" "$t/espro"; }
esp_done() { umount "$t/espro"; }
hook() {	# hook ROOTMNT: the hook as the postinst runs it, the root at ROOTMNT; its exit code in $t/rc
	env VIBEOS_INITRD_THEME="$TOOL" VIBEOS_ESP_ROOT="$1" VIBEOS_ESP_ROOTMNT="$1" VIBEOS_ESP_STATE="$1/var/lib/vibeos/device" \
		VIBEOS_ESP_LOCK="$t/lock" VIBEOS_ESP_MNTDIR="$t" TMPDIR="$t/tmp" "$HOOK" > "$t/hook.out" 2>&1 && echo 0 > "$t/rc" ||
		echo $? > "$t/rc"
	sed 's/^/    | /' "$t/hook.out"
}
sha() { sha256sum < "$1" | cut -d' ' -f1; }
mkdir -p "$t/tmp"

L=$(disk poco 120)
mkdir -p "$t/root" "$t/esp"; mount "${L}p2" "$t/root"; root "$t/root"
mount "${L}p1" "$t/esp"; cp "$t/initrd.orig" "$t/esp/initrd-mobian"; mkdir -p "$t/esp/loader/entries"
printf 'linux /vmlinuz-mobian\ninitrd /initrd-mobian\n' > "$t/esp/loader/entries/mobian.conf"; umount "$t/esp"

echo "== 1. the vibeos theme, found beside the root"
hook "$t/root"
[ "$(cat "$t/rc")" = 0 ] && ok "exit 0" || bad "exit $(cat "$t/rc")"
esp "$L"
"$TOOL" --root "$t/root" --check "$t/espro/initrd-mobian" > /dev/null && ok "initrd-mobian has the vibeos theme" || bad "initrd-mobian has not the vibeos theme"
[ "$(sha "$t/espro/initrd-mobian.vibeos-prev")" = "$ORIG" ] && ok "initrd-mobian.vibeos-prev is the old one" || bad "initrd-mobian.vibeos-prev"
[ "$(sha "$t/root/var/lib/vibeos/device/esp-initrd-original")" = "$ORIG" ] && ok "the root keeps the first one" || bad "esp-initrd-original"
[ -z "$(ls "$t/espro" | grep -E '\.new$|\.tmp$')" ] && ok "nothing half-written on the ESP" || bad "left on the ESP: $(ls "$t/espro")"
cp "$t/espro/initrd-mobian" "$t/initrd.1"; esp_done
[ -z "$(findmnt -n -S "${L}p1")" ] && ok "the ESP is not left mounted" || bad "the ESP is still mounted"
[ -z "$(ls -d "$t"/vibeos-esp.* "$t"/tmp/* 2> /dev/null)" ] && ok "no mount point or work folder left" || bad "left: $(ls -d "$t"/vibeos-esp.* "$t"/tmp/* 2> /dev/null)"
# every file but Plymouth's theme and plymouthd.conf the same, by Debian's own tools
unmkinitramfs "$t/initrd.orig" "$t/un-orig"; unmkinitramfs "$t/initrd.1" "$t/un-1"
diff -r --no-dereference "$t/un-orig" "$t/un-1" > "$t/diff" 2>&1 || true
grep -v -E '^Only in .*/usr/share/plymouth/themes: (debian-swirl|vibeos)$|^diff -r --no-dereference .*/etc/plymouth/plymouthd.conf .*|^[<>-]|^[0-9]' "$t/diff" > "$t/diff.rest" || true
[ ! -s "$t/diff.rest" ] && grep -q 'plymouthd.conf' "$t/diff" && ok "unmkinitramfs: only plymouthd.conf and the theme folders differ" ||
	{ bad "unmkinitramfs differs elsewhere:"; cat "$t/diff.rest"; }
lsinitramfs "$t/initrd.orig" | grep -v '^usr/share/plymouth/themes/' | LC_ALL=C sort > "$t/l0"
lsinitramfs "$t/initrd.1" | grep -v '^usr/share/plymouth/themes/' | LC_ALL=C sort > "$t/l1"
cmp -s "$t/l0" "$t/l1" && ok "lsinitramfs: the same entries outside the themes" || bad "lsinitramfs lists differ"
[ "$(cat "$t/un-1/etc/plymouth/plymouthd.conf" 2> /dev/null || cat "$t/un-1/main/etc/plymouth/plymouthd.conf")" = "$(cat "$SPL/plymouthd.conf")" ] &&
	ok "the initrd's plymouthd.conf is the package's" || bad "plymouthd.conf in the initrd"

echo "== 2. again: nothing to do"
hook "$t/root"
esp "$L"
[ "$(cat "$t/rc")" = 0 ] && [ "$(sha "$t/espro/initrd-mobian")" = "$(sha "$t/initrd.1")" ] && grep -q 'already' "$t/hook.out" &&
	ok "unchanged, says so" || bad "the second run changed something or said nothing"
[ "$(sha "$t/espro/initrd-mobian.vibeos-prev")" = "$ORIG" ] && ok "the copy of the old one stays" || bad "the copy changed"
esp_done

echo "== 3. the user's own script theme (plymouth-set-default-theme mine), a half-written file of a cut run on the ESP"
theme "$t/root" mine
mount "${L}p1" "$t/esp"; echo junk > "$t/esp/initrd-mobian.new"; umount "$t/esp"
hook "$t/root"
esp "$L"
[ "$(cat "$t/rc")" = 0 ] && "$TOOL" --root "$t/root" --check "$t/espro/initrd-mobian" > /dev/null && ok "initrd-mobian has theme mine" || bad "theme mine"
[ "$(sha "$t/espro/initrd-mobian.vibeos-prev")" = "$(sha "$t/initrd.1")" ] && ok "the copy is the vibeos one now" || bad "the copy after 3"
[ "$(sha "$t/root/var/lib/vibeos/device/esp-initrd-original")" = "$ORIG" ] && ok "the root's first copy is still the first" || bad "the first copy changed"
[ ! -e "$t/espro/initrd-mobian.new" ] && ok "the cut run's file is gone" || bad "initrd-mobian.new left"
lsinitramfs "$t/espro/initrd-mobian" | grep -q '^usr/share/plymouth/themes/vibeos' && bad "the vibeos theme is still in it" || ok "only the chosen theme in it"
cp "$t/espro/initrd-mobian" "$t/initrd.3"; esp_done

echo "== 4. a theme whose plugin the initrd has not (two-step): nothing changes"
theme "$t/root" spin
hook "$t/root"
esp "$L"
[ "$(cat "$t/rc")" = 1 ] && ok "exit 1" || bad "exit $(cat "$t/rc")"
grep -q 'two-step' "$t/hook.out" && ok "it names the plugin" || bad "no reason given"
[ "$(sha "$t/espro/initrd-mobian")" = "$(sha "$t/initrd.3")" ] && [ "$(sha "$t/espro/initrd-mobian.vibeos-prev")" = "$(sha "$t/initrd.1")" ] &&
	ok "the ESP's files as they were" || bad "the ESP changed"
esp_done
theme "$t/root" vibeos

echo "== 5. an ESP without room for the new initrd and a copy of the old: nothing changes"
L2=$(disk small 40)
mkdir -p "$t/root2"; mount "${L2}p2" "$t/root2"; root "$t/root2"
mount "${L2}p1" "$t/esp"; cp "$t/initrd.orig" "$t/esp/initrd-mobian"
fill=$(( $(df -P -B1 "$t/esp" | awk 'NR == 2 {print $4}') - 2 * $(stat -c %s "$t/initrd.orig") - 1048576 ))
[ $fill -le 0 ] || head -c $fill /dev/zero > "$t/esp/filler"
umount "$t/esp"
hook "$t/root2"
esp "$L2"
[ "$(cat "$t/rc")" = 1 ] && grep -q 'needed' "$t/hook.out" && ok "exit 1, says how much is needed" || bad "exit $(cat "$t/rc")"
[ "$(sha "$t/espro/initrd-mobian")" = "$ORIG" ] && [ ! -e "$t/espro/initrd-mobian.vibeos-prev" ] && [ ! -e "$t/espro/initrd-mobian.new" ] &&
	ok "the ESP's files as they were" || bad "the ESP changed: $(ls "$t/espro")"
esp_done

echo "== 6. a root with no ESP beside it: nothing to do"
mkdir -p "$t/root3"; mount -t tmpfs tmpfs "$t/root3"; root "$t/root3"
hook "$t/root3"
[ "$(cat "$t/rc")" = 0 ] && grep -q 'nothing to do' "$t/hook.out" && ok "exit 0, nothing to do" || bad "exit $(cat "$t/rc")"

echo "== 7. build-device.sh's step on an esp.img (mtools)"
B=$t/build; mkdir -p "$B/W/boot" "$B/O/tmp" "$B/P"
mkfs.vfat -C -S 4096 -n pmOS_boot "$B/W/boot/esp.img" 65536 > /dev/null
mcopy -i "$B/W/boot/esp.img" "$t/initrd.orig" ::/initrd-mobian
root "$B/P"
sed -n '/^if \[ \$DEV = poco \]; then$/,/^fi$/p' "$I/build-device.sh" | grep -q 'vibeos-initrd-theme' || bad "build-device.sh's ESP step not found"
{ echo 'set -eu'; echo 'log() { echo "build-device: $*"; }'
  sed -n '/^if \[ \$DEV = poco \]; then$/,/^fi$/p' "$I/build-device.sh"; } > "$B/step.sh"
(DEV=poco W=$B/W O=$B/O P=$B/P T=$I sh -c '. "$1"' sh "$B/step.sh") > "$B/out" 2>&1 && echo 0 > "$t/rc" || echo $? > "$t/rc"
sed 's/^/    | /' "$B/out"
mcopy -n -i "$B/W/boot/esp.img" ::/initrd-mobian "$B/back"
[ "$(cat "$t/rc")" = 0 ] && "$TOOL" --root "$B/P" --check "$B/back" > /dev/null && ok "esp.img's initrd-mobian has the vibeos theme" ||
	bad "the build step (exit $(cat "$t/rc"))"
grep -q 'ESP initrd-mobian: changed: theme .* -> vibeos' "$B/out" && ok "it logs the change" || bad "no log line"

echo "esp-splash-test: $fail failed"
[ $fail = 0 ]
