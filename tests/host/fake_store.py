"""A tiny second marketplace for the multi-store host tests (PLATFORM_PLAN.md
7a): GET /api/v1/store, /categories, /games, /games/<id>, /games/<id>/update,
/files/<name>, device sign-in (approves at once), /me/library, /me/saves.
Every request is logged (method, path, X-Pinstant-ABI, Authorization).

    fs = FakeStore(packages={'org.fake.hello': [(1, path_v1), (2, path_v2)]})
    fs.start(); ... fs.url ... fs.log ... fs.stop()

SPDX-License-Identifier: MIT
"""
import hashlib, json, os, threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlparse, parse_qs

STORE_ID = 'f00dfeed-0000-4000-8000-000000000001'
TOKEN = 'fake-store-token-1'


class FakeStore:
    def __init__(self, packages, extra_games=()):
        self.packages = {gid: sorted(vs) for gid, vs in packages.items()}   # id -> [(version, path)]
        self.extra = list(extra_games)                                       # summaries without packages
        self.log = []
        self.latest = {gid: vs[-1][0] for gid, vs in self.packages.items()}
        self.srv = None

    # -- data
    def _pkg(self, gid, v):
        for ver, p in self.packages[gid]:
            if ver == v:
                data = open(p, 'rb').read()
                return {'version': v, 'url': f'/files/{gid}-{v}.tar.zst', 'size': len(data),
                        'sha256': hashlib.sha256(data).hexdigest()}

    def summary(self, gid):
        return {'id': gid, 'title': 'Fake ' + gid.split('.')[-1], 'latest_version': self.latest[gid],
                'version_name': f'f.{self.latest[gid]}', 'category': 'Fake', 'type': 'game',
                'creator': {'id': 'fake-maker', 'name': 'Fake Maker'}, 'size': self._pkg(gid, self.latest[gid])['size'],
                'compatible': True, 'needs_console_update': False}

    def games(self):
        return [self.summary(g) for g in self.packages] + self.extra

    # -- server
    def start(self):
        fs = self

        class H(BaseHTTPRequestHandler):
            def log_message(self, *a):
                pass

            def _send(self, code, obj=None, raw=None, ctype='application/json'):
                body = raw if raw is not None else json.dumps(obj).encode()
                self.send_response(code)
                self.send_header('Content-Type', ctype)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def _log(self):
                fs.log.append({'method': self.command, 'path': self.path,
                               'abi': self.headers.get('X-Pinstant-ABI'),
                               'auth': self.headers.get('Authorization')})

            def do_POST(self):
                self._log()
                n = int(self.headers.get('Content-Length') or 0)
                if n:
                    fs.log[-1]['body'] = self.rfile.read(n).decode('utf-8', 'replace')
                p = urlparse(self.path).path
                if p == '/api/v1/auth/device':
                    return self._send(200, {'device_code': 'fake-dev', 'user_code': 'FAKE-0001',
                                            'verification_url': fs.url + '/link', 'interval': 1, 'expires_in': 300})
                if p == '/api/v1/auth/token':
                    return self._send(200, {'access_token': TOKEN, 'user': {'username': 'fakeuser', 'display': 'Fake User'}})
                if p == '/api/v1/auth/logout':
                    return self._send(200, {})
                if p.startswith('/api/v1/me/library/'):
                    return self._send(200 if self.headers.get('Authorization') == 'Bearer ' + TOKEN else 401, {})
                self._send(404, {'error': 'not found'})

            def do_GET(self):
                self._log()
                u = urlparse(self.path)
                p, q = u.path, parse_qs(u.query)
                if p == '/api/v1/store':
                    return self._send(200, {'store_id': STORE_ID, 'name': 'Fake Store', 'description': 'host test store',
                                            'url': fs.url, 'api_version': 1, 'operator': {'name': 'Tests'},
                                            'terms_url': fs.url + '/terms', 'features': ['accounts', 'saves']})
                if p == '/api/v1/categories':
                    return self._send(200, {'categories': [{'name': 'Fake'}]})
                if p == '/api/v1/games':
                    qq = (q.get('q') or [''])[0].lower()
                    gs = [g for g in fs.games() if qq in g['id'] or qq in g['title'].lower()]
                    if (q.get('sort') or [''])[0] == 'updated':   # newest first: the fake's last-listed games
                        gs = gs[::-1]
                    return self._send(200, {'games': gs, 'page': 1, 'per_page': 100, 'total': len(gs), 'pages': 1})
                if p.startswith('/api/v1/games/'):
                    rest = p[len('/api/v1/games/'):].split('/')
                    gid = rest[0]
                    if gid not in fs.packages:
                        return self._send(404, {'error': 'no such game'})
                    if len(rest) == 1:
                        d = dict(fs.summary(gid), description='A game on the fake store.', links=[], screenshots=[],
                                 full=fs._pkg(gid, fs.latest[gid]))
                        return self._send(200, d)
                    if rest[1] == 'update':
                        return self._send(200, {'id': gid, 'from': int((q.get('from') or ['0'])[0]), 'latest': fs.latest[gid],
                                                'full': fs._pkg(gid, fs.latest[gid]), 'deltas': [], 'deltas_size': 0,
                                                'compatible': True, 'needs_console_update': False})
                if p.startswith('/files/'):
                    name = p[len('/files/'):]
                    for gid, vs in fs.packages.items():
                        for v, path in vs:
                            if name == f'{gid}-{v}.tar.zst':
                                return self._send(200, raw=open(path, 'rb').read(), ctype='application/zstd')
                if p == '/api/v1/me/library':
                    if self.headers.get('Authorization') != 'Bearer ' + TOKEN:
                        return self._send(401, {'error': 'auth'})
                    return self._send(200, {'games': [fs.summary(g) for g in fs.packages]})
                if p.startswith('/api/v1/me/saves/'):
                    if self.headers.get('Authorization') != 'Bearer ' + TOKEN:
                        return self._send(401, {'error': 'auth'})
                    return self._send(200, [])
                self._send(404, {'error': 'not found'})

        self.srv = ThreadingHTTPServer(('127.0.0.1', 0), H)
        self.url = f'http://127.0.0.1:{self.srv.server_address[1]}'
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()
        return self

    def stop(self):
        if self.srv:
            self.srv.shutdown()

    def requests(self, path_prefix):
        return [r for r in self.log if r['path'].startswith(path_prefix)]


def build_fake_packages(hello_pkg, work, gid='org.fake.hello'):
    """Two versions of a small package (from samples/hello) with id gid."""
    import shutil, sys
    sys.path.insert(0, os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), 'tools', 'pinpkg'))
    import pinpkg
    out = []
    for v in (1, 2):
        d = os.path.join(work, f'fake-v{v}')
        shutil.copytree(hello_pkg, d)
        m = json.load(open(os.path.join(d, 'manifest.json')))
        m.update(id=gid, version=v, title=f'Fake Hello {v}')
        m.pop('files', None)
        json.dump(m, open(os.path.join(d, 'manifest.json'), 'w'), indent=2)
        pkg, _ = pinpkg.build_package(d, os.path.join(work, 'fakepkgs'), quiet=True)
        out.append((v, pkg))
    return out
