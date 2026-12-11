#!/usr/bin/env python3
"""build_games.py - make the Game Boy / Game Boy Color game packages listed in
games.json.

For each game (or the slugs given):
  fetch    get the ROM from the author's own release (GitHub release or
           repository file, a zip from it, or the author's itch.io page) or
           build it from the author's source with RGBDS, into
           <slug>/content/game.gb|gbc (sha256 checked), and its licence
           into <slug>/LICENSE-game.txt
  capture  run the ROM in the engine's PC test harness
           (ports/gameboy/build/gbhost.exe; sh host/build_host.sh) with
           <slug>/capture.txt (scripted keys) -> <slug>/build/capture/
  art      media/ (icon, hero, logo, card, cover) and store/screenshots/
           (1920x1080) from those captures, with the shared emulated-games
           template games/emuart/gameart.py (per-game crops in games.json "art")
  pinjson  write <slug>/pin.json (engine-run game, "requires" gb or gbc)

    python games/gameboy/build_games.py [all|fetch|capture|art|pinjson] [slug...]

Then `pin package games/gameboy/<slug>` / `pin publish ...`. Needs Pillow,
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
ENGINE = os.path.join(SDK, 'ports', 'gameboy')
HOST = os.path.join(ENGINE, 'build', 'gbhost.exe' if os.name == 'nt' else 'gbhost')
PAR = 1               # the LCD has square pixels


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
def rom_name(g):
    return 'content/game.' + g['format']


def build_rom(g):
    """Build a ROM from the author's source at a fixed commit. rom_build:
    {"source_tar": url, "patches": [[file regex, regex, replacement], ...]
    (old-syntax fixes for the pinned assembler), "cmds": [[tool, args...],
    ...], "out": file}. Tools are RGBDS programs looked up in $RGBDS (a
    folder) or on PATH; the result must match rom_sha256."""
    import io, re, shutil, tarfile, tempfile
    b = g['rom_build']
    tmp = tempfile.mkdtemp(prefix='gbsrc-')
    tarfile.open(fileobj=io.BytesIO(get(b['source_tar'])), mode='r:gz').extractall(tmp, filter='data')
    src = os.path.join(tmp, os.listdir(tmp)[0])
    for f, rx, rp in b.get('patches', []):
        for p in [os.path.join(src, x) for x in os.listdir(src) if re.fullmatch(f, x)]:
            t = open(p, encoding='latin-1', newline='').read()
            open(p, 'w', encoding='latin-1', newline='').write(re.sub(rx, rp, t, flags=re.M))
    tooldir = os.environ.get('RGBDS', '')
    for cmd in b['cmds']:
        exe = os.path.join(tooldir, cmd[0]) if tooldir else (shutil.which(cmd[0]) or cmd[0])
        r = subprocess.run([exe] + cmd[1:], cwd=src, capture_output=True, text=True)
        if r.returncode:
            sys.exit(f'{g["slug"]}: {cmd[0]} failed:\n{r.stdout}\n{r.stderr}')
    data = open(os.path.join(src, b['out']), 'rb').read()
    shutil.rmtree(tmp, ignore_errors=True)
    return data


def itch_download(page, index=0):
    """A free download from the author's itch.io page (the same requests as
    its Download button)."""
    import http.cookiejar, re, urllib.parse
    op = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))
    op.addheaders = [('User-Agent', 'pinstant-build/1.0')]
    tok = lambda h: re.search(r'csrf_token" value="([^"]+)', h).group(1)
    post = lambda u, t: json.loads(op.open(u, urllib.parse.urlencode({'csrf_token': t}).encode()).read())
    h = op.open(page).read().decode()
    dl = post(page + '/download_url', tok(h))['url']
    h = op.open(dl).read().decode()
    ids = re.findall(r'data-upload_id="(\d+)"', h)
    for attempt in range(4):
        r = post(f'{page}/file/{ids[index]}?source=game_download', tok(h))
        if 'url' in r:
            return op.open(r['url']).read()
        import time
        time.sleep(3)                            # the first request after the download page is sometimes refused
        h = op.open(dl).read().decode()
    sys.exit(f'itch.io download failed: {r}')


def fetch(g):
    import io, zipfile
    os.makedirs(gdir(g, 'content'), exist_ok=True)
    rom = gdir(g, rom_name(g))
    if os.path.isfile(rom):
        data = open(rom, 'rb').read()
    elif 'rom_build' in g:
        data = build_rom(g)
    elif 'rom_itch' in g:
        z = zipfile.ZipFile(io.BytesIO(itch_download(g['rom_itch']['page'], g['rom_itch'].get('upload', 0))))
        data = z.read(g['rom_itch']['member'])
    elif 'rom_zip' in g:
        data = zipfile.ZipFile(io.BytesIO(get(g['rom_zip']['url']))).read(g['rom_zip']['member'])
    else:
        data = get(g['rom_url'])
    h = hashlib.sha256(data).hexdigest()
    if h != g['rom_sha256']:
        sys.exit(f'{g["slug"]}: sha256 {h} != {g["rom_sha256"]}')
    open(rom, 'wb').write(data)
    lic = gdir(g, 'LICENSE-game.txt')
    if not os.path.isfile(lic):
        raws = g['license_raw'] if isinstance(g['license_raw'], list) else [g['license_raw']]
        parts = [g['license_notice'].encode()] if g.get('license_notice') else []
        open(lic, 'wb').write(b'\n\n'.join(parts + [get(u).rstrip() for u in raws]) + b'\n')
    print(f'fetch: {g["slug"]}: {len(data)} bytes, sha256 ok')


# ------------------------------------------------------------------ capture
def default_script(g):
    """Title at 4 s, Start (Enter) then A (X) to get past menus, then wander
    and press A; screenshots. HID: Enter 28, X 1b, arrows 4f/50/51/52."""
    L = ['raw 4000 title', 'shot 4000 shot0']
    presses = g.get('start_presses', [[4500, 'enter'], [6000, 'a'], [7000, 'a']])
    for t, k in presses:
        hid = {'enter': 0x28, 'a': 0x1b, 'b': 0x1d, 'select': 0x2b}[k]
        L += [f'key {t} {hid:x} 1', f'key {t + 120} {hid:x} 0']
    keys = [0x4F, 0x52, 0x50, 0x51]
    t = 8000
    n = 0
    while t < 30000:
        k = keys[n % 4]
        L += [f'key {t} {k:x} 1', f'key {t + 300} {k:x} 0']
        if n % 2 == 0:
            L += [f'key {t + 400} 1b 1', f'key {t + 500} 1b 0']
        t += 700
        n += 1
    for i, ms in enumerate((10000, 14000, 18000, 23000, 29000)):
        L += [f'shot {ms} shot{i + 1}', f'raw {ms} play{i + 1}']
    L.sort(key=lambda l: int(l.split()[1]))
    L.append('end 30100')
    return '\n'.join(L) + '\n'


def capture(g):
    if not os.path.isfile(HOST):
        sys.exit(f'no host harness {HOST}: run sh host/build_host.sh in ports/gameboy')
    sc = gdir(g, 'capture.txt')
    if not os.path.isfile(sc):
        open(sc, 'w', newline='\n').write(default_script(g))
    out = gdir(g, 'build', 'capture')
    os.makedirs(out, exist_ok=True)
    for f in os.listdir(out):
        os.remove(os.path.join(out, f))
    r = subprocess.run([HOST, gdir(g, rom_name(g)), out, sc], capture_output=True, text=True)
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
    gameart.render(title, plays, gdir(g, 'media'), g['title'], g['format'], PAR, pick)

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
        'requires': {'format': g['format']}, 'content': [rom_name(g)],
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
