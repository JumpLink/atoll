#!/usr/bin/python3 -I
"""recovery-chroot.py RECOVERY.img DIR: a LineageOS recovery image's ramdisk unpacked into DIR (new), for running
a zip's update-binary under qemu-user as recovery would. Paths are kept inside DIR; nothing is executed.
RECOVERY.img may be a vendor_boot image (header v3, as the Xiaomi Pad 5's vendor_boot_a, whose ramdisk holds
LineageOS's recovery): its vendor ramdisk then."""
import gzip, os, stat, struct, subprocess, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.realpath(__file__)), '..', 'lib'))
import bootimg, cpio

img, R = sys.argv[1], os.path.abspath(sys.argv[2])
data = open(img, 'rb').read()
if data[:8] == b'VNDRBOOT':
    # vendor_boot header v3: magic, version, page size, kernel and ramdisk addresses, the vendor ramdisk's size,
    # cmdline[2048], tags address, name[16], header size; the ramdisk at the first page after the header
    ver, page, _, _, rsize = struct.unpack_from('<5I', data, 8)
    hsize, = struct.unpack_from('<I', data, 8 + 20 + 2048 + 4 + 16)
    if ver != 3:
        sys.exit('%s: vendor_boot header v%d (only v3)' % (img, ver))
    at = (hsize + page - 1) // page * page
    rd = data[at:at + rsize]
else:
    rd = bootimg.parse(data)['ramdisk']
if rd[:2] == b'\x1f\x8b':
    rd = gzip.decompress(rd)
elif rd[:4] == b'\x02\x21\x4c\x18':
    rd = subprocess.run(['lz4', '-dc'], input=rd, capture_output=True, check=True).stdout
os.makedirs(R)
n = 0
for name, mode, body in cpio.read(rd):
    p = os.path.normpath(os.path.join(R, name.lstrip('/')))
    if not (p == R or p.startswith(R + '/')):
        continue
    t = stat.S_IFMT(mode)
    if t == stat.S_IFDIR:
        os.makedirs(p, exist_ok=True); os.chmod(p, 0o755)
    elif t == stat.S_IFLNK:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        if os.path.lexists(p):
            os.unlink(p)
        os.symlink(body.decode(), p)
    elif t == stat.S_IFREG:
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'wb').write(body); os.chmod(p, (mode & 0o755) | 0o600); n += 1
print('%s: %d files from %s' % (R, n, os.path.basename(img)))
