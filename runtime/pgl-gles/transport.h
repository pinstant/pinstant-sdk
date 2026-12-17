// SPDX-License-Identifier: MIT
#pragma once
#include <stdbool.h>
#define PGL_DEVICE_FD 0x474c
extern bool pgl_scanout_allocating;
int pgl_transport_init(void);
int pgl_transport_finish(void);
void pgl_sync_release(int id);
#include <stdint.h>
void *pgl_bo_map(uint32_t handle, uint32_t size);
