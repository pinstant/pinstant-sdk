#!/usr/bin/env python3
"""Python/Rust CLI parity against an isolated loopback console. MIT.

Never reads the user's config/token or contacts a real console. Every child
gets a temporary APPDATA/XDG_CONFIG_HOME and a fixture token. Mutating routes
are recorded in memory only. Exact stdout/stderr/exit and request semantics
are compared; screenshot compression and wall-clock durations are excluded.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = Path(__file__).resolve().parents[3]
TOKEN = 'fixture-token-not-a-secret'
HELLO = {'service': 'pinstant-remote', 'console': 'fixture-console', 'version': 1}
STATUS = {'program': {'front': {'id': 'org.example.test', 'kind': 'game'},
                     'behind': [{'id': 'dashboard', 'kind': 'shell', 'state': 'suspended'}],
                     'suspended': None}, 'input_idle_s': 42, 'temp_c': 36.5}
PERF = {'fps': 59.94, 'frame_us_max': 12345, 'temp_c': 41.25, 'arm_mhz': 1800,
        'net': {'rx': 120, 'tx': 80},
        'bg': {'on': True, 'front': {'id': 'fixture', 'busy_us_avg': 8000,
                                   'busy_us_max': 17000, 'over_15ms': 3, 'over_frame': 1, 'frames': 120}}}


class Mock(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *_):
        pass

    def handle_request(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        try:
            decoded = json.loads(body) if body else None
        except ValueError:
            decoded = {'binary': body.hex()}
        self.server.requests.append((self.command, self.path, decoded,
                                     self.headers.get('Authorization')))
        status, headers, data = 200, {}, {}
        if self.path == '/v1/hello':
            data = HELLO
        elif self.path == '/v1/status':
            data = self.server.status
        elif self.path == '/v1/perf':
            data = PERF
        elif self.path.startswith('/v1/logs'):
            data = b'fixture log\nnext line\n'
            headers = {'X-Log-Next': '24', 'X-Log-Ended': 'watchdog', 'X-Log-Uptime-Ms': '12000'}
        elif self.path.startswith('/v1/fs/list'):
            data = {'entries': [{'name': 'folder', 'dir': True, 'size': 0},
                                {'name': 'test.txt', 'dir': False, 'size': 123}], 'truncated': True}
        elif self.path.startswith('/v1/fs/file') and self.command == 'GET':
            data = b'file fixture\x00\xff\n'
        elif self.path == '/v1/tokens':
            data = {'tokens': [{'id': 'test', 'created': '2026-01-01', 'name': 'Fixture'}]}
        elif self.path == '/v1/view/code':
            data = {'ok': True, 'code': '12345678', 'expires_s': 120, 'path': '/view'}
        elif self.path == '/v1/debug/navigate':
            data = getattr(self.server, 'debug_reply', {'ok': True, 'accepted': True, 'serial': 0 if decoded.get('target', '').startswith('overlay.') else 17})
        elif self.path == '/v1/app/launch':
            data = {'deferred': self.server.deferred}
        elif self.path == '/v1/screenshot?list=1':
            data = {'planes': [{'plane': 0, 'overlay': -1, 'src': [640, 360],
                                'pos': [0, 0], 'size': [1920, 1080], 'alpha': 4095}]}
        elif self.path == '/v1/pair':
            data = {'token': TOKEN, 'id': 'fixture-pair', 'persisted': True}
        if self.server.fail_status and self.path != '/v1/hello':
            status, data = self.server.fail_status, {'error': 'fixture failure'}
        if not isinstance(data, bytes):
            data = json.dumps(data).encode()
        self.send_response(status)
        self.send_header('Content-Length', str(len(data)))
        for key, value in headers.items():
            self.send_header(key, value)
        self.end_headers()
        self.wfile.write(data)

    do_GET = do_POST = do_PUT = do_DELETE = handle_request


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pinctl.exe')
    args = ap.parse_args()
    # pinctl deliberately uses the fixed console protocol port. A separate
    # loopback IP avoids the Pi and any service bound specifically to 127.0.0.1.
    server = ThreadingHTTPServer(('127.0.0.2', 7800), Mock)
    server.requests, server.deferred, server.fail_status, server.status = [], True, None, STATUS
    threading.Thread(target=server.serve_forever, daemon=True).start()
    count = 0
    with tempfile.TemporaryDirectory(prefix='pin-cli-parity-') as td:
        env = {k: v for k, v in os.environ.items() if not k.startswith(('PINCTL_', 'PINPUB_'))}
        env.update(APPDATA=td, XDG_CONFIG_HOME=td, PINCTL_HOST='127.0.0.2', PINCTL_TOKEN=TOKEN,
                   PINCTL_LOCK_DIR=str(Path(td) / 'hwlock'), PINCTL_KVM_LOCK='0',
                   PYTHONIOENCODING='utf-8', NO_PROXY='127.0.0.2', no_proxy='127.0.0.2')
        env.pop('PIN_PY', None)
        env['PIN_REQUIRE_NATIVE'] = '1'
        env['PIN_PYTHON'] = str(Path(td) / 'no-python-here')
        python = [sys.executable, str(ROOT / 'tools/pinctl/pinctl.py')]
        rust = [str(args.binary.resolve())]

        def check(argv, **kwargs):
            nonlocal count
            observations = []
            for command in [python, rust]:
                server.requests.clear()
                result = subprocess.run(command + argv, env=env, capture_output=True, timeout=10, **kwargs)
                observations.append((result.returncode, result.stdout.replace(b'\r\n', b'\n'),
                                     result.stderr.replace(b'\r\n', b'\n'), list(server.requests)))
            if observations[0] != observations[1]:
                print('FAIL:', argv)
                print('Python:', observations[0])
                print('Rust:  ', observations[1])
                raise AssertionError('CLI parity mismatch')
            count += 1
            return observations[0]

        try:
            for argv in [[], ['invalid-command'], ['status', '--nonsense'], ['--timeout', 'nope', 'status'],
                         ['shot', '--scale', '3'], ['key', 'a', '--down', '--up'], ['mouse', 'bad'],
                         ['hello'], ['status'], ['status', '--brief'], ['perf'], ['logs'], ['logs', '--all'],
                         ['logs', '--previous'], ['ls'], ['ls', 'card:/space & ü'], ['tokens'],
                         ['view'], ['view', '--json'], ['shot', '--list'], ['release'],
                         ['pointer', 'on'], ['pointer', 'off'], ['mouse', 'move', '-12', '34'],
                         ['mouse', 'click', 'right'], ['mouse', 'wheel', '-2'], ['pad', 'a', '--down'],
                         ['pad', 'lx', '-123', '--kind', 'ps4'], ['key', 'a', '--mods', 'ctrl,shift', '--up'],
                         ['revoke', 'test'], ['rm', 'card:/test'], ['mkdir', 'card:/folder'],
                         ['launch', 'org.example.fixture'], ['reboot'], ['reboot', '--tryboot'],
                         ['get', 'sys:/system/remote.json'], ['get', 'SYS:\\SYSTEM\\stores.json']]:
                check(argv)
            check(['launch', 'org.example.fixture', '--defer'])
            server.deferred = False
            check(['launch', 'org.example.fixture', '--defer'])
            targets = ('app', 'dashboard.home', 'dashboard.games', 'dashboard.emulated',
                       'dashboard.apps', 'dashboard.store', 'dashboard.settings',
                       'dashboard.settings.storage', 'dashboard.settings.account',
                       'dashboard.settings.stores', 'dashboard.settings.network',
                       'dashboard.settings.engines', 'dashboard.settings.system',
                       'dashboard.settings.theme', 'dashboard.settings.screensaver',
                       'dashboard.details', 'overlay.home', 'overlay.game', 'overlay.apps',
                       'overlay.status', 'overlay.devices', 'overlay.settings', 'overlay.wifi',
                       'overlay.close')
            observed = check(['ui', '--list'])
            assert observed[0] == 0 and not observed[3]
            assert observed[1].decode().splitlines() == [t + (' ID' if t in ('app', 'dashboard.details') else '') for t in targets]
            for target in targets:
                argv = ['ui', target] + (['org.example.fixture'] if target in ('app', 'dashboard.details') else [])
                result = check(argv)
                expected = {'target': target}
                if target in ('app', 'dashboard.details'): expected['id'] = 'org.example.fixture'
                assert result[0] == 0 and result[3] == [('POST', '/v1/debug/navigate', expected, 'Bearer ' + TOKEN)]
            result = check(['launch', 'org.example.fixture'])
            assert result[0] == 0 and result[3] == [('POST', '/v1/debug/navigate', {'target': 'app', 'id': 'org.example.fixture'}, 'Bearer ' + TOKEN)]
            for argv in (['ui'], ['ui', 'settings'], ['ui', 'dashboard.home', 'extra'],
                         ['ui', 'dashboard.details'], ['ui', '--list', 'overlay.home'],
                         ['ui', 'app'], ['ui', 'overlay.close', 'extra']):
                result = check(argv); assert result[0] != 0 and not result[3]
            for app_id in ('', '.', '..', 'a/b', 'a\\b', 'has space', 'ü', 'a' * 65, 'line\nfeed'):
                for argv in (['launch', app_id], ['launch', app_id, '--defer'], ['ui', 'dashboard.details', app_id]):
                    result = check(argv); assert result[0] != 0 and not result[3]
            for app_id in ('a', 'A_1.-', 'a' * 64):
                result = check(['launch', app_id]); assert result[0] == 0
            for reply in (b'not JSON', b'\xff', b'', {}, None, [], {'ok': 1, 'accepted': True, 'serial': 1},
                          {'ok': True, 'accepted': False, 'serial': 1},
                          {'ok': True, 'accepted': True, 'serial': True},
                          {'ok': True, 'accepted': True, 'serial': -1},
                          {'ok': True, 'accepted': True, 'serial': '1'},
                          {'ok': True, 'accepted': True, 'serial': 1.0},
                          {'ok': True, 'accepted': True, 'serial': 2**64}):
                server.debug_reply = reply
                result = check(['launch', 'org.example.fixture']); assert result[0] != 0
                assert [r[1] for r in result[3]] == ['/v1/debug/navigate']
            del server.debug_reply
            for code in (400, 401, 403, 404, 405, 409, 501, 503):
                server.fail_status = code
                for argv in (['launch', 'org.example.fixture'], ['ui', 'overlay.close']):
                    result = check(argv); assert result[0] != 0
                    assert [r[1] for r in result[3]] == ['/v1/debug/navigate']
                    if code in (404, 405, 501): assert b'unsupported' in result[2]
            server.fail_status = None
            # Explicit fallback executes the same reference commands with isolated fixtures.
            env.pop('PIN_REQUIRE_NATIVE'); env['PIN_PYTHON'] = sys.executable
            env['PIN_PY'] = '1'; env['PINSTANT_SDK'] = str(ROOT)
            for argv in (['ui', '--list'], ['ui', 'dashboard.home'], ['launch', 'org.example.fixture']): check(argv)
            env.pop('PIN_PY'); env.pop('PINSTANT_SDK')
            env['PIN_REQUIRE_NATIVE'] = '1'; env['PIN_PYTHON'] = str(Path(td) / 'no-python-here')
            for code in [400, 401, 403, 404, 500]:
                server.fail_status = code
                check(['status'])
            server.fail_status = None
            check(['get', 'card:/fixture', '-'])
            # Guard must stop mutations while active, or when activity cannot
            # be established; exactly 120 seconds is allowed.
            for status in [STATUS, {}, {'program': {'front': None}},
                           {'program': {'front': None}, 'input_idle_s': 0},
                           {'program': {'front': None}, 'input_idle_s': 119.9},
                           {'program': {'front': None}, 'input_idle_s': -1},
                           {'program': {'front': None}, 'input_idle_s': True},
                           {'program': {'front': {'kind': 'unknown'}}, 'input_idle_s': 1000}]:
                server.status = status
                check(['reboot'])
                assert not any(method != 'GET' for method, *_ in server.requests)
                check(['deploy-os', str(Path(td) / 'does-not-exist.img'), '--no-reboot'])
                assert not any(method != 'GET' for method, *_ in server.requests)
            for idle in [120, None]:
                server.status = {'program': {'front': {'id': 'dashboard', 'kind': 'shell'}}, 'input_idle_s': idle}
                check(['reboot'])
                assert any(method == 'POST' and path == '/v1/reboot' for method, path, *_ in server.requests)
            server.status = STATUS
            env['PINCTL_ALLOW_ACTIVE_USE'] = '1'
            check(['reboot'])
            assert any(method == 'POST' and path == '/v1/reboot' for method, path, *_ in server.requests)
        finally:
            server.shutdown()
            server.server_close()
    print(f'ctl parity: {count} cases passed (stdout, stderr, exit code, requests)')


if __name__ == '__main__':
    main()
