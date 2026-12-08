#!/bin/sh
# part-test.sh [S10E_PART]: s10e-part (the host build, src/s10e-part-host by default) on sparse disk images in a
# temporary directory: a GPT of boot + userdata made by sgdisk, plain and with two leftover entries that have a type
# GUID but no name and LBA 0-0 (an earlier multiboot layout left them on a OnePlus 6T; Linux ignores them). show,
# plan, plan-whole and whole must work on both, and whole must keep the leftovers as they are. Then --name (the
# S20 FE's partition is "vibeos"): whole and apply make that name and touch nothing else, apply finds it again, whole
# replaces an earlier one behind userdata, and a bad name is refused. Needs sgdisk and python3; no root, no devices.
# Then the read back (S10E_PART_TEST, src/s10e-part-test by default: the build with -DTEST_DROP_PRIMARY, whose image
# file ignores the writes VP_TEST_DROP names): apply and whole must find a primary the storage kept as it was (the Tab
# S5e's eMMC, 2026-12-08), put the backup back and exit 4, the disk as before; exit 5 for a primary that is neither
# table, or a backup that cannot be put back; only a warning for a backup that did not take the write; the shipped
# build must ignore VP_TEST_DROP. PT_LOOP=1 (sudo, loop devices): whole on a loop device of 512- and of 4096-byte
# sectors, its table read back past the page cache (BLKFLSBUF, O_DIRECT), and the dropped primary found there too.
# PT_DIR=DIR: the work folder (it must not exist yet), left as it is afterwards; without it a mktemp folder, removed.
set -u
export PATH=$PATH:/usr/sbin:/sbin
T=$(cd "$(dirname "$0")/.." && pwd)
P=${1:-$T/src/s10e-part-host}
PT=${2:-$T/src/s10e-part-test}
[ -x "$P" ] || { echo "no $P: make -C image/src s10e-part-host" >&2; exit 1; }
[ -x "$PT" ] || { echo "no $PT: make -C image/src s10e-part-test" >&2; exit 1; }
if [ -n "${PT_DIR:-}" ]; then
	[ ! -e "$PT_DIR" ] || { echo "$PT_DIR exists" >&2; exit 1; }
	mkdir -p "$PT_DIR" && W=$PT_DIR || exit 1
	rmw() { :; }	# (PT_DIR: every file stays)
else
	W=$(mktemp -d)
	trap 'rm -rf "$W"' EXIT
	rmw() { rm -f "$@"; }
fi
FAILS=0
ok() { echo "  ok: $*"; }
bad() { echo "  FAIL: $*"; FAILS=$((FAILS + 1)); }

# gpt IMG leftovers: entries 18 (ESP type) and 19 (Linux root, arm64) set to LBA 0-0 without a name, in both
# tables, their CRCs made right again. gpt IMG check: "ok" when both headers and entry arrays have the right CRCs and
# the arrays are the same, then the numbers of the entries with a type and LBA 0-0
cat > $W/gpt.py <<'EOF'
import struct, sys, uuid, zlib
ss = int(sys.argv[3]) if len(sys.argv) > 3 else 512
f = open(sys.argv[1], 'r+b')
def load(lba):
    f.seek(lba * ss); h = bytearray(f.read(ss))
    hsz, = struct.unpack_from('<I', h, 12)
    ent, n, esz = struct.unpack_from('<QII', h, 72)
    f.seek(ent * ss); e = bytearray(f.read(n * esz))
    return h, hsz, ent, esz, e
def leftovers(lba):
    h, hsz, ent, esz, e = load(lba)
    for i, t in ((17, 'c12a7328-f81f-11d2-ba4b-00a0c93ec93b'), (18, 'b921b045-1df0-41c3-af44-4c6f280d3fae')):
        o = i * esz
        e[o:o + esz] = bytes(esz)
        e[o:o + 16] = uuid.UUID(t).bytes_le
        e[o + 16:o + 32] = uuid.uuid5(uuid.NAMESPACE_OID, str(i)).bytes_le
    f.seek(ent * ss); f.write(e)
    struct.pack_into('<I', h, 88, zlib.crc32(e))
    struct.pack_into('<I', h, 16, 0)
    struct.pack_into('<I', h, 16, zlib.crc32(h[:hsz]))
    f.seek(lba * ss); f.write(h)
    return struct.unpack_from('<Q', h, 32)[0]
def good(lba):
    h, hsz, ent, esz, e = load(lba)
    c = bytearray(h[:hsz]); struct.pack_into('<I', c, 16, 0)
    ok = h[:8] == b'EFI PART' and struct.unpack_from('<I', h, 16)[0] == zlib.crc32(c) and \
        struct.unpack_from('<I', h, 88)[0] == zlib.crc32(e)
    return ok, e, esz, struct.unpack_from('<Q', h, 32)[0]
if sys.argv[2] == 'leftovers':
    leftovers(leftovers(1))
else:
    g1, e1, esz, alt = good(1)
    g2, e2, _, _ = good(alt)
    print('ok' if g1 and g2 and e1 == e2 else 'bad', *[i // esz + 1 for i in range(0, len(e1), esz)
          if e1[i:i + 16] != bytes(16) and e1[i + 32:i + 48] == bytes(16)])
EOF
gpt() { python3 -I $W/gpt.py "$@"; }	# IMG leftovers|check [SECTOR_SIZE]

for kind in plain leftovers; do
	echo "$kind:"
	D=$W/$kind.img
	truncate -s 64G $D
	sgdisk -o -n 1:0:+64M -c 1:boot -n 2:0:0 -c 2:userdata -t 2:8300 $D > /dev/null || { bad "sgdisk"; continue; }
	[ $kind = plain ] || gpt $D leftovers || { bad "cannot add the leftover entries"; continue; }
	[ "$(gpt $D check)" = "$( [ $kind = plain ] && echo ok || echo ok 18 19)" ] || bad "the test disk: $(gpt $D check)"
	$P --sector-size 512 show $D > $W/out 2>&1 && ok show || bad "show: $(cat $W/out)"
	$P --sector-size 512 plan $D 10 > $W/out 2>&1 && ok "plan 10" || bad "plan 10: $(cat $W/out)"
	$P --sector-size 512 plan-whole $D > $W/out 2>&1 && grep -q '^userdata (#2).*-> linux' $W/out && ok plan-whole ||
		bad "plan-whole: $(cat $W/out)"
	cp --sparse=always $D $W/w-$kind.img
	$P --sector-size 512 whole $W/w-$kind.img > $W/out 2>&1 && ok whole || bad "whole: $(cat $W/out)"
	X=$(gpt $W/w-$kind.img check)
	[ "${X%% *}" = ok ] && ok "both tables right after whole" || bad "after whole: $X"
	sgdisk -i 2 $W/w-$kind.img | grep -q "Partition name: 'linux'" && ok "#2 is linux" || bad "#2 is not linux after whole"
	if [ $kind = leftovers ]; then
		[ "$X" = "ok 18 19" ] && ok "the leftovers kept" || bad "the leftovers: $X"
	fi
	rmw $D $W/w-$kind.img
done
echo "--name vibeos:"
D=$W/n.img
truncate -s 64G $D
sgdisk -o -n 1:0:+64M -c 1:boot -n 2:0:0 -c 2:userdata -t 2:8300 $D > /dev/null || bad "sgdisk"
cp --sparse=always $D $W/wn.img
$P --sector-size 512 --name vibeos plan-whole $W/wn.img > $W/out 2>&1 && grep -q '^userdata (#2).*-> vibeos' $W/out &&
	ok "plan-whole says vibeos" || bad "plan-whole: $(cat $W/out)"
$P --sector-size 512 --name vibeos whole $W/wn.img > $W/out 2>&1 && grep -q '^whole 2 ' $W/out && ok whole || bad "whole: $(cat $W/out)"
sgdisk -i 2 $W/wn.img | grep -q "Partition name: 'vibeos'" && ok "#2 is vibeos" || bad "#2 is not vibeos after whole"
[ "$(sgdisk -p $W/wn.img | grep -c -w -e linux -e userdata)" = 0 ] && ok "no linux, no userdata" || bad "a linux or userdata left"
[ "$(gpt $W/wn.img check)" = ok ] && ok "both tables right" || bad "after whole: $(gpt $W/wn.img check)"
cp --sparse=always $D $W/a.img
$P --sector-size 512 --name vibeos apply $W/a.img 10 > $W/out 2>&1 && grep -q '^created 3 ' $W/out && ok "apply: created 3" ||
	bad "apply: $(cat $W/out)"
sgdisk -i 3 $W/a.img | grep -q "Partition name: 'vibeos'" && ok "#3 is vibeos" || bad "#3 is not vibeos"
$P --sector-size 512 --name vibeos apply $W/a.img 10 > $W/out 2>&1 && [ "$(tail -n1 $W/out)" = "exists 3" ] &&
	ok "apply again: exists 3" || bad "apply again: $(cat $W/out)"
$P --sector-size 512 apply $W/a.img 10 > $W/out 2>&1; [ "$(tail -n1 $W/out)" = "exists 3" ] &&
	bad "apply without --name took vibeos for linux" || ok "apply without --name does not take vibeos for linux"
cp --sparse=always $W/a.img $W/b.img
$P --sector-size 512 --name vibeos whole $W/b.img > $W/out 2>&1 && grep -q '^deleted 3$' $W/out && grep -q '^whole 2 ' $W/out &&
	ok "whole after apply: deleted 3, whole 2" || bad "whole after apply: $(cat $W/out)"
sgdisk -i 2 $W/b.img | grep -q "Partition name: 'vibeos'" && ! sgdisk -i 3 $W/b.img | grep -q "Partition name: 'vibeos'" &&
	ok "#2 vibeos, #3 gone" || bad "after whole: $(sgdisk -p $W/b.img | tail -n 3 | tr '\n' ' ')"
for n in userdata Linux "" vibe-os 0123456789012345678901234567890123456; do
	$P --sector-size 512 --name "$n" plan-whole $D > $W/out 2>&1 && bad "--name '$n' taken" || ok "--name '$n' refused"
done
$P --name vibeos show $D > $W/out 2>&1 && bad "--name with show taken" || ok "--name with show refused"
rmw $D $W/wn.img $W/a.img $W/b.img

# ---- the read back
# ends IMG: the sha256 of its first and last MiB (both tables and the protective MBR)
ends() { { head -c 1048576 "$1"; tail -c 1048576 "$1"; } | sha256sum | cut -d' ' -f1; }
echo "read back:"
R0=$W/r0.img
truncate -s 64G $R0
sgdisk -o -n 1:0:+64M -c 1:boot -n 2:0:0 -c 2:userdata -t 2:8300 $R0 > /dev/null || bad "sgdisk"
E0=$(ends $R0)
# rb N DROP WANT ARG...: ARG... (IMG: a copy of R0, r-N.img) run with VP_TEST_DROP=DROP, its exit code WANT
rb() {
	n=$1 drop=$2 want=$3; shift 3
	cp --sparse=always $R0 $W/r-$n.img
	args=; for a in "$@"; do [ "$a" != IMG ] || a=$W/r-$n.img; args="$args $a"; done
	VP_TEST_DROP=$drop $args > $W/out-$n 2>&1; rc=$?
	[ $rc = $want ] || { bad "$n: exit $rc, want $want: $(cat $W/out-$n)"; return 1; }
}
rb nodrop '' 0 $PT --sector-size 512 whole IMG && grep -q '^whole 2 ' $W/out-nodrop && [ "$(gpt $W/r-nodrop.img check)" = ok ] &&
	sgdisk -i 2 $W/r-nodrop.img | grep -q "Partition name: 'linux'" && ok "nothing dropped: whole, both tables right, #2 linux"
rb primary pentries,pheader 4 $PT --sector-size 512 whole IMG && grep -q '^error: this storage kept its old partition table' $W/out-primary &&
	grep -q 'put back too): nothing was changed' $W/out-primary && ! grep -q '^whole ' $W/out-primary &&
	[ "$(ends $W/r-primary.img)" = "$E0" ] && ok "whole, the primary ignored: exit 4, the backup put back, the disk as before"
rb apply pentries,pheader 4 $PT --sector-size 512 apply IMG 10 && ! grep -q '^created ' $W/out-apply &&
	[ "$(ends $W/r-apply.img)" = "$E0" ] && ok "apply, the primary ignored: exit 4, the disk as before"
rb restore pentries,pheader,restore 5 $PT --sector-size 512 whole IMG &&
	grep -q 'could not be put back as it was: the two halves differ' $W/out-restore &&
	ok "whole, the primary ignored and the backup's putting back too: exit 5, the halves differ"
rb torn pheader 5 $PT --sector-size 512 whole IMG && grep -q 'reads back as neither the old one nor the new one' $W/out-torn &&
	ok "whole, the primary's header ignored (new entries, old header): exit 5, neither table"
rb backup backup 0 $PT --sector-size 512 whole IMG &&
	grep -q '^warning: the backup partition table at LBA .* does not read back as written; the primary does' $W/out-backup &&
	grep -q '^whole 2 ' $W/out-backup && sgdisk -i 2 $W/r-backup.img 2>/dev/null | grep -q "Partition name: 'linux'" &&
	ok "whole, the backup ignored: exit 0 with a warning, the primary new"
rb shipped pentries,pheader 0 $P --sector-size 512 whole IMG && grep -q '^whole 2 ' $W/out-shipped &&
	[ "$(gpt $W/r-shipped.img check)" = ok ] && ok "the shipped build ignores VP_TEST_DROP"
truncate -s 16G $W/nest.img
$P nest $W/nest.img 480 > $W/out-nest 2>&1 && grep -q '^nest ' $W/out-nest && ok "nest: written and read back" || bad "nest: $(cat $W/out-nest)"
rmw $R0 $W/r-*.img $W/nest.img

# PT_LOOP=1: the same on loop devices (BLKFLSBUF and O_DIRECT, the storage's own bytes), sectors of 512 and 4096 bytes:
# the table made through the loop device (sgdisk takes its sector size), the tool run on it, then the file checked
if [ "${PT_LOOP:-}" = 1 ]; then
	for ss in 512 4096; do
		echo "loop device, $ss-byte sectors:"
		for c in nodrop primary; do
			I=$W/l-$ss-$c.img
			truncate -s 64G $I
			LD=$(sudo -n losetup -f --show --sector-size $ss $I) || { bad "losetup"; continue; }
			sudo -n sgdisk -o -n 1:0:+64M -c 1:boot -n 2:0:0 -c 2:userdata -t 2:8300 $LD > /dev/null; sudo -n losetup -d $LD
			[ "$(gpt $I check $ss)" = ok ] || { bad "$ss $c: no table: $(gpt $I check $ss)"; continue; }
			E1=$(ends $I)
			LD=$(sudo -n losetup -f --show -P --sector-size $ss $I) || { bad "losetup"; continue; }
			if [ $c = nodrop ]; then sudo -n $P whole $LD > $W/out-l-$ss-$c 2>&1; else sudo -n env VP_TEST_DROP=pentries,pheader $PT whole $LD > $W/out-l-$ss-$c 2>&1; fi
			rc=$?
			sudo -n losetup -d $LD
			case $c in
			nodrop) [ $rc = 0 ] && grep -q '^whole 2 ' $W/out-l-$ss-$c && [ "$(gpt $I check $ss)" = ok ] &&
					ok "$ss: whole on the loop device, both tables read back right" || bad "$ss nodrop: exit $rc: $(cat $W/out-l-$ss-$c)" ;;
			primary) [ $rc = 4 ] && [ "$(ends $I)" = "$E1" ] && ok "$ss: the primary ignored on the loop device: exit 4, the disk as before" ||
					bad "$ss primary: exit $rc: $(cat $W/out-l-$ss-$c)" ;;
			esac
			rmw $I
		done
	done
fi
[ $FAILS = 0 ] && echo "all ok" || { echo "$FAILS failed"; exit 1; }
