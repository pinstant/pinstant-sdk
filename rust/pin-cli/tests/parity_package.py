#!/usr/bin/env python3
"""Package validation and ustar parity; all fixtures live in a temp folder. MIT."""
import argparse
import copy
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zstandard

ROOT = Path(__file__).resolve().parents[3]


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pin.exe')
    args = ap.parse_args()
    native = [str(args.binary.resolve()), 'pkg']
    python = [sys.executable, str(ROOT / 'tools/pinpkg/pinpkg.py')]
    count = 0
    with tempfile.TemporaryDirectory(prefix='pkg-parity-') as directory:
        tmp = Path(directory)
        project = tmp / 'project'
        subprocess.run([sys.executable, str(ROOT / 'tools/pin.py'), 'new', 'org.test.package', str(project),
                        '--kind', 'engine-game', '--format', 'nes', '--title', 'Test ü'], check=True, capture_output=True)
        staged = tmp / 'staged'
        staged.mkdir()
        shutil.copytree(project / 'media', staged / 'media')
        shutil.copytree(project / 'content', staged / 'content')
        base = json.loads((project / 'pin.json').read_text())['manifest']
        cases = [base]
        for key in ['id', 'title', 'version', 'version_name', 'creator', 'category', 'age_rating', 'description', 'media']:
            for value in [None, False, 1, [], {}]:
                m = copy.deepcopy(base)
                if value is None:
                    del m[key]
                else:
                    m[key] = value
                cases.append(m)
        for key, value in [('id', 'bad'), ('id', 'org.-bad'), ('title', ''), ('title', 'x' * 64),
                           ('version', 0), ('description', 'ü' * 2100), ('links', [1]),
                           ('tags', ['native']), ('tags', ['a', 'a']), ('tags', ['UPPER']),
                           ('requires', {'format': 'bad!'}), ('content', ['../x']), ('content', []),
                           ('permissions', ['net']), ('channel', 'release'), ('abi', {'major': 1, 'minor': 0}),
                           ('background', True), ('presentation', 'micro'), ('type', 'bad'), ('license', {})]:
            m = copy.deepcopy(base)
            m[key] = value
            cases.append(m)
        for m in cases:
            (staged / 'manifest.json').write_text(json.dumps(m))
            observations = []
            for cmd in [python, native]:
                p = subprocess.run(cmd + [str(staged), '--check'], capture_output=True, timeout=20)
                observations.append((p.returncode, p.stdout.replace(b'\r\n', b'\n'), p.stderr.replace(b'\r\n', b'\n')))
            if observations[0] != observations[1]:
                print('Manifest:', m)
                print('Python:', observations[0], '\nRust:', observations[1])
                raise AssertionError('manifest validation parity failed')
            count += 1
        archives = []
        for cmd in [python, native]:
            (staged / 'manifest.json').write_text(json.dumps(base))
            p = subprocess.run(cmd + [str(staged), '-o', str(tmp / 'dist')], capture_output=True, timeout=30)
            assert p.returncode == 0, p.stderr
            path = tmp / 'dist/org.test.package-1.tar.zst'
            with path.open('rb') as source:
                raw = zstandard.ZstdDecompressor().stream_reader(source).read()
            with tarfile.open(fileobj=io.BytesIO(raw)) as archive:
                assert archive.getnames()[0] == 'manifest.json'
                manifest = json.load(archive.extractfile('manifest.json'))
                for f in manifest['files']:
                    import hashlib
                    assert hashlib.sha256(archive.extractfile(f['path']).read()).hexdigest() == f['sha256']
            archives.append(raw)
        if archives[0] != archives[1]:
            different = [i for i, (a, b) in enumerate(zip(*archives)) if a != b]
            print('First archive differences:', different[:30], 'lengths:', [len(a) for a in archives])
            if different:
                i = different[0]
                print('Python:', archives[0][max(0, i-10):i+30], '\nRust:', archives[1][max(0, i-10):i+30])
            raise AssertionError('decompressed deterministic ustar differs')
    print(f'package parity: {count} manifest cases and byte-identical decompressed ustar passed')


if __name__ == '__main__':
    main()
