# SPDX-License-Identifier: MIT
"""Run the programmable GL scene on the fake GPU."""
from pathlib import Path
import os
import subprocess
import tempfile
from run_pgl_fx_tests import SDK, cc

with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "check.exe"
    cmd = [cc(), "-std=gnu11", "-O1", "-Wall", "-Wno-unused-function", "-D_USE_MATH_DEFINES",
           "-D_CRT_SECURE_NO_WARNINGS", "-DPGL_HOST_TEST", "-Iinclude", "-Iruntime/v3d",
           "-Iruntime/pgl", "runtime/pgl/pgl.c", "runtime/pgl/pgl_v3d.c", "runtime/pgl/pgl_fx.c",
           "runtime/pgl/pgl_modern.c", "tests/host/pgl_fx/fake_gpu.c", "tests/host/pgl_native/check.c",
           "-o", str(exe)]
    if os.name != "nt":
        cmd.append("-lm")
    subprocess.run(cmd, cwd=SDK, check=True)
    subprocess.run([exe], check=True)
