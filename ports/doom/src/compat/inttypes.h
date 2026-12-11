/* inttypes.h - minimal stand-in for the Doom port (the SDK libc has none).
 * Part of the GPL-2.0 Doom engine port (ports/doom). */
#ifndef DOOM_COMPAT_INTTYPES_H
#define DOOM_COMPAT_INTTYPES_H
#include <stdint.h>
#define PRId32 "d"
#define PRIi32 "i"
#define PRIu32 "u"
#define PRIx32 "x"
#define PRId64 "lld"
#define PRIu64 "llu"
#define PRIx64 "llx"
#endif
