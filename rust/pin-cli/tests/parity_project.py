#!/usr/bin/env python3
"""Project scaffold/art parity: metadata/source bytes and decoded pixels. MIT."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]


def snapshot(project):
    result = {}
    for path in project.rglob('*'):
        if not path.is_file():
            continue
        rel = path.relative_to(project).as_posix()
        if path.suffix == '.png':
            with Image.open(path) as image:
                result[rel] = (image.size, image.mode, image.tobytes())
        elif path.name == 'pin.json':
            result[rel] = json.loads(path.read_text())
        else:
            result[rel] = path.read_bytes()
    return result


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pin.exe')
    args = ap.parse_args()
    env = dict(os.environ, PINSTANT_SDK=str(ROOT))
    commands = [[sys.executable, str(ROOT / 'tools/pin.py')], [str(args.binary.resolve())]]
    with tempfile.TemporaryDirectory(prefix='project-parity-') as directory:
        project = Path(directory) / 'project'
        for extra in [[], ['--template', '3d'], ['--lang', 'cpp'], ['--lang', 'rust'],
                      ['--template', '3d', '--graphics', 'opengl'],
                      ['--template', '3d', '--graphics', 'opengl', '--lang', 'cpp'],
                      ['--template', '3d', '--lang', 'rust'],
                      ['--template', '3d', '--graphics', 'opengl', '--lang', 'rust'],
                      ['--template', '3d', '--graphics', 'vulkan'],
                      ['--template', '3d', '--graphics', 'vulkan', '--lang', 'cpp'],
                      ['--kind', 'engine', '--format', 'nes', '--template', '3d', '--lang', 'rust'],
                      ['--kind', 'engine', '--format', 'nes'],
                      ['--kind', 'engine-game', '--format', 'nes', '--tags', 'a,b']]:
            observed = []
            for command in commands:
                if project.exists():
                    shutil.rmtree(project)
                result = subprocess.run(command + ['new', 'org.test.example', str(project), '--title', 'Parity ü'] + extra,
                                        env=env, capture_output=True, timeout=30)
                assert result.returncode == 0, result.stderr
                observed.append((result.stdout.replace(b'\r\n', b'\n'), result.stderr.replace(b'\r\n', b'\n'), snapshot(project)))
            if observed[0] != observed[1]:
                print('FAIL:', extra)
                print('stdout:', observed[0][0], observed[1][0])
                for key in set(observed[0][2]) | set(observed[1][2]):
                    if observed[0][2].get(key) != observed[1][2].get(key):
                        print('Differing file:', key)
                raise AssertionError('project/pixel parity mismatch')
            print('project/pixel parity:', extra or ['default C'], 'passed')
        for extra in [['new', 'bad'], ['new', 'org.test.example', str(project)], ['art', str(project)],
                      ['new', 'org.test.empty', str(project / 'nested'), '--kind', 'engine-game']]:
            observed = [subprocess.run(command + extra, env=env, capture_output=True, timeout=30) for command in commands]
            assert [(r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')) for r in observed][0] == \
                   [(r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')) for r in observed][1]
        # --graphics: vulkan has no Rust starter, and 2d has no graphics API; nothing is written
        refused = Path(directory) / 'refused'
        for extra, code in [(['--template', '3d', '--graphics', 'vulkan', '--lang', 'rust'], 1),
                            (['--graphics', 'vulkan'], 1), (['--graphics', 'opengl'], 1),
                            (['--template', '2d', '--graphics', 'opengl'], 1),
                            (['--kind', 'engine-game', '--format', 'nes', '--graphics', 'opengl'], 1),
                            (['--template', '3d', '--graphics', 'direct3d'], 2)]:
            observed = [subprocess.run(command + ['new', 'org.test.refused', str(refused)] + extra,
                                       env=env, capture_output=True, timeout=30) for command in commands]
            observed = [(r.returncode, r.stdout.replace(b'\r\n', b'\n'), r.stderr.replace(b'\r\n', b'\n')) for r in observed]
            assert observed[0] == observed[1], (extra, observed)
            assert observed[0][0] == code and observed[0][2], (extra, observed[0])
            assert not refused.exists(), (extra, 'left a project folder behind')
        helps = [subprocess.run(command + ['new', '--help'], env=dict(env, COLUMNS='80'), capture_output=True, timeout=30)
                 for command in commands]
        assert helps[0].stdout.replace(b'\r\n', b'\n') == helps[1].stdout.replace(b'\r\n', b'\n') and b'--graphics' in helps[0].stdout
    print('project CLI error and existing-art parity: passed')
    print('pin new --graphics refusal and help parity: passed')


if __name__ == '__main__':
    main()
