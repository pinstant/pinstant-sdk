// bg.c - Social's background tick: the one poll (the store's pulse), toasts
// and the badge for news while the player is in a game or the dashboard, and
// the SOC1 table for games (friends, the "playing" line, invites).
//
// Rules of a tick (docs/modal-apps.md, Background ticks): 2 ms slices, the
// network and time only - no files, no drawing. So the sign-in is read in
// setup, and every request is a pollable pin_http one.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_micro.h>
#include <pinstant/pin_http.h>
#include <pinstant/pin_social.h>
#include "soc.h"
#include "net.h"
#include "app.h"

#define PULSE_US      (20ull * 1000000)    /* while things are fine */
#define RETRY_US      (60ull * 1000000)    /* network or store trouble */
#define SIGNED_OUT_US (600ull * 1000000)   /* token refused: look again rarely */
#define NO_SOCIAL_US  (1800ull * 1000000)  /* the store has no social API */

enum { T_PULSE = 1, T_INVITE, T_DONE, T_MMTOK };

static struct net_account acct;
static struct net_req req;
static struct soc_state st;
static struct soc_seen seen;
static struct pin_social_friend abi_list[SOC_FRIENDS];
static const struct pin_social_api *soc;   /* NULL on an OS without SOC1: toasts and badge only */
static uint64_t next_pulse;
static int64_t cursor = -1;
static int last_badge = -1;
static char body[1400];

/* A "multiplayer" game's matchmaking token (SOC1 mm_wanted / mm_put): fetched
 * with the console's device token, then the STUN names resolved here (the
 * game may only resolve its store's name), then handed over. */
static struct {
    int phase;                       /* 0 idle, 1 resolving */
    char game[PIN_SOCIAL_GAME];
    struct pin_social_mm mm;
    uint32_t ttl;
    int res[PIN_SOCIAL_STUN_MAX], nres;
    char host[PIN_SOCIAL_STUN_MAX][96]; uint16_t port[PIN_SOCIAL_STUN_MAX];
    uint64_t until;
} mmq;

static int mm_has(void) { return pin_social_has(soc, mm_wanted) && pin_social_has(soc, mm_put); }

static void mm_got(uint64_t now)
{
    struct soc_mmtok t;
    if (req.status != 201 || soc_parse_mmtok(req.buf, req.n, &t)) { mmq.phase = 0; return; }   /* the game asks again */
    memset(&mmq.mm, 0, sizeof mmq.mm);
    snprintf(mmq.mm.tok, sizeof mmq.mm.tok, "%s", t.tok);
    snprintf(mmq.mm.store, sizeof mmq.mm.store, "%s", acct.url);
    mmq.ttl = t.ttl;
    mmq.nres = 0;
    for (int i = 0; i < t.nstun && mmq.nres < PIN_SOCIAL_STUN_MAX; i++) {
        int k = mmq.nres;
        if (soc_split_hostport(t.stun[i], mmq.host[k], sizeof mmq.host[k], &mmq.port[k])) continue;
        mmq.res[k] = pin_abi()->net_resolve_start(mmq.host[k]);
        if (mmq.res[k] >= 0) mmq.nres++;
    }
    mmq.phase = 1;
    mmq.until = now + 5000000;                         /* a slow resolver: go without it */
}

static void mm_resolve_step(uint64_t now)
{
    int pending = 0;
    for (int i = 0; i < mmq.nres; i++) {
        if (mmq.res[i] < 0) continue;
        uint32_t ip = 0;
        int r = pin_abi()->net_resolve_result(mmq.res[i], &ip);
        if (r == 0) { pending = 1; continue; }
        mmq.res[i] = -1;
        if (r == 1 && ip && mmq.mm.n_stun < PIN_SOCIAL_STUN_MAX) {
            mmq.mm.stun_ip[mmq.mm.n_stun] = ip;
            mmq.mm.stun_port[mmq.mm.n_stun++] = mmq.port[i];
        }
    }
    if (pending && now < mmq.until) return;
    for (int i = 0; i < mmq.nres; i++) if (mmq.res[i] >= 0) { pin_abi()->net_resolve_cancel(mmq.res[i]); mmq.res[i] = -1; }
    soc->mm_put(mmq.game, &mmq.mm, mmq.ttl);
    mmq.phase = 0;
}

static void publish(uint32_t status, int n)
{
    if (soc && soc->publish) soc->publish(status, abi_list, (uint32_t)n);
}

static void pulse_done(uint64_t now)
{
    if (req.err || !req.status) { next_pulse = now + RETRY_US; return; }
    if (req.status == 401 || req.status == 403) {
        publish(PIN_SOCIAL_S_SIGNED_OUT, 0);
        if (last_badge) { pin_micro_badge(0, 0); last_badge = 0; }
        next_pulse = now + SIGNED_OUT_US;
        return;
    }
    if (req.status == 404) { next_pulse = now + NO_SOCIAL_US; return; }
    if (req.status != 200 || soc_parse_pulse(req.buf, req.n, &st)) { next_pulse = now + RETRY_US; return; }
    cursor = st.cursor;
    publish(PIN_SOCIAL_S_READY, soc_to_abi(&st, abi_list, SOC_FRIENDS));
    for (int i = 0; soc && soc->deliver && i < st.ninv; i++) {
        struct pin_social_invite v;
        memset(&v, 0, sizeof v);
        snprintf(v.id, sizeof v.id, "%s", st.inv[i].id);
        snprintf(v.from, sizeof v.from, "%s", st.inv[i].from);
        snprintf(v.from_shown, sizeof v.from_shown, "%s", st.inv[i].shown);
        snprintf(v.game, sizeof v.game, "%s", st.inv[i].game);
        v.len = st.inv[i].len;
        memcpy(v.data, st.inv[i].data, v.len);
        soc->deliver(&v);                         // PIN_E_EXIST: had it; fine
    }
    struct soc_toast t[3];
    int k = soc_news(&seen, &st, t, 3);
    for (int i = 0; i < k; i++) pin_toast_post(t[i].title, t[i].body, 0, "self", t[i].arg);   // the OS merges bursts
    int b = soc_badge(&st);
    if (b != last_badge) { pin_micro_badge((uint32_t)b, 0); last_badge = b; }
    next_pulse = now + PULSE_US;
}

static int start_next(uint64_t now)
{
    if (mm_has() && !mmq.phase && soc->mm_wanted(mmq.game) == 1) {   // a multiplayer game is waiting
        char b[160];
        snprintf(b, sizeof b, "{\"game_id\":\"%.80s\"}", mmq.game);   /* ids are [a-z0-9.-] */
        if (net_start(&req, &acct, "POST", "/api/v1/mm/token", b, T_MMTOK) == 0) return 1;
    }
    if (soc && soc->outgoing_take) {              // a game is waiting on this one
        struct pin_social_outgoing o;
        if (soc->outgoing_take(&o) == 1 && soc_invite_body(body, sizeof body, &o) > 0)
            return net_start(&req, &acct, "POST", "/invites", body, T_INVITE) == 0;
    }
    if (soc && soc->taken_take) {
        char id[32], path[64];
        if (soc->taken_take(id) == 1) {
            snprintf(path, sizeof path, "/invites/%.31s/done", id);
            return net_start(&req, &acct, "POST", path, "{}", T_DONE) == 0;
        }
    }
    if (now < next_pulse) return 0;
    char game[PIN_SOCIAL_GAME] = "", detail[PIN_SOCIAL_TITLE] = "";
    if (soc && soc->playing) soc->playing(game, detail);
    if (soc_pulse_body(body, sizeof body, cursor, game, detail) < 0) return 0;
    if (net_start(&req, &acct, "POST", "/pulse", body, T_PULSE)) { next_pulse = now + RETRY_US; return 0; }
    return 1;
}

static int tick(uint32_t budget_us)
{
    (void)budget_us;
    uint64_t now = pin_time_us();
    if (req.busy) {
        net_pump();
        if (!net_poll(&req)) return 1;                 // more slices while a request is in flight
        if (req.tag == T_PULSE) pulse_done(now);
        if (req.tag == T_INVITE && req.status == 201) next_pulse = now;   // (cheap: shows it went)
        if (req.tag == T_MMTOK) mm_got(now);
    }
    if (mmq.phase == 1) { mm_resolve_step(now); if (mmq.phase) return 1; }
    return start_next(now);
}

int social_background(void)
{
    soc = social_api();
    struct pin_http_config cfg = { 0 };
    cfg.poll_budget_us = 800;                          // well inside a 2 ms slice
    pin_http_configure(&cfg);
    if (net_account_load(&acct)) publish(PIN_SOCIAL_S_SIGNED_OUT, 0);   // (signing in later: picked up after a restart)
    next_pulse = 0;
    return pin_micro_background(acct.ok ? tick : idle_tick);
}

int idle_tick(uint32_t budget_us) { (void)budget_us; return 0; }
