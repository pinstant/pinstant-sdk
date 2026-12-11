#!/usr/bin/env python3
"""golden - "old games keep running" check (docs/versioning.md).

    python tests/golden/golden.py make NAME    # build samples/hello now, keep it as hello-abi-NAME.*
    python tests/golden/golden.py check        # every kept binary vs. the current SDK

A golden binary is samples/hello built with an older SDK/ABI and committed
(hello-abi-1.0.elf at the ABI freeze, one per later ABI minor). `check`
verifies that each one still passes `pin check` and that the current
pin_abi.h serves what its ELF note asks for: same major, table at least
abi_min_size bytes. The kernel side of the test (🟦A): install
hello-abi-*.tar.zst on a card and run it on each new kernel; it must start,
draw, and exit back to the dashboard.

SPDX-License-Identifier: MIT
Copyright (c) 2026 The Pinstant SDK authors
"""
import glob
import json
import os
import shutil
import struct
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(os.path.dirname(HERE))
PIN = os.path.join(SDK, 'tools', 'pin.py')
ABI_CHECK = os.path.join(SDK, 'tools', 'abi-check', 'abi_check.py')


def note(path):
    """(abi_major, abi_min_size, sdk_version) from the .note.pinstant of an ELF."""
    d = open(path, 'rb').read()
    shoff, = struct.unpack_from('<Q', d, 0x28)
    shentsize, shnum = struct.unpack_from('<HH', d, 0x3A)
    for i in range(shnum):
        sh = shoff + i * shentsize
        stype, = struct.unpack_from('<I', d, sh + 4)
        if stype != 7:          # SHT_NOTE
            continue
        off, size = struct.unpack_from('<QQ', d, sh + 0x18)
        k = 0
        while k + 12 <= size:
            namesz, descsz, ntype = struct.unpack_from('<III', d, off + k)
            name = d[off + k + 12: off + k + 12 + namesz].rstrip(b'\0')
            desc = off + k + 12 + ((namesz + 3) & ~3)
            if name == b'Pinstant' and ntype == 1:
                major, minsize = struct.unpack_from('<II', d, desc)
                return major, minsize, d[desc + 16: desc + 32].rstrip(b'\0').decode()
            k = desc - off + ((descsz + 3) & ~3)
    return None


def make(name):
    hello = os.path.join(SDK, 'samples', 'hello')
    r = subprocess.run([sys.executable, PIN, 'package', hello])
    if r.returncode:
        sys.exit('golden: pin package samples/hello failed')
    shutil.copy2(os.path.join(hello, 'build', 'game.elf'), os.path.join(HERE, f'hello-abi-{name}.elf'))
    pkg = sorted(glob.glob(os.path.join(hello, 'dist', '*.tar.zst')), key=os.path.getmtime)[-1]
    shutil.copy2(pkg, os.path.join(HERE, f'hello-abi-{name}.tar.zst'))
    print(f'golden: kept hello-abi-{name}.elf / .tar.zst  note={note(os.path.join(HERE, f"hello-abi-{name}.elf"))}')


def check():
    cur = json.loads(subprocess.run([sys.executable, ABI_CHECK, 'dump'], capture_output=True,
                                    text=True, check=True).stdout)
    table = cur['structs']['pin_abi']['size']
    bad = 0
    elves = sorted(glob.glob(os.path.join(HERE, 'hello-abi-*.elf')))
    if not elves:
        print('golden: no golden binaries yet (golden.py make 1.0 at the ABI freeze)')
    for e in elves:
        n = os.path.basename(e)
        r = subprocess.run([sys.executable, PIN, 'check', e], capture_output=True, text=True)
        nt = note(e)
        if r.returncode or not nt:
            print(f'golden: {n}: FAIL pin check: {r.stderr.strip() or "no note"}')
            bad = 1
            continue
        major, minsize, sdkv = nt
        if major != cur['major']:
            print(f'golden: {n}: ABI major {major} (current header is {cur["major"]}): the kernel must '
                  'still serve it; checked on hardware only')
        elif minsize > table:
            print(f'golden: {n}: FAIL asks for a {minsize}-byte table, the current one is {table}')
            bad = 1
        else:
            print(f'golden: {n}: OK (SDK {sdkv}, ABI {major}, needs {minsize} <= {table} bytes)')
    return bad


if __name__ == '__main__':
    a = sys.argv[1:]
    if a[:1] == ['make'] and len(a) == 2:
        make(a[1])
    elif a in ([], ['check']):
        sys.exit(check())
    else:
        sys.exit(__doc__)
