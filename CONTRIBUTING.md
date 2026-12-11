# Contributing

Thanks for helping. This file covers the rules for changes to the SDK
itself. For writing games, see [docs/getting-started.md](docs/getting-started.md).

## Licence

- The SDK is **MIT** ([LICENSE](LICENSE)). By contributing you agree that
  your contribution is released under the MIT licence.
- Every source file starts with an SPDX header and a copyright line:

  ```c
  // SPDX-License-Identifier: MIT
  // Copyright (c) 2026 The Pinstant SDK authors
  ```

  Use the comment style of the file type (`#` for Python and shell scripts).
  Generated files and third-party files keep their original notice and say
  where they come from.
- **No GPL-derived code in the MIT parts.** Do not copy or adapt code from
  Linux, GNU projects, the Quake source or any other GPL/LGPL/AGPL code into
  `include/`, `runtime/`, `tools/` or `rust/`. GPL code may only live in its
  own port folder with its own licence (like `ports/quake/`).
- Third-party code under a permissive licence (MIT, BSD, zlib, public domain)
  is fine. Keep its notice and add it to [THIRD_PARTY.md](THIRD_PARTY.md).

## The kernel ABI is append-only

[`include/pinstant/pin_abi.h`](include/pinstant/pin_abi.h) is the only contract
between games and the kernel. Games already built must keep working.

- Within a major version, only **append** new entries at the end of
  `struct pin_abi` (below the "Append new entries below this line only"
  marker). Never reorder, remove, or change the signature or meaning of an
  existing entry.
- Never change the size or layout of an existing struct. Put new fields in a
  new struct (or in a reserved tail marked as such). Update the size asserts
  at the bottom of the header when you add a struct.
- Each appended batch bumps `PIN_ABI_MINOR`. Document how games detect it
  (`PIN_ABI_HAS`).
- Use fixed-size types, natural alignment and explicit padding.
- The kernel keeps a verbatim copy of `pin_abi.h`. ABI changes must be agreed
  with the kernel side and land in both projects.
- v1 is at `1.0-rc2` and not frozen yet. It freezes once Quake runs as a
  package on hardware. After that the rules above apply without exceptions.

Everything else (libpin, libc, pgl, libpinsys, tools) is linked into games
statically and may change between SDK releases. Keep public headers
source-compatible within a SemVer major, and note changes in
[CHANGELOG.md](CHANGELOG.md).

## Testing

Run these before you send a change:

```sh
python tools/pin.py doctor
python tools/pin.py sdk --force                  # rebuild every SDK library

# build and package every sample (Rust samples need cargo + the target)
for s in hello hello-cpp hello-rust saves shell triangle triangle-rust; do
    python tools/pin.py package samples/$s || break
done
python tools/pin.py package ports/quake          # needs ports/quake/data/id1/pak0.pak

python tests/host/run_pinsys_tests.py            # libpinsys host tests
python tests/host/run_pgl_fx_tests.py            # pgl back-end and effects, on a fake GPU
```

- `run_pinsys_tests.py` needs a host `clang`, the Python `zstandard` module
  and a packaged `samples/hello`. It uses the marketplace server's delta
  builder from the console project (`--console <path>`, default
  `../Pi400ConsoleProject`). `--server <url>` adds live marketplace calls.
- Changes to pgl or the GPU back-end: run `samples/triangle` and the Quake
  port on hardware if you can, and say in the change whether you did.
- Changes to `tools/pinpkg`: check that the samples still validate and that
  bad art is still rejected.

## Commit style

- One logical change per commit.
- Subject line: a short summary, optionally prefixed with the area
  (`pgl: ...`, `libpinsys: ...`, `tools/shaders: ...`). No trailing period.
- Body: a blank line, then what changed and why, as short bullet points.
- Mention docs you updated. Keep `docs/` in step with the code.

## Style

- C: C11-style freestanding code, 4-space indent, no dynamic allocation in hot
  paths, no global constructors in C++ runtime code.
- Keep comments short and plain. Write docs in plain English with short
  sentences; no emojis.
