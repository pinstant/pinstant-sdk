"""Check the release boundary without needing compiler toolchains or game data."""
import hashlib
import importlib.util
import io
import json
from pathlib import Path
import tarfile

import pytest

spec = importlib.util.spec_from_file_location(
    "glquake_package", Path(__file__).resolve().parents[2]/"ports/quake/package_engine.py")
engine = importlib.util.module_from_spec(spec)
spec.loader.exec_module(engine)


def archive(tmp_path, damage=None):
    zstd = pytest.importorskip("zstandard")
    files = {"game.elf": bytes.fromhex("7f454c460201") + bytes(12) + bytes.fromhex("b700"),
             engine.arm: b"test arm code"}
    m = dict(id=engine.provider, version=engine.version, type="engine",
             provides=[dict(format="quake-pak", format_api=1)],
             files=[dict(path=k, size=len(v), sha256=hashlib.sha256(v).hexdigest())
                    for k, v in files.items()])
    if damage:
        files[damage] = b"damaged"
    files["manifest.json"] = json.dumps(m).encode()
    buf = io.BytesIO()
    with tarfile.open(mode="w", fileobj=buf) as tar:
        for name, data in files.items():
            entry = tarfile.TarInfo(name)
            entry.size = len(data)
            tar.addfile(entry, io.BytesIO(data))
    path = tmp_path/"provider.tar.zst"
    path.write_bytes(zstd.ZstdCompressor().compress(buf.getvalue()))
    return path


def test_shared_provider(tmp_path):
    m, arm = engine.read_provider(archive(tmp_path))
    assert arm == b"test arm code" and m["version"] == engine.version


@pytest.mark.parametrize("name", ["game.elf", engine.arm, "id1/PAK0.PAK"])
def test_reject_bad_slice_or_game_data(tmp_path, name):
    with pytest.raises(ValueError):
        engine.read_provider(archive(tmp_path, name))
