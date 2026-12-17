// test_http_clock.c - libpinsys http.c must never tell the time through a
// transport that has been freed.
//
// OS 7 RC crash: the dashboard's bridges each fetch through their own guarded
// transport (pin_bridge_close frees it). http.c kept the transport of the last
// request it started as its clock, so after a bridge closed (the dashboard
// closes them when it launches something) the next http_poll called through
// freed memory: the console jumped to 0x24 / 0x...0bad when the dashboard came
// back from a modal app. Built and run by run_http_clock_test.py.
// SPDX-License-Identifier: MIT
#include "http.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, runs;
#define CHECK(c, what) do { runs++; if (!(c)) { fails++; printf("  FAIL %s\n", what); } else printf("  ok   %s\n", what); } while (0)

struct fake { const char *name; int now_calls; int dead; int bad_calls; uint32_t ms; };

static uint32_t f_now(void *c)
{
    struct fake *f = c;
    if (f->dead) f->bad_calls++;          // the freed transport: must never be asked
    f->now_calls++;
    return f->ms += 5;
}
static int f_resolve_start(void *c, const char *h) { (void)c; (void)h; return 0; }
static int f_resolve_result(void *c, int h, uint32_t *ip) { (void)c; (void)h; *ip = 0x0100007f; return 0; }   // pending
static void f_resolve_cancel(void *c, int h) { (void)c; (void)h; }
static int f_connect(void *c, uint32_t ip, uint16_t port, int tls, const char *host) { (void)c; (void)ip; (void)port; (void)tls; (void)host; return -1; }
static int f_state(void *c, int h) { (void)c; (void)h; return -1; }
static long f_send(void *c, int h, const void *p, size_t n) { (void)c; (void)h; (void)p; (void)n; return -1; }
static long f_recv(void *c, int h, void *p, size_t n) { (void)c; (void)h; (void)p; (void)n; return -1; }
static void f_close(void *c, int h, int abort) { (void)c; (void)h; (void)abort; }

static struct http_transport make(struct fake *f)
{
    struct http_transport t = { f, f_resolve_start, f_resolve_result, f_resolve_cancel, f_connect,
                                f_state, f_send, f_recv, f_close, f_now };
    return t;
}

// A bridge's life: a request on its own transport, cancelled, the transport
// closed and freed; then the program keeps polling (and starts other requests).
static void bridge_cycle(int with_global, const char *label)
{
    char what[160];
    struct fake gf = { "global" }, bf = { "bridge" };
    struct http_transport g = make(&gf);
    http_set_transport(with_global ? &g : 0);
    struct http_transport *guard = malloc(sizeof *guard);
    *guard = make(&bf);

    http_req r;
    http_req_init(&r, "GET", "http://example.invalid/x");
    r.transport = guard;
    CHECK(http_request(&r) == HTTP_OK, "a request on a bridge's own transport starts");
    http_poll();
    http_cancel(&r);
    http_close_idle_transport(guard);      // pin_bridge_close: then the transport is freed
    bf.dead = 1;                           // (kept allocated so the test can see a call)
    for (int i = 0; i < 5; i++) http_poll();
    snprintf(what, sizeof what, "%s: polling after the bridge closed never calls its transport", label);
    CHECK(bf.bad_calls == 0, what);

    if (with_global) {                     // the program carries on with the global transport
        http_req q;
        http_req_init(&q, "GET", "http://example.invalid/y");
        CHECK(http_request(&q) == HTTP_OK, "a request on the global transport starts");
        int before = gf.now_calls;
        for (int i = 0; i < 3; i++) http_poll();
        snprintf(what, sizeof what, "%s: the clock is the global transport's", label);
        CHECK(gf.now_calls > before && bf.bad_calls == 0, what);
        http_cancel(&q);
    }
    free(guard);
    http_set_transport(0);
}

int main(void)
{
    printf("http clock test\n");
    bridge_cycle(1, "with a global transport");
    bridge_cycle(0, "bridge transport only");
    // two bridges: one closes while the other's request still runs
    {
        struct fake af = { "a" }, bf = { "b" };
        struct http_transport *a = malloc(sizeof *a), *b = malloc(sizeof *b);
        *a = make(&af); *b = make(&bf);
        http_req ra, rb;
        http_req_init(&ra, "GET", "http://example.invalid/a"); ra.transport = a;
        http_req_init(&rb, "GET", "http://example.invalid/b"); rb.transport = b;
        CHECK(http_request(&ra) == HTTP_OK && http_request(&rb) == HTTP_OK, "two bridges' requests start");
        http_cancel(&rb);
        http_close_idle_transport(b);
        bf.dead = 1;
        int before = af.now_calls;
        for (int i = 0; i < 3; i++) http_poll();
        CHECK(bf.bad_calls == 0 && af.now_calls > before, "one bridge closed: the clock moves to the other's running request");
        http_cancel(&ra);
        free(a); free(b);
    }
    printf("%d checks, %d failed\n", runs, fails);
    return fails ? 1 : 0;
}
