# SPDX-License-Identifier: MIT
"""Compile a pair of native pgl shaders to a self-contained C header."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile

from prepare import CACHE, MESA

# One shared push-constant block for both stages. Offsets and sizes are
# expressed in 32-bit words throughout pgl.
TYPES = {"float": (1, 1), "vec2": (2, 2), "vec3": (3, 4), "vec4": (4, 4),
         "mat4": (16, 4), "int": (1, 1)}
UNIFORM = re.compile(r"\buniform\s+(?:(?:highp|mediump|lowp)\s+)?(\w+)\s+(\w+)\s*;")
ATTR = re.compile(r"layout\s*\(\s*location\s*=\s*(\d+)\s*\)\s*in\s+"
                  r"(?:(?:highp|mediump|lowp)\s+)?(vec[234]|float)\s+(\w+)\s*;")


def translate(vert, frag):
    params, attrs, fields = {}, {}, []
    offset = nsamp = 0
    sources = []
    for stage, src in enumerate((vert, frag)):
        src = re.sub(r"/\*.*?\*/|//[^\n]*", " ", src, flags=re.S)
        src = re.sub(r"^\s*#version\s+\d+.*$", "", src, flags=re.M)
        if re.search(r"\b(gl_FragCoord|gl_FrontFacing|gl_FragDepth|gl_PointSize|gl_ClipDistance|discard|flat|noperspective|centroid|layout\s*\(\s*binding)\b", src):
            raise ValueError("unsupported native shader input or output")
        if stage == 0:
            for loc, typ, name in ATTR.findall(src):
                i = int(loc)
                if i >= 4 or i in attrs:
                    raise ValueError("expected unique attribute locations 0..3")
                attrs[i] = (name, TYPES[typ][0])
        for typ, name in UNIFORM.findall(src):
            if typ == "sampler2D" and not stage:
                raise ValueError("texture sampling is fragment-only")
            if name in params:
                if params[name][0] != typ:
                    raise ValueError("uniform type mismatch for " + name)
                continue
            if typ == "sampler2D":
                params[name] = (typ, nsamp)
                nsamp += 1
            elif typ in TYPES:
                size, align = TYPES[typ]
                offset = (offset + align - 1) & -align
                fields.append(f"layout(offset={4*offset}) {typ} {name};")
                params[name] = (typ, offset)
                offset += size
            else:
                raise ValueError("unsupported uniform type " + typ)
        src = UNIFORM.sub("", src)
        if re.search(r"\b(uniform|buffer|shared|image[123]D)\b", src):
            raise ValueError("expected individual native scalar, vector, mat4 or sampler2D uniforms")
        sources.append(src)
    if nsamp > 2 or offset > 32 or not attrs:
        raise ValueError("need 1..4 attributes, at most 32 uniform words and 2 samplers")
    header = "#version 450\n"
    if fields:
        header += "layout(push_constant, std430) uniform PglParams {\n" + "\n".join(fields) + "\n};\n"
    samplers = "".join(f"layout(binding={i}) uniform sampler2D {n};\n"
                       for n, (t, i) in params.items() if t == "sampler2D")
    vs = header + "#define gl_VertexID gl_VertexIndex\n#define gl_InstanceID gl_InstanceIndex\n"
    vs += "#define main pgl_main\n" + sources[0] + """
#undef main
void main() {
    pgl_main();
    gl_Position.y = -gl_Position.y;
    gl_Position.z = (gl_Position.z + gl_Position.w) * 0.5;
}
"""
    return vs, header + samplers + sources[1], params, attrs


def capture(vs, fs):
    if not (CACHE / "compiler.so").exists():
        raise ValueError("run prepare.py first")
    with tempfile.TemporaryDirectory() as tmp:
        Path(tmp, "program.vert").write_text(vs)
        Path(tmp, "program.frag").write_text(fs)
        subprocess.run(["glslangValidator", "-V", "-l", "--auto-map-locations",
                        "program.vert", "program.frag"], cwd=tmp, check=True)
        env = dict(os.environ, V3D_GPU_ID="42", MESA_SHADER_CACHE_DISABLE="true", PGL_DUMP="1",
                   LD_LIBRARY_PATH=str(Path.home() / ".local/lib/x86_64-linux-gnu"),
                   LD_PRELOAD=str(MESA / "build/src/broadcom/drm-shim/libv3d_noop_drm_shim.so"))
        return subprocess.check_output([CACHE / "capture", CACHE / "compiler.so", "vert.spv",
                                        "program=frag.spv"], env=env, cwd=tmp,
                                       stderr=subprocess.STDOUT, text=True)


def parse(dump):
    stages, bindings = {}, {}
    if "PGL PIPELINE_BEGIN 0 program\n" not in dump or "PGL PIPELINE_END" not in dump:
        raise ValueError("incomplete Mesa capture, rerun prepare.py")
    body = dump.split("PGL PIPELINE_BEGIN 0 program\n")[1].split("PGL PIPELINE_END")[0]
    for line in body.splitlines():
        t = line.split()
        if not t or t[0] != "PGL":
            continue
        k = t[1]
        if k == "SHADER_BEGIN":
            sh = stages[t[2].split("=")[1]] = {"code": [], "words": []}
        elif k in ("TEX_BIND", "SMP_BIND"):
            bindings[k, int(t[2])] = int(t[3])
        elif k == "QPU":
            sh["code"].append(t[3])
        elif k == "UNIF":
            sh["words"].append((t[4].removeprefix("QUNIFORM_"), int(t[5], 16)))
        elif k in ("PROG", "VS", "FS"):
            for pair in t[2:]:
                key, value = pair.split("=")
                sh[key] = int(value, 0)
        elif k in ("VS_VATTR_SIZES", "VS_DRIVER_LOCATION_MAP"):
            sh[k] = list(map(int, t[2:]))
    return stages, bindings


def generate(name, vs, fs, params, attrs):
    stages, bindings = parse(capture(vs, fs))
    vertex, coord, frag = [stages["MESA_SHADER_" + n] for n in ("VERTEX", "VERTEX_BIN", "FRAGMENT")]
    lines = ["// Generated by tools/shaders/native/compile.py. Do not edit.",
             "#pragma once", "#include <pgl/program.h>", ""]
    tex_mask = 0

    def stage(tag, sh):
        nonlocal tex_mask
        unsupported = ("spill_size", "has_global_address", "has_control_barrier",
                       "separate_segments", "writes_psiz", "writes_z", "writes_z_from_fep",
                       "uses_pid", "lock_scoreboard_on_first_thrsw", "force_per_sample_msaa",
                       "centroid_flags0", "flat_shade_flags0", "noperspective_flags0")
        for key in unsupported:
            if sh.get(key):
                raise ValueError(f"{tag}: unsupported V3D program feature {key}")
        if sh.get("vcm_cache_size", 4) != 4 or sh["threads"] not in (2, 4):
            raise ValueError("unsupported vertex cache or thread count")
        ident = name + "_" + tag
        code, words = sh["code"], sh["words"]
        if not 0 < len(code) < 65536 or len(words) >= 65536:
            raise ValueError("program too large or empty")
        lines.append(f"static const uint64_t {ident}_code[] = {{")
        for i in range(0, len(code), 4):
            lines.append("    " + ", ".join(x + "ULL" for x in code[i:i+4]) + ",")
        lines.append("};")
        lines.append(f"static const struct pgl_word {ident}_words[] = {{")
        for kind, data in words:
            if kind in ("TMU_CONFIG_P0", "TMU_CONFIG_P1"):
                bind = bindings["TEX_BIND" if kind.endswith("0") else "SMP_BIND", data >> 24]
                if bind not in (0, 1) or tag != "fs":
                    raise ValueError("unsupported sampler")
                tex_mask |= 1 << bind
                data = (bind << 24) | (data & 0xffffff)
            elif kind == "UNIFORM":
                if data >= 32:
                    raise ValueError("uniform outside push constants")
            elif kind not in ("CONSTANT", "VIEWPORT_X_SCALE", "VIEWPORT_Y_SCALE",
                              "VIEWPORT_Z_SCALE", "VIEWPORT_Z_OFFSET"):
                raise ValueError("unsupported V3D uniform " + kind)
            lines.append(f"    {{PGL_WORD_{kind}, 0x{data:08x}}},")
        if not words:
            lines.append("    {0, 0},")
        lines.append("};")
        meta = [len(code), len(words), int(sh["threads"] == 4), sh["single_seg"],
                max(1, sh.get("vpm_input_size", 1)), sh.get("vpm_output_size", 1),
                sh.get("uses_vid", 0), sh.get("uses_iid", 0), sh.get("uses_biid", 0)]
        return f"    {{{ident}_code, {ident}_words, " + ", ".join(map(str, meta)) + "},"

    records = [stage("vs", vertex), stage("cs", coord), stage("fs", frag)]
    lines.append(f"static const struct pgl_param {name}_params[] = {{")
    for n, (typ, idx) in params.items():
        lines.append(f'    {{"{n}", PGL_PARAM_{typ.upper()}, {idx}}},')
    if not params:
        lines.append('    {"", 0, 0},')
    lines.append("};")
    # Mesa VERT_ATTRIB_GENERIC0 is slot 15 in this pinned compiler.
    inputs = {}
    for location, (n, size) in attrs.items():
        i = vertex["VS_DRIVER_LOCATION_MAP"][15 + location]
        if i == -1:
            continue
        v, c = vertex["VS_VATTR_SIZES"][i], coord["VS_VATTR_SIZES"][i]
        if c and coord["VS_DRIVER_LOCATION_MAP"][15 + location] != i:
            raise ValueError("vertex and coordinate attribute maps differ")
        inputs[i] = f'        {{"{n}", {location}, {size}, {v}, {c}}},'
    if not inputs or sorted(inputs) != list(range(len(inputs))) or not coord["VS_VATTR_SIZES"][0]:
        raise ValueError("first live attribute must contribute to position")
    if sum(vertex["VS_VATTR_SIZES"][len(inputs):]) or frag["num_inputs"] > 16:
        raise ValueError("unsupported vertex inputs or too many varyings")
    lines.extend([f"static const struct pgl_program_binary {name} = {{",
                  "    PGL_PROGRAM_VERSION,", *records,
                  f"    {name}_params, {len(params)}, {len(inputs)}, {frag['num_inputs']}, "
                  f"{frag['uses_center_w']}, {tex_mask}, {{",
                  *(inputs[i] for i in range(len(inputs))), "    }", "};", ""])
    return "\n".join(lines)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name")
    parser.add_argument("vertex", type=Path)
    parser.add_argument("fragment", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if not re.fullmatch(r"[A-Za-z_]\w*", args.name):
        parser.error("expected C identifier")
    try:
        # Validate in the original dialect before mapping to Vulkan builtins.
        subprocess.run(["glslangValidator", "-l", args.vertex, args.fragment], check=True)
        result = generate(args.name, *translate(args.vertex.read_text(), args.fragment.read_text()))
        args.output.write_text(result)
    except (ValueError, subprocess.CalledProcessError, KeyError, OSError) as exc:
        parser.error(str(getattr(exc, "output", None) or exc))
