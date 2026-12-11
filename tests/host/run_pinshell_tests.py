#!/usr/bin/env python3
"""Host tests for libpinshell (pin_shell.h on libpinsys): installed apps and
their art from a fake card, store browse / detail / art / creators, a store
download + install, and the start of the device sign-in, against a live
marketplace.

    python tests/host/run_pinshell_tests.py [--server https://pinstant.ezmuze.co.uk]
                                            [--game org.pinstant.snake]

Needs: host clang and a built samples/hello (pin package samples/hello).
SPDX-License-Identifier: MIT
"""
import argparse, json, os, shutil, subprocess, sys, tempfile

SDK = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


# The selected test store as the card's default store, under an id
# of its own: an entry at the NAS address with the public store's id (or none)
# is migrated to https://pinstant.ezmuze.co.uk by libpinsys (the store moved).
DEV_STORE_ID = '00000000-0000-4000-8000-00000000d3e5'


def dev_store(card, url):
    os.makedirs(os.path.join(card, 'pinstant', 'system'), exist_ok=True)
    json.dump([{'id': DEV_STORE_ID, 'name': 'Pinstant Store', 'url': url, 'enabled': True, 'added': 1, 'account': None}],
              open(os.path.join(card, 'pinstant', 'system', 'stores.json'), 'w'))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--server', default='https://pinstant.ezmuze.co.uk')
    ap.add_argument('--game', default='org.pinstant.snake', help='a small maintained public game on the server')
    args = ap.parse_args()
    hello = os.path.join(SDK, 'samples', 'hello', 'build', 'pkg')
    if not os.path.isfile(os.path.join(hello, 'manifest.json')):
        sys.exit('build samples/hello first (pin package samples/hello)')
    w = tempfile.mkdtemp(prefix='pinshell-')
    exe = os.path.join(w, 'pinshell_test.exe')
    from run_https_tests import build
    exe = build(os.path.join(SDK, 'tests', 'host', 'test_pinshell.c'), 'pinshell_live', shell=True)
    card = os.path.join(w, 'card')
    shutil.copytree(hello, os.path.join(card, 'pinstant', 'games', 'com.pinstant.sample.hello'))
    json.dump({'server': args.server}, open(os.path.join(card, 'pinstant', 'account.json'), 'w'))
    dev_store(card, args.server)
    fails = 0
    for cmd in (['apps'], ['store', args.game], ['get', args.game], ['signin']):
        print(' '.join(cmd))
        r = subprocess.run([exe, card] + cmd, capture_output=True, text=True)
        print(r.stdout.rstrip())
        if r.returncode:
            fails += 1
            print(r.stderr.strip()[-2000:])
    # engines (6d) + systems/tags (6e) on their own card
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    from engine_card import make_engine_card
    ecard = os.path.join(w, 'engcard')
    make_engine_card(ecard, hello)
    json.dump({'server': args.server}, open(os.path.join(ecard, 'pinstant', 'account.json'), 'w'))
    dev_store(ecard, args.server)
    print('engines')
    r = subprocess.run([exe, ecard, 'engines'], capture_output=True, text=True)
    print(r.stdout.rstrip())
    if r.returncode:
        fails += 1
        print(r.stderr.strip()[-2000:])
    # dashboard versions + remote tools (0.7, ABI rc5): a system drive
    sysd = os.path.join(w, 'sysdrive', 'system')
    vcard = os.path.join(w, 'vcard')
    os.makedirs(os.path.join(vcard, 'pinstant'))
    for v in (1, 2, 3):
        d = os.path.join(sysd, 'shells', 'com.pinstant.test.shell', str(v))
        os.makedirs(d)
        m = {'id': 'com.pinstant.test.shell', 'version': v, 'type': 'shell'}
        if v > 1:
            m['version_name'] = f'1.{v}'
        json.dump(m, open(os.path.join(d, 'manifest.json'), 'w'))
        if v == 2:                                  # sizes: files in subfolders count too
            os.makedirs(os.path.join(d, 'data', 'deep'))
            open(os.path.join(d, 'data', 'deep', 'blob.bin'), 'wb').write(b'x' * 1000)
        if v == 3:
            json.dump(m, open(os.path.join(vcard, 'manifest.json'), 'w'))
    json.dump({'shell': 'com.pinstant.test.shell', 'version': 'latest', 'pinned': False},
              open(os.path.join(sysd, 'shell.json'), 'w'))
    print('system')
    r = subprocess.run([exe, vcard, 'system'], capture_output=True, text=True, env=dict(os.environ, PINHOST_SYS=sysd))
    print(r.stdout.rstrip())
    sj = json.load(open(os.path.join(sysd, 'shell.json')))
    # (0.7.1: the C test ends by pinning 2, to check that removing it is refused)
    if r.returncode or sj != {'shell': 'com.pinstant.test.shell', 'version': 2, 'pinned': True}:
        fails += 1
        print('shell.json', sj, r.stderr.strip()[-2000:])
    # several stores (7a): the live store, a local fake store, an offline one
    from fake_store import FakeStore, build_fake_packages, STORE_ID
    fs = FakeStore({'org.fake.hello': build_fake_packages(hello, w)},
                   extra_games=[{'id': args.game, 'title': 'Shared fixture (fake copy)', 'latest_version': 1,
                                 'type': 'game', 'category': 'Fake'}]).start()
    scard = os.path.join(w, 'storecard')
    shutil.copytree(hello, os.path.join(scard, 'pinstant', 'games', 'com.pinstant.sample.hello'))
    os.makedirs(os.path.join(scard, 'pinstant', 'system'))
    json.dump([{'id': DEV_STORE_ID, 'name': 'Pinstant Store', 'url': args.server, 'enabled': True, 'added': 1, 'account': None},
               {'id': STORE_ID, 'name': 'Fake Store', 'url': fs.url, 'enabled': True, 'added': 2, 'account': None},
               {'id': 'offline-store', 'name': 'Offline', 'url': 'http://127.0.0.1:9', 'enabled': True, 'added': 3, 'account': None}],
              open(os.path.join(scard, 'pinstant', 'system', 'stores.json'), 'w'))
    print('stores')
    r = subprocess.run([exe, scard, 'stores', fs.url, args.game], capture_output=True, text=True)
    print(r.stdout.rstrip())
    fs.stop()
    if r.returncode:
        fails += 1
        print(r.stderr.strip()[-2000:])
    shutil.rmtree(w, ignore_errors=True)
    print('FAILED' if fails else 'all passed', f'({fails} failing groups)')
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
