// SPDX-License-Identifier: MIT
// test_libm.c - the SDK libm (runtime/libm, symbols prefixed pin_ by
// tests/host/run_libm_test.sh) against the host's glibc: max error in ulp
// per function over sweeps and special values.
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <float.h>

#define D1(n) double pin_##n(double);
#define D2(n) double pin_##n(double, double);
#define F1(n) float pin_##n(float);
#define F2(n) float pin_##n(float, float);
D1(sin) D1(cos) D1(tan) D1(asin) D1(acos) D1(atan) D2(atan2) D1(sinh) D1(cosh) D1(tanh) D1(asinh) D1(acosh) D1(atanh)
D1(exp) D1(exp2) D1(expm1) D1(log) D1(log2) D1(log10) D1(log1p) D2(pow) D1(cbrt) D2(hypot) D2(fmod) D2(remainder)
D1(rint) D1(trunc) D1(round) D2(copysign) D2(fmin) D2(fmax) D2(fdim) D1(logb)
F1(sinf) F1(cosf) F1(tanf) F1(asinf) F1(acosf) F1(atanf) F2(atan2f) F1(sinhf) F1(coshf) F1(tanhf) F1(asinhf) F1(acoshf) F1(atanhf)
F1(expf) F1(exp2f) F1(expm1f) F1(logf) F1(log2f) F1(log10f) F1(log1pf) F2(powf) F1(cbrtf) F2(hypotf) F2(fmodf) F2(remainderf)
F1(truncf) F1(roundf) F1(sqrtf) F1(floorf) F1(ceilf)
double pin_frexp(double, int *); double pin_ldexp(double, int); double pin_scalbn(double, int); double pin_modf(double, double *);
float pin_frexpf(float, int *); float pin_ldexpf(float, int); float pin_modff(float, float *);
long pin_lround(double); long pin_lrint(double); int pin_ilogb(double);

static int fails;
static double ulp_d(double got, double want)
{
    if (isnan(want)) return isnan(got) ? 0 : 1e9;
    if (isinf(want)) return got == want ? 0 : 1e9;
    if (got == want) return 0;
    if (isnan(got) || isinf(got)) return 1e9;
    double u = fabs(want) < DBL_MIN ? DBL_TRUE_MIN : nextafter(fabs(want), INFINITY) - fabs(want);
    return fabs(got - want) / u;
}
static double ulp_f(float got, float want)
{
    if (isnan(want)) return isnan(got) ? 0 : 1e9;
    if (isinf(want)) return got == want ? 0 : 1e9;
    if (got == want) return 0;
    if (isnan(got) || isinf(got)) return 1e9;
    float u = fabsf(want) < FLT_MIN ? FLT_TRUE_MIN : nextafterf(fabsf(want), INFINITY) - fabsf(want);
    return fabs((double)got - (double)want) / u;
}

struct res { const char *name; double max; double at, at2; };
static void report(struct res *r, double lim)
{
    int bad = r->max > lim;
    printf("  %-11s max %8.2f ulp%s", r->name, r->max, bad ? "  <-- FAIL" : "");
    if (r->max > 0) printf("  (at %.17g%s%.17g)", r->at, r->at2 == r->at2 ? ", " : "", r->at2 == r->at2 ? r->at2 : 0.0);
    printf("\n");
    fails += bad;
}

// sweep a 1-arg function over [lo, hi] (n points, plus log-spaced)
#define SWEEP1(R, pf, hf, lo, hi, ulpf, T) do {                                          \
    R.max = 0; R.at2 = NAN;                                                                 \
    for (int i = 0; i <= 20000; i++) {                                                     \
        double x = (lo) + ((hi) - (lo)) * i / 20000.0;                                     \
        T xv = (T)x;                                                                        \
        double e = ulpf(pf(xv), hf(xv));                                                    \
        if (e > R.max) { R.max = e; R.at = xv; }                                            \
    }                                                                                       \
} while (0)
#define SWEEP2(R, pf, hf, lo, hi, lo2, hi2, ulpf, T) do {                                \
    R.max = 0;                                                                              \
    for (int i = 0; i <= 300; i++) for (int j = 0; j <= 300; j++) {                        \
        T x = (T)((lo) + ((hi) - (lo)) * i / 300.0), y = (T)((lo2) + ((hi2) - (lo2)) * j / 300.0); \
        double e = ulpf(pf(x, y), hf(x, y));                                                \
        if (e > R.max) { R.max = e; R.at = x; R.at2 = y; }                                  \
    }                                                                                       \
} while (0)

int main(void)
{
    struct res r;
    printf("double:\n");
#define TD1(n, lo, hi, lim) do { r.name = #n; SWEEP1(r, pin_##n, n, lo, hi, ulp_d, double); report(&r, lim); } while (0)
#define TD2(n, lo, hi, lo2, hi2, lim) do { r.name = #n; SWEEP2(r, pin_##n, n, lo, hi, lo2, hi2, ulp_d, double); report(&r, lim); } while (0)
    TD1(sin, -100, 100, 8); TD1(cos, -100, 100, 8); TD1(tan, -1.5, 1.5, 8);
    TD1(asin, -1, 1, 8); TD1(acos, -1, 1, 8); TD1(atan, -50, 50, 8); TD2(atan2, -10, 10, -10, 10, 8);
    TD1(sinh, -30, 30, 8); TD1(cosh, -30, 30, 8); TD1(tanh, -20, 20, 8);
    TD1(asinh, -1e3, 1e3, 8); TD1(acosh, 1, 1e3, 8); TD1(atanh, -0.999, 0.999, 8);
    TD1(exp, -700, 700, 8); TD1(exp2, -1000, 1000, 8); TD1(expm1, -5, 5, 8); TD1(expm1, -1e-3, 1e-3, 8);
    TD1(log, 1e-6, 1e6, 8); TD1(log2, 1e-6, 1e6, 8); TD1(log10, 1e-3, 1e6, 8); TD1(log1p, -0.999, 10, 8); TD1(log1p, -1e-3, 1e-3, 8);
    TD2(pow, 0.01, 10, -10, 10, 128);            // exp(y log x): error grows with |y log x|
    TD1(cbrt, -1e6, 1e6, 2); TD2(hypot, -1e3, 1e3, -1e3, 1e3, 2);
    TD2(fmod, -1e6, 1e6, -7.3, 7.3, 0); TD2(remainder, -1e6, 1e6, -7.3, 7.3, 0);
    TD2(fmod, -1e300, 1e300, 1e-3, 3, 0);
    TD1(rint, -1e3, 1e3, 0); TD1(trunc, -1e3, 1e3, 0); TD1(round, -1e3, 1e3, 0); TD1(logb, -1e9, 1e9, 0);
    TD2(copysign, -3, 3, -3, 3, 0); TD2(fmin, -3, 3, -3, 3, 0); TD2(fmax, -3, 3, -3, 3, 0); TD2(fdim, -3, 3, -3, 3, 0);

    printf("float:\n");
#define TF1(n, lo, hi, lim) do { r.name = #n; SWEEP1(r, pin_##n, n, lo, hi, ulp_f, float); report(&r, lim); } while (0)
#define TF2(n, lo, hi, lo2, hi2, lim) do { r.name = #n; SWEEP2(r, pin_##n, n, lo, hi, lo2, hi2, ulp_f, float); report(&r, lim); } while (0)
    TF1(sinf, -100, 100, 1); TF1(cosf, -100, 100, 1); TF1(tanf, -1.5, 1.5, 1);
    TF1(asinf, -1, 1, 1); TF1(acosf, -1, 1, 1); TF1(atanf, -50, 50, 1); TF2(atan2f, -10, 10, -10, 10, 1);
    TF1(sinhf, -30, 30, 1); TF1(coshf, -30, 30, 1); TF1(tanhf, -10, 10, 2);   // double tanh is ~5 ulp near |x| 0.5: rare double-rounding misses
    TF1(asinhf, -1e3, 1e3, 1); TF1(acoshf, 1, 1e3, 1); TF1(atanhf, -0.999, 0.999, 1);
    TF1(expf, -80, 80, 1); TF1(exp2f, -120, 120, 1); TF1(expm1f, -5, 5, 1);
    TF1(logf, 1e-6, 1e6, 1); TF1(log2f, 1e-6, 1e6, 1); TF1(log10f, 1e-3, 1e6, 1); TF1(log1pf, -0.999, 10, 1);
    TF2(powf, 0.01, 10, -10, 10, 1); TF1(cbrtf, -1e6, 1e6, 1); TF2(hypotf, -1e3, 1e3, -1e3, 1e3, 1);
    TF2(fmodf, -1e6, 1e6, -7.3, 7.3, 0); TF2(remainderf, -1e3, 1e3, -7.3, 7.3, 0);
    TF1(truncf, -1e3, 1e3, 0); TF1(roundf, -1e3, 1e3, 0); TF1(sqrtf, 0, 1e6, 0); TF1(floorf, -1e3, 1e3, 0); TF1(ceilf, -1e3, 1e3, 0);

    printf("exact / special:\n");
    int e1, e2;
    double xs[] = { 0, -0.0, 1, -1, 0.5, 3, 1e-310, -1e-310, 4.9e-324, 1e300, -1e300, INFINITY, -INFINITY, NAN, 123.456, 6.02e23 };
    int bad = 0;
    for (unsigned i = 0; i < sizeof xs / sizeof xs[0]; i++) {
        double x = xs[i], a, b, ia, ib;
        a = pin_frexp(x, &e1); b = frexp(x, &e2);
        if (!(a == b || (isnan(a) && isnan(b))) || (isfinite(x) && e1 != e2)) { printf("  frexp(%g)\n", x); bad++; }
        for (int n = -1100; n <= 1100; n += 37) {
            a = pin_ldexp(x, n); b = ldexp(x, n);
            if (!(a == b || (isnan(a) && isnan(b)))) { printf("  ldexp(%g, %d): %g vs %g\n", x, n, a, b); bad++; break; }
        }
        a = pin_modf(x, &ia); b = modf(x, &ib);
        if (!((a == b && signbit(a) == signbit(b)) || (isnan(a) && isnan(b))) || !(ia == ib || (isnan(ia) && isnan(ib)))) { printf("  modf(%g)\n", x); bad++; }
        if (isfinite(x) && x != 0 && pin_ilogb(x) != ilogb(x)) { printf("  ilogb(%g)\n", x); bad++; }
        if (fabs(x) < 1e15 && pin_lround(x) != lround(x)) { printf("  lround(%g)\n", x); bad++; }
        a = pin_cbrt(x); b = cbrt(x);
        if (ulp_d(a, b) > 2) { printf("  cbrt(%g): %.17g vs %.17g\n", x, a, b); bad++; }
        a = pin_hypot(x, 3); b = hypot(x, 3);
        if (ulp_d(a, b) > 2) { printf("  hypot(%g, 3)\n", x); bad++; }
    }
    float fa = pin_frexpf(0.75f, &e1);
    if (fa != 0.75f || e1 != 0) { printf("  frexpf\n"); bad++; }
    if (pin_ldexpf(1.5f, 10) != 1536.0f) { printf("  ldexpf\n"); bad++; }
    float fi; if (pin_modff(-2.25f, &fi) != -0.25f || fi != -2.0f) { printf("  modff\n"); bad++; }
    if (pin_remainder(5, 2) != 1 || pin_remainder(7, 2) != -1 || pin_remainder(-7, 2) != 1) { printf("  remainder ties\n"); bad++; }
    if (!signbit(pin_remainder(-4, 2))) { printf("  remainder(-4,2) sign\n"); bad++; }
    if (pin_fmod(5.5, INFINITY) != 5.5 || !isnan(pin_fmod(INFINITY, 2)) || !isnan(pin_fmod(1, 0))) { printf("  fmod special\n"); bad++; }
    if (pin_log2(1024) != 10 || pin_log2(0.125) != -3) { printf("  log2 exact powers\n"); bad++; }
    if (pin_exp2(10) != 1024 || pin_exp2(-3) != 0.125) { printf("  exp2 exact\n"); bad++; }
    if (pin_atanh(1) != INFINITY || !isnan(pin_acosh(0.5))) { printf("  atanh/acosh special\n"); bad++; }
    printf("  %d problem(s)\n", bad);
    fails += bad;
    printf(fails ? "libm: %d FAILED\n" : "libm: all passed\n", fails);
    return fails != 0;
}
