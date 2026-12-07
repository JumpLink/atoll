"""gpt-poco.py OUT: the partition table of a POCO X3 NFC's sda (UFS LUN 0, 4096-byte sectors), as LineageOS 22.2 has
it, into OUT (a sparse file of 30119936 sectors: made or truncated to that). It is shaped as a real one read on
2026-12-07: 32 entries of 128 bytes, one sector, at LBA 2, LBAs 3-5 zeros, first usable LBA 6, last usable 30119930;
the backup's entries at 30119931, right behind the last usable sector, LBAs 30119932-30119934 zeros, its header at
30119935; the protective MBR as that phone's (size 0xffffffff). The partitions are that phone's: their names, types,
places and attributes, userdata to the last usable LBA (as before any VibeOS). The GUIDs, the disk's and each
partition's, are made from the number and name here, as test/gpt-model.py does: no phone's own."""
import os, struct, sys, uuid, zlib

SS, NSECT, N, ESZ = 4096, 30119936, 32, 128
FIRST, LAST = 6, 30119930
ALT, BENT = NSECT - 1, LAST + 1
PARTS = [  # name, type, first, last, attributes
    ('ssd', '2C86E742-745E-4FDD-BFD8-B6A7AC638772', 6, 7, 0),
    ('persist', '6C95E238-E343-4BA8-B489-8681ED22AD0B', 8, 8199, 0),
    ('misc', '82ACC91F-357C-4A68-9C8F-689E1B1A23A1', 8200, 8455, 0),
    ('keystore', 'DE7D4029-0F5B-41C8-AE7E-F6C023A02B33', 8456, 8583, 0),
    ('frp', '91B72D4D-71E0-4CBF-9B8E-236381CFF17A', 8584, 8711, 0),
    ('minidump', '71D24153-E4E2-4275-815C-08E10959803B', 8712, 41479, 0),
    ('cust', '0FC63DAF-8483-4772-8E79-3D69D8477DE4', 41480, 303623, 0),
    ('recovery', '9D72D4E4-9958-42DA-AC26-BEA7A90B0434', 303624, 336391, 0),
    ('vbmeta_system', '1344859D-3A6A-4C14-A316-9E696B3A5400', 336392, 336407, 1 << 60),
    ('metadata', '988A98C9-2910-4123-AAEC-1CF6B1BC28F9', 336408, 340503, 0),
    ('cache', '5594C694-C871-4B5F-90B1-690A6F68E0F7', 340504, 438807, 0),
    ('exaid', 'E76FE012-3D09-4310-836C-A103CBD833C9', 438808, 537111, 0),
    ('gsort', '7C7E2B25-D52C-4829-BA6E-76408DF1B3CE', 537112, 541207, 0),
    ('ffu', '7C7E2B25-D52C-4829-BA6E-76408DF1B3CF', 541208, 543255, 0),
    ('super', '89A12DE1-5E41-4CB3-8B4C-B1441EB5DA38', 543256, 2640407, 0),
    ('userdata', '1B81E7E6-F50D-419B-A739-2AEEF8DA3335', 2640408, LAST, 0),
]
ns = uuid.UUID('6c1c6ea0-0000-4000-8000-766962656f73')
ent = bytearray(N * ESZ)
for i, (name, ty, first, last, attr) in enumerate(PARTS):
    e = memoryview(ent)[i * ESZ:(i + 1) * ESZ]
    e[0:16] = uuid.UUID(ty).bytes_le
    e[16:32] = uuid.uuid5(ns, '%d %s' % (i + 1, name)).bytes_le
    struct.pack_into('<QQQ', e, 32, first, last, attr)
    e[56:56 + 2 * len(name)] = name.encode('utf-16le')
ecrc = zlib.crc32(ent)


def header(my, alt, ent_lba):
    h = bytearray(SS)
    h[0:8] = b'EFI PART'
    struct.pack_into('<IIII', h, 8, 0x10000, 92, 0, 0)
    struct.pack_into('<QQQQ', h, 24, my, alt, FIRST, LAST)
    h[56:72] = uuid.uuid5(ns, 'disk').bytes_le
    struct.pack_into('<QIII', h, 72, ent_lba, N, ESZ, ecrc)
    struct.pack_into('<I', h, 16, zlib.crc32(bytes(h[:92])))
    return h


mbr = bytearray(SS)
mbr[446:462] = bytes.fromhex('00000100eeffffff01000000ffffffff')
mbr[510:512] = b'\x55\xaa'
fd = os.open(sys.argv[1], os.O_WRONLY | os.O_CREAT, 0o644)
os.ftruncate(fd, NSECT * SS)
os.pwrite(fd, bytes(mbr) + bytes(header(1, ALT, 2)) + bytes(ent) + bytes(3 * SS), 0)
os.pwrite(fd, bytes(ent) + bytes(3 * SS) + bytes(header(ALT, 1, BENT)), BENT * SS)
os.close(fd)
