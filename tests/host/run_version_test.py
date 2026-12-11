#!/usr/bin/env python3
"""run_version_test - the SDK version: VERSION, pin --version, manifest stamping
(sdk_min / sdk_version / sdk_built), pin.json "sdk_min" (and the old "sdk"),
pin new, and abi-check's version rule. Needs clang (pin doctor) for the build.

    python tests/host/run_version_test.py

SPDX-License-Identifier: MIT
"""
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PIN = os.path.join(SDK, 'tools', 'pin.py')
ABI = os.path.join(SDK, 'tools', 'abi-check', 'abi_check.py')
runs = fails = 0


def check(ok, what):
    global runs, fails
    runs += 1
    if not ok:
        fails += 1
    print(f'  {"ok  " if ok else "FAIL"} {what}')


def pin(*args, cwd=None):
    r = subprocess.run([sys.executable, PIN, *args], cwd=cwd, capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr


def load_pin():
    spec = importlib.util.spec_from_file_location('pin_under_test', PIN)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def main():
    ver = open(os.path.join(SDK, 'VERSION')).read().strip()
    print(f'version test: SDK {ver}')
    P = load_pin()
    check(P.sdk_version() == ver, 'sdk_version() is VERSION')
    check(re.match(r'^\d+\.\d+\.\d+(-rc\d+)?$', ver) is not None, 'VERSION is MAJOR.MINOR.PATCH[-rcN]')
    check(P.sdk_core() == re.match(r'\d+\.\d+\.\d+', ver).group(0), 'sdk_core() drops the -rc')
    built = P.sdk_built()
    check(built.startswith(ver) and re.match(r'^(\+\d+\.[0-9a-f]{7,})?$', built[len(ver):]) is not None,
          f'sdk_built() = VERSION + "+count.hash" or nothing ({built})')
    rc, out = pin('--version')
    check(rc == 0 and out.strip() == f'pin (Pinstant SDK) {built}', f'pin --version: {out.strip()}')

    # ordering, and old minimums without -rc
    k = P.version_key
    check(k('1.0.0-rc9') < k('1.0.0-rc10') < k('1.0.0') < k('1.0.1') and k('1.0') is None, 'version order')
    check(P.project_sdk_min({'sdk': '1.0.0'}) == '1.0.0' and P.project_sdk_min({'sdk_min': '1.0.0-rc9', 'sdk': 'x'}) == '1.0.0-rc9',
          'sdk_min, else the old "sdk"')

    # build-number fallback without git: BUILD_INFO (what pin vendor writes)
    with tempfile.TemporaryDirectory() as td:
        open(os.path.join(td, 'VERSION'), 'w').write('2.3.4-rc5\n')
        open(os.path.join(td, 'BUILD_INFO'), 'w').write('+42.abc1234\n')
        P.SDK, P._BUILD_META = td, None
        check(P.sdk_built() == '2.3.4-rc5+42.abc1234', f'no git: BUILD_INFO ({P.sdk_built()})')
        os.remove(os.path.join(td, 'BUILD_INFO'))
        P._BUILD_META = None
        check(P.sdk_built() == '2.3.4-rc5', 'no git, no BUILD_INFO: the version alone')

    with tempfile.TemporaryDirectory() as td:
        # an existing project with the old key
        proj = os.path.join(td, 'hello')
        shutil.copytree(os.path.join(SDK, 'samples', 'hello'), proj, ignore=shutil.ignore_patterns('build', 'dist'))
        pj = json.load(open(os.path.join(proj, 'pin.json')))
        pj.pop('sdk_min', None)
        pj['sdk'] = '1.0.0'
        json.dump(pj, open(os.path.join(proj, 'pin.json'), 'w'), indent=2)
        rc, out = pin('build', proj)
        check(rc == 0, 'pin build (old "sdk": "1.0.0")' + ('' if rc == 0 else '\n' + out))
        check('project needs SDK' not in out, 'no "needs SDK" warning: 1.0.0 is met by its rcs')
        m = json.load(open(os.path.join(proj, 'build', 'pkg', 'manifest.json')))
        check(m.get('sdk_min') == '1.0.0' and m.get('sdk_version') == '1.0.0', 'manifest sdk_min = sdk_version = the minimum')
        check(m.get('sdk_built') == built, f'manifest sdk_built = {m.get("sdk_built")}')
        check(f'SDK {built}, needs SDK 1.0.0' in out, 'build line says both')
        # a newer minimum than this SDK: warned, still built
        pj['sdk_min'] = '9.0.0-rc1'
        json.dump(pj, open(os.path.join(proj, 'pin.json'), 'w'), indent=2)
        rc, out = pin('build', proj)
        check(rc == 0 and 'project needs SDK 9.0.0-rc1 or newer' in out, 'sdk_min above this SDK: warning')
        m = json.load(open(os.path.join(proj, 'build', 'pkg', 'manifest.json')))
        check(m.get('sdk_min') == '9.0.0-rc1', 'sdk_min wins over the old key')
        # the template
        rc, out = pin('new', 'com.example.vertest', os.path.join(td, 'vertest'))
        nj = json.load(open(os.path.join(td, 'vertest', 'pin.json')))
        check(rc == 0 and nj.get('sdk_min') == ver and 'sdk' not in nj, f'pin new writes "sdk_min": "{nj.get("sdk_min")}"')

        # abi-check's version rule, on a copy of the SDK's version files
        c = os.path.join(td, 'sdkcopy')
        os.makedirs(os.path.join(c, 'include', 'pinstant'))
        for f in ('VERSION', 'include/pinstant/pin_abi.h', 'include/pinstant/pin_version.h'):
            shutil.copy2(os.path.join(SDK, f), os.path.join(c, f))
        env = dict(os.environ, ABI_CHECK_SDK=c)

        def abi():
            r = subprocess.run([sys.executable, ABI, 'version'], env=env, capture_output=True, text=True)
            return r.returncode, r.stdout
        rc, out = abi()
        check(rc == 0, 'abi-check version: OK on the SDK as it is')
        mm = re.match(r'^(\d+\.\d+\.\d+)-rc(\d+)$', ver)
        if mm:
            open(os.path.join(c, 'VERSION'), 'w').write(f'{mm.group(1)}-rc{int(mm.group(2)) - 1}\n')
            rc, out = abi()
            check(rc == 1 and 'bump VERSION' in out, 'VERSION behind the ABI rc: error')
            open(os.path.join(c, 'VERSION'), 'w').write(f'{mm.group(1)}\n')
            rc, out = abi()
            check(rc == 1 and 'is a draft' in out, 'VERSION without -rc while the ABI is a draft: error')
            open(os.path.join(c, 'VERSION'), 'w').write(ver + '\n')
        hv = os.path.join(c, 'include', 'pinstant', 'pin_version.h')
        open(hv, 'w').write(open(hv).read().replace(f'"{ver}"', '"0.0.1"'))
        rc, out = abi()
        check(rc == 1 and 'pin_version.h' in out, 'pin_version.h differs from VERSION: error')

    print(f'version test: {runs} checks, {fails} failed')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
