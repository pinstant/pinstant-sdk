# SPDX-License-Identifier: MIT
import sys
from pathlib import Path
import pytest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'tools'))
import profiles


def test_default_and_selection():
    assert profiles.select({},None)[0][0]['id']=='pi400'
    p={'profiles':{'pi400':{},'r40':{'libs':[]}}}
    assert [r['id'] for r,_ in profiles.select(p,None)]==['pi400','r40']
    assert profiles.select(p,['all'])==profiles.select(p,None)
    assert profiles.select(p,['r40'])[0][1]=={'libs':[]}
    for args in (['r40','r40'],['unknown'],['all','r40']):
        with pytest.raises(ValueError):
            profiles.select(p,args)


@pytest.mark.parametrize('bad',[{},[],{'r40':[]},{'r40':{'source':['typo']}},{'r41':{}}])
def test_bad_declarations(bad):
    with pytest.raises(ValueError):
        profiles.select({'profiles':bad},None)


@pytest.mark.parametrize('fmt',['nes','gb','gbc','atari2600','megadrive','snes','gba'])
def test_shared_cartridge(fmt):
    project={'manifest':{'requires':{'format':fmt},'content':['cart.bin']}}
    expected=['pi400'] if fmt=='gba' else ['pi400','r40']
    assert [p['id'] for p,_ in profiles.select(project,None)]==expected
    project['manifest']['requires']['format_api']=2
    assert [p['id'] for p,_ in profiles.select(project,None)]==['pi400']


def test_pocket_card_uses_verified_export(tmp_path, monkeypatch):
    from types import SimpleNamespace
    import pin
    import pocket_export
    package = tmp_path / "snake.tar.zst"
    package.write_bytes(b"archive")
    meta = {"profile": "r40", "entry": "game.r40", "module": "snake"}
    monkeypatch.setattr(pin, "cmd_package", lambda args: (str(package), meta))
    calls = []
    monkeypatch.setattr(pocket_export, "export", lambda *args: calls.append(args))
    args = SimpleNamespace(card=str(tmp_path))
    pin.cmd_run(args)
    assert calls == [(package, tmp_path, pin.pinpkg.sha256_file(str(package)))]
    monkeypatch.setattr(pocket_export, "export", lambda *args: _exists())
    def _exists():
        raise FileExistsError("already installed")
    with pytest.raises(SystemExit):
        pin.cmd_run(args)


@pytest.mark.parametrize("fmt", ["nes", "gb", "gbc", "atari2600"])
def test_pc64_offline_only(fmt):
    project = {"manifest": {"requires": {"format": fmt}, "content": ["cart.bin"]}}
    profile, overrides = profiles.select(project, ["pc64"])[0]
    assert profile["backend"] == "uefi-cart" and not profile["publish"] and not overrides
    assert [p["id"] for p,_ in profiles.select(project, ["all"])] == ["pi400", "r40"]


@pytest.mark.parametrize("manifest", [{}, {"entry": "game.elf"},
                                      {"requires": {"format": "snes"}, "content": ["cart.sfc"]}])
def test_pc64_rejects_unsupported_games(manifest):
    with pytest.raises(ValueError, match="pc64"):
        profiles.select({"manifest": manifest}, ["pc64"])


def test_registry_includes_ps101_without_implicit_binary_compatibility():
    registry = profiles.store_registry()
    assert set(registry) >= {'pi400', 'pc64', 'r40', 'ps101'}
    assert registry['ps101']['delivery'] == 'pending'
    assert not registry['ps101']['publish']
    with pytest.raises(ValueError, match='verified runtime'):
        profiles.select({'profiles': {'ps101': {}}}, ['ps101'])


def test_store_export_rejects_profile_fallback(tmp_path, monkeypatch):
    import io
    import pocket_export as pe
    def reply(req, **kwargs):
        assert req.get_header('X-pinstant-profile') == 'pc64'
        return io.BytesIO(b'{"profile":"pi400","id":"org.test.game"}')
    monkeypatch.setattr(pe.urllib.request, 'urlopen', reply)
    with pytest.raises(ValueError, match='hardware'):
        pe.from_store("https://store.invalid", "org.test.game", "pc64", tmp_path)
    assert not list(tmp_path.iterdir())
