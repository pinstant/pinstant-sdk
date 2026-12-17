# SPDX-License-Identifier: MIT
"""Build a private V3DV shader compiler with descriptor reflection."""
import os
from pathlib import Path
import shlex
import subprocess

HERE = Path(__file__).resolve().parent
MESA = Path(os.environ.get("V3DTOOL", Path.home() / "v3dtool")).resolve() / "mesa"
CACHE = Path(os.environ.get("PGL_COMPILER", Path.home() / ".cache/pgl-compiler")).resolve()

# Descriptor order is an internal Mesa decision. Export the actual binding
# for each index, including Mesa's two reserved sampler slots.
REFLECT = r"""
      if (pgl_dump_enabled() && gl_stage == MESA_SHADER_FRAGMENT) {
         struct v3dv_descriptor_maps *maps = pipeline->shared_data->maps[p_stage->stage];
         for (unsigned i = 0; i < maps->texture_map.num_desc; i++)
            fprintf(stderr, "PGL TEX_BIND %u %d\n", i, maps->texture_map.binding[i]);
         for (unsigned i = 2; i < maps->sampler_map.num_desc; i++)
            fprintf(stderr, "PGL SMP_BIND %u %d\n", i, maps->sampler_map.binding[i]);
      }
"""


def prepare():
    revision = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=MESA, text=True).strip()
    if revision != "2e34725b845a24e0444918d71f9836452b6d146c":
        raise SystemExit("The native shader compiler requires Mesa 2e34725b845a (see README.md)")
    build = MESA / "build"
    target = "src/broadcom/vulkan/libvulkan_broadcom.so"
    src = "src/broadcom/vulkan/v3dv_pipeline.c"
    source = (MESA / src).read_text()
    hook = "      pgl_dump_variant("
    if source.count(hook) != 1:
        raise SystemExit("Prepare the instrumented Mesa build with pgl/run_pgl_capture.sh first")
    CACHE.mkdir(parents=True, exist_ok=True)
    (CACHE / "compiler.c").write_text(source.replace(hook, REFLECT + hook))
    # Reuse the reference build without changing its worktree or library.
    commands = subprocess.check_output(["ninja", "-t", "commands", target], cwd=build, text=True)
    obj = target + ".p/v3dv_pipeline.c.o"
    for suffix in (" -c ../" + src, None):
        cmd, = [s for s in commands.splitlines() if obj in s and
                (s.endswith(suffix) if suffix else " -o " + target + " " in s)]
        args = [a.replace(obj, str(CACHE / "compiler.o")) for a in shlex.split(cmd)]
        args[args.index("../" + src if suffix else target)] = str(CACHE / ("compiler.c" if suffix else "compiler.so"))
        subprocess.run(args, cwd=build, check=True)
    subprocess.run(["gcc", "-O2", "-DPGL_NATIVE", "-I" + str(MESA / "include"),
                    str(HERE.parent / "fx/fx_capture.c"), "-o", str(CACHE / "capture"), "-ldl"], check=True)


if __name__ == "__main__":
    prepare()
