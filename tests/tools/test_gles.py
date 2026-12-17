# SPDX-License-Identifier: MIT
"""Keep the two SDK tools, the GLES driver and its rebuild sources in sync."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys

import pytest

SDK = Path(__file__).resolve().parents[2]
BASE = SDK / "prebuilt/pgl-gles"
PIN = SDK / "tools/pin.py"


def digest(data):
    return hashlib.sha256(data).hexdigest()


def test_gles_driver():
    p = json.loads((BASE / "provenance.json").read_text())
    lib = p["library"]
    packed = (BASE / lib["file"]).read_bytes()
    assert len(packed) == lib["zst_bytes"] and digest(packed) == lib["zst_sha256"]
    assert {"tools/gles/rebuild.sh", "tools/gles/patch.py", "runtime/pgl-gles/context.c",
            "runtime/pgl-gles/transport.c", "include/pgl/pgl_gles.h"} <= p["sources"].keys()
    for name, sha in p["sources"].items():
        assert digest((SDK / name).read_bytes().replace(b"\r\n", b"\n")) == sha, name
    zstd = pytest.importorskip("zstandard")
    raw = zstd.ZstdDecompressor().decompress(packed)
    assert len(raw) == lib["bytes"] and digest(raw) == lib["sha256"]
    assert raw.startswith(b"!<arch>\n")
    for entry in (b"pgl_es_init", b"pgl_es_swap_buffers", b"pgl_es_shutdown",
                  b"pgl_es_get_proc_address", b"glCompileShader", b"glBindFramebuffer"):
        assert b"\0" + entry + b"\0" in raw


def test_gles_cache(tmp_path, monkeypatch):
    sys.path.insert(0, str(PIN.parent))
    try:
        import pin
    finally:
        sys.path.pop(0)
    monkeypatch.setattr(pin, "lib_dir", lambda: str(tmp_path))
    archive = tmp_path / "libpgl-gles.a"
    archive.write_bytes(b"interrupted")
    pin.ensure_pgl_gles()
    assert digest(archive.read_bytes()) == json.loads((BASE / "provenance.json").read_text())["library"]["sha256"]
    mtime = archive.stat().st_mtime_ns
    pin.ensure_pgl_gles()
    assert archive.stat().st_mtime_ns == mtime
    templates = json.loads((SDK / "rust/pin-cli/src/project_templates.json").read_text(encoding="utf-8"))
    assert templates["GRAPHICS"]["gles"] == pin.GRAPHICS["gles"]
    assert templates["LIB_LINK"]["pgl-gles"] == pin.LIB_LINK["pgl-gles"]


@pytest.mark.parametrize("lang", ["c", "cpp", "rust"])
def test_gles_starter(tmp_path, lang):
    dest = tmp_path / "starter"
    proc = subprocess.run([sys.executable, str(PIN), "new", "org.ci.gles", str(dest),
                           "--template", "3d", "--graphics", "gles", "--lang", lang],
                          capture_output=True, text=True)
    if lang == "rust":
        assert proc.returncode and "no Rust starter" in proc.stderr and not dest.exists()
        return
    assert proc.returncode == 0, proc.stderr
    assert json.loads((dest / "pin.json").read_text())["build"]["libs"] == ["pgl-gles"]
    src = (dest / "src" / ("main." + lang)).read_text()
    assert "<GLES2/gl2.h>" in src and "pgl_es_swap_buffers()" in src
