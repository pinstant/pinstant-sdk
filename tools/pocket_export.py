#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Export one trusted Store package to a mounted R40 HOME, PC boot volume or staging folder."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import tarfile
import zstandard
import tempfile
import urllib.parse
import urllib.request
import profiles

FORMATS = {'nes':'nes','gb':'gb','gbc':'gbc','atari2600':'a26','megadrive':'md','snes':'sfc'}


def export(package, home, checksum, profile=None, game=None, version=None):
    if hashlib.sha256(package.read_bytes()).hexdigest() != checksum.lower():
        raise ValueError('store checksum mismatch')
    files = {}
    size = 0
    with package.open('rb') as src, zstandard.ZstdDecompressor(max_window_size=128 << 20).stream_reader(src) as stream:
        with tarfile.open(fileobj=stream,mode='r|') as archive:
            for member in archive:
                if member.isdir():
                    continue
                size += member.size
                if (not member.isfile() or member.name in files or size > 128 << 20
                        or member.size < 0 or len(files) >= 4096):
                    raise ValueError('invalid or oversized package')
                files[member.name] = archive.extractfile(member).read()
    m = json.loads(files['manifest.json'])
    if game is not None and (m.get('id'), m.get('version')) != (game, version):
        raise ValueError('package does not match the requested game and version')
    profile = profile or ('pc64' if m.get('profile') == 'pc64' else 'r40')
    target = profiles.registry()[profile]
    if target['delivery'] != 'export':
        raise ValueError('target does not support removable media export')
    if m.get('entry'):
        if target['backend'] != 'pocket-v1':
            raise ValueError('native executable incompatible with target')
        if m.get('profile') != 'r40' or m['entry'] != 'game.r40':
            raise ValueError('native executable needs an R40 build')
        key, name, ext, folder = m['entry'], m['module'], 'r40', home/'pinstant'
        if not re.fullmatch('[a-z][a-z0-9_-]{0,22}', name):
            raise ValueError('invalid module ID')
        raw = files[key]
        if (raw[:8]!=b'R40ARMv1' or raw[24:48].rstrip(bytes(1))!=name.encode() or
                hashlib.sha256(raw[:96]+raw[128:]).digest()!=raw[96:128]):
            raise ValueError('invalid R40 module')
    else:
        if (m.get('type', 'game') != 'game' or m['requires']['format'] not in target['formats']
                or m['requires'].get('format_api', 1) != 1):
            raise ValueError('unsupported cartridge for this target')
        ext = FORMATS[m['requires']['format']]
        key, = m['content']
        folder = home/'roms'/ext
        name = m['id']
        extensions = ('.bin','.md','.gen') if ext=='md' else ('.'+ext,)
        if not re.fullmatch('[a-z0-9][a-z0-9_.-]{0,118}',name) or not key.lower().endswith(extensions):
            raise ValueError('invalid game ID or cartridge extension')
    raw = files[key]
    record, = [r for r in m['files'] if r['path']==key]
    if (not 0 < len(raw) <= (8 << 20) or len(raw)!=record['size'] or
            hashlib.sha256(raw).hexdigest()!=record['sha256']):
        raise ValueError('invalid payload')
    target = folder/(name+'.'+ext)
    if home.resolve() not in target.resolve().parents or target.is_symlink():
        raise ValueError('invalid destination')
    folder.mkdir(parents=True,exist_ok=True)
    with target.open('xb') as out:
        out.write(raw)
    return target


def from_store(server, game, profile, home):
    if not re.fullmatch('[a-z0-9][a-z0-9_.-]{0,118}', game):
        raise ValueError('invalid game ID')
    if profiles.registry().get(profile, {}).get('delivery') != 'export':
        raise ValueError('choose a removable media profile')
    base = urllib.parse.urlsplit(server)
    if base.scheme != 'https' and not (base.scheme == 'http' and base.hostname in ('localhost', '127.0.0.1', '::1')):
        raise ValueError('use a trusted HTTPS Store')
    url = server.rstrip('/') + '/api/v1/games/' + game + '/update?from=0'
    headers = {'X-Pinstant-Profile': profile}
    with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=20) as response:
        plan = json.loads(response.read(1 << 20))
    if plan.get('profile') != profile or plan.get('id') != game:
        raise ValueError('Store did not select the requested game and hardware')
    full = plan['full']
    if full['version'] != plan['latest'] or not 0 < full['size'] <= 128 << 20:
        raise ValueError('invalid package size or version')
    url = urllib.parse.urljoin(server, full['url'])
    pkg = urllib.parse.urlsplit(url)
    if (pkg.scheme, pkg.netloc) != (base.scheme, base.netloc):
        raise ValueError('unexpected package origin')
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'game.tar.zst'
        with urllib.request.urlopen(urllib.request.Request(url, headers=headers), timeout=60) as r:
            data = r.read(full['size'] + 1)
        if len(data) != full['size']:
            raise ValueError('package size mismatch')
        path.write_bytes(data)
        return export(path, home, full['sha256'], profile, game, full['version'])


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('package', type=Path, nargs='?')
    parser.add_argument('home', type=Path)
    parser.add_argument('--sha256', help='full.sha256 from the trusted Store update plan')
    parser.add_argument('--profile', choices=[k for k,v in profiles.registry().items() if v['delivery']=='export'])
    parser.add_argument('--game', help='fetch this game ID from the Store')
    parser.add_argument('--server', default='https://pinstant.ezmuze.co.uk')
    args = parser.parse_args()
    try:
        if args.game:
            if args.package or args.sha256 or not args.profile:
                parser.error('use --game with --profile and a destination only')
            print(from_store(args.server, args.game, args.profile, args.home))
        elif args.package and args.sha256:
            print(export(args.package, args.home, args.sha256, args.profile))
        else:
            parser.error('supply a package and --sha256 or use --game and --profile')
    except (KeyError, OSError, ValueError, tarfile.TarError, zstandard.ZstdError) as exc:
        parser.error(str(exc))
