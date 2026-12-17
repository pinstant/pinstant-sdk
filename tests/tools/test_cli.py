# SPDX-License-Identifier: MIT
"""Tests for the SDK's Python tools that need no compiler: pin, pinpkg, pinpub, pinctl, mkbootdrive.

    python -m pytest tests/tools        (needs: pytest, zstandard, pillow)
"""
import hashlib
import importlib.util
import io
import json
import os
import subprocess
import sys
import tarfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import pytest

SDK = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
T = os.path.join(SDK, 'tools')
PIN = os.path.join(T, 'pin.py')
PINPKG = os.path.join(T, 'pinpkg', 'pinpkg.py')
PINPUB = os.path.join(T, 'pinpub', 'pinpub.py')
PINCTL = os.path.join(T, 'pinctl', 'pinctl.py')
MKBOOT = os.path.join(T, 'mkbootdrive', 'mkbootdrive.py')


@pytest.fixture(autouse=True)
def cfg_home(tmp_path, monkeypatch):
    """Keep every tool's config (pinpub token, pinctl pairing, pin stores) inside tmp_path."""
    for k in ('APPDATA', 'XDG_CONFIG_HOME', 'HOME'):
        monkeypatch.setenv(k, str(tmp_path / 'cfg'))
    for k in ('PINPUB_TOKEN', 'PINPUB_SERVER', 'PINCTL_HOST', 'PINCTL_TOKEN'):
        monkeypatch.delenv(k, raising=False)


def run(script, *args, cwd=None, env=None):
    return subprocess.run([sys.executable, script, *args], capture_output=True, text=True, cwd=cwd,
                          env={**os.environ, **(env or {})}, timeout=120)


def load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


# ------------------------------------------------------------------ --help smoke tests
@pytest.mark.parametrize('script,args', [
    (PIN, []), (PIN, ['new']), (PIN, ['build']), (PIN, ['package']), (PIN, ['publish']), (PIN, ['stores']),
    (PIN, ['check']), (PIN, ['run']), (PIN, ['art']),
    (PINPKG, []),
    (PINPUB, []), (PINPUB, ['publish']), (PINPUB, ['media', 'upload']), (PINPUB, ['game', 'create']),
    (PINCTL, []), (PINCTL, ['pair']), (PINCTL, ['deploy-os']), (PINCTL, ['deploy-shell']), (PINCTL, ['ls']),
    (MKBOOT, []), (MKBOOT, ['stage']), (MKBOOT, ['os-package']),
])
def test_help(script, args):
    r = run(script, *args, '--help')
    assert r.returncode == 0, r.stderr
    assert 'usage' in r.stdout.lower()


# ------------------------------------------------------------------ pin + pinpkg
def test_pin_engine_game_package(tmp_path):
    """pin new -> art -> package for an engine-run game (no compiler needed), then pinpkg --check."""
    d = tmp_path / 'eg'
    r = run(PIN, 'new', 'org.ci.enginegame', str(d), '--kind', 'engine-game', '--format', 'nes', '--ext', '.nes',
            '--tags', 'homebrew,ci')
    assert r.returncode == 0, r.stderr
    proj = json.loads((d / 'pin.json').read_text())
    assert proj['manifest']['requires'] == {'format': 'nes'} and proj['manifest']['tags'] == ['homebrew', 'ci']
    r = run(PIN, 'art', cwd=d)
    assert r.returncode == 0, r.stderr
    r = run(PIN, 'package', cwd=d)
    assert r.returncode == 0, r.stdout + r.stderr
    pkg = d / 'dist' / 'org.ci.enginegame-1.tar.zst'
    assert pkg.is_file()
    assert run(PINPKG, '--check', str(d / 'build' / 'pkg')).returncode == 0
    # the package: manifest first, every listed file present with the right sha256, no ELF fields
    import zstandard
    raw = zstandard.ZstdDecompressor().stream_reader(open(pkg, 'rb')).read()
    with tarfile.open(fileobj=io.BytesIO(raw)) as tf:
        names = tf.getnames()
        m = json.load(tf.extractfile('manifest.json'))
        for f in m['files']:
            assert hashlib.sha256(tf.extractfile(f['path']).read()).hexdigest() == f['sha256']
    assert names[0] == 'manifest.json'
    assert 'entry' not in m and 'sdk_api' not in m and m['content']


def test_pin_new_native_and_engine_validate(tmp_path):
    """Fresh native-game and engine projects give a manifest pinpkg accepts (with the fields pin build adds)."""
    sys.path.insert(0, os.path.join(T, 'pinpkg'))
    import pinpkg
    for kind, extra in (('game', []), ('engine', ['--format', 'ci-fmt', '--ext', '.ci', '--system-name', 'CI'])):
        d = tmp_path / kind
        r = run(PIN, 'new', f'org.ci.{kind}', str(d), '--kind', kind, *extra)
        assert r.returncode == 0, r.stderr
        proj = json.loads((d / 'pin.json').read_text())
        assert 'manifest' in proj and 'build' in proj
        m = dict(proj['manifest'], entry='game.elf', sdk_api=1, abi={'major': 1, 'minor': 0}, sdk_version='1.0.0')
        m.setdefault('media', {})
        assert run(PIN, 'art', cwd=d).returncode == 0
        errs = pinpkg.validate_manifest(m, None)
        assert not errs, errs


def test_pin_new_graphics(tmp_path):
    """--graphics picks the API of the 3d template: opengl (pgl) is the default, GLES and Vulkan are C and C++
    only, and the 2d template has no graphics API. A refused "pin new" writes nothing."""
    def tree(d):
        return {str(p.relative_to(d)): p.read_bytes() for p in sorted(d.rglob('*')) if p.is_file()}
    h = run(PIN, 'new', '--help').stdout
    assert '--graphics {opengl,gles,vulkan}' in h and 'PREVIEW' not in h and 'NOT READY' not in h
    for lang in ('c', 'cpp', 'rust'):
        made = {}
        for name, extra in (('default', []), ('opengl', ['--graphics', 'opengl'])):
            d = tmp_path / lang / name / 'game'         # same folder name: the same relative SDK path (rust)
            r = run(PIN, 'new', 'org.ci.gfx', str(d), '--template', '3d', '--lang', lang, *extra)
            assert r.returncode == 0, r.stderr
            made[name] = tree(d)
        assert made['default'] == made['opengl'] and made['default']
        d = tmp_path / lang / 'default' / 'game'
        assert json.loads((d / 'pin.json').read_text())['build']['libs'] == ['pgl']
        src = (d / 'src' / {'c': 'main.c', 'cpp': 'main.cpp', 'rust': 'lib.rs'}[lang]).read_text()
        assert '3D template, OpenGL (pgl)' in src.splitlines()[0]
        for name, extra, msg in (
                ('vulkan2d', ['--graphics', 'vulkan'], '--graphics only applies to --template 3d'),
                ('opengl2d', ['--graphics', 'opengl'], '--graphics only applies to --template 3d'),
                ('explicit2d', ['--template', '2d', '--graphics', 'opengl'], '--graphics only applies to --template 3d')):
            d = tmp_path / lang / name
            r = run(PIN, 'new', 'org.ci.gfx', str(d), '--lang', lang, *extra)
            assert r.returncode == 1 and msg in r.stderr and r.stdout == '', (extra, r.stdout, r.stderr)
            assert not d.exists(), extra
    r = run(PIN, 'new', 'org.ci.gfx', str(tmp_path / 'bad'), '--template', '3d', '--graphics', 'direct3d')
    assert r.returncode == 2 and 'invalid choice' in r.stderr and not (tmp_path / 'bad').exists()
    d = tmp_path / 'plain2d'                            # 2d is unchanged: no SDK graphics library
    assert run(PIN, 'new', 'org.ci.gfx', str(d)).returncode == 0
    assert json.loads((d / 'pin.json').read_text())['build']['libs'] == []
    r = run(PIN, 'new', 'org.ci.gfx', str(tmp_path / 'vr'), '--template', '3d', '--graphics', 'vulkan', '--lang', 'rust')
    assert r.returncode == 1 and 'no Rust starter yet' in r.stderr and not (tmp_path / 'vr').exists()


def test_preview_mechanism_and_vulkan(tmp_path):
    """Vulkan is not a preview (it left preview in rc16), and the preview mechanism still works for
    whatever comes next. Without a compiler: "pin new --graphics vulkan" makes a C or C++ project
    that is not marked and that "pin publish" does not refuse as a preview; a project that declares
    a preview feature in pin.json is refused before anything is built or sent; "pinpub publish"
    refuses a package whose manifest carries a preview marker, but not the old "vulkan" marker."""
    for lang in ('c', 'cpp'):
        d = tmp_path / lang
        r = run(PIN, 'new', 'org.ci.vk', str(d), '--template', '3d', '--graphics', 'vulkan', '--lang', lang)
        assert r.returncode == 0 and 'PREVIEW' not in r.stdout and 'Vulkan GPU interface' in r.stdout, r.stderr
        proj = json.loads((d / 'pin.json').read_text())
        assert proj['build']['libs'] == ['pinvulkan'] and 'preview' not in proj['manifest']
        src = (d / 'src' / ('main.cpp' if lang == 'cpp' else 'main.c')).read_text()
        assert '3D template, Vulkan)' in src.splitlines()[0] and 'preview' not in src.lower()
        assert 'pin_vk_create_surface' in src
    sys.path.insert(0, os.path.join(SDK, 'tools'))
    import pin
    assert pin.PREVIEW_LIBS == {} and 'vulkan' in pin.PREVIEW_GRADUATED
    assert pin.preview_features({'build': {'libs': ['pinvulkan', 'pgl']}, 'manifest': {}}) == []
    assert pin.preview_features({'build': {'libs': []}, 'manifest': {'preview': ['vulkan', 'x', 'x']}}) == ['x']
    pin.PREVIEW_LIBS['pinexample'] = ('example', 'Example is a PREVIEW')      # a library becoming a preview
    try:
        assert pin.preview_features({'build': {'libs': ['pinexample']}, 'manifest': {'preview': ['vulkan']}}) == ['example']
    finally:
        del pin.PREVIEW_LIBS['pinexample']
    d = tmp_path / 'declared'                           # a project that declares a preview feature
    assert run(PIN, 'new', 'org.ci.pre', str(d)).returncode == 0
    proj = json.loads((d / 'pin.json').read_text())
    proj['manifest']['preview'] = ['example']
    (d / 'pin.json').write_text(json.dumps(proj, indent=2))
    r = run(PIN, 'publish', str(d))
    assert r.returncode == 1 and 'preview feature (example)' in r.stderr and 'cannot be published' in r.stderr, r.stderr
    assert not (d / 'build').exists()
    zstandard = pytest.importorskip('zstandard')
    for n, (marker, refused) in enumerate(((['example'], 'example'), (['vulkan', 'example'], 'example'), ('example', 'example'),
                                           (['vulkan'], None), (None, None)), 1):
        m = {'id': 'org.ci.vk', 'title': 'x', 'version': n}
        if marker:
            m['preview'] = marker
        raw, buf = json.dumps(m).encode(), io.BytesIO()
        with tarfile.open(fileobj=buf, mode='w') as tf:
            info = tarfile.TarInfo('manifest.json')
            info.size = len(raw)
            tf.addfile(info, io.BytesIO(raw))
        pkg = tmp_path / f'org.ci.vk-{n}.tar.zst'
        pkg.write_bytes(zstandard.ZstdCompressor().compress(buf.getvalue()))
        r = run(PINPUB, '--server', 'http://127.0.0.1:9', 'publish', str(pkg), env={'PINPUB_TOKEN': 'pst_x'})
        if refused:
            assert r.returncode == 3 and f'preview feature ({refused})' in r.stderr, r.stderr
        else:       # an unmarked package, or one with the old Vulkan marker, gets as far as the (unreachable) server
            assert r.returncode != 3 and 'preview feature' not in r.stderr, r.stderr


def test_pinpkg_rejects_bad_manifest(tmp_path):
    (tmp_path / 'manifest.json').write_text(json.dumps({'id': 'Bad Id', 'title': '', 'version': 0}))
    r = run(PINPKG, '--check', str(tmp_path))
    assert r.returncode == 1 and '"id"' in r.stderr and '"version"' in r.stderr


def _png(path, w, h):
    import struct
    import zlib
    def chunk(t, d):
        return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    raw = b''.join(b'\0' + b'\x40\x20\x60' * w for _ in range(h))
    with open(path, 'wb') as f:
        f.write(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0))
                + chunk(b'IDAT', zlib.compress(raw)) + chunk(b'IEND', b''))


def test_pinpkg_hero_16x9_and_legacy_note(tmp_path, capsys):
    """The hero is 1920x1080; the old 1920x620 still passes with one note; other sizes fail."""
    pk = load('pinpkg_hero', PINPKG)
    for (w, h), errs, note in (((1920, 1080), 0, False), ((1920, 620), 0, True), ((1920, 700), 1, False)):
        p = tmp_path / f'hero{w}x{h}.png'
        _png(p, w, h)
        e = pk.check_art(str(p), 'hero')
        assert len(e) == errs, e
        assert not errs or 'must be exactly 1920x1080' in e[0]
        pk.check_art(str(p), 'hero')                                   # noted once per file
        err = capsys.readouterr().err
        assert err.count('media.hero is 1920x620, the old hero size') == (1 if note else 0), err
    _png(tmp_path / 'card.png', 1920, 620)
    assert pk.check_art(str(tmp_path / 'card.png'), 'card')           # only the hero has the legacy size


def test_pin_check_golden_elf():
    for e in sorted(os.listdir(os.path.join(SDK, 'tests', 'golden'))):
        if e.endswith('.elf'):
            r = run(PIN, 'check', os.path.join(SDK, 'tests', 'golden', e))
            assert r.returncode == 0, r.stdout + r.stderr


# ------------------------------------------------------------------ pinpub (no server)
def test_pinpub_exit_codes_and_json():
    r = run(PINPUB, '--json', 'whoami')                         # no token
    assert r.returncode == 2 and json.loads(r.stdout)['ok'] is False
    r = run(PINPUB, '--json', 'whoami', env={'PINPUB_TOKEN': 'pst_x', 'PINPUB_SERVER': 'http://127.0.0.1:9'})
    assert r.returncode == 4 and 'cannot reach' in json.loads(r.stdout)['error']
    r = run(PINPUB, 'publish', '/nonexistent.tar.zst', env={'PINPUB_TOKEN': 'pst_x'})
    assert r.returncode == 1


def test_pinpub_public_dev_channel_by_default(tmp_path):
    """The public store is the default and games go to its dev channel; release only with --channel release."""
    pp = load('pinpub_t', PINPUB)
    cfg = pp.load_config()
    assert cfg['server'] == pp.PUBLIC_SERVER and cfg['token'] is None
    # a saved server is used as configured; the older one-token format keeps its token for that server
    other = 'http://store.example.invalid:8095'
    pp.save_config({'server': other, 'token': 'pst_old'})
    cfg = pp.load_config()
    assert cfg['server'] == other and cfg['token'] == 'pst_old' and cfg['tokens'] == {other: 'pst_old'}
    assert pp.server_url('nas') == 'nas' and pp.server_url('public') == pp.PUBLIC_SERVER     # no "nas" name
    pp.save_config({'server': pp.PUBLIC_SERVER, 'tokens': {}})
    r = run(PINPUB, '--json', 'publish', '/nonexistent.tar.zst')
    assert 'pinpub: store: ' + pp.PUBLIC_SERVER + ', channel: dev' in r.stderr
    r = run(PINPUB, '--json', 'publish', '/nonexistent.tar.zst', '--channel', 'release')
    assert 'channel: RELEASE' in r.stderr
    r = run(PINPUB, '--json', 'status')                         # read-only: no store line
    assert 'pinpub: store:' not in r.stderr
    assert run(PINPUB, 'promote', '--help').returncode == 0


def test_pin_stores_default_is_public():
    pin = load('pin_t', PIN)
    cfg = pin.load_stores()
    assert cfg['default'] == 'pinstant' and cfg['stores']['pinstant']['url'] == pin.DEFAULT_STORE_URL
    assert pin.DEFAULT_STORE_URL == 'https://pinstant.ezmuze.co.uk'
    assert pin.resolve_store(None)[1] == pin.DEFAULT_STORE_URL
    assert pin.resolve_store('public')[1] == pin.DEFAULT_STORE_URL
    with pytest.raises(SystemExit):                              # there is no "nas" name
        pin.resolve_store('nas')
    # a "pinstant" entry at another address is used as configured
    other = {'url': 'http://store.example.invalid:8095', 'token': 'old'}
    cfg['stores']['pinstant'] = dict(other)
    pin.save_stores(cfg)
    assert pin.load_stores()['stores']['pinstant'] == other
    cfg['stores']['pinstant'] = {'url': pin.DEFAULT_STORE_URL}
    pin.save_stores(cfg)
    r = run(PIN, 'publish', '--help')
    assert '--channel' in r.stdout


def test_pinctl_lock_dir_order(tmp_path, monkeypatch):
    """PINCTL_LOCK_DIR, then lock_dir in the user's config file, then a per-user local folder."""
    for k in ('LOCALAPPDATA', 'XDG_STATE_HOME'):
        monkeypatch.setenv(k, str(tmp_path / 'state'))
    monkeypatch.delenv('PINCTL_LOCK_DIR', raising=False)
    pc = load('pinctl_lock_a', PINCTL)
    assert pc.LOCK_DIR == os.path.join(str(tmp_path / 'state'), 'pinctl', 'hwlock')      # nothing configured
    os.makedirs(os.path.dirname(pc.pinctl_config_path()), exist_ok=True)
    shared = str(tmp_path / 'share' / 'hwlock')
    with open(pc.pinctl_config_path(), 'w', encoding='utf-8') as f:
        json.dump({'lock_dir': shared}, f)
    pc = load('pinctl_lock_b', PINCTL)
    assert pc.LOCK_DIR == shared                                                        # the config file
    assert pc.lock_try('A') is None and pc.lock_read()[0] == 'A'                       # parent made on demand
    pc2 = load('pinctl_lock_c', PINCTL)
    assert pc2.lock_try('B')[0] == 'A'                                                  # another session contends
    monkeypatch.setenv('PINCTL_LOCK_DIR', str(tmp_path / 'env' / 'hwlock'))
    pc3 = load('pinctl_lock_d', PINCTL)
    assert pc3.LOCK_DIR == str(tmp_path / 'env' / 'hwlock') and pc3.lock_try('B') is None   # the environment wins


# ------------------------------------------------------------------ pinctl against a fake console
class FakeConsole(BaseHTTPRequestHandler):
    log = []

    def _send(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        FakeConsole.log.append(('GET', self.path, self.headers.get('Authorization')))
        if self.path == '/v1/hello':
            return self._send(200, {'name': 'pinstant', 'version': 'ci'})
        if self.headers.get('Authorization') != 'Bearer tok-1':
            return self._send(401, {'error': 'not paired'})
        if self.path == '/v1/status':
            return self._send(200, {'uptime_s': 5, 'shell': 'org.pinstant.dashboard'})
        if self.path.startswith('/v1/fs/list'):
            return self._send(200, {'entries': [{'name': 'system', 'dir': True, 'size': 0},
                                                {'name': 'config.txt', 'dir': False, 'size': 42}]})
        self._send(404, {'error': 'no such endpoint'})

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = json.loads(self.rfile.read(n) or b'{}')
        FakeConsole.log.append(('POST', self.path, body))
        if self.path == '/v1/pair/start':
            return self._send(200, {'ok': True})
        if self.path == '/v1/pair':
            if body.get('code') != '123456':
                return self._send(403, {'error': 'wrong code'})
            return self._send(200, {'token': 'tok-1', 'id': 7, 'persisted': True})
        self._send(404, {'error': 'no'})

    def log_message(self, *a):
        pass


def test_pinctl_pair_status_ls(capsys, monkeypatch):
    srv = ThreadingHTTPServer(('127.0.0.1', 0), FakeConsole)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        pc = load('pinctl_under_test', PINCTL)
        monkeypatch.setattr(pc, 'PORT', srv.server_address[1])
        assert pc.main(['--host', '127.0.0.1', 'hello']) in (0, None)
        assert '"pinstant"' in capsys.readouterr().out
        with pytest.raises(SystemExit) as e:
            pc.main(['--host', '127.0.0.1', 'pair', '--code', '000000'])
        assert 'HTTP 403' in str(e.value)
        assert pc.main(['--host', '127.0.0.1', 'pair', '--code', '123456']) in (0, None)
        assert 'paired with 127.0.0.1 as id 7' in capsys.readouterr().out
        assert json.load(open(pc.cfg_path()))['hosts']['127.0.0.1']['token'] == 'tok-1'
        assert pc.main(['--host', '127.0.0.1', 'status']) in (0, None)      # uses the saved token
        assert 'org.pinstant.dashboard' in capsys.readouterr().out
        assert pc.main(['--host', '127.0.0.1', 'ls', '/']) in (0, None)
        out = capsys.readouterr().out
        assert 'system/' in out and 'config.txt' in out
    finally:
        srv.shutdown()


class FakeOverlayConsole(BaseHTTPRequestHandler):
    """Opens the overlay on navigate; its plane shows only a few list calls later
    (the kernel's first overlay frame comes at the program's next pause point)."""
    log = []
    open_at = None     # list calls left before the plane shows; None = closed

    def _send(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def do_GET(self):
        cls = FakeOverlayConsole
        cls.log.append(('GET', self.path))
        if self.path == '/v1/screenshot?list=1':
            planes = [{'plane': 0, 'overlay': -1, 'src': [1920, 1080], 'pos': [0, 0], 'size': [1920, 1080], 'alpha': 4095}]
            if cls.open_at is not None:
                if cls.open_at > 0:
                    cls.open_at -= 1
                else:
                    planes.append({'plane': 1, 'overlay': 3, 'src': [560, 1080], 'pos': [1360, 0],
                                   'size': [560, 1080], 'alpha': 4095})
            return self._send(200, {'ok': True, 'planes': planes})
        self._send(404, {'error': 'no'})

    def do_POST(self):
        cls = FakeOverlayConsole
        n = int(self.headers.get('Content-Length') or 0)
        body = json.loads(self.rfile.read(n) or b'{}')
        cls.log.append(('POST', self.path, body))
        if self.path == '/v1/debug/navigate':
            cls.open_at = None if body['target'] == 'overlay.close' else 3
            return self._send(200, {'ok': True, 'accepted': True, 'serial': 0})
        if self.path == '/v1/input/key':
            return self._send(200, {'ok': True})
        self._send(404, {'error': 'no'})

    def log_message(self, *a):
        pass


def test_pinctl_ui_overlay_waits_for_the_panel(capsys, monkeypatch):
    """Keys sent right after `ui overlay.game` were dropped: pinctl returns only once
    the overlay's plane is up (its first frame ran), so the next key reaches it."""
    srv = ThreadingHTTPServer(('127.0.0.1', 0), FakeOverlayConsole)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        pc = load('pinctl_overlay', PINCTL)
        monkeypatch.setattr(pc, 'PORT', srv.server_address[1])
        monkeypatch.setenv('PINCTL_TOKEN', 'tok-1')
        FakeOverlayConsole.log = []
        assert pc.main(['--host', '127.0.0.1', 'ui', 'overlay.game']) in (0, None)
        assert pc.main(['--host', '127.0.0.1', 'key', 'down']) in (0, None)
        out = capsys.readouterr().out
        assert 'accepted: overlay.game' in out and 'not seen' not in out
        lists = [e for e in FakeOverlayConsole.log if e[:2] == ('GET', '/v1/screenshot?list=1')]
        assert len(lists) == 4                                   # three without the plane, then with it
        assert FakeOverlayConsole.log[-1][:2] == ('POST', '/v1/input/key')   # the key only after the plane
        FakeOverlayConsole.log = []
        assert pc.main(['--host', '127.0.0.1', 'ui', 'overlay.close']) in (0, None)
        assert len([e for e in FakeOverlayConsole.log if e[0] == 'GET']) == 1   # gone at the first look
    finally:
        srv.shutdown()


def test_pinctl_unpaired_is_a_clean_error(monkeypatch):
    pc = load('pinctl_unpaired', PINCTL)
    with pytest.raises(SystemExit) as e:
        pc.main(['--host', '127.0.0.1', 'status'])
    assert 'not paired' in str(e.value)


def test_minidash_tab_manifest():
    """docs/minidash-tabs.md: "minidash_tab" is checked like "tab", microapps only; "hide_from_apps" needs one of them."""
    sys.path.insert(0, os.path.join(T, 'pinpkg'))
    import pinpkg
    base = {'id': 'org.ci.micro', 'type': 'app', 'presentation': 'micro', 'title': 'Micro', 'version': 1,
            'version_name': '1.0', 'entry': 'game.elf', 'sdk_api': 1, 'abi': {'major': 1, 'minor': 0},
            'sdk_version': '1.0.0', 'category': 'Media', 'media': {}}
    def errs(**kw):
        return [e for e in pinpkg.validate_manifest(dict(base, **kw), None) if 'tab' in e or 'hide_from_apps' in e]
    assert errs() == []
    assert errs(minidash_tab={'id': 'media', 'title': 'Media', 'icon': 'play', 'compact': True}, hide_from_apps=True) == []
    assert errs(minidash_tab={'id': 'Bad Id', 'compact': True})
    assert errs(minidash_tab={'id': 'media', 'icon': 'rocket', 'compact': True})
    assert errs(minidash_tab={'id': 'media', 'compact': 'yes'})
    assert errs(minidash_tab={'id': 'media'})                       # no compact layout: no tab
    assert errs(minidash_tab={'id': 'media', 'compact': False})
    assert errs(minidash_tab={'id': 'media', 'size': 3, 'compact': True})
    assert errs(minidash_tab='media')
    assert errs(hide_from_apps=True)
    assert errs(presentation='modal', minidash_tab={'id': 'media', 'compact': True})
    glass = lambda **kw: [e for e in pinpkg.validate_manifest(dict(base, **kw), None) if 'window_glass' in e]
    assert glass(window_glass=False) == [] and glass(window_glass=True) == []
    assert glass(window_glass='off') and glass(presentation=None, window_glass=False)

# ------------------------------------------------------------------ pinctl deploy-os confirm
class _FakeConfirm:
    def __init__(self, outcomes):
        self.outcomes, self.calls = list(outcomes), 0

    def json(self, method, path, body=None, **kw):
        assert (method, path) == ('POST', '/v1/os/confirm')
        self.calls += 1
        o = self.outcomes.pop(0) if self.outcomes else self.outcomes_last
        if isinstance(o, BaseException):
            raise o
        return o


def test_pinctl_confirm_tryboot():
    m = load('pinctl_confirm', PINCTL)
    ok = _FakeConfirm([{'confirmed': True}])
    assert m.confirm_tryboot(ok, pause=0).startswith('confirmed: os/next')
    # only a 404 (no endpoint) is an older kernel
    old = _FakeConfirm([SystemExit('pinctl: POST /v1/os/confirm: HTTP 404 not found')])
    assert 'older kernel' in m.confirm_tryboot(old, pause=0)
    # a transient failure is retried, then confirmed
    flaky = _FakeConfirm([ConnectionResetError('reset'), {'confirmed': True}])
    assert m.confirm_tryboot(flaky, pause=0).startswith('confirmed') and flaky.calls == 2
    # failures that never clear are an error, not "older kernel"
    bad = _FakeConfirm([SystemExit('pinctl: POST /v1/os/confirm: HTTP 503 busy')] * 3)
    with pytest.raises(SystemExit) as e:
        m.confirm_tryboot(bad, tries=3, pause=0)
    assert 'confirm failed' in str(e.value) and 'HTTP 503' in str(e.value) and bad.calls == 3
    down = _FakeConfirm([TimeoutError('timed out')] * 2)
    with pytest.raises(SystemExit):
        m.confirm_tryboot(down, tries=2, pause=0)
    # a reply that says nothing is pending is not an error
    assert 'no tryboot pending' in m.confirm_tryboot(_FakeConfirm([{'confirmed': False}]), pause=0)
