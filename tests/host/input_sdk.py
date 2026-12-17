"""OS 7.2 SDK-only input: libpin text / deadzone / resync, NOSYS on old kernels,
and the deprecation warning for direct input ABI use."""
import os, subprocess, tempfile, shlex, sys
from pathlib import Path
root = Path(__file__).resolve().parents[2]
cc = os.environ.get("CC", "clang")
flags = ["-O1", "-g", "-Wall", "-Wextra", "-Werror", *shlex.split(os.environ.get("SANITIZE", "")), "-I" + str(root / "include")]
with tempfile.TemporaryDirectory(prefix="input-sdk-") as d:
    for name in ["test_input_text", "test_input_text_old"]:
        exe = Path(d) / (name + ".exe")
        subprocess.run([cc, *flags, str(root / f"tests/host/{name}.c"), str(root / "runtime/libpin/input.c"), "-o", str(exe)], check=True)
        subprocess.run([str(exe)], check=True)
    r = subprocess.run([cc, "-c", "-Werror=deprecated-declarations", "-I" + str(root / "include"), str(root / "tests/host/test_input_direct_warns.c"), "-o", str(Path(d) / "w.o")], capture_output=True, text=True)
    if r.returncode == 0 or "pin_input.h" not in r.stderr:
        print("FAIL: direct event_poll use did not warn"); sys.exit(1)
    print("direct input ABI use warns: ok")
    r = subprocess.run([cc, "-c", "-DPIN_ALLOW_DIRECT_INPUT", "-Werror", "-I" + str(root / "include"), str(root / "tests/host/test_input_direct_warns.c"), "-o", str(Path(d) / "w.o")], capture_output=True, text=True)
    if r.returncode: print("FAIL: PIN_ALLOW_DIRECT_INPUT did not silence it\n" + r.stderr); sys.exit(1)
    print("PIN_ALLOW_DIRECT_INPUT silences it: ok")
