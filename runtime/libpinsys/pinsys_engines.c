// pinsys_engines.c - libpinsys: the engine registry (PLATFORM_PLAN.md 6d).
// Installed engines and the formats they provide, the default engine per
// format (pinstant/system/engines.json), the formats installed games
// require, the marketplace lookup of engines for a format, and (6e) format
// kinds, system metadata + art, systems, and game tags (manifest + derived
// "emulated" / "native").
//
// Resolution rule (the kernel implements the same one at launch):
// games[cart] if available, then defaults[format] if that engine is installed and provides the format;
// else the installed engine with the smallest id (strcmp) providing it;
// none -> the game needs an engine.
//
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The Pinstant SDK authors

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pinsys.h>
#include <pinstant/pin_engine_choice.h>
#include "pinsys_int.h"

#define A (__pin_abi)
#define MAX_PROVIDES 16

uint32_t pinsys_apps_changed = 1;

struct prov {
    char format[33], name[32];
    int  api, n_ext, kind;
    char ext[PINSYS_MAX_EXTENSIONS][16];
    struct pinsys_system sys;
};
struct eng {
    char id[65], title[64], version_name[32];
    int  version, n_prov, n_tags, duo;
    char tags[PINSYS_MAX_TAGS][33];
    struct prov prov[MAX_PROVIDES];
};
// every installed app that is not an engine; format "" = native
struct game { char id[65], format[33], override[65]; int selected, n_tags, min_api; char tags[PINSYS_MAX_TAGS][33]; };

static struct eng *engs;
static int n_engs;
static struct game *games;
static int n_games;
static struct pinsys_format *fmts;
static int n_fmts;
static int *systems, n_systems;           // fmts[] indices of kind SYSTEM
static char (*needed)[33];
static int n_needed;
static uint32_t scanned_at;           // pinsys_apps_changed at the last scan (0 = never)
static uint32_t fmt_gen = 1, fmt_sig;

static int format_ok(const char *f)
{
    size_t n = strlen(f);
    if (!n || n > 32) return 0;
    for (; *f; f++)
        if (!((*f >= 'a' && *f <= 'z') || (*f >= '0' && *f <= '9') || *f == '-')) return 0;
    return 1;
}

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
    const uint8_t *b = p;
    for (size_t i = 0; i < n; i++) { h ^= b[i]; h *= 16777619u; }
    return h;
}

// ------------------------------------------------------------ manifests
static json_tok_t *parse_all(const char *js, size_t len, int *n)
{
    int max = (int)(len / 2) + 64;
    json_tok_t *t = malloc(sizeof *t * (size_t)max);
    *n = t ? json_parse(js, len, t, max) : -1;
    if (*n <= 0 || t[0].type != JSON_OBJ) { free(t); *n = -1; return 0; }
    return t;
}

static void read_provides(struct eng *e, const char *js, const json_tok_t *t, int n, int pa)
{
    for (int i = 0; i < t[pa].size && e->n_prov < MAX_PROVIDES; i++) {
        int o = json_arr_get(t, n, pa, i);
        struct prov *p = &e->prov[e->n_prov];
        memset(p, 0, sizeof *p);
        if (o < 0 || t[o].type != JSON_OBJ) continue;
        if (json_get_str(js, t, n, o, "format", p->format, sizeof p->format) < 0 || !format_ok(p->format)) continue;
        int dup = 0;
        for (int k = 0; k < e->n_prov; k++) dup |= !strcmp(e->prov[k].format, p->format);
        if (dup) continue;
        json_get_str(js, t, n, o, "name", p->name, sizeof p->name);
        int64_t v = 1;
        if (json_obj_get(js,t,n,o,"format_api")>=0 &&
            (json_get_int(js,t,n,o,"format_api",&v) || v<1 || v>0x7fffffff)) continue;
        p->api = (int)v;
        char kind[16] = "";
        json_get_str(js, t, n, o, "kind", kind, sizeof kind);
        p->kind = !strcmp(kind, "system") ? PINSYS_FORMAT_SYSTEM : PINSYS_FORMAT_RUNTIME;
        int so = p->kind == PINSYS_FORMAT_SYSTEM ? json_obj_get(js, t, n, o, "system") : -1;
        if (so >= 0 && t[so].type == JSON_OBJ) {
            static const char *const mk[PINSYS_SYS_ART] = { "icon", "hero", "logo", "card" };
            struct pinsys_system *y = &p->sys;
            json_get_str(js, t, n, so, "name", y->name, sizeof y->name);
            json_get_str(js, t, n, so, "maker", y->maker, sizeof y->maker);
            json_get_str(js, t, n, so, "description", y->description, sizeof y->description);
            if (!json_get_int(js, t, n, so, "year", &v)) y->year = (int)v;
            if (!json_get_int(js, t, n, so, "generation", &v)) y->generation = (int)v;
            int md = json_obj_get(js, t, n, so, "media");
            for (int k = 0; md >= 0 && t[md].type == JSON_OBJ && k < PINSYS_SYS_ART; k++) {
                char rel[128] = "";
                if (json_get_str(js, t, n, md, mk[k], rel, sizeof rel) == 0 && pinsys_path_ok(rel))
                    snprintf(y->media[k], sizeof y->media[k], PINSYS_GAMES "/%s/%s", e->id, rel);
            }
        }
        if (p->kind == PINSYS_FORMAT_SYSTEM && !p->sys.name[0]) snprintf(p->sys.name, sizeof p->sys.name, "%s", p->name[0] ? p->name : p->format);
        int xa = json_obj_get(js, t, n, o, "extensions");
        for (int k = 0; xa >= 0 && t[xa].type == JSON_ARR && k < t[xa].size && p->n_ext < PINSYS_MAX_EXTENSIONS; k++) {
            int x = json_arr_get(t, n, xa, k);
            if (x >= 0 && json_str(js, &t[x], p->ext[p->n_ext], sizeof p->ext[0]) > 0) p->n_ext++;
        }
        e->n_prov++;
    }
}

// manifest "tags" -> tags (valid, distinct, at most PINSYS_MAX_TAGS)
static int read_tags(const char *js, const json_tok_t *t, int n, char (*tags)[33])
{
    int ta = json_obj_get(js, t, n, 0, "tags"), k = 0;
    // A capability must survive a full tag list. Mirror the kernel's rule.
    int mv = json_obj_get(js, t, n, 0, "music_visualiser"), enabled = 0;
    if (mv >= 0) json_bool(js, &t[mv], &enabled);
    if (ta >= 0 && t[ta].type == JSON_ARR)
        for (int i = 0; i < t[ta].size && !enabled; i++) {
            int v = json_arr_get(t, n, ta, i);
            if (v >= 0 && json_streq(js, &t[v], "visualiser")) enabled = 1;
        }
    if (enabled) strcpy(tags[k++], "visualiser");
    for (int i = 0; ta >= 0 && t[ta].type == JSON_ARR && i < t[ta].size && k < PINSYS_MAX_TAGS; i++) {
        int x = json_arr_get(t, n, ta, i);
        char tag[40];
        if (x < 0 || json_str(js, &t[x], tag, sizeof tag) <= 0 || !format_ok(tag) ||
            !strcmp(tag, "emulated") || !strcmp(tag, "native"))          // derived, never from manifests
            continue;
        int dup = 0;
        for (int j = 0; j < k; j++) dup |= !strcmp(tags[j], tag);
        if (!dup) memcpy(tags[k++], tag, 33);
    }
    return k;
}

// One installed app's manifest -> engs[] / games[].
static void scan_one(const char *id)
{
    char p[160];
    size_t len;
    snprintf(p, sizeof p, PINSYS_GAMES "/%s/manifest.json", id);
    char *js = pinsys_read_file(PIN_ROOT_CARD, p, &len);
    if (!js) return;
    int n;
    json_tok_t *t = parse_all(js, len, &n);
    if (t) {
        char type[16] = "";
        json_get_str(js, t, n, 0, "type", type, sizeof type);
        if (!strcmp(type, "engine")) {
            int pa = json_obj_get(js, t, n, 0, "provides");
            void *q = pa >= 0 && t[pa].type == JSON_ARR ? realloc(engs, sizeof *engs * (size_t)(n_engs + 1)) : 0;
            if (q) {
                engs = q;
                struct eng *e = &engs[n_engs];
                memset(e, 0, sizeof *e);
                snprintf(e->id, sizeof e->id, "%s", id);
                json_get_str(js, t, n, 0, "title", e->title, sizeof e->title);
                if (!e->title[0]) snprintf(e->title, sizeof e->title, "%s", id);
                json_get_str(js, t, n, 0, "version_name", e->version_name, sizeof e->version_name);
                int64_t v = 0;
                json_get_int(js, t, n, 0, "version", &v);
                e->version = (int)v;
                read_provides(e, js, t, n, pa);
                e->n_tags = read_tags(js, t, n, e->tags);
                int duo = json_obj_get(js, t, n, 0, "duo");
                if (duo >= 0) json_bool(js, &t[duo], &e->duo);
                char entry[64] = "game.elf";
                if (json_get_str(js, t, n, 0, "entry", entry, sizeof entry)) strcpy(entry, "game.elf");
                snprintf(p, sizeof p, PINSYS_GAMES "/%s/%s", id, entry);
                struct pin_stat st;
                if (e->n_prov && (json_get_int(js, t, n, 0, "sdk_api", &v) || v == 1) &&
                    !A->fs_stat(PIN_ROOT_CARD, p, &st) && st.type == PIN_FT_FILE) n_engs++;
            }
        } else {
            int rq = json_obj_get(js, t, n, 0, "requires");
            char f[33] = "";
            if (rq < 0 || t[rq].type != JSON_OBJ || json_get_str(js, t, n, rq, "format", f, sizeof f) < 0 || !format_ok(f))
                f[0] = 0;
            void *q = realloc(games, sizeof *games * (size_t)(n_games + 1));
            if (q) {
                games = q;
                struct game *g = &games[n_games++];
                memset(g, 0, sizeof *g);
                snprintf(g->id, sizeof g->id, "%s", id);
                memcpy(g->format, f, sizeof f);
                int64_t api = 1;
                if (f[0] && json_obj_get(js,t,n,rq,"format_api")>=0 &&
                    (json_get_int(js,t,n,rq,"format_api",&api) || api<1 || api>0x7fffffff)) api = -1;
                g->min_api = (int)api;
                g->n_tags = read_tags(js, t, n, g->tags);
            }
        }
    }
    free(t);
    free(js);
}

// engines.json "defaults"[format] -> out ("" if none).
static void file_default(const char *js, const json_tok_t *t, int n, const char *format, char *out, size_t cap)
{
    out[0] = 0;
    if (!js) return;
    int d = json_obj_get(js, t, n, 0, "defaults");
    if (d < 0 || t[d].type != JSON_OBJ || json_get_str(js, t, n, d, format, out, cap) < 0) out[0] = 0;
}

static int cmp_str(const void *a, const void *b) { return strcmp(a, b); }
static int cmp_fmt(const void *a, const void *b)
{
    return strcmp(((const struct pinsys_format *)a)->format, ((const struct pinsys_format *)b)->format);
}

static const struct prov *eng_prov(const struct eng *e, const char *format)
{
    for (int i = 0; i < e->n_prov; i++) if (!strcmp(e->prov[i].format, format)) return &e->prov[i];
    return 0;
}

static int select_provider(const struct game *g, const char *def)
{
    int selected = -1;
    for (int k = 0; k < n_engs; k++) {
        const char *cur = selected < 0 ? 0 : engs[selected].id;
        const struct prov *p = eng_prov(&engs[k],g->format);
        if (p && g->min_api>0 && p->api>=g->min_api && pin_engine_prefer(engs[k].id, cur, g->override, def))
            selected = k;
    }
    return selected;
}

static void build_formats(void)
{
    size_t dlen = 0;
    char *djs = pinsys_read_file(PIN_ROOT_CARD, PINSYS_ENGINES_FILE, &dlen);
    int dn = 0;
    json_tok_t *dt = djs ? parse_all(djs, dlen, &dn) : 0;
    if (!dt) { free(djs); djs = 0; }

    // distinct formats provided by installed engines
    int cap = 0;
    for (int i = 0; i < n_engs; i++) cap += engs[i].n_prov;
    fmts = cap ? calloc((size_t)cap, sizeof *fmts) : 0;
    n_fmts = 0;
    for (int i = 0; fmts && i < n_engs; i++)
        for (int k = 0; k < engs[i].n_prov; k++) {
            int seen = 0;
            for (int j = 0; j < n_fmts && !seen; j++) seen = !strcmp(fmts[j].format, engs[i].prov[k].format);
            if (!seen) snprintf(fmts[n_fmts++].format, sizeof fmts[0].format, "%s", engs[i].prov[k].format);
        }
    if (n_fmts) qsort(fmts, (size_t)n_fmts, sizeof *fmts, cmp_fmt);

    // engines sorted by id (scan order is directory order)
    int *order = n_engs ? malloc(sizeof *order * (size_t)n_engs) : 0;
    for (int i = 0; order && i < n_engs; i++) order[i] = i;
    for (int i = 1; order && i < n_engs; i++)           // insertion sort, small n
        for (int j = i; j > 0 && strcmp(engs[order[j - 1]].id, engs[order[j]].id) > 0; j--) {
            int x = order[j]; order[j] = order[j - 1]; order[j - 1] = x;
        }

    for (int f = 0; f < n_fmts && order; f++) {
        struct pinsys_format *F = &fmts[f];
        char want[72];
        file_default(djs, dt, dn, F->format, want, sizeof want);
        int def = -1, first = -1;                      // engs[] indices
        for (int k = 0; k < n_engs; k++) {
            const struct eng *e = &engs[order[k]];
            if (!eng_prov(e, F->format)) continue;
            if (first < 0) first = order[k];
            if (want[0] && !strcmp(e->id, want)) def = order[k];
        }
        if (def < 0) def = first;
        // list: by id, the default always included
        for (int k = 0; k < n_engs; k++) {
            int ei = order[k];
            const struct eng *e = &engs[ei];
            const struct prov *p = eng_prov(e, F->format);
            if (!p) continue;
            int slot = F->n_engines;
            if (slot == PINSYS_MAX_FORMAT_ENGINES) {
                if (ei != def) continue;
                slot = PINSYS_MAX_FORMAT_ENGINES - 1;      // overwrite the last one
            } else F->n_engines++;
            struct pinsys_engine *o = &F->engines[slot];
            memset(o, 0, sizeof *o);
            snprintf(o->id, sizeof o->id, "%s", e->id);
            snprintf(o->name, sizeof o->name, "%s", e->title);
            snprintf(o->version_name, sizeof o->version_name, "%s", e->version_name);
            o->version = e->version;
            o->format_api = p->api;
            if (ei == def) {
                F->kind = p->kind;
                if (p->kind == PINSYS_FORMAT_SYSTEM) F->system = p->sys;
                F->default_engine = slot;
                snprintf(F->name, sizeof F->name, "%s", p->name[0] ? p->name : F->format);
                F->n_extensions = p->n_ext;
                memcpy(F->extensions, p->ext, sizeof F->extensions);
            }
        }
        for (int g = 0; g < n_games; g++) F->n_games += !strcmp(games[g].format, F->format);
    }
    // Keep the resolved provider on the cart. Do not depend on the size
    // of the format picker or on two engine titles being different.
    int overrides = dt ? json_obj_get(djs, dt, dn, 0, "games") : -1;
    for (int i = 0; i < n_games; i++) {
        struct game *g = &games[i];
        g->selected = -1;
        if (!g->format[0]) continue;
        if (overrides >= 0) json_get_str(djs, dt, dn, overrides, g->id, g->override, sizeof g->override);
        char def[72];
        file_default(djs, dt, dn, g->format, def, sizeof def);
        g->selected = select_provider(g, def);
    }
    free(order);
    free(dt);
    free(djs);

    // formats required by installed games that nothing provides
    n_needed = 0;
    needed = n_games ? malloc(sizeof *needed * (size_t)n_games) : 0;
    for (int g = 0; needed && g < n_games; g++) {
        if (!games[g].format[0]) continue;
        int dup = games[g].selected >= 0;
        for (int j = 0; j < n_needed && !dup; j++) dup = !strcmp(needed[j], games[g].format);
        if (!dup) memcpy(needed[n_needed++], games[g].format, 33);
    }
    if (n_needed) qsort(needed, (size_t)n_needed, sizeof *needed, cmp_str);

    n_systems = 0;
    systems = n_fmts ? malloc(sizeof *systems * (size_t)n_fmts) : 0;
    for (int f = 0; systems && f < n_fmts; f++) if (fmts[f].kind == PINSYS_FORMAT_SYSTEM) systems[n_systems++] = f;
}

void (*pinsys_formats_scan_tick)(void);   // libpinshell's rescan: draw on between games
int pinsys_formats_scan(void)
{
    free(engs); engs = 0; n_engs = 0;
    free(games); games = 0; n_games = 0;
    free(fmts); fmts = 0; n_fmts = 0;
    free(needed); needed = 0; n_needed = 0;
    free(systems); systems = 0; n_systems = 0;
    scanned_at = pinsys_apps_changed;

    int fd = A->fs_open(PIN_ROOT_CARD, PINSYS_GAMES, PIN_O_READ | PIN_O_DIRECTORY);
    if (fd >= 0) {
        struct pin_dirent e;
        char (*names)[65] = 0;
        int n = 0, cap = 0;
        while (A->fs_readdir(fd, &e) == 1) {
            size_t l = strlen(e.name);
            if (e.type != PIN_FT_DIR || !l || l > 64 || e.name[0] == '.') continue;
            if ((l > 4 && (!strcmp(e.name + l - 4, ".new") || !strcmp(e.name + l - 4, ".old"))) ||
                (l > 5 && !strcmp(e.name + l - 5, ".new2")))
                continue;
            if (n == cap) {
                cap = cap ? cap * 2 : 32;
                void *q = realloc(names, (size_t)cap * 65);
                if (!q) break;
                names = q;
            }
            memcpy(names[n++], e.name, l + 1);
        }
        A->fs_close(fd);
        for (int i = 0; i < n; i++) { scan_one(names[i]); if (pinsys_formats_scan_tick) pinsys_formats_scan_tick(); }
        free(names);
    }
    build_formats();

    uint32_t sig = 2166136261u;
    for (int f = 0; f < n_fmts; f++) sig = fnv(sig, &fmts[f], sizeof fmts[f]);
    for (int g = 0; g < n_games; g++) sig = fnv(sig, &games[g], sizeof games[g]);
    sig = fnv(sig, &n_fmts, sizeof n_fmts);
    sig = fnv(sig, &n_games, sizeof n_games);
    if (sig != fmt_sig) { fmt_sig = sig; fmt_gen++; }
    return n_fmts;
}

static void ensure(void)
{
    if (scanned_at != pinsys_apps_changed) pinsys_formats_scan();
}

uint32_t pinsys_formats_generation(void) { ensure(); return fmt_gen; }
int pinsys_format_count(void) { ensure(); return n_fmts; }

int pinsys_format_get(int i, struct pinsys_format *out)
{
    ensure();
    if (i < 0 || i >= n_fmts || !out) return PIN_E_INVAL;
    *out = fmts[i];
    return 0;
}

int pinsys_format_find(const char *format)
{
    if (scanned_at != pinsys_apps_changed) pinsys_formats_scan();
    for (int i = 0; format && i < n_fmts; i++) if (!strcmp(fmts[i].format, format)) return i;
    return -1;
}

const char *pinsys_engine_for(const char *format)
{
    int i = pinsys_format_find(format);
    return i < 0 ? 0 : fmts[i].engines[fmts[i].default_engine].id;
}

void pinsys_format_name(const char *format, char *out, size_t n)
{
    if (!out || !n) return;
    int i = pinsys_format_find(format);
    snprintf(out, n, "%s", i >= 0 ? fmts[i].name : format ? format : "");
}

int pinsys_game_format(const char *id, char *format, size_t n)
{
    ensure();
    if (format && n) format[0] = 0;
    if (!id || !id[0]) return PIN_E_INVAL;
    for (int g = 0; g < n_games; g++)
        if (!strcmp(games[g].id, id)) { if (format && n) snprintf(format, n, "%s", games[g].format); return 0; }
    char p[160];
    struct pin_stat st;
    snprintf(p, sizeof p, PINSYS_GAMES "/%s/manifest.json", id);
    return A->fs_stat(PIN_ROOT_CARD, p, &st) < 0 ? PIN_E_NOENT : 0;
}

int pinsys_game_needs_engine(const char *id)
{
    ensure();
    if (!id || !*id) return 0;
    for (int i=0; i<n_games; i++)
        if (!strcmp(games[i].id,id)) return games[i].format[0] && games[i].selected < 0;
    return 0;
}

int pinsys_needed_formats(char (*out)[33], int max)
{
    ensure();
    for (int i = 0; out && i < n_needed && i < max; i++) memcpy(out[i], needed[i], 33);
    return n_needed;
}

// ------------------------------------------------------------ systems and tags (6e)
int pinsys_system_count(void) { ensure(); return n_systems; }

int pinsys_engine_system(const char *format, const char *engine, struct pinsys_system *out)
{
    ensure();
    if (!format || !engine || !out) return PIN_E_INVAL;
    for (int i = 0; i < n_engs; i++) if (!strcmp(engs[i].id, engine)) {
        const struct prov *p = eng_prov(&engs[i], format);
        if (!p || p->kind != PINSYS_FORMAT_SYSTEM) break;
        *out = p->sys;
        return 0;
    }
    return PIN_E_NOENT;
}

int pinsys_system_get(int i, struct pinsys_format *out)
{
    ensure();
    if (i < 0 || i >= n_systems || !out) return PIN_E_INVAL;
    *out = fmts[systems[i]];
    return 0;
}

static const struct game *game_find(const char *id)
{
    for (int g = 0; id && g < n_games; g++) if (!strcmp(games[g].id, id)) return &games[g];
    return 0;
}

int pinsys_game_engine(const char *id, struct pinsys_engine *out, int *pinned, int *duo)
{
    ensure();
    const struct game *g = game_find(id);
    if (!g || g->selected < 0 || !out) return PIN_E_NOENT;
    const struct eng *e = &engs[g->selected];
    memset(out, 0, sizeof *out);
    snprintf(out->id, sizeof out->id, "%s", e->id);
    snprintf(out->name, sizeof out->name, "%s", e->title);
    snprintf(out->version_name, sizeof out->version_name, "%s", e->version_name);
    out->version = e->version;
    out->format_api = eng_prov(e, g->format)->api;
    if (pinned) *pinned = !strcmp(g->override, e->id);
    if (duo) *duo = e->duo;
    return 0;
}

// derived tag of a game: "emulated", "native" or 0 (runtime format / no engine)
static const char *derived_tag(const struct game *g)
{
    if (!g->format[0]) return "native";
    int f = pinsys_format_find(g->format);
    return f >= 0 && fmts[f].kind == PINSYS_FORMAT_SYSTEM ? "emulated" : 0;
}

static int has_tag(const struct game *g, const char *tag)
{
    const char *d = derived_tag(g);
    if (d && !strcmp(d, tag)) return 1;
    for (int k = 0; k < g->n_tags; k++) if (!strcmp(g->tags[k], tag)) return 1;
    return 0;
}

int pinsys_game_tags(const char *id, char (*out)[33], int max)
{
    ensure();
    const struct game *g = game_find(id);
    int n = 0;
    if (g) {
        for (int k = 0; k < g->n_tags; k++, n++) if (out && n < max) memcpy(out[n], g->tags[k], 33);
        const char *d = derived_tag(g);
        if (d) { if (out && n < max) snprintf(out[n], 33, "%s", d); n++; }
        return n;
    }
    for (int e = 0; id && e < n_engs; e++)
        if (!strcmp(engs[e].id, id)) {
            for (int k = 0; k < engs[e].n_tags; k++, n++) if (out && n < max) memcpy(out[n], engs[e].tags[k], 33);
            return n;
        }
    return PIN_E_NOENT;
}

static int cmp_id(const void *a, const void *b) { return strcmp(a, b); }

int pinsys_games_filter(const char *system_format, const char *tag, char (*ids)[65], int max)
{
    ensure();
    int n = 0;
    for (int g = 0; g < n_games; g++) {
        if (system_format && system_format[0] && strcmp(games[g].format, system_format)) continue;
        if (tag && tag[0] && !has_tag(&games[g], tag)) continue;
        if (ids && n < max) memcpy(ids[n], games[g].id, 65);
        n++;
    }
    if (ids) qsort(ids, (size_t)(n < max ? n : max), sizeof *ids, cmp_id);
    return n;
}

int pinsys_tags(char (*out)[33], int max)
{
    ensure();
    char (*all)[33] = 0;
    int n = 0, cap = 0;
    for (int g = 0; g < n_games; g++) {
        const char *d = derived_tag(&games[g]);
        for (int k = -1; k < games[g].n_tags; k++) {
            const char *tg = k < 0 ? d : games[g].tags[k];
            if (!tg) continue;
            int dup = 0;
            for (int j = 0; j < n && !dup; j++) dup = !strcmp(all[j], tg);
            if (dup) continue;
            if (n == cap) {
                cap = cap ? cap * 2 : 16;
                void *q = realloc(all, sizeof *all * (size_t)cap);
                if (!q) break;
                all = q;
            }
            snprintf(all[n++], 33, "%s", tg);
        }
    }
    if (n) qsort(all, (size_t)n, sizeof *all, cmp_str);
    for (int i = 0; out && i < n && i < max; i++) memcpy(out[i], all[i], 33);
    free(all);
    return n;
}

// ------------------------------------------------------------ set default
static int set_engine(const char *game, const char *format, const char *engine_id)
{
    const char *section = game ? "games" : "defaults";
    const char *target = game ? game : format;
    if (!format || !format_ok(format)) return pinsys_fail(PIN_E_INVAL, "bad format id");
    if (engine_id && engine_id[0]) {
        ensure();   // invalidated by installation and removal
        int i = pinsys_format_find(format), ok = 0;
        const struct game *g = game ? game_find(game) : NULL;
        for (int k = 0; i >= 0 && k < n_engs && !ok; k++) {
            const struct prov *p = eng_prov(&engs[k], format);
            ok = !strcmp(engs[k].id,engine_id) && p && (!g || (g->min_api>0 && p->api>=g->min_api));
        }
        if (!ok) return pinsys_fail(PIN_E_NOENT, "%s is not an installed engine for %s", engine_id, format);
    }
    size_t len = 0;
    char *js = pinsys_read_file(PIN_ROOT_CARD, PINSYS_ENGINES_FILE, &len);
    int nt = 0;
    json_tok_t *t = js ? parse_all(js, len, &nt) : 0;
    if (js && (!t || t[0].type != JSON_OBJ)) {
        free(t); free(js);
        return pinsys_fail(PIN_E_INVAL, "invalid engines.json");
    }
    size_t cap = len + 256, o = 0;
    char *out = malloc(cap), esc[160];
    if (!out) { free(t); free(js); return PIN_E_NOMEM; }
#define OUT(...) do { int k_ = snprintf(out + o, cap - o, __VA_ARGS__); if (k_ > 0) o += (size_t)k_ < cap - o ? (size_t)k_ : cap - o - 1; } while (0)
    OUT("{");
    int first = 1, defs = -1;
    for (int i = 1, m = 0; t && m < t[0].size && i < nt; m++) {      // other members kept as they are
        int key = i, val = i + 1, next = json_next(t, nt, val);
        if (json_streq(js, &t[key], section)) defs = val;
        else {
            int ks = t[key].start - 1, ve = t[val].end + (t[val].type == JSON_STR ? 1 : 0);
            OUT("%s%.*s", first ? "" : ",", ve - ks, js + ks);
            first = 0;
        }
        i = next;
    }
    OUT("%s\"%s\":{", first ? "" : ",", section);
    int f2 = 1;
    if (defs >= 0 && t[defs].type == JSON_OBJ)
        for (int i = defs + 1, m = 0; m < t[defs].size && i < nt; m++) {
            int key = i, val = i + 1;
            char k[72], v[72];
            if (json_str(js, &t[key], k, sizeof k) > 0 && strcmp(k, target) && (game || format_ok(k)) &&
                json_str(js, &t[val], v, sizeof v) > 0) {
                json_escape(esc, sizeof esc, k);
                OUT("%s%s:", f2 ? "" : ",", esc);
                json_escape(esc, sizeof esc, v);
                OUT("%s", esc);
                f2 = 0;
            }
            i = json_next(t, nt, val);
        }
    if (engine_id && engine_id[0]) {
        json_escape(esc, sizeof esc, target);
        OUT("%s%s:", f2 ? "" : ",", esc);
        json_escape(esc, sizeof esc, engine_id);
        OUT("%s", esc);
    }
    OUT("}}\n");
#undef OUT
    int r = o < cap - 1 ? pinsys_card_write(PINSYS_ENGINES_FILE, out, o) : PIN_E_NOMEM;
    free(out);
    free(t);
    free(js);
    if (r < 0) return pinsys_fail(r, "cannot write " PINSYS_ENGINES_FILE);
    if (game) {
        // Only this cart changed. Do not read hundreds of manifests from
        // the card on the input thread. Installer changes still rescan.
        const char *def = pinsys_engine_for(format);
        for (int i = 0; i < n_games; i++) if (!strcmp(games[i].id, game)) {
            struct game *g = &games[i];
            snprintf(g->override, sizeof g->override, "%s", engine_id ? engine_id : "");
            g->selected = select_provider(g, def ? def : "");
            fmt_gen++;
            break;
        }
    } else pinsys_formats_scan();
    return 0;
}

// ------------------------------------------------------------ marketplace
int pinsys_store_engines_parse(const char *js, size_t len, const char *format, struct pinsys_store_engine *out, int max)
{
    int n;
    json_tok_t *t = parse_all(js, len, &n);
    if (!t) {                                          // a bare array is fine too
        int mx = (int)(len / 2) + 64;
        t = malloc(sizeof *t * (size_t)mx);
        n = t ? json_parse(js, len, t, mx) : -1;
        if (n <= 0 || t[0].type != JSON_ARR) { free(t); return PINSYS_E_FORMAT; }
    }
    int a = t[0].type == JSON_ARR ? 0 : json_obj_get(js, t, n, 0, "games");
    int cnt = 0;
    for (int i = 0; a >= 0 && t[a].type == JSON_ARR && i < t[a].size; i++) {
        int o = json_arr_get(t, n, a, i);
        char type[16] = "", id[72] = "";
        if (o < 0 || t[o].type != JSON_OBJ) continue;
        if (json_get_str(js, t, n, o, "type", type, sizeof type) < 0 || strcmp(type, "engine")) continue;
        if (json_get_str(js, t, n, o, "id", id, sizeof id) < 0 || !id[0] || strlen(id) > 64) continue;
        int pa = json_obj_get(js, t, n, o, "provides"), pi = -1;
        for (int k = 0; pa >= 0 && t[pa].type == JSON_ARR && k < t[pa].size && pi < 0; k++) {
            int e = json_arr_get(t, n, pa, k);
            char f[40] = "";
            if (e >= 0 && t[e].type == JSON_OBJ && json_get_str(js, t, n, e, "format", f, sizeof f) == 0 && !strcmp(f, format)) pi = e;
        }
        if (pi < 0) continue;
        if (out && cnt < max) {
            struct pinsys_store_engine *s = &out[cnt];
            memset(s, 0, sizeof *s);
            snprintf(s->id, sizeof s->id, "%s", id);
            json_get_str(js, t, n, o, "title", s->title, sizeof s->title);
            if (!s->title[0]) snprintf(s->title, sizeof s->title, "%s", id);
            json_get_str(js, t, n, o, "version_name", s->version_name, sizeof s->version_name);
            int64_t v = 0;
            json_get_int(js, t, n, o, "latest_version", &v);
            s->latest_version = (int)v;
            json_get_str(js, t, n, pi, "name", s->format_name, sizeof s->format_name);
        }
        cnt++;
    }
    free(t);
    return cnt;
}

int pinsys_store_engines_for(const char *format, struct pinsys_store_engine *out, int max)
{
    if (!format || !format_ok(format)) return pinsys_fail(PIN_E_INVAL, "bad format id");
    char path[160], *js = 0;
    size_t len = 0;
    snprintf(path, sizeof path, "/api/v1/games?type=engine&format=%s&per_page=100", format);
    int st = pinsys_api("GET", path, 0, 0, &js, &len);
    if (st != 200) { free(js); return st < 0 ? st : pinsys_fail(PINSYS_E_STATUS, "engines for %s: HTTP %d", format, st); }
    int r = pinsys_store_engines_parse(js, len, format, out, max);
    free(js);
    return r < 0 ? pinsys_fail(r, "engines for %s: bad JSON", format) : r;
}

int pinsys_format_set_default(const char *format, const char *engine_id)
{
    return set_engine(0, format, engine_id);
}

int pinsys_game_set_engine(const char *id, const char *engine_id)
{
    ensure();
    const struct game *g = game_find(id);
    if (!g || !g->format[0]) return PIN_E_NOENT;
    // Keep argument storage independent of the engine registry.
    char format[33], game[65];
    snprintf(format, sizeof format, "%s", g->format);
    snprintf(game, sizeof game, "%s", g->id);
    return set_engine(game, format, engine_id);
}
