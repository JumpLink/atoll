#!/usr/bin/python3 -I
# lineage-sounds.py: vibeos-sounds' files, taken from LineageOS and checked.
#
#   lineage-sounds.py import DL SOUNDS   copy LineageOS's ringtones, notification and alarm sounds and its lock
#                                        screen's two sounds from DL (checkouts of LineageOS/android_frameworks_base
#                                        as DL/frameworks_base and LineageOS/android_vendor_lineage as
#                                        DL/vendor_lineage, at the commits README names) into
#                                        SOUNDS/{ringtones,notifications,alarms,ui}, then write SOUNDS/index and
#                                        SOUNDS/SHA256SUMS
#   lineage-sounds.py index SOUNDS       write SOUNDS/index and SOUNDS/SHA256SUMS from the files there
#   lineage-sounds.py check SOUNDS       the files, the index and SHA256SUMS agree, every file is an Ogg Vorbis file
#                                        whose name in the index is its TITLE tag (else its file name without the
#                                        extension), the defaults are there, and ui/ holds the lock screen's two sounds
#                                        and nothing else (the meson test)
#
# Which files: what a LineageOS phone build installs into product/media/audio/{alarms,notifications,ringtones}, from
# the makefiles vendor/lineage/config/common_mobile.mk pulls in (frameworks/base/data/sounds/AudioPackage14.mk,
# vendor/lineage/config/aosp_audio.mk, lineage_audio.mk, vendor/lineage/audio/audio.mk), the first copy of a
# destination winning, under the name it installs it as, less
#   - the Plasma Mobile set (vendor/lineage/audio): under several Creative Commons licences, each with its own author;
#   - what is not Ogg (Sheep.mp3);
#   - UI effects copied in among the notifications (ChargingStarted, WirelessChargingStarted).
# Of the UI effects (product/media/audio/ui), the lock screen's two alone: Lock.ogg and Unlock.ogg, which
# AudioPackage14.mk's EFFECT_FILES installs from frameworks/base/data/sounds/effects/ogg, and which SystemUI's
# KeyguardViewMediator plays as the device locks and unlocks (Settings.Global lock_sound and unlock_sound, whose
# defaults are SettingsProvider's def_lock_sound /product/media/audio/ui/Lock.ogg and def_unlock_sound). They are in
# SHA256SUMS, not in the index: no picker offers them.
# The files are read as data: nothing in DL is run.
import hashlib
import os
import re
import shutil
import struct
import sys

KINDS = ('ringtones', 'notifications', 'alarms')
# the UI effects taken (product/media/audio/ui), under the names LineageOS installs them as: the lock screen's
UI = 'ui'
UI_SOUNDS = ('Lock.ogg', 'Unlock.ogg')
# LineageOS's defaults: ro.config.ringtone (config/telephony.mk), ro.config.notification_sound and
# ro.config.alarm_alert (config/common_mobile.mk)
DEFAULTS = {'ringtones': 'Orion.ogg', 'notifications': 'Argon.ogg', 'alarms': 'Hassium.ogg'}


# ---- reading an Ogg Vorbis file ------------------------------------------------------------------------------------

def ogg_packets(data):
    """the logical stream's packets, joined across pages"""
    i, packet = 0, b''
    while i < len(data):
        if data[i:i + 4] != b'OggS' or i + 27 > len(data):
            raise ValueError('not an Ogg page at %d' % i)
        nseg = data[i + 26]
        lacing = data[i + 27:i + 27 + nseg]
        body = i + 27 + nseg
        for size in lacing:
            packet += data[body:body + size]
            body += size
            if size < 255:
                yield packet
                packet = b''
        i = body
    if packet:
        yield packet


def vorbis_info(path):
    """(channels, rate, comments) of an Ogg Vorbis file, comments as {UPPERCASE NAME: value}"""
    with open(path, 'rb') as f:
        data = f.read()
    packets = ogg_packets(data)
    ident = next(packets)
    if not ident.startswith(b'\x01vorbis'):
        raise ValueError('not Vorbis')
    channels, rate = ident[11], struct.unpack_from('<I', ident, 12)[0]
    comment = next(packets)
    if not comment.startswith(b'\x03vorbis'):
        raise ValueError('no comment header')
    at = 7
    vendor = struct.unpack_from('<I', comment, at)[0]
    at += 4 + vendor
    count = struct.unpack_from('<I', comment, at)[0]
    at += 4
    comments = {}
    for _ in range(count):
        n = struct.unpack_from('<I', comment, at)[0]
        at += 4
        text = comment[at:at + n].decode('utf-8', 'replace')
        at += n
        name, _, value = text.partition('=')
        comments.setdefault(name.upper(), value)
    return channels, rate, comments


def display_name(path):
    """the sound's name as Android shows it: its TITLE tag, else the file name without the extension"""
    title = vorbis_info(path)[2].get('TITLE', '').strip()
    return title or os.path.splitext(os.path.basename(path))[0]


# ---- what LineageOS installs ----------------------------------------------------------------------------------------

def makefile_text(path):
    with open(path, encoding='utf-8') as f:
        return f.read().replace('\\\n', ' ')


def copies(path, local_path):
    out = []
    for m in re.finditer(r'PRODUCT_COPY_FILES\s*\+=([^\n]*)', makefile_text(path)):
        for word in m.group(1).split():
            if ':' not in word:
                continue
            src, dst = word.split(':', 1)
            for var, value in (('$(LOCAL_PATH)', local_path),
                               ('$(ALARM_PATH)', 'vendor/lineage/prebuilt/common/media/audio/alarms'),
                               ('$(NOTIFICATION_PATH)', 'vendor/lineage/prebuilt/common/media/audio/notifications'),
                               ('$(RINGTONE_PATH)', 'vendor/lineage/prebuilt/common/media/audio/ringtones')):
                src = src.replace(var, value)
            out.append((src, dst.replace('$(TARGET_COPY_OUT_PRODUCT)', 'product')))
    return out


def package14(fb):
    text = makefile_text(os.path.join(fb, 'data/sounds/AudioPackage14.mk'))
    lists = {k: v.split() for k, v in re.findall(r'^(\w+_FILES)\s*:=\s*(.*)$', text, re.M)}
    out = []
    for key, kind in (('ALARM_FILES', 'alarms'), ('NOTIFICATION_FILES', 'notifications'),
                      ('RINGTONE_FILES', 'ringtones')):
        for fn in lists[key]:
            out.append(('frameworks/base/data/sounds/%s/material/ogg/%s.ogg' % (kind, fn),
                        'product/media/audio/%s/%s.ogg' % (kind, fn)))
    # the UI effects, which it copies after the rest, from effects/ogg and effects/material/ogg
    for key, folder in (('EFFECT_FILES', 'effects/ogg'), ('MATERIAL_EFFECT_FILES', 'effects/material/ogg')):
        for fn in lists[key]:
            out.append(('frameworks/base/data/sounds/%s/%s.ogg' % (folder, fn), 'product/media/audio/ui/%s.ogg' % fn))
    return out


def lineage_sounds(dl):
    """[(kind, name, source path)] of what vibeos-sounds takes"""
    fb, vl = os.path.join(dl, 'frameworks_base'), os.path.join(dl, 'vendor_lineage')
    roots = {'frameworks/base/': fb, 'vendor/lineage/': vl}
    order = package14(fb)
    order += copies(os.path.join(vl, 'config/aosp_audio.mk'), 'frameworks/base/data/sounds')
    order += copies(os.path.join(vl, 'config/lineage_audio.mk'), 'vendor/lineage')
    order += copies(os.path.join(vl, 'audio/audio.mk'), 'vendor/lineage/audio')
    seen, out = set(), []
    for src, dst in order:
        parts = dst.split('/')
        if len(parts) != 5 or parts[3] not in KINDS + (UI,):
            continue
        kind, name = parts[3], parts[4]
        if (kind, name) in seen:
            continue
        seen.add((kind, name))
        if kind == UI:
            if name not in UI_SOUNDS:
                continue
        elif src.startswith('vendor/lineage/audio/') or not name.endswith('.ogg') or '/effects/' in src:
            continue
        prefix = next(p for p in roots if src.startswith(p))
        out.append((kind, name, os.path.join(roots[prefix], src[len(prefix):])))
    return out


# ---- the index and the sums -----------------------------------------------------------------------------------------

def files_of(sounds, kinds=KINDS):
    out = []
    for kind in kinds:
        d = os.path.join(sounds, kind)
        for name in sorted(os.listdir(d)) if os.path.isdir(d) else []:
            out.append((kind, name))
    return out


def sort_key(name):
    # the media store's order, as the pickers list them: by name, ignoring case
    return (name.casefold(), name)


def write_index(sounds):
    lines = ['# vibeos-sounds: each sound\'s name, as LineageOS shows it (the file\'s TITLE tag, else its file name',
             '# without the extension), by kind, in the pickers\' order; and LineageOS\'s defaults. Written by',
             '# sounds/tools/lineage-sounds.py index.', '', '[Defaults]']
    lines += ['%s=%s' % (kind, DEFAULTS[kind]) for kind in KINDS]
    sums = []
    for kind in KINDS:
        rows = []
        for k, name in files_of(sounds):
            if k != kind:
                continue
            path = os.path.join(sounds, kind, name)
            rows.append((display_name(path), name))
            with open(path, 'rb') as f:
                sums.append('%s  %s/%s' % (hashlib.sha256(f.read()).hexdigest(), kind, name))
        rows.sort(key=lambda r: sort_key(r[0]))
        lines += ['', '[%s]' % kind] + ['%s=%s' % (name, title) for title, name in rows]
    # the UI effects: in the sums, not in the index
    for kind, name in files_of(sounds, (UI,)):
        with open(os.path.join(sounds, kind, name), 'rb') as f:
            sums.append('%s  %s/%s' % (hashlib.sha256(f.read()).hexdigest(), kind, name))
    with open(os.path.join(sounds, 'index'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(lines) + '\n')
    with open(os.path.join(sounds, 'SHA256SUMS'), 'w', encoding='utf-8') as f:
        f.write('\n'.join(sorted(sums, key=lambda s: s[66:])) + '\n')


def read_index(sounds):
    groups, group = {}, None
    with open(os.path.join(sounds, 'index'), encoding='utf-8') as f:
        for line in f:
            line = line.rstrip('\n')
            if not line or line.startswith('#'):
                continue
            if line.startswith('['):
                group = line.strip('[]')
                groups[group] = []
                continue
            key, _, value = line.partition('=')
            groups[group].append((key, value))
    return groups


def check(sounds):
    failures = []

    def ok(what, cond, detail=''):
        print('%s %s%s' % ('ok  ' if cond else 'FAIL', what, (': %s' % detail) if detail and not cond else ''))
        if not cond:
            failures.append(what)

    index = read_index(sounds)
    files = files_of(sounds)
    ok('three kinds of sounds', all(any(k == kind for k, _ in files) for kind in KINDS))
    ok('the defaults are LineageOS\'s', dict(index.get('Defaults', [])) == DEFAULTS, index.get('Defaults'))
    for kind in KINDS:
        ok('%s: the default is there' % kind, (kind, DEFAULTS[kind]) in files)
        names = [n for k, n in files if k == kind]
        rows = index.get(kind, [])
        ok('%s: the index has every file once, and only them' % kind,
           sorted(n for n, _ in rows) == sorted(names) and len(rows) == len(set(n for n, _ in rows)),
           sorted(set(names) ^ set(n for n, _ in rows)))
        ok('%s: in the pickers\' order' % kind, rows == sorted(rows, key=lambda r: sort_key(r[1])))
        bad = []
        for name, title in rows:
            path = os.path.join(sounds, kind, name)
            try:
                channels, rate, _ = vorbis_info(path)
                if not (name.endswith('.ogg') and channels in (1, 2) and rate >= 8000 and title == display_name(path)
                        and title.strip() == title and title):
                    bad.append(name)
            except (OSError, ValueError, StopIteration, struct.error) as e:
                bad.append('%s (%s)' % (name, e))
        ok('%s: Ogg Vorbis files, each named by its TITLE tag or its file name' % kind, not bad, bad)
    ui = [n for _, n in files_of(sounds, (UI,))]
    ok('ui: the lock screen\'s two sounds, and nothing else', sorted(ui) == sorted(UI_SOUNDS), ui)
    ok('ui: in no picker (not in the index)', UI not in index, sorted(index))
    bad = []
    for name in ui:
        try:
            channels, rate, _ = vorbis_info(os.path.join(sounds, UI, name))
            if not (name.endswith('.ogg') and channels in (1, 2) and rate >= 8000):
                bad.append(name)
        except (OSError, ValueError, StopIteration, struct.error) as e:
            bad.append('%s (%s)' % (name, e))
    ok('ui: Ogg Vorbis files', not bad, bad)
    files = files + files_of(sounds, (UI,))
    sums = {}
    with open(os.path.join(sounds, 'SHA256SUMS'), encoding='utf-8') as f:
        for line in f:
            digest, _, path = line.rstrip('\n').partition('  ')
            sums[path] = digest
    ok('SHA256SUMS has every file, and only them', sorted(sums) == sorted('%s/%s' % f for f in files))
    wrong = []
    for kind, name in files:
        with open(os.path.join(sounds, kind, name), 'rb') as f:
            if hashlib.sha256(f.read()).hexdigest() != sums.get('%s/%s' % (kind, name)):
                wrong.append('%s/%s' % (kind, name))
    ok('every file is the one SHA256SUMS names', not wrong, wrong)
    print('%d failed' % len(failures) if failures else 'all passed')
    return 1 if failures else 0


def main(argv):
    if len(argv) == 4 and argv[1] == 'import':
        dl, sounds = argv[2], argv[3]
        for kind, name, src in lineage_sounds(dl):
            os.makedirs(os.path.join(sounds, kind), exist_ok=True)
            shutil.copyfile(src, os.path.join(sounds, kind, name))
        write_index(sounds)
        return 0
    if len(argv) == 3 and argv[1] == 'index':
        write_index(argv[2])
        return 0
    if len(argv) == 3 and argv[1] == 'check':
        return check(argv[2])
    print(__doc__ if __doc__ else 'usage: lineage-sounds.py import DL SOUNDS | index SOUNDS | check SOUNDS',
          file=sys.stderr)
    return 2


if __name__ == '__main__':
    sys.exit(main(sys.argv))
