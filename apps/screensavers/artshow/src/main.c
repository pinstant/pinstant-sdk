/*
 * Game art screensaver: a slow slideshow of art from the console's store
 * (screenshots, hero, card and cover art of random games) with a gentle
 * Ken Burns drift, crossfades and the game's title and system as a quiet
 * caption.
 *
 * Network: the public catalog API of the store the kernel passes in
 * argv ("store=<url>"): GET /api/v1/games?type=game, then
 * /api/v1/games/{id} for one game at a time, then the image. Read-only.
 * Images stay in RAM (compressed, up to RAM_CACHE_MB) for the session; the
 * last few are also kept in the save folder so the show starts at once and
 * still has art when the console is offline. With nothing at all it shows
 * a calm placeholder in the design-system colours.
 *
 * No threads on pinstant: decoding a large PNG takes ~0.1 s, so it is done
 * in the middle of a slide (not during a crossfade), where a skipped frame
 * of a very slow drift does not show. Images too big for a texture are
 * refused from their header, before any decoding.
 *
 * Every frame ends at a kernel pause point (pin_yield), and a frame that
 * came back at once is padded to ~60 Hz. Version 1 relied on pgl_swap
 * alone: when pgl's back-end does not submit or present a frame (no GPU
 * memory over the dashboard, a dropped or failed frame), pgl_swap returns
 * without entering the kernel, the loop spun in its drawing code (emit,
 * textq) without a heartbeat and the app watcher closed it after 10 s,
 * every time the screensaver started.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#include <pinstant/pin.h>
#include <pinstant/pin_http.h>
#include <GL/gl.h>
#include <pgl/pgl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ss.h"
#include "json.h"
#include "font_atlas.h"

#define W 1920
#define H 1080
#define SAFE_X 96
#define SAFE_Y 54
#define SLIDE_S      10.0f        /* time on screen, crossfade included */
#define FADE_S        1.8f
#define MAX_GAMES     300
#define RAM_CACHE_MB  64
#define RAM_SLOTS     48
#define DISK_SLOTS    16
#define DISK_MAX      (3u << 20)  /* only keep images up to this size on the card */
#define IMG_MAX       (12u << 20)

unsigned char *art_decode(const void *data, int len, int *w, int *h);
int art_info(const void *data, int len, int *w, int *h);
void art_free(void *p);

static struct ss_args args;
static struct ss_rng rng;

/* One bounded, pollable GET. libpinhttp verifies HTTPS and rejects downgrades. */
struct fetch {
    pin_http *request;
    uint8_t *buf;
    size_t len, cap, max;
    int busy, done, err;
    char url[400];
};
static void fetch_reset(struct fetch *f)
{
    if (f->request) pin_http_close(f->request);
    free(f->buf);
    memset(f, 0, sizeof *f);
}
static void fetch_finish(struct fetch *f, int err)
{
    f->err = err; f->busy = 0; f->done = 1;
    pin_http_close(f->request); f->request = 0;
}
static void fetch_poll(struct fetch *f)
{
    pin_http_poll();
    if (!f->busy) return;
    const struct pin_http_info *info = pin_http_info(f->request);
    if (info->status && info->status != 200) { fetch_finish(f, -info->status); return; }
    if (pin_http_state(f->request) == PIN_HTTP_S_FAILED) { fetch_finish(f, pin_http_error(f->request)); return; }
    /* Bound copying/allocation per frame; the library applies backpressure. */
    unsigned char data[16384];
    for (int i = 0; i < 4; i++) {
        long n = pin_http_read(f->request, data, sizeof data);
        if (n <= 0) break;
        if ((size_t)n > f->max - f->len) { fetch_finish(f, PIN_HTTP_E_ABORTED); return; }
        size_t needed = f->len + (size_t)n + 1;
        if (needed > f->cap) {
            size_t nc = f->cap ? f->cap * 2 : 65536;
            while (nc < needed) nc *= 2;
            if (nc > f->max + 1) nc = f->max + 1;
            uint8_t *nb = realloc(f->buf, nc);
            if (!nb) { fetch_finish(f, PIN_HTTP_E_NOMEM); return; }
            f->buf = nb; f->cap = nc;
        }
        memcpy(f->buf + f->len, data, (size_t)n);
        f->len += (size_t)n; f->buf[f->len] = 0;
    }
    if (pin_http_state(f->request) == PIN_HTTP_S_DONE && !pin_http_info(f->request)->buffered)
        fetch_finish(f, 0);
}
static int fetch_start(struct fetch *f, const char *path, size_t max)
{
    fetch_reset(f);
    int n = snprintf(f->url, sizeof f->url, "%s%s", path[0] == '/' ? args.store : "", path);
    f->max = max;
    if (n < 0 || (size_t)n >= sizeof f->url) { f->done = 1; f->err = PIN_HTTP_E_URL; return -1; }
    struct pin_http_request r;
    pin_http_request_init(&r);
    r.url = f->url; r.timeout_ms = 8000; r.max_retries = 1;
    int err = pin_http_start(&r, &f->request);
    if (err) { f->done = 1; f->err = err; return -1; }
    f->busy = 1;
    return 0;
}

/* --------------------------------------------------------------- catalog */
struct game { char id[72], title[64], sub[64]; };
static struct game *games;
static int ngames;
static int *order, order_pos;          /* shuffled visiting order */

static void json_copy(const char *js, const json_tok_t *t, int n, int obj, const char *key, char *out, size_t cap)
{
    if (json_get_str(js, t, n, obj, key, out, cap)) out[0] = 0;
}

static void parse_catalog(const char *js, size_t len)
{
    int max = 64 + (int)(len / 6);
    json_tok_t *t = malloc(sizeof *t * (size_t)max);
    int n = t ? json_parse(js, len, t, max) : -1;
    int arr = n > 0 ? json_obj_get(js, t, n, 0, "games") : -1;
    if (arr >= 0 && t[arr].type == JSON_ARR)
        for (int i = 0; i < t[arr].size && ngames < MAX_GAMES; i++) {
            int g = json_arr_get(t, n, arr, i);
            struct game *d = &games[ngames];
            json_copy(js, t, n, g, "id", d->id, sizeof d->id);
            json_copy(js, t, n, g, "title", d->title, sizeof d->title);
            d->sub[0] = 0;
            int sy = json_obj_get(js, t, n, g, "system");
            if (sy >= 0 && t[sy].type == JSON_OBJ) json_copy(js, t, n, sy, "name", d->sub, sizeof d->sub);
            int cr = json_obj_get(js, t, n, g, "creator");
            char cname[48] = "";
            if (cr >= 0 && t[cr].type == JSON_OBJ) json_copy(js, t, n, cr, "name", cname, sizeof cname);
            if (cname[0]) {
                size_t k = strlen(d->sub);
                snprintf(d->sub + k, sizeof d->sub - k, "%s%s", k ? "  \xc2\xb7  " : "", cname);
            }
            if (d->id[0]) ngames++;
        }
    free(t);
}

/* pick one image URL from a game's detail JSON: screenshots and the big
 * hero most often, the card and the cover sometimes */
static int pick_art(const char *js, size_t len, char *url, size_t cap)
{
    int max = 64 + (int)(len / 6);
    json_tok_t *t = malloc(sizeof *t * (size_t)max);
    int n = t ? json_parse(js, len, t, max) : -1, found = 0;
    char cand[16][256];
    int nc = 0;
    int md = n > 0 ? json_obj_get(js, t, n, 0, "media") : -1;
    if (md >= 0 && t[md].type == JSON_OBJ) {
        int ss = json_obj_get(js, t, n, md, "screenshots");
        if (ss >= 0 && t[ss].type == JSON_ARR)
            for (int i = 0; i < t[ss].size && nc < 10; i++) {
                int e = json_arr_get(t, n, ss, i);
                if (e >= 0 && !json_get_str(js, t, n, e, "url", cand[nc], sizeof cand[0])) nc++;
            }
        static const char *const kinds[][2] = { { "hero", "1920" }, { "hero", "1920" }, { "card", "1280" }, { "cover", "600" } };
        for (int k = 0; k < 4 && nc < 16; k++) {
            int o = json_obj_get(js, t, n, md, kinds[k][0]);
            if (o >= 0 && t[o].type == JSON_OBJ && !json_get_str(js, t, n, o, kinds[k][1], cand[nc], sizeof cand[0])) nc++;
        }
    }
    if (nc) { snprintf(url, cap, "%s", cand[ss_randi(&rng, nc)]); found = 1; }
    free(t);
    return found;
}

/* ----------------------------------------------------------------- cache */
struct art { char url[256], title[64], sub[64]; uint8_t *data; size_t len; int shown; };
static struct art ram[RAM_SLOTS];
static int nram;
static size_t ram_bytes;

static struct art *ram_add(const char *url, const char *title, const char *sub, uint8_t *data, size_t len)
{
    while (nram && (nram >= RAM_SLOTS || ram_bytes + len > (size_t)RAM_CACHE_MB << 20)) {
        ram_bytes -= ram[0].len;                     /* forget the oldest */
        free(ram[0].data);
        memmove(&ram[0], &ram[1], sizeof ram[0] * (size_t)(--nram));
    }
    struct art *a = &ram[nram++];
    memset(a, 0, sizeof *a);
    snprintf(a->url, sizeof a->url, "%s", url);
    snprintf(a->title, sizeof a->title, "%s", title);
    snprintf(a->sub, sizeof a->sub, "%s", sub);
    a->data = data; a->len = len;
    ram_bytes += len;
    return a;
}

/* disk: art_index.json = [{"f":"art_N.bin","u":url,"t":title,"s":sub}, ...] (newest last) */
static void disk_load(void)
{
    static char idx[16384];
    int64_t n = pin_save_read("art_index.json", idx, sizeof idx - 1);
    if (n <= 0) return;
    idx[n] = 0;
    json_tok_t t[512];
    int nt = json_parse(idx, (size_t)n, t, 512);
    if (nt <= 0 || t[0].type != JSON_ARR) return;
    for (int i = 0; i < t[0].size; i++) {
        int e = json_arr_get(t, nt, 0, i);
        char f[32], u[256], ti[64], s[64];
        json_copy(idx, t, nt, e, "f", f, sizeof f);
        json_copy(idx, t, nt, e, "u", u, sizeof u);
        json_copy(idx, t, nt, e, "t", ti, sizeof ti);
        json_copy(idx, t, nt, e, "s", s, sizeof s);
        if (!f[0]) continue;
        uint8_t *b = malloc(DISK_MAX);
        int64_t len = b ? pin_save_read(f, b, DISK_MAX) : -1;
        if (len <= 0) { free(b); continue; }
        ram_add(u, ti, s, b, (size_t)len);
    }
    pin_log("artshow: %d images from the card cache", nram);
}

static void disk_store(const struct art *a)
{
    if (a->len > DISK_MAX) return;
    static int next = -1;
    if (next < 0) next = ss_randi(&rng, DISK_SLOTS);
    char f[32];
    snprintf(f, sizeof f, "art_%d.bin", next);
    next = (next + 1) % DISK_SLOTS;
    if (pin_save_write(f, a->data, a->len) < 0) return;
    /* rewrite the index from what RAM knows is on the card: entries whose
     * file name we just reused are replaced */
    static struct { char f[32], u[256], t[64], s[64]; } ent[DISK_SLOTS];
    static int nent = -1;
    if (nent < 0) nent = 0;
    for (int i = 0; i < nent; i++) if (!strcmp(ent[i].f, f)) { memmove(&ent[i], &ent[i + 1], sizeof ent[0] * (size_t)(nent - i - 1)); nent--; break; }
    if (nent == DISK_SLOTS) { memmove(&ent[0], &ent[1], sizeof ent[0] * (DISK_SLOTS - 1)); nent--; }
    snprintf(ent[nent].f, sizeof ent[0].f, "%s", f);
    snprintf(ent[nent].u, sizeof ent[0].u, "%s", a->url);
    snprintf(ent[nent].t, sizeof ent[0].t, "%s", a->title);
    snprintf(ent[nent].s, sizeof ent[0].s, "%s", a->sub);
    nent++;
    static char out[16384];
    size_t k = 0;
    k += (size_t)snprintf(out + k, sizeof out - k, "[");
    for (int i = 0; i < nent && k < sizeof out - 700; i++) {
        char eu[300], et[140], es[140];
        json_escape(eu, sizeof eu, ent[i].u); json_escape(et, sizeof et, ent[i].t); json_escape(es, sizeof es, ent[i].s);
        k += (size_t)snprintf(out + k, sizeof out - k, "%s\n{\"f\":\"%s\",\"u\":%s,\"t\":%s,\"s\":%s}", i ? "," : "", ent[i].f, eu, et, es);
    }
    k += (size_t)snprintf(out + k, sizeof out - k, "\n]\n");
    pin_save_write("art_index.json", out, k);
}

/* ---------------------------------------------------------------- slides */
enum { K_FILL, K_BAND, K_PORTRAIT, K_PLACEHOLDER };
struct slide {
    int used, kind, w, h;
    GLuint tex, blur;
    char title[64], sub[64];
    float t0;                         /* show time when it started */
    float z0, z1, px0, py0, px1, py1; /* Ken Burns: zoom and pan from -> to */
};
static struct slide cur_s, next_s;

static GLuint upload(int w, int h, const void *rgba, int smooth)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, smooth ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    return t;
}

static void slide_free(struct slide *s)
{
    if (!s->used) return;
    if (s->tex) glDeleteTextures(1, &s->tex);
    if (s->blur) glDeleteTextures(1, &s->blur);
    memset(s, 0, sizeof *s);
}

/* a tiny box-filtered copy: drawn big with linear filtering it is a blur */
static GLuint make_blur(const uint8_t *px, int w, int h)
{
    enum { BW = 48, BH = 27 };
    static uint8_t out[BW * BH * 4];
    for (int y = 0; y < BH; y++)
        for (int x = 0; x < BW; x++) {
            int x0 = x * w / BW, x1 = (x + 1) * w / BW, y0 = y * h / BH, y1 = (y + 1) * h / BH;
            uint32_t s[3] = { 0, 0, 0 }, n = 0;
            for (int yy = y0; yy < y1; yy += 2)
                for (int xx = x0; xx < x1; xx += 2) {
                    const uint8_t *p = px + ((size_t)yy * w + xx) * 4;
                    s[0] += p[0]; s[1] += p[1]; s[2] += p[2]; n++;
                }
            if (!n) n = 1;
            for (int c = 0; c < 3; c++) out[(y * BW + x) * 4 + c] = (uint8_t)(s[c] / n);
            out[(y * BW + x) * 4 + 3] = 255;
        }
    return upload(BW, BH, out, 1);
}

static void kenburns(struct slide *s)
{
    int in = ss_randi(&rng, 2);
    float lo = 1.03f, hi = s->kind == K_FILL ? 1.16f : 1.06f;
    s->z0 = in ? lo : hi; s->z1 = in ? hi : lo;
    float a = ss_randf(&rng) * 6.2831853f;
    s->px0 = cosf(a) * 0.8f; s->py0 = sinf(a) * 0.8f;
    s->px1 = -s->px0 * (0.4f + 0.6f * ss_randf(&rng)); s->py1 = -s->py0 * (0.4f + 0.6f * ss_randf(&rng));
}

/* decode + upload an art entry into s; 0 ok */
static int slide_make(struct slide *s, struct art *a)
{
    int w, h;
    uint64_t t0 = pin_time_us();
    /* pgl's texture limit, from the header: a huge image is not decoded (seconds of work in one frame) */
    if (!art_info(a->data, (int)a->len, &w, &h) || w > 2048 || h > 2048) {
        pin_log("artshow: skipping %s (%dx%d: not an image we can show)", a->url, w, h);
        a->shown += 1000;                            /* to the back of next_art's queue */
        return -1;
    }
    uint8_t *px = art_decode(a->data, (int)a->len, &w, &h);
    if (!px) { pin_log("artshow: can't decode %s", a->url); a->shown += 1000; return -1; }
    memset(s, 0, sizeof *s);
    s->used = 1;
    s->w = w; s->h = h;
    float ar = (float)w / (float)h;
    s->kind = ar < 1.0f ? K_PORTRAIT : ar > 2.1f ? K_BAND : K_FILL;
    s->tex = upload(w, h, px, 1);
    s->blur = make_blur(px, w, h);
    art_free(px);
    snprintf(s->title, sizeof s->title, "%s", a->title);
    snprintf(s->sub, sizeof s->sub, "%s", a->sub);
    kenburns(s);
    a->shown++;
    pin_log("artshow: %s (%dx%d) ready in %llu ms", a->url, w, h, (unsigned long long)((pin_time_us() - t0) / 1000));
    return 0;
}

/* ------------------------------------------------------------------ draw */
static GLuint t_font, t_white, t_glow;

static void color(uint32_t rgb, float a)
{
    glColor4f((rgb >> 16 & 255) / 255.f, (rgb >> 8 & 255) / 255.f, (rgb & 255) / 255.f, a);
}
static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    glTexCoord2f(u0, v0); glVertex2f(x0, y0);
    glTexCoord2f(u1, v0); glVertex2f(x1, y0);
    glTexCoord2f(u1, v1); glVertex2f(x1, y1);
    glTexCoord2f(u0, v1); glVertex2f(x0, y1);
}
static void textq(const struct face *f, const char *s, float x, float y)
{
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 32 || c >= 127) {                    /* the middle dot (UTF-8 c2 b7) and other non-ASCII */
            if (c == 0xC2 && (unsigned char)s[1] == 0xB7) { s++; c = '.'; } else continue;
            const struct glyph *g = &f->g['.' - 32];
            quad(x + g->ox, y + g->oy - f->px * 0.22f, x + g->ox + g->w, y + g->oy + g->h - f->px * 0.22f,
                 g->x / 1024.f, g->y / 1024.f, (g->x + g->w) / 1024.f, (g->y + g->h) / 1024.f);
            x += g->adv;
            continue;
        }
        const struct glyph *g = &f->g[c - 32];
        if (g->w) quad(x + g->ox, y + g->oy, x + g->ox + g->w, y + g->oy + g->h,
                       g->x / (float)FONT_ATLAS_W, g->y / (float)FONT_ATLAS_H,
                       (g->x + g->w) / (float)FONT_ATLAS_W, (g->y + g->h) / (float)FONT_ATLAS_H);
        x += g->adv;
    }
}

/* image of size iw x ih drawn to cover (fill = 1) or fit in box bw x bh around
 * (cx, cy), zoom z, pan px/py in -1..1 of the overflow */
static void place(int iw, int ih, int fill, float bw, float bh, float cx, float cy, float z, float px, float py, float r[4])
{
    float s = fill ? fmaxf(bw / iw, bh / ih) : fminf(bw / iw, bh / ih);
    float w = iw * s * z, h = ih * s * z;
    float ox = fmaxf(0, (w - bw) * 0.5f), oy = fmaxf(0, (h - bh) * 0.5f);
    float x = cx - w * 0.5f + px * ox, y = cy - h * 0.5f + py * oy;
    r[0] = x; r[1] = y; r[2] = x + w; r[3] = y + h;
}

static void draw_slide(const struct slide *s, float now, float alpha)
{
    float t = (now - s->t0) / SLIDE_S, e = ss_smooth(t * 0.5f + 0.25f) * 2 - 0.5f;   /* ease, keeps moving past 1 */
    float z = s->z0 + (s->z1 - s->z0) * e, px = s->px0 + (s->px1 - s->px0) * e, py = s->py0 + (s->py1 - s->py0) * e;
    float r[4];
    glEnable(GL_TEXTURE_2D);
    if (s->kind == K_PLACEHOLDER) {
        /* no art at all: drifting light in the design-system colours */
        glBindTexture(GL_TEXTURE_2D, t_white);
        glBegin(GL_QUADS);
        color(0x0D0B10, alpha); quad(0, 0, W, H, 0, 0, 1, 1);
        glEnd();
        glBindTexture(GL_TEXTURE_2D, t_glow);
        glBegin(GL_QUADS);
        float a = now * 0.05f;
        color(0x691536, 0.9f * alpha); quad(W * (0.35f + 0.1f * sinf(a)) - 900, H * 0.5f - 700, W * (0.35f + 0.1f * sinf(a)) + 900, H * 0.5f + 700, 0, 0, 1, 1);
        color(0x65A9EF, 0.25f * alpha); quad(W * (0.7f + 0.08f * cosf(a * 1.3f)) - 700, H * 0.45f - 560, W * (0.7f + 0.08f * cosf(a * 1.3f)) + 700, H * 0.45f + 560, 0, 0, 1, 1);
        glEnd();
        return;
    }
    if (s->kind != K_FILL) {                         /* blurred, dimmed backdrop */
        glBindTexture(GL_TEXTURE_2D, s->blur);
        glBegin(GL_QUADS);
        place(48, 27, 1, W, H, W * .5f, H * .5f, 1.15f + 0.04f * e, px * 0.3f, py * 0.3f, r);
        glColor4f(0.42f, 0.40f, 0.44f, alpha);
        quad(r[0], r[1], r[2], r[3], 0, 0, 1, 1);
        glEnd();
        place(s->w, s->h, 0, W - 2 * SAFE_X, H - 2 * 120, W * .5f, H * .5f - 20, z, 0, 0, r);
        float dx = px * 30, dy = py * 16;
        r[0] += dx; r[2] += dx; r[1] += dy; r[3] += dy;
        glBindTexture(GL_TEXTURE_2D, t_glow);       /* soft shadow */
        glBegin(GL_QUADS);
        glColor4f(0, 0, 0, 0.65f * alpha);
        float sw = (r[2] - r[0]) * 0.75f, sh = (r[3] - r[1]) * 0.75f, mx = (r[0] + r[2]) * .5f, my = (r[1] + r[3]) * .5f + 28;
        quad(mx - sw - 60, my - sh - 60, mx + sw + 60, my + sh + 60, 0, 0, 1, 1);
        glEnd();
    } else {
        place(s->w, s->h, 1, W, H, W * .5f, H * .5f, z, px, py, r);
    }
    glBindTexture(GL_TEXTURE_2D, s->tex);
    glBegin(GL_QUADS);
    glColor4f(1, 1, 1, alpha);
    quad(r[0], r[1], r[2], r[3], 0, 0, 1, 1);
    glEnd();
}

static void draw_caption(const char *title, const char *sub, float a)
{
    if (a <= 0.01f || !title[0]) return;
    glBindTexture(GL_TEXTURE_2D, t_white);
    glBegin(GL_QUADS);                               /* gradient for legibility */
    glColor4f(0.02f, 0.016f, 0.03f, 0); glTexCoord2f(0, 0); glVertex2f(0, H - 340); glVertex2f(W, H - 340);
    glColor4f(0.02f, 0.016f, 0.03f, 0.72f * a); glVertex2f(W, H); glVertex2f(0, H);
    glEnd();
    glBindTexture(GL_TEXTURE_2D, t_font);
    glBegin(GL_QUADS);
    float y = H - SAFE_Y - (sub[0] ? 46 : 8);
    color(0xC55A81, 0.95f * a);                      /* raspberry accent */
    glBindTexture(GL_TEXTURE_2D, t_font);
    color(0xFFFFFF, 0.94f * a);
    textq(&font_title, title, SAFE_X, y);
    if (sub[0]) { color(0xB8B2C0, 0.85f * a); textq(&font_meta, sub, SAFE_X, y + 46); }
    glEnd();
    glBindTexture(GL_TEXTURE_2D, t_white);
    glBegin(GL_QUADS);
    color(0xC55A81, 0.95f * a);
    quad(SAFE_X, y - 74, SAFE_X + 56, y - 68, 0, 0, 1, 1);
    glEnd();
}

/* ------------------------------------------------------------------ main */
enum { N_IDLE, N_CATALOG, N_DETAIL, N_IMAGE, N_OFFLINE };
static struct fetch fc;
static int net_state = N_IDLE, catalog_page = 1, cur_game = -1;
static float net_retry_at;
static struct art *pending;                        /* downloaded, waiting for a decode window */
static int fails_in_row;

static void net_step(float now)
{
    if (!args.store[0]) { net_state = N_OFFLINE; return; }
    if (fc.busy) return;
    switch (net_state) {
    case N_IDLE:
        if (now < net_retry_at) return;
        if (!ngames) {
            char p[96];
            snprintf(p, sizeof p, "/api/v1/games?type=game&per_page=100&page=%d", catalog_page);
            fetch_start(&fc, p, 2u << 20);
            net_state = N_CATALOG;
        } else if (!pending) {
            if (order_pos >= ngames) { order_pos = 0; }
            cur_game = order[order_pos++];
            char p[128];
            snprintf(p, sizeof p, "/api/v1/games/%s", games[cur_game].id);
            fetch_start(&fc, p, 1u << 20);
            net_state = N_DETAIL;
        }
        return;
    case N_CATALOG:
        if (!fc.done) return;
        if (!fc.err && fc.len) {
            int before = ngames;
            parse_catalog((const char *)fc.buf, fc.len);
            pin_log("artshow: %d games from %s", ngames, args.store);
            if (ngames - before == 100 && catalog_page < 3) { catalog_page++; net_state = N_IDLE; fetch_reset(&fc); return; }
            for (int i = 0; i < ngames; i++) order[i] = i;
            for (int i = ngames - 1; i > 0; i--) { int j = ss_randi(&rng, i + 1), x = order[i]; order[i] = order[j]; order[j] = x; }
            fails_in_row = 0;
        } else {
            pin_log("artshow: store not reachable (%d): showing cached art", fc.err);
            net_retry_at = now + 60;
        }
        fetch_reset(&fc);
        net_state = N_IDLE;
        return;
    case N_DETAIL: {
        if (!fc.done) return;
        char url[256];
        int ok = !fc.err && fc.len && pick_art((const char *)fc.buf, fc.len, url, sizeof url);
        fetch_reset(&fc);
        net_state = N_IDLE;
        if (!ok) { if (++fails_in_row > 8) net_retry_at = now + 30; return; }
        for (int i = 0; i < nram; i++) if (!strcmp(ram[i].url, url) || (url[0] == '/' && strstr(ram[i].url, url))) return;   /* have it */
        fetch_start(&fc, url, IMG_MAX);
        net_state = N_IMAGE;
        return;
    }
    case N_IMAGE:
        if (!fc.done) return;
        net_state = N_IDLE;
        if (fc.err || !fc.len) { pin_log("artshow: %s failed (%d)", fc.url, fc.err); fetch_reset(&fc); if (++fails_in_row > 8) net_retry_at = now + 30; return; }
        fails_in_row = 0;
        {
            struct game *g = &games[cur_game];
            pending = ram_add(fc.url, g->title, g->sub, fc.buf, fc.len);
            fc.buf = 0; fc.len = fc.cap = 0;
        }
        fetch_reset(&fc);
        return;
    }
}

/* the next art to show: freshly downloaded first, else the least shown in RAM */
static struct art *next_art(void)
{
    if (pending) { struct art *a = pending; pending = 0; return a; }
    struct art *best = 0;
    for (int i = 0; i < nram; i++) {
        if (cur_s.used && !strcmp(cur_s.title, ram[i].title) && nram > 2 && ss_randi(&rng, 3)) continue;
        if (!best || ram[i].shown < best->shown || (ram[i].shown == best->shown && ss_randi(&rng, 2))) best = &ram[i];
    }
    return best;
}

int pin_main(int argc, char **argv)
{
    ss_args_parse(argc, argv, &args);
    int64_t us = 0;
    pin_utc(&us);
    ss_rng_seed(&rng, (uint64_t)us ^ (pin_time_us() << 20));
    pgl_init(W, H);
    games = calloc(MAX_GAMES, sizeof *games);
    order = calloc(MAX_GAMES, sizeof *order);

    t_font = 0;
    {
        uint8_t *px = malloc((size_t)FONT_ATLAS_W * FONT_ATLAS_H * 4);
        for (int i = 0; i < FONT_ATLAS_W * FONT_ATLAS_H; i++) { px[i * 4] = px[i * 4 + 1] = px[i * 4 + 2] = 255; px[i * 4 + 3] = font_atlas[i]; }
        t_font = upload(FONT_ATLAS_W, FONT_ATLAS_H, px, 1);
        free(px);
        static uint8_t white[16 * 4], glow[128 * 128 * 4];
        memset(white, 255, sizeof white);
        t_white = upload(4, 4, white, 1);
        for (int y = 0; y < 128; y++)
            for (int x = 0; x < 128; x++) {
                float dx = (x + .5f) / 64 - 1, dy = (y + .5f) / 64 - 1, r = sqrtf(dx * dx + dy * dy);
                float v = r >= 1 ? 0 : (1 - r) * (1 - r);
                uint8_t *p = &glow[(y * 128 + x) * 4];
                p[0] = p[1] = p[2] = 255; p[3] = (uint8_t)(v * 255);
            }
        t_glow = upload(128, 128, glow, 1);
    }
    disk_load();
    uint64_t start = pin_time_us();
    int have_next = 0;
    float fade_start = -1;
    struct art *shown_from_net = 0;
    uint64_t frame_t0 = pin_time_us();
    for (;;) {
        float now = (float)((pin_time_us() - start) / 1e6);
        fetch_poll(&fc);
        net_step(now);

        /* first slide: cached art at once, else the placeholder until art arrives */
        if (!cur_s.used) {
            struct art *a = next_art();
            if (!a || slide_make(&cur_s, a)) { memset(&cur_s, 0, sizeof cur_s); cur_s.used = 1; cur_s.kind = K_PLACEHOLDER; }
            cur_s.t0 = now;
        }
        float age = now - cur_s.t0;
        /* prepare the next slide in a calm moment: after the fade-in, well before the fade-out
         * (the placeholder is replaced as soon as anything exists) */
        int window = cur_s.kind == K_PLACEHOLDER ? age > 1.0f : (age > FADE_S + 0.3f && age < SLIDE_S - FADE_S - 0.6f);
        if (!have_next && window && (pending || (nram > 1 && age > SLIDE_S * 0.5f) || (nram == 1 && cur_s.kind == K_PLACEHOLDER))) {
            struct art *a = next_art();
            int from_net = a && !a->shown && a->len && args.store[0];
            if (a && !slide_make(&next_s, a)) {
                have_next = 1;
                if (from_net) shown_from_net = a;
            }
        }
        if (have_next && fade_start < 0 && (age >= SLIDE_S - FADE_S || (cur_s.kind == K_PLACEHOLDER && age > 2))) {
            fade_start = now;
            next_s.t0 = now;
        }

        glClearColor(0x0D / 255.f, 0x0B / 255.f, 0x10 / 255.f, 1);
        glClear(GL_COLOR_BUFFER_BIT);
        ss_ortho(W, H);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        float f = fade_start >= 0 ? ss_smooth((now - fade_start) / FADE_S) : 0;
        draw_slide(&cur_s, now, 1);
        if (fade_start >= 0) draw_slide(&next_s, now, f);
        float in = ss_smooth((age - 0.8f) / 1.2f) * (1 - (fade_start >= 0 ? ss_smooth((now - fade_start) / 0.6f) : 0));
        draw_caption(cur_s.title, cur_s.sub, cur_s.kind == K_PLACEHOLDER ? 1 : in);
        if (cur_s.kind == K_PLACEHOLDER) {
            glBindTexture(GL_TEXTURE_2D, t_font);
            glBegin(GL_QUADS);
            color(0xFFFFFF, 0.9f);
            textq(&font_title, "Game art", SAFE_X, H - SAFE_Y - 46);
            color(0xB8B2C0, 0.85f);
            textq(&font_meta, args.store[0] ? (ngames ? "Fetching art from the store..." : "Connecting to the store...")
                                            : "Art from your store appears here when the console is online", SAFE_X, H - SAFE_Y);
            glEnd();
        }
        if (fade_start >= 0 && now - fade_start >= FADE_S) {   /* the next one is now the current one */
            slide_free(&cur_s);
            cur_s = next_s;
            memset(&next_s, 0, sizeof next_s);
            have_next = 0;
            fade_start = -1;
            if (shown_from_net) { disk_store(shown_from_net); shown_from_net = 0; }   /* keep it for offline / quick start */
        }
        pgl_swap();
        /* a pause point every frame, whatever pgl did with it (heartbeat, input,
         * quit): see the note at the top */
        pin_yield();
        uint64_t t1 = pin_time_us(), spent = t1 - frame_t0;
        if (spent < 16000) pin_sleep_us(16000 - spent);   /* not presented (no vsync wait): don't spin */
        frame_t0 = pin_time_us();
    }
    return 0;
}
