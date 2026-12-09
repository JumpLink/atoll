#!/bin/bash
# zip-test-poco.sh SYSZIP DEVZIP CASE: the VibeOS system zip, then the POCO X3 NFC's device zip, as adb sideload runs
# them (one recovery session, one /tmp), in a chroot of the POCO's own LineageOS recovery ramdisk (work/test/rpoco:
# nura/test/recovery-chroot.py with LineageOS 22.2 surya 20261102's recovery.img; mksh and toybox under qemu-user),
# each zip run by its own update-binary and updater-script, on two fake UFS LUNs shaped like a POCO's (sparse files,
# loop devices with 4096-byte sectors, every partition at the phone's own blocks):
#   sda  ssd persist misc keystore frp minidump cust recovery vbmeta_system metadata cache exaid gsort ffu super
#        userdata (userdata last, to the last usable LBA), its table as a real POCO's (test/gpt-poco.py): 32 entries
#        in one sector at LBA 2, then 3 sectors of zeros; the backup's entries right behind the last usable sector,
#        3 sectors of zeros, its header in the last
#   sde  vbmeta dtbo boot
# getprop answers ro.product.device=surya. /data (ext4 here; f2fs on the phone) and /metadata are mounted from dm
# devices over their partitions, as recovery has them. The installers must read no key on a POCO.
#   CASE  stock     LineageOS as installed, no "linux": userdata becomes "linux", with its own GPT (ESP + root)
#                   and the root; then the ESP, dtbo and vbmeta (LineageOS 20261102's: here they start as other
#                   bytes) and U-Boot to boot. Recovery is not touched
#         existing  an earlier VibeOS's layout: userdata (Android's data, kept) and a "linux" of 40 GiB behind it
#                   carrying the k22 GPT (ESP 480 MiB, root 10 GiB) with an old root; dtbo and vbmeta LineageOS
#                   20261102's already, recovery the k22 zip's U-Boot. The table and userdata stay as they are, the
#                   root and the ESP are replaced, U-Boot goes to boot, and the device zip says recovery needs
#                   LineageOS's again
#         again     stock, then a restart (both LUNs attached again: by-name from the new table) and both zips
#                   again: the existing path on the layout stock made, nothing in the tables changes, dtbo, vbmeta
#                   and boot hold the zip's already
#         rc3       stock, but the GPT tool's whole ends with exit 3 after writing the table (what it does when
#                   BLKPG fails): the system zip stops with the restart message; a restart, both zips again: the
#                   "linux" without a GPT of its own gets one, then as stock
#         devonly   stock, then a restart and the device zip NEWDEV (environment) alone, as on a phone already on
#                   VibeOS: a file in /home/user and a NetworkManager connection planted in between must stay as
#                   they were; the root gets NEWDEV's payload and debs, the ESP its esp.img (the loader entry
#                   checked for fsck.repair=yes when NEWDEV's has it); dtbo, vbmeta there already
#         abort     existing, but part 1's loop device is read-only, so its write fails (as every loop device's did
#                   on a POCO while SELinux was enforcing): the system zip stops at part 1 with its loop devices let
#                   go and SELinux as it found it; a restart, both zips again: as existing
# zip-test-poco.sh ZIP full CASE: the POCO's one-zip install (build-zips.sh full poco, vibeos-VERSION-poco.zip), alone
# in each session, no question. dtbo and vbmeta are LineageOS 22.2-20261102's before it (POCO_LOS: a folder with that
# build's dtbo.img and vbmeta.img, the ones the zip's sums name; the release's poco/boot has them), the zip writes
# neither; recovery is LineageOS's (here random) and stays. Besides the root, the ESP and U-Boot in boot as above,
# the partition table from before it (sda's primary GPT and backup, the way back) must be kept 4 MiB into "linux",
# in the root (/var/lib/vibeos/install) and in the ESP (vibeos/), each byte for byte as the harness read it before;
# and the two dd lines of its gpt-before.txt, run last with recovery's own dd in its chroot, must put sda's table
# back as it was (sfdisk --verify). misc holds recovery's bootloader message from each session's start ("boot-recovery",
# as LineageOS's recovery writes it when it starts; the rest of misc random): a one-zip that ran to its end must leave
# its command, status and recovery fields (misc's first 832 bytes) zeros, as its last step before the restart, and
# the rest of misc as it was; one that stopped, misc as it was
#   CASE  stock     userdata becomes "linux" (whole), as in the system zip's stock
#         existing  userdata (Android's data) and an earlier VibeOS's "linux" of 40 GiB behind it: both go, "linux"
#                   is userdata's to the end (whole); the copy kept is of the table with both
#         again     stock, then a restart and the zip again: the existing "linux", the copy found in it and kept
#                   again; a file in /home/user and a NetworkManager connection planted in between are gone
#         rc3       stock, the GPT tool's whole ending with exit 3: the zip stops ("install this zip again"); after
#                   a restart the "linux" with no GPT of its own gets one, and the copy written before the table is
#                   found in it
#         abort     stock, part 1 unreadable: the zip stops at part 1; after a restart, the zip again (existing)
#         refused   stock, but dtbo another build's (here random): the zip refuses, pointing at INSTALL-poco.txt,
#                   before anything is changed
# SELinux as on the phone: LineageOS recovery's kernel domain is enforcing, and a loop device then fails every read and
# write ("avc: denied { use } ... tclass=fd"). Here /t/selinux-enforce stands for /sys/fs/selinux/enforce (1 at
# every session start), and the test copies' losetup refuses to set up a loop device while it says 1: every such
# attempt is a failure. After each zip, SELinux must be enforcing again.
# The test copies differ from the real zips in: vibeos-part (a wrapper around an x86-64 static build of the same
# source, image/src/s10e-part.c, logging every call: qemu-user does not pass BLKPG), lines of vibeos-lib.sh (BY: the
# fake by-name links; SEF: the fake SELinux switch; pmsg: /t/pmsg0, not the host's /dev, where it would be made as a
# file), and in the device zip's (one-zip's) updater-script the device check and the final restart. The chroot's PATH
# starts with /t/bin: getprop, getevent, losetup and unzip there (part 1 of a zip that streams its parts fails in
# CASE abort). A zip from 2026-12-07 on: its memory log checked too (zip-test-full.sh memcheck); a one-zip's root:
# its divert lists and the system's directories (fullroot). Run it as
# root in a mount namespace of its own (sudo unshare -m --propagation private bash zip-test-poco.sh ...), so that no
# service starting meanwhile copies its mounts. Touches only work/test/poco-*, work/test/rpoco-CASE and its own loop
# and dm devices. One case at a time: the installers pick a free loop device by themselves (as on a phone, where
# nothing else does), and two cases at once can pick the same one ("losetup: ... Device or resource busy").
set -u
export PATH=$PATH:/usr/sbin:/sbin
T=$(cd "$(dirname "$0")/.." && pwd)
[ ! -f "$T/local.conf" ] || . "$T/local.conf"
O=${VIBEOS_OUT:?set VIBEOS_OUT (image/local.conf): the directory builds, work files and logs go to}
W=$O/work/test
[ $# = 3 ] || { echo "usage: zip-test-poco.sh SYSZIP DEVZIP stock|existing|again|rc3|abort|devonly, or: zip-test-poco.sh ZIP full stock|existing|again|rc3|abort|refused" >&2; exit 2; }
SYSZIP=$(realpath $1) CASE=$3 FULL=
if [ "$2" = full ]; then
	FULL=1 DEVZIP=$SYSZIP
	case $CASE in stock|existing|again|rc3|abort|refused) ;; *) echo "full: CASE stock | existing | again | rc3 | abort | refused" >&2; exit 2 ;; esac
	LOS=$(realpath ${POCO_LOS:?full: set POCO_LOS, a folder with the dtbo.img and vbmeta.img of LineageOS 22.2-20261102 for surya})
	PRE=$CASE; case $CASE in abort|refused) PRE=stock ;; esac	# the layout it starts from
else
	DEVZIP=$(realpath $2)
	case $CASE in stock|existing|again|rc3|abort|devonly) ;; *) echo "CASE: stock | existing | again | rc3 | abort | devonly" >&2; exit 2 ;; esac
	PRE=$CASE; [ $CASE != abort ] || PRE=existing	# the layout it starts from and ends with
	[ $CASE != devonly ] || { PRE=stock; NEWDEV=$(realpath ${NEWDEV:?devonly: set NEWDEV, the device zip for the second session}); }
fi
# a zip whose installer streams the root's parts with recovery's unzip (2026-12-07 on): CASE abort fails that unzip
STREAM=; unzip -p $SYSZIP install.sh 2>/dev/null | grep -qF 'unzip -p "$ZIP" rootfs.img.' && STREAM=1
[ "$(id -u)" = 0 ] || { echo "run it as root, in a mount namespace of its own" >&2; exit 2; }
[ -d $W/rpoco/system/bin ] || { echo "no $W/rpoco: nura/test/recovery-chroot.py LINEAGEOS-SURYA-recovery.img $W/rpoco" >&2; exit 1; }
F=$W/poco-$CASE
R=$W/rpoco-$CASE
[ -d $R ] || { cp -a $W/rpoco $R.new && rm -rf $R.new/tmp/* $R.new/sideload $R.new/t && mv $R.new $R; } || exit 1
DA=$F/sda.img DE=$F/sde.img
FAILS=0
ok() { echo "  ok: $*"; }
bad() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }
SUDO=
. "$T/test/zip-test-full.sh"
LA= LE= WATCH=
VTD=vpdata$$ VTM=vpmeta$$	# dm names of this run only
inchroot() { for p in /proc/[0-9]*; do case "$(readlink $p/root 2>/dev/null)" in "$R"|"$R"/*) echo ${p#/proc/} ;; esac; done; }
pa() { echo ${LA}p$1; }
pe() { echo ${LE}p$1; }
# NUMBER:NAME:START:SIZE, in 4 KiB blocks: a POCO X3 NFC's sda and sde
SDA="1:ssd:6:2 2:persist:8:8192 3:misc:8200:256 4:keystore:8456:128 5:frp:8584:128 6:minidump:8712:32768
7:cust:41480:262144 8:recovery:303624:32768 9:vbmeta_system:336392:16 10:metadata:336408:4096 11:cache:340504:98304
12:exaid:438808:98304 13:gsort:537112:4096 14:ffu:541208:2048 15:super:543256:2097152 16:userdata:2640408:27479523"
SDE="1:vbmeta:6:16 2:dtbo:22:6144 3:boot:6166:32768"
UD=16 MD=10 RC=8
end_session() {
	set +e
	[ -n "$WATCH" ] && kill $WATCH 2>/dev/null; WATCH=
	for k in $(inchroot); do kill -9 $k 2>/dev/null; done
	sleep 1
	for m in $R/tmp/vibeos-mnt $R/data $R/metadata; do mountpoint -q $m && umount $m; done
	for m in $VTD $VTM; do dmsetup remove $m 2>/dev/null; done
	for l in $(losetup -a 2>/dev/null | grep -F -e "($R/" -e "($F/" -e "(${LA:-/none}p" -e "(${LE:-/none}p" | cut -d: -f1); do
		[ $l = "$LA" ] || [ $l = "$LE" ] || losetup -d $l 2>/dev/null	# not the fake LUNs themselves
	done
	mountpoint -q $R/proc/sys/vm && umount $R/proc/sys/vm
	for m in dev sys proc; do mountpoint -q $R/$m && umount $R/$m; done
	mountpoint -q $R/tmp && { cp $R/tmp/vibeos.prop $F/vibeos.prop.$1 2>/dev/null; umount $R/tmp; }
	set -u
}
detach() {
	[ -n "$LA" ] && losetup -d $LA; [ -n "$LE" ] && losetup -d $LE
	LA= LE=
}
cleanup() {
	end_session last
	detach
	rm -f $DA $DE $R/sideload/sys.zip $R/sideload/dev.zip $R/sideload/dev2.zip
	[ -z "${SUDO_UID:-}" ] || chown -R $SUDO_UID:${SUDO_GID:-$SUDO_UID} $F $R/t 2>/dev/null
}
trap cleanup EXIT
echo "==== $(basename $SYSZIP)$([ -n "$FULL" ] && echo ' (one-zip)' || echo " + $(basename $DEVZIP)") case=$CASE (POCO X3 NFC-shaped disks)"
rm -rf $F; mkdir -p $F
# ---- the GPT tool, built here from the source the zip's was built from
gcc -static -Os -std=gnu11 -o $F/vibeos-part-x86 $T/src/s10e-part.c || { echo "cannot build the GPT tool" >&2; exit 1; }
# ---- the disks
table_in() {	# SPEC: an sfdisk script
	echo "label: gpt"; echo "first-lba: 6"
	for x in $1; do IFS=: read n name start size <<< "$x"
		t=0FC63DAF-8483-4772-8E79-3D69D8477DE4; [ $name = userdata ] && t=1B81E7E6-F50D-419B-A739-AAD6D89E2AB4
		echo "start=$start, size=$size, type=$t, name=$name"
	done
}
truncate -s $((30119936 * 4096)) $DA; truncate -s $((39003 * 4096)) $DE
python3 -I $T/test/gpt-poco.py $DA || { echo "gpt-poco.py sda failed" >&2; exit 1; }
table_in "$SDE" | sfdisk -q --sector-size 4096 $DE > /dev/null 2>&1 || { echo "sfdisk sde failed" >&2; exit 1; }
LAST=$(sfdisk --sector-size 4096 -d $DA | sed -n 's/^last-lba: *//p')
[ "$LAST" = 30119930 ] && [ "$(sfdisk --sector-size 4096 -d $DA | grep -c 'name=')" = 16 ] || { echo "sda: last usable $LAST, not the POCO's" >&2; exit 1; }
# sda's table where a real POCO has it: the primary (MBR, header, entries) in blocks 0-2, the backup's entries and
# header in 30119931-30119935 (the 3 between them zeros), as gpt_save must keep them
gptf() { od -An -tu4 -j $(($2 * 4096 + $3)) -N 4 $1 | tr -d ' '; }	# DISK BLOCK OFFSET: a 32-bit field
GPC=$((2 + ($(gptf $DA 1 80) * $(gptf $DA 1 84) + 4095) / 4096)) GALT=$(gptf $DA 1 32)
GBE=$(gptf $DA $GALT 72); GBC=$((GALT - GBE + 1))
[ "$GPC $GBE $GBC $GALT" = "3 30119931 5 30119935" ] || { echo "sda: table at 0-$GPC and $GBE+$GBC, not the POCO's" >&2; exit 1; }
[ $PRE = existing ] && { $F/vibeos-part-x86 --sector-size 4096 apply $DA 40 | tail -n1 | sed 's/^/  pre: /'; }
attach() {
	LA=$(losetup -f --show -P --sector-size 4096 $DA) && LE=$(losetup -f --show -P --sector-size 4096 $DE) || exit 1
	case $LA$LE in /dev/loop[0-9]*/dev/loop[0-9]*) ;; *) echo "losetup gave $LA $LE" >&2; exit 1 ;; esac
	udevadm settle; sleep 1
}
attach
LA0=$LA	# (the loop device the sessions start with: a one-zip's gpt-before.txt names it)
echo "  (disks: sda $LA, sde $LE)"
U0=$(sfdisk -d $LA | sed -n "s|^$(pa $UD) : start= *\([0-9]*\), size= *\([0-9]*\).*|\1 \2|p")
case $PRE:$U0 in existing:2640408\ *|*:"2640408 27479523") ;; *) echo "sda: userdata at $U0, not the POCO's blocks" >&2; exit 1 ;; esac
[ $PRE != existing ] || [ "$(sfdisk -d $LA | sed -n "s|^$(pa 17) : start= *\([0-9]*\), size= *\([0-9]*\).*name=\"linux\".*|\1 \2|p")" = "19633920 10486011" ] ||
	{ echo "sda: no linux at 19633920-30119930 (a real POCO's, 2026-12-07)" >&2; exit 1; }
for x in $SDA; do n=${x%%:*}; case $n in $UD|$MD) continue ;; esac; dd if=/dev/urandom of=$(pa $n) bs=1M count=4 status=none 2>/dev/null; done
for x in $SDE; do dd if=/dev/urandom of=$(pe ${x%%:*}) bs=1M status=none 2>/dev/null; done
X=$F/x; mkdir -p $X
if [ $PRE = existing ]; then
	# what the 0.1.1 zip left: the k22 image's GPT in linux (#17), its old root and ESP; dtbo and vbmeta LineageOS
	# 20261102's (vbmeta padded with zeros, as fastboot leaves it), recovery the k22 zip's U-Boot
	LX=17
	printf 'label: gpt\nstart=2048, size=122880, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name=primary\nstart=124928, size=2621440, type=B921B045-1DF0-41C3-AF44-4C6F280D3FAE, name=primary\n' |
		sfdisk -q $(pa $LX) > /dev/null 2>&1 || { echo "sfdisk linux failed" >&2; exit 1; }
	dd if=/dev/urandom of=$(pa $LX) bs=4096 seek=2048 count=122880 conv=notrunc status=none
	OR=$(losetup -f --show -o $((124928 * 4096)) --sizelimit $((2621440 * 4096)) $(pa $LX)) &&
		mkfs.ext4 -q -F -L vibeos $OR && mkdir -p $X/m && mount $OR $X/m && echo old > $X/m/old-root-marker && umount $X/m &&
		losetup -d $OR || { echo "no old root" >&2; exit 1; }
	mkfs.ext4 -q -F -E nodiscard $(pa $UD) && mount $(pa $UD) $X/m && mkdir -p $X/m/media/0 && echo android > $X/m/android-marker &&
		umount $X/m || { echo "no Android data" >&2; exit 1; }
	if [ -z "$FULL" ]; then
		unzip -p $DEVZIP dtbo.img | dd of=$(pe 2) bs=1M conv=fsync status=none
		dd if=/dev/zero of=$(pe 1) bs=4096 count=16 status=none; unzip -p $DEVZIP vbmeta.img | dd of=$(pe 1) conv=notrunc,fsync status=none
		unzip -p ${POCO_K22_ZIP:?set POCO_K22_ZIP: the 0.1.1 zip, its recovery-uboot.img} recovery-uboot.img | dd of=$(pa $RC) bs=1M conv=fsync status=none
	else
		dd if=/dev/urandom of=$(pa $RC) bs=1M status=none 2>/dev/null	# LineageOS recovery (it sideloads), here random
	fi
	sfdisk -d $(pa $LX) | grep -v -E '^(label-id|device|unit|sector-size):' | sed "s|^$(pa $LX)p|n|" | sed -E 's/, uuid=[0-9A-F-]+//' > $F/nested-before.txt
else
	LX=$UD
	dd if=/dev/urandom of=$(pa $RC) bs=1M status=none 2>/dev/null	# LineageOS recovery, here random
fi
if [ -n "$FULL" ]; then
	# LineageOS 22.2-20261102's dtbo and vbmeta (vbmeta padded with zeros), flashed with fastboot before the one-zip
	# (INSTALL-poco.txt); CASE refused: dtbo another build's (the random bytes above)
	for x in dtbo vbmeta; do
		set -- $(unzip -p $SYSZIP device-sums.txt | grep "^$x ")
		[ $# = 3 ] && [ "$(head -c $2 $LOS/$x.img | sha256sum | cut -d' ' -f1)" = "$3" ] ||
			{ echo "$LOS/$x.img is not the $x the zip's sums name" >&2; exit 2; }
	done
	[ $CASE = refused ] || dd if=$LOS/dtbo.img of=$(pe 2) bs=1M conv=fsync status=none
	dd if=/dev/zero of=$(pe 1) bs=4096 count=16 status=none; dd if=$LOS/vbmeta.img of=$(pe 1) conv=notrunc,fsync status=none
fi
sync; blockdev --flushbufs $LA; blockdev --flushbufs $LE
# a one-zip: sda's table as it is now, the protective MBR, primary header and entries (blocks 0-2) and the backup
# entries and header (the last 5 blocks, the zeros between them too), which it must keep for the way back
[ -z "$FULL" ] || { dd if=$LA bs=4096 count=$GPC status=none; dd if=$LA bs=4096 skip=$GBE count=$GBC status=none; } > $F/gpt-orig.bin
sumof() { head -c ${2:-8388608} $1 | sha256sum | cut -d' ' -f1; }
# misc as LineageOS's recovery leaves it from its start: "boot-recovery" in the bootloader message's command (32
# bytes), its status (32) empty, "recovery\n" in its recovery field (768); its stage, reserved and the rest of misc
# as they were (here random). Each session starts so (start_session)
MI=3
bcb_put() {
	{ printf boot-recovery; head -c 51 /dev/zero; printf 'recovery\n'; head -c 759 /dev/zero; } |
		dd of=$(pa $MI) bs=832 count=1 iflag=fullblock conv=notrunc,fsync status=none || { echo "harness: misc not written" >&2; exit 1; }
}
bcb_put
[ "$(head -c 13 $(pa $MI))" = boot-recovery ] && [ "$(head -c 832 $(pa $MI) | tr -d '\000')" = "boot-recoveryrecovery" ] ||
	{ echo "harness: misc does not hold recovery's message" >&2; exit 1; }
MI0=$( { head -c 832 /dev/zero; tail -c +833 $(pa $MI); } | head -c 8388608 | sha256sum | cut -d' ' -f1)	# misc, its message cleared
declare -A BEFORE
for x in $SDA; do n=${x%%:*}; case $n in $UD|$MD) continue ;; esac; BEFORE[a$n]=$(sumof $(pa $n)); done
BEFORE[rc]=$(sumof $(pa $RC) 134217728)
for x in $SDE; do n=${x%%:*}; BEFORE[e$n]=$(sumof $(pe $n) 134217728); done
table() { sfdisk -d $LA | grep -v -E '^(label-id|device|unit|first-lba|last-lba|sector-size):' | sed "s|^${LA}p|sda|"; }
table > $F/table-before.txt
# ---- the test copies of the zips (made once per zip, kept beside the work dirs)
redirect_lib() {
	python3 -I - $1 <<'EOF'
import sys
p=sys.argv[1]; s=open(p).read()
a='\t\t[ -e "$b/$n" ] && { BY=$b; break 2; }\n\tdone\ndone\n'
assert s.count(a)==1; s=s.replace(a,a+'BY=/t/by-name\n')
a='SEF=/sys/fs/selinux/enforce\n'
assert s.count(a)<=1; s=s.replace(a,'SEF=/t/selinux-enforce\n')	# none: a zip from before the switch
a='\techo "$_pl" > /dev/pmsg0 2>/dev/null\n'
assert s.count(a)<=1; s=s.replace(a,'\techo "$_pl" > /t/pmsg0 2>/dev/null\n'); open(p,'w').write(s)	# none: a zip from before it
EOF
}
# a device zip's updater-script (or a one-zip's): no device check, no restart at the end
redirect_script() {
	sed -i -e 's#^assert(.*#assert("x" == "x" ||#' \
		-e 's#^\( *\)run_program("/system/bin/setprop", "sys.powerctl", "reboot");$#\1run_program("/system/bin/echo", "TEST: here recovery would restart");#' $1
	grep -q '^assert("x" == "x" ||' $1 && ! grep -q setprop $1 || { echo "updater-script not redirected" >&2; exit 1; }
}
# (the key: the zip and the harness's redirections, v2 with pmsg's)
TZ=$W/poco-zips-$(echo "$SYSZIP $(stat -c '%s %Y' $SYSZIP) v3${FULL:+ full}" | md5sum | cut -c1-8)
TD=$W/poco-zips-dev-$(echo "$DEVZIP $(stat -c '%s %Y' $DEVZIP) v2" | md5sum | cut -c1-8)
mkdir -p $TZ	# (TD: devcopy makes it)
exec 9> $TZ.lock; flock 9
if [ ! -s $TZ/sys.zip ]; then
	echo "  (making the test copy of the $([ -n "$FULL" ] && echo one-zip || echo 'system zip'))"
	rm -rf $TZ/sys; mkdir -p $TZ/sys
	(cd $TZ/sys && unzip -q -o $SYSZIP vibeos-lib.sh) && redirect_lib $TZ/sys/vibeos-lib.sh || exit 1
	cat > $TZ/sys/vibeos-part <<'EOF'
#!/system/bin/sh
# the harness's GPT tool: the x86-64 static build of vibeos-part; with /t/rc3, "whole" ends as it does when BLKPG
# fails (the table written, exit 3); every call's exit code goes to /t/vp.log
/t/bin/vibeos-part-x86 "$@"; rc=$?
if [ $rc = 0 ] && [ "$1" = whole ] && [ -e /t/rc3 ]; then
	rm -f /t/rc3
	echo "GPT written, but BLKPG resize of partition 16 failed: Device or resource busy (reboot to see the new table)" >&2
	rc=3
fi
echo "$* rc=$rc" >> /t/vp.log
exit $rc
EOF
	ZX=
	if [ -n "$FULL" ]; then
		(cd $TZ/sys && unzip -q -o $SYSZIP META-INF/com/google/android/updater-script) || exit 1
		redirect_script $TZ/sys/META-INF/com/google/android/updater-script
		ZX=META-INF/com/google/android/updater-script
	fi
	cp $SYSZIP $TZ/sys.zip.new && (cd $TZ/sys && zip -q $TZ/sys.zip.new vibeos-lib.sh vibeos-part $ZX) && mv $TZ/sys.zip.new $TZ/sys.zip || exit 1
fi
flock -u 9
devcopy() {	# ZIP: the test copy of a device zip, TD/dev.zip
	TD=$W/poco-zips-dev-$(echo "$1 $(stat -c '%s %Y' $1) v2" | md5sum | cut -c1-8)
	mkdir -p $TD
	exec 9> $TD.lock; flock 9
	if [ ! -s $TD/dev.zip ]; then
		echo "  (making the test copy of $(basename $1))"
		rm -rf $TD/dev; mkdir -p $TD/dev
		(cd $TD/dev && unzip -q -o $1 vibeos-lib.sh META-INF/com/google/android/updater-script) && redirect_lib $TD/dev/vibeos-lib.sh || exit 1
		redirect_script $TD/dev/META-INF/com/google/android/updater-script
		cp $1 $TD/dev.zip.new && (cd $TD/dev && zip -q -0 $TD/dev.zip.new vibeos-lib.sh META-INF/com/google/android/updater-script) &&
			mv $TD/dev.zip.new $TD/dev.zip || exit 1
	fi
	flock -u 9; exec 9>&-
}
mkdir -p $R/sideload
ln -f $TZ/sys.zip $R/sideload/sys.zip || exit 1
[ -n "$FULL" ] || { devcopy $DEVZIP; ln -f $TD/dev.zip $R/sideload/dev.zip || exit 1; }
[ $CASE != devonly ] || { devcopy $NEWDEV; ln -f $TD/dev.zip $R/sideload/dev2.zip || exit 1; }
mkdir -p $R/t/bin $R/t/by-name
cp $F/vibeos-part-x86 $R/t/bin/vibeos-part-x86
cat > $R/t/bin/getprop <<'EOF'
#!/system/bin/sh
case "${1:-}" in
ro.product.device|ro.build.product) echo surya ;;
*) echo ;;
esac
EOF
# no key may be read on a POCO: every call is logged, and none is answered
cat > $R/t/bin/getevent <<'EOF'
#!/system/bin/sh
echo "getevent $*" >> /t/getevent.log
exec sleep 1000
EOF
# SELinux enforcing: no loop device (see the top); /t/abort1: part 1's loop device (offset 0) read-only
cat > $R/t/bin/losetup <<'EOF'
#!/system/bin/sh
case " $* " in *" -d "*|*" -a "*|" -f ") exec /system/bin/losetup "$@" ;; esac
if [ "$(cat /t/selinux-enforce 2>/dev/null)" != 0 ]; then
	echo "losetup $* (SELinux enforcing)" >> /t/se.log
	echo "losetup: harness: SELinux is enforcing, this loop device would fail every read and write" >&2
	exit 1
fi
if [ -e /t/abort1 ] && [ "$1" = -o ] && [ "$2" = 0 ]; then rm -f /t/abort1; exec /system/bin/losetup -r "$@"; fi
exec /system/bin/losetup "$@"
EOF
# /t/abort1z (CASE abort, a zip that streams its parts): part 1's unzip gives 1 MiB, then fails, as a package that
# cannot be read on
cat > $R/t/bin/unzip <<'EOF'
#!/system/bin/sh
case " $* " in
*" rootfs.img.0 "*)
	if [ -e /t/abort1z ]; then
		rm -f /t/abort1z
		/system/bin/unzip "$@" | head -c 1048576
		echo "unzip: harness: rootfs.img.0 cannot be read on" >&2
		exit 1
	fi ;;
esac
exec /system/bin/unzip "$@"
EOF
chmod 755 $R/t/bin/*
: > $R/t/vp.log; : > $R/t/getevent.log; : > $R/t/se.log; rm -f $R/t/rc3 $R/t/abort1 $R/t/abort1z $R/t/pmsg0
# dm2 NAME DEV: a dm device over DEV in two linear halves, split at a 4 KiB boundary (the LUNs' logical block size)
dm2() { local n=$(blockdev --getsz $2) h; h=$((n / 16 * 8)); printf '0 %s linear %s 0\n%s %s linear %s %s\n' $h $2 $h $((n - h)) $2 $h | dmsetup create $1; }
# ---- a recovery session: by-name as ueventd made it at boot, /data and /metadata mounted, a fresh /tmp
start_session() {
	bcb_put		# LineageOS's recovery, starting
	rm -rf $R/t/by-name/*
	for l in $LA $LE; do
		sfdisk -d $l | sed -n 's|^\(/dev/[^ ]*\) :.*name="\([^"]*\)".*|\1 \2|p' | while read d n; do ln -sfn $d $R/t/by-name/$n; done
	done
	if [ -e $R/t/by-name/userdata ]; then
		dm2 $VTD $(pa $UD) && udevadm settle && { [ -n "$(blkid -o value -s TYPE /dev/mapper/$VTD)" ] || mkfs.ext4 -q -F -E nodiscard /dev/mapper/$VTD; } &&
			mount /dev/mapper/$VTD $R/data && mkdir -p $R/data/media/0 || { echo "harness: no /data on $VTD" >&2; exit 1; }
		echo "  (harness: /data on $VTD)"
	fi
	dm2 $VTM $(pa $MD) && udevadm settle && { [ -n "$(blkid -o value -s TYPE /dev/mapper/$VTM)" ] || mkfs.ext4 -q -F /dev/mapper/$VTM; } &&
		mount /dev/mapper/$VTM $R/metadata || { echo "harness: no /metadata on $VTM" >&2; exit 1; }
	# a phone's unmount lets go of the partition; here the dm device would hold it, so it goes once the installer has
	# unmounted its file system
	( for m in data:$VTD metadata:$VTM; do
		dmsetup info ${m#*:} > /dev/null 2>&1 || continue
		until ! mountpoint -q $R/${m%%:*}; do sleep 0.2; done
		until dmsetup remove ${m#*:} 2>/dev/null; do sleep 0.2; done
		blockdev --flushbufs $(pa $( [ ${m%%:*} = data ] && echo $UD || echo $MD))
		echo "  (harness: ${m%%:*} unmounted by the installer, ${m#*:} released)"
	  done ) &
	WATCH=$!
	mount -t tmpfs -o size=3g,mode=1777 tmpfs $R/tmp
	echo 1 > $R/t/selinux-enforce	# a fresh boot of recovery: enforcing
	unzip -p $SYSZIP META-INF/com/google/android/update-binary > $R/tmp/update-binary; chmod 755 $R/tmp/update-binary
	for m in proc sys dev; do mount --bind /$m $R/$m; mount --make-rslave $R/$m; done
	# /proc/sys/vm a tmpfs of its own: the installer's vm settings and drop_caches (install.sh prepare, flush) stay in
	# the test (zip-test.sh)
	mount -t tmpfs -o size=64k,mode=755 vtvm $R/proc/sys/vm || exit 2
	for kv in dirty_background_ratio=5 dirty_background_bytes=0 dirty_ratio=20 dirty_bytes=0 min_free_kbytes=9193 drop_caches=0; do
		echo ${kv#*=} > $R/proc/sys/vm/${kv%%=*}; done
	echo "  (by-name: $(ls $R/t/by-name | tr '\n' ' '))"
}
run() {	# ZIP LABEL
	T0=$SECONDS
	chroot $R /system/bin/sh -c "cd /tmp && PATH=/t/bin:/system/bin exec /tmp/update-binary 3 1 /sideload/$1" 2>$F/$2.err | cat > $F/$2.screen
	RC1=${PIPESTATUS[0]}
	echo "  $2: update-binary exit $RC1 after $((SECONDS - T0)) s; screen:"
	sed -n 's/^ui_print \?//p' $F/$2.screen | grep -v -E '^-+$' | sed 's/^/  | /' | tail -n 24
	grep -v -E 'linker|realpath|^$' $F/$2.err | tail -n 6 | sed 's/^/  stderr: /'
	return $RC1
}
prop() { grep "^$1=" $R/tmp/vibeos.prop 2>/dev/null | tail -n1 | cut -d= -f2-; }
leftover() {
	for k in $(inchroot); do
		case "$(tr '\0' ' ' < /proc/$k/cmdline)" in *"sleep 1000"*) ;; *) bad "left a process: $(tr '\0' ' ' < /proc/$k/cmdline)" ;; esac
		kill -9 $k
	done
}
screen() { sed -n 's/^ui_print \?//p' $F/$1.screen; }
vmback() {	# LABEL: after a zip, the vm settings as recovery had them (install.sh prepare caps them; finish, abort, die)
	local v="$(cat $R/proc/sys/vm/dirty_ratio) $(cat $R/proc/sys/vm/dirty_background_ratio) $(cat $R/proc/sys/vm/min_free_kbytes)"
	[ "$v" = "20 5 9193" ] && [ ! -e $R/tmp/vibeos-vm.saved ] && ok "$1: vm settings put back" ||
		bad "$1: vm settings now (dirty_ratio, dirty_background_ratio, min_free_kbytes): $v$([ ! -e $R/tmp/vibeos-vm.saved ] || echo ', saved copy left')"
}
se_check() {	# LABEL: after a zip, SELinux enforcing again and no mode kept for later
	[ "$(cat $R/t/selinux-enforce)" = 1 ] && [ ! -e $R/tmp/vibeos-selinux ] && ok "$1: SELinux enforcing again" ||
		bad "$1: SELinux left at '$(cat $R/t/selinux-enforce)'$( [ ! -e $R/tmp/vibeos-selinux ] || echo ', its mode kept in /tmp')"
}
both() {	# LABEL: the system zip, then the device zip, in the session running (a one-zip: it alone)
	run sys.zip system$1; SRC=$?
	echo "  prop: $(tr '\n' ' ' < $R/tmp/vibeos.prop)"
	[ $SRC = 0 ] && ok "$ZN succeeded" || bad "$ZN failed: $(grep '^error=' $R/tmp/vibeos.prop)"
	screen system$1 | grep -q '^  SELinux permissive while VibeOS is written' && ok "$ZN: says SELinux is permissive meanwhile" ||
		bad "$ZN: no SELinux line"
	se_check "$ZN"
	vmback "$ZN"
	[ $SRC != 0 ] || memcheck system$1 $SYSZIP $R/tmp
	DRC=-
	if [ -n "$FULL" ]; then DRC=$SRC
	elif [ $SRC = 0 ]; then
		run dev.zip device$1; DRC=$?
		[ $DRC = 0 ] && ok "device zip succeeded" || bad "device zip failed: $(grep '^error=' $R/tmp/vibeos.prop)"
		screen device$1 | grep -q '^  SELinux permissive while VibeOS is written' && ok "device zip: says SELinux is permissive meanwhile" ||
			bad "device zip: no SELinux line"
		se_check "device zip"
		vmback "device zip"
	fi
	echo "  vibeos-part calls: $(tr '\n' ';' < $R/t/vp.log)"
}
# ---- session 1
ZN="system zip"; [ -z "$FULL" ] || ZN="the one-zip"
[ $CASE = rc3 ] && touch $R/t/rc3
start_session
if [ $CASE = refused ]; then
	run sys.zip system1; SRC=$?
	echo "  prop: $(tr '\n' ' ' < $R/tmp/vibeos.prop)"
	[ $SRC != 0 ] && grep -q '^error=the dtbo partition is not LineageOS 22.2-20261102.*INSTALL-poco.txt.*Nothing was changed' $R/tmp/vibeos.prop &&
		ok "refused: dtbo is not LineageOS 22.2-20261102's, see INSTALL-poco.txt; nothing was changed" || bad "not refused (exit $SRC): $(grep '^error=' $R/tmp/vibeos.prop)"
	[ ! -s $R/t/vp.log ] && ok "the GPT tool did not run" || bad "GPT tool calls: $(tr '\n' ';' < $R/t/vp.log)"
	[ "$(cat $R/t/selinux-enforce)" = 1 ] && [ ! -s $R/t/se.log ] && ok "SELinux enforcing, no loop device tried" || bad "SELinux or loop devices touched"
	leftover
	end_session end
	for p in $LA $LE ${LA}p* ${LE}p*; do blockdev --flushbufs $p; done
	table > $F/table-after.txt
	cmp -s $F/table-before.txt $F/table-after.txt && ok "the table as it was" || bad "sda table: $(diff $F/table-before.txt $F/table-after.txt | tr '\n' ' ')"
	F0=$FAILS
	for x in $SDA; do n=${x%%:*}; case $n in $UD|$MD) continue ;; esac; [ "$(sumof $(pa $n))" = "${BEFORE[a$n]}" ] || bad "sda$n changed"; done
	[ "$(sumof $(pa $RC) 134217728)" = "${BEFORE[rc]}" ] || bad "recovery changed"
	for x in $SDE; do n=${x%%:*}; [ "$(sumof $(pe $n) 134217728)" = "${BEFORE[e$n]}" ] || bad "sde$n changed"; done
	[ $FAILS = $F0 ] && ok "every partition as it was (recovery, vbmeta, dtbo, boot among them)"
	echo "== $FAILS failures"
	exit $((FAILS > 0))
elif [ $CASE = rc3 ]; then
	run sys.zip system1; SRC=$?
	echo "  prop: $(tr '\n' ' ' < $R/tmp/vibeos.prop)"
	[ $SRC != 0 ] && grep -q -E 'restart into recovery and install (this zip )?again' $R/tmp/vibeos.prop &&
		ok "$ZN stopped on exit 3 with the restart message" || bad "$ZN on exit 3: rc $SRC, $(grep '^error=' $R/tmp/vibeos.prop)"
	grep -q '^whole .* rc=3$' $R/t/vp.log && ok "the GPT tool's whole exited 3 (forced)" || bad "no forced exit 3"
	se_check "stopped $ZN"
	vmback "stopped $ZN"
	leftover
	echo "  -- restart: both LUNs attached again, by-name from the new table"
	end_session s1
	detach; attach
	: > $R/t/vp.log
	start_session
	both 2
	grep -q '^nest .* 480 rc=0$' $R/t/vp.log && ok "linux without its own GPT got one (nest)" || bad "no nest call"
	! grep -q -E '^(plan-whole|whole) ' $R/t/vp.log && ok "no second whole" || bad "whole ran again"
elif [ $CASE = abort ]; then
	AB=$R/t/abort1${STREAM:+z}; touch $AB
	run sys.zip system1; SRC=$?
	echo "  prop: $(tr '\n' ' ' < $R/tmp/vibeos.prop)"
	[ ! -e $AB ] && ok "part 1's $([ -n "$STREAM" ] && echo 'unzip failed after 1 MiB' || echo 'loop device was made read-only')" ||
		bad "part 1 was not written as expected"
	[ $SRC != 0 ] && grep -q -E 'could not write part 1 of|cannot (read|write) part 1 ' $F/system1.screen $F/system1.err &&
		ok "$ZN stopped at part 1: $(grep -h -o -E -m1 '(could not write|cannot (read|write)) part 1 [^:]*' $F/system1.err | head -n1)" || bad "$ZN with part 1 unwritable: rc $SRC"
	se_check "stopped $ZN"
	vmback "stopped $ZN"
	n=$(losetup -a | grep -c -F -e "($R/" -e "(${LA}p")
	[ $n = 0 ] && ok "its loop devices let go before it stopped" || bad "$n of its loop devices still attached"
	leftover
	echo "  -- restart: both LUNs attached again; both zips again"
	end_session s1
	detach; attach
	: > $R/t/vp.log
	start_session
	both 2
else
	both 1
fi
# the root inside linux, read-write (between sessions): RW
root_rw() {
	local NL s
	NL=$(losetup -f --show -b 4096 $(pa $LX)) || return 1
	set -- $(sfdisk -d $NL 2>/dev/null | sed -n "s|^${NL}p2 : start= *\([0-9]*\), size= *\([0-9]*\).*|\1 \2|p") 0 0
	losetup -d $NL
	[ $1 != 0 ] && RW=$(losetup -f --show -o $(($1 * 4096)) --sizelimit $(($2 * 4096)) $(pa $LX))
}
marks() {	# the planted files and two of the system's, with owner, mode and content, from the root mounted at $X/m
	(cd $X/m && for f in home/user/vibeos-test-marker etc/NetworkManager/system-connections/vibeos-test.nmconnection \
		etc/vibeos/installed-to etc/vibeos/system-image; do echo "$f $(stat -c '%u:%g %a' $f) $(sha256sum < $f | cut -d' ' -f1)"; done)
}
if [ -n "$FULL" ]; then EXP_MODE=whole; case $CASE in rc3|abort) EXP_MODE=existing ;; esac
else EXP_MODE=whole; case $PRE in existing|rc3) EXP_MODE=existing ;; esac; fi
[ "$(prop mode)" = $EXP_MODE ] && [ "$(prop kind)" = nested ] && [ "$(prop name)" = linux ] && ok "mode $EXP_MODE, kind nested, name linux" ||
	bad "prop: mode '$(prop mode)' kind '$(prop kind)' name '$(prop name)'"
S1=system1; D1=device1; case $CASE in rc3|abort) S1=system2 D1=device2 ;; esac
[ -z "$FULL" ] || D1=$S1
# what the GPT tool did: a one-zip over an earlier "linux" behind userdata takes the whole storage as on a stock
# POCO; the one-zip again after its abort finds "linux" with its own GPT already
TC=$PRE; [ -z "$FULL" ] || case $CASE in existing) TC=stock ;; abort) TC=existing ;; esac
case $TC in
stock|again) grep -q '^plan-whole .* rc=0$' $R/t/vp.log && grep -q '^whole .* rc=0$' $R/t/vp.log && grep -q '^nest .* 480 rc=0$' $R/t/vp.log &&
		ok "GPT tool: plan-whole, whole, nest" || bad "GPT tool calls: $(tr '\n' ';' < $R/t/vp.log)"
	screen $S1 | grep -q 'ERASED' && ok "the $ZN says Android's data is erased" || bad "no erase notice"
	[ -z "$FULL" ] || [ $CASE != existing ] || { screen $S1 | grep -q "The earlier VibeOS partition 'linux' behind it goes too." &&
		ok "the one-zip says the earlier VibeOS partition behind userdata goes too" || bad "no word of the earlier linux"; } ;;
existing) [ ! -s $R/t/vp.log ] && ok "the GPT tool did not run" || bad "GPT tool calls: $(tr '\n' ';' < $R/t/vp.log)"
	if [ -n "$FULL" ]; then
		screen $S1 | grep -q "VibeOS goes into the partition 'linux' of an earlier install" && ok "the one-zip: into the linux of the earlier run" || bad "no notice"
	else
		screen $S1 | grep -q "of an earlier install" && screen $S1 | grep -q "Android's data stays as it is" &&
			ok "the system zip says it replaces the earlier install's system, and Android's data stays" || bad "no notice"
	fi ;;
esac
if [ "${DRC:-}" = 0 ] && [ -n "$FULL" ]; then
	screen $D1 | grep -q "dtbo and vbmeta are LineageOS 22.2-20261102's" && ! screen $D1 | grep -q -E 'dtbo to dtbo|vbmeta to vbmeta' &&
		ok "dtbo and vbmeta found LineageOS 22.2-20261102's, and not written" || bad "dtbo/vbmeta: $(screen $D1 | grep -E 'dtbo|vbmeta' | tr '\n' ';')"
	! screen $D1 | grep -q NOTE && ok "no recovery note" || bad "a recovery note on a LineageOS recovery"
	screen $D1 | grep -q "U-Boot to boot" && ok "U-Boot written to boot" || bad "U-Boot not written"
elif [ "${DRC:-}" = 0 ]; then
	case $PRE in
	existing)
		screen $D1 | grep -q "dtbo in dtbo: there already" && screen $D1 | grep -q "vbmeta in vbmeta: there already" &&
			ok "dtbo and vbmeta: there already, not written" || bad "dtbo/vbmeta written"
		screen $D1 | grep -q 'NOTE: recovery still holds the earlier U-Boot' && ok "the note: LineageOS's recovery goes back by hand" || bad "no recovery note" ;;
	*)
		screen $D1 | grep -q "dtbo to dtbo" && screen $D1 | grep -q "vbmeta to vbmeta" && ok "dtbo and vbmeta written" || bad "dtbo/vbmeta not written"
		! screen $D1 | grep -q NOTE && ok "no recovery note" || bad "a recovery note on a LineageOS recovery" ;;
	esac
	screen $D1 | grep -q "U-Boot to boot" && ok "U-Boot written to boot" || bad "U-Boot not written"
fi
leftover
if [ $CASE = again ]; then
	echo "  -- restart: both LUNs attached again, by-name from the new table; $([ -n "$FULL" ] && echo 'the zip' || echo 'both zips') again"
	end_session s1
	if [ -n "$FULL" ]; then
		# a file in /home/user and a NetworkManager connection, which the same zip again must not leave
		mkdir -p $X/m
		if [ "${DRC:-}" = 0 ] && root_rw && mount -t ext4 $RW $X/m; then
			echo "vibeos test file $$" > $X/m/home/user/vibeos-test-marker
			printf '[connection]\nid=vibeos-test\ntype=wifi\n\n[wifi]\nssid=vibeos-test\n' > $X/m/etc/NetworkManager/system-connections/vibeos-test.nmconnection
			umount $X/m; losetup -d $RW
			echo "  planted: home/user/vibeos-test-marker, a NetworkManager connection"
		else
			bad "again: no installed root to plant files in"
		fi
	fi
	table > $F/table-mid.txt
	detach; attach
	: > $R/t/vp.log
	start_session
	both 2
	[ "$(prop mode)" = existing ] && ok "second run: the existing partition, no question" || bad "second run: mode '$(prop mode)'"
	EXP_MODE=existing	# what the root says now
	if [ -n "$FULL" ]; then
		screen system2 | grep -q "The partition table from before VibeOS is still kept in 'linux' (sha256 $(sha256sum < $F/gpt-orig.bin | cut -c1-16)\.\.\.)" &&
			ok "second run: the table from before found in linux" || bad "second run: $(screen system2 | grep -i 'partition table' | tr '\n' ';')"
	else
		screen system2 | grep -qx "No other partition is changed." && ok "second run: no Android data named (there is none)" ||
			bad "second run: $(screen system2 | grep 'No other partition')"
	fi
	[ ! -s $R/t/vp.log ] && ok "second run: the GPT tool did not run" || bad "second run: GPT tool calls"
	if [ "${DRC:-}" = 0 ]; then
		D2=device2 K=3; [ -z "$FULL" ] || D2=system2 K=1
		[ "$(screen $D2 | grep -c ': there already')" = $K ] && ok "second run: $([ $K = 3 ] && echo 'dtbo, vbmeta and ')U-Boot there already" ||
			bad "second run wrote: $(screen $D2 | grep ' to ' | tr '\n' ';')"
	fi
	leftover
fi
if [ $CASE = devonly ]; then
	echo "  -- restart; then $(basename $NEWDEV) alone, over the system session 1 installed"
	end_session s1
	mkdir -p $X/m
	if [ "${DRC:-}" = 0 ] && root_rw && mount -t ext4 $RW $X/m; then
		echo "vibeos test file $$" > $X/m/home/user/vibeos-test-marker
		chown 1000:1000 $X/m/home/user/vibeos-test-marker; chmod 600 $X/m/home/user/vibeos-test-marker
		printf '[connection]\nid=vibeos-test\ntype=wifi\n\n[wifi]\nssid=vibeos-test\n' > $X/m/etc/NetworkManager/system-connections/vibeos-test.nmconnection
		chmod 600 $X/m/etc/NetworkManager/system-connections/vibeos-test.nmconnection
		marks > $F/marks-before.txt
		umount $X/m; losetup -d $RW
		echo "  planted: home/user/vibeos-test-marker, a NetworkManager connection"
	else
		bad "devonly: no installed root to plant files in"
	fi
	detach; attach
	: > $R/t/vp.log
	start_session
	run dev2.zip device2; DRC=$?
	echo "  prop: $(tr '\n' ' ' < $R/tmp/vibeos.prop)"
	[ $DRC = 0 ] && ok "devonly: the device zip alone succeeded" || bad "devonly: device zip failed: $(grep '^error=' $R/tmp/vibeos.prop)"
	screen device2 | grep -q '^  SELinux permissive while VibeOS is written' && ok "devonly: says SELinux is permissive meanwhile" || bad "devonly: no SELinux line"
	se_check "devonly device zip"
	screen device2 | grep -q "dtbo in dtbo: there already" && screen device2 | grep -q "vbmeta in vbmeta: there already" &&
		ok "devonly: dtbo and vbmeta there already" || bad "devonly: dtbo/vbmeta: $(screen device2 | grep -E 'dtbo|vbmeta' | tr '\n' ';')"
	echo "  devonly: $(screen device2 | grep -E 'U-Boot' | tr '\n' ';')"
	! screen device2 | grep -q NOTE && ok "devonly: no recovery note" || bad "devonly: a recovery note on a LineageOS recovery"
	[ ! -s $R/t/vp.log ] && ok "devonly: the GPT tool did not run" || bad "devonly: GPT tool calls: $(tr '\n' ';' < $R/t/vp.log)"
	leftover
	D1=device2; DEVZIP=$NEWDEV	# the checks below: against the new zip
fi
[ ! -s $R/t/getevent.log ] && ok "no key read" || bad "keys were read: $(tr '\n' ';' < $R/t/getevent.log)"
[ ! -s $R/t/se.log ] && ok "no loop device set up while SELinux was enforcing" || bad "loop devices while enforcing: $(tr '\n' ';' < $R/t/se.log)"
BYN=$(ls $R/t/by-name | tr '\n' ' ')
end_session end
# ---- checks from the host (each partition's own cache dropped: /data went through a dm device over it)
for p in $LA $LE ${LA}p* ${LE}p*; do blockdev --flushbufs $p; done
grep -i -E '([0-9a-f]{2}:){5}[0-9a-f]{2}|imei|serial' $F/*.screen && bad "an identifier on the screen" || ok "no identifiers on the screen"
grep -q '"sys.powerctl", "reboot");' <(unzip -p $DEVZIP META-INF/com/google/android/updater-script) &&
	! unzip -p $DEVZIP META-INF/com/google/android/updater-script | grep -q 'reboot,recovery' &&
	ok "the $([ -n "$FULL" ] && echo one-zip || echo 'device zip') restarts plainly (not into recovery)" || bad "the zip's restart"
[ -z "$FULL" ] || LX=$UD	# a one-zip's "linux": userdata's place, to the end
table > $F/table-after.txt
if [ $PRE = existing ] && [ -z "$FULL" ]; then
	cmp -s $F/table-before.txt $F/table-after.txt && ok "sda table unchanged" || bad "sda table: $(diff $F/table-before.txt $F/table-after.txt | tr '\n' ' ')"
else
	# userdata becomes linux (a one-zip over an earlier linux behind userdata: that one, #17, goes)
	D=$(diff $F/table-before.txt $F/table-after.txt | grep '^>' | cut -c3-)
	G=$(diff $F/table-before.txt $F/table-after.txt | grep '^<' | cut -c3- | cut -d' ' -f1 | tr '\n' ' ')
	GW="sda$UD "; [ $PRE != existing ] || GW="sda$UD sda17 "
	[ "$(echo "$D" | grep -c .)" = 1 ] && [ "$G" = "$GW" ] && echo "$D" | grep -q "^sda$UD .*name=\"linux\"" &&
		echo "$D" | grep -q 'type=0FC63DAF-8483-4772-8E79-3D69D8477DE4' &&
		ok "sda: only #$UD changed, userdata -> linux (Linux type)$([ $PRE != existing ] || echo ', the earlier linux #17 gone')" ||
		bad "sda table: $(diff $F/table-before.txt $F/table-after.txt | tr '\n' ' ')"
	set -- $(echo "$D" | sed -n 's/.*start= *\([0-9]*\), size= *\([0-9]*\).*/\1 \2/p') 0 0
	[ $1 = 2640408 ] && [ $(($1 + $2 - 1)) = $LAST ] && ok "linux: userdata's blocks, to the last usable LBA ($LAST)" || bad "linux at $1 +$2"
	[ $CASE != again ] || { cmp -s $F/table-mid.txt $F/table-after.txt && ok "second run: sda table unchanged" || bad "second run changed the table"; }
fi
sfdisk --verify $LA > $F/verify.txt 2>&1 && ok "sda GPT verifies (primary and backup)" || bad "sfdisk --verify: $(tr '\n' ' ' < $F/verify.txt)"
# a one-zip that ran to its end: its last step cleared recovery's message in misc, nothing else of misc
MC=; [ -z "$FULL" ] || [ "${DRC:-}" != 0 ] || MC=1
if [ -n "$MC" ]; then
	[ "$(head -c 832 $(pa $MI) | tr -d '\000' | wc -c)" = 0 ] && [ "$(sumof $(pa $MI))" = "$MI0" ] &&
		ok "misc: recovery's bootloader message (command, status, recovery) cleared, the rest of misc as it was" ||
		bad "misc: command '$(head -c 32 $(pa $MI) | tr -d '\000')', the first 832 bytes $(head -c 832 $(pa $MI) | tr -d '\000' | wc -c) not zero, the rest $([ "$(sumof $(pa $MI))" = "$MI0" ] && echo 'as it was' || echo changed)"
	# (the updater's own last line, "script succeeded", left out)
	screen $D1 | grep -v '^script succeeded' | tail -n 2 | head -n 1 | grep -q "^  misc: recovery's bootloader message cleared, so the restart starts VibeOS$" &&
		screen $D1 | grep -v '^script succeeded' | tail -n 1 | grep -q 'Restarting\.$' && grep -q '^TEST: here recovery would restart' $F/$D1.screen &&
		ok "the one-zip's last step: misc cleared, then the restart" || bad "the end of the screen: $(screen $D1 | tail -n 3 | tr '\n' ';')"
fi
F0=$FAILS
for x in $SDA; do n=${x%%:*}; case $n in $UD|$MD|$LX) continue ;; esac
	[ -n "$MC" ] && [ $n = $MI ] && continue
	[ "$(sumof $(pa $n))" = "${BEFORE[a$n]}" ] || bad "sda$n ($(echo $x | cut -d: -f2)) changed"; done
[ "$(sumof $(pa $RC) 134217728)" = "${BEFORE[rc]}" ] || bad "recovery changed"
[ $FAILS = $F0 ] && ok "sda1-15 untouched (persist, $([ -n "$MC" ] && echo 'misc behind its message' || echo 'misc, its boot-recovery still there'), recovery, super among them; metadata below)"
e2fsck -fn $(pa $MD) > /dev/null 2>&1 && ok "metadata: still a clean ext4 (mounted and unmounted, as recovery does)" || bad "metadata"
if [ $PRE = existing ] && [ -z "$FULL" ]; then
	mkdir -p $X/m && mount -o ro $(pa $UD) $X/m && { [ "$(cat $X/m/android-marker)" = android ] && ok "userdata: Android's data still there" ||
		bad "userdata: the marker is gone"; umount $X/m; } || bad "userdata does not mount"
	e2fsck -fn $(pa $UD) > /dev/null 2>&1 && ok "userdata: a clean ext4" || bad "userdata does not check"
fi
same() {	# PARTITION FILE-IN-ZIP: the partition is that file, the rest zeros
	local b=$(unzip -p $DEVZIP $2 | wc -c)
	[ "$(head -c $b $1 | sha256sum)" = "$(unzip -p $DEVZIP $2 | sha256sum)" ] && [ "$(tail -c +$((b + 1)) $1 | tr -d '\000' | wc -c)" = 0 ]
}
if [ "${DRC:-}" = 0 ] && [ -n "$FULL" ]; then
	[ "$(sumof $(pe 1) 134217728)" = "${BEFORE[e1]}" ] && [ "$(sumof $(pe 2) 134217728)" = "${BEFORE[e2]}" ] &&
		ok "vbmeta and dtbo byte for byte as before (LineageOS 22.2-20261102's)" || bad "vbmeta/dtbo bytes changed"
	same $(pe 3) boot.img && ok "boot = the zip's boot.img (U-Boot)" || bad "boot"
elif [ "${DRC:-}" = 0 ]; then
	same $(pe 1) vbmeta.img && ok "vbmeta = the zip's vbmeta.img (LineageOS 20261102's), the rest zeros" || bad "vbmeta"
	same $(pe 2) dtbo.img && ok "dtbo = the zip's dtbo.img" || bad "dtbo"
	same $(pe 3) boot.img && ok "boot = the zip's boot.img (U-Boot)" || bad "boot"
	[ $PRE != existing ] || { [ "$(sumof $(pe 1) 134217728)" = "${BEFORE[e1]}" ] && [ "$(sumof $(pe 2) 134217728)" = "${BEFORE[e2]}" ] &&
		ok "vbmeta and dtbo byte for byte as before" || bad "vbmeta/dtbo bytes changed"; }
fi
# the GPT inside linux, and what it holds
NL=$(losetup -f --show -r -b 4096 $(pa $LX)) || { bad "cannot map linux"; NL=; }
if [ -n "$NL" ]; then
	sfdisk -d $NL 2>/dev/null | grep -v -E '^(label-id|device|unit|sector-size):' | sed "s|^${NL}p|n|" | sed -E 's/, uuid=[0-9A-F-]+//' > $F/nested-after.txt
	NB=$(($(blockdev --getsz $NL) / 8))
	if [ $PRE = existing ] && [ -z "$FULL" ]; then
		cmp -s $F/nested-before.txt $F/nested-after.txt && ok "the GPT inside linux unchanged" || bad "nested GPT: $(diff $F/nested-before.txt $F/nested-after.txt | tr '\n' ' ')"
	else
		grep -q '^n1 : start= *2048, size= *122880, type=C12A7328-F81F-11D2-BA4B-00A0C93EC93B, name="primary"$' $F/nested-after.txt &&
			grep -q "^n2 : start= *124928, size= *$((NB - 5 - 124928)), type=B921B045-1DF0-41C3-AF44-4C6F280D3FAE, name=\"primary\"$" $F/nested-after.txt &&
			[ "$(grep -c '^n[0-9]' $F/nested-after.txt)" = 2 ] && ok "inside linux: the k22 layout (ESP 480 MiB at block 2048, root behind it to the end)" ||
			bad "nested GPT: $(tr '\n' ' ' < $F/nested-after.txt)"
		sfdisk --verify $NL > $F/nverify.txt 2>&1 && ok "the GPT inside linux verifies" || bad "nested verify: $(tr '\n' ' ' < $F/nverify.txt)"
	fi
	set -- $(sed -n 's/^n2 : start= *\([0-9]*\), size= *\([0-9]*\).*/\1 \2/p' $F/nested-after.txt) 0 0
	RD=$(losetup -f --show -r -o $(($1 * 4096)) --sizelimit $(($2 * 4096)) $(pa $LX))
	if [ "${DRC:-}" = 0 ]; then
		EB=$(unzip -p $DEVZIP esp.img | wc -c)
		dd if=$(pa $LX) bs=4096 skip=2048 count=$((EB / 4096)) status=none of=$F/esp-after.img
		if [ -z "$FULL" ]; then
			[ "$(sha256sum < $F/esp-after.img)" = "$(unzip -p $DEVZIP esp.img | sha256sum)" ] && ok "the ESP inside linux = esp.img" || bad "ESP"
		else
			# the one-zip adds vibeos/gpt-before.bin and .txt to the ESP it wrote: esp.img's files each the same, those
			# two besides, and a clean FAT
			unzip -p $DEVZIP esp.img > $F/esp-zip.img
			mdir -/ -b -i $F/esp-zip.img ::/ | sort > $F/esp-zip.files; mdir -/ -b -i $F/esp-after.img ::/ | sort > $F/esp-after.files
			n=0; for f in $(grep -v '/$' $F/esp-zip.files); do
				[ "$(mtype -i $F/esp-after.img $f | sha256sum)" = "$(mtype -i $F/esp-zip.img $f | sha256sum)" ] || { n=$((n + 1)); echo "    differs: $f"; }
			done
			[ $n = 0 ] && [ "$(grep -v '^::/vibeos/' $F/esp-after.files)" = "$(cat $F/esp-zip.files)" ] &&
				[ "$(grep '^::/vibeos/' $F/esp-after.files | tr '\n' ' ')" = "::/vibeos/ ::/vibeos/gpt-before.bin ::/vibeos/gpt-before.txt " ] &&
				ok "the ESP inside linux: esp.img's $(grep -vc '/$' $F/esp-zip.files) files, each the same, and vibeos/gpt-before.bin and .txt" ||
				bad "ESP: $n files differ; $(diff $F/esp-zip.files $F/esp-after.files | grep '^[<>]' | tr '\n' ' ')"
			fsck.fat -n $F/esp-after.img > $F/esp-fsck.log 2>&1 && ok "the ESP: a clean FAT" || bad "the ESP: $(tail -n 2 $F/esp-fsck.log | tr '\n' ' ')"
			mtype -i $F/esp-after.img ::/vibeos/gpt-before.bin > $F/esp-gpt.bin 2>/dev/null
			mtype -i $F/esp-after.img ::/vibeos/gpt-before.txt > $F/esp-gpt.txt 2>/dev/null
		fi
		LE_=$(mtype -i $F/esp-after.img ::/loader/entries/mobian.conf 2>/dev/null | grep '^options')
		echo "  loader entry: $(echo "$LE_" | cut -c1-80)..."
		if unzip -p $DEVZIP esp.img > $F/esp-zip.img && mtype -i $F/esp-zip.img ::/loader/entries/mobian.conf 2>/dev/null | grep -q 'fsck.repair=yes'; then
			echo "$LE_" | grep -q ' root=LABEL=vibeos fsck.repair=yes ' && ok "loader entry: root=LABEL=vibeos fsck.repair=yes" || bad "loader entry: no fsck.repair=yes"
		fi
		rm -f $F/esp-after.img $F/esp-zip.img
	fi
	LBL=$(blkid -o value -s LABEL $RD); [ "$LBL" = vibeos ] && ok "root: label vibeos" || bad "root label '$LBL'"
	e2fsck -fn $RD > $F/fsck.log 2>&1 && ok "root: e2fsck -fn clean" || bad "e2fsck: $(tail -n 3 $F/fsck.log)"
	dbg() { debugfs -R "$1" $RD 2>/dev/null; }
	# the root's files for fullroot (zip-test-full.sh)
	rcat() { dbg "cat $1"; }
	rmode() { dbg "stat $1" | sed -n 's/.*Mode: *0*\([0-7][0-7]*\) .*/\1/p' | head -n 1; }
	rtype() { dbg "stat $1" | sed -n 's/.*Type: *\([a-z][a-z]*\) .*/\1/p' | head -n 1; }
	rinfo() { dbg "rdump /var/lib/dpkg/info $1"; }
	IT=$(dbg "cat /etc/vibeos/installed-to" | tr '\n' ' ')
	echo "$IT" | grep -q "kind=nested name=linux mode=$EXP_MODE " && echo "$IT" | grep -q 'device=surya' && ok "installed-to: $IT" || bad "installed-to: '$IT'"
	SVX=$(basename $SYSZIP | sed -n -e 's/^vibeos-system-\([0-9][0-9.]*\)-arm64.*/\1/p' -e 's/^vibeos-\([0-9][0-9.]*[0-9]\)-poco.*/\1/p')
	dbg "cat /etc/vibeos/system-image" | grep -qx "VERSION=1:${SVX:-0.1.3}" && ok "system-image 1:${SVX:-0.1.3}" || bad "system-image"
	dbg "stat /old-root-marker" | grep -q '^Inode:' && bad "the old root's file is still there" || ok "no file of an earlier root"
	if [ "${DRC:-}" = 0 ]; then
		DD=$(dbg "ls /var/lib/vibeos/device/debs" | tr -s ' ' '\n' | grep '\.deb$' | sort | tr '\n' ' ')
		WANT=$(unzip -Z1 $DEVZIP | sed -n 's|^debs/\(.*\.deb\)$|\1|p' | sort | tr '\n' ' ')
		[ "$DD" = "$WANT" ] && ok "debs for the first boot: $(echo $DD | wc -w)" || bad "debs: '$DD' want '$WANT'"
		for d in $DD; do [ "$(dbg "cat /var/lib/vibeos/device/debs/$d" | sha256sum)" = "$(unzip -p $DEVZIP debs/$d | sha256sum)" ] || bad "$d differs"; done
		NP=$(unzip -p $DEVZIP payload.tar | tar -t | grep -v '/$' | wc -l)
		XS=$(unzip -p $DEVZIP payload.tar | tar -t | grep -v '/$' | shuf -n 40 --random-source=<(yes))
		miss=0; for x in $XS; do dbg "stat ${x#.}" | grep -q '^Inode:' || { miss=$((miss + 1)); echo "    missing ${x#.}"; }; done
		[ $miss = 0 ] && ok "payload unpacked (40 of its $NP files looked up)" || bad "$miss payload files missing"
		dbg "stat /lib" | grep -q 'Type: symlink' && ok "/lib is still the usr/lib symlink" || bad "/lib is no symlink any more"
		[ "$(dbg "cat /etc/vibeos/device")" = "device=poco" ] && ok "/etc/vibeos/device" || bad "/etc/vibeos/device: $(dbg "cat /etc/vibeos/device")"
		n=0; for f in /etc/vibeos/android /etc/tmpfiles.d/surya-reboot-linux.conf /usr/local/sbin/surya-boot-android \
			/usr/share/polkit-1/actions/vibeos.surya.boot-android.policy; do dbg "stat $f" | grep -q '^Inode:' && { bad "$f is in the root"; n=1; }; done
		[ $n = 0 ] && ok "no Android entry, no restart into recovery (none of the four files)"
		dbg "ls -l /var/lib/vibeos/device/result" | grep -q result && bad "a result file is there" || ok "no result yet (the first boot writes it)"
	fi
	if [ "${DRC:-}" = 0 ] && [ -n "$FULL" ]; then
		unzip -p $DEVZIP payload.tar > $F/payload.tar
		fullroot poco $F/payload.tar
		rm -f $F/payload.tar
		if [ $CASE = again ]; then
			for f in /home/user/vibeos-test-marker /etc/NetworkManager/system-connections/vibeos-test.nmconnection; do
				dbg "stat $f" | grep -q '^Inode:' && bad "again: $f is still there" || ok "again: $f gone"
			done
		fi
		# the partition table from before (sda's as the harness read it before session 1): 4 MiB into linux (the txt in
		# a 4 KiB block, then the copy), in the root, in the ESP; and what the screen said of it
		GH=$(sha256sum < $F/gpt-orig.bin | cut -d' ' -f1) GB=$(stat -c %s $F/gpt-orig.bin)
		dd if=$(pa $LX) bs=4096 skip=1024 count=1 status=none | tr -d '\000' > $F/gpt-stash.txt
		dd if=$(pa $LX) bs=4096 skip=1025 count=$((GB / 4096)) status=none > $F/gpt-stash.bin
		[ "$(head -n 1 $F/gpt-stash.txt)" = "VIBEOS-GPT-BEFORE 1" ] && [ "$(tail -n 1 $F/gpt-stash.txt)" = END ] &&
			[ "$(grep -E '^(disk|sector|primary|backup|bytes|sha256) ' $F/gpt-stash.txt | tr '\n' ';')" = "disk $LA0;sector 4096;primary 0 $GPC;backup $GBE $GBC;bytes $GB;sha256 $GH;" ] &&
			cmp -s $F/gpt-stash.bin $F/gpt-orig.bin &&
			ok "4 MiB into linux: sda's table from before (blocks 0-$((GPC - 1)) and $GBE-$GALT, $GB bytes, sha256 $(echo $GH | cut -c1-16)...) and its txt" ||
			bad "4 MiB into linux: $(grep -v '^#' $F/gpt-stash.txt | head -n 8 | tr '\n' ';')"
		cmp -s <(dbg "cat /var/lib/vibeos/install/gpt-before.bin") $F/gpt-orig.bin && cmp -s <(dbg "cat /var/lib/vibeos/install/gpt-before.txt") $F/gpt-stash.txt &&
			[ "$(rmode /var/lib/vibeos/install/gpt-before.bin)" = 644 ] && ok "in the root: /var/lib/vibeos/install/gpt-before.bin and .txt, the same" ||
			bad "in the root: /var/lib/vibeos/install/gpt-before.* missing or not the same"
		cmp -s $F/esp-gpt.bin $F/gpt-orig.bin && cmp -s $F/esp-gpt.txt $F/gpt-stash.txt && ok "in the ESP: vibeos/gpt-before.bin and .txt, the same" ||
			bad "in the ESP: vibeos/gpt-before.* missing or not the same"
		screen system1 | grep -q "The partition table as it is now is kept (sha256 $(echo $GH | cut -c1-16)\.\.\.)" &&
			ok "the screen of the first run: the table kept, its sha256" || bad "first run: $(screen system1 | grep -i 'partition table' | tr '\n' ';')"
		case $CASE in rc3|abort)
			screen system2 | grep -q "The partition table from before VibeOS is still kept in 'linux' (sha256 $(echo $GH | cut -c1-16)\.\.\.)" &&
				ok "the run after the restart: the table from before found in linux" || bad "second run: $(screen system2 | grep -i 'partition table' | tr '\n' ';')" ;;
		esac
	fi
	if [ $CASE = devonly ]; then
		mkdir -p $X/m && mount -o ro,noload $RD $X/m && { marks > $F/marks-after.txt; umount $X/m; }
		cmp -s $F/marks-before.txt $F/marks-after.txt && ok "devonly: the user's file and NetworkManager connection kept (owner, mode, content), installed-to and system-image too" ||
			bad "devonly: $(diff $F/marks-before.txt $F/marks-after.txt 2>&1 | tr '\n' ' ')"
		# the payload's files: 30 at random, compared byte for byte with the new zip's
		unzip -p $DEVZIP payload.tar > $F/newpayload.tar
		python3 -I - $F/newpayload.tar > $F/newpayload.sums <<'EOF'
import hashlib, random, sys, tarfile
t = tarfile.open(sys.argv[1])
regs = [m for m in t.getmembers() if m.isreg() and ' ' not in m.name]
for m in random.Random(1).sample(regs, min(30, len(regs))):
    print(hashlib.sha256(t.extractfile(m).read()).hexdigest(), m.name[1:])
EOF
		miss=0; while read -r h x; do [ "$(dbg "cat $x" | sha256sum | cut -d' ' -f1)" = "$h" ] || { miss=$((miss + 1)); echo "    differs: $x"; }; done < $F/newpayload.sums
		[ $miss = 0 ] && ok "devonly: the payload's files are the new zip's ($(wc -l < $F/newpayload.sums) compared)" || bad "devonly: $miss payload files not the new zip's"
		rm -f $F/newpayload.tar
	fi
	losetup -d $RD; losetup -d $NL
fi
# ---- the way back (a one-zip): the two dd lines of the gpt-before.txt it kept, run with recovery's own dd in its
# chroot as INSTALL-poco.txt has them run from adb shell, must put sda's table back byte for byte as it was before
# session 1. (The LUN's loop device may have another number after the restarts: the lines go to the one it has now)
# WBACK: it came to its verdict (an error in a word of the block, or no copy read, would leave it without one)
WBACK=
if [ -n "$FULL" ] && [ "${DRC:-}" = 0 ] && [ -s $F/gpt-stash.txt ]; then
	L1=$(grep '^dd ' $F/gpt-stash.txt | sed -n 1p) L2=$(grep '^dd ' $F/gpt-stash.txt | sed -n 2p)
	if [ "$(grep -c '^dd ' $F/gpt-stash.txt)" = 2 ] && [ "$L1" = "dd if=/tmp/gpt-before.bin of=$LA0 bs=4096 count=$GPC conv=notrunc,fsync" ] &&
		[ "$L2" = "dd if=/tmp/gpt-before.bin of=$LA0 bs=4096 skip=$GPC seek=$GBE count=$GBC conv=notrunc,fsync" ]; then
		GRC=1
		mount -t tmpfs -o size=16m,mode=1777 tmpfs $R/tmp && cp $F/gpt-stash.bin $R/tmp/gpt-before.bin &&
			for m in proc sys dev; do mount --bind /$m $R/$m && mount --make-rslave $R/$m || break; done &&
			mountpoint -q $R/dev && { chroot $R /system/bin/sh -c "cd /tmp && ${L1/of=$LA0 /of=$LA } && ${L2/of=$LA0 /of=$LA }" > $F/gpt-back.log 2>&1; GRC=$?; }
		for m in dev sys proc tmp; do mountpoint -q $R/$m && umount $R/$m; done
		blockdev --flushbufs $LA; detach; attach
		table > $F/table-back.txt
		{ dd if=$LA bs=4096 count=$GPC status=none; dd if=$LA bs=4096 skip=$GBE count=$GBC status=none; } | cmp -s - $F/gpt-orig.bin &&
			[ $GRC = 0 ] && cmp -s $F/table-before.txt $F/table-back.txt && sfdisk --verify $LA > $F/verify-back.txt 2>&1 &&
			ok "the way back: gpt-before.txt's two dd lines, with recovery's dd, put sda's table back byte for byte ($(grep -c '^sda' $F/table-back.txt) partitions; sfdisk --verify)" ||
			bad "the way back: rc $GRC, $(tr '\n' ' ' < $F/gpt-back.log) $(diff $F/table-before.txt $F/table-back.txt | tr '\n' ' ')"
		WBACK=1
	else
		bad "the way back: gpt-before.txt's dd lines are not the ones expected: '$L1' '$L2'"; WBACK=1
	fi
fi
[ -z "$FULL" ] || [ "${DRC:-}" != 0 ] || [ -n "$WBACK" ] || bad "the way back did not come to a verdict (no copy of the table read, or an error in the harness)"
echo "  (session by-name at the end: $BYN)"
echo "== $FAILS failures"
[ $FAILS = 0 ]
