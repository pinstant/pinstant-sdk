// triangle - Pinstant SDK sample: pgl (OpenGL 1.1 subset) on the V3D GPU.
//   A spinning colour triangle over a textured, depth-tested quad.
//   Left/Right change speed, P toggles pause on mini-dash (off by default), Esc exits.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <GL/gl.h>
#include <pgl/pgl.h>

#define W 1280
#define H 720

static GLuint make_checker(void)
{
    static uint8_t px[64 * 64 * 4];
    for (int y = 0; y < 64; y++)
        for (int x = 0; x < 64; x++) {
            int on = ((x >> 3) ^ (y >> 3)) & 1;
            uint8_t *p = &px[(y * 64 + x) * 4];
            p[0] = on ? 230 : 40; p[1] = on ? 230 : 60; p[2] = on ? 230 : 110; p[3] = 255;
        }
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    return t;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    pgl_init(W, H);
    GLuint tex = make_checker();
    float angle = 0, speed = 1.5f;
    int pause_on_minidash = 0;

    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_down(PIN_KEY_LEFT))  speed -= 0.05f;
        if (pin_key_down(PIN_KEY_RIGHT)) speed += 0.05f;
        if (pin_key_pressed(PIN_KEY_P)) {
            pause_on_minidash = !pause_on_minidash;
            pin_set_pause_on_minidash(pause_on_minidash);
        }
        if (!pin_paused()) angle += speed;

        glViewport(0, 0, W, H);
        glClearColor(0.05f, 0.05f, 0.12f, 1);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glFrustum(-0.1 * W / H, 0.1 * W / H, -0.1, 0.1, 0.1, 100);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        glTranslatef(0, -0.3f, -4);
        glRotatef(-60, 1, 0, 0);

        // floor: textured quad
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        glColor4f(1, 1, 1, 1);
        glBegin(GL_QUADS);
        glTexCoord2f(0, 0); glVertex3f(-3, -3, 0);
        glTexCoord2f(4, 0); glVertex3f(3, -3, 0);
        glTexCoord2f(4, 4); glVertex3f(3, 3, 0);
        glTexCoord2f(0, 4); glVertex3f(-3, 3, 0);
        glEnd();

        // spinning triangle standing on it
        glDisable(GL_TEXTURE_2D);
        glRotatef(90, 1, 0, 0);
        glRotatef(angle, 0, 1, 0);
        glBegin(GL_TRIANGLES);
        glColor3f(1, 0.2f, 0.2f); glVertex3f(-1, 0, 0);
        glColor3f(0.2f, 1, 0.2f); glVertex3f(1, 0, 0);
        glColor3f(0.2f, 0.4f, 1); glVertex3f(0, 1.6f, 0);
        glEnd();

        pgl_swap();                            // submit to the GPU, present at vsync
    }
    pgl_shutdown();
    return 0;
}
