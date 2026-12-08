#!/bin/sh
# recovery-whole.sh RECOVERY UBOOT OUT: the Tab S5e's boot pieces for the whole-tablet install (build-zips.sh full
# s5e), made from the dual-boot RECOVERY image of 0.1.8 (build-device.sh s5e: boot/recovery.img; U-Boot in its first
# 4 MiB, LineageOS's recovery at 4 MiB, the Linux slot image at 34 MiB). In OUT:
#   recovery.img  RECOVERY with UBOOT (s5e/build-uboot.sh's u-boot-nodtb.bin, whose default environment must be
#                 s5e/uboot-whole.env: no entry that starts Android) in its first 4 MiB, LineageOS's recovery byte for
#                 byte, and the slot image's ramdisk with /init <- s5e/init (which boots the partition named linux)
#   uboot.img     its first 4 MiB, for the boot partition: with Android gone, both partitions start U-Boot
# Every other byte stays: the U-Boot swap keeps the image header, the DTB appended to U-Boot and the recovery_dtbo
# (as build-device.sh does it); the slot keeps its kernel, DTB and header, its ramdisk every cpio member but /init and
# the regulatory.db archive after it. Each change is proved first by the unchanged rewrite giving the input back
# byte for byte, and after by the reverse swap on the output (the old U-Boot, the old /init) giving RECOVERY's bytes
# back.
set -eu
REC=${1:?RECOVERY: the 0.1.8 dual-boot recovery.img}
UB=${2:?UBOOT: u-boot-nodtb.bin built with s5e/uboot-whole.env}
OUT=${3:?OUT}
H=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$OUT"
python3 -I - "$REC" "$UB" "$H/uboot.env" "$H/uboot-whole.env" "$H/init" "$OUT" <<'EOF'
import gzip, hashlib, struct, subprocess, sys, zlib
rec, ubf, envd, envw, initf, out = sys.argv[1:7]
PAGE, LIN, SLOT, PART, TAIL = 4096, 4 << 20, 34 << 20, 72744960, 524288
# 0.1.8's s5e/init, the one the dual-boot slot carries (git show bd5e9c4:image/s5e/init)
OLD_INIT = '80455ca24d923965413d349ce070485e07f59267d6bc5617925faeaa3073896e'
d = open(rec, 'rb').read()
for o, what in ((0, 'U-Boot'), (LIN, "LineageOS's recovery"), (SLOT, 'the Linux slot')):
    assert d[o:o + 8] == b'ANDROID!', 'no Android image (%s) at %d MiB of %s' % (what, o >> 20, rec)
sha = lambda b: hashlib.sha256(b).hexdigest()[:16]

# ---- U-Boot: the first 4 MiB
def split_head(h):
    ks, kaddr, rs, raddr, ss, saddr, taddr, ps, hv = struct.unpack_from('<9I', h, 8)
    assert ps == PAGE and hv == 1 and rs == 0 and ss == 0
    dtbo_size, dtbo_off = struct.unpack_from('<IQ', h, 1632)
    z = zlib.decompressobj(31)
    u = z.decompress(h[PAGE:PAGE + ks])
    dtb = z.unused_data
    assert z.eof and dtb[:4] == b'\xd0\x0d\xfe\xed' and struct.unpack('>I', dtb[4:8])[0] == len(dtb), "no single DTB after U-Boot"
    assert dtbo_off == PAGE + ks + (-ks) % PAGE
    return u, dtb, h[dtbo_off:dtbo_off + dtbo_size]
def head(h0, u, dtb, dtbo):
    k = gzip.compress(u, 9, mtime=0) + dtb
    h = bytearray(h0[:PAGE])
    struct.pack_into('<I', h, 8, len(k))
    struct.pack_into('<Q', h, 1636, PAGE + len(k) + (-len(k)) % PAGE)
    img = bytes(h) + k + b'\0' * ((-len(k)) % PAGE) + dtbo + b'\0' * ((-len(dtbo)) % PAGE)
    assert len(img) <= LIN
    return img + b'\0' * (LIN - len(img))
def env_text(f):
    return b'\0'.join(l.encode() for l in open(f).read().split('\n') if l and not l.startswith('#')) + b'\0\0'
old_u, dtb, dtbo = split_head(d[:LIN])
assert head(d, old_u, dtb, dtbo) == d[:LIN], "the old U-Boot does not give the first 4 MiB back"
assert old_u.count(env_text(envd)) == 1, "RECOVERY's U-Boot: its default environment is not s5e/uboot.env (not 0.1.8's dual-boot image)"
u = open(ubf, 'rb').read()
assert u.count(env_text(envw)) == 1, "UBOOT: its default environment is not s5e/uboot-whole.env"
assert b'run android;' not in u and b'\0android=' not in u, "UBOOT still has the Android entry"
new_head = head(d, u, dtb, dtbo)

# ---- the slot: Android boot image v2 at 34 MiB, to the end of RECOVERY
PARTS = ('kernel', 'ramdisk', 'second', 'rdtbo', 'dtb')
def split_slot(b):
    assert b[:8] == b'ANDROID!'
    ks, ka, rs, ra, ss, sa, ta, ps, hv, osv = struct.unpack_from('<10I', b, 8)
    assert hv == 2 and ps == PAGE
    rds, = struct.unpack_from('<I', b, 1632); ds, = struct.unpack_from('<I', b, 1648)
    p, off = {}, ps
    for k, n in zip(PARTS, (ks, rs, ss, rds, ds)):
        p[k] = b[off:off + n]; off += n + (-n) % ps
    return p, b[off:]
def join_slot(b, p, rest):	# as the kit's repack-v2.py: every header field kept but the sizes (the id too)
    h = bytearray(b[:PAGE])
    for k, at in (('kernel', 8), ('ramdisk', 16), ('second', 24), ('rdtbo', 1632), ('dtb', 1648)):
        struct.pack_into('<I', h, at, len(p[k]))
    o = bytes(h)
    for k in PARTS:
        o += p[k] + b'\0' * ((-len(p[k])) % PAGE)
    return o + rest
slot = d[SLOT:]
parts, rest = split_slot(slot)
assert join_slot(slot, parts, rest) == slot, "the slot image does not come back byte for byte"
# its ramdisk: one gzip member (the cpio with /init), then, padded to 4 bytes, the regulatory.db archive
rd = parts['ramdisk']
z = zlib.decompressobj(31)
c = z.decompress(rd)
assert z.eof
after = z.unused_data
first = rd[:len(rd) - len(after)]
regdb = after.lstrip(b'\0')
assert regdb[:6] == b'070701' and len(after) - len(regdb) == (-len(first)) % 4, "after the gzip member: not the padded regulatory.db archive"
def members(c):
    i, out = 0, []
    while True:
        h = c[i:i + 110]
        assert h[:6] == b'070701', "not a newc cpio at %d" % i
        f = [int(h[6 + 8 * k:14 + 8 * k], 16) for k in range(13)]
        ns, fs = f[11], f[6]
        name = c[i + 110:i + 110 + ns - 1]
        d0 = (i + 110 + ns + 3) & ~3
        out.append([f, name, c[d0:d0 + fs]])
        i = (d0 + fs + 3) & ~3
        if name == b'TRAILER!!!':
            return out, c[i:]
def cpio(ms):
    b = bytearray()
    for f, name, data in ms:
        f = f[:6] + [len(data)] + f[7:]
        b += b'070701' + b''.join(b'%08X' % x for x in f) + name + b'\0'
        b += b'\0' * (-len(b) % 4) + data
        b += b'\0' * (-len(b) % 4)
    return bytes(b + b'\0' * (-len(b) % 512))
def gz(b):
    return subprocess.run(['gzip', '-9n'], input=b, stdout=subprocess.PIPE, check=True).stdout
def ramdisk(ms):
    g = gz(cpio(ms))
    return g + b'\0' * ((-len(g)) % 4) + regdb
ms, crest = members(c)
assert not crest.strip(b'\0') and cpio(ms) == c, "the cpio does not come back byte for byte"
assert gz(c) == first, "gzip -9n does not give the ramdisk back byte for byte"
assert ramdisk(ms) == rd, "the ramdisk (cpio and regulatory.db) does not come back byte for byte"
init = [m for m in ms if m[1] == b'init']
assert len(init) == 1 and hashlib.sha256(init[0][2]).hexdigest() == OLD_INIT, "the slot's /init is not 0.1.8's s5e/init"
new_init = open(initf, 'rb').read()
assert b'part linux' in new_init and b'echo linux > /run/gts4lv-root' in new_init, "s5e/init does not boot the partition linux"
old_init = init[0][2]
init[0][2] = new_init
parts2 = dict(parts, ramdisk=ramdisk(ms))
new_slot = join_slot(slot, parts2, rest)

new = new_head + d[LIN:SLOT] + new_slot
assert len(new) <= PART - TAIL, "recovery.img does not leave the partition's last 512 KiB free"

# ---- the reverse swaps, on the output: the old U-Boot and the old /init give RECOVERY back
u2, dtb2, dtbo2 = split_head(new[:LIN])
assert u2 == u and head(new, old_u, dtb2, dtbo2) == d[:LIN], "the old U-Boot put back does not give RECOVERY's first 4 MiB"
p3, rest3 = split_slot(new[SLOT:])
z = zlib.decompressobj(31); c3 = z.decompress(p3['ramdisk']); assert z.eof
ms3, _ = members(c3)
i3 = [m for m in ms3 if m[1] == b'init']
assert len(i3) == 1 and i3[0][2] == new_init
i3[0][2] = old_init
assert new[LIN:SLOT] == d[LIN:SLOT] and join_slot(new[SLOT:], dict(p3, ramdisk=ramdisk(ms3)), rest3) == slot, \
    "the old /init put back does not give RECOVERY's slot"
for k in ('kernel', 'second', 'rdtbo', 'dtb'):
    assert p3[k] == parts[k], k

open(out + '/recovery.img', 'wb').write(new)
open(out + '/uboot.img', 'wb').write(new[:LIN])
print('recovery.img %d bytes %s: U-Boot %s (was %s), LineageOS recovery %s kept, slot %s (was %s: /init %s, was %s)' % (
    len(new), sha(new), sha(u), sha(old_u), sha(d[LIN:SLOT]), sha(new_slot), sha(slot), sha(new_init), OLD_INIT[:16]))
print('uboot.img %d bytes %s' % (LIN, sha(new[:LIN])))
print('reverse: the old U-Boot gives the first 4 MiB of %s back (%s), the old /init its slot (%s)' % (sha(d), sha(d[:LIN]), sha(slot)))
EOF
