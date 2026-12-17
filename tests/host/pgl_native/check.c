// SPDX-License-Identifier: MIT
// Build with the SDK for a pixel check or with fake_gpu.c for a host test.
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <pgl/pgl_fx.h>
#include <stdio.h>
#include "check.h"

#ifdef PGL_HOST_TEST
#define LOG printf
#define MAIN int main(void)
extern int fake_submits, fake_presents, fake_nomem_over;
extern int fake_bo_dump(FILE *);
#else
#include <pinstant/pin.h>
#define LOG pin_log
#define MAIN int pin_main(int argc, char **argv)
static int passed;
static void pixels(void *data, int w, int h, int pitch)
{
    unsigned colors[4];
    for (int i = 0; i < 4; i++) {
        int x = (1 + 2 * (i & 1)) * w / 4, y = (1 + (i & 2)) * h / 4;
        const volatile unsigned *row = (const volatile unsigned *)((char *)data + y * pitch);
        colors[i] = row[x] & 0xffffff;
    }
    LOG("pgl check pixels %06x %06x %06x %06x", colors[0], colors[1], colors[2], colors[3]);
    passed = colors[0] == 0xff0000 && colors[1] == 0x00ff00 &&
             colors[2] == 0x0000ff && colors[3] == 0xffffff;
}
#endif
#define CHECK(c) do { if (!(c)) { LOG("pgl check FAILED line %d\n", __LINE__); return 1; } } while (0)

MAIN
{
    pgl_init(320, 240);
    GLuint id = pglCreateProgram(&check_program);
    CHECK(id && glGetAttribLocation(id, "pos") == 0 && glGetAttribLocation(id, "tint") == 1);
    glUseProgram(id);
    GLint loc = glGetUniformLocation(id, "offset");
    glUniform1f(loc, 0.5f);
    CHECK(glGetError() == GL_INVALID_OPERATION && glGetError() == GL_NO_ERROR);
    glUniform2f(loc, -0.5f, 0.5f);
    glUniform1i(glGetUniformLocation(id, "image0"), 1);
    glActiveTexture(GL_TEXTURE1);
    GLuint tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    const unsigned yellow = 0xff00ffff, white = 0xffffffff;
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, &yellow);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    GLuint vao, b[3];
    glGenVertexArrays(1, &vao);
    glBindVertexArray(vao);
    glGenBuffers(3, b);
    const float xy[] = {-.4f,-.4f, .4f,-.4f, -.4f,.4f, .4f,.4f};
    glBindBuffer(GL_ARRAY_BUFFER, b[0]);
    glBufferData(GL_ARRAY_BUFFER, sizeof xy, xy, GL_STATIC_DRAW);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
    glEnableVertexAttribArray(0);
    const unsigned top[] = {0xffff00ff, 0xffffff00}, bottom[] = {0xffff0000, 0xffffffff};
    glBindBuffer(GL_ARRAY_BUFFER, b[1]);
    glBufferData(GL_ARRAY_BUFFER, sizeof top, top, GL_DYNAMIC_DRAW);
    glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 0, NULL);
    glVertexAttribDivisor(1, 1);
    glEnableVertexAttribArray(1);
    const GLushort indices[] = {9, 0,1,2, 2,1,3};
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, b[2]);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof indices, indices, GL_STATIC_DRAW);
    glBindVertexArray(0);
    glBindVertexArray(vao);
    // Arm replay before opening the frame. The backdrop is evaluated after
    // all the input objects have been deleted.
    const float params[4] = {0};
    CHECK(pgl_fx_begin(PGL_FX_GLASS, params, 4));
    pgl_fx_end();
    glClear(GL_COLOR_BUFFER_BIT);
    glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, NULL);
    CHECK(glGetError() == GL_INVALID_OPERATION);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, 3);
    CHECK(glGetError() == GL_INVALID_OPERATION);
    glBufferSubData(GL_ARRAY_BUFFER, sizeof top, 1, bottom);
    CHECK(glGetError() == GL_INVALID_VALUE);
    glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)2, 2);
    CHECK(glGetError() == GL_NO_ERROR);
    // Same range, but the first referenced vertex now lies outside the VBO.
    glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 2, sizeof indices[0], indices);
    glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)2, 2);
    CHECK(glGetError() == GL_INVALID_OPERATION);
#ifdef PGL_HOST_TEST
    fake_nomem_over = 1;
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof bottom, bottom);
    CHECK(glGetError() == GL_OUT_OF_MEMORY);
    fake_nomem_over = 0;
#endif
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof bottom, bottom);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, &white);
    glUniform2f(loc, -0.5f, -0.5f);
    glDrawArraysInstanced(GL_TRIANGLE_STRIP, 0, 4, 2);
    CHECK(pgl_fx_backdrop(0, 0, 0, 320, 240, 0));
    glDeleteProgram(id);
    glUseProgram(0);
    glDeleteBuffers(3, b);
    glDeleteVertexArrays(1, &vao);
    glDeleteTextures(1, &tex);
    CHECK(glGetError() == GL_NO_ERROR && pgl_stats.draws == 2 && !pgl_stats.dropped);
#ifndef PGL_HOST_TEST
    pgl_present_hook = pixels;
#endif
    pgl_swap();
    CHECK(pgl_fx_status() == PGL_FX_OK);
    pgl_shutdown();
#ifdef PGL_HOST_TEST
    CHECK(fake_submits > 1 && fake_presents == 1);
    FILE *f = tmpfile();
    CHECK(f);
    fake_bo_dump(f);
    CHECK(!ftell(f));
    fclose(f);
#else
    CHECK(passed);
#endif
    LOG("pgl native check passed\n");
    return 0;
}
