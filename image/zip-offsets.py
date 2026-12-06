"""zip-offsets.py ZIP: where each part of the root (rootfs.img.0, .1, ...) is in ZIP, for the installer's write step,
which reads a part straight from the package with O_DIRECT instead of through the updater's package_extract_file.
Appends vibeos-offsets.txt to ZIP, one line per part: "part N HEADER DATA BYTES" (the offsets of its local header and
of its data, and its length). Each part must be stored (not deflated), and its bytes at DATA must match its line in
the zip's own vibeos-sums.txt ("rootfs.img.N BYTES SHA256"), or nothing is written. ZIP's entries stay where they are:
only the new entry and the central directory go behind the last one. Prints the lines."""
import hashlib, re, struct, sys, zipfile

zp = sys.argv[1]
NAME = 'vibeos-offsets.txt'


def die(msg):
    sys.exit('zip-offsets: %s: %s' % (zp, msg))


def parts_of(z):
    found = []
    for i in z.infolist():
        m = re.fullmatch(r'rootfs\.img\.(\d)', i.filename)
        if m:
            found.append((int(m.group(1)), i))
    found.sort(key=lambda t: t[0])
    if not found or [k for k, _ in found] != list(range(len(found))):
        die('parts %s, not 0 to N' % [k for k, _ in found])
    return found


def where(raw, i):
    """the data offset of entry i, from its local header (which must be i's, stored)"""
    raw.seek(i.header_offset)
    h = raw.read(30)
    sig, _, _, meth, _, _, _, _, _, nl, el = struct.unpack('<IHHHHHIIIHH', h)
    if sig != 0x04034b50 or meth != 0:
        die('%s: no stored local header at %d' % (i.filename, i.header_offset))
    if raw.read(nl) != i.filename.encode():
        die('%s: another name in its local header' % i.filename)
    return i.header_offset + 30 + nl + el


with zipfile.ZipFile(zp) as z:
    if NAME in z.namelist():
        die('it has a %s already' % NAME)
    sums = {}
    for line in z.read('vibeos-sums.txt').decode().splitlines():
        f = line.split()
        if len(f) == 3:
            sums[f[0]] = (int(f[1]), f[2])
    parts = parts_of(z)
lines = []
with open(zp, 'rb') as raw:
    for k, i in parts:
        if i.compress_type != zipfile.ZIP_STORED or i.file_size != i.compress_size:
            die('%s is not stored' % i.filename)
        if i.filename not in sums or sums[i.filename][0] != i.file_size:
            die('%s: no sum of its size in vibeos-sums.txt' % i.filename)
        data = where(raw, i)
        raw.seek(data)
        h, left = hashlib.sha256(), i.file_size
        while left:
            b = raw.read(min(left, 1 << 22))
            if not b:
                die('%s: the zip ends inside it' % i.filename)
            h.update(b)
            left -= len(b)
        if h.hexdigest() != sums[i.filename][1]:
            die('%s: the bytes at %d are not the part' % (i.filename, data))
        lines.append('part %d %d %d %d\n' % (k, i.header_offset, data, i.file_size))
text = ''.join(lines)

zi = zipfile.ZipInfo(NAME, date_time=(2026, 11, 21, 12, 0, 0))
zi.compress_type = zipfile.ZIP_STORED
zi.create_system = 3
zi.external_attr = 0o100644 << 16
with zipfile.ZipFile(zp, 'a', allowZip64=True) as z:
    z.writestr(zi, text)

# read back as a reader of the new central directory sees it: the parts where the lines say, the new entry right
with zipfile.ZipFile(zp) as z, open(zp, 'rb') as raw:
    if z.read(NAME).decode() != text:
        die('%s reads back differently' % NAME)
    for (k, i), line in zip(parts_of(z), lines):
        if 'part %d %d %d %d\n' % (k, i.header_offset, where(raw, i), i.file_size) != line:
            die('rootfs.img.%d moved' % k)
    bad = z.testzip()
    if bad:
        die('CRC of %s' % bad)
sys.stdout.write(text)
