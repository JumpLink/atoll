#!/usr/bin/env python3
"""uboot-logo.py BOOT.img PANEL.png OUT.img AVBTOOL.py: the POCO X3 NFC's U-Boot boot image (BOOT.img, as
mkrecovery.py made it for the BOOT partition) with VibeOS's logo where its U-Boot draws Debian's red swirl at
power-on.

That U-Boot (sm7150-mainline/u-boot, built 2026-11-09 with local changes) carries the swirl as its built-in logo
(drivers/video/u_boot_logo.bmp: 200x200, 8 bits a pixel, a palette of 256, 41078 bytes) inside u-boot.bin. Its
show_splash blacks out what ABL left on the panel and draws that logo centred across the panel, its middle 70 px
above the panel's: at 440,1030 on the 1080x2400 panel. Plymouth then shows PANEL.png (splash/vibeos/poco/boot.png,
which make-boot.py makes from vibeos-logo.svg: the logo on black, 190 px tall, centred at 540,1131). The new logo is
PANEL.png's 200x200 at that place, and PANEL.png has nothing but black outside it (checked), so U-Boot's picture is
Plymouth's and nothing moves when Plymouth takes over. Its colours go to a palette of 256 (Pillow's maximum
coverage, one k-means pass, no dithering): black stays exact, no channel more than MAXDIFF off (checked).

The swirl is replaced in place: the same 54-byte header, the new palette and pixels, the same size; nothing else of
u-boot.bin changes (checked). mkrecovery.py then packs it into BOOT.img's own header, DTB and AVB footer, as it
made BOOT.img from LineageOS's: checked first by packing the unchanged u-boot.bin, which must give BOOT.img again,
byte for byte. The U-Boot's source is not in this repository (a checkout with uncommitted changes); the swap needs
only the binary BOOT.img carries, which is why it is a swap and not a build.

Writes OUT.img and, beside it, OUT.img.u-boot.bin (the new u-boot.bin), OUT.img.logo.bmp, OUT.img.screen.png
(the panel as U-Boot leaves it: black, and the new logo decoded from u-boot.bin) and the two files of the check
(OUT.img.u-boot-before.bin, OUT.img.again.img). Removes nothing. Needs python3-pil."""
import gzip, hashlib, io, os, struct, subprocess, sys

from PIL import Image, ImageChops

if len(sys.argv) != 5:
    sys.exit(__doc__.split("\n\n")[0])
boot, panel, out, avbtool = sys.argv[1:5]
MKREC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "mkrecovery.py")
SWIRL = "7cb9d8ad6d330879b3d7809505a11c49a9d4c4567afd27d31f6578bc3b7d5dcd"    # Debian's swirl, as built in
W, H, BW, BH, BMPSIZE = 1080, 2400, 200, 200, 41078
X0, Y0 = (W - BW) // 2, H // 2 - 70 - BH // 2      # show_splash: centred across, its middle 70 px above the panel's
MAXDIFF = 8
for f in (out, out + ".u-boot.bin", out + ".u-boot-before.bin", out + ".again.img"):
    assert not os.path.exists(f), f"{f} exists"
sha = lambda b: hashlib.sha256(b).hexdigest()

# u-boot.bin, BOOT.img's kernel (gzip, header v2 with 4096-byte pages)
d = open(boot, "rb").read()
assert d[:8] == b"ANDROID!", "not a boot image"
ks, kaddr, rs, raddr, ss, saddr, taddr, page, hv, osv = struct.unpack_from("<10I", d, 8)
assert hv == 2 and page == 4096 and rs == 0 and ss == 0, f"not mkrecovery.py's boot image (v{hv}, page {page})"
u = gzip.decompress(d[page:page + ks])
assert u[0x38:0x3c] == b"ARMd", "the kernel is not an arm64 Image (U-Boot)"

# the swirl: once in u-boot.bin, the BMP built in
at = [i for i in range(len(u)) if u.startswith(b"BM" + struct.pack("<I", BMPSIZE), i) and sha(u[i:i + BMPSIZE]) == SWIRL]
assert len(at) == 1, f"Debian's swirl ({SWIRL[:16]}) is {len(at)} times in u-boot.bin, not once"
o = at[0]
old = u[o:o + BMPSIZE]
off, hsz, bw, bh, planes, bpp, comp, isz = struct.unpack_from("<I I i i H H I I", old, 10)
assert (off, hsz, bw, bh, planes, bpp, comp, isz) == (1078, 40, BW, BH, 1, 8, 0, BW * BH), "the swirl's header"

# the new logo: PANEL.png's square where U-Boot draws, nothing outside it
P = Image.open(panel).convert("RGB")
assert P.size == (W, H), f"{panel} is {P.size}, not the panel's {W}x{H}"
rest = P.copy()
rest.paste((0, 0, 0), (X0, Y0, X0 + BW, Y0 + BH))
assert rest.getbbox() is None, f"{panel} draws outside {BW}x{BH} at {X0},{Y0}: {rest.getbbox()}"
c = P.crop((X0, Y0, X0 + BW, Y0 + BH))
q = c.quantize(256, method=Image.Quantize.MAXCOVERAGE, kmeans=1, dither=Image.Dither.NONE)
pal = q.getpalette()[:768]
pal += [0] * (768 - len(pal))
r = q.convert("RGB")
diff = list(ImageChops.difference(c, r).getdata())
worst = max(max(p) for p in diff)
assert worst <= MAXDIFF, f"the palette leaves a channel {worst} off"
assert all(b == (0, 0, 0) for a, b in zip(c.getdata(), r.getdata()) if a == (0, 0, 0)), "black is not kept exact"
idx = q.tobytes()
assert len(idx) == BW * BH
new = bytearray(old[:54])
for i in range(256):
    new += bytes((pal[3 * i + 2], pal[3 * i + 1], pal[3 * i], 0))
for y in range(BH - 1, -1, -1):             # bottom-up, 200 bytes a row (no padding)
    new += idx[y * BW:(y + 1) * BW]
assert len(new) == BMPSIZE

u2 = u[:o] + bytes(new) + u[o + BMPSIZE:]
assert len(u2) == len(u) and u2[:o] == u[:o] and u2[o + BMPSIZE:] == u[o + BMPSIZE:]
assert SWIRL not in (sha(u2[i:i + BMPSIZE]) for i in range(len(u2)) if u2.startswith(b"BM", i)), "the swirl is still in"

# the panel as U-Boot leaves it, from the BMP as it sits in the new u-boot.bin (read by Pillow's BMP decoder)
dec = Image.open(io.BytesIO(u2[o:o + BMPSIZE])).convert("RGB")
screen = Image.new("RGB", (W, H))
screen.paste(dec, (X0, Y0))
sd = list(ImageChops.difference(screen, P).getdata())
smax, sn = max(max(p) for p in sd), sum(1 for p in sd if max(p))

# packed as mkrecovery.py makes it: first the unchanged u-boot.bin, which must give BOOT.img again
open(out + ".u-boot-before.bin", "wb").write(u)
open(out + ".u-boot.bin", "wb").write(u2)
mk = lambda ub, img: subprocess.run([sys.executable, "-I", MKREC, boot, ub, img, avbtool], check=True,
                                    capture_output=True, text=True).stdout
mk(out + ".u-boot-before.bin", out + ".again.img")
assert open(out + ".again.img", "rb").read() == d, "mkrecovery.py does not make BOOT.img again from its own u-boot.bin"
log = mk(out + ".u-boot.bin", out)
n = open(out, "rb").read()
assert len(n) == len(d)
nks = struct.unpack_from("<I", n, 8)[0]
assert gzip.decompress(n[page:page + nks]) == u2, "OUT's kernel is not the new u-boot.bin"
pad = lambda x: (x + page - 1) // page * page
dtb_size = struct.unpack_from("<I", d, 1648)[0]
assert n[page + pad(nks):page + pad(nks) + dtb_size] == d[page + pad(ks):page + pad(ks) + dtb_size], "the DTB moved or changed"
hd = bytearray(d[:page]); hn = bytearray(n[:page])
for h in (hd, hn):
    h[8:12] = b"\0" * 4; h[576:608] = b"\0" * 32    # kernel size, the id over the pieces
assert hd == hn, "the header changed beyond the kernel's size and the id"
info = lambda img: subprocess.run([sys.executable, "-I", avbtool, "info_image", "--image", img], check=True,
                                  capture_output=True, text=True).stdout
strip = lambda t: "\n".join(l for l in t.splitlines() if "Digest:" not in l and "Image Size:" not in l)
assert strip(info(out)) == strip(info(boot)), "the AVB footer differs beyond the digest and the image size"
subprocess.run([sys.executable, "-I", avbtool, "verify_image", "--image", out], check=True, capture_output=True)
open(out + ".logo.bmp", "wb").write(u2[o:o + BMPSIZE])
screen.save(out + ".screen.png", optimize=True)
print(f"u-boot.bin {len(u)} bytes ({sha(u)[:16]}): Debian's swirl at {o} ({SWIRL[:16]}) -> VibeOS's logo "
      f"({sha(bytes(new))[:16]}), {len(set(r.getdata()))} colours, no channel more than {worst} off "
      f"(mean {sum(sum(p) for p in diff) / (3 * len(diff)):.3f}); nothing else of u-boot.bin changed")
print(f"the panel as U-Boot leaves it (logo at {X0},{Y0}) against {os.path.basename(panel)}: {sn} pixels differ, "
      f"none by more than {smax}")
print(f"mkrecovery.py: the old u-boot.bin gives {os.path.basename(boot)} again, byte for byte")
print(log.strip().replace("\n", "; "))
print(f"{out}: {len(n)} bytes, sha256 {sha(n)}; header, DTB and AVB footer as before but the kernel, its size, "
      f"the id and the digest (avbtool verify_image: ok)")
