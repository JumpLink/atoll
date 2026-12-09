#!/bin/sh
# check-boot.sh OUTDIR [SESSION]: qemu-boot.sh only prints how often each line of a good boot is in the journal; this
# fails when one is missing. OUTDIR is qemu-boot.sh's. The lines are its own, for the default session SESSION
# (ATOLL_DEFAULT_SESSION or vibeos): the first-boot units, GDM, the session's shell, no crash. For vibeos also the shell from
# /opt/gnome-mobile and the home screen drawing, which only that session has.
set -eu
OUT=${1:?usage: check-boot.sh OUTDIR [SESSION]}
SESSION=${2:-${ATOLL_DEFAULT_SESSION:-vibeos}}
J=$OUT/journal.txt
[ -s "$J" ] || { echo "check-boot: $J is empty: no journal of the boot" >&2; exit 1; }
FAILS=0
want() {
	n=$(grep -c -E "$1" "$J" || true)
	if [ "$n" -ge 1 ]; then echo "  ok ($n): $1"; else echo "  FAIL (0): $1"; FAILS=$((FAILS + 1)); fi
}
for p in 'Reached target graphical.target' 'Finished vibeos-growroot.service' 'vibeos-device-setup.service.*skipped' \
	'Finished vibeos-ssh-keygen.service' 'Finished vibeos-ssl-cert.service' 'Started gdm.service' \
	"Started org.gnome.Shell@$SESSION.service"; do
	want "$p"
done
if [ "$SESSION" = vibeos ]; then
	want 'comm="/opt/gnome-mobile/bin/gnome-shell --mode=vibeos"'
	want 'vibeos-launcher.*gfx: drawing with'
fi
n=$(grep -c -E 'core dumped|SIGSEGV|segfault' "$J" || true)
if [ "$n" = 0 ]; then echo "  ok (0): no crash"; else echo "  FAIL ($n): core dumped|SIGSEGV|segfault"; FAILS=$((FAILS + 1)); fi
[ "$FAILS" = 0 ] || { echo "check-boot: $FAILS failed" >&2; exit 1; }
echo "check-boot: all ok"
