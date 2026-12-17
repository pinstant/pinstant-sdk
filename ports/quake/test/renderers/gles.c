// SPDX-License-Identifier: MIT
// Experimental GLQuake backend for the SDK's unmodified pgl.c front end.
// A fixed-size timedemo needs the standard pgl variants, no shell effects.
#include "driver.h"
#include <GLES3/gl3.h>
#include <pgl/pgl_gles.h>
#include <pinstant/pin.h>
#include "pgl_backend.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

extern unsigned bench_updates;
static GLuint programs[PGL_V_COUNT], vbo;
static int width, height;
static float clear_rgba[4], clear_z = 1;
static struct pgl_state last;
static int valid;

struct sampler {
    GLint min, mag, s, t, max_level;
};

struct texture {
    GLuint id;
    struct sampler applied;
    uint64_t frame;
    struct texture *next;
    int w[PGL_MAX_LEVELS], h[PGL_MAX_LEVELS];
};

struct draw {
    struct pgl_state state;
    struct sampler sampling;
    struct texture *image;
    GLint first;
    GLsizei count;
};

enum { VERTEX_BYTES = 6 << 20, QUEUE = 2048 };
static struct pgl_vtx *arena;
static struct draw draws[QUEUE];
static unsigned used, queued;
static uint64_t frame = 1;
static struct texture *retired;
static GLuint bound;
static void submit(void);

static void check_gl(void)
{
    GLenum err = glGetError();
    if (err) {
        pin_log("QBENCH GLES error %x", err);
        pin_exit(4);
    }
}

static GLuint shader(GLenum stage, const char *src)
{
    GLuint obj = glCreateShader(stage);
    glShaderSource(obj, 1, &src, NULL);
    glCompileShader(obj);
    GLint ok = 0;
    glGetShaderiv(obj, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char why[256] = {0};
        glGetShaderInfoLog(obj, sizeof why, NULL, why);
        pin_log("QBENCH shader: %s", why);
        pin_exit(4);
    }
    return obj;
}

static GLuint make_program(GLuint vs, unsigned variant)
{
    static const char *const fragments[PGL_V_COUNT] = {
        "precision highp float; varying vec2 uv; varying vec4 color; uniform sampler2D image;"
        "void main(){ gl_FragColor = texture2D(image,uv)*color; }",
        "precision highp float; varying vec2 uv; varying vec4 color; uniform sampler2D image;"
        "void main(){ vec4 c=texture2D(image,uv)*color; if(c.a<=0.666) discard; gl_FragColor=c; }",
        "precision highp float; varying vec4 color; void main(){ gl_FragColor=color; }"
    };
    GLuint p = glCreateProgram(), fs = shader(GL_FRAGMENT_SHADER, fragments[variant]);
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "position");
    glBindAttribLocation(p, 1, "texcoord");
    glBindAttribLocation(p, 2, "rgba");
    glLinkProgram(p);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char why[256] = {0};
        glGetProgramInfoLog(p, sizeof why, NULL, why);
        pin_log("QBENCH link: %s", why);
        pin_exit(4);
    }
    return p;
}

int pglb_init(int w, int h)
{
    if (pgl_es_init(w, h) < 0) pin_panic("QBENCH GLES context failed");
    width = w;
    height = h;
    arena = malloc(VERTEX_BYTES);
    if (!arena) pin_panic("QBENCH vertex memory");
    pin_log("QBENCH %s, %s", glGetString(GL_VERSION), glGetString(GL_RENDERER));
    GLuint vs = shader(GL_VERTEX_SHADER,
        "attribute vec4 position; attribute vec2 texcoord; attribute vec4 rgba;"
        "varying vec2 uv; varying vec4 color;"
        "void main(){ gl_Position=position; uv=texcoord; color=rgba; }");
    for (int i = 0; i < PGL_V_COUNT; ++i) programs[i] = make_program(vs, i);
    glDeleteShader(vs);
    glGenBuffers(1, &vbo);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    GLsizei stride = sizeof(struct pgl_vtx);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, stride, NULL);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(struct pgl_vtx, s));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(struct pgl_vtx, r));
    for (int i = 0; i < 3; ++i) glEnableVertexAttribArray(i);
    glDisable(GL_DITHER);
    check_gl();
    return 0;
}

int pglb_render_size(int w, int h)
{
    return (!w && !h) || (w == width && h == height) ? 0 : -1;
}

static void bind(GLuint id)
{
    if (bound == id) return;
    glBindTexture(GL_TEXTURE_2D, id);
    bound = id;
}

static void release(struct texture *tex)
{
    if (bound == tex->id) bound = 0;
    glDeleteTextures(1, &tex->id);
    free(tex);
}

static void retire(struct texture *tex)
{
    tex->next = retired;
    retired = tex;
}

static void free_retired(void)
{
    while (retired) {
        struct texture *next = retired->next;
        release(retired);
        retired = next;
    }
}

void pglb_tex_update(struct pgl_tex *t, int l, int x, int y, int w, int h)
{
    struct texture *tex = t->be;
    // A write to an image sampled earlier in the frame can force Mesa to
    // store and reload every tile. Queued draws retain the old object. The
    // front end already holds a complete CPU copy, including this update.
    if (tex && tex->frame == frame) {
        ++bench_updates;
        retire(tex);
        tex = NULL;
    }
    if (!tex) {
        tex = t->be = calloc(1, sizeof *tex);
        if (!tex) pin_panic("QBENCH texture memory");
        glGenTextures(1, &tex->id);
        tex->applied.max_level = -1;
        bind(tex->id);
        for (int i = 0; i < t->levels; ++i) {
            if (!t->data[i]) continue;
            tex->w[i] = t->w[i];
            tex->h[i] = t->h[i];
            glTexImage2D(GL_TEXTURE_2D, i, GL_RGBA, t->w[i], t->h[i], 0,
                         GL_RGBA, GL_UNSIGNED_BYTE, t->data[i]);
        }
        return;
    }
    bind(tex->id);
    if (tex->w[l] != t->w[l] || tex->h[l] != t->h[l]) {
        tex->w[l] = t->w[l];
        tex->h[l] = t->h[l];
        glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, t->w[l], t->h[l], 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, t->data[l]);
    } else {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, t->w[l]);
        glTexSubImage2D(GL_TEXTURE_2D, l, x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                        t->data[l] + y * t->w[l] + x);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    }
}

void pglb_tex_delete(struct pgl_tex *t)
{
    struct texture *tex = t->be;
    if (!tex) return;
    if (tex->frame == frame) retire(tex);
    else release(tex);
    t->be = NULL;
}

static void sample(struct texture *tex, const struct sampler *params)
{
    bind(tex->id);
    struct sampler *prev = &tex->applied;
    if (prev->min != params->min) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, params->min);
    if (prev->mag != params->mag) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, params->mag);
    if (prev->s != params->s) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, params->s);
    if (prev->t != params->t) glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, params->t);
    if (prev->max_level != params->max_level)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, params->max_level);
    *prev = *params;
}

static void toggle(GLenum cap, int enable)
{
    if (enable) glEnable(cap);
    else glDisable(cap);
}

static void apply(const struct draw *cmd)
{
    const struct pgl_state *s = &cmd->state;
    if (!valid || last.variant != s->variant) glUseProgram(programs[s->variant]);
    if (!valid || last.depth_test != s->depth_test) toggle(GL_DEPTH_TEST, s->depth_test);
    if (!valid || last.depth_write != s->depth_write) glDepthMask(s->depth_write);
    if (!valid || last.depth_func != s->depth_func) glDepthFunc(s->depth_func);
    if (!valid || last.depth_n != s->depth_n || last.depth_f != s->depth_f)
        glDepthRangef(s->depth_n, s->depth_f);
    if (!valid || last.blend != s->blend) toggle(GL_BLEND, s->blend);
    if (!valid || last.blend_src != s->blend_src || last.blend_dst != s->blend_dst)
        glBlendFunc(s->blend_src, s->blend_dst);
    if (!valid || last.cull != s->cull) {
        toggle(GL_CULL_FACE, s->cull);
        if (s->cull) glCullFace(s->cull == 1 ? GL_FRONT : s->cull == 2 ? GL_BACK : GL_FRONT_AND_BACK);
    }
    if (!valid || last.color_mask != s->color_mask) {
        unsigned m = s->color_mask;
        glColorMask(m & 1, !!(m & 2), !!(m & 4), !!(m & 8));
    }
    if (!valid || last.vp_x != s->vp_x || last.vp_y != s->vp_y ||
        last.vp_w != s->vp_w || last.vp_h != s->vp_h)
        glViewport(s->vp_x, s->vp_y, s->vp_w, s->vp_h);
    if (cmd->image) sample(cmd->image, &cmd->sampling);
    last = *s;
    valid = 1;
}

// Upload a contiguous run of triangles once, even across state changes.
static void submit(void)
{
    if (!queued) return;
    int base = draws[0].first;
    const struct draw *end = &draws[queued - 1];
    GLsizeiptr bytes = (end->first + end->count - base) * sizeof *arena;
    glBufferData(GL_ARRAY_BUFFER, bytes, arena + base, GL_STREAM_DRAW);
    for (unsigned i = 0; i < queued; ++i) {
        apply(&draws[i]);
        glDrawArrays(GL_TRIANGLES, draws[i].first - base, draws[i].count);
    }
    queued = 0;
}

struct pgl_vtx *pglb_alloc(int n)
{
    if (n <= 0 || used + n > VERTEX_BYTES / sizeof *arena) return NULL;
    struct pgl_vtx *p = arena + used;
    used += n;
    return p;
}

void pglb_draw(const struct pgl_state *s, struct pgl_vtx *first, int count)
{
    if (s->fx || s->layer || s->variant >= PGL_V_COUNT) pin_panic("QBENCH unsupported effect");
    if (queued == QUEUE) submit();
    struct draw *cmd = &draws[queued++];
    cmd->state = *s;
    cmd->state.tex = NULL;  // t may be redefined or deleted before submission
    cmd->image = NULL;
    cmd->first = (int)(first - arena);
    cmd->count = count;
    if (s->tex) {
        const struct pgl_tex *t = s->tex;
        struct texture *tex = t->be;
        if (!tex) pin_panic("QBENCH missing texture");
        tex->frame = frame;
        cmd->image = tex;
        cmd->sampling = (struct sampler){
            t->min_filter, t->mag_filter,
            t->wrap_s == GL_REPEAT ? GL_REPEAT : GL_CLAMP_TO_EDGE,
            t->wrap_t == GL_REPEAT ? GL_REPEAT : GL_CLAMP_TO_EDGE, t->levels - 1
        };
    }
}

void pglb_clear(unsigned mask, const float rgba[4], float depth)
{
    submit();
    if (mask & GL_COLOR_BUFFER_BIT) {
        if (rgba != clear_rgba) memcpy(clear_rgba, rgba, sizeof clear_rgba);
        glColorMask(1, 1, 1, 1);
        glClearColor(rgba[0], rgba[1], rgba[2], rgba[3]);
    }
    if (mask & GL_DEPTH_BUFFER_BIT) {
        glDepthMask(GL_TRUE);
        glClearDepthf(clear_z = depth);
    }
    glClear(mask);
    valid = 0;
}

void pglb_begin_frame(void)
{
    used = 0;
    // Match the native backend's per-tile initial colour and depth clear.
    pglb_clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT, clear_rgba, clear_z);
}

void pglb_finish(void)
{
    submit();
    glFinish();
}

void pglb_end_frame(void)
{
    submit();
    const GLenum discard[] = { GL_DEPTH, GL_STENCIL };
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, discard);
    check_gl();
    if (pgl_es_swap_buffers() < 0) pin_panic("QBENCH could not present");
    ++frame;
    free_retired();
    pglb_presented = 1;
}

void pglb_shutdown(void)
{
    free_retired();
    glUseProgram(0);
    glDeleteBuffers(1, &vbo);
    for (int i = 0; i < PGL_V_COUNT; ++i) glDeleteProgram(programs[i]);
    free(arena);
    pgl_es_shutdown();
}
