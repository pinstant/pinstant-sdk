// host.c - PC harness for modal apps and microapps (MIT): a fake kernel
// table with just what pinui apps use. Events come from a script, frames are
// composited the way the console does (window centred over a dimmed fake
// dashboard, or over a fake mini-dash for microapps) and written as PPM.
//
//   app.exe <out dir> "<script>" [micro]
// Script tokens, one per frame: t:<text> (typed), k:<hid hex> (one key),
// pad:<a|b|x|y|up|down|left|right|start|lb|rb>, idle:<frames>, shot:<name>,
// ms:<advance the clock>. After the last token the app gets QUIT_REQUEST.
// HOST_OSK=1: a fake OS on-screen keyboard (OSK1): osk:<text> is an edit
// (the whole text), osk!done / osk!cancel / osk!kbd end it; stderr gets
// "osk: open <kind> <title>" / "osk: close".
#define PIN_ALLOW_DIRECT_INPUT 1   /* the host implements event_poll for the app it hosts */
#include <stdio.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <pinstant/pin.h>
#include <pinstant/pin_save.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_input.h>
#include <pinstant/pin_osk.h>

static struct pin_abi A;
const struct pin_abi *__pin_abi = &A;
static const char *out_dir = ".", *script = "";
static int micro;
// ---- the fake OS keyboard (HOST_OSK=1)
static int osk_up, osk_has;
static struct pin_osk_event osk_ev;
static char osk_orig[PIN_OSK_TEXT_MAX];
static int f_osk_open(const struct pin_osk_params *p)
{
    osk_up = 1; osk_has = 0;
    snprintf(osk_orig, sizeof osk_orig, "%s", p->text ? p->text : "");
    snprintf(osk_ev.text, sizeof osk_ev.text, "%s", osk_orig);
    fprintf(stderr, "osk: open %u %s\n", (unsigned)p->kind, p->title ? p->title : "");
    return 0;
}
static int f_osk_poll(struct pin_osk_event *e)
{
    if (!osk_up || !osk_has) return 0;
    osk_has = 0;
    *e = osk_ev;
    if (e->type >= PIN_OSK_EV_DONE) osk_up = 0;
    return 1;
}
static int f_osk_close(void) { if (osk_up) fprintf(stderr, "osk: close\n"); osk_up = 0; return 0; }
static int f_osk_set(const char *t, int32_t c) { (void)t; (void)c; return 0; }
static const struct pin_osk_api fake_osk = { PIN_OSK_ABI, 0, sizeof(struct pin_osk_api), 0, f_osk_open, f_osk_poll, f_osk_close, f_osk_set };
static const struct pin_abi *h_get_abi(uint32_t major, uint32_t min_size)
{
    if (major == PIN_OSK_ABI && getenv("HOST_OSK") && min_size <= sizeof fake_osk) return (const struct pin_abi *)(const void *)&fake_osk;
    return 0;
}
static void osk_script(const char *t)       // (the text so far stays in osk_ev.text)
{
    osk_ev.size = sizeof osk_ev;
    if (!strcmp(t, "!done")) osk_ev.type = PIN_OSK_EV_DONE;
    else if (!strcmp(t, "!kbd")) osk_ev.type = PIN_OSK_EV_KEYBOARD;
    else if (!strcmp(t, "!cancel")) { osk_ev.type = PIN_OSK_EV_CANCEL; snprintf(osk_ev.text, sizeof osk_ev.text, "%s", osk_orig); }
    else { osk_ev.type = PIN_OSK_EV_EDIT; snprintf(osk_ev.text, sizeof osk_ev.text, "%s", t); }
    osk_has = 1;
}

const struct pin_boot *pin_boot_info(void)
{
    static struct pin_boot boot;
    boot.size = sizeof boot;
    boot.get_abi = h_get_abi;
    boot.launch_reason = micro ? PIN_LAUNCH_MICRO : PIN_LAUNCH_MODAL;
    // HOST_TAB="tab=<id> w=<w> h=<h>": started in its mini-dash tab (docs/minidash-tabs.md)
    static char *tav[3] = { "app", 0, 0 };
    const char *tab = getenv("HOST_TAB");
    if (tab && tab[0]) { tav[1] = (char *)tab; boot.argc = 2; boot.argv = tav; }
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

// The device used last, for control hints (pin_hints_query's fallback):
// pad presses make it the pad (kind HOST_PAD_KIND, default 3 = Xbox One;
// 4 PS4, 6 Switch, 1 generic), keys the keyboard. HOST_START_PAD=1 starts on the pad.
static int last_pad = -1;
int pin_input_last_device(int *pad_kind)
{
    if (last_pad < 0) last_pad = getenv("HOST_START_PAD") != NULL;
    const char *k = getenv("HOST_PAD_KIND");
    if (pad_kind) *pad_kind = last_pad ? (k ? atoi(k) : 3) : 0;
    return last_pad ? PIN_INPUT_PAD : PIN_INPUT_KEYBOARD;
}
static void push(int type, int code, int value, int mods)
{
    if (type == PIN_EV_PAD_BUTTON && value) last_pad = 1;
    if (type == PIN_EV_KEY_DOWN) last_pad = 0;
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
    } else if (!strncmp(tok, "osk", 3) && (tok[3] == ':' || tok[3] == '!')) {
        osk_script(tok[3] == ':' ? tok + 4 : tok + 3);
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
int pin_input_poll(struct pin_event *ev) { return h_event_poll(ev, 1); }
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
// sys_request_quit: logged ("host: request_quit 0x100" = tab unfocus, 0x200 = open full);
// a plain request and "open full" end the app as the console would
static int h_request_quit(uint32_t flags)
{
    fprintf(stderr, "host: request_quit 0x%x\n", (unsigned)flags);
    if (flags & ((1u << 8) | 1u)) return 0;
    push(PIN_EV_QUIT_REQUEST, 0, 500, 0);
    return 0;
}
static void h_log(int level, const char *m, size_t n) { (void)level; fprintf(stderr, "app: %.*s\n", (int)n, m); }

// ---- the console's composite: 1920x1080 ----
// HOST_GLASS=0: no window glass (an older console, or Settings > Theme >
// Glass off). Otherwise the console's glass under the window (kernel
// docs/modal-glass.md, sysui_glass.c sg_build_window): what is behind at
// 1/8 size, box-blurred by Glass blur (HOST_GLASS_BLUR, 0..30, default 30),
// tinted with the theme's BG and darkened by Glass dim (HOST_GLASS_DIM,
// 50..100, default 75), scaled up, cut to the window's rounded rectangle.
static int host_glass(void) { const char *g = getenv("HOST_GLASS"); return !g || strcmp(g, "0"); }
static int env_int(const char *k, int d) { const char *v = getenv(k); return v ? atoi(v) : d; }
// src: the screen behind without the scrim (the console samples under it), dst: with it
static void glass_under(const uint8_t *src, uint8_t *bg, int W, int H, int wx, int wy, int ww, int wh)
{
    enum { S = 8 };
    int x0 = (wx - 4 * S) / S * S, x1 = wx + ww + 4 * S, y0 = wy / S * S, y1 = wy + wh;
    if (x0 < 0) x0 = 0;
    if (x1 > W) x1 = W;
    x1 = (x1 + S - 1) / S * S; y1 = (y1 + S - 1) / S * S;
    if (y1 > H) y1 = H;
    int lw = (x1 - x0) / S, lh = (y1 - y0) / S;
    int *lo = malloc(sizeof(int) * 3 * lw * lh), *tmp = malloc(sizeof(int) * 3 * (lw > lh ? lw : lh));
    for (int j = 0; j < lh; j++)
        for (int i = 0; i < lw; i++)
            for (int c = 0; c < 3; c++) {
                int s = 0;
                for (int b = 0; b < 4; b++) for (int a = 0; a < 4; a++) {
                    int sx = x0 + i * S + a * 2 + 1, sy = y0 + j * S + b * 2 + 1;
                    if (sx >= W) sx = W - 1;
                    if (sy >= H) sy = H - 1;
                    s += src[((size_t)sy * W + sx) * 3 + c];
                }
                lo[(j * lw + i) * 3 + c] = s / 16;
            }
    float k = env_int("HOST_GLASS_BLUR", 30) / 100.0f, v = 12.0f * k * k;   // sg_blur's passes
    for (int pass = 0; pass < 3 && v > 0.33f; pass++) {
        int r = 3;
        while (r > 1 && r * (r + 1) / 3.0f > v + 0.34f) r--;
        v -= r * (r + 1) / 3.0f;
        for (int dir = 0; dir < 2; dir++) {
            int n = dir ? lh : lw, m = dir ? lw : lh;
            for (int q = 0; q < m; q++)
                for (int c = 0; c < 3; c++) {
                    for (int i = 0; i < n; i++) tmp[i] = lo[((dir ? i * lw + q : q * lw + i)) * 3 + c];
                    for (int i = 0; i < n; i++) {
                        int s = 0;
                        for (int d = -r; d <= r; d++) { int t = i + d < 0 ? 0 : i + d >= n ? n - 1 : i + d; s += tmp[t]; }
                        lo[((dir ? i * lw + q : q * lw + i)) * 3 + c] = s / (2 * r + 1);
                    }
                }
        }
    }
    struct pui_theme th;
    pui_theme_system(&th);
    int light = th.mode == PUI_THEME_LIGHT, dim = env_int("HOST_GLASS_DIM", 75);
    int keep = light ? 108 : 256 - 108 * dim / 75;
    if (keep < 0) keep = 0;
    uint32_t tint = th.color[PUI_C_BG];
    for (int j = 0; j < lh; j++) {
        int lift = light || lh < 2 ? 0 : 9 * (lh - 1 - j) / (lh - 1);
        for (int i = 0; i < lw; i++)
            for (int c = 0; c < 3; c++) {
                int t = (int)(tint >> (16 - 8 * c) & 255);
                int o = ((lo[(j * lw + i) * 3 + c] * keep + t * (256 - keep)) >> 8) + lift;
                lo[(j * lw + i) * 3 + c] = o > 255 ? 255 : o;
            }
    }
    float rr = (float)(th.radius * 3 / 2);
    for (int y = 0; y < wh; y++)
        for (int x = 0; x < ww; x++) {
            float fx = (wx + x - x0 + 0.5f) / S - 0.5f, fy = (wy + y - y0 + 0.5f) / S - 0.5f;
            if (fx < 0) fx = 0;
            if (fy < 0) fy = 0;
            int xa = (int)fx, ya = (int)fy, xb = xa + 1 < lw ? xa + 1 : lw - 1, yb = ya + 1 < lh ? ya + 1 : lh - 1;
            if (xa >= lw) xa = lw - 1;
            if (ya >= lh) ya = lh - 1;
            float ax = fx - xa, ay = fy - ya;
            // rounded rectangle coverage (pinui's sd_rrect, 1 px edge)
            float qx = fabsf(x + 0.5f - ww * 0.5f) - (ww * 0.5f - rr), qy = fabsf(y + 0.5f - wh * 0.5f) - (wh * 0.5f - rr);
            float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0, in = qx > qy ? qx : qy;
            if (in > 0) in = 0;
            float sd = (ox > 0 && oy > 0 ? sqrtf(ox * ox + oy * oy) : ox + oy) + in - rr, cov = 0.5f - sd;
            cov = cov < 0 ? 0 : cov > 1 ? 1 : cov;
            uint8_t *p = &bg[((size_t)(wy + y) * W + wx + x) * 3];
            for (int c = 0; c < 3; c++) {
                float g = (lo[(ya * lw + xa) * 3 + c] * (1 - ax) + lo[(ya * lw + xb) * 3 + c] * ax) * (1 - ay) +
                          (lo[(yb * lw + xa) * 3 + c] * (1 - ax) + lo[(yb * lw + xb) * 3 + c] * ax) * ay;
                p[c] = (uint8_t)(g * cov + p[c] * (1 - cov) + 0.5f);
            }
        }
    free(lo); free(tmp);
}

static void write_shot(const char *name)
{
    const int W = 1920, H = 1080;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", out_dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    int wx = (W - sw_) / 2 & ~1, wy = (H - sh_) / 2;
    int tabbed = getenv("HOST_TAB") != NULL;
    if (tabbed) { wx = 1280 + 20; wy = 296; }       // the mini-dash tab body (kernel sysui_tab_body at 1080p)
    uint8_t *bg = malloc((size_t)W * H * 3), *raw = malloc((size_t)W * H * 3);
    for (int pass = 0; pass < 2; pass++) {          // 0: what is behind; 1: the window over it
        if (pass == 1 && have_frame && host_glass() && !tabbed) glass_under(raw, bg, W, H, wx, wy, sw_, sh_);
    for (int y = 0; y < H; y++) {
        uint8_t *row = bg + (size_t)y * W * 3;
        for (int x = 0; x < W; x++) {
            int r, g, b;
            if (pass == 1) {
                if (!(have_frame && x >= wx && x < wx + sw_ && y >= wy && y < wy + sh_)) continue;
                r = row[x * 3]; g = row[x * 3 + 1]; b = row[x * 3 + 2];
                uint32_t p = shown[(size_t)(y - wy) * sstride + (x - wx)];
                int a = (int)(p >> 24);
                r = (((p >> 16) & 255) * a + r * (255 - a)) / 255;
                g = (((p >> 8) & 255) * a + g * (255 - a)) / 255;
                b = ((p & 255) * a + b * (255 - a)) / 255;
                row[x * 3] = (unsigned char)r; row[x * 3 + 1] = (unsigned char)g; row[x * 3 + 2] = (unsigned char)b;
                continue;
            }
            // fake dashboard: dark gradient with a row of cards
            r = 13 + y / 60; g = 11 + y / 90; b = 16 + y / 40;
            int card = y > 380 && y < 700 && ((x - 96) % 420) < 380 && x > 96;
            if (card) { r = 57 + (x / 7) % 40; g = 51; b = 63 + (y / 5) % 30; }
            if (y > 140 && y < 200 && x > 96 && x < 700) { r = 200; g = 190; b = 210; }
            if (micro) {                                    // mini-dash panel on the right, no scrim
                if (x > (tabbed ? 1280 : 1400)) { r = 37; g = 33; b = 43; }
                if (tabbed && x > 1320 && x < 1880 && y > 140 && y < 200) { r = 24; g = 22; b = 29; }   // its tab strip
            }
            uint8_t *rw = raw + (size_t)y * W * 3 + x * 3;
            rw[0] = (uint8_t)r; rw[1] = (uint8_t)g; rw[2] = (uint8_t)b;
            if (!micro) { r = r * 40 / 100; g = g * 40 / 100; b = b * 40 / 100; }   // 60 % scrim
            row[x * 3] = (unsigned char)r; row[x * 3 + 1] = (unsigned char)g; row[x * 3 + 2] = (unsigned char)b;
        }
    }
    }
    fwrite(bg, 1, (size_t)W * H * 3, f);
    free(bg); free(raw);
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
    if (host_glass()) {                             // the console (7.2) draws glass under the window
        t->flags |= PUI_THEME_GLASS | PUI_THEME_WINDOW_GLASS;
        t->glass_blur = (uint32_t)env_int("HOST_GLASS_BLUR", 30);
        t->glass_dim = (uint32_t)env_int("HOST_GLASS_DIM", 75);
    }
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
    A.sys_request_quit = h_request_quit;
    char *av[] = { "app", 0 };
    int r = pin_main(1, av);
    fprintf(stderr, "host: exit %d after %d frames, %d presents\n", r, frames, presents);
    return r;
}
