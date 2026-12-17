/* GPL-2.0. Exercise the real Quake Duo view switch with a mock display and PGL. */
#include <assert.h>
#include <stddef.h>
int ramfs_add(const char *, void *, size_t); /* supplied by the SDK libc on the console */
#include "../src/pin_glue.c"

static int stacked, calls, width, height;
static int display(struct pin_display_info *out)
{
    out->width = stacked ? 1920 : 960;
    out->height = stacked ? 540 : 1080;
    return 0;
}
static const struct pin_abi api = { .display_info = display };
const struct pin_abi *__pin_abi = &api;
int pgl_render_size(int w, int h)
{
    calls++;
    width = w;
    height = h;
    return 0;
}

#include "quakedef.h"
viddef_t vid;
void GL_BeginRendering(int *, int *, int *, int *);
int main(void)
{
    int x, y, w, h;
    GL_BeginRendering(&x, &y, &w, &h);
    assert(calls == 0);
    for (int player = 1; player <= 2; player++) {
        duo_player = player;
        for (int i = 0; i < 4; i++) {
            stacked = i & 1;
            int before = calls;
            GL_BeginRendering(&x, &y, &w, &h);
            assert(calls == before + 1);
            assert(width == (stacked ? 1280 : 640));
            assert(height == (stacked ? 360 : 720));
            assert(vid.width * height == vid.height * width);
            assert(vid.height >= 200 && vid.width >= 320 && vid.recalc_refdef);
            vid.recalc_refdef = 0;
            GL_BeginRendering(&x, &y, &w, &h);
            assert(calls == before + 1 && !vid.recalc_refdef);
        }
    }
    puts("Duo layout OK");
}
