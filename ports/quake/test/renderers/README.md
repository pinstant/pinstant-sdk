# GLQuake renderer comparison

The game and GLQuake engine now use the programmable native pgl path for
ordinary lightmapped surfaces. The test also builds the earlier immediate
renderer on native pgl and on Mesa GLES. See Pinstant issue 18.

## Pi 400 results

14 December 2026, V3D 4.2.14.0, 60 Hz, Quake shareware 1.06. Each row
covers 360 measured frames of the same demo after warmup. All six runs
had 360 GPU submissions, zero dropped draws and zero intervals over 25 ms.

| Resolution | Renderer | Mean work | Median | 95th percentile | Mean GPU wait |
|---|---|---:|---:|---:|---:|
| 1280×720 | Native immediate | 3.75 ms | 3.67 ms | 4.91 ms | 3.18 ms |
| 1280×720 | Immediate over GLES | 5.32 ms | 5.13 ms | 6.71 ms | 4.11 ms |
| 1280×720 | Native programmable | **2.84 ms** | 2.75 ms | 3.87 ms | 2.34 ms |
| 1920×1080 | Native immediate | 7.60 ms | 7.66 ms | 9.60 ms | 7.03 ms |
| 1920×1080 | Immediate over GLES | 10.39 ms | 10.31 ms | 12.67 ms | 9.16 ms |
| 1920×1080 | Native programmable | **5.61 ms** | 5.70 ms | 7.13 ms | 5.11 ms |

Native programmable used 24% less mean frame work at 720p and 26% less
at 1080p compared with native immediate. It uploads static vertices once
per map, groups visible triangles by texture and lightmap within each
brush, and samples both textures in one pass. The immediate paths submitted
15,909 draws and 2,095,212 vertices. Programmable submitted 15,022 draws
and 1,677,675 indices or immediate vertices. The first one-pass version,
before grouping by lightmap, took 2.90 and 5.69 ms with 24,006 draws.

The immediate results come from the original SDK comparison at `b618af9`,
with a fresh 720p native baseline of 3.751 ms. Only measurements at
2100 MHz ARM and 400 MHz V3D with no active throttle bits are shown.
The Pi reported undervoltage and clock changes on two grouped runs.
Those took 3.04 and 6.42 ms respectively and still held 60 Hz.

The final frame of each run was captured at 960×540 after timing ended.
Across the first 510 rows, excluding the OS overlay, the 99th percentile
absolute RGB channel difference from immediate native was one level out
of 255 for both variants at both resolutions. The mean absolute difference
for the programmable path was 0.073. This checks one scaled frame per run.
Other maps, dynamic lighting cases, Duo and sustained play need separate
testing. The comparison measures the effect of changing the GLQuake
renderer as well as the API. It is not a general comparison of driver speed.

## Reproduce

From the SDK root with the standard toolchain and the original
`ports/quake/data/id1/pak0.pak` installed, use three fresh working
directories outside the checkout. The script verifies the shareware
PAK hash and builds a local package in each directory's `dist/`.

```sh
python ports/quake/test/renderers/build.py v3d ../quake-test-native
python ports/quake/test/renderers/build.py modern ../quake-test-modern
python ports/quake/test/renderers/build.py gles ../quake-test-gles
```

Add `--width 1920 --height 1080` to all three commands for the larger target.
Test the packages in turn. They share the private ID
`local.pinstant.quakebench`. Uninstall the previous test package before
installing the next one. Keep the original game, engine and user saves
separate. The test launches directly into `demo1` with sound enabled,
holds the last image for about six seconds and exits automatically.
Record the `QBENCH` lines from the kernel log. Reject runs with an
invalid sample, dropped draws, active throttle flags, changing clocks
or unexpected draw and vertex counts for that variant. Use the explicit `QBENCH start`
line to identify the backend. GLQuake's own renderer string identifies
the pgl front end in all three builds.

## Method

- Only the modern build enables `PGL_QUAKE_MODERN`. Test-only linker
  wrappers supply a fixed 1/60-second host step, wait for full sign-on
  and skip the first 60 rendered demo frames. Quake's timedemo reads a
  demo message per frame independently of display pacing.
- A process-local copy of the SDK ABI table forwards GPU submissions,
  waits and display commits to the original functions. Work time runs
  from the start of the host frame to entry into display commit. This
  includes simulation and drawing, excludes the vsync wait, and covers
  the same boundaries in all three builds. GPU wait measures time inside
  `gpu_wait`. It is part of work time and can overlap earlier GPU work.
  Frame intervals use the monotonic clock after each completed swap.
- The GLES build gives pgl's public GL functions a private prefix to avoid
  collisions with Mesa symbols. It uses the same pgl CPU transforms,
  triangle assembly and state batching. The test backend streams contiguous
  vertex batches to a VBO. It implements the colour, texture and alpha-test
  paths required by GLQuake at a fixed size. It uses GLES 3 features for
  row uploads and attachment invalidation. Shell effects, live textures,
  changing the render size and Duo are outside this experiment.
- Updating a texture after a queued draw sampled it forced a second GPU
  job on six measured frames. All six exceeded 25 ms at 1080p. For these
  updates the backend now uploads the complete updated mip chain from
  pgl's CPU copy to a new object. Earlier draws keep their original object
  until the GPU finishes the frame. Both 1080p repeats then completed all
  six updates with a single job per frame and no missed refreshes.
