"""gpt-nabu.py OUT: a test disk (OUT, sparse) with the Xiaomi Pad 5's (nabu) sda as a tablet on LineageOS 22.1 has
it (read on one from sysfs, 2026-12-06: names, starts and sizes; PARITY-nabu.txt): UFS LUN0, 30,660,608 sectors of
4096 bytes, 31 partitions in number order from sector 6 with no gaps, userdata the last up to the last usable sector.
The tablet's other LUNs (sde: slot a's and b's boot, vendor_boot, dtbo, vbmeta; sdf: modemst1/2, fsg, fsc, persist,
persistbak) are on this one disk too, in cust's place (cust is 1 GiB on the tablet, 359.75 MiB here), so that a zip
finds them by name and the harness sees what it writes there: every start from rescue on is the tablet's. The GPT
as Linux reads one of 4096-byte sectors: the protective MBR, the header at LBA 1 and its 128 entries behind it
(LBA 2-5), the backup entries and header in the last 5 sectors. Its GUIDs are made here from the partition's number
and name (and the disk's from the model's name), its type GUIDs are all "basic data" (the tablet's were not read):
nothing in it is any tablet's own. The disk's contents stay zeros."""
import struct, sys, uuid, zlib
out = sys.argv[1]
SS, TOTAL, FIRST = 4096, 30660608, 6
K, M = 1, 256		# 4 KiB sectors in 4 KiB, in a MiB
# sda in number order, the sizes in 4 KiB sectors (as read: 512-byte sizes / 8); then the other LUNs' in cust's place
SDA = [('switch', 2), ('ssd', 8), ('dbg', 8), ('bk01', 8), ('bk02', 32), ('bk03', 64), ('bk04', 128),
       ('keystore', 128), ('frp', 128), ('countrycode', 512), ('misc', 1024), ('vm-data', 1024), ('bk06', 1024),
       ('logfs', 2048), ('ffu', 2048), ('oops', 4096), ('devinfo', 4096), ('oem_misc1', 4096), ('metadata', 4096),
       ('bk08', 8028), ('splash', 8356), ('bk09', 8192), ('super', 2228224), ('vbmeta_system_a', 32),
       ('vbmeta_system_b', 32), ('logdump', 16384), ('minidump', 32768), ('rawdump', 32768), ('cust', None)]
OTHER = [('boot_a', 128 * M), ('boot_b', 128 * M), ('vendor_boot_a', 96 * M), ('vendor_boot_b', 96 * M),
         ('dtbo_a', 32 * M), ('dtbo_b', 32 * M), ('vbmeta_a', 16), ('vbmeta_b', 16), ('modemst1', 8 * M),
         ('modemst2', 8 * M), ('fsg', 8 * M), ('fsc', 32), ('persist', 64 * M), ('persistbak', 64 * M)]
TAIL = [('rescue', 32768), ('userdata', None)]
CUST_AT, CUST_SIZE = 2359360, 262144	# cust on the tablet: 4 KiB sectors 2359360 + 262144 (1 GiB)
SIZES = SDA[:-1] + [('cust', CUST_SIZE - sum(s for n, s in OTHER))] + OTHER + TAIL
assert len(SIZES) == 45
last_usable = TOTAL - 6
parts, at = [], FIRST
for n, s in SIZES:
    if s is None:
        s = last_usable - at + 1
    parts.append((n, at, s))
    at += s
assert at == last_usable + 1
# 512-byte starts and sizes as read, / 8
want = {'switch': (6, 2), 'misc': (1024, 1024), 'metadata': (20480, 4096), 'super': (49152, 2228224),
        'cust': (CUST_AT, None), 'rescue': (2621504, 32768), 'userdata': (2654272, 28006331)}
for n, a, s in parts:
    w = want.get(n)
    assert w is None or (w[0] == a and w[1] in (None, s)), (n, a, s, w)
ns = uuid.UUID('6c1c6ea0-0000-4000-8000-766962656f73')
BASIC = uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7')
NENT, ESZ = 128, 128
ent = bytearray(NENT * ESZ)
for i, (n, a, s) in enumerate(parts):
    e = memoryview(ent)[i * ESZ:(i + 1) * ESZ]
    e[0:16] = BASIC.bytes_le
    e[16:32] = uuid.uuid5(ns, 'nabu-model %d %s' % (i + 1, n)).bytes_le
    struct.pack_into('<QQQ', e, 32, a, a + s - 1, 0)
    e[56:56 + 2 * len(n)] = n.encode('utf-16le')
ecrc = zlib.crc32(ent)
disk = uuid.uuid5(ns, 'nabu-model disk')
EL = NENT * ESZ // SS	# the entries' sectors: 4
def header(cur, alt, ent_lba):
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<IIII', h, 8, 0x00010000, 92, 0, 0)
    struct.pack_into('<QQQQ', h, 24, cur, alt, FIRST, last_usable)
    h[56:72] = disk.bytes_le
    struct.pack_into('<QIII', h, 72, ent_lba, NENT, ESZ, ecrc)
    struct.pack_into('<I', h, 16, zlib.crc32(h))
    return bytes(h) + bytes(SS - 92)
mbr = bytearray(SS)
mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack('<II', 1, min(TOTAL - 1, 0xFFFFFFFF))
mbr[510:512] = b'\x55\xaa'
with open(out, 'wb') as f:
    f.truncate(TOTAL * SS)
    f.write(bytes(mbr) + header(1, TOTAL - 1, 2) + bytes(ent))
    f.seek((TOTAL - 1 - EL) * SS)
    f.write(bytes(ent) + header(TOTAL - 1, 1, TOTAL - 1 - EL))
print('%s: %d partitions, %d sectors of %d bytes; userdata #%d %d+%d' % (out, len(parts), TOTAL, SS, len(parts), parts[-1][1], parts[-1][2]))
