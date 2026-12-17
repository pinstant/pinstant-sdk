/* math.h - the SDK libm's, plus the rest of C99 <math.h> that libstdc++'s <cmath>
   names. long double is IEEE binary128 on AArch64; the *l functions in
   libpinstdcxx compute in double. */
#include_next <math.h>
#ifndef _PIN_CXX_MATH_H
#define _PIN_CXX_MATH_H
#ifdef __cplusplus
extern "C" {
#endif
double acosh(double);
double asinh(double);
double atanh(double);
double cbrt(double);
double exp2(double);
double expm1(double);
double log1p(double);
double log2(double);
double logb(double);
double nearbyint(double);
double rint(double);
double round(double);
double trunc(double);
double erf(double);
double erfc(double);
double lgamma(double);
double tgamma(double);
double copysign(double, double);
double fdim(double, double);
double fmax(double, double);
double fmin(double, double);
double hypot(double, double);
double nextafter(double, double);
double remainder(double, double);
double fma(double, double, double);
int ilogb(double);
long lrint(double); long long llrint(double);
long lround(double); long long llround(double);
double nan(const char *);
double nexttoward(double, long double);
double remquo(double, double, int *);
double scalbn(double, int); double scalbln(double, long);
float acoshf(float);
float asinhf(float);
float atanhf(float);
float cbrtf(float);
float exp2f(float);
float expm1f(float);
float log1pf(float);
float log2f(float);
float logbf(float);
float nearbyintf(float);
float rintf(float);
float roundf(float);
float truncf(float);
float erff(float);
float erfcf(float);
float lgammaf(float);
float tgammaf(float);
float copysignf(float, float);
float fdimf(float, float);
float fmaxf(float, float);
float fminf(float, float);
float hypotf(float, float);
float nextafterf(float, float);
float remainderf(float, float);
float fmaf(float, float, float);
int ilogbf(float);
long lrintf(float); long long llrintf(float);
long lroundf(float); long long llroundf(float);
float nanf(const char *);
float nexttowardf(float, long double);
float remquof(float, float, int *);
float scalbnf(float, int); float scalblnf(float, long);
long double acoshl(long double);
long double asinhl(long double);
long double atanhl(long double);
long double cbrtl(long double);
long double exp2l(long double);
long double expm1l(long double);
long double log1pl(long double);
long double log2l(long double);
long double logbl(long double);
long double nearbyintl(long double);
long double rintl(long double);
long double roundl(long double);
long double truncl(long double);
long double erfl(long double);
long double erfcl(long double);
long double lgammal(long double);
long double tgammal(long double);
long double copysignl(long double, long double);
long double fdiml(long double, long double);
long double fmaxl(long double, long double);
long double fminl(long double, long double);
long double hypotl(long double, long double);
long double nextafterl(long double, long double);
long double remainderl(long double, long double);
long double fmal(long double, long double, long double);
int ilogbl(long double);
long lrintl(long double); long long llrintl(long double);
long lroundl(long double); long long llroundl(long double);
long double nanl(const char *);
long double nexttowardl(long double, long double);
long double remquol(long double, long double, int *);
long double scalbnl(long double, int); long double scalblnl(long double, long);
#ifdef __cplusplus
}
#endif
#endif
