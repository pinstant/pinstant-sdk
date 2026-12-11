#!/usr/bin/env python3
"""Host tests for libpinhttp (verified HTTPS, <pinstant/pin_http.h>).

    python tests/host/run_https_tests.py [test]     # test: get reject stream range cancel resume pinsys

Builds tests/host/https/test_https.c with runtime/libpinhttp, libpinsys,
mbedTLS (runtime/mbedtls, the SDK's config) and host_abi.c using the host
clang (objects cached in tests/host/https/build/), starts
tests/host/https/server.py (Python ssl) on free local ports with the
TEST-ONLY certificates in tests/host/https/certs/, and runs the tests.
Needs: host clang (Windows, like the other host tests), Python 3.
SPDX-License-Identifier: MIT
"""
import glob, os, socket, subprocess, sys

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
H = os.path.join(SDK, 'tests', 'host')
T = os.path.join(H, 'https')
B = os.path.join(T, 'build')
FLAGS = ['-O2', '-g', '-w', '-D_CRT_SECURE_NO_WARNINGS', '-I', os.path.join(H, 'compat'),
         '-I', os.path.join(SDK, 'include'), '-I', os.path.join(SDK, 'runtime', 'libpinsys'),
         '-I', os.path.join(SDK, 'runtime', 'libpinhttp'),
         '-I', os.path.join(SDK, 'runtime', 'libpinshell'),
         '-I', os.path.join(SDK, 'runtime', 'mbedtls', 'include'),
         '-I', os.path.join(SDK, 'runtime', 'mbedtls', 'pin'),
         '-DMBEDTLS_CONFIG_FILE="mbedtls_config_pin.h"', '-DPINHOST_USE_HTTPS=1',
         '-DPIN_SHELL_PROPOSE_05', '-DPIN_SHELL_PROPOSE_06', '-DPIN_SHELL_PROPOSE_08',
         '-I', os.path.join(SDK, 'runtime', 'libpinbridge'), '-I', os.path.join(SDK, 'runtime', 'libpinlua'),
         '-I', os.path.join(SDK, 'runtime', 'libpinlua', 'lua'), '-DZSTD_DISABLE_ASM', '-DZSTD_MULTITHREAD=0']
LUA = os.path.join(SDK, 'runtime', 'libpinlua')
LUA_SKIP = {'liolib.c', 'loslib.c', 'ldblib.c', 'loadlib.c', 'linit.c'}
LUA_FLAGS = ['-include', os.path.join(LUA, 'pinlua_conf.h')]


def build(test_source=None, output_name='test_https', shell=False):
    # Independent suites may build together; never let one compiler overwrite
    # another suite's objects while its executable is being linked.
    build_dir = os.path.join(B, output_name)
    srcs = (sorted(glob.glob(os.path.join(SDK, 'runtime', 'mbedtls', 'library', '*.c'))) +
            sorted(glob.glob(os.path.join(SDK, 'runtime', 'libpinhttp', '*.c'))) +
            sorted(glob.glob(os.path.join(SDK, 'runtime', 'libpinsys', '*.c'))) +   # section 7: all of it
            [os.path.join(H, 'host_abi.c'), test_source or os.path.join(T, 'test_https.c')])
    # libpinsys calls pin_time_us (libpin's, absent in a host program): supply it
    # unless the test program brings its own
    main_src = test_source or os.path.join(T, 'test_https.c')
    if 'uint64_t pin_time_us(void)' not in open(main_src, encoding='utf-8', errors='replace').read():
        srcs.append(os.path.join(H, 'bridge', 'host_time.c'))
    lua = []
    if shell:
        srcs += sorted(glob.glob(os.path.join(SDK, 'runtime', 'libpinshell', '*.c')))
        srcs += [os.path.join(H, 'host_shell_abi.c')]
        # the shell runs store bridges: the bridge host and the Lua runtime (docs/store-bridge.md)
        lua = [f for f in sorted(glob.glob(os.path.join(LUA, 'lua', '*.c'))) if os.path.basename(f) not in LUA_SKIP]
        srcs += lua + sorted(glob.glob(os.path.join(LUA, '*.c'))) + sorted(glob.glob(os.path.join(SDK, 'runtime', 'libpinbridge', '*.c')))
    hdrs = (glob.glob(os.path.join(SDK, 'runtime', '**', '*.h'), recursive=True) +
            glob.glob(os.path.join(SDK, 'include', 'pinstant', '*.h')))
    newest_h = max(os.path.getmtime(x) for x in hdrs)
    os.makedirs(build_dir, exist_ok=True)
    objs, todo = [], []
    for s in srcs:
        o = os.path.join(build_dir, os.path.basename(os.path.dirname(s)) + '_' + os.path.basename(s) + '.o')
        objs.append(o)
        if not os.path.exists(o) or os.path.getmtime(o) < max(os.path.getmtime(s), newest_h):
            todo.append((s, o))
    procs = []
    for s, o in todo:                                   # parallel compiles
        procs.append((s, subprocess.Popen(['clang'] + FLAGS + (LUA_FLAGS if s in lua else []) + ['-c', s, '-o', o])))
        if len(procs) >= 16:
            s0, p0 = procs.pop(0)
            if p0.wait():
                sys.exit(f'compile failed: {s0}')
    for s0, p0 in procs:
        if p0.wait():
            sys.exit(f'compile failed: {s0}')
    exe = os.path.join(build_dir, output_name + '.exe')
    if todo or not os.path.exists(exe) or any(os.path.getmtime(o) > os.path.getmtime(exe) for o in objs):
        r = subprocess.run(['clang', '-g'] + objs + ['-lws2_32', '-ladvapi32', '-o', exe])
        if r.returncode:
            sys.exit('link failed')
    return exe


def free_base(n=10):
    for base in range(47100, 60000, 37):
        ok = True
        for i in range(n):
            s = socket.socket()
            try:
                s.bind(('127.0.0.1', base + i))
            except OSError:
                ok = False
            finally:
                s.close()
            if not ok:
                break
        if ok:
            return base
    sys.exit('no free ports')


def main():
    exe = build()
    base = free_base()
    srv = subprocess.Popen([sys.executable, os.path.join(T, 'server.py'), str(base)],
                           stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        if srv.stdout.readline().strip() != 'ready':
            sys.exit('server did not start')
        r = subprocess.run([exe, str(base), os.path.join(T, 'certs')] + sys.argv[1:2])
        return r.returncode
    finally:
        srv.stdin.close()
        srv.kill()


if __name__ == '__main__':
    sys.exit(main())
