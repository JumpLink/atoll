"""gpt-nabu.py OUT LUNS: test disks (sparse) shaped like a Xiaomi Pad 5's (nabu) on LineageOS 22.1.
OUT is sda, UFS LUN0, 30,660,608 sectors of 4096 bytes, its table as one read on a tablet on 2026-12-07: 32 entries
of 128 bytes, one sector, at LBA 2, LBAs 3-5 zeros, first usable LBA 6, last usable 30660602; the backup's entries
at 30660603, right behind the last usable sector, LBAs 30660604-30660606 zeros, its header at 30660607; the
protective MBR as that tablet's (size 0xffffffff). Its 31 partitions are that tablet's: names, types, places and
attributes (A/B bits of super and vbmeta_system_a/b among them), userdata to the last usable LBA (as before any
VibeOS: the 32nd entry, free, is where an earlier VibeOS's "linux" was).
LUNS stands in for the tablet's other LUNs (sde: slot a's and b's boot, vendor_boot, dtbo, vbmeta; sdf: modemst1/2,
fsg, fsc, persist, persistbak), the partitions a zip finds by name there, at their sizes, on one disk with a table
of sda's shape (theirs were not read). The GUIDs, the disks' and each partition's, are made here from the number
and name: no tablet's own. The disks' contents stay zeros."""
import os, struct, sys, uuid, zlib

SS, N, ESZ = 4096, 32, 128
M = 256		# 4 KiB sectors in a MiB
BASIC = 'EBD0A0A2-B9E5-4433-87C0-68B6B72699C7'
SDA = [  # name, type, first, last, attributes (as read)
    ('switch', '6A4AFEF7-0D3F-453A-8A48-6373F67FFFF0', 6, 7, 0),
    ('ssd', '2C86E742-745E-4FDD-BFD8-B6A7AC638772', 8, 15, 0),
    ('dbg', '7B00B63B-DB10-4A44-B544-14D344F55DAC', 16, 23, 0),
    ('bk01', '60CC1090-1FF1-4329-9FBA-7AA104F27F2B', 24, 31, 0),
    ('bk02', 'A2C69630-8BB1-4A8C-9D9F-38AB1D15C06C', 32, 63, 0),
    ('bk03', '53E5B8DE-C6A6-4767-875F-6B72ECBED0B0', 64, 127, 0),
    ('bk04', '30AEBF41-C0DB-4F61-B467-C454EFBE20C4', 128, 255, 0),
    ('keystore', 'DE7D4029-0F5B-41C8-AE7E-F6C023A02B33', 256, 383, 0),
    ('frp', '91B72D4D-71E0-4CBF-9B8E-236381CFF17A', 384, 511, 0),
    ('countrycode', 'AE74A94E-A7D5-4A73-87C7-2A624E5C2733', 512, 1023, 0),
    ('misc', '82ACC91F-357C-4A68-9C8F-689E1B1A23A1', 1024, 2047, 0),
    ('vm-data', 'B3D5B479-8612-4387-B18E-1D53A41D07D6', 2048, 3071, 0),
    ('bk06', '148A567D-D92F-4E05-B2D0-D425171C07DB', 3072, 4095, 0),
    ('logfs', 'BC0330EB-3410-4951-A617-03898DBE3372', 4096, 6143, 0),
    ('ffu', '7C7E2B25-D52C-4829-BA6E-76408DF1B3CF', 6144, 8191, 0),
    ('oops', 'C549751F-0A51-4334-A85E-7D3F4FDB3127', 8192, 12287, 0),
    ('devinfo', '65ADDCF4-0C5C-4D9A-AC2D-D90B5CBFCD03', 12288, 16383, 0),
    ('oem_misc1', '4EF51EBC-5BF2-410B-8970-C2CE87227DF6', 16384, 20479, 0),
    ('metadata', '988A98C9-2910-4123-AAEC-1CF6B1BC28F9', 20480, 24575, 0),
    ('bk08', '412CAAD0-E24E-4F21-84F0-E3A21693B0C9', 24576, 32603, 0),
    ('splash', 'AD99F201-DC71-4E30-9630-E19EEF553D1B', 32604, 40959, 0),
    ('bk09', '841993B6-DFC6-4B9F-8658-D75BCA388E64', 40960, 49151, 0),
    ('super', '97D7B011-54DA-4835-B3C4-917AD6E73D74', 49152, 2277375, 0x1000000000000000),
    ('vbmeta_system_a', '1344859D-3A6A-4C14-A316-9E696B3A5400', 2277376, 2277407, 0x104b000000000000),
    ('vbmeta_system_b', 'FE3AB853-5B66-4D4A-BF85-8D90AF1C2C4A', 2277408, 2277439, 0x107f000000000000),
    ('logdump', '5AF80809-AABB-4943-9168-CDFC38742598', 2277440, 2293823, 0),
    ('minidump', '71D24153-E4E2-4275-815C-08E10959803B', 2293824, 2326591, 0),
    ('rawdump', '66C9B323-F7FC-48B6-BF96-6F32E335A428', 2326592, 2359359, 0),
    ('cust', 'C3008246-512A-4FEB-8A51-068FA4AD5F6D', 2359360, 2621503, 0),
    ('rescue', '5594C694-C871-4B5F-90B1-690A6F68E0F7', 2621504, 2654271, 0),
    ('userdata', '1B81E7E6-F50D-419B-A739-2AEEF8DA3335', 2654272, 30660602, 0),
]
LUNS = [('boot_a', 128 * M), ('boot_b', 128 * M), ('vendor_boot_a', 96 * M), ('vendor_boot_b', 96 * M),
        ('dtbo_a', 32 * M), ('dtbo_b', 32 * M), ('vbmeta_a', 16), ('vbmeta_b', 16), ('modemst1', 8 * M),
        ('modemst2', 8 * M), ('fsg', 8 * M), ('fsc', 32), ('persist', 64 * M), ('persistbak', 64 * M)]
ns = uuid.UUID('6c1c6ea0-0000-4000-8000-766962656f73')


def write(path, nsect, parts, key):
    first, last = 6, nsect - 6
    ent = bytearray(N * ESZ)
    for i, (name, ty, a, b, attr) in enumerate(parts):
        assert first <= a <= b <= last
        e = memoryview(ent)[i * ESZ:(i + 1) * ESZ]
        e[0:16] = uuid.UUID(ty).bytes_le
        e[16:32] = uuid.uuid5(ns, '%s %d %s' % (key, i + 1, name)).bytes_le
        struct.pack_into('<QQQ', e, 32, a, b, attr)
        e[56:56 + 2 * len(name)] = name.encode('utf-16le')
    ecrc = zlib.crc32(ent)

    def header(my, alt, ent_lba):
        h = bytearray(SS)
        h[0:8] = b'EFI PART'
        struct.pack_into('<IIII', h, 8, 0x10000, 92, 0, 0)
        struct.pack_into('<QQQQ', h, 24, my, alt, first, last)
        h[56:72] = uuid.uuid5(ns, key + ' disk').bytes_le
        struct.pack_into('<QIII', h, 72, ent_lba, N, ESZ, ecrc)
        struct.pack_into('<I', h, 16, zlib.crc32(bytes(h[:92])))
        return h
    mbr = bytearray(SS)
    mbr[446:462] = bytes.fromhex('00000100eeffffff01000000ffffffff')
    mbr[510:512] = b'\x55\xaa'
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o644)
    os.ftruncate(fd, nsect * SS)
    os.pwrite(fd, bytes(mbr) + bytes(header(1, nsect - 1, 2)) + bytes(ent) + bytes(3 * SS), 0)
    os.pwrite(fd, bytes(ent) + bytes(3 * SS) + bytes(header(nsect - 1, 1, last + 1)), (last + 1) * SS)
    os.close(fd)


write(sys.argv[1], 30660608, SDA, 'nabu-model')
parts, at = [], 6
for name, size in LUNS:
    parts.append((name, BASIC, at, at + size - 1, 0))
    at += size
write(sys.argv[2], at + 5, parts, 'nabu-model-luns')
