// fake_host.c - for the PC harness (run.py): StrategyWiki faked (canned
// replies by URL, each arriving two frames later), the card faked in memory,
// the save folder in the output directory, and a fake GDO1 that logs pins.
// Every request is logged to stderr as "net: GET <url>", every card write as
// "card: <path> <bytes>", a pin as "pin: <game> line <n> <bytes>".
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_guide.h>
#include "../src/net.h"
#include "../src/files.h"
#include "../src/gd.h"
#include "../src/app.h"

// ---- StrategyWiki ----
static const char *SEARCH = "{\"query\":{\"pages\":[{\"title\":\"Kart Racer 2\",\"index\":2},{\"title\":\"Kart Racer/Items\",\"index\":1},{\"ns\":14,\"title\":\"Category:Kart Racer\",\"index\":3}]}}";
static const char *SUB = "{\"query\":{\"allpages\":[{\"title\":\"Kart Racer/Items\"},{\"title\":\"Kart Racer/Table of Contents\"},{\"title\":\"Kart Racer/Walkthrough\"}]}}";
static const char *TOC = "{\"query\":{\"pages\":[{\"title\":\"Kart Racer/Table of Contents\",\"revisions\":[{\"slots\":{\"main\":{\"content\":"
                         "\"* [[Kart Racer/Walkthrough|Walkthrough]]\\n* [[/Items]]\"}}}]}]}}";
static char page[8192];
static const char *extract_for(const char *url)
{
    const char *t = strstr(url, "titles=");
    const char *name = t && strstr(t, "Walkthrough") ? "Kart Racer/Walkthrough" : t && strstr(t, "Items") ? "Kart Racer/Items" : "Kart Racer";
    size_t n = (size_t)snprintf(page, sizeof page, "{\"query\":{\"pages\":[{\"title\":\"%s\",\"extract\":\"", name);
    if (!strcmp(name, "Kart Racer")) n += (size_t)snprintf(page + n, sizeof page - n, "Kart Racer is a racing game.\\n");
    else if (!strcmp(name, "Kart Racer/Items")) n += (size_t)snprintf(page + n, sizeof page - n, "\\n== Boosts ==\\nMushrooms go fast.\\n== Shells ==\\nGreen ones bounce.\\n");
    else for (int c = 1; c <= 4; c++) {
        n += (size_t)snprintf(page + n, sizeof page - n, "\\n== Cup %d ==\\n", c);
        for (int r = 1; r <= 4; r++)
            n += (size_t)snprintf(page + n, sizeof page - n, "=== Race %d ===\\nTake the inside line on every turn of race %d in cup %d, and keep a shell for the last lap.\\n", r, r, c);
    }
    snprintf(page + n, sizeof page - n, "\"}]}}");
    return page;
}

struct fake { int frames; const char *reply; };
static struct fake F;
int net_get(struct net_req *r, const char *url, int tag)
{
    if (r->busy) return -1;
    fprintf(stderr, "net: GET %s\n", url);
    F.frames = 2;
    F.reply = strstr(url, "generator=search") ? SEARCH : strstr(url, "list=allpages") ? SUB :
              strstr(url, "rvprop=content") ? TOC : strstr(url, "prop=extracts") ? extract_for(url) : "{}";
    r->tag = tag; r->busy = 1; r->status = 0; r->err = 0;
    return 0;
}
int net_poll(struct net_req *r)
{
    if (!r->busy) return 1;
    if (--F.frames > 0) return 0;
    size_t n = strlen(F.reply);
    if (n + 1 > r->cap) { r->buf = realloc(r->buf, n + 1); r->cap = n + 1; }
    memcpy(r->buf, F.reply, n + 1); r->n = n;
    r->status = 200; r->busy = 0;
    return 1;
}
void net_cancel(struct net_req *r) { r->busy = 0; }
void net_pump(void) { }

// ---- the card ----
static struct { char path[224]; char *data; size_t n; } card[16];
static int ncard;
static void card_put(const char *path, const char *data, size_t n)
{
    int i;
    for (i = 0; i < ncard && strcmp(card[i].path, path); i++) { }
    if (i == ncard) { if (ncard == 16) return; ncard++; }
    snprintf(card[i].path, sizeof card[i].path, "%s", path);
    free(card[i].data);
    card[i].data = malloc(n + 1); memcpy(card[i].data, data, n); card[i].data[n] = 0; card[i].n = n;
}
__attribute__((constructor)) static void card_init(void)
{
    static const char *mine = "Shortcuts\n=========\nOn the beach track, jump the dune after the second turn.\n\nRivals\n------\nBlue is fastest.\n";
    card_put("save:" GD_DIR "/org.test.kart/My notes.txt", mine, strlen(mine));
    card_put("save:" GD_DIR "/Doom/doom.txt", "# Doom\nShoot.\n", 14);
}
int files_scan(const char *id, const char *title, struct gd_entry *out, int max)
{
    int n = 0;
    for (int i = 0; i < ncard && n < max; i++) {
        char folder[128];
        const char *p = strstr(card[i].path, GD_DIR "/") + sizeof GD_DIR, *s = strchr(p, '/');
        snprintf(folder, sizeof folder, "%.*s", s ? (int)(s - p) : (int)strlen(p), p);
        if ((id[0] || title[0]) && !gd_match(folder, id, title)) continue;
        const char *name = strrchr(card[i].path, '/') + 1;
        snprintf(out[n].name, sizeof out[n].name, "%s", name);
        char *dot = strrchr(out[n].name, '.'); if (dot) *dot = 0;
        snprintf(out[n].path, sizeof out[n].path, "%s", card[i].path);
        out[n].kind = gd_kind(name);
        n++;
    }
    return n;
}
char *files_load(const char *path, size_t *n)
{
    for (int i = 0; i < ncard; i++)
        if (!strcmp(card[i].path, path)) { char *p = malloc(card[i].n + 1); memcpy(p, card[i].data, card[i].n + 1); if (n) *n = card[i].n; return p; }
    return 0;
}
int files_save(const char *dir, const char *name, const char *data, size_t n, char *out, size_t cap)
{
    char path[300];
    snprintf(path, sizeof path, "local:%s/%s", dir, name);
    snprintf(out, cap, "%s", path);
    fprintf(stderr, "card: %s %zu\n", path, n);
    card_put(path, data, n);
    if (getenv("HOST_DUMP")) { FILE *f = fopen(getenv("HOST_DUMP"), "wb"); if (f) { fwrite(data, 1, n, f); fclose(f); } }
    return 0;
}

// ---- the save folder (host.c has pin_save_write / pin_save_read) ----
char *save_load(const char *name)
{
    static char b[65536];
    int64_t n = pin_save_read(name, b, sizeof b - 1);
    if (n < 0) return 0;
    b[n] = 0;
    return strdup(b);
}
int save_store(const char *name, const char *data, size_t n) { return pin_save_write(name, data, n); }

// ---- GDO1 ----
static int g_game(struct pin_guide_game *o)
{
    if (getenv("HOST_NO_GAME")) return 0;
    memset(o, 0, sizeof *o);
    snprintf(o->id, sizeof o->id, "org.test.kart");
    snprintf(o->title, sizeof o->title, "Kart Racer");
    return 1;
}
static struct pin_guide_where pinned;
static int g_pin(const struct pin_guide_doc *d)
{
    fprintf(stderr, "pin: %s line %u %u \"%s\" / \"%s\"\n", d->game, d->line, d->len, d->title, d->credit);
    memset(&pinned, 0, sizeof pinned);
    snprintf(pinned.game, sizeof pinned.game, "%s", d->game);
    pinned.line = d->line; pinned.shown = 1;
    return 0;
}
static int g_unpin(void) { fprintf(stderr, "pin: off\n"); pinned.game[0] = 0; return 0; }
static int g_where(struct pin_guide_where *o) { if (!pinned.game[0]) return 0; *o = pinned; return 1; }
static const struct pin_guide_api api = { PIN_GUIDE_ABI, 0, sizeof api, 0, g_game, g_pin, g_unpin, g_where };
const struct pin_guide_api *guides_api(void) { return getenv("HOST_OLD_OS") ? 0 : &api; }
