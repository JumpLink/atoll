# vibeos-lib.sh: what the VibeOS system zip and the device zips share, sourced by their install.sh in LineageOS
# recovery (mksh and toybox: arithmetic is 32-bit, so byte counts over 2 GiB go through expr or stay strings; and
# never through an expr comparison, which an older toybox (TWRP's) makes on the difference cut to 32 bits).
#
# The contract between the two zips: the system zip writes the root file system (ext4, label vibeos, shrunk to its
# content) to one of
#   part    a GPT partition named "linux" or "vibeos" (an earlier install's, or a new one carved from the end of
#           userdata, or userdata itself for a whole-device install; the Tab S5e's keeps the name userdata, its root
#           labelled gts4lv_root instead of vibeos: see system-install.sh)
#   nested  the Linux root partition inside the GPT a partition named "linux" carries (the POCO's layout: ESP +
#           root, 4096-byte sectors)
#   image   a file in Android's data, /data/lost+found/vibeos/rootfs.img (ext4 data only)
# and records where in /etc/vibeos/installed-to inside the root itself (kind, name, mode, size) and, for this
# recovery session, in /tmp/vibeos.prop. A device zip finds the root the same way (find_root), checks it is a VibeOS
# system (/etc/vibeos/system-image), puts the device's files in and makes the device boot it.
#
# Never written by either zip: efs, sec_efs, cpefs, radio, modem, persist, or any partition but the root's, the
# boot partitions a device zip names, and (new partition) userdata's table entry. Nothing prints IMEI, serial
# numbers, MAC or Bluetooth addresses.
P=/tmp/vibeos.prop
T=/tmp/vibeos
IMG=/data/lost+found/vibeos/rootfs.img
OLD_IMGS="/data/lost+found/vibeos/rootfs.img /data/lost+found/mobian/rootfs.img"
NEVER="efs sec_efs cpefs radio modem persist modemst1 modemst2 fsg fsc"

# the updater's pipe to the screen: update-binary's arguments are API FD ZIP, and it is this script's parent
OUTFD= ZIP=
set -- $(tr '\0' ' ' < /proc/$PPID/cmdline 2>/dev/null)
if [ $# -ge 3 ]; then eval OUTFD=\${$(($# - 1))}; eval ZIP=\${$#}; fi
say() {
	case "$OUTFD" in ''|*[!0-9]*) ;; *) echo "ui_print $*" > /proc/$PPID/fd/$OUTFD 2>/dev/null ;; esac
	echo "$*" >&2
}
# die: the root's loop device (LOOP: open_root's, or install.sh's own from "loop" in the prop file) let go before
# loops_off puts SELinux back; the POCO's nested root keeps one from prepare to finish, and a failed part left it
die() { echo "error=$(echo "$*" | tr '\n' ' ')" >> $P; echo "vibeos: $*" >&2; pmsg "error: $*"; close_root; mem_stop; vm_restore; loops_off; exit 1; }
get() { grep "^$1=" $P 2>/dev/null | tail -n 1 | cut -d= -f2-; }
put() { echo "$1=$2" >> $P; }

# the by-name directory of the disk that holds userdata (or, after a whole-device install, the "linux" it became)
BY=
for n in userdata linux vibeos recovery; do
	for b in /dev/block/by-name /dev/block/bootdevice/by-name /dev/block/platform/*/by-name /dev/block/platform/*/*/by-name; do
		[ -e "$b/$n" ] && { BY=$b; break 2; }
	done
done
part() { [ -n "$BY" ] && [ -e "$BY/$1" ] && readlink -f "$BY/$1"; }
# A/B: NSL, the slot this recovery runs in (_a or _b; TWRP started with fastboot boot: the active one, which ABL starts
# next), and NOT, the other one. The Xiaomi Pad 5's one-zip writes VibeOS's boot into boot$NSL and changes no slot:
# ABL's set_active also moves the UFS boot LUN (XBL's), which a recovery cannot, and slot b with the LUN still on
# slot a's XBL stopped in fastboot (2026-12-08)
NSL=$(getprop ro.boot.slot_suffix 2>/dev/null)
[ -n "$NSL" ] || NSL=$(tr ' ' '\n' < /proc/cmdline 2>/dev/null | sed -n 's/^androidboot.slot_suffix=//p' | tail -n 1)
NOT=_a; [ "$NSL" != _a ] || NOT=_b
# sysname DEV: its name in /sys/class/block (by major:minor for a node of our own, such as /tmp/vibeos-loop4)
sysname() {
	d=$(readlink -f "$1"); n=$(basename "$d")
	[ -e /sys/class/block/$n ] && { echo $n; return; }
	set -- $(stat -c '%t %T' "$d")
	basename "$(readlink -f /sys/dev/block/$(printf %d 0x$1):$(printf %d 0x$2))"
}
disk_of() { x=$(basename "$(readlink -f /sys/class/block/$(sysname "$1")/..)"); if [ -b /dev/block/$x ]; then echo /dev/block/$x; else echo /dev/$x; fi; }
sectors512() { cat /sys/class/block/$(sysname "$1")/size; }
gib() { echo $(($(sectors512 "$1") / 2097152)); }
blocks4k() { echo $(($(sectors512 "$1") / 8)); }
# a partition the zips must never write: refuse the device if it is one of them (by name)
guard() {
	for n in $NEVER; do
		x=$(part $n) || continue
		[ "$(readlink -f "$1")" != "$x" ] || die "refusing to write $n"
	done
}

# the next key pressed: UP, DOWN (the volume keys) or POWER; nothing within $1 seconds: empty. Releases and touches
# are passed over. Power is safe to press in recovery: only seven presses in a row reboot it.
key() {
	end=$((SECONDS + $1))
	while [ $SECONDS -lt $end ]; do
		getevent -lqc 2 > $T-key 2>/dev/null &
		g=$!
		while kill -0 $g 2>/dev/null && [ $SECONDS -lt $end ]; do sleep 0.1; done
		kill $g 2>/dev/null
		wait $g 2>/dev/null
		if grep -q 'KEY_VOLUMEUP *DOWN' $T-key; then echo UP; return; fi
		if grep -q 'KEY_VOLUMEDOWN *DOWN' $T-key; then echo DOWN; return; fi
		if grep -q 'KEY_POWER *DOWN' $T-key; then echo POWER; return; fi
	done
}
# menu TITLE CHOICES...: the S10e kit's menu (recovery scrolls its lines and prints ASCII only): the title, the
# choices one per line with ">" at the current one, drawn again after every key; Volume Down/Up move, Power chooses,
# sets o. A choice "label X" prints is the caller's label(). A choice listed in $CONFIRM asks for a second Power.
# Two minutes without a key: cancel, nothing written.
SEP="------------------------------------"
CONFIRM=
menu() {
	t=$1; shift
	i=1
	while :; do
		say "$SEP"
		say "$t"
		j=0
		for x; do
			j=$((j + 1))
			if [ $j -eq $i ]; then o=$x; say "> $(label $x)"; else say "  $(label $x)"; fi
		done
		say "Volume Up/Down: move.  Power: choose."
		k=$(key 120)
		case "$k" in
		DOWN) i=$((i + 1)); [ $i -le $# ] || i=1 ;;
		UP)   i=$((i - 1)); [ $i -ge 1 ] || i=$# ;;
		POWER)
			case " $CONFIRM " in *" $o "*) ;; *) return 0 ;; esac
			say "$SEP"
			say "$(label $o): this ERASES"
			say "$(warn $o)"
			say "Power again: erase and install."
			say "Volume: back."
			[ "$(key 60)" = POWER ] && return 0
			;;
		*) die "nothing chosen in two minutes: nothing was changed" ;;
		esac
	done
}

# u32 DEV OFFSET: the little-endian 32-bit number at OFFSET (bytes, below 2 GiB) of DEV
u32() { set -- $(od -An -tu4 -j "$2" -N 4 "$1" 2>/dev/null); echo "${1:-}"; }
# The partition table as it was before a whole-phone install changed it (the POCO X3 NFC's way back: its maker's
# firmware is not known to put it back). gpt_save DISK keeps exactly the GPT's own structures, not LBA 0-33 (on a
# disk of 4 KiB sectors the first partitions begin at LBA 6): the protective MBR, the primary header and its entries
# (LBA 0 up to the entries' end), then the backup entries and header, in $GPTB.bin, and in $GPTB.txt the disk, the
# sector size, where each half goes, its sha256 and the two dd lines that put it back from recovery's adb shell.
# The backup half is everything from the backup's entries up to its header, as it is: a disk may leave sectors
# between them (the POCO's: 32 entries, one 4 KiB sector, right after the last usable sector, then 3 sectors of
# zeros, then the header), so it is not always as long as the primary's entries and header.
# gpt_stash PART [AT] puts both, as one 4 KiB text block and the table, AT 4 KiB blocks into PART, and reads them
# back; gpt_unstash PART [AT] takes them out again (a later run, after a restart). The POCO: 4 MiB into the partition
# the root goes into, before the table changes (that place survives the GPT the POCO's "linux" gets, its cleared first
# and last MiB and the ESP at 8 MiB). The Tab S5e, whose root starts at its partition's first byte: the last 512 KiB
# of the recovery partition (gpt_tail_at), past the boot images there
GPTB=$T-gpt-before
GPT_AT=1024	# 4 KiB blocks: 4 MiB
gpt_tail_at() { echo $(($(blocks4k "$1") - 128)); }	# PART: its last 512 KiB, in 4 KiB blocks
gpt_save() {
	rm -f $GPTB.bin $GPTB.txt
	_gs=
	for _ss in 4096 512; do
		[ "$(dd if="$1" bs=$_ss skip=1 count=1 2>/dev/null | head -c 8)" = "EFI PART" ] && { _gs=$_ss; break; }
	done
	[ -n "$_gs" ] || { echo "vibeos: gpt_save: no GPT on $1" >&2; return 1; }
	dd if="$1" bs=$_gs skip=1 count=1 of=$T-gh 2>/dev/null
	_alt=$(u32 $T-gh 32) _pe=$(u32 $T-gh 72) _n=$(u32 $T-gh 80) _es=$(u32 $T-gh 84)
	# 64-bit LBAs whose high halves are 0; one header at LBA 1, its entries behind it
	[ "$(u32 $T-gh 24)" = 1 ] && [ "$(u32 $T-gh 28)" = 0 ] && [ "$(u32 $T-gh 36)" = 0 ] && [ "$(u32 $T-gh 76)" = 0 ] &&
		[ "$_pe" = 2 ] && [ "$_n" -gt 0 ] && [ "$_n" -le 1024 ] && [ "$_es" -ge 128 ] && [ "$_es" -le 1024 ] ||
		{ echo "vibeos: gpt_save: a primary GPT header on $1 this cannot read" >&2; return 1; }
	_pc=$((2 + (_n * _es + _gs - 1) / _gs))
	dd if="$1" bs=$_gs skip=$_alt count=1 of=$T-gb 2>/dev/null
	[ "$(head -c 8 $T-gb)" = "EFI PART" ] && [ "$(u32 $T-gb 24)" = "$_alt" ] && [ "$(u32 $T-gb 76)" = 0 ] ||
		{ echo "vibeos: gpt_save: no backup GPT header at LBA $_alt of $1" >&2; return 1; }
	_bpe=$(u32 $T-gb 72) _lu=$(u32 $T-gh 48)
	_bc=$((_alt - _bpe + 1))
	# the backup's entries: as many and as large as the primary's, behind the last usable sector, in front of its
	# header, with at most 64 sectors more between them
	[ "$(u32 $T-gh 52)" = 0 ] && [ "$(u32 $T-gb 28)" = 0 ] && [ "$(u32 $T-gb 80)" = "$_n" ] && [ "$(u32 $T-gb 84)" = "$_es" ] &&
		[ "$_bpe" -gt "$_lu" ] && [ $_bc -ge $((_pc - 1)) ] && [ $_bc -le $((_pc - 1 + 64)) ] ||
		{ echo "vibeos: gpt_save: the backup GPT of $1 (entries at LBA $_bpe, header at $_alt, last usable $_lu) does not match the primary" >&2; return 1; }
	{ dd if="$1" bs=$_gs count=$_pc 2>/dev/null; dd if="$1" bs=$_gs skip=$_bpe count=$_bc 2>/dev/null; } > $GPTB.bin
	_gb=$(((_pc + _bc) * _gs))
	[ "$(stat -c %s $GPTB.bin)" = $_gb ] || { echo "vibeos: gpt_save: could not read the table of $1" >&2; return 1; }
	_gh=$(sha256sum < $GPTB.bin | cut -d' ' -f1)
	{
		echo "VIBEOS-GPT-BEFORE 1"
		echo "# The partition table of $1 before VibeOS's install changed it ($(date -u +%Y-%m-%d))."
		echo "# gpt-before.bin: the protective MBR, the primary header and entries (sectors 0 to $((_pc - 1))), then the"
		echo "# backup entries and header (sectors $_bpe to $_alt), in sectors of $_gs bytes. To put it back from"
		echo "# LineageOS recovery: adb push gpt-before.bin /tmp/, then in adb shell the two dd lines below; then"
		echo "# ${GPT_AGAIN:-Advanced, Reboot to recovery}, and Factory reset, Format data."
		echo "disk $1"
		echo "sector $_gs"
		echo "primary 0 $_pc"
		echo "backup $_bpe $_bc"
		echo "bytes $_gb"
		echo "sha256 $_gh"
		echo "dd if=/tmp/gpt-before.bin of=$1 bs=$_gs count=$_pc conv=notrunc,fsync"
		echo "dd if=/tmp/gpt-before.bin of=$1 bs=$_gs skip=$_pc seek=$_bpe count=$_bc conv=notrunc,fsync"
		echo END
	} > $GPTB.txt
	[ $(stat -c %s $GPTB.txt) -lt 4096 ] || return 1
}
# gpt_check: $GPTB.bin is what $GPTB.txt says (its size and sha256)
gpt_check() {
	[ -s $GPTB.bin ] && [ -s $GPTB.txt ] || return 1
	[ "$(stat -c %s $GPTB.bin)" = "$(sed -n 's/^bytes //p' $GPTB.txt)" ] &&
		[ "$(sha256sum < $GPTB.bin | cut -d' ' -f1)" = "$(sed -n 's/^sha256 //p' $GPTB.txt)" ]
}
# GST_X: one more line for the text block, after its END (gpt_unstash reads up to END): the Xiaomi Pad 5's
# "before bootX SIZE SHA256", boot as it was before the stash went into its end (device-install.sh, check)
gpt_stash() {
	gpt_check || return 1
	_ga=${2:-$GPT_AT}
	{ cat $GPTB.txt; [ -z "${GST_X:-}" ] || echo "$GST_X"; } > $T-gsx && [ $(stat -c %s $T-gsx) -lt 4096 ] || return 1
	dd if=/dev/zero of=$T-gst bs=4096 count=1 2>/dev/null && dd if=$T-gsx of=$T-gst conv=notrunc 2>/dev/null &&
		dd if=$GPTB.bin bs=4096 conv=sync >> $T-gst 2>/dev/null || return 1
	_gn=$(($(stat -c %s $T-gst) / 4096))
	[ $((_ga + _gn)) -le $(blocks4k "$1") ] || return 1
	dd if=$T-gst of="$1" bs=4096 seek=$_ga conv=notrunc,fsync 2>/dev/null || return 1
	dio "$1"	# (below)
	[ -n "$DIO" ] || blockdev --flushbufs "$1" 2>/dev/null
	[ "$(dd if="$1" bs=1048576 iflag=skip_bytes,count_bytes$DIO skip=$((_ga * 4096)) count=$((_gn * 4096)) 2>/dev/null | sha256sum | cut -d' ' -f1)" = \
		"$(sha256sum < $T-gst | cut -d' ' -f1)" ]
}
# gpt_to_esp DEV OFFSET BYTES: $GPTB.bin and .txt into the FAT file system (the ESP) at byte OFFSET of DEV, BYTES
# long, as vibeos/gpt-before.bin and .txt, read back after a remount; 0 when they got there
gpt_to_esp() {
	_el= _r=1
	loops_on
	if _el=$(newloop) && losetup -o $2 -S $3 $_el "$1" && mkdir -p $T-espm && mount -t vfat $_el $T-espm 2> $T-espm.err; then
		# toybox umount frees the loop device unless -D
		mkdir -p $T-espm/vibeos && cp $GPTB.bin $T-espm/vibeos/gpt-before.bin && cp $GPTB.txt $T-espm/vibeos/gpt-before.txt
		umount -D $T-espm
		mount -t vfat -o ro $_el $T-espm 2>> $T-espm.err && cmp -s $GPTB.bin $T-espm/vibeos/gpt-before.bin &&
			cmp -s $GPTB.txt $T-espm/vibeos/gpt-before.txt && _r=0
		umount -D $T-espm 2> /dev/null
	fi
	[ -z "$_el" ] || losetup -d $_el 2> /dev/null
	devsync "$1"
	loops_off
	return $_r
}
gpt_unstash() {
	rm -f $GPTB.bin $GPTB.txt
	_ga=${2:-$GPT_AT}
	dd if="$1" bs=4096 skip=$_ga count=1 2>/dev/null | tr -d '\000' > $T-gsh
	[ "$(head -n 1 $T-gsh)" = "VIBEOS-GPT-BEFORE 1" ] && grep -qx END $T-gsh || return 1
	sed -n '1,/^END$/p' $T-gsh > $GPTB.txt
	_gb=$(sed -n 's/^bytes //p' $GPTB.txt)
	[ -n "$_gb" ] && [ "$_gb" -gt 0 ] && [ "$_gb" -le 1048576 ] || return 1
	dd if="$1" bs=4096 iflag=skip_bytes,count_bytes skip=$(((_ga + 1) * 4096)) count=$_gb of=$GPTB.bin 2>/dev/null
	gpt_check || { rm -f $GPTB.bin $GPTB.txt; return 1; }
}
# nested DEV: "SS FIRST LAST" (sector size, first and last sector) of the Linux root partition in the GPT that DEV
# itself carries, or nothing. The root: the first entry of type Linux root (arm64) or Linux file system.
nested() {
	for ss in 4096 512; do
		[ "$(dd if="$1" bs=$ss skip=1 count=1 2>/dev/null | head -c 8)" = "EFI PART" ] || continue
		dd if="$1" bs=$ss skip=1 count=1 of=$T-gpt-hdr 2>/dev/null
		lba=$(u32 $T-gpt-hdr 72); n=$(u32 $T-gpt-hdr 80); esz=$(u32 $T-gpt-hdr 84)
		[ -n "$lba" ] && [ "$n" -gt 0 ] && [ "$n" -le 256 ] && [ "$esz" -ge 128 ] || return 0
		dd if="$1" bs=$ss skip=$lba count=$(((n * esz + ss - 1) / ss)) of=$T-gpt-ent 2>/dev/null
		i=0
		while [ $i -lt $n ]; do
			o=$((i * esz))
			ty=$(od -An -tx1 -j $o -N 16 $T-gpt-ent | tr -d ' \n')
			case $ty in
			45b021b9f01dc341af444c6f280d3fae|af3dc60f838472478e793d69d8477de4)
				f=$(u32 $T-gpt-ent $((o + 32))); l=$(u32 $T-gpt-ent $((o + 40)))
				[ "$(u32 $T-gpt-ent $((o + 36)))" = 0 ] && [ "$(u32 $T-gpt-ent $((o + 44)))" = 0 ] || return 0
				echo "$ss $f $l"; return 0 ;;
			esac
			i=$((i + 1))
		done
		return 0
	done
}
# nested_esp DEV: "SS FIRST LAST" of the EFI system partition in DEV's own GPT, or nothing
nested_esp() {
	for ss in 4096 512; do
		[ "$(dd if="$1" bs=$ss skip=1 count=1 2>/dev/null | head -c 8)" = "EFI PART" ] || continue
		dd if="$1" bs=$ss skip=1 count=1 of=$T-gpt-hdr 2>/dev/null
		lba=$(u32 $T-gpt-hdr 72); n=$(u32 $T-gpt-hdr 80); esz=$(u32 $T-gpt-hdr 84)
		dd if="$1" bs=$ss skip=$lba count=$(((n * esz + ss - 1) / ss)) of=$T-gpt-ent 2>/dev/null
		i=0
		while [ $i -lt $n ]; do
			o=$((i * esz))
			[ "$(od -An -tx1 -j $o -N 16 $T-gpt-ent | tr -d ' \n')" = 28732ac11ff8d211ba4b00a0c93ec93b ] &&
				{ echo "$ss $(u32 $T-gpt-ent $((o + 32))) $(u32 $T-gpt-ent $((o + 40)))"; return 0; }
			i=$((i + 1))
		done
		return 0
	done
}

data_mounted() { grep -q " /data " /proc/mounts; }
mount_data() { data_mounted || mount /data 2>/dev/null || mount -t ext4 -o noatime "$BY/userdata" /data 2>/dev/null; }
data_ext4() { [ "$(grep " /data " /proc/mounts | head -n1 | cut -d' ' -f3)" = ext4 ]; }

# find_root: where the system zip put the root, as KIND NAME DEVP (the partition) or IMGF (an image file): this
# session's marker first (a partition made or renamed in this session has no by-name link before the next boot:
# DEVP is the device the system zip wrote), then a partition named linux or vibeos (nested when it carries a GPT),
# then an image file
DEVP=
find_root() {
	KIND=$(get kind) NAME=$(get name) IMGF=$(get image) DEVP=$(get dev)
	[ -z "$KIND" ] || return 0
	for n in linux vibeos; do
		d=$(part $n) || continue
		NAME=$n DEVP=$d
		if [ -n "$(nested "$d")" ]; then KIND=nested; else KIND=part; fi
		return 0
	done
	if mount_data && data_ext4; then
		for f in $IMG; do [ -s "$f" ] && { KIND=image IMGF=$f; return 0; }; done
	fi
	KIND=
}
# open_root: RDEV, a block device of exactly the root file system's partition or file (a loop device for nested
# and image), and ODEV, the partition it is in; close_root undoes it
LOOP= ODEV=
open_root() {
	case $KIND in
	part) ODEV=${DEVP:-$(part $NAME)}; RDEV=$ODEV ;;
	nested)
		ODEV=${DEVP:-$(part $NAME)}; d=$ODEV
		set -- $(nested "$d")
		[ $# = 3 ] || die "partition $NAME: no Linux root in its own GPT"
		OFF=$(expr $2 \* $1); SZ=$(expr \( $3 - $2 + 1 \) \* $1)
		LOOP=$(newloop) && losetup -o $OFF -S $SZ $LOOP "$d" || die "cannot map the root inside $NAME"
		RDEV=$LOOP ;;
	image)
		[ -s "$IMGF" ] || die "no $IMGF"
		LOOP=$(newloop) && losetup $LOOP "$IMGF" || die "cannot map $IMGF"
		RDEV=$LOOP ;;
	*) die "no VibeOS root found: install the VibeOS system zip first" ;;
	esac
	[ -b "$RDEV" ] || die "no block device for the root ($KIND $NAME)"
}
close_root() { [ -z "$LOOP" ] || { losetup -d $LOOP 2>/dev/null; LOOP=; }; }
# SELinux and loop devices. In LineageOS recovery the recovery domain is permissive, but the kernel's is not: a loop
# device's worker thread (domain kernel) may not use the backing file that recovery's losetup opened ("avc: denied
# { use } ... scontext=u:r:kernel:s0 tcontext=u:r:recovery:s0 tclass=fd permissive=0"), so every read and write
# through the loop device fails with an I/O error (a POCO, 2026-11-23: "could not write part 1 of 5"). loops_on,
# before the zips set up their first loop device, makes SELinux permissive if it is enforcing (or stops, nothing
# changed, where it cannot); loops_off, once they are released (and in die, and after an abort), puts back the mode
# loops_on found. SEM keeps that mode for this recovery session (the steps are separate shells)
SEF=/sys/fs/selinux/enforce
SEM=/tmp/vibeos-selinux
loops_on() {
	[ -e $SEF ] || return 0
	[ -s $SEM ] || cat $SEF > $SEM 2>/dev/null
	[ "$(cat $SEF 2>/dev/null)" = 0 ] && return 0
	echo 0 > $SEF 2>/dev/null
	if [ "$(cat $SEF 2>/dev/null)" != 0 ]; then
		rm -f $SEM
		die "SELinux cannot be made permissive in this recovery (a user build?), and its loop devices need it. Nothing was changed"
	fi
	say "  SELinux permissive while VibeOS is written (recovery's loop devices need it); enforcing again after"
}
loops_off() {
	[ -s $SEM ] || return 0
	[ "$(cat $SEM)" = 0 ] || echo 1 > $SEF 2>/dev/null
	rm -f $SEM
}
# Memory while the root is written. Recovery has no swap, and the updater runs with oom_score_adj -950 under an init
# of -1000: an out-of-memory there ends in a kernel panic. Each part goes through a loop device into the root's
# partition, so the page cache holds its pages twice (the loop device's and the partition's), with the sideloaded
# zip's FUSE pages on top: a 5.5 GB Galaxy S10e panicked at the third 1 GiB part (LineageOS 23's recovery, kernel
# 4.14, 2026-12-06), in the fifth and last part: what piles up is the root's partition's pages, 1 GiB a part, as
# the parts' loop devices hold it open (a block device's pages go only when its last user closes it; each part's loop
# device loses its own when the updater closes it). vm_tame (install.sh prepare) caps the dirty pages at 64 MiB
# (background writeback from 16 MiB) and keeps 64 MiB free; install.sh flush N, after every part, lets that part's
# loop device go and vm_drop writes the root's device out and drops its pages and every other clean cache (logging
# Buffers, the block devices' pages, before and after). The old values are kept in VMS; vm_restore (finish, abort,
# die) puts them back
VM=/proc/sys/vm
VMS=/tmp/vibeos-vm.saved
vm_tame() {
	[ -s $VMS ] || for _vk in dirty_background_ratio dirty_background_bytes dirty_ratio dirty_bytes min_free_kbytes; do
		echo "$_vk=$(cat $VM/$_vk 2>/dev/null)"; done > $VMS
	_vm=$(sed -n 's/^min_free_kbytes=//p' $VMS); [ "${_vm:-0}" -gt 65536 ] 2>/dev/null || _vm=65536	# never lowered
	for _kv in dirty_background_bytes=16777216 dirty_bytes=67108864 min_free_kbytes=$_vm; do
		echo ${_kv#*=} > $VM/${_kv%%=*} 2>/dev/null || echo "vibeos: vm: cannot set ${_kv%%=*}" >&2
	done
	echo "vibeos: vm: $(tr '\n' ' ' < $VMS)-> dirty_background_bytes=$(cat $VM/dirty_background_bytes 2>/dev/null) dirty_bytes=$(cat $VM/dirty_bytes 2>/dev/null) min_free_kbytes=$(cat $VM/min_free_kbytes 2>/dev/null)" >&2
}
vm_restore() {
	[ -s $VMS ] || return 0
	# a ratio written sets its bytes value to 0, and a bytes value cannot be written as 0: the one that was set
	for _vp in dirty_background dirty; do
		_vb=$(sed -n "s/^${_vp}_bytes=//p" $VMS) _vr=$(sed -n "s/^${_vp}_ratio=//p" $VMS)
		if [ -n "$_vb" ] && [ "$_vb" != 0 ]; then echo $_vb > $VM/${_vp}_bytes
		elif [ -n "$_vr" ]; then echo $_vr > $VM/${_vp}_ratio; fi 2>/dev/null || echo "vibeos: vm: cannot put back $_vp" >&2
	done
	_vm=$(sed -n 's/^min_free_kbytes=//p' $VMS)
	[ -z "$_vm" ] || echo $_vm > $VM/min_free_kbytes 2>/dev/null || echo "vibeos: vm: cannot put back min_free_kbytes" >&2
	echo "vibeos: vm: put back $(tr '\n' ' ' < $VMS)" >&2
	rm -f $VMS
}
kb() { sed -n "s/^$1: *\([0-9]*\) kB$/\1/p" /proc/meminfo 2>/dev/null; }	# kb FIELD: /proc/meminfo's, in kB
# A memory log that outlives a kernel panic. Recovery's own log reaches pmsg only when the install ends, so a panic
# (the S10e's out-of-memory ones, 2026-12-06) left nothing that said how far the install got or where the memory
# went. pmsg LINE: LINE to /dev/pmsg0 (ramoops: /sys/fs/pstore/pmsg-ramoops-0 after the restart) and to MEMLOG.
# mem_start (prepare) starts a sampler that adds a mem_line every 5 s; it ends with mem_stop (finish, abort, die),
# and by itself once the updater that started it is gone (no orphan holding recovery's pipe to the updater)
MEMLOG=/tmp/vibeos-mem.log MEMPID=/tmp/vibeos-mem.pid
pmsg() {
	_pl="vibeos $(date +%H:%M:%S 2>/dev/null) $*"
	echo "$_pl" >> $MEMLOG 2>/dev/null
	echo "$_pl" > /dev/pmsg0 2>/dev/null
	return 0
}
# mem_line: MiB of MemAvailable MemFree Buffers Cached Mapped Dirty Writeback AnonPages Shmem SUnreclaim, then the
# three processes with the most resident memory (name:pid=MiB)
mem_line() {
	_ml=$(sed -E -n -e 's/^(MemAvailable|MemFree|Buffers|Cached|Mapped|Dirty|Writeback|AnonPages|Shmem|SUnreclaim): *([0-9]+) kB$/\1 \2/p' /proc/meminfo 2>/dev/null |
		while read _k _v; do
			case $_k in MemAvailable) _k=Av ;; MemFree) _k=Fr ;; Buffers) _k=Bu ;; Cached) _k=Ca ;; Mapped) _k=Ma ;;
			Dirty) _k=Di ;; Writeback) _k=Wb ;; AnonPages) _k=An ;; Shmem) _k=Sh ;; SUnreclaim) _k=SU ;; esac
			printf '%s=%d ' $_k $((_v / 1024))
		done)
	_mt=$(grep -s '^VmRSS:' /proc/[0-9]*/status 2>/dev/null | sort -n -r -k 2 | head -n 3 |
		while read _f _v _u; do _p=${_f#/proc/}; _p=${_p%%/*}; printf '%s:%s=%d ' "$(cat /proc/$_p/comm 2>/dev/null)" $_p $((_v / 1024)); done)
	echo "mem MiB ${_ml}top ${_mt}"
}
mem_start() {
	[ -s $MEMPID ] && kill -0 $(cat $MEMPID) 2>/dev/null && return 0
	_mu=$PPID
	( while kill -0 $_mu 2>/dev/null; do pmsg "$(mem_line)"; sleep 5; done ) < /dev/null > /dev/null 2>&1 &
	echo $! > $MEMPID
	pmsg "memory log started (every 5 s; this file and /dev/pmsg0)"
}
mem_stop() {
	[ -s $MEMPID ] || return 0
	kill $(cat $MEMPID) 2>/dev/null
	rm -f $MEMPID
	pmsg "$(mem_line)"
	pmsg "memory log stopped"
}
vm_drop() {	# WHEN DEVICE...: each device's buffers written out and dropped (loop devices first), then every clean cache
	_vw=$1; shift
	_vb=$(kb Buffers) _vc=$(kb Cached)
	for _vd in "$@"; do
		[ -b "$_vd" ] || continue
		blockdev --flushbufs "$_vd" 2>/dev/null || echo "vibeos: flush: blockdev --flushbufs $_vd failed" >&2
	done
	sync
	echo 3 > $VM/drop_caches 2>/dev/null || echo "vibeos: flush: drop_caches failed" >&2
	_vl="flushed after $_vw: Buffers $_vb -> $(kb Buffers) kB, Cached $_vc -> $(kb Cached) kB, MemAvailable $(kb MemAvailable) kB, Dirty $(kb Dirty) kB"
	echo "vibeos: $_vl" >&2; pmsg "$_vl"
}
# newloop: a free loop device (one with no file bound: no loop/ in sysfs), as a node of our own in /tmp: toybox's
# losetup -f fails when ueventd has not made /dev/block/loopN for a loop device the kernel added on demand
newloop() {
	for i in 1 2; do
		for s in /sys/class/block/loop[0-9]*; do
			n=${s##*/}
			case $n in loop*[0-9]p[0-9]*) continue ;; esac
			[ -r $s/dev ] && [ ! -e $s/loop ] || continue
			MM=$(cat $s/dev)
			rm -f $T-$n; mknod $T-$n b ${MM%%:*} ${MM##*:} && { echo $T-$n; return 0; }
		done
		# none free: losetup -f has the kernel add one (loop-control), whether or not it can open it
		losetup -f > /dev/null 2>&1
	done
	return 1
}
# fs_blocks DEV: the ext4 block count; grow DEV BLOCKS: the file system grown by BLOCKS 4 KiB blocks, or to the end
fs_blocks() { tune2fs -l "$1" 2>/dev/null | sed -n 's/^Block count: *//p'; }
grow() {
	[ "$(tune2fs -l "$1" | sed -n 's/^Block size: *//p')" = 4096 ] || die "the root file system's blocks are not 4 KiB"
	nb=$(($(fs_blocks "$1") + $2)); pb=$(blocks4k "$1")
	[ $nb -le $pb ] || nb=$pb
	resize2fs "$1" $nb > $T-resize.log 2>&1 || die "cannot grow the root file system: $(lastlines $T-resize.log)"
}
# lastlines LOG: the last two lines of LOG that are not empty, on one line (e2fsck's output ends in blank lines, so
# its last two lines said nothing)
lastlines() { grep -v '^[[:space:]]*$' "$1" | tail -n 2 | tr '\n' ' '; }
# holders DEV: what holds DEV below a file system, as "dm-0 (NAME)", comma-separated: a device-mapper map over it, such as the
# one a recovery with metadata encryption keeps over userdata after /data is unmounted; nothing when DEV is free.
# e2fsck, resize2fs and mount cannot open a held device ("is in use"), and writing under such a map is not ours to do
holders() {
	o=
	for x in /sys/class/block/$(sysname "$1")/holders/*; do
		[ -e "$x" ] || continue
		n=$(cat "$x/dm/name" 2>/dev/null)
		o="$o${o:+, }${x##*/}${n:+ ($n)}"
	done
	echo "$o"
}
fsck_root() {
	HELD=$(holders "$1")
	[ -z "$HELD" ] || die "the root's partition is held by $HELD, so it cannot be checked: restart into recovery and install again"
	e2fsck -fy "$1" > $T-fsck.log 2>&1
	[ $? -lt 4 ] || die "the root file system does not check: $(lastlines $T-fsck.log)"
}
# check DEV NAME SUMS: the first BYTES of DEV against "NAME BYTES SHA256" in SUMS, read from the device itself
# devsync DEV...: what each device (or file) holds written out AND out of the storage's own write cache: an fsync
# of the device (blkdev_fsync sends the cache flush). sync(2) and blockdev --flushbufs write the pages out but send
# no cache flush for a raw block device, so a write the storage only cached could still be lost at the restart (an
# S20 FE, 2026-12-06: parts of the root zero after the install had read them back right)
devsync() {
	for _ds in "$@"; do
		[ -b "$_ds" ] || [ -f "$_ds" ] || continue
		dd if=/dev/zero of="$_ds" bs=4096 count=0 conv=notrunc,fsync 2>/dev/null || echo "vibeos: devsync $_ds failed" >&2
	done
	return 0
}
# O_DIRECT. toybox's dd has iflag/oflag=direct from 0.8.12: LineageOS 23's recovery (the S10e's, 0.8.12) and 24's
# (the S20 FE's, 0.8.13) have it; LineageOS 22.2's (the POCO's, the Tab S5e's: 0.8.11) says "bad iflag=direct" and
# copies nothing. Only a device whose own recovery is 22.2 (DIO_CACHED=1, set by install.sh: the POCO) writes
# without it: through the device's page cache, out with fsync, and blockdev --flushbufs (BLKFLSBUF: the device's
# clean pages dropped) before each read back, so that reads the storage too. Every other device's install stops at
# its first step, before anything changes (dio_check). The probe is one 4 KiB read of a block device with O_DIRECT,
# into /dev/null (never oflag=direct on /dev/null, which a kernel may refuse with EINVAL); 1 MiB reads: toybox
# gives a buffer that size page-aligned, as O_DIRECT needs (a 4 KiB one it does not)
DIO_CACHED= DIO=
dio_read() { dd if="$1" of=/dev/null bs=1048576 iflag=count_bytes,direct count=4096 2> $T-dio.err; }
# dio_check DEV: the probe, read only, on DEV (a block device the install has to read anyway: BOOT). 0 when this
# recovery's dd reads with O_DIRECT; 1 when it does not and the device writes without (DIO_CACHED); else the install
# stops here, with nothing changed
dio_check() {
	dio_read "$1" && return 0
	pmsg "dd with O_DIRECT on $1: $(lastlines $T-dio.err)"
	[ "$DIO_CACHED" = 1 ] && return 1
	grep -q 'bad iflag' $T-dio.err && die "This recovery is too old for this zip: use a LineageOS 23 or newer recovery. Nothing was changed."
	die "this recovery's dd cannot read $1 with O_DIRECT ($(lastlines $T-dio.err)). Nothing was changed"
}
# dio DEV: DIO=",direct" (for dd's iflag= and oflag=) where recovery's dd reads the block device DEV with O_DIRECT;
# DIO empty for a file, or (DIO_CACHED) where it cannot. Any other device's install stopped at dio_check already
dio() {
	DIO=
	[ -b "$1" ] || return 0
	if dio_read "$1"; then DIO=,direct; return 0; fi
	[ "$DIO_CACHED" = 1 ] || die "this recovery's dd cannot read $1 with O_DIRECT ($(lastlines $T-dio.err)), as this zip writes"
}
# check DEV WHAT SUMS: the first BYTES of DEV (a device: read past every cache, with O_DIRECT where recovery's dd
# has it) against WHAT's sum
check() {
	set -- "$1" "$2" $(grep "^$2 " "$3")
	[ $# = 5 ] || die "no sum for $2"
	sync
	devsync "$1"
	blockdev --flushbufs "$1" 2>/dev/null
	if [ -b "$1" ] && [ "$(expr $4 % 4096)" = 0 ]; then
		dio "$1"
		_cs=$(dd if="$1" bs=1048576 iflag=count_bytes$DIO count=$4 2>/dev/null | sha256sum | cut -d' ' -f1)
	else
		_cs=$(head -c $4 "$1" | sha256sum | cut -d' ' -f1)
	fi
	[ "$_cs" = "$5" ] || die "$2 was not written correctly to $1"
}
# unpack TAR DIR: TAR into DIR, where a regular file in TAR first replaces a symlink at its place in DIR. toybox tar
# writes a file through a symlink that is there; an absolute one points into recovery's own tree, and tar refuses it:
# the system's usr/lib/firmware/regulatory.db{,.p7s} are links to /etc/alternatives/... (wireless-regdb), the OnePlus
# 6T's payload ships them as files, and its device zip stopped at "not under '/tmp/vibeos-mnt'"
# verify_unpack TAR DIR: after unpack TAR DIR, the root unmounted and mounted again with its pages dropped: every
# regular file of TAR under etc/ and usr/lib/systemd/ (the boot's own settings: the S20 FE's watchdog hand-off among
# them) read back from DIR against TAR's copy, and every symbolic link there (unit masks, .wants links) pointing
# where TAR's does. Prints the count
verify_unpack() {
	sed -n -e 's/^-[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *//p' $T-tarlist | grep -E '^(\./)?(etc|usr/lib/systemd)/[^ ]*$' > $T-vlist
	rm -rf "${T:?}-v"; mkdir -p $T-v || return 1
	_vn=0
	[ ! -s $T-vlist ] || tar -C $T-v -xf "$1" $(cat $T-vlist) || return 1
	while IFS= read -r _vf; do
		[ "$(sha256sum < "$2/$_vf" 2>/dev/null | cut -d' ' -f1)" = "$(sha256sum < "$T-v/$_vf" | cut -d' ' -f1)" ] || {
			echo "vibeos: $_vf is not what the zip holds" >&2; return 1; }
		_vn=$((_vn + 1))
	done < $T-vlist
	rm -rf "${T:?}-v"
	sed -n -e 's/^l[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *\([^ ]*\) -> \([^ ]*\)$/\1 \2/p' $T-tarlist |
		grep -E '^(\./)?(etc|usr/lib/systemd)/' > $T-vlinks
	while read -r _vf _vt; do
		[ "$(readlink "$2/$_vf")" = "$_vt" ] || { echo "vibeos: the link $_vf is not what the zip holds" >&2; return 1; }
		_vn=$((_vn + 1))
	done < $T-vlinks
	echo $_vn
}
unpack() {
	tar -tvf "$1" > $T-tarlist || return 1
	# every file and symlink of the archive: an old symlink there goes first. A file must not be written through
	# one, and toybox tar (0.8.12) refuses an absolute symlink where one is already ("/dev/null not under ..."):
	# the second run of a device zip over its own masks and .wants links stopped there. Directories are left
	sed -n -e 's/^-[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *//p' \
		-e 's/^l[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *[^ ]*  *\(.*\) -> .*$/\1/p' $T-tarlist | while IFS= read -r f; do
		if [ -L "$2/$f" ]; then rm -f "$2/$f"; fi
	done
	tar -C "$2" -xf "$1"
}
# wipe_ends DEV: the first and last MiB of DEV zeroed and its cached blocks dropped, before a root goes there. What
# was there before must not outlive the install: postmarketOS flashes userdata with a disk image (a GPT of boot +
# root), and a OnePlus 6T installed "whole" over it kept that GPT at blocks 1-2 and its backup in the last block;
# the initramfs then took the partition for one carrying its own GPT and could not find the root
wipe_ends() {
	nb=$(blocks4k "$1")
	[ $nb -gt 512 ] || die "$1 is too small for a root"
	dd if=/dev/zero of="$1" bs=4096 count=256 conv=notrunc 2>/dev/null &&
		dd if=/dev/zero of="$1" bs=4096 seek=$((nb - 256)) count=256 conv=notrunc 2>/dev/null ||
		die "cannot clear the start and end of $1"
	sync
	blockdev --flushbufs "$1" 2>/dev/null
	for ss in 4096 512; do
		[ "$(dd if="$1" bs=$ss skip=1 count=1 2>/dev/null | head -c 8)" != "EFI PART" ] ||
			die "$1 still carries a GPT after clearing it"
	done
}
# dtbo_for BT: the dtbo partition the ABL lays over the DTB of what boot partition BT boots (boot_a: dtbo_a), if
# the device has one; nothing for recovery or none
dtbo_for() { case $1 in boot|boot_a|boot_b) part dtbo${1#boot} > /dev/null && echo dtbo${1#boot} ;; esac; }
# zero DEV: DEV all zeros, read back
zero() {
	nz=$(blocks4k "$1")	# in 4 KiB blocks: in bytes it would pass 2 GiB on a large partition
	dd if=/dev/zero of="$1" bs=4096 count=$nz conv=notrunc 2>/dev/null || return 1
	sync
	blockdev --flushbufs "$1" 2>/dev/null
	[ "$(dd if="$1" bs=4096 count=$nz 2>/dev/null | sha256sum | cut -d' ' -f1)" = "$(dd if=/dev/zero bs=4096 count=$nz 2>/dev/null | sha256sum | cut -d' ' -f1)" ]
}
