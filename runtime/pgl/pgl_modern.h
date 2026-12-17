// SPDX-License-Identifier: MIT
#ifndef PGL_MODERN_H
#define PGL_MODERN_H
#include <pgl/program.h>
#include "pgl_gpu.h"
#include "pgl_backend.h"

struct pglm_attr {
    uint32_t address, stride, maximum;
    uint16_t divisor;
    uint8_t size, byte;
};
struct pglm_draw {
    const struct pgl_program_binary *bin;
    uint32_t code[3], values[32], textures[2];
    struct pglm_attr attr[4];
    uint32_t mode, first, count, instances;
    uint32_t index_va, index_size, index_type;
};

void pglm_error(GLenum error);
void pglm_state(struct pgl_state *state);
struct pgl_tex *pglm_texture(unsigned unit);
void pglm_retire(struct v3d_bo *bo);
void pglm_emit(struct pglm_draw *draw, struct pgl_tex *tex[2]);
#endif
