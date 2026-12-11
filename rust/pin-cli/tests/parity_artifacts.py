#!/usr/bin/env python3
"""Native ABI/CA/boot-image artifact parity. Temp files only; no device writes. MIT."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]


def digest(path):
    result = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            result.update(chunk)
    return result.hexdigest()


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pin.exe')
    ap.add_argument('--sd-image', action='store_true', help='also compare two 528 MiB sparse image files')
    ap.add_argument('--skip-abi', action='store_true', help='explicitly omit ABI compilation when the host lacks clang')
    args = ap.parse_args()
    binary = str(args.binary.resolve())
    env = dict(os.environ, PINSTANT_SDK=str(ROOT))
    if args.skip_abi:
        print('ABI parity explicitly skipped (host toolchain unavailable)')
    else:
        native = subprocess.check_output([binary, 'abi-check', 'dump'], env=env)
        python = subprocess.check_output([sys.executable, str(ROOT / 'tools/abi-check/abi_check.py'), 'dump'], env=env)
        assert json.loads(native) == json.loads(python)
        print('ABI dump parity: passed')
        native = subprocess.run([binary, 'abi-check'], env=env, capture_output=True)
        python = subprocess.run([sys.executable, str(ROOT / 'tools/abi-check/abi_check.py')], env=env, capture_output=True)
        assert native.returncode == python.returncode and native.stdout.replace(b'\r\n', b'\n') == python.stdout.replace(b'\r\n', b'\n')
        print('ABI snapshot comparison parity: passed')
    with tempfile.TemporaryDirectory(prefix='pin-artifact-parity-') as directory:
        tmp = Path(directory)
        sdk = tmp / 'sdk'
        ca = sdk / 'runtime/libpinhttp/ca'
        ca.mkdir(parents=True)
        shutil.copyfile(ROOT / 'runtime/libpinhttp/ca/cacert.pem', ca / 'cacert.pem')
        tools = sdk / 'tools'
        tools.mkdir()
        shutil.copyfile(ROOT / 'tools/mkcabundle.py', tools / 'mkcabundle.py')
        subprocess.run([sys.executable, str(tools / 'mkcabundle.py')], check=True, capture_output=True)
        generated = (sdk / 'runtime/libpinhttp/ca_bundle.c').read_bytes()
        subprocess.run([binary, 'cabundle'], env=dict(env, PINSTANT_SDK=str(sdk)), check=True, capture_output=True)
        assert (sdk / 'runtime/libpinhttp/ca_bundle.c').read_bytes() == generated
        print('CA generator byte parity: passed')
        firmware = tmp / 'firmware'
        firmware.mkdir()
        for filename in ['start4.elf', 'fixup4.dat', 'bcm2711-rpi-400.dtb', 'bcm2711-rpi-4-b.dtb', 'LICENCE.broadcom', 'COPYING.linux']:
            (firmware / filename).write_bytes(('fixture:' + filename).encode())
        kernel = tmp / 'kernel8.img'
        for size in [1024, 17 << 20]:
            kernel.write_bytes(b'kernel\x00\xff' * (size // 8))
            results = []
            for name, cmd in [('py', [sys.executable, str(ROOT / 'tools/mkbootdrive/mkbootdrive.py')]),
                              ('rs', [binary, 'bootdrive'])]:
                out = tmp / (name + '.img')
                subprocess.run(cmd + ['bootimg', str(out), '--firmware', str(firmware), '--kernel', str(kernel),
                                      '--os-version', '42', '--os-version-name', 'test.42'], check=True, capture_output=True, env=env)
                meta = json.loads(out.with_suffix('.json').read_text())
                meta.pop('built')
                results.append((digest(out), meta))
            assert results[0] == results[1], results
            print(f'FAT boot image byte parity ({size} byte kernel): passed')
        staged = []
        for name, cmd in [('py', [sys.executable, str(ROOT / 'tools/mkbootdrive/mkbootdrive.py')]),
                          ('rs', [binary, 'bootdrive'])]:
            out = tmp / name
            subprocess.run(cmd + ['stage', str(out), '--firmware', str(firmware), '--kernel', str(kernel),
                                  '--os-version', '42', '--core'], check=True, capture_output=True, env=env)
            snapshot = {}
            for path in out.rglob('*'):
                if path.is_file():
                    data = path.read_bytes()
                    if path.suffix == '.json':
                        data = json.loads(data)
                        data.pop('built', None)
                        data.pop('installed', None)
                    snapshot[path.relative_to(out).as_posix()] = data
            staged.append(snapshot)
        assert staged[0] == staged[1]
        print('Staged core tree parity (timestamps excluded): passed')
        if args.sd_image:
            images = []
            for name, cmd in [('py', [sys.executable, str(ROOT / 'tools/mkbootdrive/mkbootdrive.py')]),
                              ('rs', [binary, 'bootdrive'])]:
                out = tmp / (name + '-sd.img')
                # Exactly the same tree, including os.json timestamps.
                subprocess.run(cmd + ['sd-image', str(out), '--tree', str(tmp / 'py'), '--size', '528M',
                                      '--size-sys', '260M'], check=True, capture_output=True, env=env)
                images.append(digest(out))
            assert images[0] == images[1], images
            print('FAT32 SD image byte parity: passed')


if __name__ == '__main__':
    main()
