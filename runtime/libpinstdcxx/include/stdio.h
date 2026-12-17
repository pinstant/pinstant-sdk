/* stdio.h - the SDK libc's, plus what libstdc++'s <cstdio> names (libpinstdcxx). */
#include_next <stdio.h>
#ifndef _PIN_CXX_STDIO_H
#define _PIN_CXX_STDIO_H
#include <features.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { long __pos; struct { int __count; unsigned int __value; } __state; } fpos_t;
int fgetpos(FILE *f, fpos_t *pos);
int fsetpos(FILE *f, const fpos_t *pos);
int scanf(const char *fmt, ...);
int vscanf(const char *fmt, va_list ap);
int vsscanf(const char *s, const char *fmt, va_list ap);
#ifdef __cplusplus
}
#endif
#endif
