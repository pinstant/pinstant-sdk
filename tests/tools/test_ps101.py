from pathlib import Path
import sys
import struct
import zlib
import zipfile

import pytest
sys.path.insert(0, str(Path(__file__).resolve().parents[2]/'tools'))
import profiles
import ps101


def test_profile():
    project={'manifest':{'id':'com.idsoftware.quake'}}
    assert [p['id'] for p,_ in profiles.select(project,None)]==['pi400']
    with pytest.raises(ValueError,match='package_engine'):
        profiles.select(project,['ps101'])
    p,overrides=profiles.select({'manifest':{'id':'org.pinstant.ps101'}},['ps101'])[0]
    assert p['target']=='armv7a-none-eabi' and p['publish'] is False
    assert p['formats']==['quake-pak'] and not overrides
    with pytest.raises(ValueError,match='ps101'):
        profiles.select({'manifest':{'id':'org.pinstant.snake'}},['ps101'])


def test_export_preserves_installed_card(tmp_path,monkeypatch):
    board=tmp_path/'board'
    board.mkdir()
    monkeypatch.setattr(ps101,'BOARD',board)
    (board/'handheld').mkdir()
    for name in ('MALI.md','WIFI.md'):
        (board/'handheld'/name).write_text(name)
    files={'PINSTANT.BIN':board/'kernel','GLQUAKE.ARM':board/'engine'}
    for name,src in files.items():
        src.write_bytes(name.encode())
    pkg=ps101.package(board,files)
    with zipfile.ZipFile(pkg) as z:
        assert z.read('ps101/MALI.md')==b'MALI.md'
        assert z.read('ps101/WIFI.md')==b'WIFI.md'
    card=tmp_path/'card'
    card.mkdir()
    old=card/'PINSTANT.BIN'
    old.write_bytes(b'SD02')
    with pytest.raises(FileExistsError):
        ps101.export(pkg,card)
    assert old.read_bytes()==b'SD02' and not (card/'GLQUAKE.ARM').exists()
    dest=tmp_path/'empty'
    dest.mkdir()
    ps101.export(pkg,dest)
    for name,src in files.items():
        assert (dest/name).read_bytes()==src.read_bytes()


def test_fast_boot_export(tmp_path,monkeypatch):
    monkeypatch.setattr(ps101,'BOARD',tmp_path)
    (tmp_path/'handheld').mkdir()
    for name in ('MALI.md','WIFI.md'):
        (tmp_path/'handheld'/name).write_text(name)
    core=b'example PS101 application'
    crc=zlib.crc32(core)
    name=f'{crc:08X}.KRN'
    starter=tmp_path/'starter'
    starter.write_bytes(bytes(72)+struct.pack('<4sII',b'PFS1',crc,len(core)))
    image=tmp_path/'core'
    image.write_bytes(core)
    card=tmp_path/'card'
    card.mkdir()
    for pair in ({'PINSTANT.BIN':starter},{'PINSTANT.BIN':starter,'BAD.KRN':image},
                 {'PINSTANT.BIN':starter,'00000000.KRN':image}):
        with pytest.raises(ValueError):
            ps101.export(ps101.package(tmp_path,pair),card)
        assert not list(card.iterdir())
    ps101.export(ps101.package(tmp_path,{'PINSTANT.BIN':starter,name:image}),card)
    assert (card/name).read_bytes()==core
    assert (card/'PINSTANT.BIN').read_bytes()==starter.read_bytes()
