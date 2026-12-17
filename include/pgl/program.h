// SPDX-License-Identifier: MIT
// Native program format shared with tools/shaders/native/compile.py.
// Programs are trusted executable code like the rest of the application.
#ifndef PGL_PROGRAM_H
#define PGL_PROGRAM_H
#include <stdint.h>

#define PGL_PROGRAM_VERSION 1
enum pgl_word_kind {
    PGL_WORD_CONSTANT, PGL_WORD_UNIFORM, PGL_WORD_VIEWPORT_X_SCALE, PGL_WORD_VIEWPORT_Y_SCALE,
    PGL_WORD_VIEWPORT_Z_SCALE, PGL_WORD_VIEWPORT_Z_OFFSET, PGL_WORD_TMU_CONFIG_P0, PGL_WORD_TMU_CONFIG_P1
};
struct pgl_word { uint32_t kind, data; };
struct pgl_stage {
    const uint64_t *code;
    const struct pgl_word *words;
    uint16_t length, count;
    uint8_t threads4, single, input, output, vid, iid, biid;
};
enum pgl_param_kind {
    PGL_PARAM_FLOAT, PGL_PARAM_VEC2, PGL_PARAM_VEC3, PGL_PARAM_VEC4,
    PGL_PARAM_MAT4, PGL_PARAM_INT, PGL_PARAM_SAMPLER2D
};
struct pgl_param { const char *name; uint8_t kind, offset; };
struct pgl_input { const char *name; uint8_t location, size, vs, cs; };
struct pgl_program_binary {
    unsigned version;
    struct pgl_stage vs, cs, fs;
    const struct pgl_param *params;
    uint8_t nparams, nattrs, varyings, center_w, tex_mask;
    struct pgl_input attrs[4];
};
#endif
