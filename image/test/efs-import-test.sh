#!/bin/bash
# efs-import-test.sh ROOTIMG: the S20 deb's r8s-efs-import run for real (qemu-user chroot) in ROOTIMG (setup-test's
# installed root, mounted read-only under a tmpfs overlay: the image is not changed) against FAKE EFS images
# (random bytes, a made-up locally administered MAC; nothing from any phone). Checks: the NV copy only when the
# md5 vouches for it, 0600 in a 0700 dir; the MAC conf in /run only; EFS byte-identical afterwards and its loop set
# read-only; nothing printed but the one-line notes; exit 0 in every case.
set -eu
export PATH="$PATH:/sbin:/usr/sbin"
ROOTIMG=${1:?root.img}
TMPDIR=${TMPDIR:?TMPDIR}
W=$(mktemp -d "$TMPDIR/efs-test.XXXX")
LO= LE= M=$W/m
F=0
ok() { echo "  ok: $*"; }
bad() { echo "  FAIL: $*"; F=$((F + 1)); }
cleanup() {
	set +e
	for m in $M/run $M/dev $M/proc $M; do mountpoint -q $m && sudo -n umount $m; done
	mountpoint -q $W/lower && sudo -n umount $W/lower
	mountpoint -q $W/up && sudo -n umount $W/up
	[ -z "$LE" ] || sudo -n losetup -d $LE
	[ -z "$LO" ] || sudo -n losetup -d $LO
	sudo -n rm -rf "${W:?}"
}
trap cleanup EXIT
mkdir -p $W/lower $W/up $M $W/efs-good/wifi $W/efs-bad/wifi
# fake EFS trees: random NV data, its md5 as Samsung's RIL forms it, and a made-up MAC
head -c 2097152 /dev/urandom > $W/efs-good/nv_data.bin
{ cat $W/efs-good/nv_data.bin; printf Samsung_Android_RIL; } | md5sum | cut -c1-32 > $W/efs-good/nv_data.bin.md5
printf '02:00:5e:10:20:30\n' > $W/efs-good/wifi/.mac.info
cp $W/efs-good/nv_data.bin $W/efs-bad/; echo 0123456789abcdef0123456789abcdef > $W/efs-bad/nv_data.bin.md5
printf 'not a mac\n' > $W/efs-bad/wifi/.mac.info
for k in good bad; do truncate -s 16M $W/efs-$k.img; mke2fs -q -t ext4 -d $W/efs-$k $W/efs-$k.img; done
sudo -n mount -o ro,loop "$ROOTIMG" $W/lower
sudo -n mount -t tmpfs tmpfs $W/up; sudo -n mkdir -p $W/up/u $W/up/w
sudo -n mount -t overlay overlay -o lowerdir=$W/lower,upperdir=$W/up/u,workdir=$W/up/w $M
sudo -n mount --make-rprivate $M	# nothing mounted in it reaches another mount (see zip-test.sh)
sudo -n mount -t proc proc $M/proc
run() {	# run CASE EFSIMG|-: one boot's r8s-efs-import, a fresh /dev and /run
	local c=$1 img=$2
	mountpoint -q $M/dev && sudo -n umount $M/dev
	mountpoint -q $M/run && sudo -n umount $M/run
	sudo -n mount -t tmpfs -o mode=755 tmpfs $M/dev; sudo -n mount -t tmpfs -o mode=755 tmpfs $M/run
	sudo -n mknod -m 666 $M/dev/null c 1 3
	if [ "$img" != - ]; then
		[ -z "$LE" ] || { sudo -n losetup -d $LE; LE=; }
		LE=$(sudo -n losetup -f --show $img)
		sudo -n mknod -m 600 $M/dev/${LE##*/} b $(stat -L -c '0x%t 0x%T' $LE | while read a b; do echo $((a)) $((b)); done)
		sudo -n mkdir -p $M/dev/disk/by-partlabel; sudo -n ln -s ../../${LE##*/} $M/dev/disk/by-partlabel/efs
		sha256sum < $img > $W/$c.before
	fi
	set +e
	sudo -n chroot $M /usr/bin/env -i PATH=/usr/sbin:/usr/bin:/sbin:/bin /usr/local/sbin/r8s-efs-import > $W/$c.out 2> $W/$c.err
	echo $? > $W/$c.rc
	set -e
	[ "$(cat $W/$c.rc)" = 0 ] && ok "$c: exit 0" || bad "$c: exit $(cat $W/$c.rc)"
	[ ! -s $W/$c.out ] && ok "$c: nothing on stdout" || bad "$c: stdout: $(head -c 200 $W/$c.out)"
	echo "  $c stderr: $(tr '\n' '|' < $W/$c.err)"
	if [ "$img" != - ]; then
		[ "$(sudo -n blockdev --getro $LE)" = 1 ] && ok "$c: EFS's device set read-only" || bad "$c: EFS's device still writable"
		sudo -n blockdev --setrw $LE; sudo -n losetup -d $LE; LE=
		[ "$(sha256sum < $img)" = "$(cat $W/$c.before)" ] && ok "$c: EFS byte-identical afterwards" || bad "$c: EFS changed"
	fi
	! grep -q -i -E '([0-9a-f]{2}:){5}[0-9a-f]{2}' $W/$c.out $W/$c.err && ok "$c: no MAC printed" || bad "$c: a MAC printed"
}
NV=$M/root/modem-private/nv_data.bin
MC=$M/run/NetworkManager/conf.d/90-r8s-wifi-mac.conf
echo "== no EFS partition"
run noefs -
! sudo -n test -e $NV && ok "noefs: no NV copy" || bad "noefs: an NV copy appeared"
echo "== EFS whose md5 does not vouch for the NV data, no MAC in it"
run bad $W/efs-bad.img
! sudo -n test -e $NV && ok "bad: no NV copy (checksum)" || bad "bad: NV copied though its md5 is wrong"
sudo -n test -e $M/root/modem-private/.nv_data.bin.new && bad "bad: the temp copy left" || ok "bad: no temp copy left"
! sudo -n test -e $MC && ok "bad: no MAC conf" || bad "bad: MAC conf from a bad .mac.info"
echo "== a good EFS (first boot)"
run good $W/efs-good.img
sudo -n cmp -s $NV $W/efs-good/nv_data.bin && ok "good: NV copied, byte for byte" || bad "good: no NV copy, or a different one"
[ "$(sudo -n stat -c %a $NV)" = 600 ] && [ "$(sudo -n stat -c %a ${NV%/*})" = 700 ] && ok "good: 0600 in a 0700 dir" ||
	bad "good: modes $(sudo -n stat -c %a $NV) ${NV%/*}=$(sudo -n stat -c %a ${NV%/*})"
sudo -n grep -qx 'wifi.cloned-mac-address=02:00:5e:10:20:30' $MC 2>/dev/null && sudo -n grep -qx 'match-device=driver:ath11k_pci' $MC &&
	ok "good: NetworkManager's cloned MAC in /run" || bad "good: no MAC conf"
echo "== the next boot: the NV copy is kept, not read again (EFS's NV data changed meanwhile)"
head -c 1024 /dev/urandom > $W/efs-good/nv_data.bin; truncate -s 16M $W/efs-good2.img; mke2fs -q -t ext4 -d $W/efs-good $W/efs-good2.img
H=$(sudo -n sha256sum $NV | cut -d" " -f1)
run again $W/efs-good2.img
[ "$(sudo -n sha256sum $NV | cut -d" " -f1)" = "$H" ] && ok "again: the first boot's NV copy kept" || bad "again: the NV copy changed"
sudo -n test -e $MC && ok "again: the MAC conf written again (every boot, /run)" || bad "again: no MAC conf"
echo "== the modem unit: starts only with the NV copy"
grep -qx 'ConditionPathExists=/root/modem-private/nv_data.bin' $M/etc/systemd/system/s5123-modem.service && ok "s5123-modem.service needs the NV copy" || bad "s5123-modem.service: no NV condition"
for l in multi-user.target.wants NetworkManager.service.wants; do
	[ "$(readlink $M/etc/systemd/system/$l/r8s-efs-import.service)" = /etc/systemd/system/r8s-efs-import.service ] && ok "enabled: $l" || bad "not in $l"
done
echo "== $F failures"
[ $F = 0 ]
