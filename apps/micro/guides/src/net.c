// net.c - GETs to the wiki's API over pin_http, with our own User-Agent (the
// MediaWiki API etiquette: say who you are). SPDX-License-Identifier: MIT
#include "net.h"
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_http.h>
#include "gd.h"

int net_get(struct net_req *r, const char *url, int tag)
{
    if (r->busy) return -1;
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.method = "GET";
    rq.url = url;
    rq.headers = "User-Agent: " GD_UA "\r\nAccept: application/json\r\n";
    rq.timeout_ms = 20000;
    rq.max_retries = 1;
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
            size_t c = r->cap ? r->cap : 65536;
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
        if (left) return 0;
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
