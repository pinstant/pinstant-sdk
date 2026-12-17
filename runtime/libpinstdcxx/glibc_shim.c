// SPDX-License-Identifier: MIT
// glibc_shim.c - the C library calls the prebuilt libstdc++ (GCC 11, built for
// aarch64-linux-gnu) makes, served by the SDK libc. Single-threaded, "C" locale
// only, no exception unwinding (a throw ends in std::terminate -> abort).
// See docs/cxx-stdlib.md.
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <time.h>
#include <wchar.h>
#include <wctype.h>
#include <locale.h>
#include <ctype.h>
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

extern void pin_panic(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
extern uint64_t pin_time_us(void);
extern void pin_sleep_us(uint64_t us);

#define W __attribute__((weak))

// ------------------------------------------------------------ "C" locale
static unsigned short ctype_b[384];
static int ctype_lower[384], ctype_upper[384];
static const unsigned short *ctype_b_ptr;
static const int *ctype_lower_ptr, *ctype_upper_ptr;
static struct __locale_struct c_locale;
static int locale_ready;

static void locale_init(void)
{
    if (locale_ready)
        return;
    for (int i = -128; i < 256; i++) {
        int c = i;
        unsigned short m = 0;
        if (c >= 0 && c < 128) {
            if (isupper(c)) m |= _ISupper | _ISalpha | _ISalnum;
            if (islower(c)) m |= _ISlower | _ISalpha | _ISalnum;
            if (isdigit(c)) m |= _ISdigit | _ISalnum;
            if (isxdigit(c)) m |= _ISxdigit;
            if (isspace(c)) m |= _ISspace;
            if (c >= 32 && c < 127) m |= _ISprint;
            if (c > 32 && c < 127) m |= _ISgraph;
            if (c == ' ' || c == '\t') m |= _ISblank;
            if (c < 32 || c == 127) m |= _IScntrl;
            if (c > 32 && c < 127 && !isalnum(c)) m |= _ISpunct;
        }
        ctype_b[i + 128] = m;
        int b = i < 0 ? i : c;  // tables are indexed by signed and unsigned char
        ctype_lower[i + 128] = (b >= 'A' && b <= 'Z') ? b + 32 : b;
        ctype_upper[i + 128] = (b >= 'a' && b <= 'z') ? b - 32 : b;
    }
    ctype_b_ptr = ctype_b + 128;
    ctype_lower_ptr = ctype_lower + 128;
    ctype_upper_ptr = ctype_upper + 128;
    c_locale.__ctype_b = ctype_b_ptr;
    c_locale.__ctype_tolower = ctype_lower_ptr;
    c_locale.__ctype_toupper = ctype_upper_ptr;
    for (int i = 0; i < 13; i++)
        c_locale.__names[i] = "C";
    locale_ready = 1;
}

const unsigned short **__ctype_b_loc(void) { locale_init(); return &ctype_b_ptr; }
const int **__ctype_tolower_loc(void) { locale_init(); return &ctype_lower_ptr; }
const int **__ctype_toupper_loc(void) { locale_init(); return &ctype_upper_ptr; }

locale_t __newlocale(int mask, const char *name, locale_t base)
{
    (void)mask; (void)base;
    if (name && name[0] && strcmp(name, "C") && strcmp(name, "POSIX")) {
        errno = ENOENT;
        return 0;
    }
    locale_init();
    return &c_locale;
}
locale_t newlocale(int mask, const char *name, locale_t base) { return __newlocale(mask, name, base); }
locale_t __duplocale(locale_t l) { (void)l; locale_init(); return &c_locale; }
locale_t duplocale(locale_t l) { return __duplocale(l); }
void __freelocale(locale_t l) { (void)l; }
void freelocale(locale_t l) { (void)l; }
locale_t __uselocale(locale_t l) { (void)l; locale_init(); return &c_locale; }
locale_t uselocale(locale_t l) { return __uselocale(l); }
size_t __ctype_get_mb_cur_max(void) { return 1; }

char *__nl_langinfo_l(int item, locale_t l)
{
    (void)l;
    if (item == 14)         // CODESET
        return (char *)"ANSI_X3.4-1968";
    return (char *)"";
}

int isalpha_l(int c, locale_t l) { (void)l; return isalpha(c); }
int isdigit_l(int c, locale_t l) { (void)l; return isdigit(c); }
int isspace_l(int c, locale_t l) { (void)l; return isspace(c); }
int isupper_l(int c, locale_t l) { (void)l; return isupper(c); }
int islower_l(int c, locale_t l) { (void)l; return islower(c); }
int toupper_l(int c, locale_t l) { (void)l; return toupper(c); }
int tolower_l(int c, locale_t l) { (void)l; return tolower(c); }

double __strtod_l(const char *s, char **e, locale_t l) { (void)l; return strtod(s, e); }
float __strtof_l(const char *s, char **e, locale_t l) { (void)l; return strtof(s, e); }
long double __strtold_l(const char *s, char **e, locale_t l) { (void)l; return strtold(s, e); }
long double strtold_l(const char *s, char **e, locale_t l) { (void)l; return strtold(s, e); }
int __strcoll_l(const char *a, const char *b, locale_t l) { (void)l; return strcmp(a, b); }
size_t __strxfrm_l(char *d, const char *s, size_t n, locale_t l) { (void)l; return strxfrm(d, s, n); }
size_t __strftime_l(char *s, size_t n, const char *f, const struct tm *t, locale_t l)
{ (void)l; return strftime(s, n, f, t); }

// ------------------------------------------------------------ wide characters ("C": bytes = Latin-1)
wint_t btowc(int c) { return (c == EOF) ? WEOF : (wint_t)(unsigned char)c; }
int wctob(wint_t c) { return c < 256 ? (int)c : EOF; }
int mbsinit(const mbstate_t *ps) { return !ps || !ps->__count; }
size_t mbrtowc(wchar_t *pwc, const char *s, size_t n, mbstate_t *ps)
{
    (void)ps;
    if (!s) return 0;
    if (!n) return (size_t)-2;
    if (pwc) *pwc = (unsigned char)*s;
    return *s ? 1 : 0;
}
size_t mbrlen(const char *s, size_t n, mbstate_t *ps) { return mbrtowc(0, s, n, ps); }
size_t wcrtomb(char *s, wchar_t wc, mbstate_t *ps)
{
    (void)ps;
    if (!s) return 1;
    if ((unsigned)wc > 255) { errno = EILSEQ; return (size_t)-1; }
    *s = (char)wc;
    return 1;
}
size_t mbsnrtowcs(wchar_t *dst, const char **src, size_t nms, size_t len, mbstate_t *ps)
{
    (void)ps;
    const char *s = *src;
    size_t i = 0;
    for (; i < nms && (!dst || i < len); i++) {
        if (dst) dst[i] = (unsigned char)s[i];
        if (!s[i]) { if (dst) *src = 0; return i; }
    }
    if (dst) *src = s + i;
    return i;
}
size_t mbsrtowcs(wchar_t *dst, const char **src, size_t len, mbstate_t *ps)
{ return mbsnrtowcs(dst, src, (size_t)-1, len, ps); }
size_t wcsnrtombs(char *dst, const wchar_t **src, size_t nwc, size_t len, mbstate_t *ps)
{
    (void)ps;
    const wchar_t *s = *src;
    size_t i = 0;
    for (; i < nwc && (!dst || i < len); i++) {
        if ((unsigned)s[i] > 255) { errno = EILSEQ; return (size_t)-1; }
        if (dst) dst[i] = (char)s[i];
        if (!s[i]) { if (dst) *src = 0; return i; }
    }
    if (dst) *src = s + i;
    return i;
}
size_t wcsrtombs(char *dst, const wchar_t **src, size_t len, mbstate_t *ps)
{ return wcsnrtombs(dst, src, (size_t)-1, len, ps); }
size_t __mbsnrtowcs_chk(wchar_t *d, const char **s, size_t nms, size_t len, mbstate_t *ps, size_t dl)
{ (void)dl; return mbsnrtowcs(d, s, nms, len, ps); }
size_t __mbsrtowcs_chk(wchar_t *d, const char **s, size_t len, mbstate_t *ps, size_t dl)
{ (void)dl; return mbsrtowcs(d, s, len, ps); }
int mblen(const char *s, size_t n) { return s ? (n ? (*s != 0) : -1) : 0; }
int mbtowc(wchar_t *pwc, const char *s, size_t n) { return s ? (int)mbrtowc(pwc, s, n, 0) : 0; }
int wctomb(char *s, wchar_t wc) { return s ? (int)wcrtomb(s, wc, 0) : 0; }
size_t mbstowcs(wchar_t *d, const char *s, size_t n) { return mbsrtowcs(d, &s, n, 0); }
size_t wcstombs(char *d, const wchar_t *s, size_t n) { return wcsrtombs(d, &s, n, 0); }

size_t wcslen(const wchar_t *s) { size_t n = 0; while (s[n]) n++; return n; }
int wcscmp(const wchar_t *a, const wchar_t *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a < *b ? -1 : *a > *b;
}
int wcsncmp(const wchar_t *a, const wchar_t *b, size_t n)
{
    for (; n; n--, a++, b++) {
        if (*a != *b) return *a < *b ? -1 : 1;
        if (!*a) break;
    }
    return 0;
}
int wcscoll(const wchar_t *a, const wchar_t *b) { return wcscmp(a, b); }
int __wcscoll_l(const wchar_t *a, const wchar_t *b, locale_t l) { (void)l; return wcscmp(a, b); }
size_t wcsxfrm(wchar_t *d, const wchar_t *s, size_t n)
{
    size_t len = wcslen(s);
    if (n) { size_t c = len < n - 1 ? len : n - 1; memcpy(d, s, c * sizeof(wchar_t)); d[c] = 0; }
    return len;
}
size_t __wcsxfrm_l(wchar_t *d, const wchar_t *s, size_t n, locale_t l) { (void)l; return wcsxfrm(d, s, n); }
size_t wcsftime(wchar_t *s, size_t n, const wchar_t *f, const struct tm *t)
{
    char nf[256], out[512];
    size_t i = 0;
    for (; f[i] && i < sizeof nf - 1; i++) nf[i] = (char)f[i];
    nf[i] = 0;
    size_t r = strftime(out, sizeof out, nf, t);
    if (r >= n) return 0;
    for (i = 0; i <= r; i++) s[i] = (unsigned char)out[i];
    return r;
}
size_t __wcsftime_l(wchar_t *s, size_t n, const wchar_t *f, const struct tm *t, locale_t l)
{ (void)l; return wcsftime(s, n, f, t); }
wchar_t *wmemchr(const wchar_t *s, wchar_t c, size_t n)
{ for (; n; n--, s++) if (*s == c) return (wchar_t *)s; return 0; }
int wmemcmp(const wchar_t *a, const wchar_t *b, size_t n)
{ for (; n; n--, a++, b++) if (*a != *b) return *a < *b ? -1 : 1; return 0; }
wchar_t *wmemcpy(wchar_t *d, const wchar_t *s, size_t n) { return memcpy(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemmove(wchar_t *d, const wchar_t *s, size_t n) { return memmove(d, s, n * sizeof(wchar_t)); }
wchar_t *wmemset(wchar_t *d, wchar_t c, size_t n) { for (size_t i = 0; i < n; i++) d[i] = c; return d; }
wchar_t *__wmemcpy_chk(wchar_t *d, const wchar_t *s, size_t n, size_t dl) { (void)dl; return wmemcpy(d, s, n); }
wchar_t *__wmemmove_chk(wchar_t *d, const wchar_t *s, size_t n, size_t dl) { (void)dl; return wmemmove(d, s, n); }
wchar_t *__wmemset_chk(wchar_t *d, wchar_t c, size_t n, size_t dl) { (void)dl; return wmemset(d, c, n); }

wint_t getwc(FILE *f) { int c = fgetc(f); return c == EOF ? WEOF : (wint_t)(unsigned char)c; }
wint_t fgetwc(FILE *f) { return getwc(f); }
wint_t putwc(wchar_t c, FILE *f) { return fputc((int)(unsigned char)c, f) == EOF ? WEOF : (wint_t)c; }
wint_t fputwc(wchar_t c, FILE *f) { return putwc(c, f); }
wint_t ungetwc(wint_t c, FILE *f) { return c == WEOF || ungetc((int)c, f) == EOF ? WEOF : c; }

// classes: glibc wctype_t values are opaque; ours are the ctype_b mask bits
wctype_t wctype(const char *name)
{
    static const struct { const char *n; unsigned short m; } k[] = {
        {"alnum", _ISalnum}, {"alpha", _ISalpha}, {"blank", _ISblank}, {"cntrl", _IScntrl},
        {"digit", _ISdigit}, {"graph", _ISgraph}, {"lower", _ISlower}, {"print", _ISprint},
        {"punct", _ISpunct}, {"space", _ISspace}, {"upper", _ISupper}, {"xdigit", _ISxdigit}};
    for (unsigned i = 0; i < sizeof k / sizeof k[0]; i++)
        if (!strcmp(name, k[i].n)) return k[i].m;
    return 0;
}
wctype_t __wctype_l(const char *name, locale_t l) { (void)l; return wctype(name); }
int iswctype(wint_t c, wctype_t t)
{
    locale_init();
    return c < 128 ? (ctype_b[c + 128] & t) != 0 : 0;
}
int __iswctype_l(wint_t c, wctype_t t, locale_t l) { (void)l; return iswctype(c, t); }
wint_t towlower(wint_t c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
wint_t towupper(wint_t c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
wint_t __towlower_l(wint_t c, locale_t l) { (void)l; return towlower(c); }
wint_t __towupper_l(wint_t c, locale_t l) { (void)l; return towupper(c); }

// ------------------------------------------------------------ messages, iconv
char *gettext(const char *m) { return (char *)m; }
char *dgettext(const char *d, const char *m) { (void)d; return (char *)m; }
char *textdomain(const char *d) { (void)d; return (char *)"messages"; }
char *bindtextdomain(const char *d, const char *dir) { (void)d; (void)dir; return 0; }
char *bind_textdomain_codeset(const char *d, const char *c) { (void)d; (void)c; return 0; }
void *iconv_open(const char *to, const char *from) { (void)to; (void)from; errno = EINVAL; return (void *)-1; }
size_t iconv(void *cd, char **in, size_t *inl, char **out, size_t *outl)
{ (void)cd; (void)in; (void)inl; (void)out; (void)outl; errno = EBADF; return (size_t)-1; }
int iconv_close(void *cd) { (void)cd; return 0; }

// ------------------------------------------------------------ files (glibc's 64-bit names)
FILE *fopen64(const char *n, const char *m) { return fopen(n, m); }
int fseeko64(FILE *f, long o, int w) { return fseeko(f, o, w); }
long ftello64(FILE *f) { return ftello(f); }
long lseek64(int fd, long o, int w) { return lseek(fd, o, w); }
int open64(const char *p, int fl, int mode) { return open(p, fl, mode); }

// glibc aarch64 struct stat (asm-generic layout)
struct glibc_stat {
    unsigned long st_dev, st_ino;
    unsigned int st_mode, st_nlink, st_uid, st_gid;
    unsigned long st_rdev, pad1;
    long st_size;
    int st_blksize, pad2;
    long st_blocks;
    long st_atime_s, st_atime_ns, st_mtime_s, st_mtime_ns, st_ctime_s, st_ctime_ns;
    int unused[2];
};
static int to_glibc_stat(int r, const struct stat *s, struct glibc_stat *g)
{
    if (r) return r;
    memset(g, 0, sizeof *g);
    g->st_dev = s->st_dev; g->st_ino = s->st_ino; g->st_mode = s->st_mode; g->st_nlink = s->st_nlink;
    g->st_size = s->st_size; g->st_blksize = (int)s->st_blksize; g->st_blocks = s->st_blocks;
    g->st_atime_s = s->st_atime; g->st_mtime_s = s->st_mtime; g->st_ctime_s = s->st_ctime;
    return 0;
}
int fstat64(int fd, struct glibc_stat *g) { struct stat s; return to_glibc_stat(fstat(fd, &s), &s, g); }
int stat64(const char *p, struct glibc_stat *g) { struct stat s; return to_glibc_stat(stat(p, &s), &s, g); }

int ioctl(int fd, unsigned long req, ...) { (void)fd; (void)req; errno = ENOTTY; return -1; }
int poll(void *fds, unsigned long n, int timeout) { (void)fds; (void)n; (void)timeout; return 0; }
struct iovec_ { void *base; size_t len; };
long writev(int fd, const struct iovec_ *iov, int cnt)
{
    long total = 0;
    for (int i = 0; i < cnt; i++) {
        long w = write(fd, iov[i].base, iov[i].len);
        if (w < 0) return total ? total : -1;
        total += w;
        if ((size_t)w < iov[i].len) break;
    }
    return total;
}

int fgetpos(FILE *f, fpos_t *p) { long o = ftell(f); if (o < 0) return -1; memset(p, 0, sizeof *p); p->__pos = o; return 0; }
int fsetpos(FILE *f, const fpos_t *p) { return fseek(f, p->__pos, SEEK_SET); }
int vsscanf(const char *s, const char *fmt, va_list ap)
{
    // the SDK libc has sscanf(...) only; forward through a small fixed-arity call
    void *a[16];
    for (int i = 0; i < 16; i++) a[i] = va_arg(ap, void *);
    return sscanf(s, fmt, a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7],
                  a[8], a[9], a[10], a[11], a[12], a[13], a[14], a[15]);
}
int scanf(const char *fmt, ...) { (void)fmt; return EOF; }
int vscanf(const char *fmt, va_list ap) { (void)fmt; (void)ap; return EOF; }

int __sprintf_chk(char *s, int flag, size_t slen, const char *fmt, ...)
{
    (void)flag;
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, slen, fmt, ap);
    va_end(ap);
    return r;
}
int __snprintf_chk(char *s, size_t n, int flag, size_t slen, const char *fmt, ...)
{
    (void)flag; (void)slen;
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(s, n, fmt, ap);
    va_end(ap);
    return r;
}
int __vsnprintf_chk(char *s, size_t n, int flag, size_t slen, const char *fmt, va_list ap)
{ (void)flag; (void)slen; return vsnprintf(s, n, fmt, ap); }
void *__memcpy_chk(void *d, const void *s, size_t n, size_t dl) { (void)dl; return memcpy(d, s, n); }
void *__memmove_chk(void *d, const void *s, size_t n, size_t dl) { (void)dl; return memmove(d, s, n); }
void *__memset_chk(void *d, int c, size_t n, size_t dl) { (void)dl; return memset(d, c, n); }

// ------------------------------------------------------------ process, clocks, floating point
void _Exit(int code) { exit(code); }
void quick_exit(int code) { exit(code); }
int at_quick_exit(void (*fn)(void)) { (void)fn; return 0; }
int clock_gettime(clockid_t id, struct timespec *ts)
{
    if (id == CLOCK_REALTIME) {
        ts->tv_sec = time(0);
        ts->tv_nsec = (long)(pin_time_us() % 1000000u) * 1000;
    } else {
        uint64_t us = pin_time_us();
        ts->tv_sec = (time_t)(us / 1000000u);
        ts->tv_nsec = (long)(us % 1000000u) * 1000;
    }
    return 0;
}
int timespec_get(struct timespec *ts, int base) { if (base != TIME_UTC) return 0; clock_gettime(CLOCK_REALTIME, ts); return base; }
int nanosleep(const struct timespec *req, struct timespec *rem)
{
    pin_sleep_us((uint64_t)req->tv_sec * 1000000u + (uint64_t)req->tv_nsec / 1000u);
    if (rem) { rem->tv_sec = 0; rem->tv_nsec = 0; }
    return 0;
}
int sched_yield(void) { return 0; }
int fegetround(void) { return 0; }          // FE_TONEAREST: the only mode used
int fesetround(int mode) { return mode == 0 ? 0 : -1; }

uintptr_t __stack_chk_guard = 0x5eed0f5eed0f5eedull;
void __stack_chk_fail(void) { pin_panic("C++ runtime: stack protector tripped"); }
char __libc_single_threaded = 1;
unsigned long __getauxval(unsigned long type) { (void)type; return 0; }   // libgcc: no LSE probe
unsigned long getauxval(unsigned long type) { (void)type; return 0; }
// libgcc's unwinder finds no frames (the SDK drops .eh_frame): a throw terminates
int dl_iterate_phdr(int (*cb)(void *, size_t, void *), void *data) { (void)cb; (void)data; return 0; }

// ------------------------------------------------------------ threads: one thread, locks always succeed
int pthread_once(pthread_once_t *o, void (*fn)(void)) { if (!*o) { *o = 1; fn(); } return 0; }
static void *keys[64];
static void (*key_dtor[64])(void *);
static unsigned nkeys;
int pthread_key_create(pthread_key_t *k, void (*d)(void *))
{ if (nkeys >= 64) return EAGAIN; key_dtor[nkeys] = d; *k = nkeys++; return 0; }
int pthread_key_delete(pthread_key_t k) { (void)k; return 0; }
void *pthread_getspecific(pthread_key_t k) { return k < 64 ? keys[k] : 0; }
int pthread_setspecific(pthread_key_t k, const void *v) { if (k >= 64) return EINVAL; keys[k] = (void *)v; return 0; }
int pthread_mutex_init(pthread_mutex_t *m, const pthread_mutexattr_t *a) { (void)a; memset(m, 0, sizeof *m); return 0; }
int pthread_mutex_destroy(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_lock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_trylock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_unlock(pthread_mutex_t *m) { (void)m; return 0; }
int pthread_mutex_timedlock(pthread_mutex_t *m, const struct timespec *t) { (void)m; (void)t; return 0; }
int pthread_mutex_clocklock(pthread_mutex_t *m, int c, const struct timespec *t) { (void)m; (void)c; (void)t; return 0; }
int pthread_mutexattr_init(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_mutexattr_settype(pthread_mutexattr_t *a, int t) { (void)a; (void)t; return 0; }
int pthread_mutexattr_destroy(pthread_mutexattr_t *a) { (void)a; return 0; }
int pthread_cond_init(pthread_cond_t *c, const pthread_condattr_t *a) { (void)c; (void)a; return 0; }
int pthread_cond_destroy(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_signal(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_broadcast(pthread_cond_t *c) { (void)c; return 0; }
int pthread_cond_wait(pthread_cond_t *c, pthread_mutex_t *m)
{ (void)c; (void)m; pin_panic("C++ runtime: condition_variable wait with one thread would never wake"); }
int pthread_cond_timedwait(pthread_cond_t *c, pthread_mutex_t *m, const struct timespec *t)
{ (void)c; (void)m; (void)t; return ETIMEDOUT; }
int pthread_cond_clockwait(pthread_cond_t *c, pthread_mutex_t *m, int k, const struct timespec *t)
{ (void)c; (void)m; (void)k; (void)t; return ETIMEDOUT; }
int pthread_rwlock_init(pthread_rwlock_t *l, const pthread_rwlockattr_t *a) { (void)l; (void)a; return 0; }
int pthread_rwlock_destroy(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_rwlock_rdlock(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_rwlock_tryrdlock(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_rwlock_wrlock(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_rwlock_trywrlock(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_rwlock_unlock(pthread_rwlock_t *l) { (void)l; return 0; }
int pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg)
{ (void)t; (void)a; (void)fn; (void)arg; return EAGAIN; }
int pthread_join(pthread_t t, void **r) { (void)t; (void)r; return ESRCH; }
int pthread_detach(pthread_t t) { (void)t; return 0; }
int pthread_equal(pthread_t a, pthread_t b) { return a == b; }
pthread_t pthread_self(void) { return 1; }
int pthread_cancel(pthread_t t) { (void)t; return ESRCH; }
int pthread_setcancelstate(int s, int *old) { (void)s; if (old) *old = 0; return 0; }

// ------------------------------------------------------------ C++ ABI pieces kept out of TLS
// libstdc++'s eh_globals.o and its call_once state use thread-local storage, which the
// SDK does not have. These plain globals are linked first and keep those objects out.
struct cxa_eh_globals { void *caught; unsigned int uncaught; };
static struct cxa_eh_globals eh_globals;
struct cxa_eh_globals *__cxa_get_globals(void) { return &eh_globals; }
struct cxa_eh_globals *__cxa_get_globals_fast(void) { return &eh_globals; }
