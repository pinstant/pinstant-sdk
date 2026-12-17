// SPDX-License-Identifier: MIT
// Native GL buffer objects, vertex arrays and offline-compiled programs.
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <stdlib.h>
#include <string.h>
#include "pgl_modern.h"

#define BUFFERS 512
#define ARRAYS 128
#define PROGRAMS 64
#define INVALID(e) do { pglm_error(e); return; } while (0)

struct buffer {
    struct v3d_bo bo;
    unsigned refs, size, frame;
    unsigned char *indices; // cached lazily for CPU index range validation
    // Range validation for the last nonempty indexed draw. A change to
    // the storage, through either binding target, invalidates the result.
    unsigned range_offset, range_count, range_type, range_max;
    int named, busy;
};
struct attribute {
    unsigned buffer, offset, stride, divisor;
    unsigned char size, enabled, byte;
};
struct array {
    int named;
    unsigned elements;
    struct attribute attrs[4];
};
struct program {
    const struct pgl_program_binary *bin;
    struct v3d_bo bo;
    unsigned code[3], values[32], samplers[2];
    int deleted;
};

static struct buffer buffers[BUFFERS];
static struct array arrays[ARRAYS];
static struct program programs[PROGRAMS];
static unsigned vao, vbo, current;

void pglm_query(GLenum name, GLint *result)
{
    switch (name) {
    case GL_CURRENT_PROGRAM: *result = current; break;
    case GL_VERTEX_ARRAY_BINDING: *result = vao; break;
    case GL_ARRAY_BUFFER_BINDING: *result = vbo; break;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING: *result = arrays[vao].elements; break;
    }
}

static void discard(struct buffer *b)
{
    if (b->busy && b->frame == pgl_stats.frames) pglm_retire(&b->bo);
    else v3d_bo_free(&b->bo);
    free(b->indices);
    b->indices = NULL;
    b->busy = b->size = 0;
}

// Other VAOs retain deleted objects until they release their references.
static void assign(unsigned *slot, unsigned name)
{
    if (name) buffers[name].refs++;
    if (*slot && !--buffers[*slot].refs) discard(&buffers[*slot]);
    *slot = name;
}

void glGenBuffers(GLsizei n, GLuint *ids)
{
    if (n < 0) INVALID(GL_INVALID_VALUE);
    unsigned i = 1;
    while (n--) {
        while (i < BUFFERS && buffers[i].refs) i++;
        if (i == BUFFERS) { *ids++ = 0; pglm_error(GL_OUT_OF_MEMORY); continue; }
        buffers[i].named = buffers[i].refs = 1;
        *ids++ = i++;
    }
}

void glDeleteBuffers(GLsizei n, const GLuint *ids)
{
    if (n < 0) INVALID(GL_INVALID_VALUE);
    while (n--) {
        unsigned i = *ids++;
        if (i >= BUFFERS || !buffers[i].named) continue;
        if (vbo == i) vbo = 0;
        struct array *a = &arrays[vao];
        if (a->elements == i) assign(&a->elements, 0);
        for (int j = 0; j < 4; j++)
            if (a->attrs[j].buffer == i) assign(&a->attrs[j].buffer, 0);
        buffers[i].named = 0;
        if (!--buffers[i].refs) discard(&buffers[i]);
    }
}

void glBindBuffer(GLenum target, GLuint name)
{
    if (name && (name >= BUFFERS || !buffers[name].named)) INVALID(GL_INVALID_OPERATION);
    if (target == GL_ARRAY_BUFFER) vbo = name;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) assign(&arrays[vao].elements, name);
    else INVALID(GL_INVALID_ENUM);
}

static struct buffer *bound(GLenum target)
{
    unsigned id;
    if (target == GL_ARRAY_BUFFER) id = vbo;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) id = arrays[vao].elements;
    else { pglm_error(GL_INVALID_ENUM); return NULL; }
    if (!id) { pglm_error(GL_INVALID_OPERATION); return NULL; }
    return &buffers[id];
}

// The kernel maps BOs non-cacheable. Keep uploads naturally aligned where possible.
static void upload(void *dst, const void *src, unsigned size)
{
    volatile unsigned char *d = dst;
    const unsigned char *s = src;
    while (size && ((uintptr_t)d & 3)) { *d++ = *s++; size--; }
    while (size >= 4) {
        uint32_t v;
        memcpy(&v, s, 4);
        *(volatile uint32_t *)d = v;
        d += 4; s += 4; size -= 4;
    }
    while (size--) *d++ = *s++;
}

void glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    struct buffer *b = bound(target);
    if (!b) return;
    if (size < 0 || size > 0x7fffffff) INVALID(GL_INVALID_VALUE);
    if (usage != GL_STATIC_DRAW && usage != GL_STREAM_DRAW && usage != GL_DYNAMIC_DRAW)
        INVALID(GL_INVALID_ENUM);
    int reuse = size && size <= b->bo.size && !(b->busy && b->frame == pgl_stats.frames);
    struct v3d_bo fresh = {0};
    if (!reuse && size && v3d_bo_create(&fresh, size)) INVALID(GL_OUT_OF_MEMORY);
    unsigned char *copy = NULL;
    if (target == GL_ELEMENT_ARRAY_BUFFER && size) {
        copy = malloc(size);
        if (!copy) { v3d_bo_free(&fresh); INVALID(GL_OUT_OF_MEMORY); }
        if (data) memcpy(copy, data, size);
        else memset(copy, 0, size);
        data = copy;
    }
    if (reuse) free(b->indices);
    else { discard(b); b->bo = fresh; }
    b->size = size;
    b->indices = copy;
    b->range_count = 0;
    if (data && size) upload(b->bo.map, data, size);
}

void glBufferSubData(GLenum target, GLintptr off, GLsizeiptr size, const void *data)
{
    struct buffer *b = bound(target);
    if (!b) return;
    if (off < 0 || off > b->size || size < 0 || size > b->size - off || (size && !data))
        INVALID(GL_INVALID_VALUE);
    if (!size) return;
    if (b->busy && b->frame == pgl_stats.frames) {
        struct v3d_bo fresh;
        if (v3d_bo_create(&fresh, b->size)) INVALID(GL_OUT_OF_MEMORY);
        if (size != b->size) upload(fresh.map, b->indices ? b->indices : b->bo.map, b->size);
        pglm_retire(&b->bo);
        b->bo = fresh;
        b->busy = 0;
    }
    b->range_count = 0;
    upload((unsigned char *)b->bo.map + off, data, size);
    if (b->indices) memcpy(b->indices + off, data, size);
}

void glGenVertexArrays(GLsizei n, GLuint *ids)
{
    if (n < 0) INVALID(GL_INVALID_VALUE);
    unsigned i = 1;
    while (n--) {
        while (i < ARRAYS && arrays[i].named) i++;
        if (i == ARRAYS) { *ids++ = 0; pglm_error(GL_OUT_OF_MEMORY); continue; }
        arrays[i].named = 1;
        *ids++ = i++;
    }
}

void glBindVertexArray(GLuint name)
{
    if (name && (name >= ARRAYS || !arrays[name].named)) INVALID(GL_INVALID_OPERATION);
    vao = name;
}

void glDeleteVertexArrays(GLsizei n, const GLuint *ids)
{
    if (n < 0) INVALID(GL_INVALID_VALUE);
    while (n--) {
        unsigned i = *ids++;
        if (i >= ARRAYS || !arrays[i].named) continue;
        if (vao == i) vao = 0;
        assign(&arrays[i].elements, 0);
        for (int j = 0; j < 4; j++) assign(&arrays[i].attrs[j].buffer, 0);
        memset(&arrays[i], 0, sizeof arrays[i]);
    }
}

void glVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized,
                           GLsizei stride, const void *ptr)
{
    if (index >= 4 || size < 1 || size > 4 || stride < 0 || (uintptr_t)ptr > UINT32_MAX)
        INVALID(GL_INVALID_VALUE);
    if (!vbo) INVALID(GL_INVALID_OPERATION);
    if (type != GL_FLOAT && type != GL_UNSIGNED_BYTE) INVALID(GL_INVALID_ENUM);
    if (type == GL_UNSIGNED_BYTE && !normalized) INVALID(GL_INVALID_OPERATION);
    struct attribute *a = &arrays[vao].attrs[index];
    assign(&a->buffer, vbo);
    a->size = size;
    a->byte = type == GL_UNSIGNED_BYTE;
    a->offset = (uintptr_t)ptr;
    a->stride = stride ? stride : size * (a->byte ? 1 : 4);
}

void glVertexAttribDivisor(GLuint index, GLuint divisor)
{
    if (index >= 4 || divisor > 65535) INVALID(GL_INVALID_VALUE);
    arrays[vao].attrs[index].divisor = divisor;
}

void glEnableVertexAttribArray(GLuint index)
{
    if (index >= 4) INVALID(GL_INVALID_VALUE);
    arrays[vao].attrs[index].enabled = 1;
}

void glDisableVertexAttribArray(GLuint index)
{
    if (index >= 4) INVALID(GL_INVALID_VALUE);
    arrays[vao].attrs[index].enabled = 0;
}

static struct program *lookup(unsigned id)
{
    if (id < PROGRAMS && programs[id].bin) return &programs[id];
    pglm_error(GL_INVALID_VALUE);
    return NULL;
}

GLuint pglCreateProgram(const struct pgl_program_binary *bin)
{
    if (!bin || bin->version != PGL_PROGRAM_VERSION || !bin->nattrs || bin->nattrs > 4) {
        pglm_error(GL_INVALID_VALUE);
        return 0;
    }
    unsigned id = 1;
    while (id < PROGRAMS && programs[id].bin) id++;
    const struct pgl_stage *stages[] = {&bin->vs, &bin->cs, &bin->fs};
    unsigned offsets[3], bytes = 0;
    for (unsigned i = 0; i < 3; i++) {
        offsets[i] = bytes;
        bytes += (stages[i]->length * 8u + 64 + 255) & ~255u;
    }
    if (id == PROGRAMS || v3d_bo_create(&programs[id].bo, bytes)) {
        pglm_error(GL_OUT_OF_MEMORY);
        return 0;
    }
    struct program *p = &programs[id];
    p->bin = bin;
    for (unsigned i = 0; i < 3; i++) {
        p->code[i] = p->bo.offset + offsets[i];
        upload((unsigned char *)p->bo.map + offsets[i], stages[i]->code, stages[i]->length * 8u);
    }
    return id;
}

static void destroy(struct program *p)
{
    pglm_retire(&p->bo);
    memset(p, 0, sizeof *p);
}

void glUseProgram(GLuint id)
{
    if (id && !lookup(id)) return;
    if (id != current && programs[current].deleted) destroy(&programs[current]);
    current = id;
}

void glDeleteProgram(GLuint id)
{
    if (!id || !lookup(id)) return;
    if (id == current) programs[id].deleted = 1;
    else destroy(&programs[id]);
}

GLint glGetUniformLocation(GLuint id, const GLchar *name)
{
    struct program *p = lookup(id);
    if (p) for (int i = 0; i < p->bin->nparams; i++)
        if (!strcmp(name, p->bin->params[i].name)) return i;
    return -1;
}

GLint glGetAttribLocation(GLuint id, const GLchar *name)
{
    struct program *p = lookup(id);
    if (p) for (int i = 0; i < p->bin->nattrs; i++)
        if (!strcmp(name, p->bin->attrs[i].name)) return p->bin->attrs[i].location;
    return -1;
}

static void put(GLint loc, int kind, const void *src, unsigned words)
{
    struct program *p = &programs[current];
    if (loc == -1) return;
    if (!current || (unsigned)loc >= p->bin->nparams) INVALID(GL_INVALID_OPERATION);
    const struct pgl_param *param = &p->bin->params[loc];
    if (kind == PGL_PARAM_INT && param->kind == PGL_PARAM_SAMPLER2D) {
        unsigned unit = *(const GLint *)src;
        if (unit > 1) INVALID(GL_INVALID_VALUE);
        p->samplers[param->offset] = unit;
    } else {
        if (kind != param->kind) INVALID(GL_INVALID_OPERATION);
        memcpy(p->values + param->offset, src, words * 4);
    }
}

void glUniform1i(GLint l, GLint x) { put(l, PGL_PARAM_INT, &x, 1); }
void glUniform1f(GLint l, float x) { put(l, PGL_PARAM_FLOAT, &x, 1); }
void glUniform2f(GLint l, float x, float y) { put(l, PGL_PARAM_VEC2, (float[]){x,y}, 2); }
void glUniform3f(GLint l, float x, float y, float z) { put(l, PGL_PARAM_VEC3, (float[]){x,y,z}, 3); }
void glUniform4f(GLint l, float x, float y, float z, float w) { put(l, PGL_PARAM_VEC4, (float[]){x,y,z,w}, 4); }

void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean transpose, const GLfloat *m)
{
    if (!n || l == -1) return;
    if (n != 1 || !m || transpose) INVALID(GL_INVALID_VALUE);
    put(l, PGL_PARAM_MAT4, m, 16);
}

static void reference(struct buffer *b)
{
    b->frame = pgl_stats.frames;
    b->busy = 1;
}

static unsigned highest_index(struct buffer *b, unsigned type, unsigned offset, unsigned n)
{
    if (b->range_count == n && b->range_offset == offset && b->range_type == type)
        return b->range_max;
    const unsigned char *data = (b->indices ? b->indices : (unsigned char *)b->bo.map) + offset;
    unsigned hi = 0;
    if (type == 0) {
        for (unsigned i = 0; i < n; i++) if (data[i] > hi) hi = data[i];
    } else if (type == 1) {
        const uint16_t *v = (const uint16_t *)data;
        for (unsigned i = 0; i < n; i++) if (v[i] > hi) hi = v[i];
    } else {
        const uint32_t *v = (const uint32_t *)data;
        for (unsigned i = 0; i < n; i++) if (v[i] > hi) hi = v[i];
    }
    b->range_count = n;
    b->range_offset = offset;
    b->range_type = type;
    b->range_max = hi;
    return hi;
}

static void draw(GLenum mode, GLint first, GLsizei count, GLsizei instances,
                 int indexed, GLenum type, uintptr_t off)
{
    if (mode != GL_TRIANGLES && mode != GL_TRIANGLE_STRIP && mode != GL_TRIANGLE_FAN)
        INVALID(GL_INVALID_ENUM);
    if (first < 0 || count < 0 || instances < 0) INVALID(GL_INVALID_VALUE);
    if (!current) INVALID(GL_INVALID_OPERATION);
    if (!count || !instances) return;
    struct array *a = &arrays[vao];
    const struct program *p = &programs[current];
    struct pglm_draw d = { .bin = p->bin, .mode = mode, .count = count,
                           .instances = instances, .first = first };
    unsigned last = (unsigned)first + count - 1;
    if (indexed) {
        struct buffer *b = &buffers[a->elements];
        switch (type) {
        case GL_UNSIGNED_BYTE: d.index_type = 0; break;
        case GL_UNSIGNED_SHORT: d.index_type = 1; break;
        case GL_UNSIGNED_INT: d.index_type = 2; break;
        default: INVALID(GL_INVALID_ENUM);
        }
        unsigned bytes = 1u << d.index_type;
        if (off > b->size || off % bytes || count > (b->size - off) / bytes)
            INVALID(GL_INVALID_OPERATION);
        last = highest_index(b, d.index_type, off, count);
        d.index_va = b->bo.offset;
        d.index_size = b->size;
        d.first = off;
        reference(b);
    }
    for (unsigned i = 0; i < d.bin->nattrs; i++) {
        const struct pgl_input *in = &d.bin->attrs[i];
        const struct attribute *at = &a->attrs[in->location];
        struct buffer *b = &buffers[at->buffer];
        unsigned bytes = at->size * (at->byte ? 1 : 4);
        if (!at->enabled || !at->buffer || at->size != in->size ||
            at->offset > b->size || bytes > b->size - at->offset)
            INVALID(GL_INVALID_OPERATION);
        unsigned max = (b->size - at->offset - bytes) / at->stride;
        unsigned used = at->divisor ? (instances - 1u) / at->divisor : last;
        if (used > max) INVALID(GL_INVALID_OPERATION);
        d.attr[i] = (struct pglm_attr){ b->bo.offset + at->offset, at->stride, max,
                                       at->divisor, at->size, at->byte };
        reference(b);
    }
    struct pgl_tex *tex[2] = {0};
    for (int i = 0; i < 2; i++) {
        if (!(d.bin->tex_mask & (1u << i))) continue;
        tex[i] = pglm_texture(p->samplers[i]);
        if (!tex[i] || !tex[i]->be) INVALID(GL_INVALID_OPERATION);
    }
    memcpy(d.values, p->values, sizeof d.values);
    memcpy(d.code, p->code, sizeof d.code);
    pglm_emit(&d, tex);
}

void glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei n)
{ draw(mode, first, count, n, 0, 0, 0); }

void glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *idx, GLsizei n)
{ draw(mode, 0, count, n, 1, type, (uintptr_t)idx); }

void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{ glDrawArraysInstanced(mode, first, count, 1); }

void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *idx)
{ glDrawElementsInstanced(mode, count, type, idx, 1); }

void pglm_shutdown(void)
{
    for (unsigned i = 1; i < BUFFERS; i++) if (buffers[i].refs) discard(&buffers[i]);
    for (unsigned i = 1; i < PROGRAMS; i++) if (programs[i].bin) v3d_bo_free(&programs[i].bo);
    memset(buffers, 0, sizeof buffers);
    memset(arrays, 0, sizeof arrays);
    memset(programs, 0, sizeof programs);
    vao = vbo = current = 0;
}
