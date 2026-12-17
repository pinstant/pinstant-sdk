"""Music visualiser ABI (entry 151) layout and wrapper. MIT."""
import os, subprocess, tempfile, shlex
from pathlib import Path
root = Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix="audio-viz-") as d:
    exe = Path(d) / "audio_viz.exe"
    subprocess.run([os.environ.get("CC", "clang"), "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    *shlex.split(os.environ.get("SANITIZE", "")), "-I" + str(root / "include"),
                    str(root / "tests/host/test_audio_viz.c"), "-o", str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
print("audio_viz: OK")
