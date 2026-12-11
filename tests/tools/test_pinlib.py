# SPDX-License-Identifier: MIT
"""Tests for tools/pinlib (library dependencies): semver, licences, resolver, lockfile, archives.
No compiler and no store needed: the registry is a fake in-process index.

    python -m pytest tests/tools/test_pinlib.py
"""
import hashlib
import io
import json
import os
import sys
import tarfile

import pytest

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinlib'))
import pinlib  # noqa: E402
import semver  # noqa: E402


# ------------------------------------------------------------------ semver
@pytest.mark.parametrize('req,ver,ok', [
    ('^1.2', '1.9.0', True), ('^1.2', '2.0.0', False), ('^0.3', '0.3.9', True), ('^0.3', '0.4.0', False),
    ('~5.4', '5.4.9', True), ('~5.4', '5.5.0', False), ('>=1.0, <2.0', '1.99.0', True),
    ('>=1.0, <2.0', '2.0.0', False), ('=1.3.1', '1.3.1', True), ('*', '9.9.9', True), ('1.3', '1.4.0', True),
])
def test_semver_matches(req, ver, ok):
    assert semver.matches(req, semver.parse_version(ver)) is ok


def test_semver_rejects_prerelease():
    with pytest.raises(semver.VersionError):
        semver.parse_version('1.0.0-beta')


# ------------------------------------------------------------------ licences
@pytest.mark.parametrize('expr,cls', [
    ('MIT', 'permissive'), ('Zlib', 'permissive'), ('MIT OR Unlicense', 'permissive'),
    ('LGPL-2.1-or-later', 'lgpl'), ('GPL-3.0-only', 'gpl'), ('GPL-2.0-only OR MIT', 'permissive'),
    ('MIT AND LGPL-3.0-only', 'lgpl'), ('AGPL-3.0-only', 'gpl'), ('(GPL-2.0-only OR LGPL-2.1-only)', 'lgpl'),
])
def test_license_class(expr, cls):
    assert pinlib.license_class(expr) == cls


def test_gpl_hard_error_only_for_non_gpl_games():
    deps = [{'name': 'g', 'version': '1.0.0', 'license': 'GPL-3.0-only'}]
    with pytest.raises(SystemExit, match='GPL-compatible'):
        pinlib.license_report({'manifest': {'license': 'MIT'}}, deps, strict=True)
    assert pinlib.license_report({'manifest': {'license': 'GPL-3.0-or-later'}}, deps, strict=True) == []
    lg = [{'name': 'l', 'version': '1.0.0', 'license': 'LGPL-2.1-only'}]
    assert pinlib.license_report({'manifest': {'license': 'MIT'}}, lg, strict=True) == lg


# ------------------------------------------------------------------ resolver (fake registry)
def ver(v, rev=1, deps=None, sdk='>=1.0, <2.0', compat=None, yanked=False, features=None, provides=()):
    return {'version': v, 'revision': rev, 'dependencies': deps or {}, 'sdk': sdk, 'compat': compat or {},
            'yanked': yanked, 'license': 'MIT', 'features': features or {'default': []},
            'sha256': hashlib.sha256(f'{v}-{rev}'.encode()).hexdigest(), 'url': f'/files/x-{v}-r{rev}.tar.zst',
            'attribution': 'x', 'abi_min_minor': 0, 'provides': list(provides)}


class FakeP:
    @staticmethod
    def sdk_version():
        return '1.2.0'

    @staticmethod
    def sdk_core():
        return '1.2.0'

    @staticmethod
    def sdk_built():
        return '1.2.0+1.abcdef0'

    @staticmethod
    def project_sdk_min(proj):
        return str(proj.get('sdk_min') or proj.get('sdk') or '').strip()

    @staticmethod
    def resolve_store(name=None):
        return 'test', 'http://store.invalid', None

    @staticmethod
    def store_identity(url):
        return {'store_id': 'test-store'}


@pytest.fixture
def registry(monkeypatch):
    idx = {}

    def index(self, name):
        if name not in idx:
            raise SystemExit(f'pin: no library "{name}"')
        return {'name': name, 'versions': idx[name]}
    monkeypatch.setattr(pinlib.Registry, 'index', index)
    return idx


def resolve(tmp_path, deps, lock=None, update=None, overrides=None):
    proj = {'sdk': '1.2.0', 'dependencies': deps, 'manifest': {'license': 'MIT'}, 'build': {}}
    if overrides:
        proj['overrides'] = overrides
    r = pinlib.Resolver(FakeP, str(tmp_path), proj, lock, update)
    sol, feats, reqs = r.resolve()
    return {n: f'{c.version}-r{c.revision}' for n, c in sol.items()}, feats, r


def test_newest_compatible_and_transitive(tmp_path, registry):
    registry['a'] = [ver('1.0.0'), ver('1.2.0', deps={'b': '^2.1'}), ver('2.0.0')]
    registry['b'] = [ver('2.0.0'), ver('2.1.0'), ver('2.1.0', rev=2), ver('3.0.0')]
    sol, _, _ = resolve(tmp_path, {'a': '^1.0'})
    assert sol == {'a': '1.2.0-r1', 'b': '2.1.0-r2'}


def test_backtracks_on_conflict(tmp_path, registry):
    # newest a (1.1) needs c ^2, but the game pins c ^1 -> a 1.0 (needs c ^1) is picked
    registry['a'] = [ver('1.0.0', deps={'c': '^1.0'}), ver('1.1.0', deps={'c': '^2.0'})]
    registry['c'] = [ver('1.5.0'), ver('2.0.0')]
    sol, _, _ = resolve(tmp_path, {'a': '^1.0', 'c': '^1.0'})
    assert sol == {'a': '1.0.0-r1', 'c': '1.5.0-r1'}


def test_unsatisfiable_explains(tmp_path, registry):
    registry['a'] = [ver('1.0.0', deps={'c': '^2.0'})]
    registry['c'] = [ver('1.5.0')]
    with pytest.raises(SystemExit, match='c: .*a 1.0.0-r1 wants \\^2.0'):
        resolve(tmp_path, {'a': '*'})


def test_sdk_range_yanked_and_failed_compat_filtered(tmp_path, registry):
    registry['a'] = [ver('1.0.0'), ver('1.1.0', sdk='>=1.3, <2.0'), ver('1.2.0', yanked=True),
                     ver('1.3.0', compat={'1.2.0': {'result': 'failed'}})]
    sol, _, r = resolve(tmp_path, {'a': '*'})
    assert sol == {'a': '1.0.0-r1'}
    assert any('not been tested with SDK 1.2.0' in w for w in r.warnings)


def test_lock_kept_even_if_yanked_unless_updating(tmp_path, registry):
    registry['a'] = [ver('1.0.0', yanked=True), ver('1.1.0')]
    lock = {'packages': [{'name': 'a', 'version': '1.0.0', 'revision': 1, 'source': 'registry'}]}
    assert resolve(tmp_path, {'a': '^1.0'}, lock=lock)[0] == {'a': '1.0.0-r1'}
    assert resolve(tmp_path, {'a': '^1.0'}, lock=lock, update=set())[0] == {'a': '1.1.0-r1'}
    assert resolve(tmp_path, {'a': '^1.0'}, lock=lock, update={'a'})[0] == {'a': '1.1.0-r1'}


def test_features_union_defaults_and_feature_deps(tmp_path, registry):
    registry['img'] = [ver('1.0.0', features={'default': ['png'], 'png': {'dependencies': {'z': '^1'}},
                                              'gif': {}})]
    registry['z'] = [ver('1.3.0')]
    sol, feats, _ = resolve(tmp_path, {'img': {'version': '^1', 'features': ['gif']}})
    assert sol == {'img': '1.0.0-r1', 'z': '1.3.0-r1'} and feats['img'] == {'png', 'gif'}
    sol, feats, _ = resolve(tmp_path, {'img': {'version': '^1', 'default-features': False}})
    assert sol == {'img': '1.0.0-r1'} and feats['img'] == set()
    with pytest.raises(SystemExit, match='no feature'):
        resolve(tmp_path, {'img': {'version': '^1', 'features': ['webp']}})


def test_provides_clash(tmp_path, registry):
    registry['zlib'] = [ver('1.3.0', provides=['zlib'])]
    registry['zlib-ng'] = [ver('2.0.0', provides=['zlib'])]
    with pytest.raises(SystemExit, match='both provide "zlib"'):
        resolve(tmp_path, {'zlib': '*', 'zlib-ng': '*'})


def write_lib(d, name='mylib', version='0.2.0', license='MIT'):
    os.makedirs(os.path.join(d, 'src'), exist_ok=True)
    m = {'name': name, 'version': version, 'revision': 1, 'license': license, 'license_files': ['LICENSE'],
         'attribution': 'me', 'sdk': '>=1.0, <2.0', 'sources': ['src/*.c']}
    json.dump(m, open(os.path.join(d, 'lib.json'), 'w'))
    open(os.path.join(d, 'LICENSE'), 'w').write('licence')
    open(os.path.join(d, 'src', 'a.c'), 'w').write('int a;')
    return m


def test_path_dependency_and_override(tmp_path, registry):
    registry['mylib'] = [ver('0.1.0')]
    write_lib(str(tmp_path / 'vendor' / 'mylib'))
    sol, _, _ = resolve(tmp_path, {'mylib': {'path': 'vendor/mylib'}})
    assert sol == {'mylib': '0.2.0-r1'}
    sol, _, _ = resolve(tmp_path, {'mylib': '^0.1'}, overrides={'mylib': 'vendor/mylib'})
    assert sol == {'mylib': '0.2.0-r1'}


# ------------------------------------------------------------------ lockfile
def test_lock_round_trip_and_satisfies(tmp_path, registry):
    registry['a'] = [ver('1.2.0', deps={'b': '^2'})]
    registry['b'] = [ver('2.1.0')]
    proj = {'sdk': '1.2.0', 'dependencies': {'a': '^1.0'}, 'manifest': {}, 'build': {}}
    lock = pinlib.resolve_project(FakeP, str(tmp_path), proj, quiet=True)
    on_disk = json.load(open(tmp_path / 'pin.lock'))
    assert on_disk == lock and [p['name'] for p in lock['packages']] == ['a', 'b']
    assert lock['packages'][0]['dependencies'] == ['b 2.1.0']
    assert lock['packages'][1]['registry'] == {'store_id': 'test-store', 'url': 'http://store.invalid'}
    assert pinlib.lock_satisfies(str(tmp_path), proj, lock)
    assert not pinlib.lock_satisfies(str(tmp_path), dict(proj, dependencies={'a': '^2.0'}), lock)
    assert not pinlib.lock_satisfies(str(tmp_path), dict(proj, dependencies={'a': '^1.0', 'c': '*'}), lock)
    with pytest.raises(SystemExit, match='--locked'):
        pinlib.resolve_project(FakeP, str(tmp_path), dict(proj, dependencies={'a': '^1.0', 'c': '*'}), locked=True)


# ------------------------------------------------------------------ archives
def make_archive(path, members):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w') as tf:
        for name, data in members:
            ti = tarfile.TarInfo(name)
            ti.size = len(data)
            tf.addfile(ti, io.BytesIO(data))
    import zstandard
    open(path, 'wb').write(zstandard.ZstdCompressor().compress(raw.getvalue()))


def test_extract_refuses_unsafe_paths(tmp_path):
    a = tmp_path / 'x.tar.zst'
    make_archive(a, [('lib.json', b'{}'), ('../evil.c', b'x')])
    with pytest.raises(SystemExit, match='unsafe path'):
        pinlib.extract(str(a), str(tmp_path / 'out'))
    make_archive(a, [('lib.json', b'{}'), ('src/a.c', b'int a;')])
    pinlib.extract(str(a), str(tmp_path / 'out'))
    assert (tmp_path / 'out' / 'src' / 'a.c').read_bytes() == b'int a;'


def test_check_lib_json():
    good = {'name': 'zlib', 'version': '1.3.1', 'revision': 1, 'license': 'Zlib', 'license_files': ['LICENSE'],
            'attribution': 'x', 'sdk': '>=1.0, <2.0', 'sources': ['src/*.c']}
    assert pinlib.check_lib_json(good) == []
    assert pinlib.check_lib_json(dict(good, sdk='<2.0'))            # needs a minimum
    assert pinlib.check_lib_json(dict(good, version='1.3'))
    assert pinlib.check_lib_json(dict(good, name='Bad Name'))
    assert pinlib.check_lib_json(dict(good, features={'default': ['nope']}))
