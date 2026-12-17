# OpenGL ES with pgl-gles

Use `pgl-gles` for runtime GLSL and OpenGL ES on the Pi 400. It links Mesa's
state tracker, GLSL compiler and Gallium V3D driver into the program. The
game uses ordinary OpenGL ES calls. Four Pinstant functions handle the window
and context. Native `pgl` games can combine [immediate drawing](graphics-pgl.md)
with [offline-compiled programs](../tools/shaders/native/README.md).

## Starting a project

From an SDK checkout, use the updated Python CLI or a native CLI built
from this revision. The C and C++ templates draw a moving triangle.

```sh
python tools/pin.py new org.example.sky sky --template 3d --graphics gles
python tools/pin.py package sky
python tools/pin.py package samples/gles
```

For C++ add `--lang cpp` to the first command. In an existing project, add
`"pgl-gles"` to `build.libs` in `pin.json`. Choose only one of `pgl-gles`,
`pgl` and `pinvulkan`. The GL libraries export overlapping names and each
presentation backend owns the foreground plane. Python needs the
`zstandard` module or the `zstd` command for the first build. The SDK
verifies the compressed and unpacked library hashes. A local cache lives
in `lib/aarch64/`. The compiled driver adds roughly 11 MiB to the loaded
image of the starter. Packages include the relevant license files.

## Context and presentation

Include [pgl_gles.h](../include/pgl/pgl_gles.h) and `<GLES2/gl2.h>`.
Use `<GLES3/gl3.h>` or `<GLES3/gl31.h>` when using those interfaces.
Query the version and extensions on the actual context before using
optional features. A declaration or a function pointer alone cannot
establish support.

```c
#include <pinstant/pin.h>
#include <pinstant/pin_input.h>
#include <pgl/pgl_gles.h>
#include <GLES2/gl2.h>

int pin_main(int argc, char **argv)
{
    int result = pgl_es_init(640, 360);
    if (result < 0) return result;
    glViewport(0, 0, 640, 360);
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        glClearColor(0.08f, 0.15f, 0.35f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        /* Draw here. Bind framebuffer 0 for the final pass. */
        result = pgl_es_swap_buffers();
        if (result < 0) break;
    }
    pgl_es_shutdown();
    return result;
}
```

- `pgl_es_init(width, height)` creates one current context on the game main
  thread. Use a fixed internal resolution for its lifetime. Each dimension
  must be 1 through 4096 and allocations must fit GPU memory. Start at
  640×360. Colour buffers have eight bits per channel, with 24-bit depth
  and 8-bit stencil. The display plane is opaque.
- `pgl_es_get_proc_address(name)` supplies GL function pointers for engine
  loaders while the context is current. Games can also link directly.
- `pgl_es_swap_buffers()` submits pending work, waits for completion and
  commits the rendered buffer to the OS. The next back buffer has undefined
  contents. Redraw every frame. The display path uses two linear V3D
  buffers and the SDK plane API without CPU pixel copies.
- `pgl_es_shutdown()` releases the display and context resources. Stop all
  rendering first. Both init and swap return zero on success or a negative
  Pinstant error code. Check shader and program logs and use `glGetError`
  for GL diagnostics.

## Porting an engine

Replace desktop window creation, swap and proc lookup with the functions
above. Select the engine's GLES shaders and its single-threaded renderer.
There is no EGL, SDL window, GLX, desktop OpenGL context, shared context,
Linux file descriptor interop or background shader compilation. The
adapter maps Gallium buffer objects, command submission and in-process
fences to the same kernel GPU ABI used by other Pinstant applications.
All GL and driver calls belong on the main thread. The fixed-function
library still has its own command generation.

## Validation

[GLES Horizon](../samples/gles/src/main.c) first checks the depth and stencil
formats, an invalid shader diagnostic and context recreation. It then
compiles and links two programs and draws indexed geometry to a texture.
A second pass samples that texture
into the default framebuffer. The startup check reads four known pixels
from each target. The animation performs no readbacks. Escape or gamepad
Back exits.

On a Pi 400 with V3D 4.2, Mesa reported OpenGL ES 3.1 and GLSL ES 3.10.
Both pixel checks passed. The 640×360 sample presented 480 frames in
8.05 seconds including presentation waits. A separate UZDoom trial used
its GLES renderer to run Freedoom E1M1 with the HUD visible at 960×540.
It presented 1,200 frames in 20 seconds without remote capture. These are
smoke tests. The first target is ES 2.0 applications. Full API conformance,
all ES 3.x paths, sustained performance and memory pressure remain untested.

See the [driver build notes](../prebuilt/pgl-gles/README.md) for the
pinned sources and cross-build procedure.
