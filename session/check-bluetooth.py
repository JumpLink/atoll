#!/usr/bin/python3 -I
# check-bluetooth.py ROOT: the Bluetooth daemons of the system at ROOT (an image's file system, or a test's made-up
# one) start as VibeOS has them (systemd-system/bluetooth.service.d/50-vibeos.conf): bluetoothd without the plugins
# that pair for the user. Its unit as systemd puts it together (systemd-analyze cat-config: the package's file, then
# every drop-in, /etc's too), the last ExecStart= after the last reset. bluetoothd's -P skips a name it does not know
# without a word, so each name there has to be one of the plugins built into ROOT's bluetoothd, read from the
# binary's own table of them (an amd64 or arm64 one), and each plugin that must be off has to be named there or be
# missing from that table. A line per check; exit 1 when one fails. Called by image/build-system.sh on the image and
# by tests/bluetooth-dropins.sh.
import fnmatch
import os
import re
import shlex
import struct
import subprocess
import sys

# the plugins that must not run: name -> why
BLUETOOTHD_OFF = {
    'autopair': 'it answers a PIN itself ("0000", "1234", "1111") for any device whose class says audio, so a car '
                'kit pairs with no question on the phone',
}

RELATIVE = {62: 8, 183: 1027}       # e_machine -> its R_*_RELATIVE: x86-64, AArch64

failures = 0


def report(ok, what):
    global failures
    print(f'{"ok" if ok else "FAIL"}: {what}')
    failures += not ok


def builtin_plugins(path, known):
    """The names of the plugins built into bluetoothd or obexd at @path: its builtin table, an array of pointers to
    descriptors whose first field points to the name. @known: a name the table has, to tell it from other arrays of
    that shape. None when there is no such table."""
    data = open(path, 'rb').read()
    if data[:4] != b'\x7fELF' or data[4] != 2 or data[5] != 1:
        return None
    machine, = struct.unpack_from('<H', data, 18)
    shoff, = struct.unpack_from('<Q', data, 40)
    shentsize, shnum, shstrndx = struct.unpack_from('<HHH', data, 58)
    secs = []
    for i in range(shnum):
        name, typ, _flags, addr, off, size = struct.unpack_from('<IIQQQQ', data, shoff + i * shentsize)
        secs.append([name, typ, addr, off, size])
    strtab = secs[shstrndx][3]
    for s in secs:
        s[0] = data[strtab + s[0]:data.index(b'\0', strtab + s[0])].decode()
    by = {s[0]: s for s in secs}

    def file_off(addr):
        for s in secs:
            if s[1] != 8 and s[2] and s[2] <= addr < s[2] + s[4]:     # NOBITS has nothing in the file
                return s[3] + addr - s[2]
        return None

    # the pointers the loader fills in, slot -> target: RELA's relative relocations, or RELR's in-place ones
    ptr = {}
    rela = by.get('.rela.dyn')
    if rela:
        for i in range(0, rela[4], 24):
            off, info, addend = struct.unpack_from('<QQq', data, rela[3] + i)
            if info & 0xffffffff == RELATIVE.get(machine):
                ptr[off] = addend
    relr = by.get('.relr.dyn')
    if relr:
        where = 0
        for i in range(0, relr[4], 8):
            entry, = struct.unpack_from('<Q', data, relr[3] + i)
            if not entry & 1:
                slots = [entry]
                where = entry + 8
            else:
                slots = [where + 8 * b for b in range(63) if entry >> (b + 1) & 1]
                where += 63 * 8
            for slot in slots:
                fo = file_off(slot)
                if fo is not None:
                    ptr[slot], = struct.unpack_from('<Q', data, fo)
    rodata = by.get('.rodata')

    def name_at(addr):
        if not rodata or not rodata[2] <= addr < rodata[2] + rodata[4]:
            return None
        fo = rodata[3] + addr - rodata[2]
        end = data.find(b'\0', fo, fo + 32)
        word = data[fo:end] if end > fo else b''
        ok = word and all(c in b'abcdefghijklmnopqrstuvwxyz0123456789_-' for c in word)
        return word.decode() if ok else None

    named = {slot: name_at(ptr[target]) for slot, target in ptr.items() if target in ptr}
    named = {slot: n for slot, n in named.items() if n}
    for slot in sorted(named):
        if slot - 8 in named:
            continue
        run = []
        while slot in named:
            run.append(named[slot])
            slot += 8
        if known in run and len(run) >= 3:
            return run
    return None


def exec_start(root, unit_path):
    """The command a unit starts, as systemd has it at @root: (argv, the files it came from)."""
    out = subprocess.run(['systemd-analyze', f'--root={root}', 'cat-config', unit_path], capture_output=True,
                         text=True)
    if out.returncode:
        return None, out.stderr.strip()
    lines, source, sources = [], None, []
    for line in out.stdout.splitlines():
        if line.startswith('# /'):
            source = line[2:]
        m = re.match(r'\s*ExecStart\s*=\s*(.*?)\s*$', line)
        if m:
            if not m.group(1):
                lines, sources = [], []
            else:
                lines.append(m.group(1))
                sources.append(source)
    if len(lines) != 1:
        return None, f'{len(lines)} ExecStart= lines in effect ({", ".join(map(str, sources))})'
    argv = shlex.split(lines[0])
    argv[0] = argv[0].lstrip('-@:+!')
    return argv, sources[0]


def option(argv, short, long):
    """The names given with -X NAMES, -XNAMES, --long NAMES or --long=NAMES (split as BlueZ splits them)."""
    names, args = [], iter(argv[1:])
    for a in args:
        if a in (short, long):
            value = next(args, '')
        elif a.startswith(long + '='):
            value = a[len(long) + 1:]
        elif a.startswith(short) and not a.startswith('--'):
            value = a[len(short):]
        else:
            continue
        names += [n for n in re.split('[:, ]+', value) if n]
    return names


def check_bluetoothd(root):
    argv, source = exec_start(root, 'systemd/system/bluetooth.service')
    report(argv is not None, f'bluetoothd starts with one command ({source})')
    if argv is None:
        return
    binary = os.path.join(root, argv[0].lstrip('/'))
    report(os.path.isfile(binary), f'{argv[0]} is there')
    table = builtin_plugins(binary, 'policy') if os.path.isfile(binary) else None
    report(table is not None, f'the plugins built into {argv[0]} read: {" ".join(table or [])}')
    if table is None:
        return
    off = option(argv, '-P', '--noplugin')
    for name in off:
        report(any(fnmatch.fnmatchcase(p, name) for p in table), f'-P {name}: a plugin bluetoothd has')
    for name, why in BLUETOOTHD_OFF.items():
        report(name not in table or any(fnmatch.fnmatchcase(name, p) for p in off),
               f'{name} off ({why})' if name in table else f'{name}: not in this bluetoothd')


def main():
    if len(sys.argv) != 2:
        sys.exit('usage: check-bluetooth.py ROOT')
    check_bluetoothd(sys.argv[1])
    sys.exit(1 if failures else 0)


if __name__ == '__main__':
    main()
