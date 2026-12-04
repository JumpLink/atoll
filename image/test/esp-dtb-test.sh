#!/bin/sh
# esp-dtb-test.sh [OLD_DTBS]: poco/vibeos-esp-dtb, the release's device trees put on an upgraded POCO's ESP, on a
# loop disk laid out as the POCO's "linux" partition (a GPT of 4096-byte sectors: a FAT ESP labelled pmOS_boot, an
# ext4 root labelled vibeos; losetup -P as its initramfs does), with made-up device trees (random bytes: the tool
# goes by sums, never by content). OLD_DTBS: a folder with real older POCO device trees (sm7150-xiaomi-surya-*.dtb),
# each of which poco/esp-dtb-replaces must name. Run as root, in a mount namespace of its own (it starts one);
# nothing outside its temporary folder is touched.
#   the tool finds the ESP beside the root and swaps both device trees (the old ones beside them as .vibeos-prev,
#   the first ones on the root, the mark for the next start), touches nothing else on the ESP, leaves nothing mounted
#   or half-written (and tidies what an interrupted run left); a second run changes nothing; --boot-check waits for
#   the next start, keeps them when a sound card comes up and puts the old ones back when none does; --restore puts
#   them back and holds them back from later runs until --apply; an ESP file it does not know stays; no room, a
#   damaged package file and a failed write change nothing (exit 1); nor does a phone running another kernel than the
#   device trees are for (exit 0); a root with no ESP beside it is not an error;
#   and poco/esp-dtb-replaces is well formed.
set -eu
[ "$(id -u)" = 0 ] || { echo "run as root (sudo)" >&2; exit 1; }
[ -n "${ESP_TEST_NS:-}" ] || exec env ESP_TEST_NS=1 unshare --mount --propagation private sh "$0" "$@"
export PATH=/usr/sbin:/usr/bin:/sbin:/bin
here=$(cd "$(dirname "$0")" && pwd); I=$(dirname "$here")
TOOL=$I/poco/vibeos-esp-dtb; REPL=$I/poco/esp-dtb-replaces
t=$(mktemp -d "${TMPDIR:-/tmp}/esp-dtb.XXXXXX")
cleanup() {
	for m in $(findmnt -n -l -o TARGET | grep -F "$t/" | sort -r); do umount "$m" 2> /dev/null || true; done
	for l in $(cat "$t/loops" 2> /dev/null); do losetup -d "$l" 2> /dev/null || true; done
	rm -rf "${t:?}"
}
trap cleanup EXIT
fail=0
ok() { echo "ok: $*"; }
bad() { echo "FAIL: $*"; fail=$((fail + 1)); }
sha() { sha256sum < "$1" | cut -d' ' -f1; }
H=sm7150-xiaomi-surya-huaxing.dtb; TM=sm7150-xiaomi-surya-tianma.dtb

echo "== 0. poco/esp-dtb-replaces"
n=0
while read -r s nm rest; do
	case $s in '#'* | '') continue ;; esac
	n=$((n + 1))
	echo "$s" | grep -qx '[0-9a-f]\{64\}' && { [ "$nm" = $H ] || [ "$nm" = $TM ]; } && [ -n "$rest" ] ||
		bad "esp-dtb-replaces line $n: '$s $nm $rest'"
done < "$REPL"
[ $n -ge 2 ] && ok "esp-dtb-replaces: $n sums, each a sha256, a POCO device tree's name and where it came from" || bad "esp-dtb-replaces: $n lines"
[ "$(grep -v '^#' "$REPL" | grep . | cut -c1-64 | sort | uniq -d)" = "" ] && ok "no sum twice" || bad "a sum twice"
if [ -n "${1:-}" ]; then
	for f in "$1"/sm7150-xiaomi-surya-*.dtb; do
		grep -q "^$(sha "$f")  $(basename "$f") " "$REPL" && ok "OLD_DTBS: $(basename "$f") ($(sha "$f" | cut -c1-16)) is named" ||
			bad "OLD_DTBS: $(basename "$f") ($(sha "$f" | cut -c1-16)) is not in esp-dtb-replaces"
	done
fi

# the package's data and the older device trees
D=$t/data; mkdir -p "$D/qcom" "$t/old"
for x in $H $TM; do
	head -c 106000 /dev/urandom > "$D/qcom/$x"
	head -c 105900 /dev/urandom > "$t/old/$x"
	echo "$(sha "$D/qcom/$x")  $x" >> "$D/SHA256SUMS"
	echo "$(sha "$t/old/$x")  $x  the test's older one" >> "$D/replaces"
done
echo 7.2.15-surya > "$D/kernel"
head -c 106000 /dev/urandom > "$t/unknown.dtb"

# the disk: GPT, 4096-byte sectors, ESP + root, as the POCO's "linux" partition
truncate -s 136M "$t/poco.img"
L=$(losetup -b 4096 -f --show "$t/poco.img")
printf 'label: gpt\nsize=64MiB, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name=esp\ntype=0FC63DAF-8483-4772-8E79-3D69D8477DE4, name=root\n' |
	sfdisk -q --no-reread --no-tell-kernel "$L" > /dev/null
losetup -d "$L"
L=$(losetup -P -b 4096 -f --show "$t/poco.img")
echo "$L" >> "$t/loops"
udevadm settle 2> /dev/null || true
mkfs.vfat -n pmOS_boot "${L}p1" > /dev/null
mkfs.ext4 -q -L vibeos "${L}p2"
udevadm settle 2> /dev/null || true
mkdir -p "$t/root" "$t/espro" "$t/esp" "$t/asound-none" "$t/asound-card/card0" "$t/tmp"
mount "${L}p2" "$t/root"
mount "${L}p1" "$t/esp"
mkdir -p "$t/esp/dtb/qcom" "$t/esp/loader/entries"
cp "$t/old/$H" "$t/old/$TM" "$t/esp/dtb/qcom/"
head -c 300000 /dev/urandom > "$t/esp/vmlinuz-mobian"; head -c 200000 /dev/urandom > "$t/esp/initrd-mobian"
printf 'linux /vmlinuz-mobian\ninitrd /initrd-mobian\n' > "$t/esp/loader/entries/mobian.conf"
head -c 1000 /dev/urandom > "$t/esp/dtb/qcom/$H.new"		# an interrupted run's
(cd "$t/esp" && find vmlinuz-mobian initrd-mobian loader -type f | LC_ALL=C sort | xargs sha256sum) > "$t/others"
umount "$t/esp"
S=$t/root/var/lib/vibeos/device

# run [ARGS]: the tool as the postinst (or the check unit) runs it; BOOT: this start's id, CARDS: /proc/asound
BOOT=start-1; CARDS=$t/asound-card; WAIT=180; KERNEL=7.2.15-surya
run() {
	env VIBEOS_ESP_DTB_DIR="$D" VIBEOS_ESP_ROOTMNT="$t/root" VIBEOS_ESP_STATE="$S" VIBEOS_ESP_LOCK="$t/lock" VIBEOS_ESP_KERNEL="$KERNEL" \
		VIBEOS_ESP_MNTDIR="$t" VIBEOS_ESP_ASOUND="$CARDS" VIBEOS_ESP_BOOT_ID="$BOOT" VIBEOS_ESP_DTB_WAIT="$WAIT" \
		TMPDIR="$t/tmp" "$TOOL" "$@" > "$t/out" 2>&1 && echo 0 > "$t/rc" || echo $? > "$t/rc"
	sed 's/^/    | /' "$t/out"
}
rc() { [ "$(cat "$t/rc")" = "$1" ] && ok "exit $1" || bad "exit $(cat "$t/rc"), not $1"; }
esp() { mount -o ro "${L}p1" "$t/espro"; }
esp_done() { umount "$t/espro"; }
# is H_WHAT T_WHAT: the ESP's two device trees are "new" (the package's), "old", or "unknown"
is() {
	esp
	for p in "$H:$1" "$TM:$2"; do
		x=${p%%:*} w=${p#*:}
		case $w in new) want=$D/qcom/$x ;; old) want=$t/old/$x ;; unknown) want=$t/unknown.dtb ;; esac
		cmp -s "$t/espro/dtb/qcom/$x" "$want" && ok "$x on the ESP: the $w one" || bad "$x on the ESP is not the $w one"
	done
	esp_done
}
clean() {
	esp
	[ -z "$(ls "$t/espro/dtb/qcom" | grep -E '\.new$|\.tmp$')" ] && ok "nothing half-written on the ESP" ||
		bad "left on the ESP: $(ls "$t/espro/dtb/qcom")"
	esp_done
	[ -z "$(findmnt -n -S "${L}p1")" ] && ok "the ESP is not left mounted" || bad "the ESP is still mounted"
	[ -z "$(ls -d "$t"/vibeos-esp.* 2> /dev/null)" ] && ok "no mount point left" || bad "left: $(ls -d "$t"/vibeos-esp.*)"
}

echo "== 1a. a phone running another kernel: nothing changes"
KERNEL=7.2.10-surya
run
rc 0
grep -q 'these device trees are for kernel 7.2.15-surya, this phone runs 7.2.10-surya' "$t/out" && ok "it says why" || bad "no reason given"
is old old
[ ! -e "$S/esp-dtb-pending" ] && ok "no mark" || bad "a mark was left"
KERNEL=7.2.15-surya

echo "== 1. an upgraded POCO: both device trees swapped"
run
rc 0
is new new
esp
cmp -s "$t/espro/dtb/qcom/$H.vibeos-prev" "$t/old/$H" && cmp -s "$t/espro/dtb/qcom/$TM.vibeos-prev" "$t/old/$TM" &&
	ok "the old ones beside them as .vibeos-prev" || bad ".vibeos-prev"
(cd "$t/espro" && sha256sum -c --quiet "$t/others") && ok "the kernel, the initrd and the boot entry untouched" || bad "other ESP files changed"
esp_done
cmp -s "$S/esp-dtb-original/$H" "$t/old/$H" && cmp -s "$S/esp-dtb-original/$TM" "$t/old/$TM" && ok "the root keeps the first ones" ||
	bad "esp-dtb-original"
grep -qx 'boot=start-1' "$S/esp-dtb-pending" && grep -qx "swapped=$H $TM" "$S/esp-dtb-pending" &&
	ok "the mark for the next start: this start's id, both names" || bad "esp-dtb-pending: $(cat "$S/esp-dtb-pending" 2> /dev/null)"
clean

echo "== 2. a second run changes nothing"
esp; m0=$(stat -c %Y.%s "$t/espro/dtb/qcom/$H"); esp_done
sleep 2
run
rc 0
esp; m1=$(stat -c %Y.%s "$t/espro/dtb/qcom/$H"); esp_done
[ "$m0" = "$m1" ] && ok "the ESP's $H not written again" || bad "$H written again ($m0, $m1)"
is new new

echo "== 3. --boot-check in the start that swapped them: left for the next one"
run --boot-check
rc 0
[ -f "$S/esp-dtb-pending" ] && ok "the mark stays" || bad "the mark went"

echo "== 4. --boot-check in the next start, with a sound card: they stay"
BOOT=start-2
run --boot-check
rc 0
[ ! -e "$S/esp-dtb-pending" ] && ok "the mark went" || bad "the mark stays"
is new new
run --boot-check
rc 0
[ ! -s "$t/out" ] && ok "with no mark, --boot-check says nothing" || bad "--boot-check without a mark: $(cat "$t/out")"

echo "== 5. --restore, held back, --apply"
run --restore
rc 0
is old old
[ -f "$S/esp-dtb-held" ] && cmp -s "$S/esp-dtb-held" "$D/SHA256SUMS" && ok "held back (esp-dtb-held: these sums)" || bad "esp-dtb-held"
clean
run
rc 0
grep -q 'held back' "$t/out" && ok "a later run says they are held back" || bad "no 'held back' said"
is old old
BOOT=start-3
run --apply
rc 0
is new new
[ ! -e "$S/esp-dtb-held" ] && ok "the hold let go" || bad "esp-dtb-held still there"
grep -qx 'boot=start-3' "$S/esp-dtb-pending" && ok "a new mark for the next start" || bad "esp-dtb-pending"
cmp -s "$S/esp-dtb-original/$H" "$t/old/$H" && ok "the root still keeps the first ones" || bad "esp-dtb-original changed"

echo "== 6. --boot-check in the next start, no sound card: the old ones back"
BOOT=start-4; CARDS=$t/asound-none; WAIT=1
run --boot-check
rc 0
grep -q 'no sound card' "$t/out" && ok "it says why" || bad "no reason given"
is old old
[ -f "$S/esp-dtb-held" ] && [ ! -e "$S/esp-dtb-pending" ] && ok "held back, the mark gone" || bad "hold or mark"
clean
CARDS=$t/asound-card; WAIT=180

echo "== 7. an ESP file it does not know stays"
mount "${L}p1" "$t/esp"; cp "$t/unknown.dtb" "$t/esp/dtb/qcom/$TM"; umount "$t/esp"
run --apply
rc 0
grep -q "$TM on the ESP is not one this package replaces" "$t/out" && ok "it says so" || bad "nothing said about $TM"
is new unknown

echo "== 8. no room on the ESP: nothing changes"
mount "${L}p1" "$t/esp"; cp "$t/old/$H" "$t/old/$TM" "$t/esp/dtb/qcom/"; rm -f "$t/esp/dtb/qcom/"*.vibeos-prev
free=$(df -P -B1 "$t/esp" | awk 'NR == 2 {print $4}')
fallocate -l $((free - 2097152)) "$t/esp/filler" 2> /dev/null || head -c $((free - 2097152)) /dev/zero > "$t/esp/filler"
umount "$t/esp"
rm -f "$S/esp-dtb-pending" "$S/esp-dtb-held"
run
rc 1
is old old
clean
[ ! -e "$S/esp-dtb-pending" ] && ok "no mark" || bad "a mark was left"
mount "${L}p1" "$t/esp"; rm -f "$t/esp/filler"; umount "$t/esp"

echo "== 9. a damaged package file: nothing changes"
cp -a "$D" "$t/data-ok"; printf 'x' >> "$D/qcom/$TM"
run
rc 1
grep -q "the package's $TM is not the one SHA256SUMS names" "$t/out" && ok "it says which" || bad "not said"
is old old
rm -rf "${D:?}"; mv "$t/data-ok" "$D"

echo "== 10. a write that fails: nothing U-Boot loads changes"
mount "${L}p1" "$t/esp"; mkdir "$t/esp/dtb/qcom/$TM.new"; umount "$t/esp"
run
rc 1
is old old
[ ! -e "$S/esp-dtb-pending" ] && ok "no mark" || bad "a mark was left"
esp; [ ! -e "$t/espro/dtb/qcom/$H.new" ] && ok "no $H.new left" || bad "$H.new left"; esp_done
mount "${L}p1" "$t/esp"; rm -rf "$t/esp/dtb/qcom/$TM.new"; umount "$t/esp"

echo "== 11. an ESP given as a folder (mounted already)"
mount "${L}p1" "$t/esp"
run "$t/esp"
rc 0
umount "$t/esp"
is new new

echo "== 12. a root with no ESP beside it"
mkdir -p "$t/tmproot"; mount -t tmpfs none "$t/tmproot"
env VIBEOS_ESP_DTB_DIR="$D" VIBEOS_ESP_ROOTMNT="$t/tmproot" VIBEOS_ESP_STATE="$t/tmproot/state" VIBEOS_ESP_LOCK="$t/lock" VIBEOS_ESP_KERNEL=7.2.15-surya \
	VIBEOS_ESP_MNTDIR="$t" "$TOOL" > "$t/out" 2>&1 && echo 0 > "$t/rc" || echo $? > "$t/rc"
sed 's/^/    | /' "$t/out"
rc 0
grep -q 'nothing to do' "$t/out" && ok "nothing to do" || bad "not 'nothing to do'"
umount "$t/tmproot"

echo
[ $fail = 0 ] && echo "esp-dtb-test: all passed" || echo "esp-dtb-test: $fail FAILED"
[ $fail = 0 ]
