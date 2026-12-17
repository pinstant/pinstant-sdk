/* features.h - glibc identity for the prebuilt libstdc++ (built against glibc 2.35).
   Only the version macros: the C library itself is the Pinstant SDK libc. */
#ifndef _FEATURES_H
#define _FEATURES_H 1
#define __GLIBC__ 2
#define __GLIBC_MINOR__ 35
#define __GLIBC_PREREQ(maj, min) ((__GLIBC__ << 16) + __GLIBC_MINOR__ >= ((maj) << 16) + (min))
#define __GNU_LIBRARY__ 6
#endif
