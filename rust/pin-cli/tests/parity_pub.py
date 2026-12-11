#!/usr/bin/env python3
"""Publisher parity using an in-memory loopback store. No real credentials. MIT."""
import argparse
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading

ROOT = Path(__file__).resolve().parents[3]


class Store(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'
    def log_message(self, *_):
        pass
    def run_request(self):
        body = self.rfile.read(int(self.headers.get('Content-Length', 0)))
        try:
            body = json.loads(body) if body else None
        except ValueError:
            body = {'bytes': body.hex()}
        self.server.requests.append((self.command, self.path, body, self.headers.get('Authorization')))
        data, status = {}, self.server.error or 200
        if self.server.error:
            data = {'error': 'fixture failure', 'code': 'fixture_code'}
        elif self.path == '/api/v1/me':
            data = {'username': 'fixture', 'role': 'publisher', 'creators': [{'id': 'test'}]}
        elif self.path == '/api/v1/publish/creators':
            data = body if self.command == 'POST' else {'creators': [{'id': 'test', 'name': 'Test'}]}
        elif self.path == '/api/v1/publish/games':
            data = body if self.command == 'POST' else {'games': [{'id': 'org.test.game', 'title': 'Test', 'latest_version': 2, 'hidden': True}]}
        elif self.path.endswith('/media?kind=icon&caption=space+%26+%C3%BC%2Ftest'):
            data = {'kind': 'icon', 'url': '/icon.png', 'warnings': ['fixture warning']}
        elif self.path.endswith('/screenshots'):
            data = {'ok': True}
        elif '/versions?channel=' in self.path:
            data = {'id': 'org.test.game', 'version': 3, 'version_name': '3.0', 'status': 'published',
                    'channel': self.path.split('channel=')[-1], 'full': {'url': '/full', 'size': 123, 'sha256': 'abc'},
                    'delta': {'from': 2, 'to': 3, 'size': 12}, 'warnings': ['fixture warning']}
        elif self.path.endswith('/promote'):
            data = {'status': 'pending_approval'}
        elif self.path == '/api/v1/publish/libs':
            data = {'name': 'test', 'version': '1.0.0', 'revision': 1, 'sdk': '>=1.0.0 <2.0.0',
                    'license': 'MIT', 'size': 123, 'sha256': 'abc', 'status': 'published'}
        elif self.path.endswith('/yank'):
            data = body
        elif self.path.endswith('/sdk'):
            data = {'sdk': '<2.0.0'}
        elif self.path.endswith('/compat'):
            data = {'ok': True}
        elif self.path.startswith('/api/v1/libs/'):
            data = {'name': 'test', 'description': 'Test library', 'license': 'MIT', 'owner': 'fixture',
                    'versions': [{'version': '1.0.0', 'revision': 1, 'sdk': '<2.0.0', 'yanked': False,
                                  'compat': {'1.0.0': {'result': 'ok'}}}]}
        elif '/update?from=' in self.path:
            data = {'from': 1, 'to': 2, 'full': '/full'}
        elif self.path.startswith('/api/v1/publish/games/'):
            if self.server.missing:
                status, data = 404, {'error': 'not found', 'code': 'not_found'}
            else:
                data = {'id': 'org.test.game', 'title': 'Test', 'creator': {'name': 'Test'}, 'latest_version': 2,
                        'versions': [{'version': 2, 'version_name': '2.0', 'status': 'published', 'size': 123,
                                      'sdk_api': 1, 'sdk_version': '1.0.0'}], 'deltas': []}
        raw = json.dumps(data).encode()
        self.send_response(status)
        self.send_header('Content-Length', str(len(raw)))
        self.end_headers()
        self.wfile.write(raw)
    do_GET = do_POST = do_DELETE = run_request


def main():
    ap = argparse.ArgumentParser(__doc__)
    ap.add_argument('--binary', type=Path, default=ROOT / 'rust/pin-cli/target/debug/pinpub.exe')
    args = ap.parse_args()
    server = ThreadingHTTPServer(('127.0.0.1', 0), Store)
    server.error, server.missing, server.requests = None, False, []
    threading.Thread(target=server.serve_forever, daemon=True).start()
    count = 0
    with tempfile.TemporaryDirectory(prefix='pinpub-parity-') as directory:
        d = Path(directory)
        manifest = d / 'manifest.json'
        manifest.write_text(json.dumps({'id': 'org.test.game', 'title': 'Test', 'creator': {'id': 'test'},
                                        'description': 'Description', 'license': 'MIT'}))
        package = d / 'org.test.game-3.tar.zst'
        package.write_bytes(b'fixture archive bytes')
        art = d / 'icon.png'
        art.write_bytes(b'fixture PNG bytes')
        env = {k: v for k, v in os.environ.items() if not k.startswith(('PINCTL_', 'PINPUB_'))}
        env.update(APPDATA=directory, XDG_CONFIG_HOME=directory, PINPUB_TOKEN='fixture-token',
                   PINPUB_SERVER=f'http://127.0.0.1:{server.server_port}', NO_PROXY='127.0.0.1', no_proxy='127.0.0.1',
                   PYTHONIOENCODING='utf-8')
        commands = [[sys.executable, str(ROOT / 'tools/pinpub/pinpub.py')], [str(args.binary.resolve())]]

        def check(argv):
            nonlocal count
            observed = []
            for cmd in commands:
                server.requests.clear()
                result = subprocess.run(cmd + argv, capture_output=True, env=env, timeout=15)
                observed.append((result.returncode, result.stdout.replace(b'\r\n', b'\n'),
                                 result.stderr.replace(b'\r\n', b'\n'), list(server.requests)))
            if observed[0] != observed[1]:
                print('FAIL:', argv, '\nPython:', observed[0], '\nRust:  ', observed[1])
                raise AssertionError('publisher parity mismatch')
            count += 1
        try:
            for argv in [['whoami'], ['creator', 'list'], ['creator', 'create', '--id', 'test', '--name', 'Test',
                                                       '--link', 'https://a', '--link', 'https://b'],
                         ['game', 'update', '--from', str(manifest)], ['status'], ['status', 'org.test.game'],
                         ['media', 'upload', 'org.test.game', 'icon', str(art), '--caption', 'space & ü/test'],
                         ['media', 'clear-screenshots', 'org.test.game'],
                         ['publish', str(package)], ['publish', str(package), '--channel', 'release'],
                         ['promote', 'org.test.game', '3'], ['lib', 'info', 'test'],
                         ['lib', 'publish', str(package)], ['lib', 'yank', 'test', '1.0.0-r1'],
                         ['lib', 'yank', 'test', '1.0.0-r1', '--undo'], ['lib', 'sdk-cap', 'test', '1.0.0-r1', '2.0.0'],
                         ['lib', 'compat', 'test', '1.0.0-r1', '--sdk', '1.0.0', '--result', 'ok'],
                         ['update-plan', 'org.test.game', '--from', '1']]:
                check(argv)
                check(['--json'] + argv)
            server.missing = True
            check(['game', 'create', '--from', str(manifest)])
            server.missing = False
            for code in [400, 401, 403, 404, 409, 500]:
                server.error = code
                check(['whoami'])
                check(['whoami', '--json'])
            server.error = None
            del env['PINPUB_TOKEN']
            check(['whoami'])
            check(['whoami', '--json'])
        finally:
            server.shutdown()
            server.server_close()
    print(f'pub parity: {count} cases passed (stdout, stderr, exit code, requests)')


if __name__ == '__main__':
    main()
