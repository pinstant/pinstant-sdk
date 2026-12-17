"""Build the data-free GLQuake provider from the same sources as Quake."""
import argparse
import os
import hashlib
import tarfile
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


root = Path(__file__).resolve().parent
provider = "org.pinstant.engine.glquake"
version = 4
package = root / "dist" / f"{provider}-{version}.tar.zst"
arm = "slices/armv7/GLQUAKE.ARM"


def read_provider(path):
    """Validate both members of our local build. Integrity, not authentication."""
    with tempfile.TemporaryFile() as raw:
        try:
            import zstandard
        except ImportError:
            subprocess.run(["zstd", "-dc", path], stdout=raw, check=True)
        else:
            with path.open("rb") as src:
                zstandard.ZstdDecompressor().copy_stream(src, raw)
        raw.seek(0)
        with tarfile.open(fileobj=raw) as archive:
            def read(name, limit):
                item, = [i for i in archive if i.name.removeprefix("./") == name]
                if not item.isfile() or not 0 < item.size <= limit:
                    raise ValueError("Invalid provider member")
                return archive.extractfile(item).read()

            m = json.loads(read("manifest.json", 1 << 20))
            if (m["id"] != provider or m["version"] != version or m["type"] != "engine" or
                    not any(p["format"] == "quake-pak" and p["format_api"] == 1
                            for p in m["provides"]) or
                    any(i.name.lower().endswith(".pak") for i in archive)):
                raise ValueError("Expected a data-free GLQuake provider")
            members = {}
            for name in ("game.elf", arm):
                data = read(name, 4 << 20)
                item, = [i for i in m["files"] if i["path"] == name]
                if item["size"] != len(data) or item["sha256"] != hashlib.sha256(data).hexdigest():
                    raise ValueError("Damaged provider slice " + name)
                if name == "game.elf" and (data[:6] != b"\x7fELF\x02\x01" or
                                           data[18:20] != b"\xb7\x00"):
                    raise ValueError("Expected an AArch64 ELF")
                members[name] = data
            return m, members[arm]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--extract-arm", type=Path)
    parser.add_argument("--out", type=Path, default=package.parent)
    args = parser.parse_args()
    tools = Path.home() / "ps101-build/pikit/usr/bin"
    if not shutil.which("zstd") and (tools / "zstd").is_file():
        os.environ["PATH"] = str(tools) + os.pathsep + os.environ["PATH"]
    if args.extract_arm:
        args.extract_arm.write_bytes(read_provider(package)[1])
        return
    cfg = json.loads((root / "pin.json").read_text(encoding="utf-8"))
    m, b = cfg["manifest"], cfg["build"]
    # Quake embeds __TIME__ and __DATE__. Keep both compilers on the
    # same source timestamp so a rebuild can reuse the firmware CRC.
    inputs = [root / "pin.json", Path(__file__), *(root / f for f in b["sources"])]
    os.environ.setdefault("SOURCE_DATE_EPOCH", str(int(max(f.stat().st_mtime for f in inputs))))
    m.update(id=provider, title="GLQuake", type="engine",
             version=version, version_name="1.06-engine.4", category="Engines",
             creator={"id": "pinstant", "name": "Pinstant / id Software contributors"},
             suspend="none", provides=[{"format": "quake-pak", "name": "Quake",
                                        "kind": "runtime", "extensions": [".pak"], "format_api": 1}],
             description="Port of id Software's GLQuake renderer using Pinstant pgl. "
                         "Runs separately installed Quake carts, including in local Duo. "
                         "Keyboard, mouse and controller support. No game data is included.")
    b.update(data=[{"from": "slices", "to": "slices"}], licenses=["LICENSE", "NOTICE"])
    b["defines"].append("PIN_GLQUAKE_ENGINE")
    del b["media_variants"], b["default_art"]
    with tempfile.TemporaryDirectory(prefix="glquake-") as temp:
        stage = Path(temp)
        for name in ("src", "media"):
            shutil.copytree(root / name, stage / name)
        for name in ("LICENSE", "NOTICE"):
            shutil.copyfile(root / name, stage / name)
        (stage / "pin.json").write_text(json.dumps(cfg, indent=2), encoding="utf-8")
        board = root.parents[2] / "kernel/ps101"
        subprocess.run(["bash", "handheld/provider.sh", stage], cwd=board, check=True)
        sys.path.insert(0, str(root.parents[1] / "tools"))
        import engine_bundle
        engine_bundle.package(stage, {"pi400": "game.elf", "ps101": arm})
        args.out.mkdir(parents=True, exist_ok=True)
        pkg = stage / "dist" / package.name
        read_provider(pkg)
        dest = args.out / package.name
        if dest.exists() and dest.read_bytes() != pkg.read_bytes():
            raise ValueError("Different engine already staged. Choose another output directory.")
        if not dest.exists():
            shutil.copyfile(pkg, dest)


if __name__ == "__main__":
    main()
