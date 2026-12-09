"""gpt-s5e.py OUT: a test disk (OUT, sparse) with the Galaxy Tab S5e Wi-Fi's partition table as a tablet on LineageOS
has it (read on one from sysfs, 2026-12-06: names, starts and sizes; PARITY-s5e.txt): mmcblk0, 244,285,440 sectors
of 512 bytes, 57 partitions in number order from sector 8192 with no gaps, userdata the last up to the last usable
sector. The GPT as Linux reads one of 512-byte sectors: the protective MBR, the header at LBA 1 and its 128 entries
behind it, the backup entries and header in the last 33 sectors. Its GUIDs are made here from the partition's number
and name (and the disk's from the model's name), its type GUIDs are all "basic data" (the tablet's were not read):
nothing in it is any tablet's own. The disk's contents stay zeros."""
import struct, sys, uuid, zlib
out = sys.argv[1]
SS, TOTAL, FIRST = 512, 244285440, 8192
K, M = 2, 2048		# sectors in a KiB, a MiB
# in number order; the sizes in sectors (pad's from misc at 286720, recovery 72,744,960 bytes, as read)
SIZES = [('xbl', 4 * M), ('xblbak', 4 * M), ('xbl_config', 512 * K), ('ddr', M), ('aop', M), ('tz', 4 * M),
         ('hyp', M), ('fsg', 2 * M), ('sec', 512 * K), ('abl', 4 * M), ('devinfo', 256 * K), ('bluetooth', M),
         ('bksecapp', 512 * K), ('keymaster', 512 * K), ('cmnlib', M), ('cmnlib64', M), ('apdp', 512 * K),
         ('msadp', 512 * K), ('dpo', 256 * K), ('limits', 256 * K), ('devcfg', 512 * K), ('storsec', 512 * K),
         ('vbmeta', 128 * K), ('btd', 2 * M), ('pad', None), ('modemst1', 2 * M), ('modemst2', 2 * M),
         ('fsc', 2 * M), ('ssd', 2 * M), ('persist', 32 * M), ('efs', 20 * M), ('param', 12 * M),
         ('sec_efs', 20 * M), ('misc', 2 * M), ('keystore', 2 * M), ('bota', 32 * M), ('fota', 24 * M),
         ('qupfw', 128 * K), ('dqmdbg', 16 * M), ('logfs', 8 * M), ('vk', 2 * M), ('persistent', 512 * K),
         ('steady', 4 * M), ('apnhlos', 96 * M), ('dsp', 36 * M), ('modem', 88 * M), ('dtbo', 8 * M),
         ('boot', 64 * M), ('recovery', 142080), ('system', 9633792), ('vendor', 1835008), ('product', 1228800),
         ('cache', 819200), ('hidden', 20480), ('omr', 40960), ('debug', 24576), ('userdata', None)]
assert len(SIZES) == 57
before_misc = sum(s for n, s in SIZES[:33] if s)
SIZES[24] = ('pad', 286720 - FIRST - before_misc)
last_usable = TOTAL - 34
parts, at = [], FIRST
for n, s in SIZES:
    if s is None:
        s = last_usable - at + 1
    parts.append((n, at, s))
    at += s
assert at == last_usable + 1
want = {'misc': (286720, 4096), 'dtbo': (922880, 16384), 'boot': (939264, 131072), 'recovery': (1070336, 142080),
        'system': (1212416, 9633792), 'vendor': (10846208, 1835008), 'product': (12681216, 1228800),
        'cache': (13910016, 819200), 'hidden': (14729216, 20480), 'omr': (14749696, 40960),
        'debug': (14790656, 24576), 'userdata': (14815232, 229470175)}
for n, a, s in parts:
    assert want.get(n, (a, s)) == (a, s), (n, a, s, want[n])
ns = uuid.UUID('6c1c6ea0-0000-4000-8000-766962656f73')
BASIC = uuid.UUID('ebd0a0a2-b9e5-4433-87c0-68b6b72699c7')
NENT, ESZ = 128, 128
ent = bytearray(NENT * ESZ)
for i, (n, a, s) in enumerate(parts):
    e = memoryview(ent)[i * ESZ:(i + 1) * ESZ]
    e[0:16] = BASIC.bytes_le
    e[16:32] = uuid.uuid5(ns, 'gts4lv-model %d %s' % (i + 1, n)).bytes_le
    struct.pack_into('<QQQ', e, 32, a, a + s - 1, 0)
    e[56:56 + 2 * len(n)] = n.encode('utf-16le')
ecrc = zlib.crc32(ent)
disk = uuid.uuid5(ns, 'gts4lv-model disk')
def header(cur, alt, ent_lba):
    h = bytearray(92)
    h[0:8] = b'EFI PART'
    struct.pack_into('<IIII', h, 8, 0x00010000, 92, 0, 0)
    struct.pack_into('<QQQQ', h, 24, cur, alt, 34, last_usable)
    h[56:72] = disk.bytes_le
    struct.pack_into('<QIII', h, 72, ent_lba, NENT, ESZ, ecrc)
    struct.pack_into('<I', h, 16, zlib.crc32(h))
    return bytes(h) + bytes(SS - 92)
mbr = bytearray(SS)
mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack('<II', 1, 0xFFFFFFFF)
mbr[510:512] = b'\x55\xaa'
with open(out, 'wb') as f:
    f.truncate(TOTAL * SS)
    f.write(bytes(mbr) + header(1, TOTAL - 1, 2) + bytes(ent))
    f.seek((TOTAL - 33) * SS)
    f.write(bytes(ent) + header(TOTAL - 1, 1, TOTAL - 33))
print('%s: %d partitions, %d sectors of %d bytes; userdata #57 %d+%d' % (out, len(parts), TOTAL, SS, parts[-1][1], parts[-1][2]))
