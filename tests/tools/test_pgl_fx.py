"""The C twins of the pgl effect programs compute what the GLSL computes. MIT.

runtime: pgl_fx_shaders.h holds QPU code Mesa compiled from
tools/shaders/fx/shaders/*.frag. Host previews draw the same effects with
include/pgl/pgl_fx_ref.h. This test runs the GLSL sources on this PC's GPU
(moderngl, OpenGL 3.3) and the C twins on the same inputs and textures and
compares the results. Texture lookups in the GLSL are done with texelFetch
and an explicit bilinear mix, so only the arithmetic is compared (a GPU's own
filter uses 8-bit weights). Skipped where there is no OpenGL or moderngl.

Also here (no GPU needed): the generated header is what the committed dump
generates, and the header's program table agrees with pgl_fx.h.
"""
import os, re, shutil, struct, subprocess, sys
from pathlib import Path
import pytest

SDK = Path(__file__).resolve().parents[2]
FX = SDK / "tools/shaders/fx"

PRE = '''
uniform int uRep;
vec4 fx_texel(sampler2D s, ivec2 p) {
    ivec2 n = textureSize(s, 0);
    if (uRep != 0) p = ((p %% n) + n) %% n; else p = clamp(p, ivec2(0), n - 1);
    return texelFetch(s, p, 0);
}
vec4 fx_bil(sampler2D s, vec2 uv) {
    vec2 q = uv * vec2(textureSize(s, 0)) - 0.5;
    vec2 f = floor(q), a = q - f;
    ivec2 i = ivec2(f);
    return mix(mix(fx_texel(s, i), fx_texel(s, i + ivec2(1, 0)), a.x),
               mix(fx_texel(s, i + ivec2(0, 1)), fx_texel(s, i + ivec2(1, 1)), a.x), a.y);
}
vec2 v_uv; vec4 v_col;
'''
POST = '''
void main() {
    float fx = floor(gl_FragCoord.x) / %(N)d.0, fy = floor(gl_FragCoord.y) / %(N)d.0;
    %(inputs)s
    fx_main();
}
'''
INPUTS = {
    "portal": "v_uv = vec2(fx, -6.0 + 110.0 * fy); v_col = vec4(0.3 * fx, 1.0, 0.8, 1.0);",
    "glass": "v_uv = vec2(fx, fy); v_col = vec4(fy, fx, 0.9, 0.03);",
    "blur_down": "v_uv = vec2(fx, fy); v_col = vec4(1.0, 0.9, 0.8, 1.0);",
    "blur_up": "v_uv = vec2(fx, fy); v_col = vec4(1.0, 0.9, 0.8, 1.0);",
}


def to_gl330(src, name, n):
    src = src.replace("#version 450", "#version 330 core")
    src = re.sub(r"layout\(set = 0, binding = \d\) uniform sampler2D", "uniform sampler2D", src)
    src = src.replace("layout(push_constant) uniform P", "layout(std140) uniform P")
    src = re.sub(r"layout\(location = \d\) in (vec\d) (\w+);", "", src)
    src = src.replace("texture(", "fx_bil(").replace("void main()", "void fx_main()")
    head, rest = src.split("\n", 1)
    return head + "\n" + PRE.replace("%%", "%") + rest + POST % {"N": n, "inputs": INPUTS[name]}


def host_cc():
    for c in (os.environ.get("CC"), "clang", "cc", "gcc"):
        if c and shutil.which(c):
            return c
    return None


def test_header_is_what_the_dump_generates(tmp_path):
    out = tmp_path / "h.h"
    subprocess.run([sys.executable, str(FX / "gen_pgl_fx.py"), "-o", str(out)], check=True, capture_output=True)
    assert out.read_bytes().replace(b"\r\n", b"\n") == \
        (SDK / "runtime/v3d/pgl_fx_shaders.h").read_bytes().replace(b"\r\n", b"\n")


def test_program_numbers_and_parameter_counts_agree():
    api = (SDK / "include/pgl/pgl_fx.h").read_text()
    hdr = (SDK / "runtime/v3d/pgl_fx_shaders.h").read_text()
    front = (SDK / "runtime/pgl/pgl.c").read_text()
    nums = {m.group(1): int(m.group(2)) for m in re.finditer(r"(PGL_FX_[A-Z_]+) = (\d+),", api)}
    order = re.search(r"enum \{ (.*?), PGL_FX_PROGRAM_COUNT \};", hdr).group(1).split(", ")
    for i, e in enumerate(order):
        assert nums[e[:-4]] == i + 1, e           # header index + 1 == public number
    table = re.findall(r'\{ "(\w+)", pgl_fx_\w+_code, \d+, pgl_fx_\w+_unif, \d+, (\d+), (\d+),', hdr)
    nparams = [int(x) for x in re.search(r"fx_nparams\[PGL_FX_PROGRAMS\] = \{ (.*?) \};", front).group(1).split(", ")]
    assert nparams[1:] == [int(p) for _, _, p in table]
    assert int(re.search(r"#define PGL_FX_API (\d+)", api).group(1)) == \
        int(re.search(r"#define PGL_FX_SHADERS_API (\d+)", hdr).group(1))


def test_c_twins_match_the_glsl(tmp_path):
    moderngl = pytest.importorskip("moderngl")
    np = pytest.importorskip("numpy")
    cc = host_cc()
    if not cc:
        pytest.skip("no host C compiler")
    try:
        ctx = moderngl.create_standalone_context(require=330)
    except Exception as e:                      # no GPU / no driver on this machine
        pytest.skip("no OpenGL 3.3 context: %s" % e)
    exe = tmp_path / ("ref_dump.exe" if os.name == "nt" else "ref_dump")
    cmd = [cc, "-O1", "-D_USE_MATH_DEFINES", "-D_CRT_SECURE_NO_WARNINGS", "-I", str(SDK / "include"),
           str(SDK / "tests/host/pgl_fx/ref_dump.c"), str(SDK / "runtime/pgl/pgl_fx.c"), "-o", str(exe)]
    if os.name != "nt":
        cmd.append("-lm")
    subprocess.run(cmd, check=True, capture_output=True)
    subprocess.run([str(exe), str(tmp_path / "ref.bin")], check=True)
    raw = (tmp_path / "ref.bin").read_bytes()
    n, ts = struct.unpack_from("<ii", raw, 0)
    o = 8
    tex = []
    for _ in range(3):
        tex.append(raw[o:o + ts * ts * 4]); o += ts * ts * 4
    pp = np.frombuffer(raw, np.float32, 32, o); o += 128
    ref = np.frombuffer(raw, np.float32, 4 * n * n * 4, o).reshape(4, n, n, 4)
    noise, ta, tb = [ctx.texture((ts, ts), 4, t) for t in tex]
    fbo = ctx.framebuffer([ctx.texture((n, n), 4, dtype="f4")])
    vs = "#version 330 core\nin vec2 p; void main() { gl_Position = vec4(p, 0.0, 1.0); }"
    quad = ctx.buffer(np.array([-1, -1, 3, -1, -1, 3], "f4").tobytes())
    cases = [("portal", pp, {"tex": noise}, 1),
             ("glass", np.array([0.05, 0.04, 0.06, 0.7], "f4"), {"tex": ta, "tex2": tb}, 0),
             ("blur_down", np.array([1 / ts, 1 / ts, 0, 0], "f4"), {"tex": ta}, 0),
             ("blur_up", np.array([1 / ts, 1 / ts, 0, 0], "f4"), {"tex": ta}, 0)]
    for k, (name, params, samplers, rep) in enumerate(cases):
        prog = ctx.program(vertex_shader=vs,
                           fragment_shader=to_gl330((FX / "shaders" / (name + ".frag")).read_text(), name, n))
        ubo = ctx.buffer(np.asarray(params, "f4").tobytes().ljust(128, b"\0"))
        ubo.bind_to_uniform_block(0)
        prog["P"].binding = 0
        prog["uRep"].value = rep
        for unit, (sn, t) in enumerate(samplers.items()):
            t.use(unit); prog[sn].value = unit
        fbo.use(); fbo.clear()
        ctx.vertex_array(prog, [(quad, "2f", "p")]).render(moderngl.TRIANGLES)
        got = np.frombuffer(fbo.read(components=4, dtype="f4"), np.float32).reshape(n, n, 4)
        err = np.abs(got - ref[k])
        assert float(ref[k].max()) > 0.05, name + ": the test inputs give an empty result"
        assert float(err.max()) < 2e-3, "%s: C twin and GLSL differ by up to %g" % (name, float(err.max()))
