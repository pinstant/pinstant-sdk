#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Pinstant SDK authors
"""Host tests for the shared Lua runtime (runtime/libpinlua).

    python tests/host/run_pinlua_tests.py [--size]

Builds the vendored Lua 5.4 + pin_lua.c + tests/host/test_pinlua.c with the
host clang and runs the test. --size also prints the aarch64 code size of
lib/aarch64/libpinlua.a (needs `pin sdk` first).
"""
import glob, os, subprocess, sys, tempfile

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(SDK, 'tools'))
LUA = os.path.join(SDK, 'runtime', 'libpinlua')
# The interpreter files the runtime uses (no io, os, debug, package, init).
LUA_SKIP = {'liolib.c', 'loslib.c', 'ldblib.c', 'loadlib.c', 'linit.c'}


def lua_sources():
    return [f for f in sorted(glob.glob(os.path.join(LUA, 'lua', '*.c'))) if os.path.basename(f) not in LUA_SKIP] + \
           [os.path.join(LUA, 'pin_lua.c')]


def lua_flags():
    return ['-I', LUA, '-I', os.path.join(LUA, 'lua'), '-include', os.path.join(LUA, 'pinlua_conf.h')]


def build(out, extra_src, extra_flags=()):
    cmd = ['clang', '-O2', '-g', '-w', '-D_CRT_SECURE_NO_WARNINGS'] + lua_flags() + list(extra_flags) + \
          lua_sources() + list(extra_src) + ['-o', out]
    subprocess.run(cmd, check=True)


def main():
    w = tempfile.mkdtemp(prefix='pinlua-')
    exe = os.path.join(w, 'test_pinlua.exe')
    build(exe, [os.path.join(SDK, 'tests', 'host', 'test_pinlua.c')])
    r = subprocess.run([exe])
    if '--size' in sys.argv:
        a = os.path.join(SDK, 'lib', 'aarch64', 'libpinlua.a')
        if os.path.exists(a):
            print(subprocess.run(['llvm-size', '-t', a], capture_output=True, text=True).stdout.splitlines()[-1], '(text data bss dec hex, aarch64)')
        else:
            print('no lib/aarch64/libpinlua.a: run "python tools/pin.py sdk" first')
    return r.returncode


if __name__ == '__main__':
    sys.exit(main())
