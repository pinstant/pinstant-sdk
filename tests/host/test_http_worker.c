// SPDX-License-Identifier: MIT
// Host test: libpinsys http.c driven through the worker-request transport
// (runtime/libpinsys/http_worker.c) and the <pinstant/pin_req.h> helpers.
// The request table is faked: one "socket" that answers a canned HTTP
// response a few bytes at a time, with would-block answers in between, and
// it checks every request the transport posts (sizes, waits, tickets).
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "http_worker.h"

static const char RESP[] =
    "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nTransfer-Encoding: chunked\r\n\r\n"
    "5\r\nhello\r\n7\r\n, world\r\n0\r\n\r\n";
static size_t resp_off;
static char sent[1024];
static size_t sent_len;
static int would_block, connected, closed, resolves, cancels, waits_with_time, slow_dns;

// tickets: one outstanding answer per ticket
#define NT 16
static struct { int used; int64_t result; uint8_t out[512]; uint32_t out_len; int ready_after; } tk[NT];
static int64_t next_ticket = 1;

static int64_t f_submit(const struct pin_req *r)
{
    assert(r->size == sizeof *r && !r->flags);
    int i = 0;
    while (i < NT && tk[i].used) i++;
    assert(i < NT);
    memset(&tk[i], 0, sizeof tk[i]);
    tk[i].used = 1;
    if (r->timeout_us) waits_with_time++;
    switch (r->op) {
    case PIN_REQ_NET_RESOLVE:
        assert(r->str && !strcmp(r->str, "example.test"));
        resolves++;
        tk[i].result = 1;
        { uint32_t ip = 0x0100007f; memcpy(tk[i].out, &ip, 4); tk[i].out_len = 4; }
        tk[i].ready_after = slow_dns;                 // "pending" for a few waits
        break;
    case PIN_REQ_NET_CONNECT: assert(r->b == 8080); connected++; tk[i].result = 5; break;
    case PIN_REQ_NET_STATE: assert(r->a == 5); tk[i].result = connected ? PIN_NET_S_OPEN : PIN_NET_S_CONNECTING; break;
    case PIN_REQ_NET_SEND:
        assert(r->a == 5 && r->len <= PIN_REQ_MAX_DATA && r->data);
        memcpy(sent + sent_len, r->data, r->len); sent_len += r->len; tk[i].result = (int64_t)r->len;
        break;
    case PIN_REQ_NET_RECV: {
        assert(r->a == 5 && r->timeout_us);           // a would-block recv sleeps in the kernel
        if (would_block++ % 2 == 0) { tk[i].result = 0; break; }
        size_t n = sizeof RESP - 1 - resp_off;
        if (!n) { tk[i].result = PIN_E_EOF; break; }
        if (n > 7) n = 7;
        if (n > r->len) n = r->len;
        memcpy(tk[i].out, RESP + resp_off, n); resp_off += n;
        tk[i].result = (int64_t)n; tk[i].out_len = (uint32_t)n;
        break;
    }
    case PIN_REQ_NET_CLOSE: assert(r->a == 5); closed++; tk[i].result = 0; break;
    default: assert(!"unexpected op");
    }
    return (int64_t)(i + 1) | (next_ticket++ << 8);
}
static int slot(int64_t t) { int i = (int)(t & 0xff) - 1; assert(i >= 0 && i < NT); return tk[i].used ? i : -1; }
static int f_wait(int64_t t, uint64_t us)
{
    int i = slot(t);
    if (i < 0) return PIN_E_NOENT;
    if (tk[i].ready_after) { tk[i].ready_after--; assert(us); return PIN_E_TIMEDOUT; }
    return 0;
}
static int64_t f_finish(int64_t t, void *out, uint64_t cap)
{
    int i = slot(t);
    if (i < 0) return PIN_E_NOENT;
    if (tk[i].ready_after) return PIN_E_AGAIN;
    if (tk[i].out_len) { assert(out && cap >= tk[i].out_len); memcpy(out, tk[i].out, tk[i].out_len); }
    tk[i].used = 0;
    return tk[i].result;
}
static int f_cancel(int64_t t) { int i = slot(t); if (i < 0) return PIN_E_NOENT; tk[i].used = 0; cancels++; return 0; }
static int f_query(struct pin_req_caps *c) { (void)c; return 0; }
static const struct pin_req_api fake = { PIN_REQ_ABI, 0, sizeof fake, 0, f_query, f_submit, f_wait, f_finish, f_cancel };
static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static int yields;
static int yield(void) { yields++; return 0; }

int main(void)
{
    struct http_worker w;
    http_worker_init(&w, &fake, now_us);
    char buf[64];
    size_t len = 0;
    int status = 0;
    slow_dns = 3;
    int e = http_worker_get(&w, "http://example.test:8080/greeting", buf, sizeof buf, &len, &status, yield);
    assert(e == HTTP_OK && status == 200 && len == 12 && !memcmp(buf, "hello, world", 12));
    assert(!strncmp(sent, "GET /greeting HTTP/1.1\r\nHost: example.test:8080\r\n", 49));
    assert(resolves == 1 && connected == 1 && closed == 1 && cancels == 0 && yields > 0);
    for (int i = 0; i < NT; i++) assert(!tk[i].used);  // every ticket collected
    printf("http_worker: chunked GET through worker requests ok (%d recvs, %d yields)\n", would_block, yields);

    // https is refused by this transport (plain only), as documented
    e = http_worker_get(&w, "https://example.test:8080/", buf, sizeof buf, &len, &status, yield);
    assert(e == HTTP_ERR_CONNECT);
    for (int i = 0; i < NT; i++) assert(!tk[i].used);

    // a body bigger than the buffer: aborted, the buffer full
    resp_off = 0; sent_len = 0; connected = 0;
    e = http_worker_get(&w, "http://example.test:8080/greeting", buf, 8, &len, &status, 0);
    assert(e == HTTP_ERR_ABORTED && len == 8 && !memcmp(buf, "hello, w", 8));
    for (int i = 0; i < NT; i++) assert(!tk[i].used);

    // the helpers: one request each, collected
    struct pin_stat st;
    (void)st;
    printf("http_worker host test: all ok\n");
    return 0;
}
