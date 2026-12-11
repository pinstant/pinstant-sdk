/*
 * sb_libc.c - the hosted-C functions the SameBoy core calls that the
 * Pinstant SDK libc does not have (yet): strerror, vasprintf, exp2.
 * Copyright (c) 2026 The Pinstant authors. Expat (MIT) licence.
 */
#ifdef PINSTANT
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

char *strerror(int e)
{
    static char b[24];
    snprintf(b, sizeof b, "error %d", e);
    return b;
}

int vasprintf(char **out, const char *fmt, va_list ap)
{
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    if (n < 0) { *out = NULL; return -1; }
    char *s = malloc((size_t)n + 1);
    if (!s) { *out = NULL; return -1; }
    vsnprintf(s, (size_t)n + 1, fmt, ap);
    *out = s;
    return n;
}

double exp2(double x)
{
    volatile double two = 2.0;                   /* keep the compiler from turning this back into exp2() */
    return pow(two, x);
}
#endif
