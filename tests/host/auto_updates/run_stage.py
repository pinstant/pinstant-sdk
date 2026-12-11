#!/usr/bin/env python3
"""Real sliced installer/FS recovery tests; all data live in disposable roots."""
from pathlib import Path
import ctypes
import ctypes.util
import hashlib
import io
import json
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
ROOT=Path(__file__).resolve().parents[3]
def compressed(data):
    try:
        import zstandard
        return zstandard.ZstdCompressor().compress(data)
    except ImportError:
        z=ctypes.CDLL(ctypes.util.find_library('zstd'))
        z.ZSTD_compressBound.argtypes=[ctypes.c_size_t];z.ZSTD_compressBound.restype=ctypes.c_size_t
        z.ZSTD_compress.argtypes=[ctypes.c_void_p,ctypes.c_size_t,ctypes.c_void_p,ctypes.c_size_t,ctypes.c_int];z.ZSTD_compress.restype=ctypes.c_size_t
        out=ctypes.create_string_buffer(z.ZSTD_compressBound(len(data)));n=z.ZSTD_compress(out,len(out),data,len(data),3)
        assert n<len(out);return out.raw[:n]
def fixture(folder,mode):
    game=folder/'pinstant/games/test.auto';game.mkdir(parents=True)
    cache=folder/'pinstant/cache';cache.mkdir(parents=True)
    save=folder/'pinstant/saves/test.auto';save.mkdir(parents=True);(save/'save.txt').write_bytes(b'KEEP SAVE')
    desc=struct.pack('<IIII16s',1,1224,16384,0,b'1.0.0-rc15')
    note=struct.pack('<III',9,len(desc),1)+b'Pinstant\0\0\0\0'+desc
    elf=bytearray(120);elf[:7]=b'\x7fELF\x02\x01\x01';struct.pack_into('<HHI',elf,16,3,183,1);struct.pack_into('<Q',elf,32,64);struct.pack_into('<HHH',elf,52,64,56,1)
    struct.pack_into('<IIQQQQQQ',elf,64,4,0,120,0,0,len(note),len(note),4);elf=bytes(elf)+note
    def manifest(version,files):
        return {'id':'test.auto','version':version,'type':'game','sdk_min':'1.0.0-rc15','entry':'game.elf','files':[{'path':name,'size':len(data),'sha256':hashlib.sha256(data).hexdigest()}for name,data in files.items()]}
    old={'game.elf':elf,'data.bin':b'A'*10000}
    if mode=='cap-boundary':old.update({f'f{i:04d}.bin':b'' for i in range(510)})
    if mode=='old-long':old['p'*150+'/'+'f'*89]=b'x'
    if mode=='old-deep':old['p/'*15+'x.bin']=b'x'
    if mode=='depth-boundary':old['p/'*14+'x.bin']=b'x'
    oldmanifest=manifest(1,old)
    if mode.startswith('app-'):
        oldmanifest.update(type='app',category='Utilities')
        if mode in ('app-modal','app-micro','app-fullscreen'):oldmanifest['presentation']=mode[4:]
        if mode=='app-background-old':oldmanifest['background']=True
        if mode=='app-background-malformed':oldmanifest['background']='false'
        if mode=='app-saver':oldmanifest['category']='Screen savers'
        if mode=='app-saver-alias':oldmanifest['category']='screensaver'
        if mode=='app-saver-mixed':oldmanifest['category']='ScReEn SaVeRs'

    if mode=='file-cap':oldmanifest['files'] += [{'path':f'x{i}.bin','size':0,'sha256':hashlib.sha256(b'').hexdigest()} for i in range(511)]
    if mode=='manifest-cap':oldmanifest['padding']='x'*(128*1024)
    if mode=='duplicate':oldmanifest['files'].append(dict(oldmanifest['files'][0]))
    for name,data in old.items():
        (game/name).parent.mkdir(parents=True,exist_ok=True);(game/name).write_bytes(data)
    (game/'manifest.json').write_text(json.dumps(oldmanifest))
    origin=dict(oldmanifest)
    if mode=='wrong-origin':origin['version']=9
    (cache/'origin.json').write_text(json.dumps(origin))
    if mode=='dirty':(game/'data.bin').write_bytes(b'X'*10000)
    if mode=='extra':(game/'extra.txt').write_text('local mod')
    if mode=='bad-journal':(cache/'auto-update.json').write_text('{broken')
    new={**old,'data.bin':b'B'*12000}
    if mode=='new-long':new['p'*150+'/'+'f'*89]=b'x'
    if mode=='new-deep':new['p/'*15+'x.bin']=b'x'
    newmanifest=manifest(2,new)
    if mode.startswith('app-'):
        newmanifest.update(type='app',category='Utilities',background=False)
        if mode in ('app-modal','app-micro','app-fullscreen'):newmanifest['presentation']=mode[4:]
        if mode=='app-background-new':newmanifest['background']=True
        if mode=='app-unknown':newmanifest['presentation']='resident'
        if mode=='app-saver-new':newmanifest['category']='SCREENSAVER'

    if mode.startswith('legacy-'):
        for m in (oldmanifest,newmanifest):
            m.pop('type',None);m.pop('sdk_min',None);m['sdk_version']='1.0.0'
        if mode=='legacy-native-future-table':
            blob=bytearray(new['game.elf']);struct.pack_into('<I',blob,148,999999);new['game.elf']=bytes(blob)
            newmanifest['files'][0]['sha256']=hashlib.sha256(new['game.elf']).hexdigest()
        if mode=='legacy-explicit-min':newmanifest['sdk_min']='1.0.0'
        if mode=='legacy-future-version':newmanifest['sdk_version']='2.0.0'
        if mode=='legacy-future-abi':newmanifest['abi']={'major':1,'minor':99}
        if mode=='legacy-malformed-type':newmanifest['type']=True
        if mode=='legacy-content':
            for files,m in ((old,oldmanifest),(new,newmanifest)):
                files.pop('game.elf');m.pop('entry');m['requires']={'format':'megadrive','format_api':1};m['files']=[f for f in m['files'] if f['path']!='game.elf']
        # Update the installed/origin snapshots after changing legacy metadata.
        (game/'manifest.json').write_text(json.dumps(oldmanifest));(cache/'origin.json').write_text(json.dumps(oldmanifest))
        if mode=='legacy-content':(game/'game.elf').unlink()
    if mode=='permissions':newmanifest['permissions']=['storage.all']
    if mode=='future':newmanifest['sdk_min']='1.0.0-rc99'
    if mode=='wrong-id':newmanifest['id']='other.app'
    if mode=='wrapped-version':newmanifest['version']=4294967298
    if mode=='new-duplicate':newmanifest['files'].append(dict(newmanifest['files'][0]))
    if mode=='bad-package':new['data.bin']=b'C'*12000
    stream=io.BytesIO()
    with tarfile.open(fileobj=stream,mode='w',format=tarfile.USTAR_FORMAT) as tar:
        for name,data in [('manifest.json',json.dumps(newmanifest).encode()),*new.items()]:
            info=tarfile.TarInfo(name);info.size=len(data);tar.addfile(info,io.BytesIO(data))
    package=compressed(stream.getvalue())
    if mode=='truncated':package=package[:-7]
    (cache/'package.zst').write_bytes(package)
def main():
    with tempfile.TemporaryDirectory(prefix='pinsys-auto-stage-') as temporary:
        work=Path(temporary);binary=work/'test'
        cmd=[os.environ.get('CC','gcc'),'-O1','-g','-Wall','-Wextra','-Werror','-Wno-format-truncation','-Wno-misleading-indentation','-Wno-unused-function','-fsanitize=address,undefined','-ffunction-sections','-fdata-sections','-I'+str(ROOT/'include'),'-I'+str(ROOT/'runtime/libpinsys'),str(ROOT/'tests/host/auto_updates/test_stage.c')]
        cmd += [str(ROOT/'runtime/libpinsys'/name)for name in ('json.c','sha256.c','tar.c','zstddeclib.c')]
        cmd += ['-fno-pie','-no-pie','-Wl,--gc-sections','-o',str(binary)]
        subprocess.run(cmd,check=True)
        for mode in ('empty','bad-journal','file-cap','manifest-cap','duplicate','wrong-origin','old-long','old-deep','new-long','new-deep','depth-boundary','dirty','extra','cancel','bad-package','permissions','future','wrong-id','truncated','data-sync','data-close','manifest-sync','manifest-close','rollback','crash-gap','bad-old','restore-fail','corrupt-new','missing-new','corrupt-manifest','recover-stat-io','persisted-bad','persisted-manifest','changed-base-manifest','wrapped-version','new-duplicate','partial','cap-boundary','app-success','app-modal','app-micro','app-fullscreen','app-background-old','app-background-new','app-background-malformed','app-saver','app-saver-alias','app-saver-mixed','app-saver-new','app-unknown','legacy-content','legacy-native','legacy-native-future-table','legacy-explicit-min','legacy-future-version','legacy-future-abi','legacy-malformed-type','success'):
            folder=work/mode;fixture(folder,mode)
            subprocess.run([str(binary),str(folder),mode],check=True)
if __name__=='__main__':main()
