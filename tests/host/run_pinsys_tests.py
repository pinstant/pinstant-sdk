#!/usr/bin/env python3
"""Host tests for libpinsys: full installs, chained deltas (built by the
marketplace server's own build_delta, PLATFORM_PLAN.md 5.1), tamper
rejection, inbox, and optional live marketplace calls.

    python tests/host/run_pinsys_tests.py [--server https://pinstant.ezmuze.co.uk]
                                          [--console ../Pi400ConsoleProject]

Needs: host clang (builds tests/host/*.c + runtime/libpinsys), the Python
`zstandard` module, and a built samples/hello (pin package samples/hello).
SPDX-License-Identifier: MIT
"""
import argparse, json, os, shutil, subprocess, sys, tempfile, hashlib

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinpkg'))
import pinpkg  # noqa: E402
import zstandard  # noqa: E402

fails = 0


def check(cond, what):
    global fails
    print(('  ok   ' if cond else '  FAIL ') + what)
    if not cond:
        fails += 1


def zstd_shim(args, cfg_bin='zstd'):
    """Stand-in for the zstd CLI calls the server makes (no zstd.exe here)."""
    a = [x for x in args if x not in ('-q', '-f', '-T0', '--ultra')]
    level = int(next(x for x in a if x[1:].isdigit())[1:])
    out = a[a.index('-o') + 1]
    pf = [x for x in a if x.startswith('--patch-from=')]
    src = [x for x in a if not x.startswith('-') and x != out][0]
    data = open(src, 'rb').read()
    if pf:
        wl = int(next(x for x in a if x.startswith('--long='))[7:])
        old = open(pf[0][13:], 'rb').read()
        d = zstandard.ZstdCompressionDict(old, dict_type=zstandard.DICT_TYPE_RAWCONTENT)
        p = zstandard.ZstdCompressionParameters.from_level(level, window_log=wl, enable_ldm=True, write_content_size=True)
        c = zstandard.ZstdCompressor(dict_data=d, compression_params=p)
    else:
        c = zstandard.ZstdCompressor(level=level)
    open(out, 'wb').write(c.compress(data))


def tree_hashes(root):
    out = {}
    for dp, _, fs in os.walk(root):
        for f in fs:
            p = os.path.join(dp, f)
            out[os.path.relpath(p, root).replace('\\', '/')] = hashlib.sha256(open(p, 'rb').read()).hexdigest()
    return out


def engine_tests(exe, w, hello, server):
    """Engine registry (PLATFORM_PLAN.md 6d/6e) on a fake card (engine_card.py)."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from engine_card import make_engine_card
    card = os.path.join(w, 'engcard')
    make_engine_card(card, hello)
    efile = os.path.join(card, 'pinstant', 'system', 'engines.json')

    def eng(*steps):
        r = subprocess.run([exe, card, 'eng'] + list(steps), capture_output=True, text=True)
        print('    ' + (r.stdout.strip() or r.stderr.strip()[-300:]).replace('\n', '\n    '))
        fm, sy, other = {}, {}, {}
        for ln in r.stdout.splitlines():
            p = ln.split(' ')
            if p[0] == 'uninstall':                  # later dumps describe the card after it
                fm, sy = {}, {}
            if p[0] == 'format':
                q = ln[7:].split('|')
                fm[q[0]] = dict(x.split('=', 1) for x in q[1:])
            elif p[0] == 'system':
                sy[p[1]] = ln
            else:
                other.setdefault(p[0], []).append(ln)
        return r.returncode, fm, sy, other

    print('engines: formats, default resolution, systems, tags')
    rc, fm, sy, o = eng('dump', 'game', 'com.test.nesgame', 'game', 'com.test.snesgame', 'game', 'com.test.doomgame',
                        'game', 'com.pinstant.sample.hello', 'game', 'org.test.nesa', 'game', 'no.such.game',
                        'filter', 'nes', '-', 'filter', '-', 'emulated', 'filter', '-', 'native', 'filter', '-', 'retro',
                        'filter', 'nes', 'retro', 'filter', 'gb', '-')
    check(rc == 0 and sorted(fm) == ['doom-wad', 'gb', 'nes'], 'formats = doom-wad, gb, nes (snes has no engine)')
    nes = fm.get('nes', {})
    check(nes.get('default') == 'org.test.nesa' and nes.get('name') == 'NES',
          'no engines.json: nes -> smallest id org.test.nesa, name from its provides')
    check(nes.get('engines') == 'org.test.nesa:Alpha NES:0.3:3:1,org.test.nesb:Beta NES:1.7:7:1', 'nes engines (sorted, fields)')
    check(nes.get('ext') == '.nes' and nes.get('n_games') == '1' and nes.get('kind') == '1', 'nes ext / n_games / kind system')
    check(fm.get('gb', {}).get('default') == 'org.test.nesa' and 'format_api' not in fm.get('gb', {}) and
          fm.get('gb', {}).get('engines', '').endswith(':2'), 'gb: only nesa, format_api 2')
    check(fm.get('doom-wad', {}).get('default') == 'org.test.nesb' and fm.get('doom-wad', {}).get('kind') == '0',
          'doom-wad: nesb, kind runtime')
    check(sorted(sy) == ['gb', 'nes'], 'systems = gb, nes (doom-wad is a runtime)')
    check('name=Nintendo Entertainment System maker=Nintendo year=1985 gen=3' in sy.get('nes', '') and
          'icon=pinstant/games/org.test.nesa/media/systems/nes/icon.png' in sy.get('nes', '') and
          'card=pinstant/games/org.test.nesa/media/systems/nes/card.png' in sy.get('nes', ''),
          'nes system metadata + art card paths from the default engine')
    check(o.get('needed') == ['needed snes'], 'needed formats: snes')
    check(o.get('tags') == ['tags emulated homebrew native retro shooter'], 'tag list incl. derived (no engine tags)')
    games = o.get('game', [])
    check(any('com.test.nesgame rc=0 format=nes name=NES needs=0 tags=homebrew,retro,emulated' in g for g in games),
          'nes game: format, name, playable, tags + derived emulated (manifest "emulated" ignored)')
    check(any('com.test.snesgame rc=0 format=snes name=snes needs=1 tags=retro' in g for g in games),
          'snes game needs an engine, name falls back to the id, not emulated')
    check(any('com.test.doomgame rc=0 format=doom-wad name=Doom WAD needs=0 tags=shooter' in g for g in games),
          'doom game: runtime format, not emulated')
    check(any('com.pinstant.sample.hello rc=0 format= name= needs=0 tags=native' in g for g in games), 'native game')
    check(any('org.test.nesa rc=0 format= name= needs=0 tags=emulator' in g for g in games), 'engine: its own tags only')
    check(any('no.such.game rc=-4' in g for g in games), 'unknown game: PIN_E_NOENT')
    f = o.get('filter', [])
    check(f == ['filter nes - -> com.test.nesgame', 'filter - emulated -> com.test.nesgame',
                'filter - native -> com.pinstant.sample.hello', 'filter - retro -> com.test.nesgame com.test.snesgame',
                'filter nes retro -> com.test.nesgame', 'filter gb - ->'], 'filters by system and tag')

    print('engines: engines.json')
    os.makedirs(os.path.dirname(efile), exist_ok=True)
    json.dump({'defaults': {'nes': 'org.test.nesb'}}, open(efile, 'w'))
    rc, fm, sy, o = eng('dump', 'game', 'com.test.nesgame')
    check(fm['nes']['default'] == 'org.test.nesb' and fm['nes']['name'] == 'Famicom' and fm['nes']['ext'] == '.nes,.fds',
          'file names nesb: default nesb, name + extensions from it')
    check('name=Family Computer' in sy.get('nes', '') and 'icon= ' in sy.get('nes', ''), 'system metadata follows the default (no art)')
    json.dump({'defaults': {'nes': 'org.test.uninstalled', 'gb': 'org.test.nesb'}}, open(efile, 'w'))
    rc, fm, sy, o = eng('dump')
    check(fm['nes']['default'] == 'org.test.nesa' and fm['gb']['default'] == 'org.test.nesa',
          'file names an uninstalled engine / one not providing it: fallback to the smallest id')

    print('engines: set_default')
    json.dump({'defaults': {'snes': 'org.test.later'}, 'note': {'keep': [1, 2]}}, open(efile, 'w'))
    rc, fm, sy, o = eng('dump', 'set', 'nes', 'org.test.nesb', 'dump', 'set', 'gb', 'org.test.nesb',
                        'set', 'nes', 'org.test.nope', 'set', 'NES!', 'org.test.nesa')
    sets = o.get('set', [])
    check(len(sets) == 4 and sets[0].startswith('set nes org.test.nesb -> 0') and
          all(' -> 0' not in s for s in sets[1:]), 'set ok; refused for non-provider / unknown engine / bad format')
    check(fm['nes']['default'] == 'org.test.nesb', 'registry follows the new default in the same process')
    gens = [int(x.split()[1]) for x in o.get('gen', [])]
    check(len(gens) == 2 and gens[0] != gens[1], 'formats generation changed')
    ej = json.load(open(efile))
    check(ej == {'note': {'keep': [1, 2]}, 'defaults': {'snes': 'org.test.later', 'nes': 'org.test.nesb'}},
          'engines.json written atomically, other members + defaults kept')
    cart = 'com.test.nesgame'
    rc, _, _, o = eng('cart', cart, 'org.test.nesa', 'cart', cart, '?',
                       'cart', 'com.test.doomgame', 'org.test.nesa')
    check(o['cart'][:2] == ['cart 0 org.test.nesa pinned=1 duo=1'] * 2 and
          o['cart'][2].startswith('cart -') and 'org.test.nesb pinned=0 duo=0' in o['cart'][2],
          'explicit cart engine wins and incompatible overrides are refused')
    rc, _, _, o = eng('set', 'nes', 'org.test.nesb', 'cart', cart, '?')
    check(o['cart'] == ['cart 0 org.test.nesa pinned=1 duo=1'], 'default edits preserve cart selection')
    elf = os.path.join(card, 'pinstant', 'games', 'org.test.nesa', 'engine.elf')
    os.rename(elf, elf + '.away')
    try:
        rc, _, _, o = eng('cart', cart, '?')
        check(o['cart'] == ['cart 0 org.test.nesb pinned=0 duo=0'], 'missing provider falls back with its Duo flag')
    finally:
        os.rename(elf + '.away', elf)
    rc, _, _, o = eng('cart', cart, '?', 'cart', cart, '-')
    check(o['cart'] == ['cart 0 org.test.nesa pinned=1 duo=1', 'cart 0 org.test.nesb pinned=0 duo=0'] and
          json.load(open(efile)) == dict(ej, games={}), 'reinstall, clear override and preserve other preferences')
    check(not os.path.exists(efile + '.pin-tmp'), 'no temp file left')
    rc, fm, sy, o = eng('set', 'nes', '-', 'dump')
    check(json.load(open(efile))['defaults'] == {'snes': 'org.test.later'} and fm['nes']['default'] == 'org.test.nesa',
          'set "" removes the choice (back to automatic)')

    print('engines: uninstall keeps the registry right (lazy rescan)')
    rc, fm, sy, o = eng('dump', 'uninstall', 'org.test.nesa', 'dump', 'game', 'com.test.nesgame')
    check(sorted(fm) == ['doom-wad', 'nes'] and fm['nes']['default'] == 'org.test.nesb' and fm['nes']['engines'].count(':') == 4,
          'after uninstalling nesa: gb gone, nes -> nesb')
    rc, fm, sy, o = eng('uninstall', 'org.test.nesb', 'dump', 'game', 'com.test.nesgame', 'filter', '-', 'emulated')
    check(not fm and o.get('needed') == ['needed doom-wad nes snes'], 'no engines: every engine-run game needs one')
    check(any('format=nes name=nes needs=1 tags=homebrew,retro' in g for g in o.get('game', [])) and
          o.get('filter') == ['filter - emulated ->'], 'nes game needs an engine, no longer emulated')

    print('engines: marketplace lookup')
    reply = os.path.join(w, 'engines-reply.json')
    json.dump({'games': [
        {'id': 'org.ex.nes1', 'title': 'NES One', 'latest_version': 4, 'type': 'engine',
         'provides': [{'format': 'nes', 'name': 'NES', 'extensions': ['.nes'], 'format_api': 1}]},
        {'id': 'org.ex.game', 'title': 'A game', 'type': 'game', 'requires': {'format': 'nes', 'name': 'NES'}},
        {'id': 'org.ex.gb', 'title': 'GB only', 'type': 'engine', 'provides': [{'format': 'gb', 'name': 'Game Boy'}]},
        {'id': 'com.old.server', 'title': 'No type field'}]}, open(reply, 'w'))
    rc, fm, sy, o = eng('parse', 'nes', reply, 'parse', 'snes', reply)
    check(o.get('parse') == ['parse nes -> 1 org.ex.nes1(NES One,v4,NES)', 'parse snes -> 0'],
          'reply filtered on type + provides (old-server items without them ignored)')
    if server:
        rc, fm, sy, o = eng('store', server, 'nes')
        check(rc == 0 and o.get('store', [''])[0].startswith('store nes -> '), 'live GET /api/v1/games?type=engine&format=nes')


def stores_tests(exe, w, hello, server):
    """Several stores (PLATFORM_PLAN.md 7a): the live store as default + a
    local fake store (fake_store.py)."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from fake_store import FakeStore, build_fake_packages, STORE_ID, TOKEN
    fs = FakeStore({'org.fake.hello': build_fake_packages(hello, w)})
    fs.start()
    card = os.path.join(w, 'storecard')
    os.makedirs(os.path.join(card, 'pinstant'))
    sfile = os.path.join(card, 'pinstant', 'system', 'stores.json')
    # a pre-7a card: signed in to the default store, a game without origin
    json.dump({'server': server, 'token': 'legacy-token', 'username': 'old', 'display': 'Old User'},
              open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
    shutil.copytree(hello, os.path.join(card, 'pinstant', 'games', 'com.pinstant.sample.hello'))

    def st(*steps):
        r = subprocess.run([exe, card, 'stores', server] + list(steps), capture_output=True, text=True)
        print('    ' + (r.stdout.strip() or r.stderr.strip()[-300:]).replace('\n', '\n    '))
        stores, res = {}, []
        for ln in r.stdout.splitlines():
            if ln.startswith('store '):
                q = ln[6:].split('|')
                stores[int(q[0])] = dict(x.split('=', 1) for x in q[1:])
            else:
                res.append(ln)
        return stores, res

    try:
        print('stores: default store, legacy account')
        s, _ = st('list')
        check(os.path.isfile(sfile) and len(s) == 1 and s[0]['url'] == server and s[0]['default'] == '1' and
              s[0]['id'] == '' and s[0]['enabled'] == '1', 'stores.json created with the default store (id "" until it answers)')
        check(s[0]['signed_in'] == '1' and s[0]['user'] == 'Old User', 'pre-7a account.json adopted for the default store')
        s, res = st('refresh', '0', 'list')
        check((res[0] == 'refresh -> 0 ' and len(s[0]['id']) >= 8) or (res[0].startswith('refresh -> -') and s[0]['id'] == ''),
              'refresh: the default store id is filled in once the server answers GET /api/v1/store')
        print('stores: identity, add, duplicates')
        s, res = st('ident', fs.url, 'list')
        check(any(r.startswith(f'ident 0|{STORE_ID}|Fake Store|host test store|Tests|api=1|features=2') for r in res) and len(s) == 1,
              'fetch identity without adding')
        s, res = st('add', fs.url, 'add', fs.url + '/', 'add', 'http://127.0.0.1:9', 'add', 'ftp://x', 'list')
        check(res[0] == 'add -> 1 ' and all(' -> -' in r for r in res[1:4]), 'add; refused: same URL, unreachable, bad URL')
        check(len(s) == 2 and s[1]['id'] == STORE_ID and s[1]['name'] == 'Fake Store' and s[1]['url'] == fs.url, 'store 1 = fake')
        sj = json.load(open(sfile))
        sj[0]['x_kept'] = {'a': [1, 2]}
        json.dump(sj, open(sfile, 'w'))
        s, res = st('rename', '1', 'Second Store', 'remove', '0', 'enable', '0', '0', 'list', 'enable', '0', '1')
        sj = json.load(open(sfile))
        check(s[1]['name'] == 'Second Store' and s[0]['enabled'] == '0' and sj[0].get('x_kept') == {'a': [1, 2]} and
              sj[0]['enabled'] is True, 'rename / disable / enable; unknown members kept')
        check(res[1].startswith('remove -> -110'), 'the default store cannot be removed')

        print('stores: install from store 1, origin, updates only from the origin')
        fs.log.clear()
        s, res = st('use', '1', 'get', 'org.fake.hello', 'origin', 'org.fake.hello', 'origin', 'com.pinstant.sample.hello')
        check(res[1] == 'get -> 2 ', 'get org.fake.hello from the fake store')
        check(any(f'org.fake.hello -> 1 recorded=1 store_id={STORE_ID} url={fs.url}' in r for r in res), 'origin recorded (sidecar)')
        check(any('com.pinstant.sample.hello -> -2 recorded=0 store_id= url=' in r for r in res),
              'no sidecar (copied / pre-7a install): sideloaded')
        sc = json.load(open(os.path.join(card, 'pinstant', 'games', 'org.fake.hello.origin.json')))
        check(sc == {'store_id': STORE_ID, 'url': fs.url}, 'org.fake.hello.origin.json')
        check(all(r['abi'] for r in fs.log if r['path'].startswith('/api/')), 'X-Pinstant-ABI on every API request to the fake store')
        # make v1 installed, then update: only the fake store is asked
        shutil.rmtree(os.path.join(card, 'pinstant', 'games', 'org.fake.hello'))
        fs.latest['org.fake.hello'] = 1
        s, res = st('use', '1', 'get', 'org.fake.hello')
        fs.latest['org.fake.hello'] = 2
        fs.log.clear()
        s, res = st('update', 'org.fake.hello', 'version', 'org.fake.hello', 'origin', 'org.fake.hello')
        check(res[0] == 'update -> 2 ' and res[1] == 'version -> 2 ', 'update v1 -> v2 (default store active, origin = fake)')
        check(fs.requests('/api/v1/games/org.fake.hello/update?from=1'), 'the update plan came from the origin store')
        check(any('org.fake.hello -> 1 recorded=1' in r for r in res), 'origin kept across the update swap')
        fs.log.clear()
        s, res = st('update', 'com.pinstant.sample.hello', 'sync', 'com.pinstant.sample.hello')
        check(res[0].startswith('update -> -110') and 'sideloaded' in res[0] and res[1].startswith('sync -> -110') and not fs.log,
              'sideloaded: update and save sync refused, no store asked')
        s, res = st('link', 'com.pinstant.sample.hello', '0', 'origin', 'com.pinstant.sample.hello', 'update', 'com.pinstant.sample.hello')
        check(res[0] == 'link -> 0 ' and 'com.pinstant.sample.hello -> 0 recorded=1' in res[1] and not res[2].startswith('update -> -110')
              and not fs.log, 'linked to the default store: updates asked there, never the fake store')

        print('stores: per-store accounts and save sync')
        s, res = st('use', '1', 'signin', 'sync', 'org.fake.hello', 'list')
        sj = json.load(open(sfile))
        check(res[1] == 'signin -> 0 ' and s[1]['signed_in'] == '1' and s[1]['user'] == 'Fake User', 'signed in to the fake store')
        check(sj[1]['account']['token'] == TOKEN and sj[0]['account']['token'] == 'legacy-token' and
              json.load(open(os.path.join(card, 'pinstant', 'account.json')))['token'] == 'legacy-token',
              'tokens kept per store (default still mirrored to account.json)')
        check(res[2] == 'sync -> 0 ' and fs.requests('/api/v1/me/saves/org.fake.hello') and
              all(r['auth'] == 'Bearer ' + TOKEN for r in fs.requests('/api/v1/me/saves/')), 'save sync with the origin store account')
        fs.log.clear()
        s, res = st('sync', 'com.pinstant.sample.hello')
        check(not fs.log, 'default-store game syncs with the default store only')
        print('stores: inbox installs are sideloaded')
        os.makedirs(os.path.join(card, 'pinstant', 'inbox'), exist_ok=True)
        fakepkg = fs.packages['org.fake.hello'][-1][1]
        # a newer local build of the store game: v3 via the inbox drops its origin
        shutil.copy(fakepkg, os.path.join(card, 'pinstant', 'inbox', 'x.tar.zst'))
        s, res = st('uninstall', 'org.fake.hello', 'link', 'org.fake.hello', '1')
        r = subprocess.run([exe, card, 'inbox'], capture_output=True, text=True)
        s, res = st('origin', 'org.fake.hello', 'update', 'org.fake.hello', 'use', '1', 'get', 'org.fake.hello', 'origin', 'org.fake.hello')
        check('inbox 1' in r.stdout and 'org.fake.hello -> -2 recorded=0' in res[0] and res[1].startswith('update -> -110'),
              'inbox install: sideloaded, no updates')
        check(res[3] == 'get -> 2 ' and 'org.fake.hello -> 1 recorded=1' in res[4], 'getting it from a store links it again')
        s, res = st('signout', '1', 'list', 'version', 'org.fake.hello')
        check(s[1]['signed_in'] == '0' and s[0]['signed_in'] == '1' and res[-1] == 'version -> 2 ',
              'sign out of store 1: default still signed in, game still installed')

        print('stores: disabled / removed origin')
        s, res = st('enable', '1', '0', 'update', 'org.fake.hello', 'enable', '1', '1')
        check(res[1].startswith('update -> -110') and 'disabled' in res[1], 'origin store disabled: update refused')
        s, res = st('remove', '1', 'update', 'org.fake.hello', 'origin', 'org.fake.hello', 'version', 'org.fake.hello', 'list')
        check(res[0] == 'remove -> 0 ' and res[1].startswith('update -> -110') and 'org.fake.hello -> -1' in res[2] and
              res[3] == 'version -> 2 ' and len(s) == 1, 'origin store removed: no updates, game kept')
        s, res = st('uninstall', 'org.fake.hello')
        check(not os.path.exists(os.path.join(card, 'pinstant', 'games', 'org.fake.hello.origin.json')), 'uninstall removes the origin')
    finally:
        fs.stop()


def sysdrive_stores_tests(exe, w):
    """Sign-ins survive a reboot (ABI rc5 PIN_ROOT_SYSTEM): stores.json on the
    system drive, migrated from the card, atomic (.pin-tmp recovery), and
    loaded once the card is mounted late. Each process run = one boot."""
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from fake_store import FakeStore, TOKEN
    fs = FakeStore({})
    fs.start()
    card = os.path.join(w, 'sdcard')
    sysd = os.path.join(w, 'sysdrive', 'system')
    os.makedirs(os.path.join(card, 'pinstant'))
    os.makedirs(sysd)
    cfile = os.path.join(card, 'pinstant', 'system', 'stores.json')
    sfile = os.path.join(sysd, 'stores.json')
    keys = ('PINHOST_SYS', 'PINHOST_SYS_LIMITED', 'PINHOST_NO_CARD')

    def boot(*steps, sysdrive=False, limited=False, no_card=False):
        env = {k: v for k, v in os.environ.items() if k not in keys}
        if sysdrive:
            env['PINHOST_SYS'] = sysd
        if limited:
            env['PINHOST_SYS_LIMITED'] = '1'
        if no_card:
            env['PINHOST_NO_CARD'] = '1'
        r = subprocess.run([exe, card, 'stores', fs.url] + list(steps), capture_output=True, text=True, env=env)
        print('    ' + (r.stdout.strip() or r.stderr.strip()[-300:]).replace('\n', '\n    '))
        stores, res = {}, []
        for ln in r.stdout.splitlines():
            if ln.startswith('store '):
                q = ln[6:].split('|')
                stores[int(q[0])] = dict(x.split('=', 1) for x in q[1:])
            else:
                res.append(ln)
        return stores, res

    def tok(path):
        try:
            return (json.load(open(path))[0].get('account') or {}).get('token')
        except (OSError, ValueError):
            return None

    try:
        print('sign-in persistence: card only (no system drive)')
        s, res = boot('signin', 'loc')
        check(res[0] == 'signin -> 0 ' and res[1] == 'loc 1' and tok(cfile) == TOKEN, 'signed in, kept in stores.json on the card')
        s, res = boot('list')
        check(s[0]['signed_in'] == '1' and s[0]['user'] == 'Fake User', 'after a reboot: still signed in (card)')
        print('sign-in persistence: system drive')
        s, res = boot('list', 'loc', sysdrive=True)
        check(s[0]['signed_in'] == '1' and res[0] == 'loc 2' and tok(sfile) == TOKEN, 'first boot with a system drive: card list migrated')
        check(tok(cfile) == TOKEN, 'card copy kept for older shells')
        s, res = boot('list', sysdrive=True, limited=True)
        check(s[0]['signed_in'] == '1', 'a program with only "net" can read system/stores.json')
        os.replace(sfile, sfile + '.pin-tmp')
        s, res = boot('list', sysdrive=True)
        check(s[0]['signed_in'] == '1', 'power cut mid-rename: stores.json.pin-tmp recovered')
        s, res = boot('signout', '0', 'list', sysdrive=True, limited=True)
        check(s[0]['signed_in'] == '0' and os.path.isfile(sfile) and tok(sfile) is None, 'sign out written to the system drive')
        s, res = boot('list', sysdrive=True)
        check(s[0]['signed_in'] == '0', 'after a reboot: still signed out (old card copy not re-adopted)')
        s, res = boot('signin', sysdrive=True)
        s, res = boot('list', sysdrive=True, no_card=True)
        check(s[0]['signed_in'] == '1', 'system drive: signed in at boot even without a card')
        print('sign-in persistence: list rewritten without its account by an older shell')
        json.dump([{'url': fs.url, 'name': 'Pinstant Store', 'enabled': True}], open(sfile, 'w'))
        json.dump({'server': fs.url, 'token': TOKEN, 'username': 'fake', 'display': 'Fake User'},
                  open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
        s, res = boot('list', sysdrive=True)
        check(s[0]['signed_in'] == '1' and tok(sfile) == TOKEN, 'account mirror still on the card: adopted and written back')
        json.dump([{'url': fs.url, 'name': 'Pinstant Store', 'enabled': True}], open(sfile, 'w'))
        s, res = boot('list', 'env', 'PINHOST_NO_CARD=0', 'poll', 'list', sysdrive=True, no_card=True)
        check(s[0]['signed_in'] == '1' and tok(sfile) == TOKEN, 'account mirror on a card that mounts late: adopted when it appears')
        print('sign-in persistence: card mounted late')
        os.remove(sfile)
        s, res = boot('list', 'loc', 'env', 'PINHOST_NO_CARD=0', 'poll', 'list', 'loc', no_card=True)
        check(s[0]['signed_in'] == '1' and res == ['loc 0', 'loc 1'], 'no card at init: loaded when the card appears')
        s, res = boot('loc', 'env', 'PINHOST_NO_CARD=0', 'poll', 'list', sysdrive=True, no_card=True)
        check(res[0] == 'loc 2' and s[0]['signed_in'] == '1' and tok(sfile) == TOKEN,
              'system drive without stores.json, card late: migrated when it appears')
    finally:
        fs.stop()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='')
    ap.add_argument('--game', default='org.pinstant.snake', help='maintained public package for live ABI checks')
    ap.add_argument('--console', default=next((p for p in (os.path.join(os.path.dirname(SDK), name) for name in ('kernel', 'Pi400ConsoleProject')) if os.path.isdir(p)), os.path.join(os.path.dirname(SDK), 'kernel')))
    args = ap.parse_args()
    sys.path.insert(0, os.path.join(args.console, 'server'))
    from app import packages  # the marketplace's reference implementation
    packages.zstd_cli = zstd_shim

    base = os.path.join(SDK, 'samples', 'hello', 'build', 'pkg')
    if not os.path.isfile(os.path.join(base, 'manifest.json')):
        sys.exit('build samples/hello first (pin package samples/hello)')
    w = tempfile.mkdtemp(prefix='pinsys-')
    exe = os.path.join(w, 'pinsys_test.exe')
    if args.server:
        from run_https_tests import build
        exe = build(os.path.join(SDK, 'tests', 'host', 'test_pinsys.c'), 'pinsys_live')
    else:
        subprocess.check_call(['sh', os.path.join(SDK, 'tests', 'host', 'build.sh'), exe])
    print(f'work dir {w}')

    def make(v, mutate):
        d = os.path.join(w, f'v{v}')
        shutil.copytree(base, d)
        m = json.load(open(os.path.join(d, 'manifest.json')))
        m['version'] = v
        m.pop('files', None)
        json.dump(m, open(os.path.join(d, 'manifest.json'), 'w'), indent=2)
        mutate(d)
        pkg, m = pinpkg.build_package(d, os.path.join(w, 'pkgs'), quiet=True)
        m['_raw'] = open(os.path.join(d, 'manifest.json'), 'rb').read()
        return d, pkg, m

    def v2(d):
        p = os.path.join(d, 'game.elf')
        b = bytearray(open(p, 'rb').read())
        b[len(b) // 2:len(b) // 2 + 64] = os.urandom(64)
        open(p, 'wb').write(bytes(b) + b'tail' * 1000)
        os.makedirs(os.path.join(d, 'data'), exist_ok=True)
        open(os.path.join(d, 'data', 'new.txt'), 'w').write('added in v2\n')

    def v3(d):
        v2(d)
        os.remove(os.path.join(d, 'data', 'new.txt'))
        open(os.path.join(d, 'data', 'other.bin'), 'wb').write(os.urandom(5000))
        open(os.path.join(d, 'game.elf'), 'ab').write(b'v3')

    d1, p1, m1 = make(1, lambda d: None)
    d2, p2, m2 = make(2, v2)
    d3, p3, m3 = make(3, v3)
    gid = m1['id']
    dl12 = os.path.join(w, 'pkgs', f'{gid}-1-2.delta.tar.zst')
    dl23 = os.path.join(w, 'pkgs', f'{gid}-2-3.delta.tar.zst')
    packages.build_delta(packages.Path(d1), m1, packages.Path(d2), m2, packages.Path(dl12))
    packages.build_delta(packages.Path(d2), m2, packages.Path(d3), m3, packages.Path(dl23))

    card = os.path.join(w, 'card')
    os.makedirs(os.path.join(card, 'pinstant', 'cache'))
    for f in os.listdir(os.path.join(w, 'pkgs')):
        shutil.copy(os.path.join(w, 'pkgs', f), os.path.join(card, 'pinstant', 'cache', f))

    def run(*a):
        r = subprocess.run([exe, card] + list(a), capture_output=True, text=True)
        print('    ' + (r.stdout.strip() or r.stderr.strip()[-300:]).replace('\n', '\n    '))
        return r.returncode, r.stdout

    c = lambda n: f'pinstant/cache/{n}'
    inst = os.path.join(card, 'pinstant', 'games', gid)
    print('full install')
    rc, _ = run('install', c(os.path.basename(p1)))
    check(rc == 0, 'install v1')
    check(tree_hashes(inst) == tree_hashes(d1), 'installed tree == v1 tree')
    check(os.path.isdir(os.path.join(card, 'pinstant', 'saves', gid)), 'save folder created')
    rc, _ = run('install', c(os.path.basename(p1)))
    check(rc != 0, 'reinstalling the same version is refused without force')

    print('tampered delta is rejected and leaves v1 intact')
    bad = os.path.join(card, 'pinstant', 'cache', 'bad.delta.tar.zst')
    raw = zstandard.ZstdDecompressor().decompress(open(dl12, 'rb').read(), max_output_size=1 << 28)
    i = raw.find(b'added in v2')
    raw = raw[:i] + b'ADDED' + raw[i + 5:]
    open(bad, 'wb').write(zstandard.ZstdCompressor(level=3).compress(raw))
    rc, _ = run('deltas', gid, c('bad.delta.tar.zst'))
    check(rc != 0, 'bad delta fails')
    check(tree_hashes(inst) == tree_hashes(d1), 'v1 still installed, untouched')
    check(not os.path.exists(inst + '.new') and not os.path.exists(inst + '.new2'), 'no staging left over')
    rc, _ = run('deltas', gid, c(os.path.basename(dl23)))
    check(rc != 0, 'delta 2->3 does not apply to v1')

    print('chained deltas 1 -> 2 -> 3')
    rc, _ = run('deltas', gid, c(os.path.basename(dl12)), c(os.path.basename(dl23)))
    check(rc == 0, 'apply chain')
    check(tree_hashes(inst) == tree_hashes(d3), 'installed tree == v3 tree (incl. removed file)')
    rc, out = run('version', gid)
    check('version 3' in out, 'installed version is 3')

    print('inbox')
    shutil.rmtree(os.path.join(card, 'pinstant', 'games'))
    os.makedirs(os.path.join(card, 'pinstant', 'inbox'))
    shutil.copy(p2, os.path.join(card, 'pinstant', 'inbox'))
    rc, out = run('inbox')
    check('inbox 1' in out and tree_hashes(inst) == tree_hashes(d2), 'inbox installs v2')
    check(not os.listdir(os.path.join(card, 'pinstant', 'inbox')), 'inbox emptied')

    engine_tests(exe, w, base, args.server)
    sysdrive_stores_tests(exe, w)

    if args.server:
        print(f'live marketplace {args.server}')
        shutil.rmtree(os.path.join(card, 'pinstant', 'games'))
        rc, out = run('update', args.server, 'com.idsoftware.quake')
        qd = os.path.join(card, 'pinstant', 'games', 'com.idsoftware.quake')
        check(rc == 0 and os.path.isfile(os.path.join(qd, 'game.elf')), 'download + install Quake from the store')
        rc, out = run('update', args.server, 'com.idsoftware.quake')
        check('update 0' in out, 'second update: already up to date')
        rc, out = run('abi', args.server, args.game)
        check(rc == 0 and 'compatible=true needs_console_update=false' in out,
              'X-Pinstant-ABI sent (host: PIN_ABI_MAJOR.MINOR): server marks the game compatible')
        rc, out = run('abi', args.server, args.game, '0.5')
        check(rc == 0 and 'abi 0.5' in out and 'needs_console_update=true' in out and 'get -109' in out,
              'kernel ABI 0.5 (fake sys_info): needs_console_update, get refused with PINSYS_E_CONSOLE')
        check(not os.path.exists(os.path.join(card, 'pinstant', 'games', args.game)), 'nothing installed')
        rc, out = run('signin', args.server)
        check(rc == 0, 'device sign-in starts and polls (pending)')
        stores_tests(exe, w, base, args.server)

    tok = os.environ.get('PINSYS_TEST_TOKEN')
    if args.server and tok:
        import urllib.request
        print('cloud save sync (PINSYS_TEST_TOKEN)')
        gid = 'com.idsoftware.quake'
        os.makedirs(os.path.join(card, 'pinstant'), exist_ok=True)
        json.dump({'server': args.server, 'token': tok, 'display': 'test'},
                  open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
        sd = os.path.join(card, 'pinstant', 'saves', gid, 'pinsys-test')
        os.makedirs(sd, exist_ok=True)
        sav = os.path.join(sd, 'slot.sav')
        open(sav, 'wb').write(os.urandom(100))
        url = f'{args.server}/api/v1/me/saves/{gid}/pinsys-test/slot.sav'

        def server_get():
            rq = urllib.request.Request(url, headers={'Authorization': 'Bearer ' + tok})
            try:
                with urllib.request.urlopen(rq) as r:
                    return r.read(), int(r.headers['X-Rev'])
            except urllib.error.HTTPError as e:
                return None, json.loads(e.read() or b'{}').get('rev')
        _, rev0 = server_get()
        rc, out = run('sync', args.server, gid)
        data, rev = server_get()
        check(rc == 0 and data == open(sav, 'rb').read(), 'local save uploaded')
        rc, out = run('sync', args.server, gid)
        check('sync 0' in out, 'second sync: nothing to do')
        new = os.urandom(80)
        rq = urllib.request.Request(url, data=new, method='PUT', headers={
            'Authorization': 'Bearer ' + tok, 'If-Match': str(rev), 'X-Modified': '2030-01-01T00:00:00Z'})
        urllib.request.urlopen(rq).read()
        rc, out = run('sync', args.server, gid)
        check(open(sav, 'rb').read() == new, 'server change downloaded')
        os.remove(sav)
        rc, out = run('sync', args.server, gid)
        data, _ = server_get()
        check(data is None, 'local delete propagated (server tombstone)')

    shutil.rmtree(w, ignore_errors=True)
    print('FAILED' if fails else 'all passed', f'({fails} failures)')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
