/*
 * image.c - the art show's one copy of stb_image (v2.34, Sean Barrett, MIT /
 * public domain; the SDK's runtime/libpinshell/stb_image.h), from memory
 * only, PNG + JPEG, built static.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <stdlib.h>
#include <string.h>
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_ASSERT(x) ((void)0)
#define STBI_MAX_DIMENSIONS 8192
#if defined(__aarch64__)
#define STBI_NEON
#else
#define STBI_NO_SIMD
#endif
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wsign-compare"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#endif
#include "stb_image.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

/* RGBA8 (byte 0 = R), malloc'd; NULL if it isn't a PNG/JPEG we can read */
unsigned char *art_decode(const void *data, int len, int *w, int *h)
{
    int n;
    return stbi_load_from_memory((const unsigned char *)data, len, w, h, &n, 4);
}
/* width and height from the header only; 0 if it isn't a PNG/JPEG we can read */
int art_info(const void *data, int len, int *w, int *h)
{
    int n;
    *w = *h = 0;
    return stbi_info_from_memory((const unsigned char *)data, len, w, h, &n);
}
void art_free(void *p) { stbi_image_free(p); }
