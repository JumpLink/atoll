#!/system/bin/sh
# install.sh choose|auto|prepare|chunks|flush|finish: the VibeOS system zip (one root file system for every device), run by
# updater-script in LineageOS recovery. The device's own zip comes right after it, in the same recovery session.
# The one-zip install (vibeos-VERSION-DEVICE.zip, 0.1.8: this system and one device's zip in a single zip, for a new
# user) runs auto instead of choose, then the same steps, then the device zip's in the same updater-script.
#
#   choose   two questions, each a short menu (Volume Down / Up move the ">", Power chooses), answers to /tmp/vibeos.prop:
#            1. where:  existing  the partition named "linux" (or "vibeos") an earlier install made: only the system
#                                 in it is replaced (its users' files too); Android and its data stay
#                       new       a NEW partition "linux" carved from the end of userdata; Android stays, its data
#                                 is erased (a shrunk userdata cannot be kept)
#                       image     a file in Android's data, /data/lost+found/vibeos/rootfs.img; Android and its
#                                 data stay (an earlier Linux image file there is replaced)
#                       whole     all of userdata becomes "linux": Android's data is gone (asks for a second Power)
#            The S20 FE's partition is named "vibeos" instead (its boot looks for that name): existing and whole,
#            whole only after its device zip has checked the phone in this recovery session (see S20READY).
#            2. size:   new and image only (GB)
#            Only what this device's zip can boot is offered (devices this zip knows; any other: everything).
#            Nothing pressed for two minutes: cancel, nothing written.
#   auto     the one-zip install's choice, made without a question (owner, 2026-12-06: "no questions asked",
#            "automatic creating of linux partition for complete storage on device"): VibeOS takes the whole phone.
#            With userdata, it and an earlier partition of VibeOS's name behind it (a dual-boot install's) become that
#            partition up to the end of the disk (whole: Android, its data and the earlier Linux are erased). With no
#            userdata but that partition (an earlier whole install, or one a restart cut short after the table was
#            written), it is used again, all it holds erased (existing). Anything else: refused, nothing written. The
#            name is the device's (PNAME: linux, the S20 FE's vibeos). Only on the devices one-zip installs exist for.
#   The POCO X3 NFC asks nothing: a partition "linux" that carries its own GPT (an earlier install's) is used
#            as it is (existing: only the root in it is replaced, the table and Android's data are not touched); with
#            none, all of userdata becomes "linux" (whole) and gets that GPT, as the POCO's U-Boot boots it: Android
#            and its data are gone. A "linux" without a GPT of its own (an install cut short between the two) gets it.
#   prepare  new, whole: unmount Android's data (refused while something reads from it, such as this zip on the
#            internal storage), then carve or take over the partition; image: make room for the file, the Tab S5e's
#            extent list at the end of recovery cleared first (clear_extents: it names the old file's blocks). Points
#            /tmp/vibeos-root at where the root goes (a partition, or the root partition inside a "linux" that
#            carries its own GPT, through a loop device) and clears its first and last MiB (wipe_ends: an earlier
#            system's GPT or file system there must not outlive the install). The POCO's whole: the GPT tool writes
#            the partition's own GPT (nest: the ESP of ESP_MIB, the root behind it to the end) first
#   chunks   maps each part of rootfs.img (rootfs.img.0, .1, ...: LineageOS's updater cannot extract a zip entry
#            of 4 GiB or more) to /tmp/vibeos-root.N, a loop device over its bytes of the root's place (the
#            partition, or the image file, made to the root's size first)
#   (updater-script then writes each part there, and runs flush N after part N, 0 the first)
#   flush N  part N's loop device written out and let go, then the root's device written out and its pages dropped,
#            then every clean page cache (vm_drop); never fails the install (a loop device it cannot let go, finish
#            does). prepare has capped the dirty pages first (vm_tame): recovery has no swap, and the root's pages
#            of five parts, held by their loop devices, ran a Galaxy S10e out of memory into a kernel panic
#   abort    after a part could not be written: the loop devices released, SELinux and the vm settings as prepare
#            found them
#   finish   read the root back against the zip's sums, e2fsck it, record where it went (/etc/vibeos/installed-to
#            in it, /tmp/vibeos.prop for the device zip); image: the file grown to its size and pinned (chattr +i);
#            new: Android's data and /metadata formatted as LineageOS's "Format data" does.
#
# Writes nothing to efs, sec_efs, cpefs, radio, modem or persist, and prints no IMEI, serial, MAC or BD address.
ACTION=${1:-} PART=${2:-}
. /tmp/vibeos-lib.sh
set -u
SUMS=$T-sums.txt
ROOT=$T-mnt
SIZES_NEW="10 20 30 50"
SIZES_IMG="10 20 30 40 50 100"
DEVICE=$(getprop ro.product.device); [ -n "$DEVICE" ] || DEVICE=$(getprop ro.build.product)
# what each device's zip boots: the S10e's U-Boot a partition named linux; the POCO's U-Boot the GPT inside a
# linux partition (which only the POCO's own zip makes); the Tab S5e's initramfs a file in Android's data, mapped
# by its extents; the S20 FE's initramfs (in its kernel, which U-Boot starts from BOOT) the partition named vibeos:
# the whole phone (owner, 2026-11-24), LineageOS Recovery staying in RECOVERY as the way back. Any other device:
# everything is offered. PNAME: the name new and whole give the partition
AUTO= PNAME=linux
case $DEVICE in
beyond0lte|beyond0) KINDS="existing new whole" ;;
surya|karna)        KINDS="nested"; AUTO=1 ;;	# no questions (owner, 2026-11-23): see choose
gts4lvwifi|gts4lv)  KINDS="image" ;;
r8s|r8sxx)          KINDS="existing whole"; PNAME=vibeos ;;
*)                  KINDS="existing nested new image whole" ;;
esac
# the GPT tool's --name only where the name is not its own default (every call as before elsewhere)
NAMEOPT=; [ $PNAME = linux ] || NAMEOPT="--name $PNAME"
# The S20 FE's whole phone erases Android's data, and only the S20's own device zip makes the phone start again (it
# writes BOOT); without it the phone would be left with nothing to start but recovery. So whole is offered there
# only when that zip has run once in this recovery session before this one: with no VibeOS system on the phone it
# checks the phone, writes nothing to it, and leaves S20READY (/tmp is this session's). Then this zip, then the
# device zip again
S20READY=/tmp/vibeos-ready-s20
S20WAIT=
case $DEVICE in r8s|r8sxx) grep -qx device=s20 $S20READY 2>/dev/null || S20WAIT=1 ;; esac
can() { case " $KINDS " in *" $1 "*) return 0 ;; esac; return 1; }
ESP_MIB=480	# the POCO's ESP, as its k22 image has it (blocks 2048-124927 of 4 KiB): the device zip writes esp.img there
VP=$T-part
# the root file system's size in the zip, as a string (over 2 GiB)
RB=$(grep '^rootfs ' $SUMS 2>/dev/null | cut -d' ' -f2)
fits() { [ "$(expr "$1" \>= "$RB")" = 1 ]; }	# fits BYTES
# partition N of DISK: sda31, mmcblk0p31, loop0p31
pdev() { case $DISK in *[0-9]) echo ${DISK}p$1 ;; *) echo $DISK$1 ;; esac; }
unmount_android() {
	for m in $(cut -d' ' -f2 /proc/mounts | grep -E '^/(data|sdcard|storage|metadata)(/|$)' | sort -r); do
		umount $m 2>/dev/null && continue
		case $m in /metadata) umount -l $m 2>/dev/null && continue ;; esac
		die "cannot unmount $m: something reads from it. Is this zip on the internal storage ($ZIP)? This install erases it: use adb sideload"
	done
	! cut -d' ' -f2 /proc/mounts | grep -q -E '^/(data|metadata)(/|$)' || die "Android's data is still mounted"
}
# an existing linux/vibeos partition: EX=name, EXK=part|nested, EXB=bytes the root gets there
existing() {
	EX= EXK= EXB=
	for n in linux vibeos; do
		d=$(part $n) || continue
		EX=$n
		set -- $(nested "$d")
		if [ $# = 3 ]; then EXK=nested EXB=$(expr \( $3 - $2 + 1 \) \* $1)
		else EXK=part EXB=$(expr $(sectors512 "$d") \* 512); fi
		return 0
	done
}
# Android's data free for an image file, in GB (an earlier image counts as free: it is replaced)
image_room() {
	FREE=0 OLDIMG=
	mount_data && data_ext4 && [ -d /data/lost+found ] || return 1
	FREE=$(($(stat -f -c %a /data) / (1073741824 / $(stat -f -c %S /data))))
	for f in $OLD_IMGS; do [ -f $f ] && { OLDIMG="$OLDIMG $f"; FREE=$((FREE + $(stat -c %b $f) / 2097152)); }; done
	return 0
}
# clear_extents: the Tab S5e's device zip writes where the image file lies on userdata (its extents) into the last
# 512 KiB of the recovery partition, after a "GTS4LV-EXTENTS 1" line, and the tablet's initramfs maps its root by that
# list. The new image file lies elsewhere, and the old one's blocks go back to Android: the list goes first, before
# the old file, so that until the device zip writes the new one the initramfs finds no list and stays, instead of
# mounting (or checking with e2fsck -fy) blocks that are now Android's. A recovery partition without the list (any
# other device) is not touched.
clear_extents() {
	# ce_*: guard and sysname set n, x and d in this shell, as every function here shares its variables
	ce_r=$(part recovery) || return 0
	guard $ce_r
	ce_n=$(sectors512 $ce_r) && [ "$ce_n" -gt 1024 ] || return 0
	ce_at=$((ce_n - 1024))
	[ "$(dd if=$ce_r bs=512 skip=$ce_at count=1 2>/dev/null | head -c 14)" = GTS4LV-EXTENTS ] || return 0
	dd if=/dev/zero of=$ce_r bs=512 seek=$ce_at count=1024 conv=notrunc 2>$T-ce.err ||
		die "cannot clear the old extent list at the end of recovery ($(cat $T-ce.err))"
	sync
	[ -z "$(dd if=$ce_r bs=512 skip=$ce_at count=1024 2>/dev/null | tr -d '\000' | head -c 1)" ] ||
		die "the old extent list at the end of recovery was not cleared"
	say "  the old image's extent list cleared: VibeOS starts again once the device zip has run"
}
# auto_choose: the POCO's choice, made without a question (see the top)
other() { if [ -e $BY/userdata ]; then say "No other partition is changed: Android's data stays as it is."; else say "No other partition is changed."; fi; }
auto_choose() {
	existing
	[ -z "$EX" ] || [ $EX = linux ] || die "a partition named '$EX' is there: the POCO boots only one named linux. Nothing was changed"
	if [ -n "$EX" ] && [ $EXK = nested ]; then
		fits $EXB || die "the partition $EX has room for $(expr $EXB / 1048576) MiB, the system needs $(expr $RB / 1048576) MiB"
		printf 'mode=existing\nkind=nested\nname=%s\n' $EX >> $P
		say "VibeOS goes into the partition '$EX' of an earlier install ($(expr $EXB / 1073741824) GB): its system is replaced."
		other
	elif [ -n "$EX" ]; then
		fits $(expr $EXB - 536870912) || die "the partition $EX has room for $(expr $EXB / 1048576) MiB, the system needs $(expr $RB / 1048576) MiB and the boot partition 480"
		printf 'mode=existing\nkind=nested\nname=%s\nnest=1\n' $EX >> $P
		say "VibeOS goes into the partition '$EX' of an earlier install: what it holds is ERASED."
		other
	else
		[ -e $BY/userdata ] || die "no userdata and no linux partition"
		DISK=$(disk_of $BY/userdata)
		$VP plan-whole $DISK > $T-whole.txt 2> $T-whole.err || die "VibeOS cannot take this phone's userdata: $(cat $T-whole.err | tr '\n' ' ')"
		printf 'mode=whole\nkind=nested\nname=linux\n' >> $P
		say "VibeOS takes all of Android's data partition, as a new partition 'linux'."
		say "Android, its apps and its data are ERASED. With the device zip, every power-on starts VibeOS."
	fi
	say "$SEP"
}
# nest_root PARTITION: the POCO's layout in PARTITION (a GPT of its own: the ESP, then the root to its end, as the k22
# image has it), its old start and end cleared first; RDEV the root inside it (a loop device), ODEV the partition
nest_root() {
	wipe_ends "$1"
	OUT=$($VP nest "$1" $ESP_MIB 2> $T-nest.err) || die "cannot write the partition table inside '$NAME': $(cat $T-nest.err)"
	set -- $1 $OUT
	[ "${2:-}" = nest ] || die "the partition tool said: $OUT"
	blockdev --flushbufs "$1" 2>/dev/null
	KIND=nested DEVP=$1
	open_root
}
gbytes() {	# literal byte counts (mksh math is 32-bit)
	case $1 in
	10) echo 10737418240 ;; 20) echo 21474836480 ;; 30) echo 32212254720 ;; 40) echo 42949672960 ;;
	50) echo 53687091200 ;; 100) echo 107374182400 ;; *) die "bad size $1" ;;
	esac
}

case "$ACTION" in
auto)
	: > $P
	chmod 755 $VP
	[ -n "$BY" ] || die "no partitions by name (no userdata, linux or recovery)"
	[ -s $SUMS ] && [ -n "$RB" ] || die "the zip's sums are missing"
	case $DEVICE in
	beyond0lte|beyond0|r8s|r8sxx) ;;
	*) die "the one-zip install is for the Galaxy S10e and the Galaxy S20 FE, not ${DEVICE:-this device}. Nothing was changed" ;;
	esac
	say " "
	say "VibeOS for: $DEVICE. It takes the whole phone."
	existing
	if [ -e $BY/userdata ]; then
		[ -z "$EX" ] || [ $EX = $PNAME ] || die "a partition named '$EX' is there beside userdata: this phone boots only one named '$PNAME'. Nothing was changed"
		DISK=$(disk_of $BY/userdata)
		$VP $NAMEOPT plan-whole $DISK > $T-whole.txt 2> $T-whole.err || die "VibeOS cannot take this phone's userdata: $(cat $T-whole.err | tr '\n' ' '). Nothing was changed"
		printf 'mode=whole\nkind=part\nname=%s\nfull=1\n' $PNAME >> $P
		if grep -q ', over userdata$' $T-whole.txt; then
			# an earlier VibeOS partition right in front of Android's data (a phone where VibeOS came first)
			say "The VibeOS partition '$EX' in front of Android's data grows over it, to the end of the storage."
		else
			say "Android's data partition becomes VibeOS's partition '$PNAME', to the end of the storage."
			[ -z "$EX" ] || say "The earlier VibeOS partition '$EX' behind it goes too."
		fi
		say "Android, its apps and ALL data on the internal storage are ERASED."
	elif [ -n "$EX" ]; then
		[ $EX = $PNAME ] || die "a partition named '$EX' is there: this phone boots only one named '$PNAME'. Nothing was changed"
		[ $EXK = part ] || die "the partition '$EX' carries a partition table of its own, which this phone does not boot. Nothing was changed"
		fits $EXB || die "the partition $EX has room for $(expr $EXB / 1048576) MiB, the system needs $(expr $RB / 1048576) MiB. Nothing was changed"
		printf 'mode=existing\nkind=part\nname=%s\nfull=1\n' $EX >> $P
		say "VibeOS goes into the partition '$EX' of an earlier install ($(expr $EXB / 1073741824) GB)."
		say "Everything in it is ERASED."
	else
		die "no userdata and no partition '$PNAME': nothing this zip can install onto. Nothing was changed"
	fi
	say "$SEP"
	;;
choose)
	: > $P
	chmod 755 $VP
	[ -n "$BY" ] || die "no partitions by name (no userdata, linux or recovery)"
	[ -s $SUMS ] && [ -n "$RB" ] || die "the zip's sums are missing"
	say " "
	say "VibeOS system for: ${DEVICE:-an unknown device}"
	if [ -n "$AUTO" ]; then auto_choose; exit 0; fi
	OPTS= GB= OLD= DISK=
	existing
	if [ -n "$EX" ]; then
		if { [ $EXK = part ] && can existing; } || { [ $EXK = nested ] && can nested; }; then
			fits $EXB || die "the partition $EX has room for $(expr $EXB / 1048576) MiB, the system needs $(expr $RB / 1048576) MiB"
			OPTS=existing GB=$(expr $EXB / 1073741824)
		fi
	elif can new && [ -e $BY/userdata ]; then
		DISK=$(disk_of $BY/userdata)
		for s in $SIZES_NEW; do $VP $NAMEOPT plan $DISK $s > /dev/null 2> $T-part.err && OPTS="$OPTS new"; [ -z "$OPTS" ] || break; done
	fi
	if can image && image_room; then
		for s in $SIZES_IMG; do [ $FREE -ge $((s + 1)) ] && { OPTS="$OPTS image"; break; }; done
	fi
	if can whole && [ -e $BY/userdata ] && [ -z "$EX" ] && [ -z "$S20WAIT" ]; then
		DISK=$(disk_of $BY/userdata)
		$VP $NAMEOPT plan-whole $DISK > $T-whole.txt 2> $T-whole.err && OPTS="$OPTS whole"
	fi
	if [ -z "$OPTS" ]; then
		case $DEVICE in
		surya|karna) die "no linux partition with its own GPT: install the POCO's VibeOS 0.1.1 zip once first (it makes it, keeping Android's data), then this one" ;;
		esac
		[ -z "$S20WAIT" ] || [ -n "$EX" ] || die "on the Galaxy S20 FE VibeOS takes the whole phone, and only VibeOS's device zip for the S20 FE makes it start afterwards. Install that zip first (it checks the phone and changes nothing), then this one, then the device zip again. Nothing was changed"
		die "this device offers no place for the system ($KINDS): $(cat $T-part.err $T-whole.err 2>/dev/null | tr '\n' ' ')"
	fi
	label() {
		case $1 in
		existing) echo "Replace VibeOS in '$EX'${GB:+ - $GB GB}" ;;
		new)      echo "New partition (ERASES Android data)" ;;
		image)    echo "Image file in Android data (all kept)" ;;
		whole)    echo "Whole device (ERASES Android data)" ;;
		[0-9]*)   echo "$1 GB" ;;
		esac
	}
	warn() { echo "Android's data and apps, and its internal storage."; }
	CONFIRM=whole
	say "Volume Up/Down: move.  Power: choose."
	say "No key for 2 minutes: cancel, no change."
	set -- $OPTS
	menu "1/2  Where to install?" "$@"
	W=$o
	case $W in
	existing) printf 'mode=existing\nkind=%s\nname=%s\n' $EXK $EX >> $P ;;
	whole)    printf 'mode=whole\nkind=part\nname=%s\n' $PNAME >> $P ;;
	new)
		S=
		for s in $SIZES_NEW; do $VP $NAMEOPT plan $DISK $s > /dev/null 2>&1 && S="$S $s"; done
		CONFIRM=
		set -- $S
		menu "2/2  Size of the new partition?" "$@"
		printf 'mode=new\nkind=part\nname=%s\nsize=%s\n' $PNAME $o >> $P ;;
	image)
		S=
		for s in $SIZES_IMG; do [ $FREE -ge $((s + 1)) ] && S="$S $s"; done
		[ -z "$OLDIMG" ] || say "The Linux image file there now is replaced."
		CONFIRM=
		set -- $S
		menu "2/2  Size of the image file? (1 GB stays free)" "$@"
		printf 'mode=image\nkind=image\nimage=%s\nsize=%s\n' $IMG $o >> $P ;;
	esac
	data_mounted && [ $W != image ] && umount /data 2>/dev/null
	say "$SEP"
	say "Installing: $(label $W)$(get size | sed 's/^\(..*\)$/, \1 GB/')"
	;;
prepare)
	chmod 755 $VP
	MODE=$(get mode)
	loops_on	# before anything is written: the root's loop devices, here and in chunks and finish, need it
	vm_tame		# before anything is written: the dirty pages capped (put back by finish, abort and die)
	case $MODE in
	existing)
		existing
		if [ "$(get nest)" = 1 ]; then
			# the POCO's "linux" without its own GPT: it gets one
			[ "$EX" = "$(get name)" ] && [ "$EXK" = part ] || die "the partition chosen is gone"
			NAME=$EX
			guard "$(part $EX)"
			nest_root "$(part $EX)"
		else
			[ "$EX" = "$(get name)" ] && [ "$EXK" = "$(get kind)" ] || die "the partition chosen is gone"
			NAME=$EX KIND=$EXK
			open_root
			guard "$ODEV"
		fi
		;;
	new)
		DISK=$(disk_of $BY/userdata)
		unmount_android
		OUT=$($VP $NAMEOPT apply $DISK $(get size) 2> $T-part.err)
		RC=$?
		[ $RC = 3 ] && die "$(cat $T-part.err). The new partition is in the table: restart into recovery, Format data, then install again and choose the existing partition"
		[ $RC = 0 ] || die "partitioning failed ($RC): $(cat $T-part.err)"
		set -- $(echo "$OUT" | tail -n 1)
		[ "${1:-}" = created ] || die "the partition tool said: $OUT"
		RDEV=$(pdev $2); put new 1
		;;
	whole)
		DISK=$(disk_of $BY/userdata)
		unmount_android
		OUT=$($VP $NAMEOPT whole $DISK 2> $T-part.err)
		RC=$?
		[ $RC = 3 ] && [ -n "$AUTO" ] && die "$(cat $T-part.err). userdata is \"linux\" in the table now: restart into recovery and install again"
		[ $RC = 3 ] && [ "$(get full)" = 1 ] && die "$(cat $T-part.err). \"$PNAME\" reaches to the end of the storage in the table now: restart into recovery and install this zip again"
		[ $RC = 3 ] && die "$(cat $T-part.err). userdata is \"$PNAME\" in the table now: restart into recovery, install again and choose the existing partition"
		[ $RC = 0 ] || die "partitioning failed ($RC): $(cat $T-part.err)"
		set -- $(echo "$OUT" | grep '^whole ')
		[ "${1:-}" = whole ] || die "the partition tool said: $OUT"
		RDEV=$(pdev $2)
		if [ "$(get kind)" = nested ]; then
			# the POCO: the partition (no by-name link in this session) gets its own GPT, the root goes inside it
			i=0; while [ ! -b $RDEV ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
			[ -b $RDEV ] || die "no $RDEV"
			NAME=linux
			guard "$RDEV"
			nest_root "$RDEV"
		fi
		;;
	image)
		image_room || die "Android's data cannot be mounted, is not ext4 or has no lost+found"
		SIZE=$(get size)
		[ $FREE -ge $((SIZE + 1)) ] || die "Android's data has $FREE GB free; a $SIZE GB image needs $((SIZE + 1))"
		clear_extents
		for f in $OLDIMG; do
			chattr -i $f 2>/dev/null
			rm -f $f || die "cannot remove the earlier $f"
			say "  removed the earlier $f"
		done
		mkdir -p ${IMG%/*} && chmod 700 ${IMG%/*} || die "cannot create ${IMG%/*}"
		RDEV=
		;;
	*) die "nothing chosen" ;;
	esac
	if [ -n "$RDEV" ]; then
		# a new partition: the kernel knows it (BLKPG); ueventd may be slow to make its node
		i=0; while [ ! -b $RDEV ] && [ $i -lt 10 ]; do sleep 1; i=$((i + 1)); done
		if [ ! -b $RDEV ]; then
			MM=$(cat /sys/class/block/$(basename $RDEV)/dev 2>/dev/null) || die "no /sys/class/block/$(basename $RDEV)"
			mknod $RDEV b ${MM%%:*} ${MM##*:} || die "cannot make $RDEV"
		fi
		guard "$RDEV"
		# a recovery with metadata encryption keeps its map over userdata after /data is unmounted: on Whole device the
		# new partition is userdata's, still under it, and nothing could check or mount the root there. The table is
		# written; after a restart the map is gone (there is no userdata any more) and the existing partition is chosen
		HELD=$(holders "$RDEV")
		[ -z "$HELD" ] || die "Android's data is still mapped over $RDEV ($HELD): recovery keeps that map after /data is unmounted, and the root cannot be checked under it. The partition table is written: restart into recovery$( { [ -n "$AUTO" ] || [ "$(get full)" = 1 ]; } && echo ' and install again' || echo ', install again and choose the existing partition')"
		wipe_ends "$RDEV"
		ln -sf $RDEV $T-root || die "cannot link $RDEV"
		put dev "${ODEV:-$RDEV}"; put loop "$LOOP"
	fi
	;;
chunks)
	# "chunks COUNT BYTES" in the sums: COUNT parts of BYTES each (the last one the rest)
	set -- $(grep '^chunks ' $SUMS)
	[ $# = 3 ] || die "no chunks line in the sums"
	N=$2 CB=$3
	if [ "$(get kind)" = image ]; then
		TGT=$IMG
		rm -f $TGT && fallocate -l $RB $TGT || die "cannot make $TGT ($RB bytes)"
	else
		TGT=$(readlink $T-root)
		[ -b "$TGT" ] || die "no root device"
	fi
	: > $T-chunkloops
	i=0
	while [ $i -lt $N ]; do
		OFF=$(expr $i \* $CB)
		if [ $i = $((N - 1)) ]; then SZ=$(expr $RB - $OFF); else SZ=$CB; fi
		L=$(newloop) && losetup -o $OFF -S $SZ $L "$TGT" || die "cannot map part $((i + 1)) of the root"
		echo $L >> $T-chunkloops
		[ "$(expr $(sectors512 $L) \* 512)" = "$SZ" ] || die "part $((i + 1)): the loop device has the wrong size"
		ln -sf $L $T-root.$i || die "cannot link $L"
		i=$((i + 1))
	done
	;;
flush)
	# after part PART (updater-script): its loop device written out and let go, so that it holds the root's device no
	# longer; then the root's device written out and its pages dropped (the loop devices of the parts still to come
	# keep it open, and a block device's pages go by themselves only at its last close), and every clean cache
	L=$(readlink $T-root.$PART 2>/dev/null)
	if [ -n "$PART" ] && [ -b "$L" ]; then
		blockdev --flushbufs $L 2>/dev/null || echo "vibeos: flush: blockdev --flushbufs $L failed" >&2
		if losetup -d $L 2>/dev/null; then
			grep -vx "$L" $T-chunkloops > $T-chunkloops.new; mv $T-chunkloops.new $T-chunkloops
			rm -f $T-root.$PART
		else
			echo "vibeos: flush: cannot let go of $L (part $((PART + 1))): finish does" >&2
		fi
	fi
	vm_drop "part $(( ${PART:-0} + 1 ))" $(readlink $T-root 2>/dev/null) $(get loop)
	;;
abort)
	# a part of the root could not be written, and updater-script stops after this: the loop devices let go, and
	# SELinux and the vm settings as they were
	for L in $(cat $T-chunkloops 2>/dev/null); do losetup -d $L 2>/dev/null; done
	rm -f $T-chunkloops $T-root.[0-9]*
	LOOP=$(get loop); close_root
	vm_restore
	loops_off
	;;
finish)
	KIND=$(get kind) NAME=$(get name) MODE=$(get mode)
	# the parts' loop devices: flushed and gone before the root is read back from its own device or file
	sync
	for L in $(cat $T-chunkloops 2>/dev/null); do blockdev --flushbufs $L 2>/dev/null; losetup -d $L || die "cannot release $L"; done
	rm -f $T-chunkloops $T-root.[0-9]*
	case $KIND in
	image)
		[ -s $IMG ] || die "rootfs.img was not written"
		[ "$(head -c $RB $IMG | sha256sum | cut -d' ' -f1)" = "$(grep '^rootfs ' $SUMS | cut -d' ' -f3)" ] ||
			die "rootfs.img was not written correctly"
		B=$(gbytes $(get size))
		fallocate -l $B $IMG || die "cannot grow rootfs.img to $(get size) GB"
		sync
		IMGF=$IMG; open_root ;;
	*)
		RDEV=$(readlink $T-root); LOOP=$(get loop)
		[ -b "$RDEV" ] || die "no root device"
		check $RDEV rootfs $SUMS ;;
	esac
	vm_drop "the read-back"	# the whole root read: its clean pages dropped before e2fsck
	say "  checking the file system"
	fsck_root $RDEV
	grow $RDEV 65536
	mkdir -p $ROOT
	# noinit_itable: no lazy zeroing of inode tables not zeroed yet (the block groups the grow adds). Through a loop device
	# over the image file it would punch holes into the file (the loop driver turns write-zeroes into
	# FALLOC_FL_PUNCH_HOLE), and a hole has no blocks for the Tab S5e's dm-linear map; the first boot zeroes them
	mount -t ext4 -o noatime,noinit_itable $RDEV $ROOT || die "cannot mount the root file system"
	fail() { cd /; umount -D $ROOT; close_root; die "$@"; }
	[ -s $ROOT/etc/vibeos/system-image ] || fail "this is not a VibeOS system image"
	{ echo "kind=$KIND"; echo "name=$NAME"; echo "mode=$MODE"; echo "size=$(get size)"
	  echo "image=$( [ $KIND = image ] && echo $IMG)"; echo "device=$DEVICE"; } > $ROOT/etc/vibeos/installed-to ||
		fail "cannot write /etc/vibeos/installed-to"
	sync
	umount -D $ROOT || die "cannot unmount the root file system"
	fsck_root $RDEV
	close_root
	if [ $KIND = image ]; then
		sync
		# pinned: Android may not move or delete it (the Tab S5e boots it by its extents)
		chattr +i $IMG || die "chattr +i $IMG failed"
		umount /data 2>/dev/null
	fi
	if [ "$(get new)" = 1 ]; then
		say "  formatting Android's data"
		U=$BY/userdata
		if [ "$(od -An -tx1 -j 1024 -N 4 $U | tr -d ' \n')" = 1020f5f2 ]; then
			CF=
			[ "$(getprop external_storage.casefold.enabled)" = 1 ] && CF="-O casefold -C utf8"
			/system/bin/make_f2fs -f -g android -O project_quota,extra_attr $CF -O compression -O extra_attr \
				$U > $T-f2fs.log 2>&1 || die "cannot format userdata: $(lastlines $T-f2fs.log)"
		else
			/system/bin/mke2fs -F -t ext4 -b 4096 $U > $T-ext4.log 2>&1 || die "cannot format userdata: $(lastlines $T-ext4.log)"
		fi
		for m in metadata omr; do
			[ -e $BY/$m ] || continue
			/system/bin/mke2fs -F -t ext4 -b 4096 $BY/$m > $T-meta.log 2>&1 || die "cannot format $m: $(lastlines $T-meta.log)"
			break
		done
	fi
	vm_restore
	loops_off
	put done 1
	say "  the system is in: $(case $KIND in image) echo "$IMG" ;; nested) echo "the root inside '$NAME'" ;; *) echo "partition '$NAME'" ;; esac)"
	;;
*) die "usage: install.sh choose|auto|prepare|chunks|flush|finish|abort" ;;
esac
exit 0
