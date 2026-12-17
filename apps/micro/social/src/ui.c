// ui.c - Social's window over the mini-dash: friends with presence, friend
// requests and game invites, finding people, and chat. Text fields are
// pinui's (pui_text_field): with a pad they bring up the OS on-screen
// keyboard (OSK1, which works over the mini-dash), on an older OS pinui's
// own; a USB keyboard types straight in.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pinui.h>
#include <pinstant/pin_hints.h>
#include <pinstant/pin_micro.h>
#include <pinstant/pin_social.h>
#include <pinstant/pin_osk.h>
#include "soc.h"
#include "net.h"
#include "app.h"

// The window: 760 x 560 over the mini-dash, or the mini-dash tab's body
// (docs/minidash-tabs.md; pin_micro_tab), where the home page is compact.
static int W = 760, H = 560;
#define PAD 32
#define ROW 64
#define OPEN_PULSE_US (5ull * 1000000)     /* while the window is open */
#define CHAT_POLL_US  (4ull * 1000000)

enum { P_FRIENDS, P_REQUESTS, P_FIND, P_FRIEND, P_CHAT, P_HOME };   /* P_HOME: in the tab */
enum { ID_TAB0 = 1, ID_TAB1, ID_TAB2, ID_LIST = 10, ID_TYPE = 20, ID_SEARCH, ID_CHAT, ID_INVITE, ID_REMOVE, ID_BACK,
       ID_WRITE, ID_SEND, ID_YES, ID_NO, ID_REQS, ID_FULL, ID_RECENT0 = 40, ID_KEY0 = 100 };
enum { T_PULSE = 1, T_MSGS, T_NEWER, T_READ, T_SEND, T_SEARCH, T_ASK, T_ACCEPT, T_DECLINE, T_REMOVE, T_CANCEL,
       T_INVITE, T_DISMISS };

static struct ui {
    struct net_account acct;
    struct net_req req;
    struct { char method[8], path[160]; char *body; int tag; } q[8];
    int nq;
    struct soc_state st;
    int loaded, page, back, sel, top, confirm, leave;   /* leave: an accepted invite closes the window */
    uint32_t want;                 /* focus this control as soon as it is drawn (lists appear later) */
    char msg[96];                  /* status line */
    uint64_t msg_until, next_pulse, next_chat;
    /* chat */
    char with[32], with_shown[48];
    struct soc_msg chat[SOC_MSGS];
    int nchat, chat_loaded;
    int64_t chat_last;
    char draft[SOC_BODY];
    /* find */
    char query[48];
    struct soc_person found[SOC_FOUND];
    int nfound, searched;
    /* keyboard */
    /* the game under the mini-dash */
    char game[PIN_SOCIAL_GAME], game_title[PIN_SOCIAL_TITLE];
    /* in the mini-dash tab: the home page, and the latest message per friend from the pulses */
    int tab, home_back;            /* home_back: the page Back returns to from a friend / chat */
    struct { char with[32], body[64]; int64_t seq; } recent[4];
    int nrecent;
} U;

/* The newest message of each conversation, newest first (what the tab's
 * "Recent chat" shows). The pulse brings the new ones; the first has the latest. */
static void recent_merge(const struct soc_state *st, const char *me)
{
    for (int i = 0; i < st->nmsg; i++) {
        const struct soc_msg *m = &st->msg[i];
        const char *with = me[0] && !strcmp(m->from, me) ? m->to : m->from;
        int k = 0;
        while (k < U.nrecent && strcmp(U.recent[k].with, with)) k++;
        if (k < U.nrecent && U.recent[k].seq >= m->seq) continue;
        if (k == U.nrecent) { if (U.nrecent < 4) U.nrecent++; else k = 3; }
        snprintf(U.recent[k].with, sizeof U.recent[k].with, "%s", with);
        snprintf(U.recent[k].body, sizeof U.recent[k].body, "%s", m->body);
        U.recent[k].seq = m->seq;
    }
    for (int a = 0; a < U.nrecent; a++)            // newest first
        for (int b = a + 1; b < U.nrecent; b++)
            if (U.recent[b].seq > U.recent[a].seq) { __typeof__(U.recent[0]) t = U.recent[a]; U.recent[a] = U.recent[b]; U.recent[b] = t; }
}

static char body_buf[SOC_BODY * 6 + 64];

// ------------------------------------------------------------------ requests
static void enqueue(const char *method, const char *path, const char *body, int tag)
{
    if (U.nq >= 8) return;
    snprintf(U.q[U.nq].method, sizeof U.q[U.nq].method, "%s", method);
    snprintf(U.q[U.nq].path, sizeof U.q[U.nq].path, "%s", path);
    U.q[U.nq].body = body ? strdup(body) : 0;
    U.q[U.nq].tag = tag;
    U.nq++;
}

static void say(const char *m, uint64_t now) { snprintf(U.msg, sizeof U.msg, "%s", m); U.msg_until = now + 4000000; }

static void pulse(void)
{
    char b[64];
    soc_pulse_body(b, sizeof b, -1, 0, 0);
    enqueue("POST", "/pulse", b, T_PULSE);
}

static void open_chat(const char *name, uint64_t now)
{
    snprintf(U.with, sizeof U.with, "%s", name);
    snprintf(U.with_shown, sizeof U.with_shown, "%s", name);
    for (int i = 0; i < U.st.nf; i++) if (!strcmp(U.st.f[i].name, name)) snprintf(U.with_shown, sizeof U.with_shown, "%s", U.st.f[i].shown);
    U.nchat = 0; U.chat_loaded = 0; U.chat_last = 0;
    char p[160], e[96];
    soc_urlenc(e, sizeof e, name);
    snprintf(p, sizeof p, "/friends/%s/messages?take=%d", e, SOC_MSGS);
    enqueue("GET", p, 0, T_MSGS);
    snprintf(p, sizeof p, "/friends/%s/read", e);
    enqueue("POST", p, "{}", T_READ);
    U.page = P_CHAT;
    U.next_chat = now + CHAT_POLL_US;
}

static void chat_add(const struct soc_msg *m)
{
    for (int i = 0; i < U.nchat; i++) if (U.chat[i].seq == m->seq) return;
    if (U.nchat == SOC_MSGS) { memmove(&U.chat[0], &U.chat[1], (SOC_MSGS - 1) * sizeof U.chat[0]); U.nchat--; }
    U.chat[U.nchat++] = *m;
    if (m->seq > U.chat_last) U.chat_last = m->seq;
}

static void finished(uint64_t now)
{
    struct net_req *r = &U.req;
    int ok = !r->err && r->status >= 200 && r->status < 300;
    if (!ok) {
        char e[96] = "";
        if (r->err) snprintf(e, sizeof e, "Can't reach the store right now");
        else if (r->status == 401) snprintf(e, sizeof e, "Sign in again in Settings > Stores");
        else if (soc_parse_error(r->buf, r->n, e, sizeof e) || !e[0]) snprintf(e, sizeof e, "The store said no (%d)", r->status);
        if (r->tag != T_PULSE || !U.loaded) say(e, now);
        if (r->tag == T_PULSE) U.loaded = U.loaded ? U.loaded : -1;
        return;
    }
    switch (r->tag) {
    case T_PULSE: {
        int64_t keep = U.st.cursor;
        if (!soc_parse_pulse(r->buf, r->n, &U.st)) { U.loaded = 1; recent_merge(&U.st, U.acct.user); }
        else U.st.cursor = keep;
        pin_micro_badge((uint32_t)soc_badge(&U.st), 0);
        break;
    }
    case T_MSGS: case T_NEWER: {
        static struct soc_msg m[SOC_MSGS];
        int n = soc_parse_messages(r->buf, r->n, m, SOC_MSGS);
        if (r->tag == T_MSGS) U.nchat = 0;
        // GET (before) is newest first; after=... oldest first: add in time order either way
        if (n > 1 && m[0].seq > m[n - 1].seq) for (int i = n - 1; i >= 0; i--) chat_add(&m[i]);
        else for (int i = 0; i < n; i++) chat_add(&m[i]);
        U.chat_loaded = 1;
        if (n && r->tag == T_NEWER) {
            char p[160], e[96];
            soc_urlenc(e, sizeof e, U.with);
            snprintf(p, sizeof p, "/friends/%s/read", e);
            enqueue("POST", p, "{}", T_READ);
        }
        break;
    }
    case T_SEND: {                                // show it now: the reply is the stored message
        static char wrapped[SOC_BODY * 6 + 600];
        struct soc_msg m;
        snprintf(wrapped, sizeof wrapped, "{\"messages\":[%s]}", r->buf);
        if (soc_parse_messages(wrapped, strlen(wrapped), &m, 1) == 1 && m.seq) chat_add(&m);
        U.draft[0] = 0;
        break;
    }
    case T_SEARCH:
        U.nfound = soc_parse_found(r->buf, r->n, U.found, SOC_FOUND);
        if (U.nfound < 0) U.nfound = 0;
        U.searched = 1; U.sel = 0; U.top = 0;
        break;
    case T_ASK: say(strstr(r->buf, "\"friends\"") ? "You're friends now" : "Request sent", now); pulse(); break;
    case T_ACCEPT: say("Friends now", now); pulse(); break;
    case T_DECLINE: case T_CANCEL: case T_REMOVE: case T_DISMISS: pulse(); break;
    case T_INVITE: say("Invite sent", now); break;
    default: break;
    }
}

static void net_frame(uint64_t now)
{
    if (U.req.busy) {
        net_pump();
        if (!net_poll(&U.req)) return;
        finished(now);
    }
    if (!U.req.busy && U.nq) {
        net_start(&U.req, &U.acct, U.q[0].method, U.q[0].path, U.q[0].body, U.q[0].tag);
        free(U.q[0].body);
        memmove(&U.q[0], &U.q[1], (size_t)(U.nq - 1) * sizeof U.q[0]);
        U.nq--;
        if (!U.req.busy) finished(now);        // could not even start
    }
    if (!U.req.busy && !U.nq) {
        if (now >= U.next_pulse) { pulse(); U.next_pulse = now + OPEN_PULSE_US; }
        else if (U.page == P_CHAT && U.chat_loaded && now >= U.next_chat) {
            char p[160], e[96];
            soc_urlenc(e, sizeof e, U.with);
            snprintf(p, sizeof p, "/friends/%s/messages?after=%lld", e, (long long)U.chat_last);
            enqueue("GET", p, 0, T_NEWER);
            U.next_chat = now + CHAT_POLL_US;
        }
    }
}

// ------------------------------------------------------------------ drawing
static uint32_t col(struct pui *u, int c) { return u->t->color[c]; }

static int tabs(struct pui *u, int y)
{
    if (U.tab) {                                   // in the mini-dash tab: the home page leads here; a heading, no tab row
        pui_text(u->c, PUI_FONT_TITLE, PAD, y + 26, U.page == P_REQUESTS ? "Requests" : U.page == P_FIND ? "Find people" : "Friends", col(u, PUI_C_TEXT));
        return y + 48;
    }
    char req[32];
    int n = U.st.nin + U.st.ninv;
    snprintf(req, sizeof req, n ? "Requests (%d)" : "Requests", n);
    const char *lab[3] = { "Friends", req, "Find" };
    int bw = (W - 2 * PAD - 2 * 12) / 3, act = -1;
    for (int i = 0; i < 3; i++)
        if (pui_button(u, ID_TAB0 + (uint32_t)i, PAD + i * (bw + 12), y, bw, 48, lab[i], U.page == i ? PUI_PRIMARY : 0)) act = i;
    if (act >= 0 && act != U.page) { U.page = act; U.sel = 0; U.top = 0; U.confirm = 0; }
    return y + 48 + 16;
}

static void go_tab(struct pui *u, int page)
{
    U.page = page; U.sel = 0; U.top = 0; U.confirm = 0;
    u->active_list = 0;
    pui_set_focus(u, page == P_FIND ? ID_TYPE : ID_LIST);
}

// The console's control hints (pin_hints.h): glyphs for the controller in use.
// In the mini-dash tab the panel's footer is the only hint row (the coordinator, 2026-12-13).
static void hint_row(struct pui *u, const struct pin_hint *h, int n)
{
    if (U.tab) return;
    pui_list_hint_bar(u, ID_LIST, W / 2, H - 25, h, n, PUI_HINTS_CENTRE);
}
#define HINTS(u, ...) do { static const struct pin_hint h_[] = { __VA_ARGS__ }; \
                           hint_row(u, h_, (int)(sizeof h_ / sizeof h_[0])); } while (0)
#define H_OK(l)   { PIN_HINT_CONFIRM, l, 0 }
#define H_BACK(l) { PIN_HINT_BACK, l, 0 }

static void status_line(struct pui *u, uint64_t now)
{
    if (U.msg[0] && now < U.msg_until)
        pui_text(u->c, PUI_FONT_CAPTION, PAD, H - (U.tab && U.page == P_HOME ? 80 : 52), U.msg, col(u, PUI_C_INFO));
}

static void empty(struct pui *u, int y, const char *a, const char *b)
{
    pui_text_center(u->c, PUI_FONT_BODY, 0, y + 60, W, 40, a, col(u, PUI_C_TEXT));
    if (b) pui_text_center(u->c, PUI_FONT_CAPTION, 0, y + 100, W, 30, b, col(u, PUI_C_TEXT_DIM));
}

// A list whose rows we draw ourselves: pui_list for focus and scrolling, rows on top.
static int rows(struct pui *u, int y, int h, int n, void (*row)(struct pui *, int i, int x, int ry, int w, int sel))
{
    static const char *blank[SOC_FRIENDS + SOC_REQS * 2 + SOC_INVITES];
    for (int i = 0; i < n; i++) blank[i] = "";
    int act = pui_list(u, ID_LIST, PAD, y, W - 2 * PAD, h, ROW, blank, n, &U.sel, &U.top);
    struct pui_canvas save = *u->c;
    pui_clip(u->c, PAD, y, W - 2 * PAD, h);
    for (int i = U.top; i < n && (i - U.top) * ROW < h; i++) row(u, i, PAD, y + (i - U.top) * ROW, W - 2 * PAD, i == U.sel && pui_list_active(u, ID_LIST));
    u->c->cx0 = save.cx0; u->c->cy0 = save.cy0; u->c->cx1 = save.cx1; u->c->cy1 = save.cy1;
    return act;
}

static void friend_row(struct pui *u, int i, int x, int ry, int w, int sel)
{
    const struct soc_friend *f = &U.st.f[i];
    char p[160];
    uint32_t dot = !f->online ? col(u, PUI_C_LINE) : f->game[0] ? col(u, PUI_C_ACCENT_HI) : f->idle ? col(u, PUI_C_WARNING) : col(u, PUI_C_SUCCESS);
    pui_rrect(u->c, x + 24, ry + 26, 12, 12, 6, dot);
    pui_text(u->c, PUI_FONT_BODY, x + 48, ry + 30, f->shown, col(u, sel || f->online ? PUI_C_TEXT : PUI_C_TEXT_DIM));
    pui_text(u->c, PUI_FONT_CAPTION, x + 48, ry + 54, soc_presence_text(f, p, sizeof p), col(u, PUI_C_TEXT_DIM));
    if (f->unread) {
        char b[16];
        snprintf(b, sizeof b, "%d new", f->unread);
        int bw = pui_text_width(PUI_FONT_CAPTION, b) + 20;
        pui_rrect(u->c, x + w - bw - 24, ry + 18, bw, 28, 14, col(u, PUI_C_ACCENT));
        pui_text(u->c, PUI_FONT_CAPTION, x + w - bw - 14, ry + 39, b, col(u, PUI_C_ON_ACCENT));
    }
}

static int can_launch(void) { const struct pin_social_api *a = social_api(); return pin_social_has(a, launch); }
/* Requests page rows: incoming, then invites, then outgoing. */
static int req_kind(int i, int *k)
{
    if (i < U.st.nin) { *k = i; return 0; }
    i -= U.st.nin;
    if (i < U.st.ninv) { *k = i; return 1; }
    *k = i - U.st.ninv;
    return 2;
}
static void req_row(struct pui *u, int i, int x, int ry, int w, int sel)
{
    (void)w;
    int k, kind = req_kind(i, &k);
    char t[160];
    if (kind == 0) {
        pui_text(u->c, PUI_FONT_BODY, x + 24, ry + 30, U.st.in[k].shown, col(u, PUI_C_TEXT));
        pui_text(u->c, PUI_FONT_CAPTION, x + 24, ry + 54, sel ? "wants to be friends  -  A accept   X decline" : "wants to be friends", col(u, PUI_C_TEXT_DIM));
    } else if (kind == 1) {
        const struct soc_invite *v = &U.st.inv[k];
        snprintf(t, sizeof t, "%s invites you to %s", v->shown, v->title[0] ? v->title : v->game);
        pui_text(u->c, PUI_FONT_BODY, x + 24, ry + 30, t, col(u, PUI_C_TEXT));
        pui_text(u->c, PUI_FONT_CAPTION, x + 24, ry + 54,
                 !strcmp(v->game, U.game) ? (sel ? "A  join  -  X dismiss" : "Close this to join: the game picks it up") :
                 can_launch() ? (sel ? "A  join (starts the game)  -  X dismiss" : "A to join") :
                 sel ? "Start that game to join  -  X dismiss" : "Start that game to join",
                 col(u, PUI_C_TEXT_DIM));
    } else {
        pui_text(u->c, PUI_FONT_BODY, x + 24, ry + 30, U.st.out[k].shown, col(u, PUI_C_TEXT_DIM));
        pui_text(u->c, PUI_FONT_CAPTION, x + 24, ry + 54, sel ? "request sent  -  X cancel" : "request sent", col(u, PUI_C_TEXT_DIM));
    }
}
static void found_row(struct pui *u, int i, int x, int ry, int w, int sel)
{
    (void)w; (void)sel;
    const struct soc_person *p = &U.found[i];
    char t[96];
    pui_text(u->c, PUI_FONT_BODY, x + 24, ry + 30, p->shown, col(u, PUI_C_TEXT));
    const char *s = !strcmp(p->standing, "friends") ? "friends" : !strcmp(p->standing, "sent") ? "request sent" :
                    !strcmp(p->standing, "received") ? "wants to be friends: A accept" : "A  add friend";
    snprintf(t, sizeof t, "@%s  -  %s", p->name, s);
    pui_text(u->c, PUI_FONT_CAPTION, x + 24, ry + 54, t, col(u, PUI_C_TEXT_DIM));
}

static void path_user(char *p, size_t cap, const char *fmt, const char *user)
{
    char e[96];
    soc_urlenc(e, sizeof e, user);
    snprintf(p, cap, fmt, e);
}

static void draw_friends(struct pui *u, int y, uint64_t now)
{
    y = tabs(u, y);
    int h = H - y - 64;
    if (U.loaded <= 0) { empty(u, y, U.loaded < 0 ? "Can't reach the store" : "Loading...", U.loaded < 0 ? "Trying again in a moment" : 0); return; }
    if (!U.st.nf) { empty(u, y, "No friends yet", "Find people on the Find tab, or at the store's website"); return; }
    int a = rows(u, y, h, U.st.nf, friend_row);
    if (a >= 0) { U.back = U.sel; snprintf(U.with, sizeof U.with, "%s", U.st.f[a].name); U.page = P_FRIEND; U.confirm = 0; pui_set_focus(u, ID_CHAT); }
    (void)now;
    HINTS(u, H_OK("Chat / invite"), H_BACK("Close"));
}

/* A on an invite: the OS starts (or resumes) its game and hands it over,
 * flagged as accepted. Needs SOC1's launch (later OS 7 builds); without it
 * the player starts the game themselves. */
static void accept_invite(const struct soc_invite *v, uint64_t now)
{
    const struct pin_social_api *a = social_api();
    if (!pin_social_has(a, launch)) { say("Start that game to join", now); return; }
    struct pin_social_invite k;                         // the window's copy may be newer than the tick's
    memset(&k, 0, sizeof k);
    snprintf(k.id, sizeof k.id, "%s", v->id);
    snprintf(k.from, sizeof k.from, "%s", v->from);
    snprintf(k.from_shown, sizeof k.from_shown, "%s", v->shown);
    snprintf(k.game, sizeof k.game, "%s", v->game);
    k.len = v->len;
    memcpy(k.data, v->data, v->len);
    a->deliver(&k);                                     // PIN_E_EXIST: the tick did already
    int r = a->launch(v->id);
    if (r == 0 || r == 1) { U.leave = 1; return; }      // the game starts / takes it: close
    say(r == PIN_E_GONE ? "That invite has expired" :
        r == PIN_E_NOENT ? "That game isn't installed: get it from the store first" :
        r == PIN_E_NOSYS ? "That game needs a newer system or an engine" :
        r == PIN_E_NOSUSPEND ? "This game can't be suspended: quit it first, then accept" :
        r == PIN_E_BUSY ? "Busy (an install or another launch): try again in a moment" : "Couldn't start that game", now);
}

static void draw_requests(struct pui *u, int y, uint64_t now)
{
    y = tabs(u, y);
    int n = U.st.nin + U.st.ninv + U.st.nout;
    if (!n) { empty(u, y, "Nothing waiting", "Friend requests and game invites show up here"); return; }
    int a = rows(u, y, H - y - 64, n, req_row);
    int k, kind = req_kind(U.sel, &k);
    char p[200];
    if (a >= 0 && kind == 0) {
        path_user(p, sizeof p, "/friends/%s/accept", U.st.in[k].name);
        enqueue("POST", p, "{}", T_ACCEPT);
    }
    if (a >= 0 && kind == 1) accept_invite(&U.st.inv[k], now);
    if (pui_list_active(u, ID_LIST) && (u->in->nav & PUI_NAV_ERASE)) {
        if (kind == 0) { path_user(p, sizeof p, "/friends/%s/decline", U.st.in[k].name); enqueue("POST", p, "{}", T_DECLINE); say("Declined (they aren't told)", now); }
        if (kind == 1) { snprintf(p, sizeof p, "/invites/%.31s/done", U.st.inv[k].id); enqueue("POST", p, "{}", T_DISMISS); }
        if (kind == 2) { path_user(p, sizeof p, "/friends/%s", U.st.out[k].name); enqueue("DELETE", p, 0, T_CANCEL); }
    }
    if (U.tab) HINTS(u, H_OK("Accept"), { PIN_HINT_ALT, "Decline / dismiss", "Bksp" }, H_BACK("Back"));
    else HINTS(u, H_OK("Accept"), { PIN_HINT_ALT, "Decline / dismiss", "Bksp" }, H_BACK("Close"));
}

static void draw_find(struct pui *u, int y, uint64_t now)
{
    (void)now;
    y = tabs(u, y);
    int fw = W - 2 * PAD - 180 - 12;
    static const struct pui_field_opts fo = { "Find people", PIN_OSK_SEARCH, 0, 40 };
    unsigned fr = pui_text_field(u, ID_TYPE, PAD, y, fw, 52, U.query, sizeof U.query, "Name or username...", &fo);
    int go = (fr & PUI_FIELD_DONE) && U.query[0];
    if (go) U.want = ID_LIST;
    if ((pui_button(u, ID_SEARCH, PAD + fw + 12, y, 180, 52, "Search", PUI_PRIMARY) || go) && U.query[0]) {
        char p[160], e[120];
        soc_urlenc(e, sizeof e, U.query);
        snprintf(p, sizeof p, "/search?q=%s", e);
        enqueue("GET", p, 0, T_SEARCH);
    }
    y += 52 + 16;
    if (!U.searched) { empty(u, y - 40, "Find friends by name", "Part of a name is enough"); return; }
    if (!U.nfound) { empty(u, y - 40, "Nobody found", "Try another spelling"); return; }
    int a = rows(u, y, H - y - 64, U.nfound, found_row);
    if (a >= 0) {
        const struct soc_person *f = &U.found[a];
        char p[200], b[96];
        if (!strcmp(f->standing, "received")) { path_user(p, sizeof p, "/friends/%s/accept", f->name); enqueue("POST", p, "{}", T_ACCEPT); }
        else if (strcmp(f->standing, "friends") && strcmp(f->standing, "sent")) {
            soc_text_body(b, sizeof b, "user", f->name);
            enqueue("POST", "/requests", b, T_ASK);
            snprintf(U.found[a].standing, sizeof U.found[a].standing, "sent");
        }
    }
    HINTS(u, H_OK("Add friend"), H_BACK("Close"));
}

static const struct soc_friend *friend_of(const char *name)
{
    for (int i = 0; i < U.st.nf; i++) if (!strcmp(U.st.f[i].name, name)) return &U.st.f[i];
    return 0;
}

static void draw_friend(struct pui *u, int y, uint64_t now)
{
    const struct soc_friend *f = friend_of(U.with);
    if (!f) { U.page = P_FRIENDS; return; }
    char p[200];
    pui_text(u->c, PUI_FONT_TITLE, PAD, y + 30, f->shown, col(u, PUI_C_TEXT));
    pui_text(u->c, PUI_FONT_CAPTION, PAD, y + 62, soc_presence_text(f, p, sizeof p), col(u, PUI_C_TEXT_DIM));
    y += 96;
    int bw = W - 2 * PAD;
    if (pui_button(u, ID_CHAT, PAD, y, bw, 56, "Chat", PUI_PRIMARY)) open_chat(f->name, now);
    y += 68;
    if (U.game[0]) {
        char t[120];
        snprintf(t, sizeof t, "Invite to %s", U.game_title[0] ? U.game_title : U.game);
        if (pui_button(u, ID_INVITE, PAD, y, bw, 56, t, 0)) {
            struct pin_social_outgoing o;
            char b[512];
            memset(&o, 0, sizeof o);
            snprintf(o.to, sizeof o.to, "%s", f->name);
            snprintf(o.game, sizeof o.game, "%s", U.game);
            if (soc_invite_body(b, sizeof b, &o) > 0) enqueue("POST", "/invites", b, T_INVITE);
        }
        y += 68;
    }
    if (pui_button(u, ID_REMOVE, PAD, y, bw, 56, U.confirm ? "Really remove? A again to confirm" : "Remove friend", 0)) {
        if (U.confirm) {
            path_user(p, sizeof p, "/friends/%s", f->name);
            enqueue("DELETE", p, 0, T_REMOVE);
            U.page = P_FRIENDS; U.confirm = 0;
            say("Removed", now);
        } else U.confirm = 1;
    }
    {
        static const char note[] = "Block and report are on the store's website";
        pui_text(u->c, PUI_FONT_CAPTION, (W - pui_text_width(PUI_FONT_CAPTION, note)) / 2, H - 52, note, col(u, PUI_C_TEXT_DIM));
        HINTS(u, H_BACK("Back"));
    }
}

// Word-wrap s into lines of at most w pixels; returns the count.
static int wrap(const char *s, int w, char lines[][128], int max)
{
    int n = 0;
    while (*s && n < max) {
        int len = 0, cut = 0;
        char t[128];
        while (s[len] && len < 127) {
            memcpy(t, s, (size_t)len + 1); t[len + 1] = 0;
            if (pui_text_width(PUI_FONT_BODY, t) > w) break;
            if (s[len] == ' ') cut = len;
            len++;
        }
        if (s[len] && len < 127 && cut > 0) len = cut;
        if (!len) len = 1;
        memcpy(lines[n], s, (size_t)len); lines[n][len] = 0;
        n++;
        s += len;
        while (*s == ' ') s++;
    }
    return n;
}

static void draw_chat(struct pui *u, int y, uint64_t now)
{
    const struct soc_friend *f = friend_of(U.with);
    char p[160];
    pui_text(u->c, PUI_FONT_TITLE, PAD, y + 26, U.with_shown, col(u, PUI_C_TEXT));
    if (f) pui_text(u->c, PUI_FONT_CAPTION, PAD + pui_text_width(PUI_FONT_TITLE, U.with_shown) + 16, y + 24, soc_presence_text(f, p, sizeof p), col(u, PUI_C_TEXT_DIM));
    y += 44;
    int top = y, bottom = H - 140;
    pui_rrect(u->c, PAD, top, W - 2 * PAD, bottom - top, (int)u->t->radius, col(u, PUI_C_SURFACE));
    // newest at the bottom: lay out backwards
    static char lines[8][128];
    int yy = bottom - 14, lh = pui_font_line(PUI_FONT_BODY) + 2;
    struct pui_canvas save = *u->c;
    pui_clip(u->c, PAD, top + 4, W - 2 * PAD, bottom - top - 8);
    if (!U.chat_loaded) pui_text_center(u->c, PUI_FONT_CAPTION, PAD, top, W - 2 * PAD, bottom - top, "Loading...", col(u, PUI_C_TEXT_DIM));
    else if (!U.nchat) pui_text_center(u->c, PUI_FONT_CAPTION, PAD, top, W - 2 * PAD, bottom - top, "Say hello", col(u, PUI_C_TEXT_DIM));
    for (int i = U.nchat - 1; i >= 0 && yy > top; i--) {
        int mine = strcmp(U.chat[i].from, U.with) != 0;
        int n = wrap(U.chat[i].body, W - 2 * PAD - 120, lines, 8);
        for (int l = n - 1; l >= 0 && yy > top; l--) {
            int tw = pui_text_width(PUI_FONT_BODY, lines[l]);
            int x = mine ? W - PAD - 24 - tw : PAD + 24;
            pui_text(u->c, PUI_FONT_BODY, x, yy, lines[l], col(u, mine ? PUI_C_ACCENT_HI : PUI_C_TEXT));
            yy -= lh;
        }
        yy -= 8;
    }
    u->c->cx0 = save.cx0; u->c->cy0 = save.cy0; u->c->cx1 = save.cx1; u->c->cy1 = save.cy1;
    int by = bottom + 14, sw = 160, fw = W - 2 * PAD - sw - 12;
    static const struct pui_field_opts mo = { "Message", PIN_OSK_TEXT, 0, 500 };
    if (pui_text_field(u, ID_WRITE, PAD, by, fw, 52, U.draft, sizeof U.draft, "Write a message...", &mo) & PUI_FIELD_DONE) pui_set_focus(u, ID_SEND);
    if (pui_button(u, ID_SEND, PAD + fw + 12, by, sw, 52, "Send", PUI_PRIMARY) && U.draft[0]) {
        char path[200];
        path_user(path, sizeof path, "/friends/%s/messages", U.with);
        if (soc_text_body(body_buf, sizeof body_buf, "body", U.draft) > 0) enqueue("POST", path, body_buf, T_SEND);
    }
    (void)now;
    HINTS(u, H_OK("Write / send"), H_BACK("Back"));
}

// ---- the mini-dash tab's home page (docs/minidash-tabs.md) --------------------
// Recent chat (the newest message of up to two conversations), the friends
// online, then Requests and Open full app. The tab's title is the
// mini-dash's, so no window title here.
static int home_list[SOC_FRIENDS], home_n;
static void home_row(struct pui *u, int i, int x, int ry, int w, int sel) { friend_row(u, home_list[i], x, ry, w, sel); }
static void caption(struct pui *u, int y, const char *t) { pui_text(u->c, PUI_FONT_CAPTION, PAD, y + 18, t, col(u, PUI_C_TEXT_DIM)); }

static void draw_home(struct pui *u, int y, uint64_t now)
{
    int bh = 52, by = H - (U.tab ? 12 : 64) - bh;      // the buttons, above the hints (none in the tab)
    if (U.loaded <= 0) { empty(u, y, U.loaded < 0 ? "Can't reach the store" : "Loading...", U.loaded < 0 ? "Trying again in a moment" : 0); }
    else {
        // Recent chat: up to two conversations, newest first
        caption(u, y, "Recent chat");
        y += 28;
        int shown = 0;
        for (int k = 0; k < U.nrecent && shown < 2; k++, shown++) {
            const struct soc_friend *f = 0;
            for (int i = 0; i < U.st.nf; i++) if (!strcmp(U.st.f[i].name, U.recent[k].with)) f = &U.st.f[i];
            if (pui_button(u, ID_RECENT0 + (uint32_t)k, PAD, y, W - 2 * PAD, ROW - 4, 0, PUI_QUIET)) {
                U.home_back = P_HOME; open_chat(U.recent[k].with, now); pui_set_focus(u, ID_WRITE);
            }
            char line[96];
            snprintf(line, sizeof line, "%s", U.recent[k].body);
            pui_text(u->c, PUI_FONT_BODY, PAD + 24, y + 28, f ? f->shown : U.recent[k].with, col(u, PUI_C_TEXT));
            pui_text(u->c, PUI_FONT_CAPTION, PAD + 24, y + 50, line, col(u, f && f->unread ? PUI_C_ACCENT_HI : PUI_C_TEXT_DIM));
            y += ROW;
        }
        if (!shown) { pui_text(u->c, PUI_FONT_CAPTION, PAD + 24, y + 18, "No messages yet", col(u, PUI_C_TEXT_DIM)); y += 36; }
        y += 8;
        // the friends online: playing first, then the rest
        home_n = 0;
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < U.st.nf; i++)
                if (U.st.f[i].online && (pass == 0) == (U.st.f[i].game[0] != 0)) home_list[home_n++] = i;
        char h[48];
        snprintf(h, sizeof h, "Online now  %d of %d", home_n, U.st.nf);
        caption(u, y, h);
        y += 28;
        int lh = by - 12 - y;
        if (!home_n) pui_text(u->c, PUI_FONT_CAPTION, PAD + 24, y + 18, U.st.nf ? "Nobody is online right now" : "No friends yet: Open full app to find people",
                              col(u, PUI_C_TEXT_DIM));
        else if (lh >= ROW) {
            int a = rows(u, y, lh / ROW * ROW, home_n, home_row);
            if (a >= 0) { U.home_back = P_HOME; snprintf(U.with, sizeof U.with, "%s", U.st.f[home_list[a]].name); U.page = P_FRIEND; U.confirm = 0; pui_set_focus(u, ID_CHAT); }
        }
    }
    char req[32];
    int n = U.st.nin + U.st.ninv;
    snprintf(req, sizeof req, n ? "Requests (%d)" : "Requests", n);
    int bw = (W - 2 * PAD - 12) / 2;
    if (pui_button(u, ID_REQS, PAD, by, bw, bh, req, n ? PUI_PRIMARY : 0)) { U.page = P_REQUESTS; U.sel = 0; U.top = 0; U.want = ID_LIST; }
    if (pui_button(u, ID_FULL, PAD + bw + 12, by, bw, bh, "Open full app", 0)) pin_micro_tab_open_full();
    HINTS(u, H_OK("Open"), H_BACK("Tabs"));
}

static void draw(struct pui *u, uint64_t now)
{
    // in the tab: no frame either, the window is part of the panel (its glass shows through)
    int y = U.tab ? (pui_clear(u->c, 0), PAD) : pui_window_frame(u, U.page >= P_FRIEND ? 0 : "Social");
    if (U.page >= P_FRIEND || U.tab) y = PAD;
    switch (U.page) {
    case P_FRIENDS: draw_friends(u, y, now); break;
    case P_REQUESTS: draw_requests(u, y, now); break;
    case P_FIND: draw_find(u, y, now); break;
    case P_FRIEND: draw_friend(u, y, now); break;
    case P_CHAT: draw_chat(u, y, now); break;
    case P_HOME: draw_home(u, y, now); break;
    }
    status_line(u, now);
}

// ------------------------------------------------------------------ main loop
int social_ui(int argc, char **argv)
{
    struct pui_theme th;
    struct pui_window win;
    struct pui_input in, none;
    struct pui ui;
    memset(&U, 0, sizeof U);
    memset(&ui, 0, sizeof ui);
    U.st.cursor = -1;
    pui_theme_system(&th);
    struct pin_micro_tab_info tab;
    if (pin_micro_tab(&tab) && tab.w >= 400 && tab.h >= 400 && tab.w <= 1920 && tab.h <= 1080) {
        U.tab = 1; W = (int)tab.w; H = (int)tab.h;      // the mini-dash tab's body: a plane of exactly that size
        U.page = U.home_back = P_HOME;
    }
    if (pui_window_open(&win, W, H)) pin_panic("social: no window");
    pui_input_reset(&in);
    pui_input_reset(&none);
    const struct pin_social_api *soc = social_api();
    if (soc && soc->playing) {
        char d[PIN_SOCIAL_TITLE];
        soc->playing(U.game, d);
    }
    if (U.game[0]) {                                   // the title of the game under the mini-dash
        const char *slash = strrchr(U.game, '.');
        snprintf(U.game_title, sizeof U.game_title, "%s", slash ? slash + 1 : U.game);
        if (U.game_title[0] >= 'a' && U.game_title[0] <= 'z') U.game_title[0] = (char)(U.game_title[0] - 32);   // (no title lookup offline)
    }
    int signed_in = net_account_load(&U.acct) == 0;
    const char *open = pin_micro_open_arg(argc, argv);
    if (open && !strncmp(open, "chat=", 5)) open_chat(open + 5, pin_time_us());
    else if (open && (!strcmp(open, "requests") || !strcmp(open, "invites"))) U.page = P_REQUESTS;
    pui_set_focus(&ui, U.page == P_CHAT ? ID_WRITE : U.page == P_HOME ? ID_REQS : ID_LIST);
    int dirty = 1;
    for (;;) {
        struct pin_event ev;
        while (pin_input_poll(&ev)) pui_input_event(&in, &ev);   /* pin_input.h (OS 7.2: input through the SDK) */
        if (in.quit) break;
        uint64_t now = pin_time_us();
        if (pui_back(&ui, &in)) {
            if (U.tab && U.page == P_HOME) {          // at the root of the tab: the mini-dash's strip gets the input
                if (pin_micro_tab_unfocus() != 0) break;
            }
            else if (U.tab && U.page != P_HOME) { U.page = P_HOME; U.sel = 0; U.top = 0; U.want = U.nrecent ? ID_RECENT0 : 0; pui_set_focus(&ui, ID_REQS); }
            else if (U.page == P_CHAT || U.page == P_FRIEND) { U.page = P_FRIENDS; U.sel = U.back; pui_set_focus(&ui, ID_LIST); }
            else break;
            in.nav &= ~PUI_NAV_BACK;
            dirty = 1;
        }
        if ((in.nav & PUI_NAV_NEXT) && U.page <= P_FIND) { go_tab(&ui, (U.page + 1) % 3); dirty = 1; }
        if ((in.nav & PUI_NAV_PREV) && U.page <= P_FIND) { go_tab(&ui, (U.page + 2) % 3); dirty = 1; }
        if (U.page <= P_FIND) in.nav &= ~(PUI_NAV_NEXT | PUI_NAV_PREV);   // LB / RB are the tabs here, not focus steps
        if (!signed_in) {
            if (U.tab && (in.nav & PUI_NAV_UP)) pin_micro_tab_unfocus();
            pui_begin(&ui, &win.canvas, &th, &none);
            int y = pui_window_frame(&ui, "Social");
            empty(&ui, y + 60, "Sign in to a store to see your friends", "Settings > Stores, then open Social again");
            HINTS(&ui, H_BACK("Close"));
            pui_end(&ui);
            if (dirty) pui_window_present(&win); else pui_window_idle(&win);
            dirty = 0;
            pui_input_frame(&in);
            continue;
        }
        int was_busy = U.req.busy, nq = U.nq, was_loaded = U.loaded;
        net_frame(now);
        if (was_busy != U.req.busy || nq != U.nq) dirty = 1;
        if (was_loaded <= 0 && U.loaded > 0 && U.page <= P_REQUESTS) U.want = ID_LIST;   // the list is there now
        if (was_loaded <= 0 && U.loaded > 0 && U.page == P_HOME) {                       // the first thing there now
            int on = 0;
            for (int i = 0; i < U.st.nf; i++) on += U.st.f[i].online;
            U.want = U.nrecent ? ID_RECENT0 : on ? ID_LIST : ID_REQS;
        }
        if (in.changed || dirty) {
            int page = U.page;
            pui_begin(&ui, &win.canvas, &th, &in);
            draw(&ui, now);
            int moved = pui_end(&ui);
            if (U.tab && pui_up_at_edge(&ui, moved)) pin_micro_tab_unfocus();
            for (int i = 0; U.want && i < ui.n; i++)
                if (ui.it[i].id == U.want) { ui.focus = U.want; U.want = 0; moved = 1; }
            if (in.nav & PUI_NAV_DIRS) U.want = 0;       // the player moved: leave the focus alone
            if (moved || page != U.page) {          // focus moved / page changed: draw again without input
                pui_begin(&ui, &win.canvas, &th, &none);
                draw(&ui, now);
                pui_end(&ui);
            }
            pui_window_present(&win);
        } else pui_window_idle(&win);
        dirty = U.msg[0] && now < U.msg_until + 20000 && now >= U.msg_until;   // clear an expired status line once
        pui_input_frame(&in);
        if (U.leave) break;                             // an accepted invite: the OS takes it from here
    }
    net_cancel(&U.req);
    pui_window_close(&win);
    return 0;
}
