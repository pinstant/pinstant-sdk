// host.c - PC harness for modal apps and microapps (MIT): a fake kernel
// table with just what pinui apps use. Events come from a script, frames are
// composited the way the console does (window centred over a dimmed fake
// dashboard, or over a fake mini-dash for microapps) and written as PPM.
//
//   app.exe <out dir> "<script>" [micro]
// Script tokens, one per frame: t:<text> (typed), k:<hid hex> (one key),
// pad:<a|b|x|y|up|down|left|right|start|lb|rb>, idle:<frames>, shot:<name>,
// ms:<advance the clock>. After the last token the app gets QUIT_REQUEST.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pinstant/pin.h>
#include <pinstant/pin_save.h>
#include <pinstant/pinui.h>

static struct pin_abi A;
const struct pin_abi *__pin_abi = &A;
static const char *out_dir = ".", *script = "";
static int micro;
const struct pin_boot *pin_boot_info(void)
{
    static struct pin_boot boot;
    boot.size = sizeof boot;
    boot.launch_reason = micro ? PIN_LAUNCH_MICRO : PIN_LAUNCH_MODAL;
    return &boot;
}
static uint64_t now_us = 1000000;
static struct pin_event q[64];
static int qh, qt;
static char tok[128];
static const char *sp;
static int idle_left, done_script, quit_sent;
static uint32_t *shown; static int sw_, sh_, sstride, have_frame;
static int frames, presents;

static void push(int type, int code, int value, int mods)
{
    struct pin_event *e = &q[qt];
    memset(e, 0, sizeof *e);
    e->type = (uint16_t)type; e->code = (uint16_t)code; e->value = value; e->mods = (uint16_t)mods;
    e->time_us = now_us;
    qt = (qt + 1) % 64;
}

static int hid_of(int ch, int *shift)
{
    *shift = 0;
    if (ch >= 'a' && ch <= 'z') return 0x04 + ch - 'a';
    if (ch >= 'A' && ch <= 'Z') { *shift = 1; return 0x04 + ch - 'A'; }
    if (ch >= '1' && ch <= '9') return 0x1E + ch - '1';
    if (ch == '0') return 0x27;
    switch (ch) {
    case ' ': return 0x2C;
    case '-': return 0x2D;
    case '=': return 0x2E;
    case '.': return 0x37;
    case '/': return 0x38;
    case ',': return 0x36;
    case '+': *shift = 1; return 0x2E;
    case '*': *shift = 1; return 0x25;
    case '%': *shift = 1; return 0x22;
    case ':': *shift = 1; return 0x33;
    default: return 0;
    }
}

static void write_shot(const char *name);

static void step_script(void)           // one token per frame
{
    if (idle_left > 0) { idle_left--; return; }
    while (*sp == ' ') sp++;
    if (!*sp) {
        if (!quit_sent) { push(PIN_EV_QUIT_REQUEST, 0, 500, 0); quit_sent = 1; }
        done_script = 1;
        return;
    }
    int n = 0;
    while (*sp && *sp != ' ' && n < (int)sizeof tok - 1) tok[n++] = *sp++;
    tok[n] = 0;
    if (!strncmp(tok, "t:", 2)) {
        for (const char *c = tok + 2; *c; c++) {
            int sh, h = hid_of(*c, &sh);
            if (h) { push(PIN_EV_KEY_DOWN, h, 0, sh ? PIN_MOD_SHIFT : 0); push(PIN_EV_KEY_UP, h, 0, 0); }
        }
    } else if (!strncmp(tok, "k:", 2)) {
        int h = (int)strtol(tok + 2, 0, 16);
        push(PIN_EV_KEY_DOWN, h, 0, 0); push(PIN_EV_KEY_UP, h, 0, 0);
    } else if (!strncmp(tok, "pad:", 4)) {
        static const char *nm[] = { "a", "b", "x", "y", "lb", "rb", "back", "start", "ls", "rs", "up", "down", "left", "right" };
        for (int i = 0; i < 14; i++)
            if (!strcmp(tok + 4, nm[i])) { push(PIN_EV_PAD_BUTTON, i, 1, 0); push(PIN_EV_PAD_BUTTON, i, 0, 0); }
    } else if (!strncmp(tok, "idle:", 5)) {
        idle_left = atoi(tok + 5);
    } else if (!strncmp(tok, "ms:", 3)) {
        now_us += (uint64_t)atoll(tok + 3) * 1000;
    } else if (!strncmp(tok, "shot:", 5)) {
        write_shot(tok + 5);
    }
}

static void frame_tick(void)
{
    now_us += 16667;
    frames++;
    step_script();
    if (frames > 20000) { fprintf(stderr, "host: app never quit\n"); exit(2); }
}

// ---- fake kernel ----
static int h_event_poll(struct pin_event *out, uint32_t max)
{
    // (the console polls input here too; time moves on at present/vsync only)
    uint32_t n = 0;
    while (n < max && qh != qt) { out[n++] = q[qh]; qh = (qh + 1) % 64; }
    return (int)n;
}
static uint64_t h_time_us(void) { return now_us; }
struct hbo { void *map; uint64_t size; };
static struct hbo bos[16];
static int h_bo_create(uint64_t size, uint32_t flags, struct pin_bo *o)
{
    (void)flags;
    for (int i = 0; i < 16; i++)
        if (!bos[i].map) {
            bos[i].map = calloc(1, (size_t)size); bos[i].size = size;
            memset(o, 0, sizeof *o);
            o->handle = (uint32_t)i + 1; o->map = bos[i].map; o->size = size;
            return 0;
        }
    return PIN_E_NOMEM;
}
static int h_bo_free(uint32_t h) { if (h && h <= 16) { free(bos[h - 1].map); bos[h - 1].map = 0; } return 0; }
static int h_commit(const struct pin_plane *p, uint32_t count, uint32_t flags)
{
    (void)flags;
    if (count && p->bo_handle) {
        shown = (uint32_t *)((char *)bos[p->bo_handle - 1].map + p->bo_offset);
        sw_ = (int)p->src_w; sh_ = (int)p->src_h; sstride = (int)p->pitch / 4;
        have_frame = 1;
    }
    presents++;
    frame_tick();
    return 0;
}
static int h_vsync(uint64_t *c) { if (c) *c = (uint64_t)frames; frame_tick(); return 0; }
static void h_log(int level, const char *m, size_t n) { (void)level; fprintf(stderr, "app: %.*s\n", (int)n, m); }

// ---- the console's composite: 1920x1080 ----
static void write_shot(const char *name)
{
    const int W = 1920, H = 1080;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    int wx = (W - sw_) / 2 & ~1, wy = (H - sh_) / 2;
    unsigned char *row = malloc((size_t)W * 3);
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            // fake dashboard: dark gradient with a row of cards
            int r = 13 + y / 60, g = 11 + y / 90, b = 16 + y / 40;
            int card = y > 380 && y < 700 && ((x - 96) % 420) < 380 && x > 96;
            if (card) { r = 57 + (x / 7) % 40; g = 51; b = 63 + (y / 5) % 30; }
            if (y > 140 && y < 200 && x > 96 && x < 700) { r = 200; g = 190; b = 210; }
            if (micro) {                                    // mini-dash panel on the right, no scrim
                if (x > 1400) { r = 37; g = 33; b = 43; }
            } else { r = r * 40 / 100; g = g * 40 / 100; b = b * 40 / 100; }   // 60 % scrim
            if (have_frame && x >= wx && x < wx + sw_ && y >= wy && y < wy + sh_) {
                uint32_t p = shown[(size_t)(y - wy) * sstride + (x - wx)];
                int a = (int)(p >> 24);
                r = (((p >> 16) & 255) * a + r * (255 - a)) / 255;
                g = (((p >> 8) & 255) * a + g * (255 - a)) / 255;
                b = ((p & 255) * a + b * (255 - a)) / 255;
            }
            row[x * 3] = (unsigned char)r; row[x * 3 + 1] = (unsigned char)g; row[x * 3 + 2] = (unsigned char)b;
        }
        fwrite(row, 1, (size_t)W * 3, f);
    }
    free(row);
    fclose(f);
    fprintf(stderr, "host: %s\n", path);
}

// ---- libpin bits the apps use ----
void pin_cache_clean(const void *a, size_t n) { (void)a; (void)n; }
uint64_t pin_time_us(void) { return now_us; }
void pin_panic(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); exit(1); }
void pin_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vfprintf(stderr, fmt, ap); va_end(ap); fputc('\n', stderr); }
int pin_save_write(const char *path, const void *data, size_t len)
{
    char p[512]; snprintf(p, sizeof p, "%s/save_%s", out_dir, path);
    FILE *f = fopen(p, "wb"); if (!f) return -1;
    fwrite(data, 1, len, f); fclose(f); return 0;
}
int64_t pin_save_read(const char *path, void *buf, size_t cap)
{
    char p[512]; snprintf(p, sizeof p, "%s/save_%s", out_dir, path);
    FILE *f = fopen(p, "rb"); if (!f) return PIN_E_NOENT;
    size_t n = fread(buf, 1, cap, f); fclose(f); return (int64_t)n;
}
// the console's theme: HOST_THEME=light, HOST_ACCENT=rrggbb
int pui_theme_system(struct pui_theme *t)
{
    const char *m = getenv("HOST_THEME"), *a = getenv("HOST_ACCENT");
    pui_theme_default(t, m && !strcmp(m, "light") ? PUI_THEME_LIGHT : PUI_THEME_DARK,
                      a ? (uint32_t)strtoul(a, 0, 16) : PUI_ACCENT_DEFAULT);
    return 0;
}
int pin_utc(int64_t *t) { *t = 1765000000LL * 1000000 + (int64_t)now_us; return 0; }

int main(int argc, char **argv)
{
    if (argc > 1) out_dir = argv[1];
    if (argc > 2) script = argv[2];
    micro = argc > 3 && !strcmp(argv[3], "micro");
    sp = script;
    A.abi_major = 1; A.size = sizeof A;
    A.event_poll = h_event_poll; A.time_us = h_time_us;
    A.gpu_bo_create = h_bo_create; A.gpu_bo_free = h_bo_free;
    A.display_commit = h_commit; A.display_wait_vsync = h_vsync;
    A.sys_log = h_log;
    char *av[] = { "app", 0 };
    int r = pin_main(1, av);
    fprintf(stderr, "host: exit %d after %d frames, %d presents\n", r, frames, presents);
    return r;
}
