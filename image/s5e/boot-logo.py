#!/usr/bin/env python3
"""boot-logo.py RECOVERY PANEL.png OUT: the Tab S5e's whole-tablet recovery.img (s5e/recovery-whole.sh's RECOVERY)
with VibeOS's logo in the two places that drew Debian's red swirl from power-on until Plymouth: U-Boot's built-in
logo and the first frame of the Linux slot's initramfs. PANEL.png is Plymouth's own picture of the tablet
(splash/vibeos/s5e/boot.png, which make-boot.py makes from vibeos-logo.svg: the logo on black, 297 px tall, centred
on the 2560x1600 panel), so U-Boot, the initramfs and Plymouth show one picture and nothing moves between them.

U-Boot (s5e/build-uboot.sh from the gts4lv tree, a checkout with uncommitted changes that is not in this repository,
so a swap and not a build) carries the swirl as drivers/video/u_boot_logo.bmp, 242x300 at 8 bits a pixel, 73874
bytes, inside u-boot-nodtb.bin. Built without CONFIG_VIDEO_LOGO_GTS4LV and with CONFIG_NO_FB_CLEAR, its show_splash
draws it with video_bmp_display(-4, 4, align) in the top right corner, at 2315,4 (its right edge 3 px from the panel's),
over what Samsung's bootloader left on the panel, which it does not clear (the binary is checked for that call). The
new logo is a BMP of the same 73874 bytes in its place (RLE8 and zero-padded; CONFIG_VIDEO_BMP_RLE8 is on): 2560
wide, so U-Boot puts it at x 0, and 1596 tall, PANEL.png's rows 4 to 1599, so it covers the whole panel but the top
4 rows, which U-Boot cannot reach from y 4: Samsung's bootloader's picture goes, PANEL.png's comes. Its colours go to
a palette of 256 (Pillow's maximum coverage, one k-means pass, no dithering): black stays exact, no channel more than
MAXDIFF off (checked). The rows are run-length coded with no deltas and each one exactly the panel's width, as U-Boot's
RLE8 decoder needs (its end of line steps back by the width). The panel as U-Boot leaves it is worked out twice: by
Pillow's own BMP decoder, and by a copy of U-Boot's video_bmp_display and RLE8 decoder (the same arithmetic on the
framebuffer of U-Boot's DTB, which must stay inside it). Nothing else of u-boot-nodtb.bin changes (checked), and the
U-Boot boot image is packed again as recovery-whole.sh packs it: the image header, the DTB after U-Boot and the
recovery_dtbo kept, only the kernel's size and the dtbo's offset written.

The initramfs (the slot's ramdisk: a gzip -9n newc cpio, then the padded regulatory.db archive) carries the swirl's
frame as /splash.bgra.gz, which s5e/init writes to /dev/fb0 at once: PANEL.png as 2560x1600 BGRA (alpha 255, as
before), gzip -9n. Every other member, the cpio's headers but the size, the regulatory.db archive and the slot's
kernel, DTB and header but the ramdisk's size stay.

Each change is proved first by the unchanged rewrite giving the input back byte for byte, and after by the reverse
swap on the output (the swirl's BMP and frame put back) giving RECOVERY again, byte for byte. Writes OUT/recovery.img,
OUT/uboot.img (its first 4 MiB, for the boot partition) and, for the record: u-boot.bin and u-boot-before.bin,
logo.bmp and logo-before.bmp, splash.bgra.gz and splash-before.bgra.gz, uboot-screen.png and uboot-screen-before.png
(the panel as U-Boot leaves it, by the copy of its decoder, over a grey stand-in for Samsung's picture). Removes
nothing. Needs python3-pil and gzip."""
import gzip, hashlib, io, os, struct, subprocess, sys, zlib

from PIL import Image, ImageChops

if len(sys.argv) != 4:
    sys.exit(__doc__.split("\n\n")[0])
rec, panel, out = sys.argv[1:4]
HERE = os.path.dirname(os.path.abspath(__file__))
PAGE, LIN, SLOT, PART, TAIL = 4096, 4 << 20, 34 << 20, 72744960, 524288
SWIRL = "8a0e7a2da838e2c8539ff2de2326398b98f314a9fea06291f39edfec9dd095fd"      # u_boot_logo.bmp, Debian's swirl
FRAME = "8dd8b8aae44a56de80128c1d9c3874cf754ca346e45374955bf88ed3a1e93022"      # /splash.bgra.gz, the same swirl
BMPSIZE, MAXDIFF = 73874, 8
W, H = 2560, 1600               # U-Boot's simple-framebuffer (checked in its DTB) and the frame s5e/init writes
X_, Y_ = -4, 4                  # show_splash: video_bmp_display(dev, logo, -4, 4, true)
NAMES = ("recovery.img", "uboot.img", "u-boot.bin", "u-boot-before.bin", "logo.bmp", "logo-before.bmp",
         "splash.bgra.gz", "splash-before.bgra.gz", "uboot-screen.png", "uboot-screen-before.png")
os.makedirs(out, exist_ok=True)
for n in NAMES:
    assert not os.path.exists(os.path.join(out, n)), f"{out}/{n} exists"
sha = lambda b: hashlib.sha256(b).hexdigest()
d = open(rec, "rb").read()
for o, what in ((0, "U-Boot"), (LIN, "LineageOS's recovery"), (SLOT, "the Linux slot")):
    assert d[o:o + 8] == b"ANDROID!", f"no Android image ({what}) at {o >> 20} MiB of {rec}"


# ---- U-Boot: the first 4 MiB, as recovery-whole.sh splits and packs it
def split_head(h):
    ks, kaddr, rs, raddr, ss, saddr, taddr, ps, hv = struct.unpack_from("<9I", h, 8)
    assert ps == PAGE and hv == 1 and rs == 0 and ss == 0
    dtbo_size, dtbo_off = struct.unpack_from("<IQ", h, 1632)
    z = zlib.decompressobj(31)
    u = z.decompress(h[PAGE:PAGE + ks])
    dtb = z.unused_data
    assert z.eof and dtb[:4] == b"\xd0\x0d\xfe\xed" and struct.unpack(">I", dtb[4:8])[0] == len(dtb), "no single DTB after U-Boot"
    assert dtbo_off == PAGE + ks + (-ks) % PAGE
    return u, dtb, h[dtbo_off:dtbo_off + dtbo_size]


def head(h0, u, dtb, dtbo):
    k = gzip.compress(u, 9, mtime=0) + dtb
    h = bytearray(h0[:PAGE])
    struct.pack_into("<I", h, 8, len(k))
    struct.pack_into("<Q", h, 1636, PAGE + len(k) + (-len(k)) % PAGE)
    img = bytes(h) + k + b"\0" * ((-len(k)) % PAGE) + dtbo + b"\0" * ((-len(dtbo)) % PAGE)
    assert len(img) <= LIN
    return img + b"\0" * (LIN - len(img))


def env_text(f):
    return b"\0".join(l.encode() for l in open(f).read().split("\n") if l and not l.startswith("#")) + b"\0\0"


u, dtb, dtbo = split_head(d[:LIN])
assert head(d, u, dtb, dtbo) == d[:LIN], "the U-Boot image does not come back byte for byte"
assert u[0x38:0x3c] == b"ARMd", "U-Boot is not an arm64 Image"
assert u.count(env_text(os.path.join(HERE, "uboot-whole.env"))) == 1, "U-Boot's environment is not s5e/uboot-whole.env"


def fdt_framebuffer(b):
    """width, height, stride, format of the DTB's one simple-framebuffer node"""
    off_struct, off_strings = struct.unpack_from(">II", b, 8)
    strings = lambda o: b[off_strings + o:b.index(b"\0", off_strings + o)].decode()
    i, props, found = off_struct, [], []
    while True:
        tok, = struct.unpack_from(">I", b, i); i += 4
        if tok == 1:                    # begin node
            i = (b.index(b"\0", i) + 4) & ~3
            props.append({})
        elif tok == 3:                  # property
            ln, no = struct.unpack_from(">II", b, i); i += 8
            props[-1][strings(no)] = b[i:i + ln]; i = (i + ln + 3) & ~3
        elif tok == 2:                  # end node
            p = props.pop()
            if p.get("compatible", b"").split(b"\0")[0] == b"simple-framebuffer":
                found.append(p)
        elif tok == 9:
            break
    assert len(found) == 1, f"{len(found)} simple-framebuffer nodes in U-Boot's DTB"
    p = found[0]
    return (struct.unpack(">I", p["width"])[0], struct.unpack(">I", p["height"])[0], struct.unpack(">I", p["stride"])[0],
            p["format"].rstrip(b"\0").decode())


fbw, fbh, stride, fmt = fdt_framebuffer(dtb)
assert (fbw, fbh, stride, fmt) == (W, H, 4 * W, "a8r8g8b8"), f"U-Boot's framebuffer is {fbw}x{fbh} {fmt}, stride {stride}"

# the swirl: once in u-boot-nodtb.bin, and the one show_splash draws at (-4, 4)
at = [i for i in range(len(u)) if u.startswith(b"BM" + struct.pack("<I", BMPSIZE), i) and sha(u[i:i + BMPSIZE]) == SWIRL]
assert len(at) == 1, f"Debian's swirl ({SWIRL[:16]}) is {len(at)} times in u-boot-nodtb.bin, not once"
o = at[0]
old = u[o:o + BMPSIZE]
assert struct.unpack_from("<IiiHHI", old, 14) == (40, 242, 300, 1, 8, 0), "the swirl's header"
# show_splash, built so: adrp x1 / add x1, x1 (the logo) ... mov w3, #4; mov w2, #-4; bl video_bmp_display. The
# binary is linked at 0, so an instruction's address is its offset in the file
CALL = struct.pack("<II", 0x52800083, 0x12800062)
calls = [i for i in range(0, len(u), 4) if u.startswith(CALL, i)]
assert len(calls) == 1, f"show_splash's video_bmp_display(-4, 4) is {len(calls)} times in U-Boot"
c0 = calls[0]
assert struct.unpack_from("<I", u, c0 + 8)[0] >> 26 == 0x25, "no bl after mov w3, #4; mov w2, #-4"
x1 = None
for a in range(c0 - 4, c0 - 32, -4):
    ins, = struct.unpack_from("<I", u, a)
    if ins & 0x9f00001f == 0x90000001:          # adrp x1
        imm = ((ins >> 29) & 3) | (((ins >> 5) & 0x7ffff) << 2)
        imm -= (imm & 0x100000) << 1
        x1 = (a & ~0xfff) + (imm << 12)
        for b_ in range(a + 4, c0, 4):
            ins2, = struct.unpack_from("<I", u, b_)
            if ins2 & 0xffc003ff == 0x91000021:     # add x1, x1, #imm12
                x1 += (ins2 >> 10) & 0xfff
                break
        else:
            x1 = None
        break
assert x1 == o, f"show_splash does not draw the swirl at {o} (x1 = {x1})"


# ---- the new logo: PANEL.png's rows Y_..H-1, all W columns, RLE8
P = Image.open(panel).convert("RGB")
assert P.size == (W, H), f"{panel} is {P.size}, not the panel's {W}x{H}"
box = P.getbbox()
assert box and box[1] >= Y_, f"{panel}: its picture reaches above row {Y_}, which U-Boot does not draw"
crop = P.crop(box)
q = crop.quantize(256, method=Image.Quantize.MAXCOVERAGE, kmeans=1, dither=Image.Dither.NONE)
pal = q.getpalette()[:768]
pal += [0] * (768 - len(pal))
qr = q.convert("RGB")
diff = list(ImageChops.difference(crop, qr).getdata())
worst = max(max(p) for p in diff)
assert worst <= MAXDIFF, f"the palette leaves a channel {worst} off"
assert all(b == (0, 0, 0) for a, b in zip(crop.getdata(), qr.getdata()) if a == (0, 0, 0)), "black is not kept exact"
BLACK = [i for i in range(256) if pal[3 * i:3 * i + 3] == [0, 0, 0]][0]
# the expected panel after U-Boot (rows Y_.. of the quantised picture) and its rows of palette indices
want = Image.new("RGB", (W, H))
want.paste(qr, box[:2])
qi = q.tobytes()
cw = box[2] - box[0]


def runs_black(n):
    o_ = b""
    while n > 0:
        k = min(255, n); o_ += bytes((k, BLACK)); n -= k
    return o_


def rle_row(r):
    """the shortest RLE8 coding of r: runs (n, i) and absolute stretches (0, n, n indices, padded to 16 bits)"""
    n = len(r)
    INF = 1 << 30
    cost, back = [0] + [INF] * n, [None] * (n + 1)
    for i in range(n):
        ci = cost[i]
        j = i
        while j < n and j - i < 255 and r[j] == r[i]:
            j += 1
            if ci + 2 < cost[j]:
                cost[j], back[j] = ci + 2, (i, 0)
        for k in range(3, min(255, n - i) + 1):
            c = ci + 2 + k + (k & 1)
            if c < cost[i + k]:
                cost[i + k], back[i + k] = c, (i, 1)
    parts, j = [], n
    while j:
        i, ab = back[j]
        parts.append(bytes((0, j - i)) + r[i:j] + b"\0" * ((j - i) & 1) if ab else bytes((j - i, r[i])))
        j = i
    o_ = b"".join(reversed(parts))
    assert len(o_) == cost[n]
    return o_


rle = bytearray()
BH = H - Y_
for y in range(H - 1, Y_ - 1, -1):              # bottom-up: the first row is the panel's last
    if box[1] <= y < box[3]:
        r = qi[(y - box[1]) * cw:(y - box[1] + 1) * cw]
        rle += runs_black(box[0]) + rle_row(r) + runs_black(W - box[2])
    else:
        rle += runs_black(W)
    rle += b"\0\0"                              # end of line
rle += b"\0\1"                                  # end of bitmap
hdr = bytearray(old[:54])
struct.pack_into("<I", hdr, 2, 54 + 1024 + len(rle))           # file size
struct.pack_into("<I", hdr, 10, 54 + 1024)                     # pixels' offset
struct.pack_into("<iiHHII", hdr, 18, W, BH, 1, 8, 1, len(rle))  # size, planes, bits, BI_RLE8, its bytes
struct.pack_into("<II", hdr, 46, 256, 0)                        # colours used, important
logo = bytes(hdr) + b"".join(bytes((pal[3 * i + 2], pal[3 * i + 1], pal[3 * i], 0)) for i in range(256)) + bytes(rle)
assert len(logo) <= BMPSIZE, f"the new logo is {len(logo)} bytes, more than the swirl's {BMPSIZE}"
newp = logo + b"\0" * (BMPSIZE - len(logo))
u2 = u[:o] + newp + u[o + BMPSIZE:]
assert len(u2) == len(u) and u2[:o] == u[:o] and u2[o + BMPSIZE:] == u[o + BMPSIZE:]
changed = [i for i in range(o, o + BMPSIZE) if u[i] != u2[i]]


# ---- the panel as U-Boot leaves it: its video_bmp_display and RLE8 decoder (drivers/video/video_bmp.c), on a
# 32-bit X8R8G8B8 framebuffer, over a stand-in for Samsung's picture. Every write must land inside the framebuffer
def uboot_show(bmp, x, y, standin=0x40):
    fbm = bytearray([standin]) * (H * stride)
    line, bpp = stride, 4
    width, height = struct.unpack_from("<ii", bmp, 18)
    bmp_bpix, comp = struct.unpack_from("<HI", bmp, 28)
    hdr_size, = struct.unpack_from("<H", bmp, 14)
    data, = struct.unpack_from("<I", bmp, 10)
    assert bmp_bpix == 8 and width > 0 and height > 0
    palette = lambda i: bmp[14 + hdr_size + 4 * i:14 + hdr_size + 4 * i + 3] + b"\0"   # blue, green, red, 0
    padded = (width & ~3) + 4 if width & 3 else width

    def align(a, panel_size, size):
        if a == 0x7fff:
            a = (panel_size - size) // 2
        elif a < 0:
            a = panel_size - size + a + 1
        else:
            return a
        return max(0, a)
    x, y = align(x, W, width), align(y, H, height)
    if x + width > W:
        width = W - x
    if y + height > H:
        height = H - y
    fb = (y + height) * line + x * bpp - line
    written = 0

    def put(at, px, cnt):
        nonlocal written
        assert 0 <= at and at + bpp * cnt <= len(fbm), "U-Boot would write outside the framebuffer"
        fbm[at:at + bpp * cnt] = px * cnt
        written += cnt
    bm = data
    if comp == 1:
        xx, yy = 0, height - 1
        while True:
            if bmp[bm] == 0:
                e = bmp[bm + 1]
                if e == 0:                      # end of line: back by the width, up a line
                    bm += 2; xx = 0; yy -= 1
                    fb -= width * bpp + line
                elif e == 1:
                    break
                elif e == 2:
                    xx += bmp[bm + 2]; yy -= bmp[bm + 3]
                    fb = (yy + y - 1) * line + (xx + x) * bpp
                    bm += 4
                else:                           # unencoded run
                    bm += 2
                    if 0 <= yy < height:
                        if xx < width:
                            cnt = width - xx if xx + e > width else e
                            for k in range(cnt):
                                put(fb, palette(bmp[bm + k]), 1); fb += bpp
                        xx += e
                    bm += e + (e & 1)
            else:                               # encoded run (U-Boot joins 255-runs of one colour)
                if 0 <= yy < height:
                    runlen = bmp[bm]
                    if xx < width:
                        while bmp[bm] == 0xff and bmp[bm + 2] != 0 and bmp[bm + 1] == bmp[bm + 3]:
                            runlen += bmp[bm + 2]; bm += 2
                        cnt = width - xx if xx + runlen > width else runlen
                        put(fb, palette(bmp[bm + 1]), cnt); fb += bpp * cnt
                    xx += runlen
                bm += 2
    else:
        assert comp == 0
        for i in range(height):
            for j in range(width):
                put(fb, palette(bmp[bm]), 1); bm += 1; fb += bpp
            bm += padded - width
            fb -= width * bpp + line
    img = Image.frombytes("RGB", (W, H), bytes(fbm), "raw", "BGRX")
    return img, (x, y, width, height), written


scr, place, nw = uboot_show(newp, X_, Y_)
assert place == (0, Y_, W, BH) and nw == W * BH, f"U-Boot puts the new logo at {place}, {nw} pixels"
top = scr.crop((0, 0, W, Y_))
assert top.getcolors() == [(W * Y_, (0x40, 0x40, 0x40))], "U-Boot drew above row 4"
assert ImageChops.difference(scr.crop((0, Y_, W, H)), want.crop((0, Y_, W, H))).getbbox() is None, \
    "U-Boot's decoder does not give the quantised picture"
assert Image.open(io.BytesIO(logo)).convert("RGB").tobytes() == want.crop((0, Y_, W, H)).tobytes(), \
    "Pillow's BMP decoder does not give the quantised picture"
sd = ImageChops.difference(scr.crop((0, Y_, W, H)), P.crop((0, Y_, W, H)))
smax = max(e[1] for e in sd.getextrema())
sn = W * BH - ImageChops.lighter(ImageChops.lighter(*sd.split()[:2]), sd.split()[2]).histogram()[0]
sbox = ImageChops.difference(scr, Image.new("RGB", (W, H), (0x40,) * 3)).getbbox()
scr_old, place_old, _ = uboot_show(old, X_, Y_)
sink = scr.crop((0, Y_, W, H)).getbbox()
sink = (sink[0], sink[1] + Y_, sink[2], sink[3] + Y_)

# the U-Boot image again; the reverse swap on it gives the first 4 MiB back
new_head = head(d, u2, dtb, dtbo)
u3, dtb3, dtbo3 = split_head(new_head)
assert u3 == u2 and dtb3 == dtb and dtbo3 == dtbo
hd, hn = bytearray(d[:PAGE]), bytearray(new_head[:PAGE])
for h in (hd, hn):
    h[8:12] = b"\0" * 4; h[1636:1644] = b"\0" * 8
assert hd == hn, "the U-Boot image's header changed beyond the kernel's size and the dtbo's offset"
assert head(new_head, u3[:o] + old + u3[o + BMPSIZE:], dtb3, dtbo3) == d[:LIN], "the swirl put back does not give the first 4 MiB"


# ---- the slot: Android boot image v2 at 34 MiB, to the end of RECOVERY (as recovery-whole.sh)
PARTS = ("kernel", "ramdisk", "second", "rdtbo", "dtb")


def split_slot(b):
    assert b[:8] == b"ANDROID!"
    ks, ka, rs, ra, ss, sa, ta, ps, hv, osv = struct.unpack_from("<10I", b, 8)
    assert hv == 2 and ps == PAGE
    rds, = struct.unpack_from("<I", b, 1632); ds, = struct.unpack_from("<I", b, 1648)
    p, off = {}, ps
    for k, n in zip(PARTS, (ks, rs, ss, rds, ds)):
        p[k] = b[off:off + n]; off += n + (-n) % ps
    return p, b[off:]


def join_slot(b, p, rest):
    h = bytearray(b[:PAGE])
    for k, at_ in (("kernel", 8), ("ramdisk", 16), ("second", 24), ("rdtbo", 1632), ("dtb", 1648)):
        struct.pack_into("<I", h, at_, len(p[k]))
    o_ = bytes(h)
    for k in PARTS:
        o_ += p[k] + b"\0" * ((-len(p[k])) % PAGE)
    return o_ + rest


slot = d[SLOT:]
parts, rest = split_slot(slot)
assert join_slot(slot, parts, rest) == slot, "the slot image does not come back byte for byte"
assert not rest.strip(b"\0"), "something after the slot image's DTB"
rd = parts["ramdisk"]
z = zlib.decompressobj(31)
c = z.decompress(rd)
assert z.eof
after = z.unused_data
first = rd[:len(rd) - len(after)]
regdb = after.lstrip(b"\0")
assert regdb[:6] == b"070701" and len(after) - len(regdb) == (-len(first)) % 4, "after the gzip member: not the padded regulatory.db archive"


def members(c):
    i, o_ = 0, []
    while True:
        h = c[i:i + 110]
        assert h[:6] == b"070701", f"not a newc cpio at {i}"
        f = [int(h[6 + 8 * k:14 + 8 * k], 16) for k in range(13)]
        ns, fs = f[11], f[6]
        name = c[i + 110:i + 110 + ns - 1]
        d0 = (i + 110 + ns + 3) & ~3
        o_.append([f, name, c[d0:d0 + fs]])
        i = (d0 + fs + 3) & ~3
        if name == b"TRAILER!!!":
            return o_, c[i:]


def cpio(ms):
    b = bytearray()
    for f, name, data in ms:
        f = f[:6] + [len(data)] + f[7:]
        b += b"070701" + b"".join(b"%08X" % x for x in f) + name + b"\0"
        b += b"\0" * (-len(b) % 4) + data
        b += b"\0" * (-len(b) % 4)
    return bytes(b + b"\0" * (-len(b) % 512))


gz = lambda b: subprocess.run(["gzip", "-9n"], input=b, stdout=subprocess.PIPE, check=True).stdout


def ramdisk(ms):
    g = gz(cpio(ms))
    return g + b"\0" * ((-len(g)) % 4) + regdb


ms, crest = members(c)
assert not crest.strip(b"\0") and cpio(ms) == c, "the cpio does not come back byte for byte"
assert gz(c) == first, "gzip -9n does not give the ramdisk back byte for byte"
assert ramdisk(ms) == rd, "the ramdisk (cpio and regulatory.db) does not come back byte for byte"
init = [m for m in ms if m[1] == b"init"]
assert len(init) == 1 and init[0][2] == open(os.path.join(HERE, "init"), "rb").read(), "the slot's /init is not s5e/init"
fr = [m for m in ms if m[1] == b"splash.bgra.gz"]
assert len(fr) == 1 and sha(fr[0][2]) == FRAME, "the slot's /splash.bgra.gz is not the swirl's frame"
old_frame = fr[0][2]
raw_old = gzip.decompress(old_frame)
assert len(raw_old) == W * H * 4 and set(raw_old[3::4]) == {255}, "the old frame is not 2560x1600 BGRA, alpha 255"
raw = P.convert("RGBA").tobytes("raw", "BGRA")
assert len(raw) == len(raw_old) and set(raw[3::4]) == {255}
new_frame = gz(raw)
assert gzip.decompress(new_frame) == raw
assert Image.frombytes("RGB", (W, H), gzip.decompress(new_frame), "raw", "BGRX").tobytes() == P.tobytes()
fr[0][2] = new_frame
parts2 = dict(parts, ramdisk=ramdisk(ms))
new_slot = join_slot(slot, parts2, rest)
# U-Boot's load_aimg reads kernel + ramdisk + DTB + 16 KiB of the slot, which must cover it; its loadaddr and
# ramdisk_addr_r are 128 MiB each (arch/arm/mach-snapdragon/board.c)
nk, nr, nd = (len(parts2[k]) for k in ("kernel", "ramdisk", "dtb"))
assert (nk + nr + nd + 0x4000) // 512 * 512 >= len(new_slot) - len(rest) and nk + nr + nd + 0x4000 < 128 << 20

new = new_head + d[LIN:SLOT] + new_slot
assert len(new) <= PART - TAIL and len(new) % 4096 == 0, "recovery.img does not leave the partition's last 512 KiB in 4 KiB blocks"

# ---- the reverse swaps, on the output: the swirl's BMP and frame put back give RECOVERY again
u4, dtb4, dtbo4 = split_head(new[:LIN])
assert u4 == u2 and head(new, u4[:o] + old + u4[o + BMPSIZE:], dtb4, dtbo4) == d[:LIN], "the swirl's BMP put back does not give RECOVERY's first 4 MiB"
p5, rest5 = split_slot(new[SLOT:])
for k in ("kernel", "second", "rdtbo", "dtb"):
    assert p5[k] == parts[k], k
hs, hs2 = bytearray(slot[:PAGE]), bytearray(new[SLOT:SLOT + PAGE])
for h in (hs, hs2):
    h[16:20] = b"\0" * 4
assert hs == hs2, "the slot's header changed beyond the ramdisk's size"
z = zlib.decompressobj(31); c5 = z.decompress(p5["ramdisk"]); assert z.eof
ms5, _ = members(c5)
assert [m[1] for m in ms5] == [m[1] for m in ms] and [m[0][:6] + m[0][7:] for m in ms5] == [m[0][:6] + m[0][7:] for m in ms]
assert all(a[2] == b[2] for a, b in zip(ms5, ms) if a[1] != b"splash.bgra.gz"), "a member besides /splash.bgra.gz changed"
f5 = [m for m in ms5 if m[1] == b"splash.bgra.gz"][0]
assert f5[2] == new_frame
f5[2] = old_frame
back = head(new, u4[:o] + old + u4[o + BMPSIZE:], dtb4, dtbo4) + new[LIN:SLOT] + \
    join_slot(new[SLOT:], dict(p5, ramdisk=ramdisk(ms5)), rest5)
assert back == d, "the reverse swaps do not give RECOVERY back"

for n, b in (("recovery.img", new), ("uboot.img", new[:LIN]), ("u-boot.bin", u2), ("u-boot-before.bin", u),
             ("logo.bmp", logo), ("logo-before.bmp", old), ("splash.bgra.gz", new_frame), ("splash-before.bgra.gz", old_frame)):
    open(os.path.join(out, n), "wb").write(b)
scr.save(os.path.join(out, "uboot-screen.png"), optimize=True)
scr_old.save(os.path.join(out, "uboot-screen-before.png"), optimize=True)
print(f"U-Boot {len(u)} bytes ({sha(u)[:16]}): Debian's swirl at {o} ({SWIRL[:16]}, 242x300, drawn at "
      f"{place_old[0]},{place_old[1]} over Samsung's picture) -> VibeOS's logo ({sha(logo)[:16]}, {len(logo)} of its "
      f"{BMPSIZE} bytes, RLE8 {W}x{BH} at 0,{Y_}), {len(set(qr.getdata()))} colours, no channel more than {worst} off; "
      f"{len(changed)} bytes changed, all inside the logo's {BMPSIZE}")
print(f"the panel as U-Boot leaves it (its decoder, copied; Pillow's agrees): everything but rows 0-{Y_ - 1} drawn "
      f"({sbox}); against {os.path.basename(panel)}: {sn} pixels differ, none by more than {smax}; the logo's ink "
      f"{sink}, Plymouth's {box}")
print(f"initramfs: /splash.bgra.gz {len(old_frame)} -> {len(new_frame)} bytes ({FRAME[:16]} -> {sha(new_frame)[:16]}): "
      f"{os.path.basename(panel)} as {W}x{H} BGRA, byte for byte; the swirl's frame had its ink at "
      f"{Image.frombytes('RGB', (W, H), raw_old, 'raw', 'BGRX').getbbox()}; every other member and the regulatory.db archive kept")
print(f"slot: kernel, DTB, header but the ramdisk's size kept; ramdisk {len(rd)} -> {len(parts2['ramdisk'])} bytes; "
      f"U-Boot image: header but the kernel's size and the dtbo's offset, DTB and recovery_dtbo kept")
print(f"reverse: the swirl's BMP and frame put back give {os.path.basename(rec)} ({sha(d)[:16]}) again, byte for byte")
print(f"recovery.img {len(new)} bytes {sha(new)}")
print(f"uboot.img {LIN} bytes {sha(new[:LIN])}")
