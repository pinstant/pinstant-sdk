/*
 * pin_host.c - runs the Doom engine (src/ + src/i_pin.c) on a PC with a fake
 * libpin, to check rendering without a console. Virtual clock (fast and
 * deterministic), scripted keys, frames written as PPM.
 *
 *   doomhost <game dir> <wad name> <out dir> <script>
 *
 * Script lines: "key <ms> <hid hex> <1|0>", "shot <ms> <name>", "end <ms>".
 * Test harness only. Part of the GPL-2.0 Doom engine port (ports/doom).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#undef fopen
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>
#include "audio_host.h"
#include "i_sound.h"

int pin_main(int argc, char **argv);

static const char *game_dir, *wad_name, *out_dir;
static uint64_t now_us;
static int overlay_paused;
static void advance(uint64_t target) { if (target > now_us) host_audio_advance(target - now_us); now_us = target; }

FILE *host_fopen(const char *path, const char *mode)
{
    char b[1024];
    if (!strncmp(path, "/game/", 6)) {
        if (mode[0] != 'r') return NULL;            /* read-only, like the console */
        snprintf(b, sizeof b, "%s/%s", game_dir, path + 6);
        return fopen(b, mode);
    }
    return fopen(path, mode);                      /* cwd = the save folder */
}

/* ---- script ---- */
struct act { uint64_t t; int kind; int hid, down; char name[64]; };
static struct act acts[512];
static int nacts, next_act;
static uint64_t end_us = 60000000;

static void load_script(const char *p)
{
    FILE *f = fopen(p, "r");
    if (!f) { fprintf(stderr, "no script %s\n", p); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f) && nacts < 512) {
        struct act *a = &acts[nacts];
        unsigned ms, hid; int d; char nm[64];
        if (sscanf(line, "key %u %x %d", &ms, &hid, &d) == 3) { a->t = ms * 1000ull; a->kind = 1; a->hid = (int)hid; a->down = d; nacts++; }
        else if (sscanf(line, "shot %u %63s", &ms, nm) == 2) { a->t = ms * 1000ull; a->kind = 2; strcpy(a->name, nm); nacts++; }
        else if (sscanf(line, "end %u", &ms) == 1) end_us = ms * 1000ull;
        else if (sscanf(line, "event %u %u %d", &ms, &hid, &d) == 3) { a->t = ms * 1000ull; a->kind = 3; a->hid = (int)hid; a->down = d; nacts++; }
    }
    fclose(f);
}

/* ---- display ---- */
static void *bos[8];
static uint64_t bo_size[8];
static int nbos, want_shot;
static char shot_name[64];
static unsigned frames;

static int h_bo_create(uint64_t size, uint32_t flags, struct pin_bo *out)
{
    if (nbos == 8) return PIN_E_NOMEM;
    bos[nbos] = calloc(1, (size_t)size);
    bo_size[nbos] = size;
    memset(out, 0, sizeof *out);
    out->handle = (uint32_t)(nbos + 1);
    out->size = size;
    out->map = bos[nbos];
    out->flags = flags;
    nbos++;
    return 0;
}

static void write_ppm(const char *name, const struct pin_plane *p)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%u %u\n255\n", p->src_w, p->src_h);
    const uint8_t *base = (const uint8_t *)bos[p->bo_handle - 1] + p->bo_offset;
    for (uint32_t y = 0; y < p->src_h; y++) {
        const uint32_t *row = (const uint32_t *)(base + (size_t)y * p->pitch);
        for (uint32_t x = 0; x < p->src_w; x++) {
            uint8_t c[3] = { (uint8_t)(row[x] >> 16), (uint8_t)(row[x] >> 8), (uint8_t)row[x] };
            fwrite(c, 1, 3, f);
        }
    }
    fclose(f);
    printf("host: frame %u at %llu ms -> %s (%ux%u, dst %d,%d %ux%u, filter %u)\n", frames,
           (unsigned long long)(now_us / 1000), path, p->src_w, p->src_h, p->dst_x, p->dst_y,
           p->dst_w, p->dst_h, p->filter);
}

static int h_commit(const struct pin_plane *pl, uint32_t n, uint32_t flags)
{
    (void)flags;
    frames++;
    if (want_shot && n) { write_ppm(shot_name, pl); want_shot = 0; }
    advance((now_us / 16667 + 1) * 16667);          /* wait for the next vblank */
    return 0;
}

static int h_display_info(struct pin_display_info *o)
{
    o->width = 1920; o->height = 1080;
    return 0;
}

static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;
const struct pin_abi *pin_abi(void) { return &abi; }

/* ---- libpin ---- */
void pin_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }
void pin_logl(int l, const char *fmt, ...) { (void)l; va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }
void pin_log_str(int l, const char *s) { (void)l; printf("%s", s); }
void pin_exit(int code) { I_ShutdownSound(); I_ShutdownMusic(); host_audio_finish(); printf("host: pin_exit(%d) after %u frames, %llu ms; audio live=%u peak=%u\n", code, frames, (unsigned long long)(now_us / 1000), host_audio_live(), host_audio_music_peak()); exit(code); }
void pin_panic(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); exit(3); }
uint64_t pin_time_us(void) { return now_us; }
void pin_sleep_us(uint64_t us) { advance(now_us + us); }
void pin_yield(void) { advance(now_us + 100); }
void pin_cache_clean(const void *a, size_t n) { (void)a; (void)n; }
int pin_input_poll(struct pin_event *ev)
{
    if (overlay_paused) {
        int i = next_act;
        while (i < nacts && !(acts[i].kind == 3 && acts[i].hid == PIN_EV_RESUMED)) i++;
        if (i == nacts) pin_panic("host: pause script needs RESUMED");
        advance(acts[i].t);
    }
    if (now_us >= end_us) pin_exit(0);
    while (next_act < nacts && acts[next_act].t <= now_us) {
        struct act *a = &acts[next_act++];
        if (a->kind == 2) { want_shot = 1; strcpy(shot_name, a->name); continue; }
        memset(ev, 0, sizeof *ev);
        if (a->kind == 3) {
            ev->type = (uint16_t)a->hid; ev->value = a->down; ev->time_us = now_us;
            if (ev->type == PIN_EV_PAUSED) overlay_paused = 1;
            if (ev->type == PIN_EV_RESUMED) overlay_paused = 0;
            host_audio_overlay(overlay_paused);
            return 1;
        }
        ev->type = a->down ? PIN_EV_KEY_DOWN : PIN_EV_KEY_UP;
        ev->code = (uint16_t)a->hid;
        ev->time_us = now_us;
        return 1;
    }
    return 0;
}
void pin_input_update(void) {}
int pin_key_pressed(int hid) { (void)hid; return 1; }
int pin_quit_requested(void) { return 0; }
int pin_key_to_ascii(int hid, int shift)
{
    if (hid >= 0x04 && hid <= 0x1D) return (shift ? 'A' : 'a') + hid - 0x04;
    if (hid >= 0x1E && hid <= 0x26) return '1' + hid - 0x1E;
    if (hid == 0x27) return '0';
    if (hid == 0x2C) return ' ';
    if (hid == 0x28) return '\r';
    return 0;
}
void *pin_game_load(const char *path, size_t *len) { (void)path; (void)len; return NULL; }
const struct pin_engine_launch *pin_engine_launch(void) { return (const struct pin_engine_launch *)&abi; }
const char *pin_engine_content(int i) { return i == 0 ? wad_name : NULL; }
int pin_fb_init(struct pin_fb *fb, int w, int h) { (void)fb; (void)w; (void)h; return -1; }
void pin_fb_present(struct pin_fb *fb) { (void)fb; }
void pin_fb_clear(struct pin_fb *fb, uint32_t c) { (void)fb; (void)c; }
int pin_fb_text(struct pin_fb *fb, int x, int y, int s, uint32_t c, const char *t) { (void)fb; (void)y; (void)s; (void)c; (void)t; return x; }
void pin_screen_size(int *w, int *h) { *w = 1920; *h = 1080; }

int main(int argc, char **argv)
{
    if (argc < 5) { fprintf(stderr, "usage: doomhost <game dir> <wad> <out dir> <script>\n"); return 2; }
    game_dir = argv[1]; wad_name = argv[2]; out_dir = argv[3];
    load_script(argv[4]);
    abi.size = sizeof abi; abi.abi_major = 1; abi.abi_minor = 14; host_audio_attach(&abi);
    char audio_path[1024]; snprintf(audio_path, sizeof audio_path, "%s/game-audio.wav", out_dir); host_audio_output(audio_path);
    abi.gpu_bo_create = h_bo_create;
    abi.display_commit = h_commit;
    abi.display_info = h_display_info;
    static char *args[] = { "org.pinstant.engine.doom", "-nogui", NULL };
    return pin_main(2, args);
}
