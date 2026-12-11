#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The Pinstant SDK authors
"""Store bridges through the real shell code (docs/store-bridge.md).

    python tests/host/run_shell_bridge_tests.py

The folder bridge, end to end, on a PC: the bridge package is installed from
a (fake, local) default store by libpinshell + libpinsys exactly as on a
console; its store entry appears; its items are browsed through the
"bridge://" scheme handler; one is prepared, downloaded, verified and
installed; an update is found and installed; the bridge is removed and its
entry and cache go. Also: the installer's rules, a script's own HTTP request
started from inside http_poll(), offline use, a failing script, the update
check cadence, and that a store is only told about what came from it.

Needs: host clang (Windows, like the other host tests), Python 3 with
zstandard (or the zstd tool), and a built samples/hello (pin package
samples/hello) for the stand-in packages. No console, no network.
"""
import hashlib, json, os, shutil, subprocess, sys, tarfile, tempfile, threading

H = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(os.path.dirname(H))
sys.path.insert(0, H)
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinpkg'))
sys.path.insert(0, os.path.join(SDK, 'tools', 'pinbridge'))
import pinpkg                                   # noqa: E402
import run_https_tests                          # noqa: E402
from fake_store import FakeStore, build_fake_packages, STORE_ID, TOKEN   # noqa: E402
from run_bridge_tests import start_source       # noqa: E402

BRIDGE = 'org.pinstant.bridge.folder'
PROBE = 'org.pinstant.test.bridge.probe'
fails = 0


def check(cond, what):
    global fails
    print(f"  {'ok  ' if cond else 'FAIL'} {what}")
    if not cond:
        fails += 1
    return cond


def raw_package(out_dir, manifest, files):
    """A package exactly as given: no validation (the installer is what is tested)."""
    os.makedirs(out_dir, exist_ok=True)
    m = dict(manifest)
    m['files'] = [{'path': p, 'size': len(d), 'sha256': hashlib.sha256(d).hexdigest()} for p, d in files]
    mj = (json.dumps(m, indent=1) + '\n').encode()
    name = f'{m["id"]}-{m["version"]}-{hashlib.sha256(mj).hexdigest()[:6]}'
    tar = os.path.join(out_dir, name + '.tar')
    import io
    with tarfile.open(tar, 'w', format=tarfile.USTAR_FORMAT) as tf:
        for rel, data in [('manifest.json', mj)] + list(files):
            ti = tarfile.TarInfo(rel)
            ti.size = len(data)
            tf.addfile(ti, io.BytesIO(data))
    pkg = os.path.join(out_dir, name + '.tar.zst')
    pinpkg.zstd_compress(tar, pkg)
    os.remove(tar)
    return pkg


def stores_json(card, url, token=None, more=()):
    os.makedirs(os.path.join(card, 'pinstant', 'system'), exist_ok=True)
    acct = {'username': 'tester', 'display': 'Tester', 'token': token} if token else None
    rows = [{'id': STORE_ID, 'name': 'Default Store', 'url': url, 'enabled': True, 'added': 1, 'account': acct}] + list(more)
    json.dump(rows, open(os.path.join(card, 'pinstant', 'system', 'stores.json'), 'w'))


class Shell:
    def __init__(self, exe, card):
        self.exe, self.card = exe, card

    def run(self, *args, timeout=180, quiet=False):
        r = subprocess.run([self.exe, self.card] + [str(a) for a in args], capture_output=True, text=True, timeout=timeout,
                           encoding='utf-8', errors='replace')
        if not quiet:
            for ln in r.stdout.rstrip().splitlines():
                if not ln.startswith('ITEM '):
                    print('  ' + ln)
        if not quiet:                       # which step of a bridge took longest (measurement)
            for ln in r.stderr.splitlines():
                if 'bridge: closed' in ln and 'longest build step 0 us' not in ln:
                    print('    ' + ln.split('bridge: closed', 1)[1].strip())
        global fails
        if r.returncode:
            fails += 1
            print('  FAIL the test program returned', r.returncode)
            print('    ' + r.stderr.strip()[-1500:].replace('\n', '\n    '))
        return r.stdout


def mentions(log, needle):
    return [e for e in log if needle in e['path'] or needle in (e.get('body') or '')]


def main():
    hello = os.path.join(SDK, 'samples', 'hello', 'build', 'pkg')
    if not os.path.isfile(os.path.join(hello, 'manifest.json')):
        sys.exit('build samples/hello first (pin package samples/hello)')
    tmp = tempfile.mkdtemp(prefix='pin-shell-bridge-')
    print('building the shell test program (libpinshell + libpinsys + libpinbridge + libpinlua + mbedTLS)')
    run_https_tests.FLAGS += ['-DPIN_SHELL_BRIDGE_TEST_UNSAFE=1', '-DSB_IDLE_MS=3000']
    exe = run_https_tests.build(os.path.join(H, 'test_shell_bridge.c'), 'shell_bridge', shell=True)

    # the bridge package, built by the SDK tool as a developer would
    r = subprocess.run([sys.executable, os.path.join(SDK, 'tools', 'pin.py'), 'package', os.path.join(SDK, 'apps', 'bridges', 'folder'),
                        '-o', os.path.join(tmp, 'dist')], capture_output=True, text=True)
    bpkg = os.path.join(tmp, 'dist', f'{BRIDGE}-1.tar.zst')
    if not check(r.returncode == 0 and os.path.isfile(bpkg), '`pin package` on a bridge folder builds a type "bridge" package'):
        print(r.stdout[-800:], r.stderr[-800:])
        return 1
    print(f'    {os.path.getsize(bpkg)} bytes')

    default = FakeStore({BRIDGE: [(1, bpkg)], 'org.fake.hello': build_fake_packages(hello, os.path.join(tmp, 'd'))})
    default.summary = (lambda orig: lambda gid: dict(orig(gid), type='bridge' if gid == BRIDGE else 'game'))(default.summary)
    default.start()
    alt = FakeStore({'org.alt.game': build_fake_packages(hello, os.path.join(tmp, 'a'), gid='org.alt.game')}).start()
    card = os.path.join(tmp, 'card')
    stores_json(card, default.url)
    sh = Shell(exe, card)
    folder = os.path.join(card, 'pinstant', 'bridge-folders', BRIDGE, 'games')

    print('1. the address')
    sh.run('scheme')

    print('2. install the folder bridge from the default store')
    sh.run('install', BRIDGE)
    man = json.load(open(os.path.join(card, 'pinstant', 'games', BRIDGE, 'manifest.json')))
    check(man.get('type') == 'bridge' and 'entry' not in man and sorted(os.listdir(os.path.join(card, 'pinstant', 'games', BRIDGE))) == ['bridge.lua', 'manifest.json', 'media'],
          'on the card it is the script, the manifest and its art, nothing else')
    rows = json.load(open(os.path.join(card, 'pinstant', 'system', 'stores.json')))
    check(len(rows) == 2 and rows[1]['url'] == f'bridge://{BRIDGE}' and rows[1]['account'] is None, f'stores.json has the entry: {rows[1]["url"] if len(rows) > 1 else rows}')

    print('3. browse it (the folder is made on first use; games are then copied in)')
    sh.run('browse', BRIDGE, 0)
    if not check(os.path.isdir(folder), f'the bridge\'s folder exists on the card: pinstant/bridge-folders/{BRIDGE}/games'):
        return 1
    open(os.path.join(folder, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes(range(256)) * 96)
    open(os.path.join(folder, 'beta_test.gb'), 'wb').write(bytes((i * 7) & 255 for i in range(32768)))
    open(os.path.join(folder, 'Gamma (v2).gba'), 'wb').write(bytes((i * 13 + 5) & 255 for i in range(200000)))
    open(os.path.join(folder, 'readme.txt'), 'w').write('not a game')
    sh.run('browse', BRIDGE, 3, 'Alpha Test')

    print('4. install an item: prepare, download, verify, install, origin record')
    n_default = len(default.log)
    out = sh.run('get', BRIDGE, 'Alpha Test')
    item = next((ln.split()[1] for ln in out.splitlines() if ln.startswith('ITEM ')), None)
    v1 = next((int(ln.split()[2]) for ln in out.splitlines() if ln.startswith('ITEM ')), 0)
    if not check(bool(item), 'the test program reported the installed item'):
        return 1
    inst = os.path.join(card, 'pinstant', 'games', item)
    gm = json.load(open(os.path.join(inst, 'manifest.json'), encoding='utf-8'))
    content = os.path.join(inst, *gm['content'][0].split('/'))
    check(open(content, 'rb').read() == open(os.path.join(folder, 'Alpha Test.nes'), 'rb').read(), 'the installed content file is the source file, byte for byte')
    check('entry' not in gm and 'permissions' not in gm and gm['requires']['format'] == 'nes', 'its manifest is an engine-run game: no entry, no permissions')
    o = json.load(open(inst + '.origin.json'))
    check(o['url'] == f'bridge://{BRIDGE}', f'{item}.origin.json = {o}')
    check(not mentions(default.log[n_default:], item), 'the default store saw nothing of it')

    print('5. an update: the source file changes, the bridged game follows')
    open(os.path.join(folder, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes(reversed(range(256))) * 96)
    os.utime(os.path.join(folder, 'Alpha Test.nes'), (2_000_000_000, 2_000_000_000))
    out = sh.run('update', BRIDGE, 'Alpha Test')
    check(open(content, 'rb').read() == open(os.path.join(folder, 'Alpha Test.nes'), 'rb').read(), 'the installed content is the new file')

    print('5a. the category row follows the store being browsed')
    sh.run('cats', BRIDGE, 'NES,Game Boy,Game Boy Advance', 'Fake')

    print('5b. an automatic update: the source changes again, the idle updater follows by itself')
    check_file = os.path.join(card, 'pinstant', 'system', 'bridges', BRIDGE + '.check.json')
    os.path.exists(check_file) and os.remove(check_file)
    open(os.path.join(folder, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes((i * 3) & 255 for i in range(256)) * 96)
    os.utime(os.path.join(folder, 'Alpha Test.nes'), (2_100_000_000, 2_100_000_000))
    n_default = len(default.log)
    sh.run('auto', BRIDGE, item)
    check(open(content, 'rb').read() == open(os.path.join(folder, 'Alpha Test.nes'), 'rb').read(), 'the installed content is the newest file, byte for byte')
    gm2 = json.load(open(os.path.join(inst, 'manifest.json'), encoding='utf-8'))
    check('entry' not in gm2 and 'permissions' not in gm2 and gm2['requires']['format'] == 'nes', 'its manifest is still an engine-run game')
    check(json.load(open(inst + '.origin.json'))['url'] == f'bridge://{BRIDGE}', 'its origin record is unchanged')
    check(not mentions(default.log[n_default:], item), 'the default store saw nothing of it')
    check(os.path.isfile(check_file), 'the time of the check was written to the card')

    print('5c. the same after the bridge\'s cache was cleared (the installed manifest stands in for the cached one)')
    shutil.rmtree(os.path.join(card, 'pinstant', 'cache', 'bridge', BRIDGE), ignore_errors=True)
    os.remove(check_file)
    open(os.path.join(folder, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes((i * 5 + 1) & 255 for i in range(256)) * 96)
    os.utime(os.path.join(folder, 'Alpha Test.nes'), (2_110_000_000, 2_110_000_000))
    sh.run('auto', BRIDGE, item)
    check(open(content, 'rb').read() == open(os.path.join(folder, 'Alpha Test.nes'), 'rb').read(), 'the installed content is the newest file, byte for byte')

    print('5d. a check inside the waiting time does nothing (once a day per bridge)')
    open(os.path.join(folder, 'Alpha Test.nes'), 'wb').write(b'NES\x1a\x01\x01' + bytes(10) + bytes((i * 9 + 2) & 255 for i in range(256)) * 96)
    os.utime(os.path.join(folder, 'Alpha Test.nes'), (2_120_000_000, 2_120_000_000))
    sh.run('auto', BRIDGE, item, 'none')
    os.remove(check_file)
    sh.run('auto', BRIDGE, item)
    check(open(content, 'rb').read() == open(os.path.join(folder, 'Alpha Test.nes'), 'rb').read(), 'with the waiting time over it updates again')

    print('6. paging: 250 more files')
    for i in range(250):
        open(os.path.join(folder, f'Paged {i:03d}.gb'), 'wb').write(bytes([i & 255]) * 4096)
    sh.run('browse', BRIDGE, 253)

    print('7. with the network down (the folder bridge needs none)')
    sh.run('offline', BRIDGE, 253)

    print('8. open on demand, closed when idle')
    sh.run('idle', BRIDGE)

    print('9. update checks: once a day per bridge, less often while they fail')
    sh.run('cadence', BRIDGE)

    print('10. what the installer accepts')
    P = os.path.join(card, 'pinstant', 'cache', 'rules')
    rel = lambda p: os.path.relpath(p, card).replace(os.sep, '/')
    base = {'id': 'org.example.bridge.t', 'type': 'bridge', 'title': 'T', 'version': 1, 'version_name': '1',
            'bridge': {'api': 1, 'delivers': ['data'], 'formats': ['nes'], 'id_prefix': 'bridged.t', 'hosts': [], 'folders': ['games']}}
    lua = ('bridge.lua', b'function info() return {name="T"} end\n')

    def brule(what, want, m=None, files=(lua,), **kw):
        mm = json.loads(json.dumps(base))
        mm.update(m or {})
        mm['bridge'].update(kw)
        mm['title'] = what
        pkg = raw_package(P, mm, list(files))
        out = sh.run('rules', '-', rel(pkg), want, 'inbox', quiet=True)
        reason = next((ln.split(' -> ', 1)[1] for ln in out.splitlines() if ' -> ' in ln), '')
        check(' ok   ' in out or '  ok  ' in out, f'bridge package {what}: {"accepted" if want == "ok" else "refused"}  [{reason.strip()[:90]}]')

    brule('with an entry', 'refuse', m={'entry': 'game.elf'}, files=(lua, ('game.elf', b'\x7fELF')))
    brule('with a program file and no entry', 'refuse', files=(lua, ('helper.elf', b'\x7fELF')))
    brule('with permissions', 'refuse', m={'permissions': ['net']})
    brule('with a second script in a folder', 'refuse', files=(lua, ('lib/more.lua', b'x=1\n')))
    brule('that declares native output', 'refuse', delivers=['data', 'native'])
    brule('with no declared output', 'refuse', delivers=[])
    brule('with only its script and art', 'ok', files=(lua, ('media/icon.png', b'\x89PNG')))
    shutil.rmtree(os.path.join(card, 'pinstant', 'games', 'org.example.bridge.t'), ignore_errors=True)
    sh.run('browse', BRIDGE, 253, quiet=True)               # one run of the shell: the stray entry is tidied away

    game = {'id': 'bridged.folder.evil', 'title': 'x', 'version': 5, 'version_name': '5', 'requires': {'format': 'nes'}, 'content': ['content/a.nes']}
    rom = ('content/a.nes', b'NES\x1a' + bytes(100))

    def irule(what, want, m=None, files=(rom,), drop=()):
        mm = dict(game)
        mm.update(m or {})
        for k in drop:
            mm.pop(k, None)
        pkg = raw_package(P, mm, list(files))
        out = sh.run('rules', BRIDGE, rel(pkg), want, 'store', quiet=True)
        reason = next((ln.split(' -> ', 1)[1] for ln in out.splitlines() if ' -> ' in ln), '')
        check('  ok  ' in out, f'item from a bridge {what}: {"accepted" if want == "ok" else "refused"}  [{reason.strip()[:90]}]')

    irule('with an entry (a program)', 'refuse', m={'entry': 'game.elf'}, files=(rom, ('game.elf', b'\x7fELF')))
    irule('with a program file beside the content', 'refuse', files=(rom, ('game.elf', b'\x7fELF')))
    irule('with permissions', 'refuse', m={'permissions': ['net']})
    irule('of type engine', 'refuse', m={'type': 'engine', 'provides': {}})
    irule('of type app', 'refuse', m={'type': 'app'})
    irule('that is itself a bridge', 'refuse', m=dict(base, id='bridged.folder.evil'), drop=('requires', 'content'), files=(lua,))
    irule('whose id is outside the bridge\'s prefix', 'refuse', m={'id': 'org.pinstant.dashboard'})
    irule('whose id belongs to another bridge', 'refuse', m={'id': 'bridged.other.x'})
    irule('without a format', 'refuse', drop=('requires',))
    irule('that is engine-run data', 'ok')
    shutil.rmtree(os.path.join(card, 'pinstant', 'games', 'bridged.folder.evil'), ignore_errors=True)
    shutil.rmtree(P, ignore_errors=True)

    print('11. a script\'s own HTTP request, started from inside http_poll() (probe bridge, local source)')
    srv, port = start_source()
    pdir = os.path.join(card, 'pinstant', 'games', PROBE)
    os.makedirs(pdir)
    shutil.copyfile(os.path.join(H, 'bridge', 'probe', 'bridge.lua'), os.path.join(pdir, 'bridge.lua'))
    shutil.copyfile(os.path.join(H, 'bridge', 'probe', 'bridge.json'), os.path.join(pdir, 'manifest.json'))
    kv = os.path.join(card, 'pinstant', 'cache', 'bridge', PROBE, 'kv')
    os.makedirs(kv)
    open(os.path.join(kv, hashlib.sha256(b'port').hexdigest()[:32]), 'w').write(str(port))
    sh.run('nested', PROBE)
    srv.shutdown()
    shutil.rmtree(pdir)
    shutil.rmtree(os.path.join(card, 'pinstant', 'games', 'bridged.probe.url'), ignore_errors=True)
    for f in ('bridged.probe.url.origin.json',):
        p = os.path.join(card, 'pinstant', 'games', f)
        os.path.exists(p) and os.remove(p)

    print('12. a store is only told about what came from it')
    # the card now holds: the bridge (from the default store), a bridged game, plus
    # a game from another store and a copied (sideloaded) one
    rows = json.load(open(os.path.join(card, 'pinstant', 'system', 'stores.json')))
    rows = [r for r in rows if PROBE not in r['url']]
    rows[0]['account'] = {'username': 'tester', 'display': 'Tester', 'token': TOKEN}
    rows.append({'id': 'a17e0000-0000-4000-8000-000000000002', 'name': 'Other Store', 'url': alt.url, 'enabled': True, 'added': 2, 'account': None})
    json.dump(rows, open(os.path.join(card, 'pinstant', 'system', 'stores.json'), 'w'))
    side = 'com.example.copied'
    shutil.copytree(hello, os.path.join(card, 'pinstant', 'games', side))
    sm = json.load(open(os.path.join(card, 'pinstant', 'games', side, 'manifest.json')))
    sm['id'] = side
    json.dump(sm, open(os.path.join(card, 'pinstant', 'games', side, 'manifest.json'), 'w'))
    altg = os.path.join(card, 'pinstant', 'games', 'org.alt.game')
    shutil.copytree(hello, altg)
    am = json.load(open(os.path.join(altg, 'manifest.json')))
    am['id'] = 'org.alt.game'
    json.dump(am, open(os.path.join(altg, 'manifest.json'), 'w'))
    json.dump({'store_id': 'a17e0000-0000-4000-8000-000000000002', 'url': alt.url}, open(altg + '.origin.json', 'w'))
    default.log.clear()
    alt.log.clear()
    sh.run('privacy')
    hello_posts = [e for e in default.log if e['path'] == '/api/v1/console/hello']
    check(len(hello_posts) >= 1, f'the hello was sent to the default store ({len(hello_posts)} time(s))')
    if hello_posts:
        ids = [x['id'] for x in json.loads(hello_posts[-1]['body'])['installed']]
        print(f'    hello "installed": {ids}')
        check(ids == [BRIDGE], 'it lists only what was installed from the default store')
    for needle, what in ((item, 'the bridged game'), ('bridged.', 'any bridged id'), (side, 'the copied game'), ('org.alt.game', 'the other store\'s game')):
        hits = mentions(default.log, needle)
        check(not hits, f'no request to the default store mentions {what}' + (f': {hits[:2]}' if hits else ''))
    for needle, what in ((item, 'the bridged game'), (side, 'the copied game'), (BRIDGE, 'the bridge package')):
        hits = mentions(alt.log, needle)
        check(not hits, f'no request to the other store mentions {what}' + (f': {hits[:2]}' if hits else ''))
    check(any('org.alt.game' in e['path'] for e in alt.log), 'the other store is asked about its own game (the check can see requests)')
    print(f'    default store saw {len(default.log)} request(s): ' + ', '.join(sorted({e["path"].split("?")[0] for e in default.log})))

    print('13. a failing script')
    script = os.path.join(card, 'pinstant', 'games', BRIDGE, 'bridge.lua')
    good = open(script, 'rb').read()
    open(script, 'wb').write(good.replace(b'function list(', b'function list_was(') + b'\nfunction list(q) error("the site changed its pages") end\n')
    sh.run('broken', BRIDGE)
    open(script, 'wb').write(good)

    print('14. uninstall the bridge (the storage screen deletes the package folder)')
    cache = os.path.join(card, 'pinstant', 'cache', 'bridge', BRIDGE)
    check(os.path.isdir(cache) and any(f.endswith('.tar.zst') for f in os.listdir(os.path.join(cache, 'pkg'))), 'before: its cache holds a built package')
    shutil.rmtree(os.path.join(card, 'pinstant', 'games', BRIDGE))
    os.remove(os.path.join(card, 'pinstant', 'games', BRIDGE + '.origin.json'))
    default.log.clear()
    rows = [r for r in json.load(open(os.path.join(card, 'pinstant', 'system', 'stores.json'))) if r['url'] != alt.url]
    json.dump(rows, open(os.path.join(card, 'pinstant', 'system', 'stores.json'), 'w'))
    shutil.rmtree(altg); os.remove(altg + '.origin.json')
    sh.run('removed', BRIDGE, item)
    rows = json.load(open(os.path.join(card, 'pinstant', 'system', 'stores.json')))
    check(len(rows) == 1 and rows[0]['url'] == default.url, 'stores.json is back to the default store alone')
    check(not os.path.exists(cache), 'the cache folder is gone from the card')
    check(os.path.isdir(folder), 'the user\'s own game files are left alone')
    check(not mentions(default.log, 'bridged.'), 'the default store is still not asked about the bridged game')

    default.stop(); alt.stop()
    shutil.rmtree(tmp, ignore_errors=True)
    print('shell bridge tests: ' + ('all passed' if not fails else f'{fails} FAILED'))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
