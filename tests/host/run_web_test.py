#!/usr/bin/env python3
"""Host test of libpinshell's web store commands (PLATFORM_PLAN 7b, the
proposed pin_shell.h 0.9 calls, shell_web.c) against a local fake of the
store's console command API (docs/marketplace-api.md "Remote install and
launch").

    python tests/host/run_web_test.py

The fake serves: c1 install and c2 launch (good), c3 with a bad signature,
c4 already expired; c5 appears once c1 is finished and is cancelled on
the poll after it was delivered. Reports after a final one get 409 final
(like the store). Every console call must carry the device token. Needs
host clang.
SPDX-License-Identifier: MIT
"""
import hashlib, hmac, json, os, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOKEN = 'test-device-token'
CONSOLE = 17                         # the store sends the console id as a JSON number (tokens.id)
FINAL = ('installed', 'launched', 'failed')
# The store's own signing code: _sig() from the marketplace's server/app/remote.py
# (Pi400ConsoleProject next to this SDK, or STORE_REMOTE_PY), loaded without its
# web dependencies, so this test fails if the console and the store disagree.
STORE_REMOTE_PY = os.environ.get('STORE_REMOTE_PY') or os.path.join(
    os.path.dirname(SDK), 'store', 'app', 'remote.py')


def store_sig():
    import ast
    src = open(STORE_REMOTE_PY, encoding='utf-8').read()
    fn = next(n for n in ast.parse(src).body if isinstance(n, ast.FunctionDef) and n.name == '_sig')
    ns = {'hmac': hmac, 'hashlib': hashlib}
    exec(compile(ast.Module(body=[fn], type_ignores=[]), STORE_REMOTE_PY, 'exec'), ns)
    return ns['_sig']


if not os.path.isfile(STORE_REMOTE_PY):
    sys.exit('run_web_test: the store source %s is missing (set STORE_REMOTE_PY)' % STORE_REMOTE_PY)
SIG = store_sig()


def sign(c, key=TOKEN):
    row = {'id': c['id'], 'token_id': c['console'], 'action': c['action'], 'game_id': c['game_id'],
           'version': c['version'], 'expires': float(c['expires_ts'])}
    return SIG(hashlib.sha256(key.encode()).hexdigest(), row)


class State:
    lock = threading.Lock()
    now = int(time.time())
    cmds = {}
    reports = {}
    hellos = []
    bad_auth = 0
    delivered5 = 0
    late = 0


def cmd(cid, action, game, version, title, expires, bad=False):
    c = {'id': cid, 'console': CONSOLE, 'action': action, 'game_id': game, 'version': version, 'title': title,
         'status': 'queued', 'expires_ts': expires}
    c['sig'] = sign(c, 'wrong-token' if bad else TOKEN)
    return c


State.cmds = {
    'c1': cmd('c1', 'install', 'org.test.alpha', 3, 'Alpha', State.now + 600),
    'c2': cmd('c2', 'launch', 'org.test.beta', None, 'Beta', State.now + 600),
    'c3': cmd('c3', 'install', 'org.test.evil', 1, 'Evil', State.now + 600, bad=True),
    'c4': cmd('c4', 'launch', 'org.test.old', None, 'Old', State.now - 5),
}
# c6: a launch the previous dashboard acknowledged and launched, whose
# LAUNCHED never arrived (agent D); the poll doesn't hand it out again here.
State.cmds['c6'] = dict(cmd('c6', 'launch', 'org.test.delta', None, 'Delta', State.now + 600), status='acknowledged')


class H(BaseHTTPRequestHandler):
    protocol_version = 'HTTP/1.1'

    def log_message(self, *a):
        pass

    def send(self, code, obj):
        b = json.dumps(obj).encode()
        self.send_response(code)
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(b)))
        self.end_headers()
        self.wfile.write(b)

    def authed(self):
        if os.environ.get('WEB_TRACE'):
            print('req', self.command, self.path, flush=True)
        if not self.path.startswith('/api/v1/console/'):
            self.send(404, {'error': 'not_found'})       # the shell's public store calls: not this test
            return False
        if self.headers.get('Authorization') != 'Bearer ' + TOKEN:
            State.bad_auth += 1
            self.send(403, {'error': 'device_only'})
            return False
        return True

    def do_POST(self):
        n = int(self.headers.get('Content-Length') or 0)
        body = json.loads(self.rfile.read(n) or b'{}')
        if not self.authed():
            return
        if self.path == '/api/v1/console/hello':
            State.hellos.append(body)
            return self.send(200, {'console': {'id': CONSOLE}, 'poll': {'wait': 25, 'online_secs': 75}})
        if self.path.startswith('/api/v1/console/commands/'):
            cid = self.path.split('/')[5]
            with State.lock:
                c = State.cmds.get(cid)
                if not c:
                    return self.send(404, {'error': 'not_found'})
                State.reports.setdefault(cid, []).append((body.get('status'), body.get('progress'), body.get('detail')))
                if c['status'] in FINAL:
                    State.late += 1
                    return self.send(409, {'error': 'final'})
                c['status'] = body.get('status')
                if cid == 'c1' and c['status'] == 'installed' and 'c5' not in State.cmds:
                    State.cmds['c5'] = cmd('c5', 'install', 'org.test.gamma', 1, 'Gamma', State.now + 600)
            return self.send(200, {'ok': True})
        self.send(404, {'error': 'not_found'})

    def do_GET(self):
        if not self.authed():
            return
        if self.path.split('?')[0] == '/api/v1/console/commands':
            time.sleep(0.2)                          # a short hold, like the long-poll
            with State.lock:
                out, cancelled = [], []
                for c in State.cmds.values():
                    if c['id'] == 'c6':
                        continue
                    if c['status'] in FINAL or c['status'] == 'cancelled':
                        if c['status'] == 'cancelled':
                            cancelled.append(c['id'])
                        continue
                    if c['id'] == 'c5':
                        State.delivered5 += 1
                        if State.delivered5 > 1:
                            c['status'] = 'cancelled'
                            cancelled.append('c5')
                            continue
                    out.append(dict(c))
            return self.send(200, {'commands': out, 'cancelled': cancelled, 'wait': 25, 'server_time': State.now})
        self.send(404, {'error': 'not_found'})


class Srv(ThreadingHTTPServer):
    def handle_error(self, request, client_address):
        pass


def main():
    srv = Srv(('127.0.0.1', 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    url = 'http://127.0.0.1:%d' % srv.server_address[1]
    w = tempfile.mkdtemp(prefix='pinweb-')
    exe = os.path.join(w, 'pinshell_test.exe')
    subprocess.check_call(['sh', os.path.join(SDK, 'tests', 'host', 'build_pinshell.sh'), exe])
    card = os.path.join(w, 'card')
    os.makedirs(os.path.join(card, 'pinstant', 'games'))
    json.dump({'server': url, 'token': TOKEN, 'username': 'tester', 'display': 'Tester'},
              open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
    r = subprocess.run([exe, card, 'web'], capture_output=True, text=True, errors='replace', timeout=120)
    print(r.stdout.rstrip())
    fails = r.returncode != 0
    if fails:
        print(r.stderr.strip()[-2000:])

    def need(cond, what):
        nonlocal fails
        print(('  ok   ' if cond else '  FAIL ') + what)
        fails |= not cond

    rep = State.reports
    print('  reports:', json.dumps(rep))
    c1 = [s for s, p, d in rep.get('c1', [])]
    need(c1[:1] == ['acknowledged'] and c1[-1] == 'installed' and 'downloading' in c1, 'c1: acknowledged .. installed, in order')
    dl = [p for s, p, d in rep.get('c1', []) if s == 'downloading']
    need(1 <= len(dl) <= 3 and dl[-1] == 30, 'c1: progress reports coalesced, last 30')
    need([s for s, p, d in rep.get('c2', [])] == ['acknowledged', 'launched', 'failed', 'launched'],
         'c2: acknowledged, launched, the correction, then a late launched after the restart (409)')
    need(rep.get('c2', [[0, 0, '']] * 3)[2][2] == "the game didn't start", 'c2: correction detail')
    need('c3' not in rep and 'c4' not in rep, 'bad signature / expired never reported')
    need([s for s, p, d in rep.get('c6', [])] == ['launched'] and State.cmds['c6']['status'] == 'launched',
         'c6: late launched after a restart, accepted')
    need(State.late >= 1, 'c2: a late launched for a final command got 409')
    need(len(State.hellos) >= 2 and State.hellos[0].get('state') == 'dashboard' and
         isinstance(State.hellos[0].get('installed'), list) and State.hellos[0].get('abi'), 'hello at start and on request')
    need(State.bad_auth == 0, 'every call carries the device token')
    srv.shutdown()
    print('web test:', 'FAILED' if fails else 'passed')
    sys.exit(1 if fails else 0)


if __name__ == '__main__':
    main()
