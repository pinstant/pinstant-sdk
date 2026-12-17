// engine.c - libpin helpers for engines (launch info, engine folders, save
// states) and the overlay tab. See include/pinstant/pin_engine.h.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors

#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>
#include <pinstant/pin_engine_settings.h>

#define A (__pin_abi)

int   __pin_root_write(uint32_t root, const char *path, const void *data, size_t len);
void *__pin_root_load(uint32_t root, const char *path, size_t *len);

/* ------------------------------------------------------------ launch info */
const struct pin_engine_launch *pin_engine_launch(void)
{
    const struct pin_boot *b = pin_boot_info();
    if (!b || b->app_type != PIN_APP_ENGINE) return 0;
    const struct pin_engine_launch *l = b->engine;
    if (!l || l->size < offsetof(struct pin_engine_launch, flags) || !l->content_count) return 0;
    return l;
}

int pin_is_engine(void)
{
    const struct pin_boot *b = pin_boot_info();
    return b && b->app_type == PIN_APP_ENGINE;
}

const char *pin_engine_format(void)
{
    const struct pin_engine_launch *l = pin_engine_launch();
    return l && l->format ? l->format : "";
}

const char *pin_engine_game_id(void)
{
    const struct pin_engine_launch *l = pin_engine_launch();
    return l && l->game_id ? l->game_id : "";
}

int pin_engine_content_count(void)
{
    const struct pin_engine_launch *l = pin_engine_launch();
    return l ? (int)l->content_count : 0;
}

const char *pin_engine_content(int i)
{
    const struct pin_engine_launch *l = pin_engine_launch();
    if (!l || i < 0 || (uint32_t)i >= l->content_count) return 0;
    return l->content[i];
}

const char *pin_engine_manifest(void)
{
    const struct pin_engine_launch *l = pin_engine_launch();
    return l && l->manifest_json ? l->manifest_json : "";
}

/* Tiny JSON walker: enough to find a string value by key at depth 1 or 2
 * ("title", "creator.name"). Not a validator. */
static const char *skip_ws(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; return p; }

static const char *skip_str(const char *p)          /* p at '"' -> after closing '"' */
{
    for (p++; *p && *p != '"'; p++)
        if (*p == '\\' && p[1]) p++;
    return *p ? p + 1 : p;
}

static const char *skip_val(const char *p)
{
    p = skip_ws(p);
    if (*p == '"') return skip_str(p);
    if (*p == '{' || *p == '[') {
        int depth = 0;
        for (; *p; p++) {
            if (*p == '"') { p = skip_str(p) - 1; continue; }
            if (*p == '{' || *p == '[') depth++;
            else if ((*p == '}' || *p == ']') && --depth == 0) return p + 1;
        }
        return p;
    }
    while (*p && *p != ',' && *p != '}' && *p != ']') p++;
    return p;
}

/* p at '{': returns pointer to the value of key, or NULL */
static const char *obj_find(const char *p, const char *key, size_t klen)
{
    p = skip_ws(p);
    if (*p != '{') return 0;
    p++;
    for (;;) {
        p = skip_ws(p);
        if (*p != '"') return 0;
        const char *k = p + 1, *ke = skip_str(p) - 1;
        p = skip_ws(ke + 1);
        if (*p != ':') return 0;
        p = skip_ws(p + 1);
        if ((size_t)(ke - k) == klen && !memcmp(k, key, klen)) return p;
        p = skip_ws(skip_val(p));
        if (*p != ',') return 0;
        p++;
    }
}

int pin_engine_manifest_str(const char *key, char *out, size_t cap)
{
    const char *p = pin_engine_manifest();
    const char *dot = strchr(key, '.');
    if (dot) {
        p = obj_find(p, key, (size_t)(dot - key));
        if (!p) return -1;
        key = dot + 1;
    }
    p = p ? obj_find(p, key, strlen(key)) : 0;
    if (!p || *p != '"') return -1;
    size_t n = 0;
    for (p++; *p && *p != '"'; p++) {
        char c = *p;
        if (c == '\\' && p[1]) {
            p++;
            c = *p == 'n' ? '\n' : *p == 't' ? '\t' : *p == 'u' ? '?' : *p;
            if (*p == 'u') { int k = 0; while (k < 4 && p[1]) { p++; k++; } }
        }
        if (out && n + 1 < cap) out[n] = c;
        n++;
    }
    if (out && cap) out[n < cap ? n : cap - 1] = 0;
    return (int)n;
}

/* ------------------------------------------------------------ engine files */
void *pin_engine_data_load(const char *path, size_t *len)
{
    return __pin_root_load(pin_is_engine() ? PIN_ROOT_ENGINE : PIN_ROOT_GAME, path, len);
}

int pin_engine_settings_write(const char *path, const void *data, size_t len)
{
    return __pin_root_write(pin_is_engine() ? PIN_ROOT_ENGINE_SAVE : PIN_ROOT_SAVE, path, data, len);
}

void *pin_engine_settings_load(const char *path, size_t *len)
{
    return __pin_root_load(pin_is_engine() ? PIN_ROOT_ENGINE_SAVE : PIN_ROOT_SAVE, path, len);
}

/* ------------------------------------------------------------ engine settings */
/* The OS's values through PES1; on an OS without it, the defaults from the
 * engine's own manifest.json (PIN_ROOT_ENGINE), with the loader's rules:
 * toggle false, a choice's first option, a range's min. */
static const struct pin_engine_settings_api *es_api(void)
{
    static const struct pin_engine_settings_api *api;
    static int looked;
    if (!looked) {
        const struct pin_boot *b = pin_boot_info();
        looked = 1;
        /* games too: a game's manifest may add the dynamic resolution settings
         * ("dynamic_resolution", docs/dynamic-resolution.md); an OS that serves
         * engines only answers PIN_E_ACCES and the manifest defaults apply */
        if (b && b->get_abi)
            api = (const struct pin_engine_settings_api *)b->get_abi(PIN_ENGINE_SETTINGS_ABI, sizeof *api);
    }
    return api;
}

static char *es_manifest;                           /* the engine's manifest.json, loaded once */
static int es_manifest_tried;

/* Copies a JSON scalar at p (string unquoted, true/false, a number) to out. */
static int es_scalar(const char *p, char *out, size_t cap)
{
    size_t n = 0;
    p = skip_ws(p);
    if (*p == '"') {
        for (p++; *p && *p != '"'; p++) {
            if (*p == '\\' && p[1]) p++;
            if (n + 1 < cap) out[n] = *p;
            n++;
        }
    } else {
        const char *e = skip_val(p);
        while (e > p && (e[-1] == ' ' || e[-1] == '\n' || e[-1] == '\r' || e[-1] == '\t')) e--;
        for (; p < e; p++) { if (n + 1 < cap) out[n] = *p; n++; }
    }
    if (cap) out[n < cap ? n : cap - 1] = 0;
    return (int)n;
}

static int es_default(const char *id, char *out, size_t cap)
{
    if (!es_manifest_tried) {
        size_t len = 0;
        es_manifest_tried = 1;
        es_manifest = __pin_root_load(pin_is_engine() ? PIN_ROOT_ENGINE : PIN_ROOT_GAME, "manifest.json", &len);
    }
    /* "dynamic_resolution": true, or {"default": true|false, "min": 25..100}, adds
     * the toggle "dynres" (default off) and the range "dynres_min" (default 50) */
    const char *dr = es_manifest ? obj_find(es_manifest, "dynamic_resolution", 18) : 0;
    if (dr && (*dr == '{' || !strncmp(dr, "true", 4)) && (!strcmp(id, "dynres") || !strcmp(id, "dynres_min"))) {
        char tmp[32];
        const char *d = *dr == '{' ? obj_find(dr, id[6] ? "min" : "default", id[6] ? 3 : 7) : 0;
        if (d) es_scalar(d, tmp, sizeof tmp);
        else snprintf(tmp, sizeof tmp, "%s", id[6] ? "50" : "false");
        if (cap) snprintf(out, cap, "%s", tmp);
        return (int)strlen(tmp);
    }
    const char *p = es_manifest ? obj_find(es_manifest, "settings", 8) : 0;
    if (!p || *p != '[') return -1;
    for (p = skip_ws(p + 1); *p == '{'; ) {
        const char *v = obj_find(p, "id", 2);
        char sid[32], type[16];
        if (v && *v == '"' && es_scalar(v, sid, sizeof sid) < (int)sizeof sid && !strcmp(sid, id)) {
            const char *t = obj_find(p, "type", 4), *d = obj_find(p, "default", 7);
            char tmp[32];
            if (!t || es_scalar(t, type, sizeof type) >= (int)sizeof type) return -1;
            if (d) return es_scalar(d, out, cap);
            if (!strcmp(type, "toggle")) snprintf(tmp, sizeof tmp, "false");
            else if (!strcmp(type, "range")) { const char *m = obj_find(p, "min", 3); if (!m) return -1; es_scalar(m, tmp, sizeof tmp); }
            else {
                const char *o = obj_find(p, "options", 7);
                if (!o || *o != '[') return -1;
                o = skip_ws(o + 1);
                const char *ov = *o == '{' ? obj_find(o, "value", 5) : 0;
                if (!ov) return -1;
                es_scalar(ov, tmp, sizeof tmp);
            }
            if (cap) snprintf(out, cap, "%s", tmp);
            return (int)strlen(tmp);
        }
        p = skip_ws(skip_val(p));
        if (*p != ',') break;
        p = skip_ws(p + 1);
    }
    return -1;
}

int pin_engine_setting_get(const char *id, char *buf, size_t len)
{
    if (!id || !id[0]) return -1;
    const struct pin_engine_settings_api *a = es_api();
    if (a) {
        int r = a->get(id, buf, (uint32_t)(len > 0xFFFFFFFFu ? 0xFFFFFFFFu : len));
        if (r >= 0) return r;
        /* a game on an OS that serves engines only, or an OS that does not know
         * the dynamic resolution settings yet: the manifest's defaults */
        if (r != PIN_E_ACCES && !(r == PIN_E_NOENT && !strncmp(id, "dynres", 6))) return -1;
    }
    return es_default(id, buf, len);
}

int pin_engine_setting_bool(const char *id, int def)
{
    char v[24];
    if (pin_engine_setting_get(id, v, sizeof v) < 0) return def;
    return !strcmp(v, "true") || !strcmp(v, "1");
}

int pin_engine_setting_int(const char *id, int def)
{
    char v[24];
    if (pin_engine_setting_get(id, v, sizeof v) < 0 || !v[0]) return def;
    char *e;
    long x = strtol(v, &e, 10);
    return *e ? def : (int)x;
}

int pin_engine_settings_changed(void)
{
    static int first = 1;
    static uint32_t seen;
    const struct pin_engine_settings_api *a = es_api();
    uint32_t g = a ? a->generation() : 0;
    if (first || g != seen) { first = 0; seen = g; return 1; }
    return 0;
}

/* ------------------------------------------------------------ overlay */
int pin_overlay_set(const char *title, const struct pin_overlay_item *items, uint32_t count)
{
    if (!PIN_ABI_HAS(A, overlay_set)) return PIN_E_NOSYS;
    return A->overlay_set(title, items, count);
}

int pin_overlay_update(const struct pin_overlay_item *item)
{
    if (!PIN_ABI_HAS(A, overlay_update)) return PIN_E_NOSYS;
    return A->overlay_update(item);
}

int pin_overlay_slot_image(uint32_t item_id, uint32_t slot, const void *px, uint32_t w, uint32_t h, uint32_t stride)
{
    if (!PIN_ABI_HAS(A, overlay_slot_image)) return PIN_E_NOSYS;
    return A->overlay_slot_image(item_id, slot, px, w, h, stride);
}

int pin_overlay_clear(void) { return pin_overlay_set(0, 0, 0); }

/* ------------------------------------------------------------ save states */
#define THUMB_MAGIC 0x424D4854u     /* "THMB" */
struct thumb_hdr { uint32_t magic, w, h, stride; };

static void state_path(char *o, size_t cap, int slot, const char *ext)
{
    snprintf(o, cap, "states/%d.%s", slot, ext);
}

int pin_state_write(int slot, const void *data, size_t len, const void *thumb, uint32_t tw, uint32_t th)
{
    char p[64];
    if (slot < 0) return PIN_E_INVAL;
    if (thumb && tw && th) {
        if (tw > 640 || th > 360) return PIN_E_INVAL;
        size_t n = sizeof(struct thumb_hdr) + (size_t)tw * th * 4;
        uint8_t *b = malloc(n);
        if (!b) return PIN_E_NOMEM;
        struct thumb_hdr hd = { THUMB_MAGIC, tw, th, tw * 4 };
        memcpy(b, &hd, sizeof hd);
        memcpy(b + sizeof hd, thumb, (size_t)tw * th * 4);
        state_path(p, sizeof p, slot, "thumb");
        int r = pin_save_write(p, b, n);
        free(b);
        if (r < 0) return r;
    }
    state_path(p, sizeof p, slot, "state");
    return pin_save_write(p, data, len);
}

void *pin_state_load(int slot, size_t *len)
{
    char p[64];
    state_path(p, sizeof p, slot, "state");
    return pin_save_load(p, len);
}

int pin_state_exists(int slot)
{
    char p[64];
    state_path(p, sizeof p, slot, "state");
    return pin_save_exists(p);
}

int pin_state_delete(int slot)
{
    char p[64];
    state_path(p, sizeof p, slot, "thumb");
    pin_save_delete(p);
    state_path(p, sizeof p, slot, "state");
    return pin_save_delete(p);
}

int pin_state_show_thumb(uint32_t item_id, int slot)
{
    char p[64];
    size_t n = 0;
    state_path(p, sizeof p, slot, "thumb");
    uint8_t *b = pin_save_load(p, &n);
    if (!b) return pin_overlay_slot_image(item_id, (uint32_t)slot, 0, 0, 0, 0);
    struct thumb_hdr hd;
    int r = PIN_E_IO;
    if (n >= sizeof hd) {
        memcpy(&hd, b, sizeof hd);
        if (hd.magic == THUMB_MAGIC && hd.w && hd.h && hd.stride >= hd.w * 4 &&
            n >= sizeof hd + (size_t)hd.stride * hd.h)
            r = pin_overlay_slot_image(item_id, (uint32_t)slot, b + sizeof hd, hd.w, hd.h, hd.stride);
    }
    free(b);
    return r;
}
