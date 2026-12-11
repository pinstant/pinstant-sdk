// planes - Pinstant SDK sample: two app display planes in one display_commit.
//   Plane 0: a 640x360 XRGB "video" (new picture every 2nd vblank = 30 fps)
//            scaled by the display to the whole screen.
//   Plane 1: a native-resolution ARGB controls layer (transparent except a
//            bar at the bottom), redrawn every vblank (60 Hz).
// Logs the CPU time per frame, missed vblanks and the buffer memory every
// 5 s, and checks at start that bad plane sets are refused.
//   Up/Down: move the controls bar.  Esc: exit.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <string.h>

#define VW 640
#define VH 360
#define BAR_H 120

static const struct pin_abi *A;
static struct pin_bo vbo[2], cbo[2];
static int sw = 1920, sh = 1080;

static struct pin_plane video_plane(const struct pin_bo *b)
{
    struct pin_plane p;
    memset(&p, 0, sizeof p);
    p.bo_handle = b->handle; p.format = PIN_FMT_XRGB8888; p.pitch = VW * 4;
    p.src_w = VW; p.src_h = VH; p.dst_w = (uint32_t)sw; p.dst_h = (uint32_t)sh;
    p.alpha = 255; p.filter = PIN_FILTER_SMOOTH;
    return p;
}
static struct pin_plane controls_plane(const struct pin_bo *b)
{
    struct pin_plane p;
    memset(&p, 0, sizeof p);
    p.bo_handle = b->handle; p.format = PIN_FMT_ARGB8888; p.pitch = (uint32_t)sw * 4;
    p.src_w = (uint32_t)sw; p.src_h = (uint32_t)sh; p.dst_w = (uint32_t)sw; p.dst_h = (uint32_t)sh;
    p.alpha = 255;
    return p;
}

static void draw_video(uint32_t *px, int n)
{
    int bx = (n * 6) % (VW - 64), by = VH / 2 - 32 + (n % 60) - 30;
    for (int y = 0; y < VH; y++) {
        uint32_t *row = px + y * VW;
        for (int x = 0; x < VW; x++) {
            uint32_t r = (uint32_t)((x + n * 2) & 255), g = (uint32_t)((y + n) & 255), b = 96;
            row[x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    for (int y = by; y < by + 64; y++)
        for (int x = bx; x < bx + 64; x++) px[y * VW + x] = 0xFFFFFFFFu;
}

// The bar: translucent black, a progress track, a playhead moving every
// frame, a 1-pixel white line under it (shows the native resolution).
static void draw_controls(uint32_t *px, int bar_y, int frame)
{
    for (int y = bar_y; y < bar_y + BAR_H; y++) {
        uint32_t *row = px + (size_t)y * sw;
        for (int x = 0; x < sw; x++) row[x] = 0xA0000000u;
    }
    int ty = bar_y + 50, tx0 = 80, tx1 = sw - 80;
    int head = tx0 + (frame * 3) % (tx1 - tx0);
    for (int y = ty; y < ty + 8; y++)
        for (int x = tx0; x < tx1; x++) px[(size_t)y * sw + x] = x < head ? 0xFFE02020u : 0x80FFFFFFu;
    for (int y = ty - 12; y < ty + 20; y++)
        for (int x = head - 16; x < head + 16; x++) px[(size_t)y * sw + x] = 0xFFFFFFFFu;
    for (int x = tx0; x < tx1; x += 2) px[(size_t)(bar_y + 90) * sw + x] = 0xFFFFFFFFu;
}

static int bad(const char *what, struct pin_plane *p, uint32_t n)
{
    int r = A->display_commit(p, n, PIN_COMMIT_WAIT);
    if (r >= 0) pin_log("planes: NOT refused: %s", what);
    return r < 0;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    A = pin_abi();
    struct pin_display_info di;
    memset(&di, 0, sizeof di);
    di.size = sizeof di;
    A->display_info(&di);
    sw = (int)di.width; sh = (int)di.height;
    pin_log("planes: screen %dx%d, max_planes %u", sw, sh, di.max_planes);
    if (di.max_planes < 2) { pin_log("planes: this kernel shows 1 plane"); return 1; }
    uint64_t mem = 0;
    for (int i = 0; i < 2; i++) {
        if (A->gpu_bo_create((uint64_t)VW * VH * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &vbo[i]) < 0 ||
            A->gpu_bo_create((uint64_t)sw * sh * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &cbo[i]) < 0)
            pin_panic("planes: no buffers");
        memset(cbo[i].map, 0, (size_t)cbo[i].size);               // transparent
        pin_cache_clean(cbo[i].map, (size_t)cbo[i].size);
        mem += vbo[i].size + cbo[i].size;
    }
    int bar_y = sh - BAR_H - 40, old_bar[2] = { -1, -1 };

    // bad sets first: each must be refused and leave the screen alone
    draw_video((uint32_t *)vbo[0].map, 0);
    pin_cache_clean(vbo[0].map, (size_t)vbo[0].size);
    struct pin_plane p[5];
    p[0] = video_plane(&vbo[0]); p[1] = controls_plane(&cbo[0]);
    int ok = A->display_commit(p, 2, PIN_COMMIT_WAIT) == 0, refused = 0, tried = 0;
    p[1].bo_handle = 0x7777; tried++; refused += bad("unknown BO", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].bo_offset = 4096; tried++; refused += bad("past the BO's end", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].pitch = (uint32_t)sw * 4 - 4; tried++; refused += bad("pitch < width", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].bo_offset = 2; tried++; refused += bad("odd offset", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].src_w = 5000; tried++; refused += bad("4096+ wide", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].dst_w = (uint32_t)sw / 2; tried++; refused += bad("shrink below 2/3", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].dst_h = 0; tried++; refused += bad("dst_w without dst_h", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].alpha = 300; tried++; refused += bad("alpha 300", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].format = 99; tried++; refused += bad("format 99", p, 2); p[1] = controls_plane(&cbo[0]);
    p[1].format = PIN_FMT_NV12_SAND128; tried++; refused += bad("NV12 above RGB", p, 2); p[1] = controls_plane(&cbo[0]);
    p[2] = p[3] = p[4] = p[1]; tried++; refused += bad("5 planes", p, 5);
    tried++; refused += bad("null array", 0, 2);
    pin_log("planes: first commit %s; bad sets refused %d of %d", ok ? "ok" : "FAILED", refused, tried);

    int frame = 0, vframes = 0, vcur = 0, ccur = 0, missed = 0, win = 0;
    uint64_t cpu_sum = 0, cpu_max = 0, commit_sum = 0, last = pin_time_us(), t_log = last;
    while (!pin_quit_requested()) {
        uint64_t t0 = pin_time_us();
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_down(PIN_KEY_UP) && bar_y > 8) bar_y -= 8;
        if (pin_key_down(PIN_KEY_DOWN) && bar_y < sh - BAR_H - 8) bar_y += 8;
        if (!(frame & 1)) {                                        // 30 fps video
            vcur ^= 1;
            draw_video((uint32_t *)vbo[vcur].map, vframes++);
            pin_cache_clean(vbo[vcur].map, (size_t)VW * VH * 4);
        }
        ccur ^= 1;                                                 // 60 Hz controls
        uint32_t *c = (uint32_t *)cbo[ccur].map;
        if (old_bar[ccur] >= 0 && old_bar[ccur] != bar_y) {        // clear where this buffer's bar was
            memset(c + (size_t)old_bar[ccur] * sw, 0, (size_t)sw * BAR_H * 4);
            pin_cache_clean(c + (size_t)old_bar[ccur] * sw, (size_t)sw * BAR_H * 4);
        }
        draw_controls(c, bar_y, frame);
        pin_cache_clean(c + (size_t)bar_y * sw, (size_t)sw * BAR_H * 4);
        old_bar[ccur] = bar_y;
        p[0] = video_plane(&vbo[vcur]); p[1] = controls_plane(&cbo[ccur]);
        uint64_t t1 = pin_time_us();
        int r = A->display_commit(p, 2, PIN_COMMIT_WAIT);
        uint64_t t2 = pin_time_us();
        if (r < 0) pin_log("planes: commit failed %d", r);
        uint64_t gap = t2 - last;
        if (gap > 25000) missed += (int)((gap + 8333) / 16667) - 1;
        last = t2;
        cpu_sum += t1 - t0; commit_sum += t2 - t1;
        if (t1 - t0 > cpu_max) cpu_max = t1 - t0;
        frame++; win++;
        if (t2 - t_log >= 5000000) {
            pin_log("planes: %d frames (%d video) in %.1f s, missed vblanks %d, CPU/frame avg %llu us max %llu us, "
                    "commit avg %llu us, buffers %llu KB", win, vframes, (double)(t2 - t_log) / 1e6, missed,
                    (unsigned long long)(cpu_sum / (uint64_t)win), (unsigned long long)cpu_max,
                    (unsigned long long)(commit_sum / (uint64_t)win), (unsigned long long)(mem / 1024));
            t_log = t2; win = 0; cpu_sum = cpu_max = commit_sum = 0; missed = 0;
        }
    }
    for (int i = 0; i < 2; i++) { A->gpu_bo_free(vbo[i].handle); A->gpu_bo_free(cbo[i].handle); }
    return 0;
}
