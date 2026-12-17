# Native pgl shaders

Use native pgl when a game can build its shader pairs ahead of time.
The Pi loads compiled V3D 4.2 programs, reads vertex and index buffers
directly and submits through the same command lists as immediate draws.
For runtime GLSL, framebuffer objects or the broader GLES API use
[pgl-gles](../../../docs/gles.md). Select one library per executable.

## Using a program

Keep `"libs": ["pgl"]` and include `<GL/gl.h>` and `<pgl/pgl.h>`.
Include the generated header in one translation unit. Its static data
must remain available until the last frame using it has finished. Treat
it as executable application code. Use trusted build outputs only.

```c
#include <GL/gl.h>
#include <pgl/pgl.h>
#include "world_program.h"

// After pgl_init, once for the program.
GLuint world = pglCreateProgram(&quake_world);
glUseProgram(world);
GLint mvp = glGetUniformLocation(world, "mvp");
glUniform1i(glGetUniformLocation(world, "diffuse"), 0);
glUniform1i(glGetUniformLocation(world, "illumination"), 1);

// Per draw, given a VAO holding the attribute and index buffer bindings.
float matrix[16];
pglGetMVP(matrix);
glUniformMatrix4fv(mvp, 1, GL_FALSE, matrix);
glActiveTexture(GL_TEXTURE1);
glBindTexture(GL_TEXTURE_2D, lightmap);
glActiveTexture(GL_TEXTURE0);
glBindTexture(GL_TEXTURE_2D, surface);
glBindVertexArray(vao);
glDrawElements(GL_TRIANGLES, count, GL_UNSIGNED_INT, 0);
glBindVertexArray(0);
glUseProgram(0);
```

See [GLQuake](../../../ports/quake/src/pgl_world.h) for a complete
draw path and [the hardware check](../../../tests/host/pgl_native/check.c)
for instancing and updates between queued draws. Call `glDeleteProgram`,
`glDeleteBuffers` and `glDeleteVertexArrays` when done. `pgl_shutdown`
also releases them.

## Native subset

[GL/pgl_native.h](../../../include/GL/pgl_native.h) lists the functions.
The version string still identifies the original pgl subset. This API
does not advertise desktop GL or GLES conformance.

| Area | Supported |
|---|---|
| Drawing | `glDrawArrays`, `glDrawElements` and their `Instanced` forms with triangles, triangle strips and fans. Unsigned byte, short or int indices. Pointers are byte offsets into bound buffers. |
| Storage | Up to 511 named buffers, 127 named VAOs plus VAO 0 and 63 programs. `glBufferData` and `glBufferSubData` preserve data used by earlier queued draws. Index ranges are checked on the CPU. |
| Inputs | Four explicit locations. Enable all active inputs. Match their declared component counts, using floats or normalized unsigned bytes. `glVertexAttribDivisor` accepts 0 through 65535. The first live attribute must contribute to position. |
| Programs | `pglCreateProgram` installs a compiled pair. Use `glUseProgram`, `glGetAttribLocation`, `glGetUniformLocation` and the uniform setters. Program zero returns to immediate drawing. |
| Parameters | Up to 128 shared bytes after alignment. Individual `float`, `int`, `vec2`, `vec3`, `vec4` and `mat4` declarations. Use `glUniform1i`, `glUniform1f` through `glUniform4f`, or `glUniformMatrix4fv` with count 1 and transpose false. `pglGetMVP` supplies projection times modelview from the immediate stacks. |
| Textures | Up to two fragment `sampler2D` uniforms. Set their unit numbers with `glUniform1i`. Bind complete 2D images before drawing. Unit zero supplies immediate-mode textures. |
| Render state | Viewport, depth range, depth test and mask, blend factors, culling, color mask and render size share the immediate path. Shader output supplies color directly. Draws replay into pgl effect layers and backdrops. The automatic unchanged-draw hash conservatively skips reuse after a programmable draw. |

Use `glGetError` after setup or a draw to catch invalid ranges,
unsupported enums, missing inputs and allocation failures. A zero program
name signals creation failure. The current path supports one smooth
floating-point color output, up to 16 interpolated components, and no
user uniform blocks, fragment depth, discard, shader storage or image
operations. See the compiler checks for V3D-specific limits.

## Building shader pairs

The generated headers are checked in. Ordinary builds need no Mesa
checkout. For shader development use Linux or WSL with Python 3.10+,
glslangValidator (tested with 11.8.0), gcc and Ninja. The compiler uses
the same instrumented Mesa reference build as the fixed programs. If
preparing it from scratch, start with a fresh reference directory,
pin Mesa before running the build script, then run the capture script
from a scratch copy to keep its diagnostic dumps outside the SDK.

```sh
# From the SDK root. Skip these setup steps for a prepared reference tree.
mkdir -p `/v3dtool/mesa
git -C `/v3dtool/mesa init
git -C `/v3dtool/mesa fetch --depth 1 https://gitlab.freedesktop.org/mesa/mesa.git 2e34725b845a24e0444918d71f9836452b6d146c
git -C `/v3dtool/mesa checkout --detach FETCH_HEAD
bash tools/shaders/build_mesa_ref.sh
cp -R tools/shaders/pgl `/v3dtool/pgl
bash `/v3dtool/pgl/run_pgl_capture.sh

# Prepare once, repeat after rebuilding the reference compiler.
python3 tools/shaders/native/prepare.py
```

`prepare.py` links a private copy of the V3DV compiler with descriptor
reflection in `~/.cache/pgl-compiler`. It reuses the reference build's
objects and leaves that build untouched. `V3DTOOL` selects an existing
reference root and `PGL_COMPILER` selects the compiler cache.

Write a `.vert` and `.frag` pair with ordinary GL clip coordinates.
The tested dialects are GLSL 330 core and GLSL ES 310. Use explicit
`layout(location = n)` on each vertex input, matching names for stage
interfaces, and one plain global declaration per uniform. Avoid macros
around declarations. The compiler validates the original pair, maps
parameters to one push-constant block, adjusts clip space, then runs
glslang and Mesa on the host. The generated header contains code,
attribute layouts, descriptor mappings and uniform streams.

```sh
q=ports/quake/src
t=tests/host/pgl_native
python3 tools/shaders/native/compile.py quake_world "$q/world.vert" "$q/world.frag" "$q/world_program.h"
python3 tools/shaders/native/compile.py check_program "$t/check.vert" "$t/check.frag" "$t/check.h"
PGL_REGENERATE=1 python3 tools/shaders/native/test_compile.py
python3 tests/host/run_pgl_native_tests.py
python3 tests/host/run_pgl_fx_tests.py
```

For a device check, build `tests/host/pgl_native/check.c` as the sole
application source in a pgl sample with `check.h` alongside. The host
checks resource lifetime and validation with a fake GPU. The Pi test
also reads four pixels from the completed frame and expects red, green,
blue and white. Both paths exercise a backdrop replay after deleting
the original GL objects.
