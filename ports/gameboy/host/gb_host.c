/*
 * gb_host.c - runs the Game Boy engine (src/) on a PC with a fake libpin,
 * to check the picture, sound and save states without a console. Virtual
 * clock (60 Hz vblanks), scripted keys, frames written as PPM, sound as WAV.
 *
 *   gbhost <rom> <out dir> <script>
 *
 * Script lines (ms = time since start):
 *   key <ms> <hid hex> <1|0>     press / release a key (HID usage)
 *   shot <ms> <name>             write the next presented screen (out/<name>.ppm)
 *   raw <ms> <name>              write the next 160x144 LCD frame (out/<name>.ppm)
 *   save <ms> <slot> / load <ms> <slot>   save states through the overlay path
 *   end <ms>
 *
 * Test harness only. Part of the Game Boy engine (ports/gameboy), Expat licence.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>
#include <stdint.h>
const uint32_t *gbe_pixels(void);

#ifdef _WIN32   /* the core's vasprintf (SameBoy's Windows/ folder has its own) */
int vasprintf(char **out, const char *fmt, va_list ap)
{
    va_list ap2; va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2); va_end(ap2);
    *out = malloc((size_t)n + 1);
    return *out ? vsnprintf(*out, (size_t)n + 1, fmt, ap) : -1;
}
#endif

int pin_main(int argc, char **argv);

static const char *rom_path, *out_dir;
static uint64_t now_us;

/* ---- script ---- */
struct act { uint64_t t; int kind; int a, b; char name[64]; };
static struct act acts[1024];
static int nacts, next_act;
static uint64_t end_us = 10000000;

static void load_script(const char *p)
{
    FILE *f = fopen(p, "r");
    if (!f) { fprintf(stderr, "no script %s\n", p); exit(2); }
    char line[256];
    while (fgets(line, sizeof line, f) && nacts < 1024) {
        struct act *a = &acts[nacts];
        unsigned ms, hid; int d; char nm[64];
        if (sscanf(line, "key %u %x %d", &ms, &hid, &d) == 3) { a->t = ms * 1000ull; a->kind = 1; a->a = (int)hid; a->b = d; nacts++; }
        else if (sscanf(line, "shot %u %63s", &ms, nm) == 2) { a->t = ms * 1000ull; a->kind = 2; strcpy(a->name, nm); nacts++; }
        else if (sscanf(line, "raw %u %63s", &ms, nm) == 2) { a->t = ms * 1000ull; a->kind = 3; strcpy(a->name, nm); nacts++; }
        else if (sscanf(line, "save %u %d", &ms, &d) == 2) { a->t = ms * 1000ull; a->kind = 4; a->a = d; nacts++; }
        else if (sscanf(line, "load %u %d", &ms, &d) == 2) { a->t = ms * 1000ull; a->kind = 5; a->a = d; nacts++; }
        else if (sscanf(line, "end %u", &ms) == 1) end_us = ms * 1000ull;
    }
    fclose(f);
}

/* ---- display ---- */
static void *bos[8];
static int nbos, want_shot, want_raw;
static char shot_name[64], raw_name[64];
static unsigned frames;

static int h_bo_create(uint64_t size, uint32_t flags, struct pin_bo *out)
{
    if (nbos == 8) return PIN_E_NOMEM;
    bos[nbos] = calloc(1, (size_t)size);
    memset(out, 0, sizeof *out);
    out->handle = (uint32_t)(nbos + 1);
    out->size = size;
    out->map = bos[nbos];
    out->flags = flags;
    nbos++;
    return 0;
}

static FILE *open_out(const char *name)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (f) printf("host: frame %u at %llu ms -> %s\n", frames, (unsigned long long)(now_us / 1000), path);
    return f;
}

static void write_ppm(const char *name, const struct pin_plane *p)
{
    FILE *f = open_out(name);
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
}

static void write_raw(const char *name)
{
    const uint32_t *px = gbe_pixels();
    FILE *f = open_out(name);
    if (!f) return;
    fprintf(f, "P6\n160 144\n255\n");
    for (int i = 0; i < 160 * 144; i++) { uint8_t c[3] = { (uint8_t)(px[i] >> 16), (uint8_t)(px[i] >> 8), (uint8_t)px[i] }; fwrite(c, 1, 3, f); }
    fclose(f);
}

static int h_commit(const struct pin_plane *pl, uint32_t n, uint32_t flags)
{
    (void)flags;
    frames++;
    if (want_shot && n) { write_ppm(shot_name, pl); want_shot = 0; }
    if (want_raw) { write_raw(raw_name); want_raw = 0; }
    now_us = (now_us / 16667 + 1) * 16667;
    return 0;
}

static int h_display_info(struct pin_display_info *o) { o->width = 1920; o->height = 1080; return 0; }

/* ---- audio: written to out/audio.wav ---- */
static FILE *wav;
static uint32_t wav_frames;
static int h_audio_open(struct pin_audio_config *c)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/audio.wav", out_dir);
    wav = fopen(path, "wb");
    if (!wav) return PIN_E_NOSYS;
    c->rate = 48000; c->channels = 2;
    fwrite("RIFF\0\0\0\0WAVEfmt \x10\0\0\0\x01\0\x02\0\x80\xbb\0\0\0\xee\x02\0\x04\0\x10\0data\0\0\0\0", 1, 44, wav);
    return 0;
}
static int h_audio_write(const void *f, uint32_t n) { fwrite(f, 4, n, wav); wav_frames += n; return (int)n; }
static int h_audio_queued(void) { return 2400; }
static void wav_close(void)
{
    if (!wav) return;
    uint32_t d = wav_frames * 4, r = d + 36;
    fseek(wav, 4, SEEK_SET); fwrite(&r, 4, 1, wav);
    fseek(wav, 40, SEEK_SET); fwrite(&d, 4, 1, wav);
    fclose(wav); wav = NULL;
}
static int h_audio_close(void) { wav_close(); return 0; }

/* rc11 stream sink: retain the host's WAV capture through the real SDK wrapper. */
static pin_voice_t h_stream_create(const struct pin_stream_cfg *cfg)
{
    struct pin_audio_config c = { cfg->fmt.rate, cfg->fmt.channels, cfg->fmt.format, cfg->ring_bytes / 4 };
    return h_audio_open(&c) == 0 ? 1 : PIN_E_NOSYS;
}
static int64_t h_stream_write(pin_voice_t v, const void *pcm, uint32_t bytes)
{ (void)v; return (int64_t)h_audio_write(pcm, bytes / 4) * 4; }
static int64_t h_stream_queued(pin_voice_t v) { (void)v; return h_audio_queued() * 4; }
static int h_voice_destroy(pin_voice_t v) { (void)v; return h_audio_close(); }

static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;

/* ---- libpin ---- */
static uint8_t keys[256], prev_keys[256];
static int pending_slot_save = -1, pending_slot_load = -1;
void (*pin_input_event_hook)(const struct pin_event *ev);

void pin_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }
void pin_exit(int code)
{
    wav_close();
    printf("host: exit(%d) after %u frames, %llu ms, audio %u frames\n", code, frames, (unsigned long long)(now_us / 1000), wav_frames);
    exit(code);
}
void pin_panic(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); exit(3); }
uint64_t pin_time_us(void) { return now_us; }
void pin_cache_clean(const void *a, size_t n) { (void)a; (void)n; }
void pin_screen_size(int *w, int *h) { *w = 1920; *h = 1080; }
void pin_input_update(void)
{
    memcpy(prev_keys, keys, sizeof keys);
    if (now_us >= end_us) pin_exit(0);
    while (next_act < nacts && acts[next_act].t <= now_us) {
        struct act *a = &acts[next_act++];
        if (a->kind == 1) keys[a->a & 255] = (uint8_t)a->b;
        else if (a->kind == 2) { want_shot = 1; strcpy(shot_name, a->name); }
        else if (a->kind == 3) { want_raw = 1; strcpy(raw_name, a->name); }
        else if (a->kind == 4) pending_slot_save = a->a;
        else if (a->kind == 5) pending_slot_load = a->a;
    }
}
int pin_key_down(int hid) { return keys[hid & 255]; }
int pin_key_pressed(int hid) { return keys[hid & 255] && !prev_keys[hid & 255]; }
int pin_quit_requested(void) { return 0; }
int pin_paused(void) { return 0; }

static int read_file(const char *p, void **data, size_t *len)
{
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    *data = malloc((size_t)n + 1);
    *len = fread(*data, 1, (size_t)n, f);
    fclose(f);
    return 0;
}
void *pin_game_load(const char *path, size_t *len) { void *d; return read_file(path, &d, len) ? NULL : d; }
static char save_path_buf[1024];
static const char *save_path(const char *n) { snprintf(save_path_buf, sizeof save_path_buf, "%s/save_%s", out_dir, n); return save_path_buf; }
int64_t pin_save_read(const char *path, void *buf, size_t cap)
{
    FILE *f = fopen(save_path(path), "rb");
    if (!f) return PIN_E_NOENT;
    size_t n = fread(buf, 1, cap, f); fclose(f); return (int64_t)n;
}
int pin_save_write(const char *path, const void *d, size_t n)
{
    FILE *f = fopen(save_path(path), "wb");
    if (!f) return PIN_E_IO;
    fwrite(d, 1, n, f); fclose(f); return 0;
}
const struct pin_engine_launch *pin_engine_launch(void) { return (const struct pin_engine_launch *)&abi; }
int pin_engine_content_count(void) { return 1; }
const char *pin_engine_content(int i) { return i == 0 ? rom_path : NULL; }
int pin_engine_manifest_str(const char *k, char *o, size_t cap) { (void)k; snprintf(o, cap, "Host test"); return 9; }
int pin_overlay_set(const char *t, const struct pin_overlay_item *it, uint32_t n) { (void)t; (void)it; (void)n; return 0; }
int pin_overlay_update(const struct pin_overlay_item *it) { (void)it; return 0; }
int pin_overlay_next(struct pin_event *ev)
{
    if (pending_slot_save >= 0 || pending_slot_load >= 0) {
        memset(ev, 0, sizeof *ev);
        ev->type = PIN_EV_OVERLAY_ACTIVATE; ev->code = 1;
        if (pending_slot_save >= 0) { ev->value = pending_slot_save; ev->value2 = PIN_OVSLOT_SAVE; pending_slot_save = -1; }
        else { ev->value = pending_slot_load; ev->value2 = PIN_OVSLOT_LOAD; pending_slot_load = -1; }
        return 1;
    }
    return 0;
}
static char state_name[64];
static const char *state_file(int slot) { snprintf(state_name, sizeof state_name, "state%d", slot); return state_name; }
int pin_state_write(int slot, const void *d, size_t n, const void *th, uint32_t tw, uint32_t thh)
{
    printf("host: state %d: %u bytes, thumb %ux%u\n", slot, (unsigned)n, tw, thh);
    if (th) {
        char nm[64]; snprintf(nm, sizeof nm, "thumb%d", slot);
        FILE *f = open_out(nm);
        if (f) {
            fprintf(f, "P6\n%u %u\n255\n", tw, thh);
            const uint32_t *p = th;
            for (uint32_t i = 0; i < tw * thh; i++) { uint8_t c[3] = { (uint8_t)(p[i] >> 16), (uint8_t)(p[i] >> 8), (uint8_t)p[i] }; fwrite(c, 1, 3, f); }
            fclose(f);
        }
    }
    return pin_save_write(state_file(slot), d, n);
}
void *pin_state_load(int slot, size_t *len)
{
    void *d;
    return read_file(save_path(state_file(slot)), &d, len) ? NULL : d;
}
int pin_state_exists(int slot) { FILE *f = fopen(save_path(state_file(slot)), "rb"); if (f) fclose(f); return f != NULL; }
int pin_state_delete(int slot) { return remove(save_path(state_file(slot))); }
int pin_state_show_thumb(uint32_t id, int slot) { (void)id; (void)slot; return 0; }
int pin_fb_init(struct pin_fb *fb, int w, int h) { (void)fb; (void)w; (void)h; return -1; }
void pin_fb_free(struct pin_fb *fb) { (void)fb; }
void pin_fb_present(struct pin_fb *fb) { (void)fb; }
void pin_fb_clear(struct pin_fb *fb, uint32_t c) { (void)fb; (void)c; }
int pin_fb_text(struct pin_fb *fb, int x, int y, int s, uint32_t c, const char *t) { (void)fb; (void)y; (void)s; (void)c; (void)t; return x; }

static int h_slot_image(uint32_t id, uint32_t slot, const void *p, uint32_t w, uint32_t h, uint32_t s)
{ (void)id; (void)slot; (void)p; (void)w; (void)h; (void)s; return 0; }

int main(int argc, char **argv)
{
    if (argc < 4) { fprintf(stderr, "usage: gbhost <rom> <out dir> <script>\n"); return 2; }
    rom_path = argv[1]; out_dir = argv[2];
    load_script(argv[3]);
    abi.size = sizeof abi;
    abi.audio_stream_create = h_stream_create;
    abi.audio_stream_write = h_stream_write;
    abi.audio_stream_queued = h_stream_queued;
    abi.audio_voice_destroy = h_voice_destroy;
    abi.gpu_bo_create = h_bo_create;
    abi.display_commit = h_commit;
    abi.display_info = h_display_info;
    abi.audio_open = h_audio_open;
    abi.audio_write = h_audio_write;
    abi.audio_queued = h_audio_queued;
    abi.audio_close = h_audio_close;
    abi.overlay_slot_image = h_slot_image;
    static char *args[] = { "org.pinstant.engine.gameboy", NULL };
    int r = pin_main(1, args);
    pin_exit(r);
}
