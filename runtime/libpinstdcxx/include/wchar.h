/* wchar.h - glibc-ABI wide-character declarations for the prebuilt libstdc++.
   C locale only; implemented in libpinstdcxx (runtime/libpinstdcxx). */
#ifndef _WCHAR_H
#define _WCHAR_H 1
#include <features.h>
#include <stddef.h>
#include <stdarg.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
#ifndef __wint_t_defined
#define __wint_t_defined 1
typedef unsigned int wint_t;
#endif
typedef struct {
    int __count;
    union { unsigned int __wch; char __wchb[4]; } __value;
} __mbstate_t;
typedef __mbstate_t mbstate_t;
#define __mbstate_t_defined 1
#ifndef WEOF
#define WEOF (0xffffffffu)
#endif
#ifndef WCHAR_MIN
#define WCHAR_MIN __WCHAR_MIN__
#define WCHAR_MAX __WCHAR_MAX__
#endif
#ifndef __WCHAR_MIN__
#define __WCHAR_MIN__ (-__WCHAR_MAX__ - 1)
#endif
struct tm;
wint_t btowc(int c);
int wctob(wint_t c);
size_t mbrlen(const char *s, size_t n, mbstate_t *ps);
size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps);
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps);
int mbsinit(const mbstate_t *ps);
size_t mbsrtowcs(wchar_t *dst, const char **src, size_t len, mbstate_t *ps);
size_t wcsrtombs(char *dst, const wchar_t **src, size_t len, mbstate_t *ps);
size_t mbsnrtowcs(wchar_t *dst, const char **src, size_t nms, size_t len, mbstate_t *ps);
size_t wcsnrtombs(char *dst, const wchar_t **src, size_t nwc, size_t len, mbstate_t *ps);
wint_t fgetwc(FILE *f);
wchar_t *fgetws(wchar_t *s, int n, FILE *f);
wint_t fputwc(wchar_t c, FILE *f);
int fputws(const wchar_t *s, FILE *f);
int fwide(FILE *f, int mode);
int fwprintf(FILE *f, const wchar_t *fmt, ...);
int fwscanf(FILE *f, const wchar_t *fmt, ...);
wint_t getwc(FILE *f);
wint_t getwchar(void);
wint_t putwc(wchar_t c, FILE *f);
wint_t putwchar(wchar_t c);
int swprintf(wchar_t *s, size_t n, const wchar_t *fmt, ...);
int swscanf(const wchar_t *s, const wchar_t *fmt, ...);
wint_t ungetwc(wint_t c, FILE *f);
int vfwprintf(FILE *f, const wchar_t *fmt, va_list ap);
int vfwscanf(FILE *f, const wchar_t *fmt, va_list ap);
int vswprintf(wchar_t *s, size_t n, const wchar_t *fmt, va_list ap);
int vswscanf(const wchar_t *s, const wchar_t *fmt, va_list ap);
int vwprintf(const wchar_t *fmt, va_list ap);
int vwscanf(const wchar_t *fmt, va_list ap);
int wprintf(const wchar_t *fmt, ...);
int wscanf(const wchar_t *fmt, ...);
wchar_t *wcscat(wchar_t *d, const wchar_t *s);
wchar_t *wcschr(const wchar_t *s, wchar_t c);
int wcscmp(const wchar_t *a, const wchar_t *b);
int wcscoll(const wchar_t *a, const wchar_t *b);
wchar_t *wcscpy(wchar_t *d, const wchar_t *s);
size_t wcscspn(const wchar_t *s, const wchar_t *r);
size_t wcsftime(wchar_t *s, size_t n, const wchar_t *fmt, const struct tm *t);
size_t wcslen(const wchar_t *s);
wchar_t *wcsncat(wchar_t *d, const wchar_t *s, size_t n);
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wcsncpy(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wcspbrk(const wchar_t *s, const wchar_t *a);
wchar_t *wcsrchr(const wchar_t *s, wchar_t c);
size_t wcsspn(const wchar_t *s, const wchar_t *a);
wchar_t *wcsstr(const wchar_t *h, const wchar_t *n);
double wcstod(const wchar_t *s, wchar_t **e);
float wcstof(const wchar_t *s, wchar_t **e);
long double wcstold(const wchar_t *s, wchar_t **e);
wchar_t *wcstok(wchar_t *s, const wchar_t *d, wchar_t **p);
long wcstol(const wchar_t *s, wchar_t **e, int b);
unsigned long wcstoul(const wchar_t *s, wchar_t **e, int b);
long long wcstoll(const wchar_t *s, wchar_t **e, int b);
unsigned long long wcstoull(const wchar_t *s, wchar_t **e, int b);
size_t wcsxfrm(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n);
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n);
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n);
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n);
#ifdef __cplusplus
}
#endif
#endif
