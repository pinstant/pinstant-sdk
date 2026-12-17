// scene.c - tests/host/pgl_fx: drive pgl (front-end + V3D back-end) on the
// fake GPU and write everything it submits.
//   scene legacy <dump>   three frames of ordinary GL 1.1 drawing, no pgl_fx
//                         call: built against the old and the new back-end,
//                         the dumps must be the same
//   scene fx <dump>       (new back-end only) backdrops, glass, a layer and
//                         the smoke ring, then a failing job and no memory
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern FILE *fake_dump;
extern int fake_submits, fake_fail_at, fake_nomem_over, fake_presents;
static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static GLuint make_tex(int w, int h, int mips, GLenum wrap)
{
    GLuint t; glGenTextures(1, &t); glBindTexture(GL_TEXTURE_2D, t);
    unsigned char *px = malloc((size_t)w * h * 4);
    for (int l = 0; w >= 1 && h >= 1; l++) {
        for (int i = 0; i < w * h * 4; i++) px[i] = (unsigned char)(i * 7 + l * 31 + w);
        glTexImage2D(GL_TEXTURE_2D, l, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
        if (!mips || (w == 1 && h == 1)) break;
        w = w > 1 ? w / 2 : 1; h = h > 1 ? h / 2 : 1;
    }
    free(px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (GLint)wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (GLint)wrap);
    return t;
}
static void quad(float x, float y, float w, float h, float r, float g, float b, float a)
{
    glColor4f(r, g, b, a);
    glBegin(GL_QUADS);
    glTexCoord2f(0, 0); glVertex2f(x, y);
    glTexCoord2f(1, 0); glVertex2f(x + w, y);
    glTexCoord2f(1, 1); glVertex2f(x + w, y + h);
    glTexCoord2f(0, 1); glVertex2f(x, y + h);
    glEnd();
}
static void ortho(int w, int h)
{
    glMatrixMode(GL_PROJECTION); glLoadIdentity(); glOrtho(0, w, h, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW); glLoadIdentity();
}
static void ordinary(GLuint ta, GLuint tb, int f)
{
    glViewport(0, 0, 1920, 1080);
    glClearColor(0.1f, 0.2f, 0.3f, 1); glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    ortho(1920, 1080);
    glDisable(GL_TEXTURE_2D); glDisable(GL_BLEND);
    quad(0, 0, 1920, 1080, 0.2f, 0.1f, 0.3f, 1);
    glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, ta);
    for (int i = 0; i < 12; i++) quad(40.0f + 150 * i + f * 3, 200, 140, 90, 1, 1, 1, 1);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindTexture(GL_TEXTURE_2D, tb);
    quad(300, 400, 600, 300, 1, 0.5f, 0.5f, 0.6f);
    glViewport(100, 100, 800, 500);              // the dashboard clips lists with the viewport
    ortho(800, 500);
    quad(-50, -50, 400, 400, 1, 1, 1, 0.9f);
    glEnable(GL_ALPHA_TEST); glAlphaFunc(GL_GREATER, 0.666f);
    quad(200, 100, 300, 300, 1, 1, 1, 1);
    glDisable(GL_ALPHA_TEST);
    glViewport(0, 0, 1920, 1080); ortho(1920, 1080);
    glBlendFunc(GL_ONE, GL_ONE); glColorMask(1, 1, 1, 0);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glEnable(GL_CULL_FACE); glCullFace(GL_FRONT);
    glDisable(GL_TEXTURE_2D);
    glBegin(GL_TRIANGLES);
    glColor4f(1, 0, 0, 1); glVertex3f(900, 100, 0.5f); glColor4f(0, 1, 0, 1); glVertex3f(1300, 700, 0.2f);
    glColor4f(0, 0, 1, 1); glVertex3f(600, 700, -0.2f);
    glEnd();
    glDisable(GL_CULL_FACE); glDisable(GL_DEPTH_TEST); glColorMask(1, 1, 1, 1); glDisable(GL_BLEND);
}

#ifdef SCENE_FX
#include <pgl/pgl_fx.h>
static void fx_frame(GLuint ta, GLuint tb, GLuint noise, int f, int expect)
{
    ordinary(ta, tb, f);
    glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_TEXTURE_2D);
    // frosted bar over what is drawn so far
    unsigned bd = pgl_fx_backdrop(0, 0, 0, 1920, 1080, 0);
    CHECK(!!bd == !!expect);
    float gp[4] = { 0.05f, 0.04f, 0.06f, 0.7f };
    if (bd && pgl_fx_begin(PGL_FX_GLASS, gp, 4)) {
        glBindTexture(GL_TEXTURE_2D, ta); pgl_fx_tex2(bd);
        glBegin(GL_QUADS);
        glColor4f(500 / 1920.0f, 20 / 1080.0f, 0.9f, 0.02f); glTexCoord2f(0.5f, 0.5f); glVertex2f(500, 20);
        glColor4f(1400 / 1920.0f, 20 / 1080.0f, 0.9f, 0.02f); glVertex2f(1400, 20);
        glColor4f(1400 / 1920.0f, 88 / 1080.0f, 0.9f, 0.0f); glVertex2f(1400, 88);
        glColor4f(500 / 1920.0f, 88 / 1080.0f, 0.9f, 0.0f); glVertex2f(500, 88);
        glEnd();
        pgl_fx_end();
    } else CHECK(!expect);
    // the ring at half resolution, then put over the frame
    struct pgl_fx_portal p; pgl_fx_portal_defaults(&p); p.time = f / 60.0f;
    int lay = pgl_fx_layer_begin(0, 100, 300, 640, 480, 0);
    CHECK(!!lay == !!expect);
    glBindTexture(GL_TEXTURE_2D, noise);
    int ring = pgl_fx_portal_ring(&p, 196, 396, 384, 216, 16, 96, 1, 1, 0, 0.5f);
    CHECK(!!ring == !!(expect || pgl_fx_status() == PGL_FX_OK));
    if (lay) {
        unsigned lt = pgl_fx_layer_end();
        CHECK(lt != 0);
        glBindTexture(GL_TEXTURE_2D, lt);
        quad(100, 300, 640, 480, 1, 1, 1, 1);
    }
    // a second, small backdrop (a strip), reading the first one's glass
    unsigned bd2 = pgl_fx_backdrop(1, 0, 0, 1920, 140, 0);
    CHECK(!!bd2 == !!expect);
    glDisable(GL_BLEND);
}
#endif

int main(int argc, char **argv)
{
    if (argc < 3) return 2;
    fake_dump = fopen(argv[2], "w");
    pgl_init(1920, 1080);
    GLuint ta = make_tex(64, 64, 1, GL_REPEAT), tb = make_tex(300, 200, 0, GL_CLAMP);
    if (!strcmp(argv[1], "legacy")) {
        for (int f = 0; f < 3; f++) { ordinary(ta, tb, f); pgl_swap(); }
        CHECK(fake_submits == 3);
        CHECK(fake_presents == 3);
    }
#ifdef SCENE_FX
    else {
        static unsigned char nz[64 * 64 * 4];
        pgl_fx_noise_rgba(nz, 64);
        GLuint noise; glGenTextures(1, &noise); glBindTexture(GL_TEXTURE_2D, noise);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nz);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        CHECK(pgl_fx_version() == PGL_FX_API);
        CHECK(pgl_fx_status() == PGL_FX_OK);
        // frame 0: effects are asked for the first time mid-frame: programs work at
        // once, off-screen passes start with the next frame
        fprintf(fake_dump, "FRAME 0\n");
        fx_frame(ta, tb, noise, 0, 0); pgl_swap();
        CHECK(fake_submits == 1);
        // frame 1: backdrop (4 jobs), layer (1), strip backdrop (4), the frame
        fprintf(fake_dump, "FRAME 1\n");
        fx_frame(ta, tb, noise, 1, 1); pgl_swap();
        CHECK(fake_submits == 1 + 10);
        // MEDIUM: the passes take turns: backdrop 0 on even frames; backdrop 1 and layer 0 on odd
        pgl_fx_set_level(PGL_FX_MEDIUM);
        int s0 = fake_submits;
        fprintf(fake_dump, "FRAME 2\n");
        fx_frame(ta, tb, noise, 2, 1); pgl_swap();          // pgl_stats.frames == 2: backdrop 0 (4 jobs), the frame
        CHECK(fake_submits == s0 + 5);
        s0 = fake_submits;
        fprintf(fake_dump, "FRAME 3\n");
        fx_frame(ta, tb, noise, 3, 1); pgl_swap();          // 3: layer 0 (1), backdrop 1 (4), the frame
        CHECK(fake_submits == s0 + 6);
        // SIMPLE: nothing
        pgl_fx_set_level(PGL_FX_SIMPLE);
        CHECK(pgl_fx_status() == PGL_FX_OFF);
        s0 = fake_submits;
        fprintf(fake_dump, "FRAME 4\n");
        fx_frame(ta, tb, noise, 4, 0); pgl_swap();
        CHECK(fake_submits == s0 + 1);
        pgl_fx_set_level(PGL_FX_HIGH);
        // PGL_FX_IF_SAME: the copy is made again only when what is behind it changed
        static const int same_f[6] = { 0, 0, 0, 1, 1, 1 }, same_jobs[6] = { 5, 5, 1, 5, 1, 5 };
        for (int i = 0; i < 6; i++) {
            // 0: the flag is new, the frame was not hashed. 1: hashed, first key. 2: the same.
            // 3: the draws moved. 4: the same. 5: the same draws, a texture uploaded since.
            s0 = fake_submits;
            fprintf(fake_dump, "FRAME %d\n", 40 + i);
            if (i == 5) { glBindTexture(GL_TEXTURE_2D, noise); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nz); }
            if (i == 2) {
                glBindTexture(GL_TEXTURE_2D, ta);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            }
            ordinary(ta, tb, same_f[i]);
            CHECK(pgl_fx_backdrop(0, 0, 0, 1920, 1080, PGL_FX_IF_SAME) != 0);
            pgl_swap();
            CHECK(fake_submits == s0 + same_jobs[i]);
        }
        // Identical draws, changed filter or spread. Only the identical pair reuses.
        for (int i = 0; i < 4; i++) {
            s0 = fake_submits;
            fprintf(fake_dump, "FRAME %d\n", 46 + i);
            pgl_fx_blur_spread = i < 2 ? 1.0f : 0.55f;
            ordinary(ta, tb, 1);
            CHECK(pgl_fx_backdrop(0, 0, 0, 1920, 1080, PGL_FX_IF_SAME | PGL_FX_FINE_BLUR));
            pgl_swap();
            CHECK(fake_submits == s0 + (i % 2 ? 1 : 4));
        }
        pgl_fx_blur_spread = 1.0f;
        // a layer over the bottom right of the frame: the centre of its viewport is left of and
        // above the target (run_pgl_fx_tests.py checks the VIEWPORT_OFFSET packets)
        for (int i = 0; i < 2; i++) {
            static const int at[2][4] = { { 1500, 800, 300, 200 }, { 1357, 591, 553, 363 } };
            s0 = fake_submits;
            fprintf(fake_dump, "FRAME %d\n", 50 + i);
            ordinary(ta, tb, 0);
            glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA); glEnable(GL_TEXTURE_2D);
            struct pgl_fx_portal p; pgl_fx_portal_defaults(&p);
            CHECK(pgl_fx_layer_begin(0, at[i][0], at[i][1], at[i][2], at[i][3], 0));
            glBindTexture(GL_TEXTURE_2D, noise);
            CHECK(pgl_fx_portal_ring(&p, (float)at[i][0] + 60, (float)at[i][1] + 60, (float)at[i][2] - 120, (float)at[i][3] - 120, 16, 54, 1, 0, 0, 0));
            unsigned lt = pgl_fx_layer_end();
            CHECK(lt != 0);
            glBindTexture(GL_TEXTURE_2D, lt);
            quad((float)at[i][0], (float)at[i][1], (float)at[i][2], (float)at[i][3], 1, 1, 1, 1);
            glDisable(GL_BLEND);
            pgl_swap();
            CHECK(fake_submits == s0 + 2);
        }
        // a full-resolution layer with PGL_FX_IF_SAME, holding a backdrop (as a dialog's frozen screen):
        // 0: the flags are new, not hashed. 1: hashed, first key. 2: the same: neither is made.
        // 3: the draws moved. 4: the same. 5: freed, the same draws: the layer again, the copy kept.
        // 6: unseen draws before a backdrop: kept for the copy, not on the frame.
        {
            static const int lf[7] = { 0, 0, 0, 1, 1, 1, 1 }, ljobs[7] = { 6, 6, 1, 6, 1, 2, 5 };
            for (int i = 0; i < 7; i++) {
                s0 = fake_submits;
                fprintf(fake_dump, "FRAME %d\n", 60 + i);
                if (i == 5) pgl_fx_layer_free(1);
                if (i < 6) {
                    CHECK(pgl_fx_layer_begin(1, 0, 0, 1920, 1080, PGL_FX_LAYER_FULL | PGL_FX_IF_SAME));
                    ordinary(ta, tb, lf[i]);
                    CHECK(pgl_fx_backdrop(2, 0, 0, 1920, 1080, PGL_FX_IF_SAME) != 0);
                    unsigned lt = pgl_fx_layer_end();
                    CHECK(lt != 0);
                    glBindTexture(GL_TEXTURE_2D, lt); glEnable(GL_TEXTURE_2D); glDisable(GL_BLEND);
                    quad(0, 0, 1920, 1080, 1, 1, 1, 1);
                } else {
                    pgl_fx_unseen(1);
                    ordinary(ta, tb, 0);
                    pgl_fx_unseen(0);
                    CHECK(pgl_fx_backdrop(3, 0, 0, 1920, 1080, 0) != 0);
                }
                pgl_swap();
                CHECK(fake_submits == s0 + ljobs[i]);
            }
            CHECK(pgl_fx_layer_begin(0, 0, 0, 640, 480, 0));        // a half layer cannot hold a backdrop
            CHECK(pgl_fx_backdrop(2, 0, 0, 1920, 1080, 0) == 0);
            pgl_fx_layer_end();
            pgl_swap();
            pgl_fx_layer_free(1);
        }
        // a job of an effects frame fails: effects stay off, ordinary drawing goes on
        fake_fail_at = fake_submits + 2;
        fprintf(fake_dump, "FRAME 5\n");
        fx_frame(ta, tb, noise, 5, 1); pgl_swap();
        CHECK(pgl_fx_status() == PGL_FX_FAULT);
        s0 = fake_submits; int p0 = fake_presents;
        fprintf(fake_dump, "FRAME 6\n");
        fx_frame(ta, tb, noise, 6, 0); pgl_swap();
        CHECK(fake_submits == s0 + 1);
        CHECK(fake_presents == p0 + 1);
        // a new pgl_init clears the fault; then no memory for a target
        pgl_shutdown(); pgl_init(1920, 1080);
        ta = make_tex(64, 64, 1, GL_REPEAT); tb = make_tex(300, 200, 0, GL_CLAMP);
        glGenTextures(1, &noise); glBindTexture(GL_TEXTURE_2D, noise);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, nz);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        CHECK(pgl_fx_status() == PGL_FX_OK);
        fprintf(fake_dump, "FRAME 7\n");
        fx_frame(ta, tb, noise, 7, 0); pgl_swap();
        fake_nomem_over = 64 * 1024;
        fprintf(fake_dump, "FRAME 8\n");
        ordinary(ta, tb, 8);
        CHECK(pgl_fx_backdrop(0, 0, 0, 1920, 1080, 0) == 0);
        CHECK(pgl_fx_status() == PGL_FX_NOMEM);
        pgl_swap();
        fake_nomem_over = 0;
    }
#endif
    pgl_shutdown();
    fclose(fake_dump);
    if (fails) { fprintf(stderr, "%d check(s) failed\n", fails); return 1; }
    puts("ok");
    return 0;
}
