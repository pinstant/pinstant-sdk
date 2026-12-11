/* sb_compat.h - force-included into every SameBoy core file on Pinstant
 * (pin.json: -include sb_compat.h). Supplies the few hosted-C bits the SDK
 * libc does not have. MIT (like the SameBoy core), the Pinstant authors. */
#ifndef SB_COMPAT_H
#define SB_COMPAT_H
#ifdef PINSTANT
#include <stdarg.h>
#include <sys/types.h>
#include <time.h>
/* Prototypes for the stand-ins in src/sb_libc.c (SDK libc lacks them), so
 * nothing is implicitly declared (an error from clang 16 on). */
char *strerror(int e);
int vasprintf(char **out, const char *fmt, va_list ap);
double exp2(double x);
#ifndef alloca
#define alloca(n) __builtin_alloca(n)
#endif
/* struct tm / localtime / mktime, for the Workboy accessory (UTC; the
 * console has no time zone). */
#ifndef PIN_LIBC_HAS_TM                 /* SDK 1.0 libc has them (time.h) */
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
static inline long sb_days_from_civil(long y, unsigned m, unsigned d)
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long)doe - 719468;
}
static inline struct tm *localtime(const time_t *t)
{
    static struct tm r;
    long z = *t / 86400, s = *t % 86400;
    if (s < 0) { s += 86400; z--; }
    r.tm_wday = (int)((z + 4) % 7 + 7) % 7;
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long y = (long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    r.tm_year = (int)(y - 1900); r.tm_mon = (int)m - 1; r.tm_mday = (int)d;
    r.tm_hour = (int)(s / 3600); r.tm_min = (int)(s / 60 % 60); r.tm_sec = (int)(s % 60);
    r.tm_yday = (int)(z - 719468 - sb_days_from_civil(y, 1, 1)); r.tm_isdst = 0;
    return &r;
}
static inline time_t mktime(struct tm *tm)
{
    return (time_t)(sb_days_from_civil(tm->tm_year + 1900L, (unsigned)tm->tm_mon + 1, (unsigned)tm->tm_mday) * 86400L
                    + tm->tm_hour * 3600L + tm->tm_min * 60L + tm->tm_sec);
}
#endif
#endif
#endif
