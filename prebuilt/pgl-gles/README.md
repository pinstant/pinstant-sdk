# Rebuilding pgl-gles

Regular games use the verified archive via `pin build`. The instructions
here are for driver maintainers. See [the graphics guide](../../docs/gles.md)
for the API, limitations and hardware validation.

This build uses Mesa commit `6be233ccd4e4d24ffa8db6530c67729d2027a21c`.
It targets the AArch64 Pinstant ABI on Pi 4 / 400. The host used for the
shipped archive was Ubuntu 22.04 on WSL, with an ext4 working directory,
GCC 11.4 AArch64 cross tools, binutils, LLD, Meson 1.10.1 and Ninja 1.13.
The SDK C runtime and C++ support archives must already exist under
`lib/aarch64`. Run `python tools/pin.py sdk` with the SDK LLVM toolchain
before building the driver. Use a current Mesa Git checkout containing
the exact commit, or the V3DV source cache named in the script.

```sh
# From the SDK root, with the Linux cross toolchain and build utilities installed.
python3 -m venv /tmp/pgl-env
. /tmp/pgl-env/bin/activate
pip install meson==1.10.1 ninja==1.13.0 mako pyyaml packaging zstandard
mkdir -p "$HOME/pgl-build"
JOBS=8 bash tools/gles/rebuild.sh /path/to/mesa "$HOME/pgl-build"
```

Host dependencies include GCC and G++, gcc/g++-aarch64-linux-gnu,
binutils-aarch64-linux-gnu, libc6-dev-arm64-cross, lld, pkg-config,
bison, flex, Python development files and CMake. Meson uses the pinned
libdrm 2.4.133 wrap for the DRM types. The wrap downloads its source
when absent. Pinstant implements the queue and memory operations.

The script takes a private copy of the Mesa sources, applies
`tools/gles/patch.py`, builds the static driver and links a probe. The
driver uses the main thread for all dispatch. It has no host TLS.
The V3D transport translates buffer operations and saves immutable
fence snapshots. TFU copies use Gallium's GPU blitter. The final
partial link keeps the public GLES and Pinstant entry points and
localizes compiler and runtime internals. It includes a private subset
of the GCC 11 runtime and SDK C++ support objects so C callers need no
additional C++ libraries.

Check the output in the generated working directory. Run the printed
`pack.py` command to refresh the archive and provenance in this checkout.
The archive hash can vary across toolchain versions. When changing Mesa,
review the pinned sources, the five driver edits, licenses, Khronos headers
and the exported API. Then run the SDK graphics tests and check both
sample passes and exit on the Pi before committing the new archive.
