#!/usr/bin/env python3
"""build_games.py - make the Atari 2600 game packages listed in games.json.

For each game (or the slugs given):
  fetch    download the ROM from the author's repository into
           <slug>/content/game.a26 (sha256 checked) and its licence into
           <slug>/LICENSE-game.txt
  capture  run the ROM in the engine's PC test harness
           (ports/atari2600/build/a26host.exe; sh host/build_host.sh) with
           <slug>/capture.txt (scripted keys) -> <slug>/build/capture/
  art      media/ (icon, hero, logo, card, cover) and store/screenshots/
           (1920x1080) from those captures, with the shared emulated-games
           template games/emuart/gameart.py (per-game crops in games.json "art")
  pinjson  write <slug>/pin.json (engine-run game, "requires" atari2600)

    python games/atari2600/build_games.py [all|fetch|capture|art|pinjson] [slug...]

Then `pin package games/atari2600/<slug>` / `pin publish ...`. Needs Pillow,
numpy and the host harness. Committed: this script, games.json, the
capture scripts and pin.json files; NOT committed: content/ (ROMs),
media/, store/, build/, dist/ (see .gitignore).

SPDX-License-Identifier: MIT
"""
import hashlib
import json
import os
import subprocess
import sys
import urllib.request

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
SDK = os.path.dirname(os.path.dirname(HERE))
ENGINE = os.path.join(SDK, 'ports', 'atari2600')
HOST = os.path.join(ENGINE, 'build', 'a26host.exe' if os.name == 'nt' else 'a26host')
PAR = 12 / 7          # NTSC TIA pixel width / scan line height


def games(slugs):
    d = json.load(open(os.path.join(HERE, 'games.json'), encoding='utf-8'))['games']
    return [g for g in d if not slugs or g['slug'] in slugs]


def gdir(g, *p):
    return os.path.join(HERE, g['slug'], *p)


def get(url):
    req = urllib.request.Request(url, headers={'User-Agent': 'pinstant-build/1.0'})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


# ------------------------------------------------------------------ fetch
def build_rom(g):
    """Assemble a ROM from the author's source at a fixed commit with dasm
    (DASM env var or dasm on PATH); the result must match rom_sha256."""
    import io, shutil, tarfile, tempfile
    b = g['rom_build']
    tmp = tempfile.mkdtemp(prefix='a26src-')
    tarfile.open(fileobj=io.BytesIO(get(b['source_tar'])), mode='r:gz').extractall(tmp, filter='data')
    src = os.path.join(tmp, os.listdir(tmp)[0])
    dasm = os.environ.get('DASM') or shutil.which('dasm') or 'dasm'
    out = os.path.join(src, 'rom.bin')
    r = subprocess.run([dasm] + b['cmd'] + ['-o' + out], cwd=src, capture_output=True, text=True)
    if r.returncode or not os.path.isfile(out):
        sys.exit(f'{g["slug"]}: dasm failed:\n{r.stdout}\n{r.stderr}')
    data = open(out, 'rb').read()
    shutil.rmtree(tmp, ignore_errors=True)
    return data


def fetch(g):
    os.makedirs(gdir(g, 'content'), exist_ok=True)
    rom = gdir(g, 'content', 'game.a26')
    if os.path.isfile(rom):
        data = open(rom, 'rb').read()
    elif 'rom_build' in g:
        data = build_rom(g)
    else:
        data = get(g['rom_url'])
    h = hashlib.sha256(data).hexdigest()
    if h != g['rom_sha256']:
        sys.exit(f'{g["slug"]}: sha256 {h} != {g["rom_sha256"]} ({g.get("rom_url") or g["rom_build"]["source_tar"]})')
    open(rom, 'wb').write(data)
    lic = gdir(g, 'LICENSE-game.txt')
    if not os.path.isfile(lic):
        raws = g['license_raw'] if isinstance(g['license_raw'], list) else [g['license_raw']]
        open(lic, 'wb').write(b'\n\n'.join(get(u).rstrip() for u in raws) + b'\n')
    print(f'fetch: {g["slug"]}: {len(data)} bytes, sha256 ok')


# ------------------------------------------------------------------ capture
def default_script(g):
    """Title at 2.5 s, start the game, then wander and fire; screenshots."""
    L = ['raw 2500 title', 'shot 2500 shot0']
    t = 3000
    if g.get('start') == 'reset':
        L += [f'key {t} 28 1', f'key {t + 150} 28 0']
    else:
        L += [f'key {t} 2c 1', f'key {t + 150} 2c 0']
    keys = [0x4F, 0x52, 0x50, 0x51]
    t = 4000
    n = 0
    while t < 30000:
        k = keys[n % 4]
        L += [f'key {t} {k:x} 1', f'key {t + 350} {k:x} 0']
        if n % 2 == 0:
            L += [f'key {t + 100} 2c 1', f'key {t + 220} 2c 0']
        t += 600
        n += 1
    for i, ms in enumerate((7000, 12000, 17000, 23000, 29000)):
        L += [f'shot {ms} shot{i + 1}', f'raw {ms} play{i + 1}']
    L.sort(key=lambda l: int(l.split()[1]))
    L.append('end 30100')
    return '\n'.join(L) + '\n'


def capture(g):
    if not os.path.isfile(HOST):
        sys.exit(f'no host harness {HOST}: run sh host/build_host.sh in ports/atari2600')
    sc = gdir(g, 'capture.txt')
    if not os.path.isfile(sc):
        open(sc, 'w', newline='\n').write(default_script(g))
    out = gdir(g, 'build', 'capture')
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        os.remove(os.path.join(out, f))
    r = subprocess.run([HOST, gdir(g, 'content', 'game.a26'), out, sc], capture_output=True, text=True)
    if r.returncode:
        sys.exit(f'{g["slug"]}: harness failed:\n{r.stdout}\n{r.stderr}')
    for f in os.listdir(out):
        if f.endswith('.ppm'):
            Image.open(os.path.join(out, f)).save(os.path.join(out, f[:-4] + '.png'))
            os.remove(os.path.join(out, f))
    print(f'capture: {g["slug"]}: ' + ' '.join(sorted(os.listdir(out))))


# ------------------------------------------------------------------ art
def art(g):
    """Store art from the shared emulated-games template (games/emuart)."""
    sys.path.insert(0, os.path.join(SDK, 'games', 'emuart'))
    import gameart
    cap = gdir(g, 'build', 'capture')
    title = Image.open(os.path.join(cap, 'title.png')).convert('RGB')
    plays = [Image.open(os.path.join(cap, f'play{i}.png')).convert('RGB') for i in range(1, 6)
             if os.path.isfile(os.path.join(cap, f'play{i}.png'))]
    pick = g.get('art', {})
    gameart.render(title, plays, gdir(g, 'media'), g['title'], 'atari2600', PAR, pick)

    # store screenshots: the engine's own 1920x1080 output
    ss = gdir(g, 'store', 'screenshots')
    os.makedirs(ss, exist_ok=True)
    for f in os.listdir(ss):
        os.remove(os.path.join(ss, f))
    shots = sorted(f for f in os.listdir(cap) if f.startswith('shot'))
    use = pick.get('screenshots', list(range(len(shots))))
    for n, i in enumerate(use):
        Image.open(os.path.join(cap, shots[i])).convert('RGB').save(os.path.join(ss, f'{n + 1:02d}.png'))
    print(f'art: {g["slug"]}: media + {len(use)} screenshots')


# ------------------------------------------------------------------ pin.json
def pinjson(g):
    links = [{'type': 'source', 'url': g['source_url']}, {'type': 'website', 'url': g['source_url']},
             {'type': 'license', 'url': g['license_url']}]
    m = {
        'id': g['id'], 'type': 'game', 'title': g['title'], 'version': g.get('version', 1),
        'version_name': g.get('version_name', '1.0'),
        'creator': {'id': g['creator']['id'], 'name': g['creator']['name']},
        'category': g['category'], 'age_rating': {'system': 'PEGI', 'value': g['age']},
        'description': g['description'], 'license': g['license'], 'links': links, 'tags': g['tags'],
        'requires': {'format': 'atari2600'}, 'content': ['content/game.a26'],
        'media': {k: f'media/{k}.png' for k in ('icon', 'hero', 'logo', 'card', 'cover')},
    }
    proj = {'sdk': '1.0.0', 'manifest': m,
            'build': {'data': [{'from': 'content', 'to': 'content'}], 'licenses': ['LICENSE-game.txt']}}
    open(gdir(g, 'pin.json'), 'w', newline='\n').write(json.dumps(proj, indent=2, ensure_ascii=False) + '\n')
    print(f'pinjson: {g["slug"]}')


def main():
    a = sys.argv[1:]
    step = a[0] if a and a[0] in ('all', 'fetch', 'capture', 'art', 'pinjson') else 'all'
    slugs = a[1:] if a and a[0] == step else a
    for g in games(slugs):
        for name, fn in (('fetch', fetch), ('capture', capture), ('art', art), ('pinjson', pinjson)):
            if step in ('all', name):
                fn(g)


if __name__ == '__main__':
    main()
