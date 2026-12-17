"""Build one signed engine package for several host ABIs. Local builds only."""
import base64
import json
import os
from pathlib import Path
import subprocess
import sys

import profiles

sys.path.insert(0, str(Path(__file__).with_name("pinpkg")))
import pinpkg


def contract(m):
    fields = ("id", "type", "version", "entry", "abi", "permissions", "provides",
              "engine_targets", "files")
    payload = {k: m.get(k) for k in fields}
    return b"Pinstant engine v1\0" + json.dumps(
        payload, sort_keys=True, separators=(",", ":"), allow_nan=False).encode()


def package(stage, targets):
    """Run after target compilers have produced the extra files in build.data."""
    subprocess.run([sys.executable, "-B", str(Path(__file__).with_name("pin.py")),
                    "build", str(stage)], check=True)
    root = stage / "build/pkg"
    path = root / "manifest.json"
    m = json.loads(path.read_text())
    catalog = profiles.registry()
    if m.get("type") != "engine" or targets.get("pi400") != m.get("entry"):
        raise ValueError("Expected a Pi engine entry")
    if len(targets) < 2 or len(set(targets.values())) != len(targets):
        raise ValueError("Provide distinct target entries")
    m["files"] = [dict(path=p, size=(root/p).stat().st_size, sha256=pinpkg.sha256_file(root/p))
                  for p in pinpkg.list_files(root)]
    m["engine_targets"] = {}
    for name, member in targets.items():
        abi = catalog[name]["engine_abi"]
        if member not in {f["path"] for f in m["files"] if f["size"]}:
            raise ValueError("Missing engine entry " + member)
        m["engine_targets"][name] = dict(abi, entry=member)
    key = os.environ.get("PIN_CART_KEY", str(Path.home()/".config/pinstant/cart-signing.pem"))
    sig = subprocess.check_output(["openssl", "dgst", "-sha256", "-sign", key],
                                  input=contract(m))
    if len(sig) != 256:
        raise ValueError("Expected the RSA-2048 release key")
    m["engine_signature"] = base64.b64encode(sig).decode()
    path.write_text(json.dumps(m))
    archive, final = pinpkg.build_package(str(root), str(stage/"dist"))
    if contract(final) != contract(m):
        raise ValueError("Engine changed during packaging")
    return Path(archive)
