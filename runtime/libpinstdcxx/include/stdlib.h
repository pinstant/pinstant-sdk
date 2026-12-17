/* stdlib.h - the SDK libc's, plus what libstdc++'s <cstdlib> names (libpinstdcxx). */
#include_next <stdlib.h>
#ifndef _PIN_CXX_STDLIB_H
#define _PIN_CXX_STDLIB_H
#include <features.h>
#ifdef __cplusplus
extern "C" {
#endif
#define MB_CUR_MAX 1
int    mblen(const char *s, size_t n);
int    mbtowc(wchar_t *pwc, const char *s, size_t n);
int    wctomb(char *s, wchar_t wc);
size_t mbstowcs(wchar_t *d, const char *s, size_t n);
size_t wcstombs(char *d, const wchar_t *s, size_t n);
void   _Exit(int code) __attribute__((noreturn));
void   quick_exit(int code) __attribute__((noreturn));
int    at_quick_exit(void (*fn)(void));
#ifdef __cplusplus
}
#endif
#endif
