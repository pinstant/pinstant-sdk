/*
 * gfx_pgl.c - gfx backend for the console: pgl (OpenGL 1.1 subset on the
 * V3D GPU). Renders at 1920x1080 (the screen size, so the HVS shows it 1:1)
 * with one texture and one blend state, so a whole frame is one GPU batch.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <GL/gl.h>
#include <pgl/pgl.h>
#include "gfx.h"

static GLuint tex;

void gfxb_init(const uint8_t *rgba, int w, int h)
{
    pgl_init(SCREEN_W, SCREEN_H);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}

void gfxb_begin(rgba_t c)
{
    glViewport(0, 0, SCREEN_W, SCREEN_H);
    glClearColor(((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0, SCREEN_W, SCREEN_H, 0, -1, 1);      /* pixels, origin top-left */
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_QUADS);
}

static void col(rgba_t c)
{
    glColor4ub((GLubyte)(c >> 16), (GLubyte)(c >> 8), (GLubyte)c, (GLubyte)(c >> 24));
}

void gfxb_quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1,
               rgba_t top, rgba_t bottom)
{
    col(top);
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y0);
    col(bottom);
    glTexCoord2f(u1, v1); glVertex2f(x1, y1);
    glTexCoord2f(u0, v1); glVertex2f(x0, y1);
}

void gfxb_end(void)
{
    glEnd();
    pgl_swap();
}

void gfxb_shutdown(void) { pgl_shutdown(); }
