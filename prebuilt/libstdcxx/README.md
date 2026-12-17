# libstdc++ for `"cxx_stdlib": "libstdc++"`

GNU libstdc++ and libgcc from GCC 11.4.0, as packaged by Ubuntu 22.04 for the
`aarch64-linux-gnu` cross compiler (`libstdc++-11-dev-arm64-cross`,
`libgcc-11-dev-arm64-cross`, version `11.4.0-1ubuntu1~22.04.3cross1`).
Guide: [docs/cxx-stdlib.md](../../docs/cxx-stdlib.md).

| | |
|---|---|
| `include/` | the C++ headers (`/usr/aarch64-linux-gnu/include/c++/11`), with the changes below |
| `aarch64/*.a.zst` | `libstdc++.a`, `libgcc.a`, `libgcc_eh.a`, zstd; `pin build` unpacks them to `lib/aarch64/` |
| `provenance.json` | package versions and SHA-256 of each archive |
| `licenses/` | GPL-3.0 and Debian's copyright file for GCC 11, which has the GCC Runtime Library Exception 3.1 |

Changes to the headers:

- `aarch64-linux-gnu/bits/c++config.h`: `_GLIBCXX_HAVE_TLS` is left undefined
  (the SDK has no thread-local storage; `std::call_once` then uses the
  global state in `runtime/libpinstdcxx/once.cc`).
- Left out: `ext/pb_ds/`, `parallel/`, `bits/stdc++.h`, `bits/extc++.h`,
  `bits/stdtr1c++.h`.

The archives are unchanged. Licence: GPL-3.0-or-later WITH GCC-exception-3.1.
The GCC source is at <https://gcc.gnu.org/> (release 11.4.0) and in Ubuntu's
`gcc-11-cross` source package.
