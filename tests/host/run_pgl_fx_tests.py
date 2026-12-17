#!/usr/bin/env python3
"""Host tests for pgl effects (pgl/pgl_fx.h) and for pgl's V3D back-end.

Builds pgl's front-end and V3D back-end with the host compiler against a fake
GPU (tests/host/pgl_fx/fake_gpu.c: buffers are memory, jobs are written to a
file) and checks:

1. Ordinary GL 1.1 drawing still produces exactly the control lists, shader
   records, uniform streams and vertex data of the back-end before effects
   existed (tests/golden/pgl_legacy_lists.txt, made from SDK commit 49a5a55).
   A program that never calls pgl_fx_* must not see a difference.
2. The effects scene: job counts per level, the fault and no-memory paths
   (checked in scene.c), every binner list is well formed, and every
   off-screen target has the expected size and texture layout. The 320x240
   target must come out as Mesa lays out such an image
   (tools/shaders/pgl/pgl_mesa_dump.txt: tiling 5, 256 rows, pad 2).

Nothing here runs a shader: the programs are compiled offline for the V3D
QPU. tests/tools/test_pgl_fx.py checks their C twins against the GLSL.

  python tests/host/run_pgl_fx_tests.py [--update-golden]

SPDX-License-Identifier: MIT
"""
import os, re, shutil, subprocess, sys, tempfile
from pathlib import Path

SDK = Path(__file__).resolve().parents[2]
GOLDEN = SDK / "tests/golden/pgl_legacy_lists.txt"

# binner packets pgl emits: opcode -> length (runtime/v3d/v3d42_pack.h)
BCL = {119: 2, 120: 9, 19: 1, 6: 1, 4: 1, 107: 9, 110: 9, 111: 9, 109: 9, 108: 9, 92: 5, 105: 5, 71: 2,
       64: 5, 96: 4, 97: 1, 99: 1, 88: 1, 83: 2, 84: 5, 104: 5, 91: 5, 87: 5, 36: 10}


def cc():
    for c in (os.environ.get("CC"), "clang", "cc", "gcc"):
        if c and shutil.which(c):
            return c
    sys.exit("no host C compiler (set CC)")


def build(out, stream=False):
    src = ["runtime/pgl/pgl.c", "runtime/pgl/pgl_v3d.c", "runtime/pgl/pgl_fx.c",
           "tests/host/pgl_fx/fake_gpu.c", "tests/host/pgl_fx/scene.c"]
    if stream:
        # stream.c includes the real V3D backend to exercise its internal tiler.
        src.remove("runtime/pgl/pgl_v3d.c")
        src[-1] = "tests/host/pgl_fx/stream.c"
    cmd = [cc(), "-O1", "-g", "-Wall", "-Wno-unused-function", "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS",
           "-DSCENE_FX", "-Iinclude", "-Iruntime/v3d", "-Iruntime/pgl", *src, "-o", str(out)]
    if os.name != "nt":
        cmd.append("-lm")
    subprocess.run(cmd, cwd=SDK, check=True)


def normalise(text):
    """Job dumps without the one buffer that legitimately grew: the shader code
    buffer now also holds the effect programs (its first KiB must still match)."""
    out = []
    for line in text.splitlines():
        t = line.split()
        if t and t[0] == "BO" and t[3] == "65536":
            line = " ".join(t[:4] + ["-", t[5]])
        out.append(line)
    return "\n".join(out) + "\n"


def walk(bcl):
    """Packets of one binner list; fails on anything pgl does not emit."""
    i, ops = 0, []
    while i < len(bcl):
        op = bcl[i]
        assert op in BCL, "unknown binner opcode %d at %d" % (op, i)
        ops.append((op, bcl[i:i + BCL[op]]))
        i += BCL[op]
    assert i == len(bcl), "binner list overruns"
    return ops


def vp_offset(p):
    """VIEWPORT_OFFSET: (fine x, coarse x, fine y, coarse y), fine in pixels, coarse in 64-pixel blocks."""
    def half(v):
        fine, coarse = (v & 0x3fffff) / 256.0, v >> 22 & 0x3ff
        return fine, coarse - 1024 if coarse & 0x200 else coarse
    fx_, cx = half(int.from_bytes(p[1:5], "little"))
    fy, cy = half(int.from_bytes(p[5:9], "little"))
    return fx_, cx, fy, cy


def main():
    tmp = Path(tempfile.mkdtemp(prefix="pglfx"))
    exe = tmp / ("scene.exe" if os.name == "nt" else "scene")
    upload = tmp / ("stream.exe" if os.name == "nt" else "stream")
    build(upload, stream=True)
    subprocess.run([str(upload)], check=True)
    build(exe)
    subprocess.run([str(exe), "legacy", str(tmp / "legacy.txt")], check=True, stdout=subprocess.DEVNULL)
    got = normalise((tmp / "legacy.txt").read_text())
    if "--update-golden" in sys.argv:
        GOLDEN.write_text(got, newline="\n")
        print("golden updated")
    assert got == GOLDEN.read_text(), "ordinary drawing no longer produces the pre-effects control lists"
    print("ordinary drawing: lists, records, uniforms and vertices identical to the pre-effects back-end")

    subprocess.run([str(exe), "fx", str(tmp / "fx.txt")], check=True, stdout=subprocess.DEVNULL)
    frames, cur = {}, None
    logs = []
    for line in (tmp / "fx.txt").read_text().splitlines():
        t = line.split()
        if t[0] == "FRAME": cur = frames.setdefault(int(t[1]), [])
        elif t[0] == "BCL" and cur is not None: cur.append(bytes.fromhex(t[3]))
        elif t[0] == "LOG": logs.append(line)
    sizes, offsets = {}, {}
    for f, jobs in frames.items():
        sizes[f] = []
        offsets[f] = []
        for b in jobs:
            ops = walk(b)
            offsets[f].append([vp_offset(p) for o, p in ops if o == 108])
            assert ops[0][0] == 119 and ops[-1][0] == 4, "list must start with NUMBER_OF_LAYERS and end with FLUSH"
            cfg = next(p for o, p in ops if o == 120)
            sizes[f].append(((cfg[5] | cfg[6] << 8) + 1, (cfg[7] | cfg[8] << 8) + 1))
            for o, p in ops:
                if o == 64:                         # GL_SHADER_STATE: record address | attribute count
                    addr = int.from_bytes(p[1:5], "little")
                    assert addr & 0xf in (2, 3) and (addr & ~0xf) % 32 == 0, "shader record address %08x" % addr
    want = [(480, 270), (240, 135), (120, 68), (240, 135),      # backdrop: replay at 1/4, down, down, up
            (320, 240),                                          # the 640x480 layer at 1/2
            (480, 35), (240, 18), (120, 9), (240, 18),           # the strip
            (1920, 1080)]
    assert sizes[1] == want, sizes[1]
    for f in (46, 48):
        assert sizes[f] == [want[0], want[1], want[1], want[-1]], sizes[f]
        assert sizes[f + 1] == [want[-1]], sizes[f + 1]
    # MEDIUM: the passes take turns. Frame 2: backdrop 0. Frame 3: the layer and the strip (backdrop 1).
    assert sizes[2] == want[:4] + want[-1:], sizes[2]
    assert sizes[3] == want[4:], sizes[3]
    assert sizes[4] == [(1920, 1080)]
    # Viewport centres: the fine part is unsigned, so a centre left of or above the target must
    # be carried by the coarse part. Packed as a negative fine value it wraps to ~16384 pixels
    # and the draws miss the target (a half-size layer over the right or lower half of the
    # frame came out empty or shifted on the console).
    for f, jobs in offsets.items():
        for job in jobs:
            for fx_, cx, fy, cy in job:
                assert fx_ < 8192 and fy < 8192, "frame %d: viewport offset wrapped (fine %.1f, %.1f)" % (f, fx_, fy)
                assert (cx == 0 or fx_ < 64) and (cy == 0 or fy < 64), "frame %d: coarse offset with fine >= 64" % f
    # the two layers over the bottom right: (0 - x) * scale + half the scaled frame
    for f, (x, y, w, h) in ((50, (1500, 800, 300, 200)), (51, (1357, 591, 553, 363))):
        tw, th = (w + 1) // 2, (h + 1) // 2
        assert sizes[f] == [(tw, th), (1920, 1080)], sizes[f]
        fx_, cx, fy, cy = offsets[f][0][0]
        wx, wy = (960 - x) * tw / w, (540 - y) * th / h
        assert abs(cx * 64 + fx_ - wx) < 0.01 and abs(cy * 64 + fy - wy) < 0.01 and wx < 0 and wy < 0, \
            "frame %d: layer viewport centre %.2f, %.2f, expected %.2f, %.2f" % (f, cx * 64 + fx_, cy * 64 + fy, wx, wy)
    assert any("effect target 320x240, tiling 5, 256 rows stored, pad 2" in l for l in logs), \
        "320x240 target is not laid out as Mesa lays it out"
    assert any("out of GPU memory for a 480x270 effect target" in l for l in logs)
    print("effects: %d jobs in %d frames well formed; levels, fault and no-memory paths as specified"
          % (sum(len(j) for j in frames.values()), len(frames)))
    # samples/fillcost runs to the end on the fake GPU (times mean nothing here)
    fc = tmp / ("fillcost.exe" if os.name == "nt" else "fillcost")
    cmd = [cc(), "-O1", "-Wall", "-Wno-unused-function", "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS",
           "-Iinclude", "-Iruntime/v3d", "-Iruntime/pgl", "runtime/pgl/pgl.c", "runtime/pgl/pgl_v3d.c",
           "runtime/pgl/pgl_fx.c", "tests/host/pgl_fx/fake_gpu.c", "tests/host/pgl_fx/pin_stub.c",
           "samples/fillcost/src/main.c", "-o", str(fc)]
    if os.name != "nt":
        cmd.append("-lm")
    subprocess.run(cmd, cwd=SDK, check=True)
    log = subprocess.run([str(fc)], check=True, capture_output=True, text=True).stdout
    assert "FILLCOST done: pgl_fx status 0" in log and log.count("FILLCOST fit shader=") == 7 \
        and "not available" not in log, log[-600:]
    print("samples/fillcost: runs every case to the end on the fake GPU")
    shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    main()
