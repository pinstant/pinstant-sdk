// http_worker.c - see http_worker.h.
//
// Copyright (C) 2026 The Pinstant authors.
// SPDX-License-Identifier: MIT
#include "http_worker.h"
#include <string.h>

#define W(x) ((struct http_worker *)(x))

// Lookups: the request itself is the handle (its ticket). resolve_result
// sleeps up to wait_us in the kernel, then answers "pending" with a fresh
// lookup ticket kept in the slot table below.
#define NLOOK 8
static struct { int used; int64_t ticket; uint32_t ip; int state; } look[NLOOK];   // state: 0 pending, 1 ok, <0 err

static int w_resolve_start(void *x, const char *host)
{
    struct http_worker *w = W(x);
    int i = 0;
    while (i < NLOOK && look[i].used) i++;
    if (i == NLOOK) return -1;
    struct pin_req r = pin_req_make(PIN_REQ_NET_RESOLVE, 0, 0, 0);
    r.str = host;
    r.timeout_us = 10000000;
    int64_t t = w->rq->submit(&r);
    if (t < 0) return -1;
    look[i].used = 1; look[i].ticket = t; look[i].state = 0;
    return i;
}

static int w_resolve_result(void *x, int h, uint32_t *ip)
{
    struct http_worker *w = W(x);
    if (h < 0 || h >= NLOOK || !look[h].used) return -1;
    if (look[h].state == 0) {
        int e = w->rq->wait(look[h].ticket, w->wait_us);
        if (e == PIN_E_TIMEDOUT) return 0;
        int64_t r = e ? e : w->rq->finish(look[h].ticket, &look[h].ip, sizeof look[h].ip);
        if (r == PIN_E_AGAIN) return 0;
        look[h].state = r == 1 ? 1 : -1;
    }
    int st = look[h].state;
    if (st == 1) *ip = look[h].ip;
    look[h].used = 0;
    return st;
}

static void w_resolve_cancel(void *x, int h)
{
    if (h < 0 || h >= NLOOK || !look[h].used) return;
    if (look[h].state == 0) W(x)->rq->cancel(look[h].ticket);
    look[h].used = 0;
}

static int w_connect(void *x, uint32_t ip, uint16_t port, int tls, const char *host)
{
    (void)host;
    if (tls) return -1;                               // plain http only (http_worker.h)
    int s = pin_req_connect(W(x)->rq, ip, port);
    return s < 0 ? -1 : s;
}

static int w_state(void *x, int h)
{
    struct http_worker *w = W(x);
    int st = pin_req_net_state(w->rq, h, w->wait_us);
    if (st == PIN_E_EOF) return HTTP_T_PEER_CLOSED;
    return st < 0 ? -1 : st;                          // PIN_NET_S_* == HTTP_T_*
}

static long w_send(void *x, int h, const void *p, size_t n)
{
    struct http_worker *w = W(x);
    if (n > PIN_REQ_MAX_DATA) n = PIN_REQ_MAX_DATA;
    int64_t k = pin_req_send(w->rq, h, p, n, w->wait_us);
    return k < 0 ? -1 : (long)k;
}

static long w_recv(void *x, int h, void *p, size_t n)
{
    struct http_worker *w = W(x);
    if (n > PIN_REQ_MAX_DATA) n = PIN_REQ_MAX_DATA;
    int64_t k = pin_req_recv(w->rq, h, p, n, w->wait_us);
    if (k == PIN_E_EOF) return HTTP_T_EOF;
    return k < 0 ? -1 : (long)k;
}

static void w_close(void *x, int h, int abort)
{
    pin_req_net_close(W(x)->rq, h, abort);
}

static uint32_t w_now(void *x) { return (uint32_t)(W(x)->clock_us() / 1000); }

void http_worker_init(struct http_worker *w, const struct pin_req_api *rq, uint64_t (*clock_us)(void))
{
    memset(w, 0, sizeof *w);
    w->rq = rq;
    w->clock_us = clock_us;
    w->wait_us = 20000;
    w->t = (struct http_transport){ w, w_resolve_start, w_resolve_result, w_resolve_cancel, w_connect,
                                    w_state, w_send, w_recv, w_close, w_now };
}

// ---------------------------------------------------------------- GET --
struct get_ctx { uint8_t *buf; size_t cap, len; int done, err; };

static int get_data(http_req *r, const void *d, size_t n)
{
    struct get_ctx *g = r->user;
    if (n > g->cap - g->len) { memcpy(g->buf + g->len, d, g->cap - g->len); g->len = g->cap; return -1; }
    memcpy(g->buf + g->len, d, n);
    g->len += n;
    return 0;
}
static void get_done(http_req *r, int err) { struct get_ctx *g = r->user; g->done = 1; g->err = err; }

int http_worker_get(struct http_worker *w, const char *url, void *buf, size_t cap,
                    size_t *len, int *status, int (*yield)(void))
{
    static http_req req;                              // ~10 KB: off the worker's stack
    struct get_ctx g = { buf, cap, 0, 0, 0 };
    http_req_init(&req, "GET", url);
    req.transport = &w->t;
    req.on_data = get_data;
    req.on_done = get_done;
    req.user = &g;
    int e = http_request(&req);
    if (e != HTTP_OK) return e;
    while (!g.done) {
        http_poll();                                  // each socket call sleeps in the kernel, not here
        if (yield) yield();
    }
    http_close_idle_transport(&w->t);
    if (len) *len = g.len;
    if (status) *status = req.status;
    return g.err;
}
