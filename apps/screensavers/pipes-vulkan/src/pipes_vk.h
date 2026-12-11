/* SPDX-License-Identifier: MIT */
#ifndef PIPES_VK_H
#define PIPES_VK_H
#include <stdint.h>
void pipes_vk_init(uint32_t width,uint32_t height,uint32_t max_vertices);
void pipes_vk_draw(const void *finished,uint32_t count,const void *live,uint32_t live_count,
                   const float matrix[16],float opacity);
void pipes_vk_finish(void);
#endif
