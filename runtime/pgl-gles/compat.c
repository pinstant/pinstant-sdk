// SPDX-License-Identifier: MIT
// Extra Linux ABI symbols used by the single-threaded Mesa build. The
// ordinary C runtime and GNU C++ locale glue come from the SDK.
#define _GNU_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fenv.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <syslog.h>
#include <unistd.h>
#include <pinstant/pin.h>

char *program_invocation_name = "pgl-gles";
char *secure_getenv(const char *name) { return getenv(name); }
pid_t getpid(void) { return 1; }
uid_t getuid(void) { return 1; }
gid_t getgid(void) { return 1; }
uid_t geteuid(void) { return getuid(); }
gid_t getegid(void) { return getgid(); }
int (isspace)(int x) { return x == ' ' || (unsigned)(x - 9) <= 4; }
int (isdigit)(int x) { return (unsigned)(x - '0') < 10; }
char *stpcpy(char *d, const char *s) { while ((*d = *s++)) d++; return d; }
float strtof_l(const char *s, char **end, locale_t l) { return strtof(s, end); }
double strtod_l(const char *s, char **end, locale_t l) { return strtod(s, end); }
int vasprintf(char **out, const char *fmt, va_list args)
{
   va_list copy;
   va_copy(copy, args);
   int n = vsnprintf(NULL, 0, fmt, copy);
   va_end(copy);
   *out = n < 0 ? NULL : malloc((size_t)n + 1);
   if (!*out) return -1;
   return vsnprintf(*out, (size_t)n + 1, fmt, args);
}
int asprintf(char **out, const char *fmt, ...)
{
   va_list args;
   va_start(args, fmt);
   int n = vasprintf(out, fmt, args);
   va_end(args);
   return n;
}
void openlog(const char *name, int opt, int facility) { }
void syslog(int priority, const char *fmt, ...)
{
   char line[400];
   va_list args;
   va_start(args, fmt);
   vsnprintf(line, sizeof line, fmt, args);
   va_end(args);
   pin_log("Mesa: %s", line);
}
/* Linux filesystem and debugging facilities are optional. */
int mkstemps64(char *name, int suffix) { errno = ENOTSUP; return -1; }
char *realpath(const char *in, char *out) { errno = ENOTSUP; return NULL; }
FILE *open_memstream(char **buf, size_t *n) { *buf = NULL; *n = 0; errno = ENOTSUP; return NULL; }

static struct compare_args {
   int (*fn)(const void *, const void *, void *);
   void *arg;
} compare;
static int compare_thunk(const void *a, const void *b) { return compare.fn(a,b,compare.arg); }
void qsort_r(void *base, size_t n, size_t size,
             int (*fn)(const void *, const void *, void *), void *arg)
{
   struct compare_args saved = compare;
   compare = (struct compare_args){fn, arg};
   qsort(base, n, size, compare_thunk);
   compare = saved;
}
long sysconf(int key)
{
   switch (key) {
   case _SC_PAGESIZE: return 4096;
   case _SC_NPROCESSORS_CONF: case _SC_NPROCESSORS_ONLN: return 1;
   case _SC_PHYS_PAGES: case _SC_AVPHYS_PAGES: {
      struct pin_mem_region r;
      return pin_abi()->mem_region(PIN_MEM_HEAP, &r) < 0 ? -1 : r.size / 4096;
   }
   default: errno = EINVAL; return -1;
   }
}
int sched_getcpu(void) { return 0; }
int sched_getaffinity(pid_t pid, size_t size, cpu_set_t *mask)
{
   if (size < sizeof(long)) { errno = EINVAL; return -1; }
   CPU_ZERO_S(size,mask);
   CPU_SET_S(0,size,mask);
   return 0;
}
int __sched_cpucount(size_t n, const cpu_set_t *mask)
{
   int count = 0;
   for (size_t i = 0; i < n; ++i) count += __builtin_popcount(((const unsigned char *)mask)[i]);
   return count;
}
int pthread_getaffinity_np(pthread_t t,size_t n,cpu_set_t *m) { return sched_getaffinity(0,n,m) ? EINVAL : 0; }
int pthread_setaffinity_np(pthread_t t,size_t n,const cpu_set_t *m) { return ENOTSUP; }
int pthread_setname_np(pthread_t t, const char *name) { return ENOTSUP; }
int pthread_setschedparam(pthread_t t, int p, const struct sched_param *s) { return ENOTSUP; }
int pthread_sigmask(int h, const sigset_t *s, sigset_t *old) { return ENOTSUP; }
int pthread_barrier_wait(pthread_barrier_t *barrier) { pin_panic("pgl-gles: unexpected worker wait"); }
int sigfillset(sigset_t *s) { memset(s, 255, sizeof *s); return 0; }
int sigdelset(sigset_t *s, int sig)
{
   if (sig <= 0 || sig >= NSIG) { errno = EINVAL; return -1; }
   ((unsigned char*)s)[(sig-1)/8] &= ~(1u << ((sig-1)%8));
   return 0;
}
int setpriority(__priority_which_t which, id_t id, int prio) { errno = ENOTSUP; return -1; }
long syscall(long id, ...)
{
   if (id == SYS_gettid) return 1;
   errno = ENOSYS;
   return -1;
}
static uint64_t fpcr(void)
{
   uint64_t cr;
   __asm__ volatile ("mrs %0, fpcr" : "=r"(cr));
   return cr;
}
int fegetexcept(void) { return (fpcr() >> 8) & FE_ALL_EXCEPT; }
int feholdexcept(fenv_t *env)
{
   uint64_t cr = fpcr(), sr;
   __asm__ volatile ("mrs %0, fpsr" : "=r"(sr));
   env->__fpcr = cr;
   env->__fpsr = sr;
   __asm__ volatile ("msr fpcr, %0\nmsr fpsr, %1" :: "r"(cr & ~(FE_ALL_EXCEPT<<8)), "r"(sr & ~FE_ALL_EXCEPT));
   return 0;
}
int fesetenv(const fenv_t *env)
{
   uint64_t cr = 0, sr = 0;
   if (env != FE_DFL_ENV) { cr = env->__fpcr; sr = env->__fpsr; }
   __asm__ volatile ("msr fpcr, %0\nmsr fpsr, %1" :: "r"(cr), "r"(sr));
   return 0;
}
