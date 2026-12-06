"""zip-parts.py ZIP: checks the parts of the root (rootfs.img.0, .1, ...) in ZIP as the installer's write step reads
them: recovery's unzip streams each one, deflated, from the package to its place. Each part must be there, deflated
or stored, and unpack to its line in the zip's own vibeos-sums.txt ("rootfs.img.N BYTES SHA256"); the "chunks COUNT
BYTES" line must count them. Prints one line per part (its size, packed and unpacked) and the zip's size. Changes
nothing."""
import hashlib, os, re, sys, zipfile

zp = sys.argv[1]


def die(msg):
    sys.exit('zip-parts: %s: %s' % (zp, msg))


with zipfile.ZipFile(zp) as z:
    sums, chunks = {}, None
    for line in z.read('vibeos-sums.txt').decode().splitlines():
        f = line.split()
        if len(f) == 3 and f[0] == 'chunks':
            chunks = (int(f[1]), int(f[2]))
        elif len(f) == 3 and re.fullmatch(r'rootfs\.img\.\d+', f[0]):
            sums[f[0]] = (int(f[1]), f[2])
    parts = []
    for i in z.infolist():
        m = re.fullmatch(r'rootfs\.img\.(\d+)', i.filename)
        if m:
            parts.append((int(m.group(1)), i))
    parts.sort(key=lambda t: t[0])
    if not parts or [k for k, _ in parts] != list(range(len(parts))):
        die('parts %s, not 0 to N' % [k for k, _ in parts])
    if chunks is None or chunks[0] != len(parts):
        die('the chunks line says %s, the zip has %d parts' % (chunks, len(parts)))
    packed = 0
    for k, i in parts:
        if i.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
            die('%s: compression %d (recovery unzips deflate and stored only)' % (i.filename, i.compress_type))
        if i.filename not in sums or sums[i.filename][0] != i.file_size:
            die('%s: no sum of its size in vibeos-sums.txt' % i.filename)
        if k < len(parts) - 1 and i.file_size != chunks[1]:
            die('%s: %d bytes, the chunks line says %d' % (i.filename, i.file_size, chunks[1]))
        if i.file_size % 4096:
            die('%s: %d bytes, not whole 4 KiB blocks (the installer writes them with O_DIRECT)' % (i.filename, i.file_size))
        h, n = hashlib.sha256(), 0
        with z.open(i) as f:
            while True:
                b = f.read(1 << 22)
                if not b:
                    break
                h.update(b)
                n += len(b)
        if n != i.file_size or h.hexdigest() != sums[i.filename][1]:
            die('%s does not unpack to its sum' % i.filename)
        packed += i.compress_size
        print('part %d %s: %d bytes, %d packed (%.0f %%)' % (
            k, 'deflated' if i.compress_type == zipfile.ZIP_DEFLATED else 'stored', i.file_size, i.compress_size,
            100.0 * i.compress_size / i.file_size))
    bad = z.testzip()
    if bad:
        die('CRC of %s' % bad)
print('parts packed: %d bytes; the zip: %d bytes' % (packed, os.path.getsize(zp)))
