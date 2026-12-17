// ui.c - Guides' window over the mini-dash: guides for the game underneath
// (your own files on the card, and StrategyWiki), a reader with sections,
// and pinning a guide over the game (the OS draws it while you play).
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_hints.h>
#include <pinstant/pin_micro.h>
#include <pinstant/pin_guide.h>
#include <pinstant/pin_osk.h>
#include "gd.h"
#include "gtext.h"
#include "files.h"
#include "net.h"
#include "app.h"

#define W 760
#define H 560
#define PAD 32
#define ROW 52
#define GAP_US 300000ull                 /* between API requests: one at a time, unhurried */
#define PAGES_MAX 60
#define LINES_MAX 32768

enum { P_HOME, P_RESULTS, P_FETCH, P_READ, P_SECTIONS, P_SEARCH };
enum { ID_LIST = 10, ID_QUERY, ID_GO };
enum { T_SEARCH = 1, T_SUB, T_TOC, T_PAGE };
enum { R_ENTRY, R_FIND, R_SEARCH, R_UNPIN };

static struct ui {
    const struct pin_guide_api *api;
    struct pin_guide_game game;
    int have_game, page, sel, top, leave;
    char msg[160];
    uint64_t msg_until;
    /* home */
    struct gd_entry ent[GD_ENTRIES];
    int nent;
    int rk[GD_ENTRIES + 4], rn;              /* row kinds (R_*) and entries */
    char rows[GD_ENTRIES + 4][128];
    int pinned;
    char pinned_path[224];
    /* search and download */
    char query[64];
    char res[12][GD_TITLE];
    int nres, searched;
    struct net_req req;
    uint64_t next_at;
    char root[GD_TITLE];
    char sub[200][GD_TITLE], toc[200][GD_TITLE], order[PAGES_MAX][GD_TITLE];
    int nsub, ntoc, norder, got;
    struct gd_buf dl;
    /* reader */
    char *file;                              /* the file as loaded (or converted) */
    const char *body;
    size_t blen;
    struct gd_buf conv;
    struct gd_meta meta;
    char path[224], title[GD_TITLE], credit[PIN_GUIDE_CREDIT];
    uint32_t *off;
    struct guide_text g;
    struct guide_pos pos;
    int nsect, *sect;                        /* section lines */
    /* reading positions */
    char *posdb;
} U;

static void say(const char *m) { snprintf(U.msg, sizeof U.msg, "%s", m); U.msg_until = pin_time_us() + 4000000; }
static uint32_t col(struct pui *u, int c) { return u->t->color[c]; }
// The console's control hints (pin_hints.h): glyphs for the controller in use.
static void hint_row(struct pui *u, const struct pin_hint *h, int n)
{
    pui_list_hint_bar(u, ID_LIST, W / 2, H - 25, h, n, PUI_HINTS_CENTRE);
}
#define HINTS(u, ...) do { static const struct pin_hint h_[] = { __VA_ARGS__ }; \
                           hint_row(u, h_, (int)(sizeof h_ / sizeof h_[0])); } while (0)
#define H_OK(l)   { PIN_HINT_CONFIRM, l, 0 }
#define H_BACK(l) { PIN_HINT_BACK, l, 0 }

// ------------------------------------------------------------------ positions
static void pos_key(char *k, size_t cap, const char *path) { snprintf(k, cap, "%s|%s", U.have_game ? U.game.id : "-", path); }
static long pos_get(const char *path) { char k[320]; pos_key(k, sizeof k, path); return U.posdb ? gd_pos_get(U.posdb, k) : -1; }
static void pos_set(const char *path, long line)
{
    char k[320];
    struct gd_buf b = { 0 };
    pos_key(k, sizeof k, path);
    gd_pos_set(&b, U.posdb ? U.posdb : "", k, line);
    if (b.p) { save_store("positions.txt", b.p, b.n); free(U.posdb); U.posdb = b.p; }
}

// ------------------------------------------------------------------ home
static void scan(void)
{
    U.nent = files_scan(U.have_game ? U.game.id : "", U.have_game ? U.game.title : "", U.ent, GD_ENTRIES);
    U.rn = 0;
    for (int i = 0; i < U.nent; i++) {
        int pinned = U.pinned && !strcmp(U.ent[i].path, U.pinned_path);
        snprintf(U.rows[U.rn], sizeof U.rows[0], "%s%s", U.ent[i].name, pinned ? "   (pinned over the game)" : "");
        U.rk[U.rn++] = R_ENTRY;
    }
    if (U.have_game) { snprintf(U.rows[U.rn], sizeof U.rows[0], "Find on StrategyWiki: %s", U.game.title); U.rk[U.rn++] = R_FIND; }
    snprintf(U.rows[U.rn], sizeof U.rows[0], "Search StrategyWiki for another name..."); U.rk[U.rn++] = R_SEARCH;
    if (U.pinned) { snprintf(U.rows[U.rn], sizeof U.rows[0], "Take the guide off the game"); U.rk[U.rn++] = R_UNPIN; }
}

static void search(const char *q)
{
    char url[600];
    gd_url_search(url, sizeof url, q);
    net_cancel(&U.req);
    U.nres = 0; U.searched = 0; U.sel = 0; U.top = 0;
    if (net_get(&U.req, url, T_SEARCH)) say("Can't reach StrategyWiki (is the network up?)");
    U.page = P_RESULTS;
}

// ------------------------------------------------------------------ reader
static int cw[128];
static int width_of(const char *s, int n)
{
    int w = 0;
    for (int i = 0; i < n; i++) w += cw[(unsigned char)s[i] & 127];
    return w;
}
static int text_w(void) { return W - 2 * PAD - 28 - 16; }

static void close_doc(void)
{
    free(U.file); U.file = 0;
    gd_buf_free(&U.conv);
    free(U.off); U.off = 0;
    free(U.sect); U.sect = 0;
    memset(&U.g, 0, sizeof U.g);
}

static int open_doc(const char *path, int kind, const char *name)
{
    close_doc();
    size_t n = 0;
    U.file = files_load(path, &n);
    if (!U.file) { say("Can't read that file"); return -1; }
    size_t at = gd_meta_parse(U.file, n, &U.meta);
    if (at) { U.body = U.file + at; U.blen = n - at; }        // ours: already in the guide format
    else {
        gd_convert(&U.conv, kind, U.file, n);
        if (U.conv.full) say("Long file: the end is cut off");
        U.body = U.conv.p ? U.conv.p : ""; U.blen = U.conv.n;
    }
    if (U.blen > GD_TEXT_MAX) U.blen = GD_TEXT_MAX;
    snprintf(U.path, sizeof U.path, "%s", path);
    snprintf(U.title, sizeof U.title, "%s", U.meta.title[0] ? U.meta.title : name);
    if (U.meta.source[0]) {
        char c[PIN_GUIDE_CREDIT];
        gd_credit(c, sizeof c, &U.meta);
        snprintf(U.credit, sizeof U.credit, "%s, %s", U.meta.authors[0] ? U.meta.authors : "StrategyWiki", c);
    } else {
        const char *rel = strstr(path, GD_DIR "/");
        snprintf(U.credit, sizeof U.credit, "Your file: %s", rel ? rel + sizeof GD_DIR : path);
    }
    U.off = malloc(sizeof *U.off * LINES_MAX);
    if (!U.off) { close_doc(); say("Out of memory"); return -1; }
    U.g.t = U.body; U.g.len = (uint32_t)U.blen; U.g.off = U.off;
    U.g.n = guide_index(U.body, (uint32_t)U.blen, U.off, LINES_MAX);
    U.nsect = 0;
    U.sect = malloc(sizeof *U.sect * 512);
    for (uint32_t i = 0; U.sect && i < U.g.n && U.nsect < 512; i++) {
        const char *s; int l;
        if (guide_line(&U.g, i, &s, &l) == GT_SECTION) U.sect[U.nsect++] = (int)i;
    }
    long p = pos_get(path);
    U.pos.line = p > 0 && (uint32_t)p < U.g.n ? (uint32_t)p : 0;
    U.pos.row = 0;
    U.page = P_READ;
    return 0;
}

static void leave_reader(void)
{
    pos_set(U.path, (long)U.pos.line);
    close_doc();
    scan();
    U.page = P_HOME;
}

static void pin_it(void)
{
    if (!U.api) { say("This system can't show guides over games yet (it needs OS 7)"); return; }
    if (!U.have_game) { say("Start a game first, then open Guides from its mini-dash"); return; }
    struct pin_guide_doc d;
    memset(&d, 0, sizeof d);
    d.size = sizeof d;
    d.game = U.game.id; d.title = U.title; d.credit = U.credit;
    d.text = U.body; d.len = (uint32_t)U.blen; d.line = U.pos.line;
    int r = U.api->pin(&d);
    if (r) { say("The system wouldn't take the guide"); return; }
    char b[300];
    int n = snprintf(b, sizeof b, "%s\t%s\n", U.game.id, U.path);
    save_store("pinned.txt", b, (size_t)n);
    pos_set(U.path, (long)U.pos.line);
    U.leave = 1;                                     // back to the mini-dash: close it and play
}

// ------------------------------------------------------------------ download
static void fetch_start(const char *root)
{
    char url[600];
    snprintf(U.root, sizeof U.root, "%s", root);
    gd_buf_free(&U.dl);
    U.nsub = U.ntoc = U.norder = U.got = 0;
    gd_url_subpages(url, sizeof url, root);
    net_cancel(&U.req);
    if (net_get(&U.req, url, T_SUB)) { say("Can't reach StrategyWiki"); return; }
    U.page = P_FETCH;
}

static void fetch_page(int i)
{
    char url[600];
    gd_url_extract(url, sizeof url, U.order[i]);
    if (net_get(&U.req, url, T_PAGE)) { say("Download stopped: the network went away"); U.page = P_RESULTS; }
}

static void fetch_finish(void)
{
    struct gd_buf f = { 0 };
    struct gd_meta m;
    memset(&m, 0, sizeof m);
    snprintf(m.title, sizeof m.title, "%s", U.root);
    gd_wiki_url(m.source, sizeof m.source, U.root);
    snprintf(m.licence, sizeof m.licence, "CC BY-SA 4.0");
    snprintf(m.authors, sizeof m.authors, "StrategyWiki contributors");
    gd_meta_write(&f, &m);
    if (U.dl.p) gd_add(&f, U.dl.p, U.dl.n);
    if (U.dl.full || U.got < U.norder) gd_adds(&f, "\n(The rest of this guide was too long to keep here: read it at the source.)\n");
    gd_adds(&f, "\n# About this guide\nFrom StrategyWiki (strategywiki.org), written by its contributors, under the Creative Commons "
                "Attribution-ShareAlike 4.0 licence (creativecommons.org/licenses/by-sa/4.0). Converted to plain text; "
                "pictures and tables left out.\n");
    char dir[200], name[128], norm[80];
    gd_norm(norm, sizeof norm, U.have_game ? U.game.id : U.root);
    snprintf(dir, sizeof dir, GD_DIR "/%s", U.have_game ? U.game.id : norm);
    gd_file_name(norm, sizeof norm, U.root);
    snprintf(name, sizeof name, "%s (StrategyWiki).txt", norm);
    char path[224];
    int r = f.p ? files_save(dir, name, f.p, f.n, path, sizeof path) : -1;
    gd_buf_free(&f);
    gd_buf_free(&U.dl);
    if (r) { say("Couldn't save it"); U.page = P_RESULTS; return; }
    if (open_doc(path, 1, U.root) == 0) say("Saved: it works offline from now on");
}

static void net_frame(void)
{
    if (!U.req.busy) return;
    net_pump();
    if (!net_poll(&U.req)) return;
    struct net_req *r = &U.req;
    if (r->err || r->status != 200) {
        say(r->err ? "Can't reach StrategyWiki right now" : "StrategyWiki said no; try again later");
        if (U.page == P_FETCH) U.page = P_RESULTS;
        U.searched = 1;
        return;
    }
    U.next_at = pin_time_us() + GAP_US;
    switch (r->tag) {
    case T_SEARCH:
        U.nres = gd_parse_search(r->buf, r->n, U.res, 12);
        if (U.nres < 0) U.nres = 0;
        {   // the name that matches what we searched for first
            char q[96], t[96];
            gd_norm(q, sizeof q, U.query);
            for (int i = 1; i < U.nres; i++) {
                gd_norm(t, sizeof t, U.res[i]);
                if (!strcmp(t, q)) { char x[GD_TITLE]; memcpy(x, U.res[i], GD_TITLE); memmove(U.res[1], U.res[0], (size_t)i * GD_TITLE); memcpy(U.res[0], x, GD_TITLE); }
            }
        }
        U.searched = 1;
        break;
    case T_SUB: {
        U.nsub = gd_parse_subpages(r->buf, r->n, U.sub, 200);
        if (U.nsub < 0) U.nsub = 0;
        char toc[GD_TITLE + 24];
        snprintf(toc, sizeof toc, "%s/Table of Contents", U.root);
        int has = 0;
        for (int i = 0; i < U.nsub; i++) if (!strcmp(U.sub[i], toc)) has = 1;
        if (has) { r->tag = 0; U.ntoc = -1; break; }      // next: the table of contents
        U.norder = gd_order(U.root, U.sub, U.nsub, U.toc, 0, U.order, PAGES_MAX);
        break;
    }
    case T_TOC: {
        char *wt = gd_parse_wikitext(r->buf, r->n);
        U.ntoc = wt ? gd_wiki_links(wt, U.root, U.toc, 200) : 0;
        free(wt);
        U.norder = gd_order(U.root, U.sub, U.nsub, U.toc, U.ntoc, U.order, PAGES_MAX);
        break;
    }
    case T_PAGE: {
        char t[GD_TITLE];
        char *ex = gd_parse_extract(r->buf, r->n, t, sizeof t);
        if (ex) {
            const char *label = 0;
            size_t rl = strlen(U.root);
            if (U.norder > 1) label = !strncmp(U.order[U.got], U.root, rl) && U.order[U.got][rl] == '/' ? U.order[U.got] + rl + 1 : "Introduction";
            gd_from_extract(&U.dl, label, ex, strlen(ex));
            free(ex);
        }
        U.got++;
        break;
    }
    }
}

// The download's next step, when the last request is done and the gap is over.
static void fetch_step(void)
{
    if (U.page != P_FETCH || U.req.busy || pin_time_us() < U.next_at) return;
    char url[600];
    if (U.ntoc < 0) {
        char toc[GD_TITLE + 24];
        snprintf(toc, sizeof toc, "%s/Table of Contents", U.root);
        gd_url_wikitext(url, sizeof url, toc);
        U.ntoc = 0;
        if (net_get(&U.req, url, T_TOC)) { say("Download stopped: the network went away"); U.page = P_RESULTS; }
        return;
    }
    if (!U.norder) return;
    if (U.got < U.norder && !U.dl.full) { fetch_page(U.got); return; }
    fetch_finish();
}

// ------------------------------------------------------------------ pages
static void draw_home(struct pui *u, int y)
{
    char t[160];
    if (U.have_game) snprintf(t, sizeof t, "Guides for %s", U.game.title[0] ? U.game.title : U.game.id);
    else snprintf(t, sizeof t, "Your guides (no game is running)");
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 24, t, col(u, PUI_C_TEXT));
    pui_text(u->c, PUI_FONT_CAPTION, PAD, y + 50, "Your own .txt .md .html: guides/<game>/ in this app's saves", col(u, PUI_C_TEXT_DIM));
    y += 66;
    const char *items[GD_ENTRIES + 4];
    for (int i = 0; i < U.rn; i++) items[i] = U.rows[i];
    int a = pui_list(u, ID_LIST, PAD, y, W - 2 * PAD, H - y - 70, ROW, items, U.rn, &U.sel, &U.top);
    if (a >= 0) {
        int k = U.rk[a];
        if (k == R_ENTRY) open_doc(U.ent[a].path, U.ent[a].kind, U.ent[a].name);
        else if (k == R_FIND) { snprintf(U.query, sizeof U.query, "%s", U.game.title); search(U.query); }
        else if (k == R_SEARCH) { U.page = P_SEARCH; pui_text_field_activate(ID_QUERY); }
        else if (k == R_UNPIN && U.api) {
            struct pin_guide_where w;
            if (U.api->where(&w) == 1 && U.pinned_path[0]) pos_set(U.pinned_path, (long)w.line);
            U.api->unpin(); U.pinned = 0; say("The guide is off the game"); scan(); U.sel = 0;
        }
    }
    HINTS(u, H_OK("Open"), H_BACK("Close"));
}

static void draw_results(struct pui *u, int y)
{
    char t[160];
    snprintf(t, sizeof t, "StrategyWiki: \"%s\"", U.query);
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 24, t, col(u, PUI_C_TEXT));
    pui_text(u->c, PUI_FONT_CAPTION, PAD, y + 50, "Guides by StrategyWiki's contributors, CC BY-SA 4.0. A downloads and keeps one on the card.", col(u, PUI_C_TEXT_DIM));
    y += 66;
    if (!U.searched) { pui_text_center(u->c, PUI_FONT_BODY, 0, y + 40, W, 40, "Searching...", col(u, PUI_C_TEXT_DIM)); HINTS(u, H_BACK("Back")); return; }
    if (!U.nres) { pui_text_center(u->c, PUI_FONT_BODY, 0, y + 40, W, 40, "No guides found", col(u, PUI_C_TEXT)); HINTS(u, H_BACK("Back")); return; }
    const char *items[12];
    for (int i = 0; i < U.nres; i++) items[i] = U.res[i];
    int a = pui_list(u, ID_LIST, PAD, y, W - 2 * PAD, H - y - 70, ROW, items, U.nres, &U.sel, &U.top);
    if (a >= 0) fetch_start(U.res[a]);
    HINTS(u, H_OK("Download"), H_BACK("Back"));
}

static void draw_fetch(struct pui *u, int y)
{
    char t[200];
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 24, U.root, col(u, PUI_C_TEXT));
    if (!U.norder) snprintf(t, sizeof t, "Finding its pages...");
    else snprintf(t, sizeof t, "Downloading page %d of %d", U.got + 1 > U.norder ? U.norder : U.got + 1, U.norder);
    pui_text_center(u->c, PUI_FONT_BODY, 0, y + 120, W, 40, t, col(u, PUI_C_TEXT));
    if (U.norder) {
        int bw = W - 4 * PAD, fill = bw * U.got / U.norder;
        pui_rrect(u->c, 2 * PAD, y + 180, bw, 12, 6, col(u, PUI_C_SURFACE));
        if (fill > 0) pui_rrect(u->c, 2 * PAD, y + 180, fill, 12, 6, col(u, PUI_C_ACCENT));
    }
    pui_text_center(u->c, PUI_FONT_CAPTION, 0, y + 220, W, 30, "One page at a time, to be kind to the wiki", col(u, PUI_C_TEXT_DIM));
    HINTS(u, H_BACK("Stop"));
}

static void draw_read(struct pui *u, int y)
{
    static int st[GUIDE_ROWS_MAX], ln[GUIDE_ROWS_MAX];
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 22, U.title, col(u, PUI_C_TEXT));
    int si, sc, at = guide_section_of(&U.g, U.pos.line, &si, &sc);
    char t[200];
    if (at >= 0) { const char *s; int n; guide_line(&U.g, (uint32_t)at, &s, &n); snprintf(t, sizeof t, "%d of %d: %.*s", si + 1, sc, n > 120 ? 120 : n, s); }
    else snprintf(t, sizeof t, sc ? "Start (%d sections)" : "Start", sc);
    pui_text(u->c, PUI_FONT_CAPTION, PAD, y + 46, t, col(u, PUI_C_TEXT_DIM));
    y += 58;
    int bottom = H - 76, box = bottom - y;
    pui_rrect(u->c, PAD, y, W - 2 * PAD, box, (int)u->t->radius, col(u, PUI_C_SURFACE));
    struct pui_canvas save = *u->c;
    pui_clip(u->c, PAD + 4, y + 4, W - 2 * PAD - 8, box - 8);
    int lh = pui_font_line(PUI_FONT_BODY) + 4, yy = y + 12, asc = pui_font_ascent(PUI_FONT_BODY);
    uint32_t line = U.pos.line;
    int first = U.pos.row;
    char row[400];
    while (line < U.g.n && yy + lh <= bottom - 6) {
        const char *s; int n;
        int kind = guide_line(&U.g, line, &s, &n);
        int rows = guide_wrap(&U.g, line, text_w(), width_of, st, ln);
        uint32_t c = kind == GT_SECTION ? col(u, PUI_C_ACCENT_HI) : kind == GT_SUB ? col(u, PUI_C_INFO) : col(u, PUI_C_TEXT);
        for (int r = first; r < rows && yy + lh <= bottom - 6; r++) {
            int l = ln[r] < (int)sizeof row - 1 ? ln[r] : (int)sizeof row - 1;
            memcpy(row, s + st[r], (size_t)l); row[l] = 0;
            pui_text(u->c, PUI_FONT_BODY, PAD + 16, yy + asc, row, c);
            yy += lh;
        }
        first = 0; line++;
    }
    u->c->cx0 = save.cx0; u->c->cy0 = save.cy0; u->c->cx1 = save.cx1; u->c->cy1 = save.cy1;
    if (U.g.n > 1) {                                       // where we are
        int th = box / 10 < 20 ? 20 : box / 10, ty = y + 6 + (int)((int64_t)(box - 12 - th) * U.pos.line / (U.g.n - 1));
        pui_rrect(u->c, W - PAD - 12, ty, 5, th, 2, col(u, PUI_C_TEXT_DIM));
    }
    save = *u->c;                                          // the credit, cut at the window's edge
    pui_clip(u->c, PAD, H - 70, W - 2 * PAD, 30);
    pui_text(u->c, PUI_FONT_CAPTION, PAD, H - 50, U.credit, col(u, PUI_C_TEXT_DIM));
    u->c->cx0 = save.cx0; u->c->cy0 = save.cy0; u->c->cx1 = save.cx1; u->c->cy1 = save.cy1;
    if (U.api && U.have_game)
        HINTS(u, H_OK("Page"), { PIN_HINT_TABS, "Section", "Shift+Tab Tab" }, { PIN_HINT_INFO, "Sections", "" },
              { PIN_HINT_ALT, "Over the game", "Bksp" }, H_BACK("Back"));
    else HINTS(u, H_OK("Page"), { PIN_HINT_TABS, "Section", "Shift+Tab Tab" }, { PIN_HINT_INFO, "Sections", "" }, H_BACK("Back"));
}

static void read_keys(struct pui_input *in)
{
    int page = (H - 76 - 58 - 70) / (pui_font_line(PUI_FONT_BODY) + 4) - 1;
    uint32_t nav = in->nav;
    if (nav & PUI_NAV_DOWN) guide_scroll(&U.g, &U.pos, 1, text_w(), width_of);
    if (nav & PUI_NAV_UP) guide_scroll(&U.g, &U.pos, -1, text_w(), width_of);
    if (nav & (PUI_NAV_OK | PUI_NAV_RIGHT)) guide_scroll(&U.g, &U.pos, page, text_w(), width_of);
    if (nav & PUI_NAV_LEFT) guide_scroll(&U.g, &U.pos, -page, text_w(), width_of);
    if (nav & PUI_NAV_NEXT) { U.pos.line = guide_section(&U.g, U.pos.line, 1); U.pos.row = 0; }
    if (nav & PUI_NAV_PREV) { U.pos.line = guide_section(&U.g, U.pos.row ? U.pos.line + 1 : U.pos.line, -1); U.pos.row = 0; }
    if (nav & PUI_NAV_ALT) {
        if (U.nsect) {
            U.page = P_SECTIONS; U.top = 0; U.sel = 0;
            for (int i = 0; i < U.nsect; i++) if ((uint32_t)U.sect[i] <= U.pos.line) U.sel = i;
            U.top = U.sel > 3 ? U.sel - 3 : 0;
        } else say("This guide has no sections");
    }
    if (nav & PUI_NAV_ERASE) pin_it();
}

static void draw_sections(struct pui *u, int y)
{
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 24, "Sections", col(u, PUI_C_TEXT));
    y += 44;
    static char names[512][72];
    static const char *items[512];
    for (int i = 0; i < U.nsect; i++) {
        const char *s; int n;
        guide_line(&U.g, (uint32_t)U.sect[i], &s, &n);
        snprintf(names[i], sizeof names[i], "%.*s", n > 70 ? 70 : n, s);
        items[i] = names[i];
    }
    int a = pui_list(u, ID_LIST, PAD, y, W - 2 * PAD, H - y - 50, ROW, items, U.nsect, &U.sel, &U.top);
    if (a >= 0) { U.pos.line = (uint32_t)U.sect[a]; U.pos.row = 0; U.page = P_READ; }
    HINTS(u, H_OK("Go there"), H_BACK("Back"));
}

/* Searching StrategyWiki: a text field (pinui brings up the keyboard) and Search. */
static void draw_search(struct pui *u, int y)
{
    pui_text(u->c, PUI_FONT_BODY, PAD, y + 24, "Search StrategyWiki", col(u, PUI_C_TEXT));
    y += 44;
    static const struct pui_field_opts o = { "Search StrategyWiki", PIN_OSK_SEARCH, 0, 0 };
    int bw = 180, fw = W - 2 * PAD - bw - 12;
    unsigned r = pui_text_field(u, ID_QUERY, PAD, y, fw, 52, U.query, sizeof U.query, "A game or a topic...", &o);
    if ((pui_button(u, ID_GO, PAD + fw + 12, y, bw, 52, "Search", PUI_PRIMARY) || (r & PUI_FIELD_DONE)) && U.query[0])
        search(U.query);
    HINTS(u, H_OK("Type / search"), H_BACK("Back"));
}

static void draw(struct pui *u)
{
    int y = pui_window_frame(u, U.page == P_HOME ? "Guides" : 0);
    if (U.page != P_HOME) y = PAD - 8;
    switch (U.page) {
    case P_HOME: draw_home(u, y); break;
    case P_RESULTS: draw_results(u, y); break;
    case P_FETCH: draw_fetch(u, y); break;
    case P_READ: draw_read(u, y); break;
    case P_SECTIONS: draw_sections(u, y); break;
    case P_SEARCH: draw_search(u, y); break;
    }
    if (U.msg[0] && pin_time_us() < U.msg_until && U.page != P_READ)
        pui_text(u->c, PUI_FONT_CAPTION, PAD, H - 46, U.msg, col(u, PUI_C_INFO));
    else if (U.msg[0] && pin_time_us() < U.msg_until)
        pui_text(u->c, PUI_FONT_CAPTION, W - PAD - pui_text_width(PUI_FONT_CAPTION, U.msg), y + 46, U.msg, col(u, PUI_C_INFO));
}

// ------------------------------------------------------------------ main loop
int guides_ui(int argc, char **argv)
{
    (void)argc; (void)argv;
    struct pui_theme th;
    struct pui_window win;
    struct pui_input in, none;
    struct pui ui;
    memset(&U, 0, sizeof U);
    memset(&ui, 0, sizeof ui);
    pui_theme_system(&th);
    if (pui_window_open(&win, W, H)) pin_panic("guides: no window");
    pui_input_reset(&in);
    pui_input_reset(&none);
    for (int c = 32; c < 128; c++) { char s[2] = { (char)c, 0 }; cw[c] = pui_text_width(PUI_FONT_BODY, s); }
    for (int c = 0; c < 32; c++) cw[c] = cw['?'];
    U.api = guides_api();
    U.have_game = U.api && U.api->game(&U.game) == 1;
    U.posdb = save_load("positions.txt");
    struct pin_guide_where w;
    if (U.api && U.api->where(&w) == 1 && U.have_game && !strcmp(w.game, U.game.id)) {
        char *p = save_load("pinned.txt");
        size_t gl = strlen(U.game.id);
        if (p && !strncmp(p, U.game.id, gl) && p[gl] == '\t') {
            snprintf(U.pinned_path, sizeof U.pinned_path, "%s", p + gl + 1);
            char *nl = strchr(U.pinned_path, '\n'); if (nl) *nl = 0;
            pos_set(U.pinned_path, (long)w.line);        // the overlay moved on: the reader follows
        }
        free(p);
        U.pinned = 1;
    }
    scan();
    pui_set_focus(&ui, ID_LIST);
    int dirty = 1, was_page = -1;
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) pui_input_event(&in, &ev);   /* pin_input.h (OS 7.2: input through the SDK) */
        if (in.quit) break;
        if (pui_back(&ui, &in)) {
            in.nav &= ~PUI_NAV_BACK;
            dirty = 1;
            if (U.page == P_HOME) break;
            else if (U.page == P_READ) leave_reader();
            else if (U.page == P_SECTIONS) U.page = P_READ;
            else if (U.page == P_FETCH) { net_cancel(&U.req); gd_buf_free(&U.dl); U.page = P_RESULTS; }
            else { net_cancel(&U.req); U.page = P_HOME; scan(); }
        }
        if (U.page == P_READ && in.nav) { read_keys(&in); dirty = 1; in.nav = 0; }
        int busy = U.req.busy, pg = U.page, got = U.got, nres = U.nres, srch = U.searched;
        net_frame();
        fetch_step();
        if (busy != U.req.busy || pg != U.page || got != U.got || nres != U.nres || srch != U.searched) dirty = 1;
        if (U.page != was_page) { ui.active_list = 0; if (U.page != P_SEARCH) pui_set_focus(&ui, ID_LIST); U.sel = U.page == P_SECTIONS ? U.sel : 0; was_page = U.page; dirty = 1; }
        if (in.changed || dirty) {
            int page = U.page;
            pui_begin(&ui, &win.canvas, &th, &in);
            draw(&ui);
            int moved = pui_end(&ui);
            if (moved || page != U.page) { pui_begin(&ui, &win.canvas, &th, &none); draw(&ui); pui_end(&ui); }
            pui_window_present(&win);
        } else pui_window_idle(&win);
        uint64_t now = pin_time_us();
        dirty = U.msg[0] && now >= U.msg_until && now < U.msg_until + 40000;
        pui_input_frame(&in);
        if (U.leave) break;
    }
    if (U.page == P_READ) pos_set(U.path, (long)U.pos.line);
    net_cancel(&U.req);
    close_doc();
    pui_window_close(&win);
    return 0;
}
