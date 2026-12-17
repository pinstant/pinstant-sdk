"""Local PS101 profile integration for the shared pin CLI."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess
import zipfile
import zlib

SDK = Path(__file__).resolve().parents[1]
BOARD = SDK.parent/'kernel'/'ps101'
ENGINE = SDK/'ports'/'quake'


def build(project, manifest):
    if project.resolve() != BOARD.resolve():
        raise ValueError('Use the PS101 board project in this Pinstant checkout')
    cmd = ['bash', 'handheld/build.sh']
    if os.name == 'nt':
        cmd[:0] = ['wsl.exe', '-d', 'Ubuntu', '--exec']
    subprocess.run(cmd, cwd=BOARD, check=True)
    out = BOARD/'out'
    root = project/'build'/'ps101'
    root.mkdir(parents=True, exist_ok=True)
    files = {'GLQUAKE.ARM': out/'glquake.arm'}
    data = (out/'quake.pin').read_bytes()
    if struct.unpack_from('<8s4I', data) != (
            b'PS101ARM', len(data)-24, zlib.crc32(data[24:]), 0x84000000, 1):
        raise ValueError('Invalid PS101 firmware')
    starter=(out/'fast.pin').read_bytes()
    crc=zlib.crc32(data[24:])
    if (struct.unpack_from('<8s4I',starter)!=(b'PS101ARM',len(starter)-24,
            zlib.crc32(starter[24:]),0x84000000,1) or
            struct.unpack_from('<4sII',starter,72)!=(b'PFS1',crc,len(data)-24) or
            (out/'quake.bin').read_bytes()!=data[24:]):
        raise ValueError('Invalid PS101 fast boot pair')
    files[f'{crc:08X}.KRN'] = out/'quake.bin'
    files['PINSTANT.BIN'] = out/'fast.pin'
    for name, src in files.items():
        shutil.copyfile(src, root/name)
    print('PS101', root)
    return {name:root/name for name in files}


def package(project, files):
    dest = project/'dist'/'ps101'
    dest.mkdir(parents=True, exist_ok=True)
    if 'PINSTANT.BIN' not in files:raise ValueError('Expected a firmware bundle')
    path = dest/'ps101.zip'
    info = dict(profile='ps101', provider='org.pinstant.engine.glquake',
                provides=[dict(format='quake-pak',format_api=1)],
                sha256={name:hashlib.sha256(p.read_bytes()).hexdigest() for name,p in files.items()})
    with zipfile.ZipFile(path,'w',zipfile.ZIP_DEFLATED) as z:
        z.writestr('profile.json', json.dumps(info,indent=2))
        for name, src in files.items():
            z.write(src, name)
        for name in ('LICENSE','NOTICE'):
            z.write(ENGINE/name, 'glquake/'+name)
        if 'PINSTANT.BIN' in files:
            for name in ('MALI.md','WIFI.md'):
                z.write(BOARD/'handheld'/name, 'ps101/'+name)
    print(path)
    return str(path)


def export(package, root):
    if not root.is_dir():
        raise ValueError('Choose an existing folder or mounted FAT32 card')
    with zipfile.ZipFile(package) as z:
        info = json.loads(z.read('profile.json'))
        if info.get('profile') != 'ps101':
            raise ValueError('Wrong device profile')
        files = {}
        cores=[n for n in info['sha256'] if n.endswith('.KRN')]
        if len(cores)>1 or any(len(n)!=12 or not all(c in '0123456789ABCDEF' for c in n[:8]) for n in cores):
            raise ValueError('Invalid PS101 kernel name')
        for name in ('GLQUAKE.ARM', *cores, 'PINSTANT.BIN'):
            if name not in info['sha256']:
                continue
            data = z.read(name)
            if hashlib.sha256(data).hexdigest() != info['sha256'][name]:
                raise ValueError('Checksum mismatch')
            if (root/name).exists():
                raise FileExistsError(f'{name} already exists. Keep the installed copy or use U01.')
            files[name] = data
        starter=files.get('PINSTANT.BIN',b'')
        if starter[72:76]==b'PFS1' or cores:
            if not cores or len(starter)<84:
                raise ValueError('Missing PS101 starter or kernel')
            core=files[cores[0]]
            crc=zlib.crc32(core)
            if (struct.unpack_from('<4sII',starter,72)!=(b'PFS1',crc,len(core)) or
                    cores[0]!=f'{crc:08X}.KRN'):
                raise ValueError('Wrong or missing PS101 kernel')
        for name,data in files.items():
            with (root/name).open('xb') as fp:
                fp.write(data)
            print(root/name)
