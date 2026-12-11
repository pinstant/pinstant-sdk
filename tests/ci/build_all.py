#!/usr/bin/env python3
"""Compile every tracked pin.json project with `pin build` (the dedicated `pinstant` CI runner).

    python tests/ci/build_all.py [--skip DIR ...] [DIR ...]

- Engine-run games (a ROM/WAD/data package for an engine: pin says "nothing to compile") are
  skipped.
- A project whose code builds (`pin check: OK`) but whose package can't be staged only because
  media files are missing that its .gitignore keeps out of git (official art the user supplies,
  e.g. ports/atari2600, ports/gameboy) counts as compiled, with a note.
Anything else that fails is an error (exit 1).

SPDX-License-Identifier: MIT
"""
import argparse
import json
import os
import re
import subprocess
import sys

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
PIN = os.path.join(SDK, 'tools', 'pin.py')
MISSING = re.compile(r'file "([^"]+)" not found')


def projects():
    out = subprocess.run(['git', 'ls-files', '-z', '--', '*pin.json'], cwd=SDK, capture_output=True,
                         check=True).stdout.decode()
    return sorted(os.path.dirname(p) for p in out.split('\0')
                  if p.endswith('pin.json') and not p.startswith('templates/'))


def ignored(project, rel):
    r = subprocess.run(['git', 'check-ignore', '-q', os.path.join(project, rel)], cwd=SDK)
    return r.returncode == 0


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--skip', action='append', default=[], help='project dir to leave out')
    ap.add_argument('dirs', nargs='*', help='only these projects (default: every tracked pin.json)')
    args = ap.parse_args()
    built, skipped, notes, failed = [], [], [], []
    for p in args.dirs or projects():
        p = p.rstrip('/')
        if p in args.skip:
            skipped.append(f'{p} (--skip)')
            continue
        with open(os.path.join(SDK, p, 'pin.json'), encoding='utf-8') as f:
            proj = json.load(f)
        print(f'== pin build {p}', flush=True)
        r = subprocess.run([sys.executable, PIN, 'build', p], cwd=SDK, capture_output=True, text=True)
        out = r.stdout + r.stderr
        if r.returncode and 'nothing to compile' in out:
            skipped.append(f'{p} (engine-run game, nothing to compile)')
            continue
        if r.returncode == 0:
            built.append(p)
            continue
        missing = MISSING.findall(out)
        if 'pin check: OK' in out and missing and all(ignored(p, m) for m in missing):
            built.append(p)
            notes.append(f'{p}: code OK; not packaged, {len(missing)} git-ignored media file(s) missing')
            continue
        failed.append(p)
        print(out[-4000:])
    print(f'\nbuilt {len(built)}, skipped {len(skipped)}, failed {len(failed)}')
    for s in skipped:
        print(f'  skipped {s}')
    for n in notes:
        print(f'  note    {n}')
    for f in failed:
        print(f'  FAILED  {f}')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
