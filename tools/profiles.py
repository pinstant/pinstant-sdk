"""Profile selection and the Pocket ABI 1 linker. SPDX-License-Identifier: MIT"""
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
RUNTIME = ROOT / 'runtime' / 'r40'


def registry():
    profiles = {}
    for path in sorted((ROOT / 'profiles').glob('*.json')):
        p = json.loads(path.read_text(encoding='utf8'))
        if p['id'] != path.stem or not re.fullmatch('[a-z][a-z0-9_-]{0,31}', path.stem):
            raise ValueError(f'bad profile id in {path}')
        if p['backend'] not in ('aarch64-pie', 'pocket-v1', 'uefi-cart', 'ps101-arm', 'unconfigured'):
            raise ValueError(f'unsupported backend in {path}')
        profiles[p['id']] = p
    return profiles


def store_registry():
    """Portable snapshot for standalone deployments of the marketplace."""
    entries = sorted(registry().values(), key=lambda p: (p['delivery'] != 'install',
                     p.get('publish', True) is False, p['id']))
    return {p['id']: dict(name=p['name'], label=p['label'], target=p['target'],
                          delivery=p['delivery'], publish=p.get('publish', True),
                          formats=p.get('formats', [])) for p in entries}


CARTRIDGES = tuple(registry()['r40']['formats'])


def shared_cartridge(project):
    m = project.get('manifest', {})
    requires = m.get('requires') or {}
    return (m.get('type','game') == 'game' and not m.get('entry')
            and requires.get('format') in CARTRIDGES and requires.get('format_api',1)==1
            and len(m.get('content') or []) == 1)


def select(project, requested):
    catalog = registry()
    defaults = {'pi400': {}}
    if shared_cartridge(project):
        defaults['r40'] = {}
    declared = project.get('profiles', defaults)
    if not isinstance(declared, dict) or not declared:
        raise ValueError('pin.json profiles must map supported profile IDs to build overrides')
    for key, cfg in declared.items():
        if key not in catalog or not isinstance(cfg, dict):
            raise ValueError(f'unknown or malformed profile {key!r}')
        unknown = set(cfg) - {'sources','include','defines','libs','cflags','module','abi_min_minor','data'}
        if unknown:
            raise ValueError(f'{key}: unsupported profile fields {sorted(unknown)}')
    # An offline PC export is opt-in. Keep existing default package and
    # publication sets unchanged, even for multi-platform cartridge projects.
    if requested and 'pc64' in requested and 'profiles' not in project:
        declared = dict(declared, pc64={})
    if 'pc64' in declared:
        if not shared_cartridge(project) or project['manifest']['requires']['format'] not in catalog['pc64']['formats']:
            raise ValueError('pc64 needs one NES, GB, GBC or Atari 2600 cartridge')
        if declared['pc64']:
            raise ValueError('pc64 accepts shared cartridge data only')
    if requested and 'ps101' in requested and 'profiles' not in project:
        declared = dict(declared, ps101={})
    if 'ps101' in declared:
        if declared['ps101'] or project.get('manifest', {}).get('id') != 'org.pinstant.ps101':
            raise ValueError('ps101 builds firmware only. Use ports/quake/package_engine.py for the shared GLQuake provider')
    names = list(declared) if requested in (None, ['all']) else requested
    if len(set(names)) != len(names) or any(n not in declared for n in names):
        raise ValueError('select distinct project profiles from ' + ', '.join(declared))
    for key in names:
        if catalog[key]['backend'] == 'unconfigured':
            raise ValueError(f"{key} is registered but has no verified runtime yet")
    return [(catalog[key], declared[key]) for key in names]


def pocket(tc, project, directory, dest, profile):
    b, m = project['build'], project['manifest']
    if (b.get('lang','c') != 'c' or project.get('dependencies') or b.get('libs')
            or b.get('data') or b.get('ldflags') or m.get('type','game') != 'game'):
        raise ValueError('Pocket v1 supports standalone C games with the firmware imports only')
    name = b.get('module', m['id'].split('.')[-1])
    title = m['title']
    if not re.fullmatch('[a-z][a-z0-9_-]{0,22}', name) or not re.fullmatch('[ -~]{1,47}',title):
        raise ValueError('Pocket requires a short lowercase module ID and an ASCII title up to 47 characters')
    sources = []
    for pattern in b.get('sources', ['src/*.c']):
        matches = sorted(directory.glob(pattern))
        if not matches or any(f.suffix != '.c' for f in matches):
            raise ValueError(f'Pocket needs matching C sources for {pattern}')
        sources.extend(matches)
    dest.mkdir(parents=True, exist_ok=True)
    stub = dest / 'imports.S'
    exports = re.findall(r'^F\((\w+)\)', (RUNTIME/'exports.inc').read_text(), re.M)
    stub.write_text('.syntax unified\n.arm\n' + ''.join(f"""
.section .text.{f},"ax"
.global {f}
.type {f},%function
{f}:
    movw ip,#0
    movt ip,#0x4200
    ldr pc,[ip,#{4*i}]
""" for i,f in enumerate(exports)))
    objs = []
    for i, source in enumerate([stub, RUNTIME/'math_compat.c', *sources]):
        obj = dest / f'{i}.o'
        subprocess.run([tc.cc, *b.get('cflags',[]), '--target='+profile['target'], '-mcpu='+profile['cpu'],
                        '-marm','-mfpu=neon-vfpv4','-mfloat-abi=softfp','-ffreestanding','-nostdinc',
                        '-isystem',tc.res_inc,'-isystem',ROOT/'runtime/libc/include','-I',ROOT/'include',
                        '-fno-stack-protector','-fno-pic','-fno-builtin','-fno-math-errno',
                        '-ffunction-sections','-fdata-sections','-DPIN_PROFILE_R40=1',
                        *['-I'+str(directory/x) for x in b.get('include',[])],
                        *['-D'+x for x in b.get('defines',[])],'-c',source,'-o',obj],check=True)
        objs.append(obj)
    link = [tc.ld,'-T',RUNTIME/'module.ld','--gc-sections',*objs]
    subprocess.run([*link,'-o',dest/'module.elf'],check=True)
    subprocess.run([*link,'--oformat=binary','-o',dest/'module.bin'],check=True)
    elf = (dest/'module.elf').read_bytes()
    if elf[:6] != b'\x7fELF\x01\x01' or struct.unpack_from('<H',elf,18)[0]!=40:
        raise ValueError('Pocket requires ARM ELF32')
    base = 0x42100000
    entry,ph = struct.unpack_from('<II',elf,24)
    stride,count = struct.unpack_from('<HH',elf,42)
    loads = [struct.unpack_from('<8I',elf,ph+i*stride) for i in range(count)]
    size = max(v[2]+v[5] for v in loads if v[0]==1)-base
    blob = (dest/'module.bin').read_bytes()
    if not (base <= entry <= base+len(blob)-4 and entry%4==0 and len(blob)<=size<=7*1024*1024):
        raise ValueError('Pocket program outside load window')
    header = struct.pack('<8sIIII24s48s',b'R40ARMv1',1,len(blob),size,entry-base,name.encode(),title.encode())
    path = dest/(name+'.r40')
    path.write_bytes(header + hashlib.sha256(header+blob).digest() + blob)
    return str(path)
