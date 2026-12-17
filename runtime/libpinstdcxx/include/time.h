/* time.h - the SDK libc's, plus clocks (libpinstdcxx; both clocks are the SDK clock). */
#include_next <time.h>
#ifndef _PIN_CXX_TIME_H
#define _PIN_CXX_TIME_H
#include <features.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef int clockid_t;
#define CLOCK_REALTIME 0
#define CLOCK_MONOTONIC 1
#define TIMER_ABSTIME 1
struct timeval;
int clock_gettime(clockid_t id, struct timespec *ts);
int timespec_get(struct timespec *ts, int base);
#define TIME_UTC 1
int nanosleep(const struct timespec *req, struct timespec *rem);
#ifdef __cplusplus
}
#endif
#endif
