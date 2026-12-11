#!/usr/bin/env python3
"""Host test of libpin's app lifecycle requests (pin_lifecycle.h):
runtime/libpin/lifecycle.c + input.c against a fake kernel table, once as a
kernel without the rc9 calls ("old") and once with them ("new"; skipped
until pin_abi.h has sys_request_*).

    python tests/host/run_lifecycle_tests.py [--include DIR]

--include: a different include/ folder (e.g. one with the rc9 patch applied).
Needs host clang. SPDX-License-Identifier: MIT
"""
import argparse, os, subprocess, sys, tempfile

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--include', default=os.path.join(SDK, 'include'))
    ap.add_argument('--libpin', default=os.path.join(SDK, 'runtime', 'libpin'))
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as t:
        exe = os.path.join(t, 'test_lifecycle.exe')
        cmd = ['clang', '-O1', '-g', '-Wall', '-Wno-unused-function', '-D_CRT_SECURE_NO_WARNINGS',
               '-I', a.include,
               os.path.join(SDK, 'tests', 'host', 'test_lifecycle.c'),
               os.path.join(a.libpin, 'lifecycle.c'), os.path.join(a.libpin, 'input.c'), '-o', exe]
        subprocess.run(cmd, check=True)
        bad = 0
        for mode in ('old', 'new'):
            bad |= subprocess.run([exe, mode]).returncode
    print('lifecycle tests: ' + ('FAILED' if bad else 'all passed'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
