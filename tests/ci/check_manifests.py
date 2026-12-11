#!/usr/bin/env python3
"""Validate every pin.json in the SDK (samples, games, ports, apps) without a compiler.

    python tests/ci/check_manifests.py [--strict-art]

For each project it builds the manifest the way `pin build` would (entry/sdk_api/abi
for programs with an ELF, none for engine-run games and os packages, sdk_version,
default media), runs pinpkg.validate_manifest on it, and checks the art files in the
project's media folder (4a sizes) when Pillow is installed. Missing art is a warning
(some ports keep their art outside git), unless --strict-art.

SPDX-License-Identifier: MIT
"""
import json
import os
import subprocess
import sys

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, os.path.join(SDK, 'tools'))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinpkg'))
import pin      # noqa: E402
import pinpkg   # noqa: E402


def projects():
    out = subprocess.run(['git', 'ls-files', '-z', '--', '*pin.json'], cwd=SDK, capture_output=True,
                         check=True).stdout.decode()
    return sorted(p for p in out.split('\0') if p.endswith('pin.json') and not p.startswith('templates/'))


def check(rel, strict_art):
    errs, warns = [], []
    d = os.path.join(SDK, os.path.dirname(rel))
    try:
        with open(os.path.join(SDK, rel), encoding='utf-8') as f:
            proj = json.load(f)
    except ValueError as e:
        return [f'invalid JSON: {e}'], []
    if not isinstance(proj.get('manifest'), dict) or not isinstance(proj.get('build'), dict):
        return ['needs "manifest" and "build" objects'], []
    m = dict(proj['manifest'])
    has_elf = not ((m.get('type', 'game') == 'game' and 'requires' in m) or m.get('type') == 'os')
    if has_elf:
        m['entry'] = 'game.elf'
        m['sdk_api'] = pin.abi_major()
        amin = proj['build'].get('abi_min_minor', pin.abi_minor())
        if not isinstance(amin, int) or not 0 <= amin <= pin.abi_minor():
            errs.append(f'build.abi_min_minor must be an integer 0..{pin.abi_minor()}')
            amin = pin.abi_minor()
        m['abi'] = {'major': pin.abi_major(), 'minor': amin}
    else:
        for k in ('entry', 'sdk_api', 'abi'):
            m.pop(k, None)
    m['sdk_version'] = pin.sdk_version()
    m.setdefault('media', dict(pin.DEFAULT_MEDIA))
    m.pop('files', None)
    errs += pinpkg.validate_manifest(m, None)
    media_dir = os.path.join(d, proj['build'].get('media_dir', 'media'))
    for key, p in (m.get('media') or {}).items():
        if not isinstance(p, str) or not p.startswith('media/'):
            continue
        f = os.path.join(media_dir, p[len('media/'):])
        if not os.path.isfile(f):
            (errs if strict_art else warns).append(f'media.{key}: {os.path.relpath(f, SDK)} not in the checkout')
            continue
        try:
            errs += [f'media.{key}: {e}' for e in pinpkg.check_art(f, key)]
        except ImportError:
            pass
    return errs, warns


def main():
    strict = '--strict-art' in sys.argv
    bad = 0
    ps = projects()
    for rel in ps:
        errs, warns = check(rel, strict)
        for w in warns:
            print(f'warning: {rel}: {w}')
        for e in errs:
            print(f'ERROR: {rel}: {e}')
        bad += bool(errs)
    print(f'check_manifests: {len(ps)} pin.json, {bad} with errors')
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
