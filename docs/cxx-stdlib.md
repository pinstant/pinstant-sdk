# The full C++ standard library (libstdc++)

By default C++ in the SDK is freestanding: no exceptions, no RTTI and a small
header subset in `include/c++/` (`<array>`, `<algorithm>`, `<utility>`, ...).
A project that needs the whole C++17 library (`std::string`, `std::vector`,
`unordered_map`, `std::function`, iostreams, `<regex>`, `<random>`, ...) sets

```json
"build": { "lang": "cpp", "cxx_stdlib": "libstdc++" }
```

and `pin build` then compiles against GNU libstdc++ (GCC 11.4) and links it.
Nothing changes for projects without the key.

## What you get

- The libstdc++ headers in `prebuilt/libstdcxx/include/`, compiled with
  `-fno-exceptions -fno-rtti` like all SDK C++.
- The prebuilt `libstdc++.a`, `libgcc.a` and `libgcc_eh.a` from Ubuntu 22.04's
  `aarch64-linux-gnu` cross packages (`prebuilt/libstdcxx/provenance.json`),
  unpacked to `lib/aarch64/` on first use and checked by SHA-256.
- `libpinstdcxx.a` (`runtime/libpinstdcxx/`): the glibc functions that
  libstdc++ calls, served by the SDK libc, and the extra C headers
  (`<wchar.h>`, `<pthread.h>`, `<locale.h>` additions, C99 `<math.h>`, ...).
  Its include folder comes before the SDK libc headers for C and C++ files.

About 600 KB of code for a program that uses streams, locales and regex.

## Limits

- **Exceptions end the program.** The library itself is built with
  exceptions, but the SDK drops `.eh_frame`, so a `throw` (`std::stoi("x")`,
  `vector::at` out of range, `bad_alloc`) goes to `std::terminate` and aborts.
  Check inputs first (`std::from_chars`, `strtol`).
- **One thread.** Mutexes always lock, `std::thread` fails to start
  (terminate), a `condition_variable` wait panics. Use the SDK's worker API
  (docs/threads-experimental.md) for threads, not `std::thread`.
- **"C" locale only.** Named locales fail; wide characters are Latin-1.
- **Files** go through the SDK libc (`fopen`), so `std::ifstream` /
  `std::ofstream` paths are the game's sandbox paths (docs/files-and-saves.md).
  `std::filesystem` is not available.
- No thread-local storage: the vendored `c++config.h` leaves
  `_GLIBCXX_HAVE_TLS` undefined, and `libpinstdcxx` replaces the two
  libstdc++ objects that use TLS (`eh_globals.o`, `mutex.o`).

## Licences

libstdc++ and libgcc are GPL-3.0-or-later **with the GCC Runtime Library
Exception 3.1**, which lets you ship programs compiled against them under any
licence. Packages that use it should list it in `manifest.third_party` and
ship `prebuilt/libstdcxx/licenses/` in `build.licenses`. `runtime/libpinstdcxx`
is MIT.

Sample: `samples/hello-stdcxx`.
