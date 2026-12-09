#!/usr/bin/python3 -I
"""poco-kernel.py SRC KDEB VERSION OUT: the POCO X3 NFC's device folder (build-device.sh poco's layout: debs/,
payload.tar, boot/, SHA256SUMS, firmware-sources.txt) with another build of its kernel, 7.2.15-surya (uname -r), put
where the release's folder SRC carries its own (checked against SRC's SHA256SUMS first):
  - the modules (/usr/lib/modules/7.2.15-surya/kernel) are vibeos-device-poco's: the package becomes VERSION, with
    KDEB's modules in place of its own and KDEB's two surya device trees in /usr/lib/vibeos-device/dtb/qcom (and in
    that folder's SHA256SUMS); its description names the new build (KDEB's version)
  - payload.tar (the package's files and the rest, unpacked into the root by the device zip) the same, and the
    module indexes (modules.dep, .alias...) KDEB's own, as SRC's are its build's
  - boot/esp.img: vmlinuz-mobian <- KDEB's boot/vmlinuz-7.2.15-surya, dtb/qcom/sm7150-xiaomi-surya-*.dtb <- KDEB's,
    initrd-mobian with each module file it holds <- KDEB's at the same path (the initrd keeps its module set, its
    early uncompressed cpio and its zstd -9 cpio with everything else, the boot splash among it) and its module
    indexes made again by depmod over that set, as initramfs-tools makes them
Nothing else changes: every other file of the package, the payload and the ESP stays byte for byte, and each step
is proved first on SRC itself (the same rebuild with SRC's own kernel files gives SRC's bytes or contents back).
KDEB: a linux-image-7.2.15-surya .deb (make bindeb-pkg LOCALVERSION=-surya) with the same release and module
vermagic as SRC's, and every module SRC has (it may have more). The new modules' modes are KDEB's (SRC's package
had them group-writable). The package's dtb/replaces is kept: an upgrade from the archive changes the ESP's device
trees only where they are the 0.1.3-0.1.6 zips', never a 0.1.7/0.1.8 phone's, whose ESP kernel this package does not
change. The ESP's free space comes out zeros: SRC's free clusters hold earlier kernels and initrds from how that
ESP was made, and copying frees the old kernel's and initrd's; no file is touched by that. Needs dpkg-deb, mtools
(mcopy, mdir), zstd, xz and depmod (kmod). Temporary files go to TMPDIR."""
import gzip, hashlib, io, lzma, os, pwd, re, shutil, struct, subprocess, sys, tarfile, tempfile

SRC, KDEB, VERSION, OUT = sys.argv[1:5]
KVER = '7.2.15-surya'
MD = './usr/lib/modules/%s/' % KVER
DTBS = ('sm7150-xiaomi-surya-huaxing.dtb', 'sm7150-xiaomi-surya-tianma.dtb')
DTBD = './usr/lib/vibeos-device/dtb/'
sha = lambda b: hashlib.sha256(b).hexdigest()
run = lambda *a, **k: subprocess.run(a, check=True, capture_output=True, **k).stdout
def die(m):
    sys.exit('poco-kernel: ' + m)
def log(m):
    print(m, flush=True)

assert re.fullmatch(r'[0-9][0-9A-Za-z.+~:-]*', VERSION), 'VERSION'
if os.path.exists(OUT):
    die(OUT + ' exists')
subprocess.run(['sha256sum', '--quiet', '-c', 'SHA256SUMS'], cwd=SRC, check=True)
debs = [f for f in os.listdir(SRC + '/debs') if f.startswith('vibeos-device-poco_')]
if len(debs) != 1:
    die('not one vibeos-device-poco in %s/debs' % SRC)
ODEB = SRC + '/debs/' + debs[0]
W = tempfile.mkdtemp(prefix='poco-kernel.')
try:
    # ---- KDEB
    if run('dpkg-deb', '-f', KDEB, 'Package').decode().strip() != 'linux-image-' + KVER:
        die(KDEB + ' is not linux-image-' + KVER)
    KV = run('dpkg-deb', '-f', KDEB, 'Version').decode().strip()
    kt = tarfile.open(fileobj=io.BytesIO(run('dpkg-deb', '--fsys-tarfile', KDEB)))
    kmod = {}	# path under the module folder -> (TarInfo, bytes); folders with None
    kfile = {}
    for m in kt:
        n = m.name
        if n == './lib/modules/' + KVER or n.startswith('./lib/modules/%s/' % KVER):
            rel = n[len('./lib/modules/%s/' % KVER):]
            kmod[rel] = (m, kt.extractfile(m).read() if m.isfile() else None)
        elif m.isfile():
            kfile[n] = kt.extractfile(m).read()
    EPOCH = max(m.mtime for m, b in kmod.values())	# KDEB's build: the new files' time stamps
    vmlinuz = kfile['./boot/vmlinuz-' + KVER]
    if vmlinuz[:2] != b'MZ' or '' not in kmod:
        die('KDEB: no PE kernel image (EFI zboot) or no module folder entry')
    # the kernel goes public: its banner's builder (KBUILD_BUILD_USER@KBUILD_BUILD_HOST) must not be this machine's
    if vmlinuz[4:8] != b'zimg':
        die('KDEB: the kernel is not an EFI zboot image')
    zo, zs = struct.unpack_from('<II', vmlinuz, 8)
    zc = vmlinuz[24:32].rstrip(b'\0').decode()
    if zc not in ('zstd22', 'zstd', 'gzip'):
        die('KDEB: the kernel is compressed with ' + zc)
    kimg = run('zstd', '-dc', input=vmlinuz[zo:zo + zs]) if zc.startswith('zstd') else gzip.decompress(vmlinuz[zo:zo + zs])
    by = re.findall(rb'Linux version [^ ]+ \(([^)@ ]+)@([^) ]+)\)', kimg)
    me = {pwd.getpwuid(os.getuid()).pw_name, os.uname().nodename.split('.')[0]}
    if not by or any(x.decode() in me for u, h in by for x in (u, h)):
        die('KDEB: the kernel names this machine as its builder (%s): build it with KBUILD_BUILD_USER and '
            'KBUILD_BUILD_HOST set' % ', '.join(sorted({(u + b'@' + h).decode() for u, h in by})))
    log('kernel: %s, built by %s' % (KV, (by[0][0] + b'@' + by[0][1]).decode()))
    kdtb = {d: kfile['./usr/lib/linux-image-%s/qcom/%s' % (KVER, d)] for d in DTBS}
    kko = {r: b for r, (m, b) in kmod.items() if r.startswith('kernel/') and m.isfile()}
    kidx = {r: b for r, (m, b) in kmod.items() if '/' not in r and r.startswith('modules.') and m.isfile()}
    if any(not (m.isdir() or m.isfile()) for m, b in kmod.values()):
        die('KDEB: a module folder entry that is neither a file nor a folder')
    def vermagic(b):
        raw = run('zstd', '-dc', input=b) if b[:4] == b'\x28\xb5\x2f\xfd' else b
        v = re.findall(rb'\0vermagic=([^\0]*)\0', raw)
        return v[0].decode() if len(v) == 1 else None

    # ---- the package: SRC's, rebuilt with dpkg-deb (proved on SRC's first)
    def unpack_deb(deb, d):
        subprocess.run(['dpkg-deb', '-R', deb, d], check=True)
    def build_deb(d, out):	# reproducible: every time stamp KDEB's build time at the latest (SOURCE_DATE_EPOCH)
        subprocess.run(['dpkg-deb', '--root-owner-group', '-Zxz', '-z6', '--build', d, out], check=True,
                       capture_output=True, env=dict(os.environ, SOURCE_DATE_EPOCH=str(EPOCH)))
    def deb_list(deb):
        """(name, mode, type, size, link, sha) of each entry, and the control fields"""
        t = tarfile.open(fileobj=io.BytesIO(run('dpkg-deb', '--fsys-tarfile', deb)))
        out = {}
        for m in t:
            out[m.name.rstrip('/')] = (m.mode, m.type, m.size, m.linkname, m.uid, m.gid,
                                       sha(t.extractfile(m).read()) if m.isfile() else '')
        return out
    def ctl_files(deb, d):
        subprocess.run(['dpkg-deb', '-e', deb, d], check=True)
        return {f: open(os.path.join(d, f), 'rb').read() for f in sorted(os.listdir(d))}
    def md5sums(root):
        lines = []
        for dp, dn, fn in os.walk(root):
            dn[:] = sorted(x for x in dn if not (dp == root and x == 'DEBIAN'))
            for f in sorted(fn):
                p = os.path.join(dp, f)
                if os.path.islink(p) or not os.path.isfile(p):
                    continue
                lines.append((os.path.relpath(p, root), hashlib.md5(open(p, 'rb').read()).hexdigest()))
        return ''.join('%s  %s\n' % (h, p) for p, h in sorted(lines)).encode()
    O = deb_list(ODEB)
    oc = ctl_files(ODEB, W + '/oc')
    ok_ = [p[len(MD):] for p in O if p.startswith(MD + 'kernel/') and O[p][1] == tarfile.REGTYPE]
    if not ok_ or any(not p.endswith('.ko.zst') for p in ok_):
        die('the package: no modules, or not .ko.zst')
    oidx = {p[len(MD):] for p in O if p.startswith(MD) and not p[len(MD):].startswith('kernel')}
    if oidx != set(kidx):
        die('the package\'s module indexes are not the ones KDEB has: %s' % ' '.join(sorted(oidx ^ set(kidx))))
    gone = sorted(set(ok_) - set(kko))
    if gone:
        die('KDEB lacks modules the package has: ' + ' '.join(gone[:10]))
    added = sorted(set(kko) - set(ok_))
    ob = tarfile.open(fileobj=io.BytesIO(run('dpkg-deb', '--fsys-tarfile', ODEB)))
    oko = {}
    for m in ob:
        if m.name.startswith(MD + 'kernel/') and m.isfile():
            oko[m.name[len(MD):]] = ob.extractfile(m).read()
    ovm = {vermagic(b) for b in oko.values()}
    nvm = {vermagic(b) for b in kko.values()}
    if len(ovm) != 1 or ovm != nvm or None in ovm:
        die('vermagic: the package %s, KDEB %s' % (ovm, nvm))
    log('modules: the package %d, KDEB %d (vermagic %r, the same), new: %s' % (len(oko), len(kko), ovm.pop(),
        ' '.join(added) or 'none'))
    same_ko = sum(1 for r in oko if oko[r] == kko[r])
    log('  of the package\'s %d, %d are byte for byte KDEB\'s' % (len(oko), same_ko))

    # proof: the package unpacked and built again unchanged gives the same entries and control files
    unpack_deb(ODEB, W + '/p0')
    build_deb(W + '/p0', W + '/p0.deb')
    if deb_list(W + '/p0.deb') != O or ctl_files(W + '/p0.deb', W + '/p0c') != oc:
        die('the package unpacked and built again is not the same (method)')
    if 'md5sums' in oc and sorted(md5sums(W + '/p0').decode().splitlines()) != sorted(oc['md5sums'].decode().splitlines()):
        die('md5sums made here are not the package\'s own (method)')
    log('proof: the package unpacked and built again unchanged: the same entries, modes and control files')
    shutil.rmtree(W + '/p0'); os.unlink(W + '/p0.deb')

    # the new package
    P = W + '/p'
    unpack_deb(ODEB, P)
    shutil.rmtree(P + '/usr/lib/modules/%s/kernel' % KVER)
    for rel in kidx:
        os.unlink(os.path.join(P, 'usr/lib/modules', KVER, rel))
    for rel, (m, b) in sorted(kmod.items()):
        if not (rel == 'kernel' or rel.startswith('kernel/') or rel in kidx):
            continue
        p = os.path.join(P, 'usr/lib/modules', KVER, rel)
        if m.isdir():
            os.makedirs(p, exist_ok=True)
        else:
            open(p, 'wb').write(b)
        os.chmod(p, m.mode)
        os.utime(p, (m.mtime, m.mtime))
    dd = P + '/usr/lib/vibeos-device/dtb'
    sums = open(dd + '/SHA256SUMS').read()
    for d in DTBS:
        st = os.stat(dd + '/qcom/' + d)
        open(dd + '/qcom/' + d, 'wb').write(kdtb[d])
        os.chmod(dd + '/qcom/' + d, st.st_mode & 0o7777)
        if sums.count('  ' + d + '\n') != 1:
            die('dtb/SHA256SUMS: no line for ' + d)
        sums = re.sub(r'(?m)^[0-9a-f]{64}  %s$' % re.escape(d), sha(kdtb[d]) + '  ' + d, sums)
    open(dd + '/SHA256SUMS', 'w').write(sums)
    ctl = open(P + '/DEBIAN/control').read()
    ov = re.search(r'(?m)^Version: (.*)$', ctl).group(1)
    oldk = re.findall(r'kernel (7\.2\.15-[0-9]+surya) modules', ctl)
    if len(oldk) != 1:
        die('the package\'s description does not name its kernel build once')
    newk = KV.split('~')[0]
    ctl = re.sub(r'(?m)^Version: .*$', 'Version: ' + VERSION, ctl).replace('kernel %s modules' % oldk[0], 'kernel %s modules' % newk)
    open(P + '/DEBIAN/control', 'w').write(ctl)
    if 'md5sums' in oc:	# (0.1.8's has none)
        open(P + '/DEBIAN/md5sums', 'wb').write(md5sums(P))
    os.makedirs(OUT + '.new/debs')
    NDEB = OUT + '.new/debs/vibeos-device-poco_%s_arm64.deb' % VERSION.split(':')[-1]
    build_deb(P, NDEB)
    N = deb_list(NDEB)
    # every entry but the module folder and the device trees as before
    keep = lambda p: not (p.startswith(MD + 'kernel') or p[len(MD):] in kidx or p in [DTBD + 'qcom/' + d for d in DTBS] + [DTBD + 'SHA256SUMS'])
    if {p: v for p, v in O.items() if keep(p)} != {p: v for p, v in N.items() if keep(p)}:
        die('the new package differs from the old outside the modules and the device trees (bug)')
    nko = {p[len(MD):]: v for p, v in N.items() if p.startswith(MD + 'kernel/') and v[1] == tarfile.REGTYPE}
    if set(nko) != set(kko) or any(nko[r][6] != sha(kko[r]) for r in kko) or \
       any(N.get(MD + r, (0,) * 7)[6] != sha(kidx[r]) for r in kidx):
        die('the new package\'s modules or indexes are not KDEB\'s')
    log('package: %s %s -> %s (%s), %d modules, device trees %s' % (os.path.basename(ODEB), ov, os.path.basename(NDEB),
        newk, len(nko), ', '.join('%s %s' % (d, sha(kdtb[d])[:16]) for d in DTBS)))
    newfiles = {}	# payload path -> bytes, for the payload below
    newmodes = {}
    for rel, (m, b) in kmod.items():
        newmodes[MD + rel] = m
    nsums = sums.encode()

    # ---- payload.tar: streamed, SRC's members as they are but the module folder and the device trees
    def payload(src, out, mods, dtbs, dsums):
        """mods: rel -> (TarInfo, bytes|None) for the whole module folder; dtbs: name -> bytes"""
        t = tarfile.open(src)
        o = tarfile.open(out, 'w', format=tarfile.GNU_FORMAT)
        seen = False
        for m in t:
            n = m.name
            if n.startswith(MD) or n == MD.rstrip('/'):
                if not seen:
                    seen = True
                    for rel in sorted(mods, key=lambda r: (r.split('/'))):
                        km, b = mods[rel]
                        i = tarfile.TarInfo(MD + rel if rel else MD.rstrip('/'))
                        i.mode, i.mtime, i.uid, i.gid, i.uname, i.gname = km.mode, km.mtime, 0, 0, m.uname, m.gname
                        if b is None:
                            i.type = tarfile.DIRTYPE
                            o.addfile(i)
                        else:
                            i.size = len(b)
                            o.addfile(i, io.BytesIO(b))
                continue
            b = t.extractfile(m).read() if m.isfile() else None
            if n in [DTBD + 'qcom/' + d for d in DTBS]:
                b = dtbs[n.rsplit('/', 1)[1]]
                m.size = len(b)
            elif n == DTBD + 'SHA256SUMS':
                b = dsums
                m.size = len(b)
            o.addfile(m, io.BytesIO(b) if b is not None else None)
        o.close()
        if not seen:
            die('no module folder in ' + src)
    def tar_list(p):
        out = {}
        for m in tarfile.open(p):
            out[m.name.rstrip('/')] = (m.mode, m.type, m.size, m.linkname, m.uid, m.gid, m.mtime)
        return out
    def tar_data(p, names):
        t = tarfile.open(p)
        return {m.name: t.extractfile(m).read() for m in t if m.name in names}
    # SRC's own module folder, as the payload has it, for the proof
    t = tarfile.open(SRC + '/payload.tar')
    smods = {}
    sd = {}
    for m in t:
        if m.name.startswith(MD) or m.name == MD.rstrip('/'):
            rel = m.name[len(MD):] if m.name != MD.rstrip('/') else ''
            smods[rel] = (m, t.extractfile(m).read() if m.isfile() else None)
        elif m.name in [DTBD + 'qcom/' + d for d in DTBS] + [DTBD + 'SHA256SUMS']:
            sd[m.name] = t.extractfile(m).read()
    sko = {r for r, (m, b) in smods.items() if b is not None and r.startswith('kernel/')}
    sidx = {r for r, (m, b) in smods.items() if b is not None and not r.startswith('kernel/')}
    if sko != set(ok_) or sidx != set(kidx):
        die('the payload\'s modules are not the package\'s, or its indexes not those KDEB has')
    PL = tar_list(SRC + '/payload.tar')
    payload(SRC + '/payload.tar', W + '/pl0.tar', smods, {d: sd[DTBD + 'qcom/' + d] for d in DTBS}, sd[DTBD + 'SHA256SUMS'])
    if tar_list(W + '/pl0.tar') != {k: v for k, v in PL.items()} :
        # the module folder comes first in its own order; compare as sets of entries
        die('payload.tar written again unchanged is not the same (method)')
    os.unlink(W + '/pl0.tar')
    log('proof: payload.tar written again with its own module folder and device trees: the same entries')
    if '' not in smods:
        die('no module folder entry in the payload')
    kmods = {rel: (m, b) for rel, (m, b) in kmod.items() if rel.startswith('kernel') or rel in kidx}
    kmods[''] = smods['']	# the folder itself as it was (in the package too)
    payload(SRC + '/payload.tar', OUT + '.new/payload.tar', kmods, kdtb, nsums)
    NL = tar_list(OUT + '.new/payload.tar')
    pk = lambda p: not (p.startswith(MD) or p == MD.rstrip('/') or p in [DTBD + 'qcom/' + d for d in DTBS] + [DTBD + 'SHA256SUMS'])
    if {p: v for p, v in PL.items() if pk(p)} != {p: v for p, v in NL.items() if pk(p)}:
        die('the new payload differs outside the modules and the device trees (bug)')
    nd = tar_data(OUT + '.new/payload.tar', {MD + r for r in kko} | {MD + r for r in kidx} | {DTBD + 'qcom/' + d for d in DTBS})
    if any(nd[MD + r] != kko[r] for r in kko) or any(nd[MD + r] != kidx[r] for r in kidx) or any(nd[DTBD + 'qcom/' + d] != kdtb[d] for d in DTBS):
        die('the new payload\'s modules, indexes or device trees are not KDEB\'s (bug)')
    # the package's files in the payload: the same contents
    for p, v in N.items():
        if v[1] == tarfile.REGTYPE and p in NL and NL[p][2] != v[2]:
            die('the payload and the new package differ in ' + p)
    log('payload.tar: %d entries (was %d), the module folder (%d modules, %d indexes) and the device trees KDEB\'s' % (
        len(NL), len(PL), len(kko), len(kidx)))

    # ---- the initrd
    def members(c, i=0):
        res = []
        while True:
            h = c[i:i + 110]
            if h[:6] != b'070701':
                die('initrd: not a newc cpio at %d' % i)
            f = [int(h[6 + 8 * k:14 + 8 * k], 16) for k in range(13)]
            ns, fs = f[11], f[6]
            name = c[i + 110:i + 110 + ns - 1].decode()
            d0 = (i + 110 + ns + 3) & ~3
            res.append([f, name, c[d0:d0 + fs]])
            i = (d0 + fs + 3) & ~3
            if name == 'TRAILER!!!':
                return res, i
    def cpio(ms, pad=512):
        b = bytearray()
        for f, name, data in ms:
            f = f[:6] + [len(data)] + f[7:]
            nm = name.encode()
            f = f[:11] + [len(nm) + 1] + f[12:]
            b += b'070701' + b''.join(b'%08X' % x for x in f) + nm + b'\0'
            b += b'\0' * (-len(b) % 4) + data
            b += b'\0' * (-len(b) % 4)
        return bytes(b + b'\0' * (-len(b) % pad))
    def zst(b):
        return run('zstd', '-q', '-9', '-c', input=b)
    def split_initrd(d):
        a, end = members(d)
        z = end + (-end % 512)
        if d[end:z].strip(b'\0') or d[z:z + 4] != b'\x28\xb5\x2f\xfd':
            die('initrd: not an uncompressed cpio, then a zstd one')
        c = run('zstd', '-dc', input=d[z:])
        b, e2 = members(c)
        if c[e2:].strip(b'\0'):
            die('initrd: data after the compressed cpio')
        return a, b, d[:z], d[z:], c
    def indexes(kos, idx):
        """depmod over the initrd's module set, with the build's modules.builtin, .builtin.modinfo and .order"""
        t = tempfile.mkdtemp(dir=W)
        md = os.path.join(t, 'usr/lib/modules', KVER)
        os.makedirs(md)
        os.symlink('usr/lib', t + '/lib')
        for rel, b in kos.items():
            os.makedirs(os.path.dirname(os.path.join(md, rel)), exist_ok=True)
            open(os.path.join(md, rel), 'wb').write(b)
        for f in ('modules.builtin', 'modules.builtin.modinfo', 'modules.order'):
            open(os.path.join(md, f), 'wb').write(idx[f])
        subprocess.run(['/sbin/depmod', '-b', t, KVER], check=True)
        out = {f: open(os.path.join(md, f), 'rb').read() for f in os.listdir(md) if f.startswith('modules.')}
        shutil.rmtree(t)
        return out
    ESP = SRC + '/boot/esp.img'
    def fat_free(img, zero=False):
        """the clusters of a FAT16/32 image its FAT marks free but that hold other bytes than zeros (zero: zeroes
        them); the FAT and every file stay as they are"""
        with open(img, 'r+b' if zero else 'rb') as f:
            bs = f.read(512)
            bps, spc = struct.unpack_from('<HB', bs, 11)
            res, nf, rootent, tot16 = struct.unpack_from('<HBHH', bs, 14)
            fsz = struct.unpack_from('<H', bs, 22)[0] or struct.unpack_from('<I', bs, 36)[0]
            tot = tot16 or struct.unpack_from('<I', bs, 32)[0]
            data = res + nf * fsz + (rootent * 32 + bps - 1) // bps
            ncl = (tot - data) // spc
            if ncl < 4085:
                die(img + ': FAT12')
            w, mask = (2, 0xFFFF) if ncl < 65525 else (4, 0x0FFFFFFF)
            f.seek(res * bps)
            fat = f.read(fsz * bps)
            csz = spc * bps
            dirty = []
            for c in range(2, ncl + 2):
                if int.from_bytes(fat[c * w:c * w + w], 'little') & mask == 0:
                    at = (data + (c - 2) * spc) * bps
                    f.seek(at)
                    if any(f.read(csz)):
                        dirty.append(c)
                        if zero:
                            f.seek(at)
                            f.write(bytes(csz))
            return dirty
    def esp_read(img, p):
        f = W + '/esp-read'
        run('mcopy', '-n', '-o', '-i', img, '::' + p, f)
        b = open(f, 'rb').read()
        os.unlink(f)
        return b
    if esp_read(ESP, 'vmlinuz-mobian')[:2] != b'MZ':
        die('esp.img: vmlinuz-mobian is not a PE image')
    d = esp_read(ESP, 'initrd-mobian')
    a, b, araw, braw, c = split_initrd(d)
    if cpio(a) != araw or cpio(b) != c or zst(c) != braw:
        die('initrd: rebuilt unchanged it is not the same bytes (method)')
    ia = {n[len(MD) - 2:]: x for f, n, x in a if n.startswith(MD[2:] + 'kernel/') and f[1] & 0o170000 == 0o100000}
    ib = {n[len(MD) - 2:]: x for f, n, x in b if n.startswith(MD[2:]) and n[len(MD) - 2:].startswith('modules.')}
    if any(n.startswith(MD[2:] + 'kernel/') and f[1] & 0o170000 == 0o100000 for f, n, x in b) or \
       any(n.startswith(MD[2:]) and n[len(MD) - 2:].startswith('modules.') for f, n, x in a):
        die('initrd: modules in the compressed part or indexes in the early one')
    if indexes(ia, ib) != ib:
        die('initrd: depmod over its modules does not give its indexes back (method)')
    log('proof: the initrd rebuilt unchanged (early cpio, zstd -9 cpio) gives its bytes back, and depmod over its '
        '%d modules its %d indexes' % (len(ia), len(ib)))
    miss = sorted(set(ia) - set(kko))
    if miss:
        die('KDEB lacks modules the initrd has: ' + ' '.join(miss))
    nia = {r: kko[r] for r in ia}
    nib = indexes(nia, kidx)
    if set(nib) != set(ib):
        die('initrd: depmod made other index files than it had')
    a2 = [[f, n, nia[n[len(MD) - 2:]] if n[len(MD) - 2:] in nia and n.startswith(MD[2:] + 'kernel/') else x] for f, n, x in a]
    b2 = [[f, n, nib[n[len(MD) - 2:]] if n.startswith(MD[2:]) and n[len(MD) - 2:] in nib else x] for f, n, x in b]
    nirdc = cpio(b2)
    nird = cpio(a2) + zst(nirdc)
    # read back: only those members changed
    x, y, _, _, _ = split_initrd(nird)
    if [n for f, n, v in x] != [n for f, n, v in a] or [n for f, n, v in y] != [n for f, n, v in b]:
        die('initrd: the new one\'s members are not the old one\'s (bug)')
    chg = [n for (f, n, v), (f2, n2, v2) in zip(a + b, x + y) if v != v2]
    if any(not n.startswith(MD[2:]) for n in chg):
        die('initrd: changed outside the module folder (bug)')
    log('initrd-mobian: %d of its %d modules and %d indexes now KDEB\'s (%d members changed), %d -> %d bytes' % (
        sum(1 for r in ia if ia[r] != nia[r]), len(ia), sum(1 for f in ib if ib[f] != nib[f]), len(chg), len(d), len(nird)))
    open(W + '/initrd.new', 'wb').write(nird)
    open(W + '/vmlinuz', 'wb').write(vmlinuz)

    # ---- the ESP
    os.makedirs(OUT + '.new/boot')
    for f in sorted(os.listdir(SRC + '/boot')):
        shutil.copy2(os.path.join(SRC, 'boot', f), OUT + '.new/boot/' + f)
    NE = OUT + '.new/boot/esp.img'
    before = run('mdir', '-/', '-a', '-b', '-i', NE, '::')
    for d_ in DTBS:
        open(W + '/' + d_, 'wb').write(kdtb[d_])
    for f in ['vmlinuz', 'initrd.new'] + list(DTBS):	# their time in the ESP: KDEB's build (mcopy -m)
        os.utime(W + '/' + f, (EPOCH, EPOCH))
    utc = dict(os.environ, TZ='UTC0')	# FAT keeps local time: the same bytes on any machine
    run('mcopy', '-m', '-o', '-i', NE, W + '/vmlinuz', '::vmlinuz-mobian', env=utc)
    run('mcopy', '-m', '-o', '-i', NE, W + '/initrd.new', '::initrd-mobian', env=utc)
    for d_ in DTBS:
        run('mcopy', '-m', '-o', '-i', NE, W + '/' + d_, '::dtb/qcom/' + d_, env=utc)
    # free clusters: zeros. SRC's hold earlier kernels, initrds and device trees from how its ESP was made, and the
    # copy above frees the old kernel's and initrd's too; none of it is a file, and the zip is smaller without it
    sz = len(fat_free(ESP))
    nz = len(fat_free(NE, zero=True))
    if fat_free(NE):
        die('esp.img: free clusters not zeros after zeroing (bug)')
    after = run('mdir', '-/', '-a', '-b', '-i', NE, '::')
    if sorted(before.split()) != sorted(after.split()):
        die('esp.img: other names after the copy')
    for p, want in [('vmlinuz-mobian', vmlinuz), ('initrd-mobian', nird)] + [('dtb/qcom/' + d_, kdtb[d_]) for d_ in DTBS]:
        if esp_read(NE, p) != want:
            die('esp.img: ' + p + ' does not read back')
    changed = {'::/vmlinuz-mobian', '::/initrd-mobian'} | {'::/dtb/qcom/' + d_ for d_ in DTBS}
    for p in before.decode().split():
        if p not in changed and not p.endswith('/') and esp_read(NE, p[3:]) != esp_read(ESP, p[3:]):
            die('esp.img: ' + p + ' changed')
    log('esp.img: vmlinuz-mobian (%s), initrd-mobian (%s), dtb/qcom/*.dtb KDEB\'s, read back; the loader as it was; '
        'its free space zeros (%d clusters zeroed: %d with what SRC\'s free space held, the rest the old kernel\'s '
        'and initrd\'s)' % (sha(vmlinuz)[:16], sha(nird)[:16], nz, sz))

    # ---- the rest as it is, the sums
    for f in sorted(os.listdir(SRC + '/debs')):
        if f != debs[0]:
            shutil.copy2(os.path.join(SRC, 'debs', f), OUT + '.new/debs/' + f)
    for f in sorted(os.listdir(SRC)):
        if os.path.isfile(os.path.join(SRC, f)) and f not in ('payload.tar', 'SHA256SUMS'):
            shutil.copy2(os.path.join(SRC, f), OUT + '.new/' + f)
    for dp, dn, fn in os.walk(OUT + '.new'):
        os.chmod(dp, 0o755)
        for f in fn:
            os.chmod(os.path.join(dp, f), 0o644)
    lines = []
    for dp, dn, fn in os.walk(OUT + '.new'):
        for f in fn:
            p = os.path.join(dp, f)
            if f != 'SHA256SUMS':
                lines.append('%s  ./%s\n' % (hashlib.sha256(open(p, 'rb').read()).hexdigest(), os.path.relpath(p, OUT + '.new')))
    open(OUT + '.new/SHA256SUMS', 'w').write(''.join(sorted(lines, key=lambda l: l.split('  ', 1)[1])))
    os.rename(OUT + '.new', OUT)
    log('done: %s (vibeos-device-poco %s, kernel %s)' % (OUT, VERSION, KV))
finally:
    shutil.rmtree(W, ignore_errors=True)
