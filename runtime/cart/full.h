/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
struct full_file { char name[88]; uint32_t pos, size; };
struct full_host {
    const struct full_file *files;
    const uint8_t *data;
    unsigned count;
    void *heap;
    unsigned capacity;
    unsigned (*time)(void);
    unsigned (*input)(void);
    void (*show)(const unsigned *,unsigned,unsigned,unsigned);
    int (*read)(const char *,void *,uint32_t);
    int (*write)(const char *,const void *,uint32_t);
    int (*open)(uint32_t,uint32_t);
    int (*pcm)(const void *,uint32_t);
    int (*close)(void);
};
typedef int (*full_entry)(const struct full_host *);
