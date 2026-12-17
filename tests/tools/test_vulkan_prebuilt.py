#!/usr/bin/env python3
"""The Vulkan library shipped in prebuilt/pinvulkan matches its recorded provenance.

Runs under pytest and on its own (python tests/tools/test_vulkan_prebuilt.py). The first three
tests need no compiler. SPDX-License-Identifier: MIT
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys

import pytest

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
PRE = os.path.join(SDK, 'prebuilt', 'pinvulkan')
PIN = os.path.join(SDK, 'tools', 'pin.py')


def sha(data):
    return hashlib.sha256(data).hexdigest()


def lf(path):
    with open(path, 'rb') as f:
        return f.read().replace(b'\r\n', b'\n')


def provenance():
    with open(os.path.join(PRE, 'provenance.json'), encoding='utf-8') as f:
        return json.load(f)


def test_compressed_library_matches_provenance():
    lib = provenance()['library']
    with open(os.path.join(PRE, *lib['file'].split('/')), 'rb') as f:
        packed = f.read()
    assert len(packed) == lib['zst_bytes'] and sha(packed) == lib['zst_sha256']
    zstandard = pytest.importorskip('zstandard')
    data = zstandard.ZstdDecompressor().decompress(packed, max_output_size=lib['bytes'])
    assert len(data) == lib['bytes'] and sha(data) == lib['sha256']
    assert data[:8] == b'!<arch>\n'


def test_shipped_sources_headers_and_notices_match_provenance():
    """The headers, the notices and the SDK-side sources compiled into the library are the recorded ones
    (compared with LF line endings, so a Windows checkout passes)."""
    prov = provenance()
    for rel, digest in prov['sdk_text_files_sha256_lf'].items():
        assert sha(lf(os.path.join(SDK, *rel.split('/')))) == digest, rel + ' differs from the shipped library'
    assert len(prov['mesa']['commit']) == 40 and len(prov['mesa']['patch_sha256']) == 64
    assert any(k.startswith('graphics/mesa-patches/') for k in prov['sources_sha256'])
    with open(os.path.join(SDK, 'runtime', 'libpinvulkan', 'MESA-LICENSE.rst'), encoding='utf-8', errors='replace') as f:
        assert 'Permission is hereby granted, free of charge' in f.read()


def test_library_and_unpacked_copies_are_not_tracked_twice():
    """Only the compressed library is in git; lib/ stays build output."""
    if not os.path.exists(os.path.join(SDK, '.git')):
        pytest.skip('not a git checkout')
    tracked = subprocess.run(['git', '-C', SDK, 'ls-files', 'lib', 'prebuilt/pinvulkan'], capture_output=True, text=True).stdout.split()
    assert sorted(tracked) == ['prebuilt/pinvulkan/README.md', 'prebuilt/pinvulkan/aarch64/libpinvulkan.a.zst',
                               'prebuilt/pinvulkan/provenance.json'], tracked


def _has_compiler():
    sys.path.insert(0, os.path.join(SDK, 'tools'))
    return bool(os.environ.get('PIN_LLVM') or shutil.which('clang'))


@pytest.mark.skipif(not _has_compiler(), reason='needs LLVM')
def test_generated_project_packages(tmp_path):
    """pin new --graphics vulkan -> pin package: links the shipped driver, passes pin check, and the
    manifest carries the driver's identity and no preview marker. A 2D project has neither."""
    def run(*args):
        return subprocess.run([sys.executable, PIN, *args], capture_output=True, text=True, timeout=900)
    d = tmp_path / 'vk'
    assert run('new', 'org.ci.vk', str(d), '--template', '3d', '--graphics', 'vulkan').returncode == 0
    r = run('package', str(d))
    assert r.returncode == 0 and 'pin check: OK' in r.stdout and 'PREVIEW' not in r.stdout, r.stdout + r.stderr
    with open(d / 'build' / 'pkg' / 'manifest.json', encoding='utf-8') as f:
        m = json.load(f)
    prov = provenance()
    assert 'preview' not in m
    if m['vulkan_driver']['version'] != 'local build':      # a native-repository build may be installed instead
        assert m['vulkan_driver'] == {'version': prov['version'], 'sha256': prov['library']['sha256']}
        with open(os.path.join(SDK, 'lib', 'aarch64', 'libpinvulkan.a'), 'rb') as f:
            assert sha(f.read()) == prov['library']['sha256']
    assert (d / 'build' / 'pkg' / 'licenses' / 'mesa-vulkan.txt').is_file()
    assert list((d / 'dist').glob('org.ci.vk-1.tar.zst'))
    plain = tmp_path / 'plain'
    assert run('new', 'org.ci.plain', str(plain)).returncode == 0
    assert run('build', str(plain)).returncode == 0
    with open(plain / 'build' / 'pkg' / 'manifest.json', encoding='utf-8') as f:
        m = json.load(f)
    assert 'preview' not in m and 'vulkan_driver' not in m


if __name__ == '__main__':
    sys.exit(pytest.main(['-q', '-p', 'no:cacheprovider', __file__]))
