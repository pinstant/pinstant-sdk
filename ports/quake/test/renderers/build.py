# SPDX-License-Identifier: MIT
"""Build a local GLQuake timedemo. Use a different output directory for each renderer."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
QUAKE = HERE.parents[1]
SDK = QUAKE.parents[1]


def update(path, text):
    if not path.exists() or path.read_text(encoding="utf-8") != text:
        path.write_text(text, encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("backend", choices=["v3d", "gles", "modern"])
    parser.add_argument("out", type=Path)
    parser.add_argument("--width", type=int, default=1280)
    parser.add_argument("--height", type=int, default=720)
    args = parser.parse_args()
    out = args.out.resolve()
    if out.exists() and not (out / ".quake-render-test").exists():
        parser.error("use a new output directory")
    pak = QUAKE / "data/id1/pak0.pak"
    if not pak.is_file():
        parser.error("install the Quake shareware pak0.pak as described in ports/quake/README.md")
    if hashlib.sha256(pak.read_bytes()).hexdigest() != "35a9c55e5e5a284a159ad2a62e0e8def23d829561fe2f54eb402dbc0a9a946af":
        parser.error("this benchmark expects the unmodified Quake 1.06 shareware data")
    if not (16 <= args.width <= 4096 and 16 <= args.height <= 4096):
        parser.error("invalid framebuffer size")
    out.mkdir(parents=True, exist_ok=True)
    (out / ".quake-render-test").touch()
    data = out / "data/id1"
    data.mkdir(parents=True, exist_ok=True)
    for name in ("pak0.pak", "SHAREWARE-LICENSE.txt"):
        shutil.copy2(pak.parent / name, data / name)
    for sub in ("src", "media"):
        shutil.copytree(QUAKE / sub, out / sub, dirs_exist_ok=True)
    shutil.copy2(QUAKE / "LICENSE", out)
    shutil.copy2(HERE / "bench.c", out)
    project = json.loads((QUAKE / "pin.json").read_text(encoding="utf-8"))
    manifest = project["manifest"]
    manifest.update(id="local.pinstant.quakebench", title="Quake renderer test", version=1,
                    version_name="demo1", description="Local demo1 renderer comparison. Exits automatically.")
    manifest.pop("duo", None)
    build = project["build"]
    build.pop("media_variants", None)
    build.pop("default_art", None)
    build["stack_size"] = 2097152
    build["sources"].append("bench.c")
    build["defines"] += [f'BENCH_NAME="{args.backend}"', f"QUAKE_RENDER_W={args.width}",
                         f"QUAKE_RENDER_H={args.height}",
                         'QUAKE_CMDLINE="+host_framerate 0.016666667 +timedemo demo1"']
    build["ldflags"] = ["--wrap=pgl_swap", "--wrap=Host_Frame"]
    if args.backend != "modern":
        build["defines"].remove("PGL_QUAKE_MODERN")
    if args.backend == "gles":
        # Keep the legacy GL names separate from the driver's standard gl* exports.
        # The generated defines are private to this build. Undo them in the GLES TU.
        legacy = (SDK / "include/GL/gl.h").read_text(encoding="utf-8")
        legacy += (SDK / "include/GL/pgl_native.h").read_text(encoding="utf-8")
        names = sorted(set(re.findall(r"\b(gl[A-Z]\w*)\s*\(", legacy)))
        assert "glBindTexture" in names and "glBegin" in names
        update(out / "legacy.h", "".join(f"#define {n} pgl11_{n}\n" for n in names))
        update(out / "driver.h", "".join(f"#undef {n}\n" for n in names))
        for name in ("pgl.c", "pgl_backend.h"):
            shutil.copy2(SDK / "runtime/pgl" / name, out)
        shutil.copy2(HERE / "gles.c", out)
        build["libs"] = ["pgl-gles"]
        build["sources"] += ["pgl.c", "gles.c"]
        build["cflags"] += ["-include", str(out / "legacy.h")]
    config = out / "pin.json"
    text = json.dumps(project, indent=2) + "\n"
    update(config, text)
    subprocess.run([sys.executable, str(SDK / "tools/pin.py"), "package", str(out)], check=True)


if __name__ == "__main__":
    main()
