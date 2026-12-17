// net.c - the store over pin_http: pollable, so neither the background tick
// (2 ms slices) nor the UI ever waits on the network. SPDX-License-Identifier: MIT
#include "net.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_http.h>
#include <pinstant/pinsys.h>

int net_account_load(struct net_account *a)
{
    static int inited;
    memset(a, 0, sizeof *a);
    if (!inited) { pinsys_init(0); inited = 1; }
    int i = pinsys_store_active();
    struct pinsys_store st;
    if (i < 0 || pinsys_store_get(i, &st)) return -1;
    snprintf(a->url, sizeof a->url, "%s", st.url);
    snprintf(a->user, sizeof a->user, "%s", st.user_name);
    a->ok = st.signed_in && pinsys_store_bearer(i, a->token, sizeof a->token) > 0;
    return a->ok ? 0 : -1;
}

int net_start(struct net_req *r, const struct net_account *a, const char *method, const char *path, const char *json, int tag)
{
    if (r->busy) return -1;
    char url[512];
    if (!strncmp(path, "/api/", 5)) snprintf(url, sizeof url, "%s%s", a->url, path);   /* another API (matchmaking) */
    else snprintf(url, sizeof url, "%s/api/v1/social%s", a->url, path);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.method = method;
    rq.url = url;
    rq.headers = "Accept: application/json\r\n";
    rq.bearer = a->token;
    if (json) { rq.content_type = "application/json"; rq.body = json; rq.body_len = strlen(json); }
    rq.timeout_ms = 15000;
    rq.max_retries = strcmp(method, "GET") ? -1 : 2;   // a POST is never sent twice
    pin_http *h = 0;
    int e = pin_http_start(&rq, &h);
    r->n = 0; r->status = 0; r->err = 0; r->tag = tag;
    if (e != PIN_HTTP_OK) { r->err = e; r->busy = 0; return e; }
    r->h = h; r->busy = 1;
    return 0;
}

int net_poll(struct net_req *r)
{
    if (!r->busy) return 1;
    pin_http *h = r->h;
    for (;;) {
        size_t avail;
        const void *p = pin_http_peek(h, &avail);
        if (!p || !avail) break;
        if (r->n + avail + 1 > r->cap) {
            size_t c = r->cap ? r->cap : 16384;
            while (c < r->n + avail + 1) c *= 2;
            char *q = c <= NET_BODY_MAX ? realloc(r->buf, c) : 0;
            if (!q) { r->err = PIN_HTTP_E_NOMEM; goto done; }
            r->buf = q; r->cap = c;
        }
        memcpy(r->buf + r->n, p, avail);
        r->n += avail;
        pin_http_consume(h, avail);
    }
    int st = pin_http_state(h);
    if (st == PIN_HTTP_S_FAILED) { r->err = pin_http_error(h); goto done; }
    if (st != PIN_HTTP_S_DONE) return 0;
    {
        size_t left;
        pin_http_peek(h, &left);
        if (left) return 0;                          // read the rest next time
    }
    r->status = pin_http_info(h)->status;
done:
    if (r->buf) r->buf[r->n] = 0;
    else { r->buf = malloc(1); if (r->buf) { r->buf[0] = 0; r->cap = 1; } }
    pin_http_close(h);
    r->h = 0; r->busy = 0;
    return 1;
}

void net_cancel(struct net_req *r)
{
    if (r->busy) pin_http_close(r->h);
    r->h = 0; r->busy = 0;
}

void net_pump(void) { pin_http_poll(); }
