/*
 * Pipes screensaver: glossy 3D pipes grow through a grid in space, turning
 * at ball joints, until the space is busy; then the scene fades and starts
 * again from a new angle. Original implementation for pinstant.
 *
 * Rendering: pgl on the V3D GPU at 1920x1080, one batch per frame. pgl has
 * no lighting, so every vertex is lit once on the CPU when its piece is
 * built (Blinn-Phong: key + fill light, ambient, white highlight for the
 * fixed camera of the scene) and kept; a frame only replays the vertices.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <pinstant/pin.h>
#ifdef PIN_PIPES_VULKAN
#include "pipes_vk.h"
#else
#include <GL/gl.h>
#include <pgl/pgl.h>
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "ss.h"

#define W 1920
#define H 1080
#define NX 20
#define NY 11
#define NZ 12
#define PIPES 3
#define SIDES 12                 /* around a pipe */
#define STACKS 6                 /* ball joint latitude bands */
#define R_PIPE 0.25f
#define R_BALL 0.36f
#define SPEED 6.5f               /* cells per second, per pipe */
#define MAX_VERTS 110000         /* well under pgl's ~150k per frame */
#define SCENE_S 75.f             /* at most this long, then a new scene */
#define FILL_STOP 0.30f          /* or when this share of the cells is used */

struct v3 { float x, y, z; };
static struct v3 v3(float x, float y, float z) { struct v3 r = { x, y, z }; return r; }
static struct v3 add(struct v3 a, struct v3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static struct v3 sub(struct v3 a, struct v3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static struct v3 mul(struct v3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static float dot(struct v3 a, struct v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static struct v3 norm(struct v3 a) { float l = sqrtf(dot(a, a)); return l > 0 ? mul(a, 1 / l) : a; }

struct vtx { float x, y, z; uint32_t c; };
static struct vtx *verts;            /* finished pieces */
static int nverts;
static struct vtx live[2048];        /* the growing pieces, rebuilt every frame */
static int nlive;

static uint8_t used[NX][NY][NZ];
static int nused;
static struct ss_rng rng;
static struct v3 cam, key_l, fill_l;

static const uint32_t palette[] = { 0xC55A81, 0xA32258, 0x65A9EF, 0x48C78E, 0xF2B84B, 0xB8B2C0, 0xF06464 };
static const int dirs[6][3] = { {1,0,0}, {-1,0,0}, {0,1,0}, {0,-1,0}, {0,0,1}, {0,0,-1} };

struct pipe {
    int alive, cell[3], dir, run_start[3];
    float prog, wait;
    uint32_t col;
};
static struct pipe pipes[PIPES];

static struct v3 center(const int c[3]) { return v3(c[0] - (NX - 1) * .5f, c[1] - (NY - 1) * .5f, c[2] - (NZ - 1) * .5f); }

/* light one vertex (position p, normal n) in base colour col */
static uint32_t shade(struct v3 p, struct v3 n, uint32_t col)
{
    float d1 = dot(n, key_l), d2 = dot(n, fill_l);
    float lit = 0.16f + 0.78f * (d1 > 0 ? d1 : 0) + 0.22f * (d2 > 0 ? d2 : 0);
    struct v3 v = norm(sub(cam, p)), h = norm(add(key_l, v));
    float s = dot(n, h);
    s = s > 0 ? powf(s, 40) * 0.75f : 0;
    float rim = 1 - dot(n, v);                       /* a little edge light for depth */
    rim = rim > 0 ? rim * rim * rim * 0.12f : 0;
    float c[3] = { (col >> 16 & 255) / 255.f, (col >> 8 & 255) / 255.f, (col & 255) / 255.f };
    uint32_t o = 0xFF000000u;
    for (int i = 0; i < 3; i++) {
        float x = c[i] * lit + s + rim;
        x = x > 1 ? 1 : x;
        o |= (uint32_t)(x * 255 + .5f) << (16 - 8 * i);
    }
    return o;
}

static void put(struct vtx *buf, int *n, int cap, struct v3 p, uint32_t c)
{
    if (*n >= cap) return;
    struct vtx *v = &buf[(*n)++];
    v->x = p.x; v->y = p.y; v->z = p.z; v->c = c;
}

static void basis(struct v3 a, struct v3 *u, struct v3 *w)
{
    struct v3 t = fabsf(a.x) < .9f ? v3(1, 0, 0) : v3(0, 1, 0);
    *u = norm(v3(a.y * t.z - a.z * t.y, a.z * t.x - a.x * t.z, a.x * t.y - a.y * t.x));
    *w = v3(a.y * u->z - a.z * u->y, a.z * u->x - a.x * u->z, a.x * u->y - a.y * u->x);
}

static void cylinder(struct vtx *buf, int *n, int cap, struct v3 a, struct v3 b, uint32_t col)
{
    struct v3 ax = norm(sub(b, a)), u, w;
    basis(ax, &u, &w);
    for (int i = 0; i < SIDES; i++) {
        float a0 = 6.2831853f * i / SIDES, a1 = 6.2831853f * (i + 1) / SIDES;
        struct v3 n0 = add(mul(u, cosf(a0)), mul(w, sinf(a0))), n1 = add(mul(u, cosf(a1)), mul(w, sinf(a1)));
        struct v3 p0 = add(a, mul(n0, R_PIPE)), p1 = add(a, mul(n1, R_PIPE));
        struct v3 q0 = add(b, mul(n0, R_PIPE)), q1 = add(b, mul(n1, R_PIPE));
        uint32_t cp0 = shade(p0, n0, col), cp1 = shade(p1, n1, col), cq0 = shade(q0, n0, col), cq1 = shade(q1, n1, col);
        put(buf, n, cap, p0, cp0); put(buf, n, cap, q0, cq0); put(buf, n, cap, q1, cq1);
        put(buf, n, cap, p0, cp0); put(buf, n, cap, q1, cq1); put(buf, n, cap, p1, cp1);
    }
}

static void ball(struct vtx *buf, int *n, int cap, struct v3 c, float r, uint32_t col)
{
    for (int i = 0; i < STACKS; i++) {
        float t0 = 3.14159265f * i / STACKS, t1 = 3.14159265f * (i + 1) / STACKS;
        for (int j = 0; j < SIDES; j++) {
            float p0 = 6.2831853f * j / SIDES, p1 = 6.2831853f * (j + 1) / SIDES;
            struct v3 nn[4] = {
                v3(sinf(t0) * cosf(p0), cosf(t0), sinf(t0) * sinf(p0)), v3(sinf(t1) * cosf(p0), cosf(t1), sinf(t1) * sinf(p0)),
                v3(sinf(t1) * cosf(p1), cosf(t1), sinf(t1) * sinf(p1)), v3(sinf(t0) * cosf(p1), cosf(t0), sinf(t0) * sinf(p1)) };
            struct v3 pp[4];
            uint32_t cc[4];
            for (int k = 0; k < 4; k++) { pp[k] = add(c, mul(nn[k], r)); cc[k] = shade(pp[k], nn[k], col); }
            if (i > 0) { put(buf, n, cap, pp[0], cc[0]); put(buf, n, cap, pp[1], cc[1]); put(buf, n, cap, pp[2], cc[2]); }
            if (i < STACKS - 1) { put(buf, n, cap, pp[0], cc[0]); put(buf, n, cap, pp[2], cc[2]); put(buf, n, cap, pp[3], cc[3]); }
        }
    }
}

static int inside(const int c[3]) { return c[0] >= 0 && c[0] < NX && c[1] >= 0 && c[1] < NY && c[2] >= 0 && c[2] < NZ; }
static int free_at(const int c[3]) { return inside(c) && !used[c[0]][c[1]][c[2]]; }
static void step_cell(const int c[3], int d, int o[3]) { for (int i = 0; i < 3; i++) o[i] = c[i] + dirs[d][i]; }
static void mark(const int c[3]) { used[c[0]][c[1]][c[2]] = 1; nused++; }

static int pick_dir(const int c[3], int cur)
{
    int opts[6], n = 0, nx[3];
    for (int d = 0; d < 6; d++) {
        if (cur >= 0 && (d ^ 1) == cur) continue;    /* never straight back */
        step_cell(c, d, nx);
        if (free_at(nx)) opts[n++] = d;
    }
    return n ? opts[ss_randi(&rng, n)] : -1;
}

static void spawn(struct pipe *p)
{
    memset(p, 0, sizeof *p);
    for (int tries = 0; tries < 200; tries++) {
        int c[3] = { ss_randi(&rng, NX), ss_randi(&rng, NY), ss_randi(&rng, NZ) };
        if (!free_at(c)) continue;
        int d = pick_dir(c, -1);
        if (d < 0) continue;
        memcpy(p->cell, c, sizeof c);
        memcpy(p->run_start, c, sizeof c);
        p->dir = d;
        int nx[3];
        step_cell(c, d, nx);
        mark(c); mark(nx);                           /* the next cell is reserved while we grow into it */
        p->col = palette[ss_randi(&rng, (int)(sizeof palette / sizeof palette[0]))];
        p->alive = 1;
        ball(verts, &nverts, MAX_VERTS, center(c), R_BALL, p->col);   /* start cap */
        return;
    }
}

static float scene_t, fade_out;
static int resetting;

static void new_scene(void)
{
    memset(used, 0, sizeof used);
    nused = 0;
    nverts = 0;
    scene_t = 0;
    fade_out = 0;
    resetting = 0;
    /* a new viewpoint: the camera circles the grid a little each scene */
    float yaw = (ss_randf(&rng) - .5f) * 0.9f, pitch = (ss_randf(&rng) - .5f) * 0.5f, dist = 21.5f;
    cam = v3(dist * sinf(yaw) * cosf(pitch), dist * sinf(pitch), dist * cosf(yaw) * cosf(pitch));
    key_l = norm(v3(-0.45f + ss_randf(&rng) * 0.3f, 0.75f, 0.55f));
    fill_l = norm(v3(0.6f, -0.3f, 0.4f));
    for (int i = 0; i < PIPES; i++) { pipes[i].alive = 0; pipes[i].wait = 0.4f + i * 1.1f; }
}

static void grow(struct pipe *p, float dt)
{
    if (!p->alive) {
        p->wait -= dt;
        if (p->wait <= 0 && !resetting) spawn(p);
        return;
    }
    p->prog += dt * SPEED;
    while (p->prog >= 1 && p->alive) {
        p->prog -= 1;
        step_cell(p->cell, p->dir, p->cell);         /* arrived in the reserved cell */
        int nx[3], d = p->dir;
        step_cell(p->cell, d, nx);
        if (!free_at(nx) || ss_randf(&rng) < 0.22f) d = pick_dir(p->cell, p->dir);
        if (d != p->dir) {                           /* a turn or the end: close the run with a joint */
            cylinder(verts, &nverts, MAX_VERTS, center(p->run_start), center(p->cell), p->col);
            ball(verts, &nverts, MAX_VERTS, center(p->cell), R_BALL, p->col);
            memcpy(p->run_start, p->cell, sizeof p->cell);
        }
        if (d < 0) { p->alive = 0; p->wait = 0.3f + ss_randf(&rng) * 0.8f; p->prog = 0; break; }
        p->dir = d;
        step_cell(p->cell, d, nx);
        mark(nx);
    }
}

#ifndef PIN_PIPES_VULKAN
static void draw_bg(void)
{
    ss_ortho(W, H);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);
    glBegin(GL_QUADS);
    glColor4ub(0x17, 0x14, 0x1C, 255); glVertex2f(0, 0); glVertex2f(W, 0);
    glColor4ub(0x0D, 0x0B, 0x10, 255); glVertex2f(W, H); glVertex2f(0, H);
    glEnd();
}
#endif

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
#ifdef PIN_PIPES_VULKAN
    pipes_vk_init(W,H,MAX_VERTS+2048);
    int test_frames=0;
    for(int i=1;i<argc;i++) {
        const char *p=strstr(argv[i],"test_frames=");
        if(p) test_frames=atoi(p+12);
    }
    unsigned rendered=0;
#else
    pgl_init(W, H);
#endif
    verts = malloc(sizeof *verts * MAX_VERTS);
    if (!verts) pin_panic("pipes: no memory");
    int64_t us = 0;
    pin_utc(&us);
    ss_rng_seed(&rng, (uint64_t)us ^ pin_time_us());
    new_scene();
    uint64_t last = pin_time_us();
    for (;;) {
        uint64_t now = pin_time_us();
        float dt = (float)(now - last) / 1e6f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        scene_t += dt;
        for (int i = 0; i < PIPES; i++) grow(&pipes[i], dt);
        if (!resetting && (scene_t > SCENE_S || nused > FILL_STOP * NX * NY * NZ || nverts > MAX_VERTS - 4000))
            resetting = 1;
        if (resetting) {
            fade_out += dt / 1.4f;
            if (fade_out >= 1) new_scene();
        }

        /* the growing ends */
        nlive = 0;
        for (int i = 0; i < PIPES; i++) {
            struct pipe *p = &pipes[i];
            if (!p->alive) continue;
            struct v3 a = center(p->run_start), b = add(center(p->cell), mul(v3((float)dirs[p->dir][0], (float)dirs[p->dir][1], (float)dirs[p->dir][2]), p->prog));
            if (dot(sub(b, a), sub(b, a)) > 1e-4f) cylinder(live, &nlive, 2048, a, b, p->col);
        }

#ifdef PIN_PIPES_VULKAN
        float yaw=atan2f(cam.x,cam.z),pitch=atan2f(cam.y,sqrtf(cam.x*cam.x+cam.z*cam.z));
        float cy=cosf(yaw),sy=sinf(yaw),cp=cosf(pitch),sp=sinf(pitch);
        float dist=sqrtf(dot(cam,cam)),t=.45f,aspect=(float)W/H,za=80.f/(1.f-80.f),zb=za;
        /* Same camera as pgl, with Vulkan's downward Y and zero-to-one Z. */
        float matrix[16]={cy/(t*aspect),sp*sy/t,za*cp*sy,-cp*sy,
            0,-cp/t,za*sp,-sp,
            -sy/(t*aspect),sp*cy/t,za*cp*cy,-cp*cy,
            0,0,-za*dist+zb,dist};
        float opacity=resetting ? 1-ss_smooth(fade_out) : ss_smooth(scene_t/.6f);
        pipes_vk_draw(verts,(uint32_t)nverts,live,(uint32_t)nlive,matrix,opacity);
        if(test_frames>0 && ++rendered>=(unsigned)test_frames) break;
#else
        glClearColor(0, 0, 0, 1);
        glClearDepth(1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        draw_bg();
        glViewport(0, 0, W, H);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        float n = 1.f, t = n * 0.45f;                /* ~48 degrees vertical */
        glFrustum(-t * W / H, t * W / H, -t, t, n, 80);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        /* look from cam at the origin */
        float yaw = atan2f(cam.x, cam.z), pitch = atan2f(cam.y, sqrtf(cam.x * cam.x + cam.z * cam.z));   /* (the SDK libm has no asinf) */
        glTranslatef(0, 0, -sqrtf(dot(cam, cam)));
        glRotatef(pitch * 57.29578f, 1, 0, 0);
        glRotatef(-yaw * 57.29578f, 0, 1, 0);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDepthMask(GL_TRUE);
        glBegin(GL_TRIANGLES);
        for (int i = 0; i < nverts; i++) { glColor4ub((GLubyte)(verts[i].c >> 16), (GLubyte)(verts[i].c >> 8), (GLubyte)verts[i].c, 255); glVertex3f(verts[i].x, verts[i].y, verts[i].z); }
        for (int i = 0; i < nlive; i++) { glColor4ub((GLubyte)(live[i].c >> 16), (GLubyte)(live[i].c >> 8), (GLubyte)live[i].c, 255); glVertex3f(live[i].x, live[i].y, live[i].z); }
        glEnd();
        if (resetting || scene_t < 0.6f) {           /* fade through Void between scenes */
            float a = resetting ? ss_smooth(fade_out) : 1 - ss_smooth(scene_t / 0.6f);
            ss_ortho(W, H);
            glDisable(GL_DEPTH_TEST);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glBegin(GL_QUADS);
            glColor4f(0x0D / 255.f, 0x0B / 255.f, 0x10 / 255.f, a);
            glVertex2f(0, 0); glVertex2f(W, 0); glVertex2f(W, H); glVertex2f(0, H);
            glEnd();
            glDisable(GL_BLEND);
        }
        pgl_swap();
#endif
    }
#ifdef PIN_PIPES_VULKAN
    pipes_vk_finish();free(verts);
#endif
    return 0;
}
