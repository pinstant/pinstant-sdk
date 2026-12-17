/* pin_mm.c - libpinmm: matchmaking through the store (/api/v1/mm) and direct,
 * encrypted UDP between the lobby's consoles. See pin_mm.h and
 * docs/matchmaking.md.
 *
 * Copyright (c) 2026 The Pinstant SDK authors
 * SPDX-License-Identifier: MIT
 */
#include <pinstant/pin.h>
#include <pinstant/pin_mm.h>
#include <pinstant/pin_http.h>
#include <pinstant/pin_social.h>
#include <stdio.h>
#include <string.h>
#include "json.h"
#include "mm_proto.h"

#define POLL_US        1000000ull     /* lobby poll while in one */
#define TOKEN_WAIT_US 15000000ull
#define STUN_WAIT_US   3000000ull
#define PROBE_US        250000ull
#define CONNECT_US    10000000ull     /* no answer by then: no direct path */
#define KEEPALIVE_US   2000000ull
#define RESP_MAX         16384
#define EVQ                 32
#define RXQ                 16

static const char NOPATH[] = "Couldn't connect directly to %s: your network or theirs blocks direct connections "
                             "(both behind carrier NAT?). Try another lobby or network.";

enum { PH_OFF, PH_TOKEN, PH_STUN, PH_READY };
enum { OP_NONE, OP_CREATE, OP_QUICK, OP_LIST, OP_JOIN, OP_POLL, OP_LEAVE, OP_START, OP_KICK, OP_INVITE };

struct peer {
    int      used, connected, failed;
    uint32_t ip; uint16_t port;            /* the address that answered */
    uint32_t cip[8]; uint16_t cport[8]; int nc;
    uint64_t since, next_probe, last_rx, next_ka;
    struct mm_replay rp;
};

static struct {
    int phase, op, in_lobby, started_seen;
    struct pin_mm_config c;
    char mode[33], vis[12], attrs[513], region[8];
    struct pin_social_mm tok;
    uint64_t t0, next_tok, next_poll;
    int udp;
    uint16_t port;
    uint32_t lan_ip, pub_ip; uint16_t pub_port;
    uint8_t txid[12];
    pin_http *h;
    char resp[RESP_MAX]; size_t rn;
    char body[1024];
    struct pin_mm_lobby lb;
    uint8_t key[32];
    uint32_t salt; uint64_t ctr;
    struct peer pr[PIN_MM_MAX_PLAYERS];
    struct pin_mm_event ev[EVQ]; unsigned evh, evt;
    struct { int slot; uint16_t n; uint8_t d[PIN_MM_MAX_PAYLOAD]; } rx[RXQ]; unsigned rxh, rxt;
    struct pin_mm_listing list[16]; int nlist;
    int pend_kind; char pend_arg[96];   /* a call asked for while another ran */
} M;

static json_tok_t T[512];

/* ------------------------------------------------------------------ events */
static void emit(int type, int slot, int value, const char *user, const char *text)
{
    if (M.evt - M.evh >= EVQ) M.evh++;                     /* full: the oldest goes */
    struct pin_mm_event *e = &M.ev[M.evt++ % EVQ];
    memset(e, 0, sizeof *e);
    e->type = type; e->slot = slot; e->value = value;
    if (user) snprintf(e->user, sizeof e->user, "%s", user);
    if (text) snprintf(e->text, sizeof e->text, "%s", text);
}

int pin_mm_event(struct pin_mm_event *ev)
{
    if (M.evh == M.evt) return 0;
    *ev = M.ev[M.evh++ % EVQ];
    return 1;
}

/* ------------------------------------------------------------------ HTTP */
static int busy(void) { return M.h != 0; }

static int request(int op, const char *method, const char *path, const char *body)
{
    if (M.phase != PH_READY) return PIN_MM_E_STATE;
    if (busy()) return PIN_MM_E_BUSY;
    if (pin_social_mm_token(&M.tok) != 1) return PIN_MM_E_SIGNED_OUT;   /* refreshed by the Social app */
    char url[PIN_SOCIAL_URL + 96];
    size_t sl = strlen(M.tok.store);
    while (sl && M.tok.store[sl - 1] == '/') sl--;
    snprintf(url, sizeof url, "%.*s/api/v1/mm%s", (int)sl, M.tok.store, path);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = url;
    rq.method = method;
    rq.bearer = M.tok.tok;
    if (body) { rq.body = body; rq.body_len = strlen(body); rq.content_type = "application/json"; }
    rq.buffer_bytes = RESP_MAX;
    rq.timeout_ms = 10000;
    rq.max_retries = op == OP_POLL || op == OP_LIST ? 3 : -1;
    M.rn = 0;
    if (pin_http_start(&rq, &M.h) != PIN_HTTP_OK) { M.h = 0; return PIN_MM_E_NET; }
    M.op = op;
    return PIN_MM_OK;
}

/* "cands": [...] of this console: LAN address and what STUN saw */
static void cands_json(char *out, size_t cap)
{
    char a[32], b[32];
    int n = 0;
    n += snprintf(out + n, cap - n, "[");
    if (M.lan_ip) { mm_cand_format(a, sizeof a, M.lan_ip, M.port); n += snprintf(out + n, cap - n, "\"%s\"", a); }
    if (M.pub_ip && M.pub_ip != M.lan_ip) {
        mm_cand_format(b, sizeof b, M.pub_ip, M.pub_port);
        n += snprintf(out + n, cap - n, "%s\"%s\"", M.lan_ip ? "," : "", b);
    }
    snprintf(out + n, cap - n, "]");
}

static void new_body(void)
{
    char cands[96], esc_mode[80], esc_attrs[1100];
    cands_json(cands, sizeof cands);
    json_escape(esc_mode, sizeof esc_mode, M.mode);
    json_escape(esc_attrs, sizeof esc_attrs, M.attrs);
    char reg[24] = "";
    if (M.region[0]) snprintf(reg, sizeof reg, ",\"region\":\"%s\"", M.region);
    snprintf(M.body, sizeof M.body, "{\"protocol\":%u,\"mode\":%s,\"max_players\":%u,\"visibility\":\"%s\","
             "\"attrs\":%s,\"drop_in\":%s,\"cands\":%s%s}", M.c.protocol, esc_mode, M.c.max_players, M.vis,
             esc_attrs, M.c.drop_in ? "true" : "false", cands, reg);
}

/* ------------------------------------------------------------------ peers */
static int my_peer_slots(int slot)       /* host-client: do I talk to this member? */
{
    if (slot == M.lb.my_slot) return 0;
    return M.lb.my_slot == M.lb.host_slot || slot == M.lb.host_slot;
}

static void peer_reset(int s)
{
    memset(&M.pr[s], 0, sizeof M.pr[s]);
}

static void send_pkt(int s, int type, const void *p, size_t n)
{
    struct peer *q = &M.pr[s];
    uint8_t pkt[PIN_MM_MAX_PAYLOAD + MM_OVERHEAD];
    struct mm_hdr h = { (uint8_t)type, (uint8_t)M.lb.my_slot, (uint8_t)s, M.salt, ++M.ctr };
    int len = mm_seal(M.key, &h, p, n, pkt, sizeof pkt);
    if (len < 0 || M.udp < 0) return;
    if (q->connected) { pin_abi()->net_udp_sendto(M.udp, q->ip, q->port, pkt, (uint64_t)len); return; }
    for (int i = 0; i < q->nc; i++) pin_abi()->net_udp_sendto(M.udp, q->cip[i], q->cport[i], pkt, (uint64_t)len);
}

static void peers_step(uint64_t now)
{
    if (!M.in_lobby) return;
    for (int i = 0; i < M.lb.n; i++) {
        int s = M.lb.m[i].slot;
        if (s < 0 || s >= PIN_MM_MAX_PLAYERS || !my_peer_slots(s)) continue;
        struct peer *q = &M.pr[s];
        if (!q->used) { q->used = 1; q->since = now; }
        if (q->connected) {
            if (now >= q->next_ka) { send_pkt(s, MM_T_KEEPALIVE, 0, 0); q->next_ka = now + KEEPALIVE_US; }
            continue;
        }
        if (q->failed) continue;
        if (now - q->since > CONNECT_US) {
            char t[200];
            snprintf(t, sizeof t, NOPATH, M.lb.m[i].display[0] ? M.lb.m[i].display : M.lb.m[i].user);
            q->failed = 1;
            emit(PIN_MM_EV_CONNECT_FAILED, s, 0, M.lb.m[i].user, t);
            continue;
        }
        if (now >= q->next_probe && q->nc) { send_pkt(s, MM_T_PROBE, 0, 0); q->next_probe = now + PROBE_US; }
    }
}

static int member_index(int slot)
{
    for (int i = 0; i < M.lb.n; i++) if (M.lb.m[i].slot == slot) return i;
    return -1;
}

static void on_packet(const uint8_t *p, size_t n, uint32_t ip, uint16_t port, uint64_t now)
{
    if (n >= 20 && p[0] == 0x01 && p[1] == 0x01) {                  /* STUN answer */
        uint32_t mip; uint16_t mport;
        if (mm_stun_parse(p, n, M.txid, &mip, &mport)) { M.pub_ip = mip; M.pub_port = mport; }
        return;
    }
    if (!M.in_lobby) return;
    struct mm_hdr h;
    uint8_t d[PIN_MM_MAX_PAYLOAD];
    int m = mm_open(M.key, p, n, &h, d, sizeof d);
    if (m < 0 || h.to != M.lb.my_slot || h.from >= PIN_MM_MAX_PLAYERS || !my_peer_slots(h.from)) return;
    int mi = member_index(h.from);
    if (mi < 0) return;
    struct peer *q = &M.pr[h.from];
    if (!mm_replay_check(&q->rp, h.salt, h.ctr)) return;
    q->last_rx = now;
    if (!q->connected) {
        q->connected = 1; q->ip = ip; q->port = port; q->failed = 0;
        M.lb.m[mi].connected = 1;
        emit(PIN_MM_EV_CONNECTED, h.from, 0, M.lb.m[mi].user, 0);
    }
    if (h.type == MM_T_PROBE) send_pkt(h.from, MM_T_ACK, 0, 0);
    if (h.type == MM_T_DATA && M.rxt - M.rxh < RXQ) {
        unsigned k = M.rxt++ % RXQ;
        M.rx[k].slot = h.from; M.rx[k].n = (uint16_t)m;
        memcpy(M.rx[k].d, d, (size_t)m);
    }
}

/* ------------------------------------------------------------------ lobby JSON */
static void lobby_from(const char *js, int n)
{
    struct pin_mm_lobby old = M.lb;
    int was_in = M.in_lobby;
    struct pin_mm_lobby l;
    memset(&l, 0, sizeof l);
    int64_t v;
    char you[32] = "", key[64] = "";
    json_get_str(js, T, n, 0, "id", l.id, sizeof l.id);
    json_get_str(js, T, n, 0, "mode", l.mode, sizeof l.mode);
    json_get_str(js, T, n, 0, "region", l.region, sizeof l.region);
    json_get_str(js, T, n, 0, "state", l.state, sizeof l.state);
    json_get_str(js, T, n, 0, "attrs", l.attrs, sizeof l.attrs);
    json_get_str(js, T, n, 0, "you", you, sizeof you);
    json_get_str(js, T, n, 0, "key", key, sizeof key);
    if (!json_get_int(js, T, n, 0, "protocol", &v)) l.protocol = (uint32_t)v;
    if (!json_get_int(js, T, n, 0, "max_players", &v)) l.max_players = (uint32_t)v;
    if (!json_get_int(js, T, n, 0, "host_epoch", &v)) l.host_epoch = (uint32_t)v;
    l.host_slot = l.my_slot = -1;
    int ms = json_obj_get(js, T, n, 0, "members");
    struct peer_c { uint32_t ip[8]; uint16_t port[8]; int nc; } pc[PIN_MM_MAX_PLAYERS];
    memset(pc, 0, sizeof pc);
    for (int i = 0; ms >= 0 && T[ms].type == JSON_ARR && i < T[ms].size && l.n < PIN_MM_MAX_PLAYERS; i++) {
        int e = json_arr_get(T, n, ms, i);
        if (e < 0) break;
        struct pin_mm_member *m = &l.m[l.n];
        json_get_str(js, T, n, e, "user", m->user, sizeof m->user);
        json_get_str(js, T, n, e, "display", m->display, sizeof m->display);
        if (json_get_int(js, T, n, e, "slot", &v) || v < 0 || v >= PIN_MM_MAX_PLAYERS) continue;
        m->slot = (int)v;
        int b = json_obj_get(js, T, n, e, "ready"), x = 0;
        if (b >= 0 && !json_bool(js, &T[b], &x)) m->ready = x;
        b = json_obj_get(js, T, n, e, "host"); x = 0;
        if (b >= 0 && !json_bool(js, &T[b], &x) && x) { m->host = 1; l.host_slot = m->slot; }
        if (!strcmp(m->user, you)) { m->me = 1; l.my_slot = m->slot; }
        int ca = json_obj_get(js, T, n, e, "cands");
        for (int k = 0; ca >= 0 && T[ca].type == JSON_ARR && k < T[ca].size && pc[m->slot].nc < 8; k++) {
            char cs[32];
            int ce = json_arr_get(T, n, ca, k);
            if (ce < 0 || json_str(js, &T[ce], cs, sizeof cs) < 0) continue;
            struct peer_c *p = &pc[m->slot];
            if (!mm_cand_parse(cs, &p->ip[p->nc], &p->port[p->nc])) p->nc++;
        }
        l.n++;
    }
    if (l.my_slot < 0) return;                                       /* not a member: ignore */
    if (key[0] && mm_b64_decode(key, M.key, sizeof M.key) != 32) return;
    if (!was_in || strcmp(old.id, l.id)) {                           /* a new lobby */
        for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) peer_reset(s);
        M.started_seen = 0;
        M.lb = l;
        M.in_lobby = 1;
        emit(PIN_MM_EV_JOINED, l.my_slot, 0, you, 0);
        old.n = 0;
    } else {
        for (int i = 0; i < l.n; i++) {                              /* keep link state */
            int oi = -1;
            for (int j = 0; j < old.n; j++) if (old.m[j].slot == l.m[i].slot && !strcmp(old.m[j].user, l.m[i].user)) oi = j;
            if (oi >= 0) l.m[i].connected = old.m[oi].connected;
            else emit(PIN_MM_EV_MEMBER_JOINED, l.m[i].slot, 0, l.m[i].user, 0);
        }
        for (int j = 0; j < old.n; j++) {
            int still = 0;
            for (int i = 0; i < l.n; i++) if (old.m[j].slot == l.m[i].slot && !strcmp(old.m[j].user, l.m[i].user)) still = 1;
            if (!still) { peer_reset(old.m[j].slot); emit(PIN_MM_EV_MEMBER_LEFT, old.m[j].slot, 0, old.m[j].user, 0); }
        }
        if (l.host_epoch != old.host_epoch) {          /* a new star: every link is made again */
            for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) peer_reset(s);
            for (int i = 0; i < l.n; i++) l.m[i].connected = 0;
            emit(PIN_MM_EV_HOST_CHANGED, l.host_slot, (int)l.host_epoch, 0, 0);
        }
        M.lb = l;
    }
    for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) {                   /* their addresses (they may change) */
        if (M.pr[s].connected) continue;
        memcpy(M.pr[s].cip, pc[s].ip, sizeof pc[s].ip);
        memcpy(M.pr[s].cport, pc[s].port, sizeof pc[s].port);
        M.pr[s].nc = pc[s].nc;
    }
    if (!strcmp(l.state, "playing") && !M.started_seen) { M.started_seen = 1; emit(PIN_MM_EV_STARTED, -1, 0, 0, 0); }
}

static void left(const char *why)
{
    if (!M.in_lobby) return;
    for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) if (M.pr[s].connected) send_pkt(s, MM_T_BYE, 0, 0);
    M.in_lobby = 0;
    memset(&M.lb, 0, sizeof M.lb);
    for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) peer_reset(s);
    emit(PIN_MM_EV_LEFT, -1, 0, 0, why);
}

static void list_from(const char *js, int n)
{
    M.nlist = 0;
    int a = json_obj_get(js, T, n, 0, "lobbies");
    for (int i = 0; a >= 0 && T[a].type == JSON_ARR && i < T[a].size && M.nlist < 16; i++) {
        int e = json_arr_get(T, n, a, i);
        if (e < 0) break;
        struct pin_mm_listing *o = &M.list[M.nlist++];
        memset(o, 0, sizeof *o);
        int64_t v;
        json_get_str(js, T, n, e, "id", o->id, sizeof o->id);
        json_get_str(js, T, n, e, "host", o->host, sizeof o->host);
        json_get_str(js, T, n, e, "mode", o->mode, sizeof o->mode);
        json_get_str(js, T, n, e, "region", o->region, sizeof o->region);
        json_get_str(js, T, n, e, "attrs", o->attrs, sizeof o->attrs);
        if (!json_get_int(js, T, n, e, "players", &v)) o->players = (int)v;
        if (!json_get_int(js, T, n, e, "max_players", &v)) o->max_players = (int)v;
    }
    emit(PIN_MM_EV_LIST, -1, M.nlist, 0, 0);
}

static void http_step(void)
{
    if (!M.h) return;
    for (;;) {                                          /* drain into resp */
        long r = pin_http_read(M.h, M.resp + M.rn, sizeof M.resp - 1 - M.rn);
        if (r <= 0) break;
        M.rn += (size_t)r;
        if (M.rn >= sizeof M.resp - 1) break;
    }
    int st = pin_http_state(M.h);
    if (st != PIN_HTTP_S_DONE && st != PIN_HTTP_S_FAILED) return;
    int status = pin_http_info(M.h)->status, err = pin_http_error(M.h), op = M.op;
    pin_http_close(M.h);
    M.h = 0; M.op = OP_NONE;
    M.resp[M.rn] = 0;
    if (st == PIN_HTTP_S_FAILED) {
        if (op != OP_POLL) emit(PIN_MM_EV_ERROR, -1, PIN_MM_E_NET, 0, pin_http_strerror(err));
        return;
    }
    int n = json_parse(M.resp, M.rn, T, 512);
    char msg[128] = "", code[32] = "";
    if (n > 0 && T[0].type == JSON_OBJ) {
        json_get_str(M.resp, T, n, 0, "error", msg, sizeof msg);
        json_get_str(M.resp, T, n, 0, "code", code, sizeof code);
    }
    if (status >= 400 || n <= 0) {
        if (op == OP_POLL && (!strcmp(code, "not_member") || status == 404)) { left("You are no longer in that lobby"); return; }
        if (op == OP_POLL) return;                       /* try again next second */
        emit(PIN_MM_EV_ERROR, -1, status, 0, msg[0] ? msg : "The store didn't answer as expected");
        return;
    }
    switch (op) {
    case OP_CREATE: case OP_QUICK: case OP_JOIN: case OP_POLL: case OP_START: case OP_KICK:
        lobby_from(M.resp, n); break;
    case OP_LIST: list_from(M.resp, n); break;
    case OP_LEAVE: left(0); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ setup */
static uint32_t rnd32(void)
{
    uint32_t v = 0;
    pin_abi()->sys_random(&v, sizeof v);
    return v;
}

int pin_mm_init(const struct pin_mm_config *c)
{
    pin_mm_shutdown();
    if (!c || c->max_players < 2 || c->max_players > PIN_MM_MAX_PLAYERS) return PIN_MM_E_INVAL;
    struct pin_social_mm probe;
    int t = pin_social_mm_token(&probe);
    if (t == PIN_E_NOSYS || t == PIN_E_ACCES) return PIN_MM_E_NOSYS;
    if (t == PIN_E_NOTCONN) return PIN_MM_E_SIGNED_OUT;
    memset(&M, 0, sizeof M);
    M.c = *c;
    snprintf(M.mode, sizeof M.mode, "%s", c->mode ? c->mode : "");
    snprintf(M.vis, sizeof M.vis, "%s", c->visibility && c->visibility[0] ? c->visibility : "public");
    snprintf(M.attrs, sizeof M.attrs, "%s", c->attrs ? c->attrs : "");
    snprintf(M.region, sizeof M.region, "%s", c->region ? c->region : "");
    M.udp = -1;
    for (int tries = 0; tries < 8 && M.udp < 0; tries++) {           /* a known port: the LAN candidate needs it */
        M.port = c->port ? c->port : (uint16_t)(49152 + rnd32() % 16000);
        M.udp = pin_abi()->net_udp_open(M.port);
        if (c->port) break;
    }
    if (M.udp < 0) return PIN_MM_E_NET;
    struct pin_net_info ni;
    memset(&ni, 0, sizeof ni);
    ni.size = sizeof ni;
    if (pin_abi()->net_info(&ni) == 0) memcpy(&M.lan_ip, ni.ipv4, 4);
    M.salt = rnd32() | 1;
    M.phase = PH_TOKEN;
    M.t0 = pin_time_us();
    return PIN_MM_OK;
}

void pin_mm_shutdown(void)
{
    if (M.phase == PH_OFF) return;
    /* no leave call (it could not finish here): peers are told, the store drops us within 20 s */
    if (M.in_lobby) for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++) if (M.pr[s].connected) send_pkt(s, MM_T_BYE, 0, 0);
    if (M.h) pin_http_close(M.h);
    if (M.udp >= 0) pin_abi()->net_close(M.udp);
    memset(&M, 0, sizeof M);
    M.udp = -1;
}

int pin_mm_poll(void)
{
    if (M.phase == PH_OFF) return PIN_MM_E_STATE;
    uint64_t now = pin_time_us();
    pin_http_poll();
    if (M.phase == PH_TOKEN && now >= M.next_tok) {
        int t = pin_social_mm_token(&M.tok);
        if (t == 1) {
            M.phase = PH_STUN; M.t0 = now;
            pin_abi()->sys_random(M.txid, sizeof M.txid);
            uint8_t rq[MM_STUN_REQ_LEN];
            mm_stun_request(rq, M.txid);
            for (uint32_t i = 0; i < M.tok.n_stun && i < PIN_SOCIAL_STUN_MAX; i++)
                pin_abi()->net_udp_sendto(M.udp, M.tok.stun_ip[i], M.tok.stun_port[i], rq, sizeof rq);
        } else if (t < 0 || now - M.t0 > TOKEN_WAIT_US) {
            emit(PIN_MM_EV_ERROR, -1, t < 0 ? t : PIN_MM_E_SIGNED_OUT, 0,
                 t == PIN_E_NOTCONN ? "Sign in to a store (Settings > Stores) to play online"
                                    : "Couldn't get online play ready: is the Social app installed?");
            M.phase = PH_OFF;
            return PIN_MM_E_SIGNED_OUT;
        }
        M.next_tok = now + 500000;
    }
    uint8_t buf[PIN_MM_MAX_PAYLOAD + MM_OVERHEAD + 64];
    for (int k = 0; k < 64; k++) {                                  /* bounded per frame */
        uint32_t ip; uint16_t port;
        int64_t n = pin_abi()->net_udp_recvfrom(M.udp, buf, sizeof buf, &ip, &port);
        if (n <= 0) break;
        on_packet(buf, (size_t)n, ip, port, now);
    }
    if (M.phase == PH_STUN && (M.pub_ip || now - M.t0 > STUN_WAIT_US || !M.tok.n_stun)) {
        M.phase = PH_READY;
        emit(PIN_MM_EV_READY, -1, M.pub_ip != 0, 0, 0);
    }
    http_step();
    if (M.in_lobby && !busy() && now >= M.next_poll) {
        char path[64], cands[96];
        cands_json(cands, sizeof cands);
        snprintf(path, sizeof path, "/lobbies/%s/poll", M.lb.id);
        snprintf(M.body, sizeof M.body, "{\"cands\":%s}", cands);
        if (request(OP_POLL, "POST", path, M.body) == PIN_MM_OK) M.next_poll = now + POLL_US;
    }
    peers_step(now);
    return PIN_MM_OK;
}

/* ------------------------------------------------------------------ calls */
int pin_mm_quick(void)  { if (M.in_lobby) return PIN_MM_E_STATE; new_body(); return request(OP_QUICK, "POST", "/quick", M.body); }
int pin_mm_create(void) { if (M.in_lobby) return PIN_MM_E_STATE; new_body(); return request(OP_CREATE, "POST", "/lobbies", M.body); }

int pin_mm_list(void)
{
    char path[160], mode[80];
    size_t k = 0;
    for (const char *s = M.mode; *s && k + 4 < sizeof mode; s++) {   /* mode is [A-Za-z0-9._:-]: ':' encoded */
        if (*s == ':') { memcpy(mode + k, "%3A", 3); k += 3; } else mode[k++] = *s;
    }
    mode[k] = 0;
    snprintf(path, sizeof path, "/lobbies?protocol=%u&mode=%s%s%s", M.c.protocol, mode, M.region[0] ? "&region=" : "", M.region);
    return request(OP_LIST, "GET", path, 0);
}

int pin_mm_listed(struct pin_mm_listing *out, int max)
{
    int n = M.nlist < max ? M.nlist : max;
    if (out && n > 0) memcpy(out, M.list, (size_t)n * sizeof *out);
    return M.nlist;
}

static int id_ok(const char *id)
{
    size_t n = 0;
    for (; id && id[n]; n++) if (!((id[n] >= '0' && id[n] <= '9') || (id[n] >= 'a' && id[n] <= 'f'))) return 0;
    return n > 0 && n < 24;
}

static int join_with(const char *lid, const char *ticket)
{
    if (M.in_lobby) return PIN_MM_E_STATE;
    if (!id_ok(lid)) return PIN_MM_E_INVAL;
    char path[64], cands[96], tk[64] = "";
    cands_json(cands, sizeof cands);
    if (ticket) json_escape(tk, sizeof tk, ticket);
    snprintf(path, sizeof path, "/lobbies/%s/join", lid);
    snprintf(M.body, sizeof M.body, "{\"cands\":%s%s%s}", cands, ticket ? ",\"ticket\":" : "", ticket ? tk : "");
    return request(OP_JOIN, "POST", path, M.body);
}

int pin_mm_join(const char *lobby_id) { return join_with(lobby_id, 0); }

int pin_mm_join_invite(const void *data, uint32_t len)
{
    /* the store's invite data is base64 of "mm1:<lobby>:<ticket>"; SOC1 hands the decoded bytes */
    char s[128];
    if (!data || len < 6 || len >= sizeof s) return PIN_MM_E_INVAL;
    memcpy(s, data, len); s[len] = 0;
    if (strncmp(s, "mm1:", 4)) return PIN_MM_E_INVAL;
    char *lid = s + 4, *tk = strchr(lid, ':');
    if (!tk) return PIN_MM_E_INVAL;
    *tk++ = 0;
    for (char *c = tk; *c; c++) if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '-' || *c == '_')) return PIN_MM_E_INVAL;
    return join_with(lid, tk);
}

static int lobby_call(int op, const char *what, const char *body)
{
    if (!M.in_lobby) return PIN_MM_E_STATE;
    char path[64];
    snprintf(path, sizeof path, "/lobbies/%s/%s", M.lb.id, what);
    return request(op, "POST", path, body ? body : "{}");
}

int pin_mm_leave(void) { return lobby_call(OP_LEAVE, "leave", 0); }
int pin_mm_start(void) { if (M.lb.my_slot != M.lb.host_slot) return PIN_MM_E_STATE; return lobby_call(OP_START, "start", 0); }

int pin_mm_ready(int ready)
{
    snprintf(M.body, sizeof M.body, "{\"ready\":%s}", ready ? "true" : "false");
    return lobby_call(OP_POLL, "poll", M.body);
}

static int user_call(int op, const char *what, const char *user)
{
    char u[80];
    if (!user || !user[0] || strlen(user) > 31) return PIN_MM_E_INVAL;
    json_escape(u, sizeof u, user);
    snprintf(M.body, sizeof M.body, "{\"user\":%s}", u);
    return lobby_call(op, what, M.body);
}

int pin_mm_kick(const char *user) { if (M.lb.my_slot != M.lb.host_slot) return PIN_MM_E_STATE; return user_call(OP_KICK, "kick", user); }
int pin_mm_invite(const char *friend_user) { return user_call(OP_INVITE, "invite", friend_user); }

const struct pin_mm_lobby *pin_mm_lobby(void) { return M.in_lobby ? &M.lb : 0; }

/* ------------------------------------------------------------------ data */
int pin_mm_send(int slot, const void *p, size_t n)
{
    if (!M.in_lobby) return PIN_MM_E_STATE;
    if (n > PIN_MM_MAX_PAYLOAD || (n && !p)) return PIN_MM_E_INVAL;
    if (slot < 0 || slot >= PIN_MM_MAX_PLAYERS || !my_peer_slots(slot) || !M.pr[slot].connected) return PIN_MM_E_NOPEER;
    send_pkt(slot, MM_T_DATA, p, n);
    return PIN_MM_OK;
}

int pin_mm_broadcast(const void *p, size_t n)
{
    if (!M.in_lobby) return PIN_MM_E_STATE;
    int sent = 0;
    for (int s = 0; s < PIN_MM_MAX_PLAYERS; s++)
        if (my_peer_slots(s) && M.pr[s].connected && pin_mm_send(s, p, n) == PIN_MM_OK) sent++;
    return sent ? PIN_MM_OK : PIN_MM_E_NOPEER;
}

long pin_mm_recv(int *slot, void *buf, size_t cap)
{
    if (M.rxh == M.rxt) return 0;
    unsigned k = M.rxh++ % RXQ;
    size_t n = M.rx[k].n < cap ? M.rx[k].n : cap;
    if (slot) *slot = M.rx[k].slot;
    memcpy(buf, M.rx[k].d, n);
    return (long)n;
}
