#!/usr/bin/env python3
"""run_http_clock_test - libpinsys http.c never tells the time through a freed
transport (a closed bridge's): tests/host/test_http_clock.c. Needs host clang.

    python tests/host/run_http_clock_test.py

SPDX-License-Identifier: MIT
"""
import os
import shutil
import subprocess
import sys
import tempfile

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SYS = os.path.join(SDK, 'runtime', 'libpinsys')


def main():
    cc = shutil.which('clang') or shutil.which('cc') or shutil.which('gcc')
    if not cc:
        print('no host C compiler (clang)')
        return 2
    with tempfile.TemporaryDirectory() as d:
        exe = os.path.join(d, 'test_http_clock' + ('.exe' if os.name == 'nt' else ''))
        src = [os.path.join(SDK, 'tests', 'host', 'test_http_clock.c'),
               os.path.join(SYS, 'http.c'), os.path.join(SYS, 'clock.c')]
        defs = ['-D_CRT_SECURE_NO_WARNINGS'] if os.name == 'nt' else []
        compat = ['-I', os.path.join(SDK, 'tests', 'host', 'compat')] if os.name == 'nt' else []   # strings.h
        r = subprocess.run([cc, '-std=c11', '-O1', '-g', '-Wall', *compat, '-I', SYS, *defs, *src, '-o', exe],
                           capture_output=True, text=True)
        if r.returncode:
            print(r.stdout + r.stderr)
            return 1
        return subprocess.run([exe]).returncode


if __name__ == '__main__':
    sys.exit(main())
