// test_https.c - host tests for libpinhttp (<pinstant/pin_http.h>) against
// tests/host/https/server.py. Run by tests/host/run_https_tests.py.
//
//   test_https.exe BASEPORT CERTDIR [only-test-name]
//
// Covers the five acceptance tests of the Pintube SDK request, section 1:
// verified GET + form POST, certificate/time/entropy rejections, streaming
// with a stalled consumer, ranges + redirects + credential stripping, and
// cancel/reconnect without leaks.
// SPDX-License-Identifier: MIT
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <direct.h>
#include <pinstant/pin_abi.h>
#include <pinstant/pin_http.h>
#include <pinstant/pinsys.h>
#include "sha256.h"

void host_abi_init(void);
void host_set_time_quality(int q);
void host_set_random_fail(int n);
unsigned host_random_calls(void);
int host_open_sockets(void);
int host_open_resolves(void);
void host_set_card(const char *p);
struct http_transport;
void pinsys_set_tls(const struct http_transport *t, const char *(*describe)(int terr));   // libpinsys internal
extern const struct pin_abi *__pin_abi;

#define TEST_UTC 1796515200LL                   // 2026-12-06 00:00:00 UTC

static int base, fails, checks;
static char certdir[512];
static char *root_pem;
static size_t root_len;
static const char *only;

static void check(int cond, const char *what)
{
    checks++;
    printf("  %s %s\n", cond ? "ok  " : "FAIL", what);
    if (!cond) fails++;
}

static uint64_t now_us(void) { return __pin_abi->time_us(); }

static char *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(2); }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    fread(b, 1, (size_t)n, f);
    fclose(f);
    b[n] = 0;
    if (len) *len = (size_t)n + 1;
    return b;
}

static void url(char *o, size_t cap, int port_off, const char *path, int https)
{
    snprintf(o, cap, "%s://localhost:%d%s", https ? "https" : "http", base + port_off, path);
}

static uint8_t pat(uint64_t i) { return (uint8_t)((i * 31 + 7) % 251); }

static void use_test_roots(void)
{
    struct pin_http_config c = { 0 };
    c.extra_ca_pem = root_pem;
    c.extra_ca_pem_len = root_len;
    c.flags = PIN_HTTP_CFG_ONLY_EXTRA_CA;
    c.time_wait_ms = 300;
    int e = pin_http_configure(&c);
    if (e) printf("  configure: %s\n", pin_http_strerror(e));
}

// Poll + read to the end. -> PIN_HTTP_OK or the error; body in out (cap), *got.
static uint32_t worst_poll_us;
static int run(pin_http *h, uint8_t *out, size_t cap, size_t *got, int max_ms)
{
    size_t n = 0;
    uint64_t t_end = now_us() + (uint64_t)max_ms * 1000;
    for (;;) {
        uint64_t t0 = now_us();
        int st0 = pin_http_state(h);
        pin_http_poll();
        uint32_t d = (uint32_t)(now_us() - t0);
        if (d > worst_poll_us) worst_poll_us = d;
        if (getenv("PH_SLOW") && d > 1500) printf("       slow poll %u us in state %d -> %d\n", d, st0, pin_http_state(h));
        uint8_t tmp[8192];
        long k;
        while ((k = pin_http_read(h, tmp, sizeof tmp)) > 0) {
            size_t c = (size_t)k;
            if (out && n + c <= cap) memcpy(out + n, tmp, c);
            n += c;
        }
        if (k == PIN_E_EOF) { if (got) *got = n; return PIN_HTTP_OK; }
        if (k < 0) { if (got) *got = n; return (int)k; }
        if (now_us() > t_end) { if (got) *got = n; return -9999; }
    }
}

static int simple(const char *u, uint32_t flags, int expect_ok, int *status, char *body, size_t cap)
{
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = u;
    rq.flags = flags;
    rq.timeout_ms = 3000;
    pin_http *h;
    int e = pin_http_start(&rq, &h);
    if (e) return e;
    size_t got = 0;
    e = run(h, (uint8_t *)body, cap ? cap - 1 : 0, &got, 8000);
    if (body && cap) body[got < cap ? got : cap - 1] = 0;
    if (status) *status = pin_http_info(h)->status;
    (void)expect_ok;
    pin_http_close(h);
    return e;
}

// ------------------------------------------------------------------ tests --
static void t_get_post(void)
{
    printf("1. verified JSON GET + form POST\n");
    char u[256], body[4096];
    struct pin_http_stats st;
    url(u, sizeof u, 0, "/json", 1);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = u;
    pin_http *h;
    worst_poll_us = 0;
    check(pin_http_start(&rq, &h) == 0, "start GET");
    size_t got;
    int e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    const struct pin_http_info *in = pin_http_info(h);
    check(e == 0 && in->status == 200, "GET https://localhost/json -> 200");
    check(strstr(body, "\"hello\": \"pinstant\"") != 0, "JSON body intact");
    check(in->tls_version == 13, "TLS 1.3 negotiated");
    printf("       %s, handshake %u ms, worst poll %u us\n", in->tls_suite, in->handshake_ms, worst_poll_us);
    check(!strcmp(in->tls_suite, "TLS1-3-CHACHA20-POLY1305-SHA256"), "ChaCha20-Poly1305 preferred");
    check(!strcmp(in->content_type, "application/json"), "content type reported");
    pin_http_close(h);

    // form POST
    char form[256] = "";
    pin_http_form_add(form, sizeof form, "name", "Pi 400");
    pin_http_form_add(form, sizeof form, "q", "a&b=c/d");
    check(!strcmp(form, "name=Pi%20400&q=a%26b%3Dc%2Fd"), "form encoding");
    url(u, sizeof u, 0, "/form", 1);
    pin_http_request_init(&rq);
    rq.url = u; rq.method = "POST";
    rq.content_type = "application/x-www-form-urlencoded";
    rq.body = form; rq.body_len = strlen(form);
    check(pin_http_start(&rq, &h) == 0, "start POST");
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    check(e == 0 && pin_http_info(h)->status == 200, "POST form -> 200");
    check(strstr(body, "\"q\": \"a&b=c/d\"") && strstr(body, "\"name\": \"Pi 400\""), "form echoed intact");
    pin_http_close(h);

    // TLS 1.2 (restartable ECDHE-ECDSA) and an RSA server
    url(u, sizeof u, 0, "/json", 1);
    pin_http_request_init(&rq);
    rq.url = u; rq.flags = PIN_HTTP_F_TLS12_ONLY;
    check(pin_http_start(&rq, &h) == 0, "start TLS 1.2 GET");
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    in = pin_http_info(h);
    check(e == 0 && in->status == 200 && in->tls_version == 12, "TLS 1.2 ECDHE-ECDSA GET -> 200");
    printf("       %s, handshake %u ms\n", in->tls_suite, in->handshake_ms);
    pin_http_close(h);
    url(u, sizeof u, 5, "/json", 1);
    int status;
    check(simple(u, 0, 1, &status, body, sizeof body) == 0 && status == 200, "RSA-certificate server, TLS 1.3");
    check(simple(u, PIN_HTTP_F_TLS12_ONLY, 1, &status, body, sizeof body) == 0 && status == 200,
          "RSA-certificate server, TLS 1.2 ECDHE-RSA");
    pin_http_stats(&st);
    printf("       heap peak %llu bytes, now %llu, poll max %u us, slice max %u us, %u handshakes\n",
           (unsigned long long)st.heap_peak, (unsigned long long)st.heap_now, st.poll_us_max,
           st.handshake_slice_us_max, st.handshakes);
    url(u, sizeof u, 0, "/bigheader", 1);
    check(simple(u, 0, 1, &status, body, sizeof body) == 0 && status == 200, "6 KB header line tolerated (cut)");
    // plain HTTP still works through the same API
    url(u, sizeof u, 6, "/json", 0);
    check(simple(u, 0, 1, &status, body, sizeof body) == 0 && status == 200, "plain http:// GET");
}

static void t_reject(void)
{
    printf("2. rejections\n");
    char u[256];
    int status;
    url(u, sizeof u, 1, "/json", 1);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_HOSTNAME, "wrong host name -> PIN_HTTP_E_CERT_HOSTNAME");
    url(u, sizeof u, 2, "/json", 1);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_EXPIRED, "expired -> PIN_HTTP_E_CERT_EXPIRED");
    url(u, sizeof u, 3, "/json", 1);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_NOT_YET_VALID, "not yet valid -> PIN_HTTP_E_CERT_NOT_YET_VALID");
    url(u, sizeof u, 4, "/json", 1);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_UNTRUSTED, "untrusted root -> PIN_HTTP_E_CERT_UNTRUSTED");
    url(u, sizeof u, 2, "/json", 1);
    check(simple(u, PIN_HTTP_F_TLS12_ONLY, 0, 0, 0, 0) == PIN_HTTP_E_CERT_EXPIRED, "expired, TLS 1.2 -> PIN_HTTP_E_CERT_EXPIRED");

    // the clock: UNKNOWN fails (after time_wait_ms), ESTIMATED is used, REQUIRE_SYNCED refuses it
    host_set_time_quality(PIN_TIME_UNKNOWN);
    url(u, sizeof u, 0, "/json", 1);
    uint64_t t0 = now_us();
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_TIME, "UTC unknown -> PIN_HTTP_E_TIME");
    printf("       after %llu ms (time_wait_ms 300)\n", (unsigned long long)((now_us() - t0) / 1000));
    host_set_time_quality(PIN_TIME_ESTIMATED);
    check(simple(u, PIN_HTTP_F_REQUIRE_SYNCED, 0, 0, 0, 0) == PIN_HTTP_E_TIME, "ESTIMATED + REQUIRE_SYNCED -> PIN_HTTP_E_TIME");
    check(simple(u, 0, 0, &status, 0, 0) == 0 && status == 200, "ESTIMATED clock accepted by default");
    host_set_time_quality(PIN_TIME_SYNCED);

    // entropy: a fresh start (shutdown) with a dead RNG fails after ~1 s, never falls back
    pin_http_shutdown();
    use_test_roots();
    host_set_random_fail(-1);
    t0 = now_us();
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_ENTROPY, "RNG failing -> PIN_HTTP_E_ENTROPY");
    printf("       after %llu ms\n", (unsigned long long)((now_us() - t0) / 1000));
    host_set_random_fail(5);                    // not ready right after boot: retried, then fine
    check(simple(u, 0, 0, &status, 0, 0) == 0 && status == 200, "RNG failing 5 times first -> retried, 200");
    host_set_random_fail(0);

    // the built-in Mozilla roots don't trust the test CA (and load all 113)
    pin_http_shutdown();
    struct pin_http_config c = { 0 };
    c.time_wait_ms = 300;
    pin_http_configure(&c);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_UNTRUSTED, "system roots: test CA untrusted");
    struct pin_http_stats st;
    pin_http_stats(&st);
    printf("       %u roots loaded, heap now %llu, peak %llu, poll max %u us\n", st.roots,
           (unsigned long long)st.heap_now, (unsigned long long)st.heap_peak, st.poll_us_max);
    check(st.roots >= 100, "built-in root store loaded");
    pin_http_shutdown();

    // the system bundle sys:/system/certs/cacert.pem, as a "net" program
    // without "system" sees it (kernel syspolicy.h): read-only, used only
    // when it is newer than the built-in roots
    {
        char sys[600], f[700];
        snprintf(sys, sizeof sys, "%s/../build/sysdrive", certdir);
        _mkdir(sys);
        snprintf(f, sizeof f, "%s/certs", sys);
        _mkdir(f);
        snprintf(f, sizeof f, "%s/certs/cacert.pem", sys);
        _putenv_s("PINHOST_SYS", sys);
        _putenv_s("PINHOST_SYS_LIMITED", "1");
        for (int newer = 1; newer >= 0; newer--) {
            FILE *o = fopen(f, "wb");
            fprintf(o, "##\n## Certificate data from Mozilla as of: Thu %s 04:12:05 %d GMT\n##\n\n",
                    newer ? "Dec 31" : "Jan  1", newer ? 2099 : 2020);
            fwrite(root_pem, 1, root_len, o);
            fclose(o);
            pin_http_configure(&c);
            int e = simple(u, 0, 0, &status, 0, 0);
            pin_http_stats(&st);
            if (newer) check(e == 0 && status == 200 && st.roots == 1, "newer system bundle replaces the built-in roots");
            else check(e == PIN_HTTP_E_CERT_UNTRUSTED && st.roots >= 100, "older system bundle ignored");
            pin_http_shutdown();
        }
        check(__pin_abi->fs_open(PIN_ROOT_SYSTEM, "certs/cacert.pem", PIN_O_WRITE | PIN_O_TRUNC) == PIN_E_ACCES,
              "\"net\" program can't change the system bundle");
        check(__pin_abi->fs_open(PIN_ROOT_SYSTEM, "certs/other.pem", PIN_O_READ) == PIN_E_ACCES,
              "\"net\" program can't read other system files");
        _putenv_s("PINHOST_SYS", "");
        _putenv_s("PINHOST_SYS_LIMITED", "");
    }
    use_test_roots();

    // DNS, refused, timeout, status
    check(simple("https://nonexistent.invalid/x", 0, 0, 0, 0, 0) == PIN_HTTP_E_DNS, "unknown host -> PIN_HTTP_E_DNS");
    snprintf(u, sizeof u, "https://localhost:%d/x", base + 9);
    {
        struct pin_http_request rq;               // no retries: Windows takes ~2 s per refused SYN
        pin_http_request_init(&rq);
        rq.url = u; rq.max_retries = -1;
        pin_http *h;
        pin_http_start(&rq, &h);
        check(run(h, 0, 0, 0, 8000) == PIN_HTTP_E_CONNECT, "refused -> PIN_HTTP_E_CONNECT");
        pin_http_close(h);
    }
    {
        struct pin_http_request rq;
        pin_http_request_init(&rq);
        snprintf(u, sizeof u, "https://localhost:%d/x", base + 8);
        rq.url = u; rq.timeout_ms = 500; rq.max_retries = -1;
        pin_http *h;
        pin_http_start(&rq, &h);
        check(run(h, 0, 0, 0, 5000) == PIN_HTTP_E_TIMEOUT, "silent server -> PIN_HTTP_E_TIMEOUT");
        pin_http_close(h);
    }
    url(u, sizeof u, 0, "/status?code=404", 1);
    check(simple(u, 0, 0, &status, 0, 0) == 0 && status == 404, "404 reported as status");
    check(simple(u, PIN_HTTP_F_STATUS_ERRORS, 0, 0, 0, 0) == PIN_HTTP_E_STATUS, "404 + STATUS_ERRORS -> PIN_HTTP_E_STATUS");
    check(simple("ftp://x/y", 0, 0, 0, 0, 0) == PIN_HTTP_E_URL, "ftp:// -> PIN_HTTP_E_URL");
}

static void t_stream(const char *path, uint64_t n)
{
    printf("3. stream %s (%llu bytes) through a 16 KiB buffer, consumer stalls 2 s\n", path,
           (unsigned long long)n);
    char u[256], p[64];
    snprintf(p, sizeof p, "%s?n=%llu", path, (unsigned long long)n);
    url(u, sizeof u, 0, p, 1);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = u;
    rq.buffer_bytes = 16384;
    rq.timeout_ms = 1000;                       // shorter than the stall: a full buffer must not time out
    pin_http *h;
    check(pin_http_start(&rq, &h) == 0, "start");
    uint64_t got = 0, bad = 0;
    uint64_t heap_at_stall = 0, heap_after = 0;
    int stalled = 0;
    uint32_t max_buf = 0;
    uint8_t tmp[3000];
    uint64_t t_stall = 0;
    for (;;) {
        pin_http_poll();
        const struct pin_http_info *in = pin_http_info(h);
        if (in->buffered > max_buf) max_buf = in->buffered;
        if (!stalled && got >= n / 3) {         // stall: poll without reading
            stalled = 1;
            t_stall = now_us();
            struct pin_http_stats st; pin_http_stats(&st); heap_at_stall = st.heap_now;
        }
        if (stalled == 1) {
            if (now_us() - t_stall < 2000000) continue;
            struct pin_http_stats st; pin_http_stats(&st); heap_after = st.heap_now;
            check(in->buffered == 16384, "buffer full during the stall");
            check(in->state == PIN_HTTP_S_BODY, "still running after a 2 s stall (no timeout)");
            stalled = 2;
        }
        long k = pin_http_read(h, tmp, sizeof tmp);
        if (k > 0) {
            for (long i = 0; i < k; i++) if (tmp[i] != pat(got + (uint64_t)i)) bad++;
            got += (uint64_t)k;
            continue;
        }
        if (k == PIN_E_EOF) break;
        if (k < 0) { printf("  error %ld %s\n", k, pin_http_strerror((int)k)); break; }
    }
    check(got == n && !bad, "payload complete and intact");
    check(max_buf <= 16384, "never more than the buffer held");
    check(heap_after == heap_at_stall, "no memory growth while stalled");
    pin_http_close(h);
}

static void t_range_redirect(void)
{
    printf("4. ranges, redirects, credentials\n");
    char u[512], body[4096];
    struct pin_http_request rq;
    pin_http *h;
    size_t got;
    url(u, sizeof u, 0, "/big?n=100000", 1);
    pin_http_request_init(&rq);
    rq.url = u; rq.range_from = 1000; rq.range_to = 1999;
    pin_http_start(&rq, &h);
    uint8_t buf[2000];
    int e = run(h, buf, sizeof buf, &got, 8000);
    const struct pin_http_info *in = pin_http_info(h);
    int ok = e == 0 && in->status == 206 && got == 1000 && in->range_start == 1000 && in->total_size == 100000;
    for (size_t i = 0; ok && i < got; i++) if (buf[i] != pat(1000 + i)) ok = 0;
    check(ok, "bytes=1000-1999 -> 206, 1000 bytes, range_start, total_size, intact");
    pin_http_close(h);
    pin_http_request_init(&rq);
    rq.url = u; rq.range_from = 200000;
    pin_http_start(&rq, &h);
    e = run(h, 0, 0, 0, 8000);
    check(e == 0 && pin_http_info(h)->status == 416, "range past the end -> 416 reported");
    pin_http_close(h);

    // redirects
    snprintf(u, sizeof u, "https://localhost:%d/redirect?to=/json", base);
    pin_http_request_init(&rq);
    rq.url = u;
    pin_http_start(&rq, &h);
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    in = pin_http_info(h);
    char want[128];
    snprintf(want, sizeof want, "https://localhost:%d/json", base);
    check(e == 0 && in->status == 200 && in->redirects == 1 && !strcmp(in->final_url, want),
          "relative redirect followed, final URL reported");
    pin_http_close(h);
    pin_http_request_init(&rq);
    rq.url = u; rq.flags = PIN_HTTP_F_NO_REDIRECTS;
    pin_http_start(&rq, &h);
    e = run(h, 0, 0, 0, 8000);
    check(e == 0 && pin_http_info(h)->status == 302 && !strcmp(pin_http_info(h)->location, "/json"),
          "NO_REDIRECTS reports the 302 and its Location");
    pin_http_close(h);
    snprintf(u, sizeof u, "https://localhost:%d/loop", base);
    check(simple(u, 0, 0, 0, 0, 0) == PIN_HTTP_E_REDIRECT, "redirect loop -> PIN_HTTP_E_REDIRECT after 5");

    // credentials: same origin keeps them, another origin (port) never gets them
    snprintf(u, sizeof u, "https://localhost:%d/redirect?to=/echo-auth", base);
    pin_http_request_init(&rq);
    rq.url = u; rq.bearer = "secret-token"; rq.headers = "Cookie: c=1\r\nX-Keep: 1\r\n";
    pin_http_start(&rq, &h);
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    check(e == 0 && strstr(body, "Bearer secret-token") && strstr(body, "c=1"), "same-origin redirect keeps bearer + cookie");
    pin_http_close(h);
    snprintf(u, sizeof u, "https://localhost:%d/redirect?to=https://localhost:%d/echo-auth", base, base + 7);
    pin_http_request_init(&rq);
    rq.url = u; rq.bearer = "secret-token";
    rq.headers = "Authorization: Basic eDp5\r\nCookie: c=1\r\nX-Keep: 1\r\n";
    pin_http_start(&rq, &h);
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    check(e == 0 && strstr(body, "\"authorization\": \"none\"") && strstr(body, "\"cookie\": \"none\""),
          "cross-origin redirect strips Authorization, bearer and Cookie");
    pin_http_close(h);
    snprintf(u, sizeof u, "https://localhost:%d/redirect?to=http://localhost:%d/echo-auth", base, base + 6);
    pin_http_request_init(&rq);
    rq.url = u; rq.bearer = "secret-token";
    pin_http_start(&rq, &h);
    check(run(h, 0, 0, 0, 8000) == PIN_HTTP_E_REDIRECT, "https -> http redirect refused");
    pin_http_close(h);
    pin_http_request_init(&rq);
    rq.url = u; rq.bearer = "secret-token"; rq.flags = PIN_HTTP_F_ALLOW_HTTP_REDIRECT;
    pin_http_start(&rq, &h);
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    check(e == 0 && strstr(body, "\"authorization\": \"none\""), "allowed https -> http redirect, no bearer");
    pin_http_close(h);
    // 303 after POST -> GET without the body
    snprintf(u, sizeof u, "https://localhost:%d/redirect?to=/echo-auth&code=303", base);
    pin_http_request_init(&rq);
    rq.url = u; rq.method = "POST"; rq.body = "a=1"; rq.body_len = 3;
    rq.content_type = "application/x-www-form-urlencoded";
    pin_http_start(&rq, &h);
    e = run(h, (uint8_t *)body, sizeof body - 1, &got, 8000);
    body[got] = 0;
    check(e == 0 && strstr(body, "\"method\": \"GET\""), "303 after POST -> GET");
    pin_http_close(h);
}

static void t_cancel(void)
{
    printf("5. cancel / reconnect without leaks; polls stay short\n");
    struct pin_http_stats st0, st;
    char u[256];
    url(u, sizeof u, 0, "/big?n=2000000", 1);
    pin_http_close(0);
    // warm up: roots loaded, RNG seeded; no kept-alive connections; the baseline
    simple(u, 0, 1, 0, 0, 0);
    pin_http_discard_connections();
    use_test_roots();                           // forgets the kept TLS sessions (their size varies)
    pin_http_stats(&st0);
    int socks0 = host_open_sockets();
    unsigned seed = 12345;
    int stages[8] = { 0 };
    for (int i = 0; i < 60; i++) {
        struct pin_http_request rq;
        pin_http_request_init(&rq);
        if (i % 3 == 2) { snprintf(u, sizeof u, "https://localhost:%d/x", base + 8); rq.url = u; }   // mid-handshake
        else { url(u, sizeof u, 0, "/big?n=2000000", 1); rq.url = u; }
        rq.flags = (i & 1) ? PIN_HTTP_F_TLS12_ONLY : 0;
        rq.buffer_bytes = 8192;
        pin_http *h;
        if (pin_http_start(&rq, &h)) { check(0, "start"); continue; }
        seed = seed * 1103515245 + 12345;
        uint64_t until = now_us() + (seed >> 16) % 60000;      // 0..60 ms: every stage gets hit
        for (int k = 0; now_us() < until; k++) {
            pin_http_poll();
            uint8_t b[4096];
            if (k & 1) pin_http_read(h, b, sizeof b);
        }
        stages[pin_http_state(h)]++;
        pin_http_close(h);
    }
    pin_http_poll();
    pin_http_discard_connections();
    printf("       cancelled in state: prepare %d resolve %d connect %d wait %d body %d done %d failed %d\n",
           stages[1], stages[2], stages[3], stages[4], stages[5], stages[6], stages[7]);
    use_test_roots();
    pin_http_stats(&st);
    check(st.requests == 0, "no request handles left");
    check(st.tls_sessions == 0, "no TLS contexts left");
    check(host_open_sockets() == socks0 && st.sockets == 0, "no sockets left");
    check(host_open_resolves() == 0, "no DNS handles left");
    check(st.heap_now == st0.heap_now, "heap back to the baseline");
    printf("       heap baseline %llu, after %llu, peak %llu\n", (unsigned long long)st0.heap_now,
           (unsigned long long)st.heap_now, (unsigned long long)st.heap_peak);

    // discard (suspend/resume) mid-transfer: GET continues with Range, payload intact
    url(u, sizeof u, 0, "/big?n=1000000", 1);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = u; rq.buffer_bytes = 16384;
    pin_http *h;
    pin_http_start(&rq, &h);
    uint64_t got = 0, bad = 0;
    int discarded = 0;
    uint8_t tmp[4096];
    for (;;) {
        pin_http_poll();
        long k = pin_http_read(h, tmp, sizeof tmp);
        if (k > 0) {
            for (long i = 0; i < k; i++) if (tmp[i] != pat(got + (uint64_t)i)) bad++;
            got += (uint64_t)k;
            if (!discarded && got > 300000) { pin_http_discard_connections(); discarded = 1; }
            continue;
        }
        if (k == PIN_E_EOF || k < 0) { if (k != PIN_E_EOF) printf("  error %ld %s\n", k, pin_http_strerror((int)k)); break; }
    }
    check(got == 1000000 && !bad, "discard_connections mid-GET: resumed with Range, intact");
    pin_http_close(h);
    // a POST in flight can't be resumed
    url(u, sizeof u, 0, "/form", 1);
    pin_http_request_init(&rq);
    rq.url = u; rq.method = "POST"; rq.body = "a=1"; rq.body_len = 3;
    pin_http_start(&rq, &h);
    for (int i = 0; i < 400 && pin_http_state(h) != PIN_HTTP_S_WAIT && pin_http_state(h) < PIN_HTTP_S_BODY; i++) pin_http_poll();
    if (pin_http_state(h) == PIN_HTTP_S_WAIT) {
        pin_http_discard_connections();
        check(pin_http_error(h) == PIN_HTTP_E_STALE, "discard during a sent POST -> PIN_HTTP_E_STALE");
    } else printf("       (POST finished too fast to discard mid-flight; skipped)\n");
    pin_http_close(h);

    pin_http_shutdown();
    pin_http_stats(&st);
    check(st.heap_now == 0 && st.sockets == 0 && host_open_sockets() == socks0,
          "pin_http_shutdown frees everything");
}

// test_https.exe live URL...: GET real servers with the built-in Mozilla roots
// and the host's real clock (not part of the deterministic suite).
static int live(int n, char **urls)
{
    host_set_time_quality(PIN_TIME_SYNCED);
    int bad = 0;
    for (int i = 0; i < n; i++) {
        struct pin_http_request rq;
        pin_http_request_init(&rq);
        rq.url = urls[i];
        rq.buffer_bytes = 256 * 1024;
        pin_http *h;
        uint64_t t0 = now_us();
        int e = pin_http_start(&rq, &h);
        size_t got = 0;
        worst_poll_us = 0;
        if (!e) e = run(h, 0, 0, &got, 60000);
        double s = (double)(now_us() - t0) / 1e6;
        const struct pin_http_info *in = e ? 0 : pin_http_info(h);
        if (!in && h) in = pin_http_info(h);
        printf("%s\n  %s: HTTP %d, TLS 1.%d %s, handshake %u ms, %zu bytes in %.2f s (%.2f MB/s), worst poll %u us, final %s\n",
               urls[i], e ? pin_http_strerror(e) : "ok", in ? in->status : 0, in ? in->tls_version % 10 : 0,
               in ? in->tls_suite : "", in ? in->handshake_ms : 0, got, s, s > 0 ? got / s / 1e6 : 0.0,
               worst_poll_us, in ? in->final_url : "");
        bad += e != 0;
        if (h) pin_http_close(h);
    }
    struct pin_http_stats st;
    pin_http_stats(&st);
    printf("heap peak %llu, roots %u, poll max %u us, slice max %u us\n", (unsigned long long)st.heap_peak,
           st.roots, st.poll_us_max, st.handshake_slice_us_max);
    return bad != 0;
}

// One request; returns its tls_resumed (-1 on failure).
static int one(const char *u, uint32_t flags)
{
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = u; rq.flags = flags; rq.timeout_ms = 3000;
    pin_http *h;
    if (pin_http_start(&rq, &h)) return -1;
    int e = run(h, 0, 0, 0, 8000);
    int res = e == PIN_HTTP_OK ? pin_http_info(h)->tls_resumed : -1;
    pin_http_close(h);
    pin_http_discard_connections();               // the next request needs a new connection
    return res;
}

// n requests at once with buf-byte buffers; the most heap held while they run.
static uint64_t concurrent_heap(int n, uint32_t buf)
{
    char u[256];
    url(u, sizeof u, 0, "/big?n=300000", 1);
    pin_http *h[8];
    for (int i = 0; i < n; i++) {
        struct pin_http_request rq;
        pin_http_request_init(&rq);
        rq.url = u; rq.buffer_bytes = buf;
        if (pin_http_start(&rq, &h[i])) return 0;
    }
    uint64_t mx = 0;
    for (int left = n, guard = 0; left && guard < 200000; guard++) {
        pin_http_poll();
        struct pin_http_stats st;
        pin_http_stats(&st);
        if (st.heap_now > mx) mx = st.heap_now;
        left = 0;
        for (int i = 0; i < n; i++) if (pin_http_state(h[i]) < PIN_HTTP_S_DONE) left++;   // nobody reads: buffers fill
    }
    for (int i = 0; i < n; i++) pin_http_close(h[i]);
    pin_http_discard_connections();
    return mx;
}

static void t_resume(void)
{
    printf("6. TLS session resumption; heap per request\n");
    char u[256];
    struct pin_http_stats st;
    url(u, sizeof u, 0, "/json", 1);
    use_test_roots();
    check(one(u, 0) == 0, "first connection: full handshake");
    pin_http_stats(&st);
    check(st.sessions_kept == 1, "its TLS 1.3 ticket kept");
    check(one(u, 0) == 1, "second connection: resumed");
    check(one(u, 0) == 1, "third: resumed (each ticket used once, a new one saved)");
    check(one(u, PIN_HTTP_F_TLS12_ONLY) == 0, "TLS 1.2: full handshake first (sessions are per TLS variant)");
    check(one(u, PIN_HTTP_F_TLS12_ONLY) == 1, "TLS 1.2: resumed");
    pin_http_stats(&st);
    printf("       %u handshakes, %u resumed, %u sessions kept\n", st.handshakes, st.handshakes_resumed, st.sessions_kept);
    char w[256];
    url(w, sizeof w, 1, "/json", 1);
    check(simple(w, 0, 0, 0, 0, 0) == PIN_HTTP_E_CERT_HOSTNAME, "another host:port gets no session (still verified)");
    use_test_roots();
    pin_http_stats(&st);
    check(st.sessions_kept == 0, "configure forgets the sessions (the roots may change)");
    check(one(u, 0) == 0, "and the next connection verifies the chain again");
    pin_http_shutdown();
    use_test_roots();
    one(u, 0);                                    // roots + RNG ready again
    pin_http_stats(&st);
    uint64_t base_now = st.heap_now;
    uint64_t h64 = concurrent_heap(4, 64 * 1024), h256 = concurrent_heap(4, 256 * 1024);
    printf("       4 requests at once: %llu KB held with 64 KB buffers, %llu KB with 256 KB (idle: %llu KB)\n",
           (unsigned long long)(h64 / 1024), (unsigned long long)(h256 / 1024), (unsigned long long)(base_now / 1024));
    check(h256 > h64 + 3 * 180 * 1024, "the receive buffers dominate: 4 x 192 KB more with 256 KB buffers");
    check(h64 < base_now + 4 * (64 + 64) * 1024, "per request: its buffer + under 64 KB of TLS state");
}

// libpinsys's requests (store calls, downloads, libpinshell) over this library
static int sys_get(const char *u, char **out)
{
    size_t n = 0;
    *out = 0;
    int st = pinsys_api("GET", u, 0, 0, out, &n);
    if (getenv("PH_DEBUG")) printf("       [%s -> %d %s]\n", u, st, st < 0 ? pinsys_last_error() : "");
    return st;
}

static void t_pinsys(void)
{
    printf("7. libpinsys over libpinhttp (pin_http_enable_pinsys)\n");
    char card[600], u[256], w[256];
    snprintf(card, sizeof card, "%s/../build/card", certdir);
    _mkdir(card);
    host_set_card(card);
    url(u, sizeof u, 0, "", 1);
    __pin_abi->fs_remove(PIN_ROOT_CARD, "pinstant/system/stores.json");   // a fresh list (section 8 leaves one)
    pinsys_init(u);                               // an https store; TLS not enabled yet
    struct pinsys_store so;
    check(pinsys_store_get(0, &so) == 0 && !strncmp(so.url, "https://localhost:", 18),
          "an https:// store is accepted as the default store");
    char *out;
    int st = sys_get("/json", &out);
    check(st == PINSYS_E_HTTP && strstr(pinsys_last_error(), "HTTPS not available"),
          "without pin_http_enable_pinsys: https refused, says why");
    free(out);
    check(!pinsys_https_available(), "pinsys_https_available() = 0");
    pin_http_enable_pinsys();
    use_test_roots();
    check(pinsys_https_available(), "enabled after pinsys_init: pinsys_https_available() = 1");
    struct pin_http_stats s0, s1;
    pin_http_stats(&s0);
    st = sys_get("/json", &out);
    check(st == 200 && out && strstr(out, "\"hello\": \"pinstant\""), "store API call over verified TLS");
    free(out);
    st = sys_get("/json", &out);
    check(st == 200, "second call (keep-alive)");
    free(out);
    url(w, sizeof w, 6, "/json", 0);
    st = sys_get(w, &out);
    check(st == 200 && out && strstr(out, "pinstant"), "plain http:// still works on the same transport");
    free(out);
    url(w, sizeof w, 1, "/json", 1);
    st = sys_get(w, &out);
    check(st == PINSYS_E_HTTP && strstr(pinsys_last_error(), pin_http_strerror(PIN_HTTP_E_CERT_HOSTNAME)),
          "wrong host name: refused, the reason in pinsys_last_error()");
    printf("       \"%s\"\n", pinsys_last_error());
    free(out);
    url(w, sizeof w, 4, "/json", 1);
    st = sys_get(w, &out);
    check(st == PINSYS_E_HTTP && strstr(pinsys_last_error(), pin_http_strerror(PIN_HTTP_E_CERT_UNTRUSTED)),
          "untrusted issuer: refused");
    free(out);
    // a 3 MB download to the card, size + sha256 checked
    const uint64_t N = 3000000;
    uint8_t *buf = malloc((size_t)N), d[32];
    char hex[65];
    for (uint64_t i = 0; i < N; i++) buf[i] = pat(i);
    sha256(buf, (size_t)N, d);
    sha256_hex(d, hex);
    free(buf);
    url(w, sizeof w, 0, "/big?n=3000000", 1);
    __pin_abi->fs_remove(PIN_ROOT_CARD, "dl.bin");
    __pin_abi->fs_remove(PIN_ROOT_CARD, "dl.bin.part");
    uint64_t t0 = now_us();
    st = pinsys_download(w, "dl.bin", N, hex, 0);
    uint32_t dms = (uint32_t)((now_us() - t0) / 1000);
    check(st == 0, "3 MB pinsys_download over https, size + sha256 verified");
    if (st) printf("       %d: %s\n", st, pinsys_last_error());
    printf("       %u ms\n", dms);
    pin_http_stats(&s1);
    check(s1.handshakes > s0.handshakes, "the handshakes counted in pin_http_stats");
    // the PREPARE step: no usable clock -> waits time_wait_ms, then fails clearly
    pin_http_discard_connections();
    host_set_time_quality(PIN_TIME_UNKNOWN);
    t0 = now_us();
    st = sys_get("/json", &out);
    uint32_t wait_ms = (uint32_t)((now_us() - t0) / 1000);
    check(st == PINSYS_E_HTTP && strstr(pinsys_last_error(), pin_http_strerror(PIN_HTTP_E_TIME)),
          "no clock: refused after the time wait (never verifies against a guessed time)");
    printf("       \"%s\" after %u ms\n", pinsys_last_error(), wait_ms);
    free(out);
    host_set_time_quality(PIN_TIME_SYNCED);
    st = sys_get("/json", &out);
    check(st == 200, "clock back: works again");
    free(out);
    // a fresh start (roots unloaded): the first request prepares inside pinsys's loop
    pin_http_shutdown();
    use_test_roots();
    st = sys_get("/json", &out);
    check(st == 200, "after pin_http_shutdown: roots + RNG prepared again by the request itself");
    free(out);
    pinsys_set_tls(0, 0);
    st = sys_get("/json", &out);
    check(st == PINSYS_E_HTTP, "pinsys_set_tls(0): back to plain only");
    free(out);
    pin_http_enable_pinsys();
    pin_http_discard_connections();
}

// test_https live-pinsys STORE_URL: libpinsys's store calls over pin_http_enable_pinsys
// against a real store (the built-in / system roots).
static int live_pinsys(const char *store)
{
    host_set_time_quality(PIN_TIME_SYNCED);
    char card[600];
    snprintf(card, sizeof card, "%s", getenv("TEMP") ? getenv("TEMP") : ".");
    host_set_card(card);
    pin_http_enable_pinsys();
    pinsys_init(store);
    char *out = 0;
    size_t n = 0;
    uint64_t t0 = now_us();
    int st = pinsys_api("GET", "/api/v1/store", 0, 0, &out, &n);
    printf("%s/api/v1/store: %d in %u ms %s\n  %.200s\n", store, st, (unsigned)((now_us() - t0) / 1000),
           st < 0 ? pinsys_last_error() : "", out ? out : "");
    free(out);
    t0 = now_us();
    int st2 = pinsys_api("GET", "/api/v1/games?limit=3", 0, 0, &out, &n);
    printf("/api/v1/games: %d, %zu bytes in %u ms\n", st2, n, (unsigned)((now_us() - t0) / 1000));
    free(out);
    struct pin_http_stats s;
    pin_http_stats(&s);
    printf("handshakes %u (resumed %u), roots %u\n", s.handshakes, s.handshakes_resumed, s.roots);
    return st == 200 && st2 == 200 ? 0 : 1;
}

// stores.json: a store entry keeps the address it was given.
static char *card_file(const char *card, const char *rel, size_t *len)
{
    char p[800];
    snprintf(p, sizeof p, "%s/%s", card, rel);
    FILE *f = fopen(p, "rb");
    if (!f) return 0;
    char *b = calloc(1, 65536);
    size_t n = fread(b, 1, 65535, f);
    fclose(f);
    if (len) *len = n;
    return b;
}
static void put_card_file(const char *card, const char *rel, const char *text)
{
    char p[800];
    snprintf(p, sizeof p, "%s/pinstant", card); _mkdir(p);
    snprintf(p, sizeof p, "%s/pinstant/system", card); _mkdir(p);
    snprintf(p, sizeof p, "%s/%s", card, rel);
    FILE *f = fopen(p, "wb");
    fputs(text, f);
    fclose(f);
}

static const struct pin_abi *migration_real_abi;
static int migration_refuse_open(uint32_t root, const char *path, uint32_t flags)
{
    if ((flags & (PIN_O_WRITE | PIN_O_CREATE | PIN_O_TRUNC)) && strstr(path, "stores.json")) return PIN_E_IO;
    return migration_real_abi->fs_open(root, path, flags);
}

static void t_moved(void)
{
    printf("8. stores.json: addresses are used as configured; duplicates merge\n");
    char card[600];
    snprintf(card, sizeof card, "%s/../build/card", certdir);
    _mkdir(card);
    host_set_card(card);
    const char *F = "pinstant/system/stores.json";
    char sysdir[800];
    snprintf(sysdir, sizeof sysdir, "%s/pinstant/system", card);
    _putenv_s("PINHOST_SYS", sysdir); // synthetic protected system root

    // A copy of the public store (its id) at another address: left where it is.
    struct pinsys_store so;
    const char *before = "[{\"id\":\"887cfe62-9518-4f05-8fc5-dc844b2ead5e\",\"name\":\"Pinstant Store\","
                         "\"url\":\"http://store.example.invalid:8095\",\"enabled\":true,\"account\":{\"token\":\"fake-only-token\"},\"keep\":9}]";
    put_card_file(card, F, before);
    pinsys_init(0);
    check(pinsys_store_count() == 1 && pinsys_store_get(0, &so) == 0 &&
          !strcmp(so.url, "http://store.example.invalid:8095") && so.signed_in, "an entry with the public store's id keeps its own address and sign-in");
    char *f = card_file(card, F, 0);
    check(f && strstr(f, "\"http://store.example.invalid:8095\"") && !strstr(f, "pinstant.ezmuze.co.uk") && strstr(f, "fake-only-token") &&
          strstr(f, "\"keep\""), "the file still names that address (account and unknown members kept)");
    if (f && getenv("PH_DEBUG")) printf("%s\n", f);
    free(f);
    put_card_file(card, F, "[{\"url\":\"http://store.example.invalid:8095\",\"account\":{\"token\":\"blank-id-fake\"}}]");
    pinsys_init(0);
    check(pinsys_store_get(0, &so) == 0 && !strcmp(so.url, "http://store.example.invalid:8095") && so.signed_in,
          "an entry without a store id keeps its address and account");
    // The same address twice: merged, the sign-in kept; other entries untouched.
    put_card_file(card, F, "[{\"id\": \"887cfe62-9518-4f05-8fc5-dc844b2ead5e\", \"name\": \"Pinstant Store\", "
                  "\"url\": \"https://pinstant.ezmuze.co.uk\", \"enabled\": true, \"added\": 1790000000, \"account\": null},"
                  "{\"id\": \"887cfe62-9518-4f05-8fc5-dc844b2ead5e\", \"name\": \"Again\", \"url\": \"https://pinstant.ezmuze.co.uk\", "
                  "\"enabled\": true, \"added\": 1790000001, \"account\": {\"username\": \"pi\", \"display\": \"Pi\", \"token\": \"tok-2\"}},"
                  "{\"id\": \"0b0e6a55-1111-4222-8333-944455556666\", \"name\": \"Dev\", \"url\": \"http://store.example.invalid:8095\", "
                  "\"enabled\": true, \"added\": 1790000002, \"account\": null}]");
    pinsys_init(0);
    struct pinsys_store s1;
    check(pinsys_store_count() == 2 && pinsys_store_get(0, &so) == 0 && so.signed_in &&
          !strcmp(so.url, PINSYS_DEFAULT_STORE_URL), "public store listed twice: merged, the sign-in kept");
    check(pinsys_store_get(1, &s1) == 0 && !strcmp(s1.url, "http://store.example.invalid:8095") && !strcmp(s1.id, "0b0e6a55-1111-4222-8333-944455556666"),
          "a store at another address is left alone");
    // Synthetic write refusal during the merge: the list stays as it was.
    put_card_file(card, F, "[{\"url\":\"https://pinstant.ezmuze.co.uk\"},{\"url\":\"http://one.invalid\"},{\"url\":\"http://two.invalid\"}]");
    pinsys_init(0); pinsys_store_use(2);
    put_card_file(card, F, "[{\"url\":\"https://pinstant.ezmuze.co.uk\"},{\"url\":\"https://pinstant.ezmuze.co.uk\"},{\"url\":\"http://two.invalid\"}]");
    struct pin_abi refused = *__pin_abi; migration_real_abi = __pin_abi;
    refused.fs_open = migration_refuse_open; __pin_abi = &refused;
    pinsys_init(0);
    check(pinsys_store_count() == 3 && pinsys_store_get(2, &so) == 0 && !strcmp(so.url, "http://two.invalid"),
          "failed duplicate merge preserves the original entry ordering");
    __pin_abi = migration_real_abi;
    pinsys_store_use(0);
    _putenv_s("PINHOST_SYS", "");
    put_card_file(card, F, before);
    pinsys_init(0);
    check(pinsys_store_get(0, &so) == 0 && !strcmp(so.url, "http://store.example.invalid:8095") && so.signed_in,
          "card-only list: the address and sign-in are used as they are");
    put_card_file(card, F, "[]");
    char p[800];
    snprintf(p, sizeof p, "%s/%s", card, F);
    remove(p);
    pinsys_init(0);
    check(pinsys_store_get(0, &so) == 0 && !strcmp(so.url, "https://pinstant.ezmuze.co.uk"), "new console: the public store is the default");
    remove(p);
}

static void t_store_recovery(void)
{
    char card[600], sysdir[800];
    snprintf(card, sizeof card, "%s/../build/recovery-card", certdir);
    _mkdir(card); host_set_card(card);
    snprintf(sysdir, sizeof sysdir, "%s/pinstant/system", card);
    _putenv_s("PINHOST_SYS", sysdir);
    const char *F = "pinstant/system/stores.json";
    const char *before = "[{\"id\":\"887cfe62-9518-4f05-8fc5-dc844b2ead5e\",\"url\":\"http://store.example.invalid:8095\","
                         "\"account\":{\"token\":\"recovery-fake-only\"},\"unknown\":123}]";
    put_card_file(card, F, before);
    pinsys_init(0);
    struct pinsys_store so;
    check(pinsys_store_get(0, &so) == 0 && !strcmp(so.url, "http://store.example.invalid:8095") && so.signed_in,
          "recovery-only build retains the restored selection and account");
    char *raw = card_file(card, F, 0);
    check(raw && !strcmp(raw, before), "recovery-only build does not rewrite restored opaque bytes");
    free(raw);
    _putenv_s("PINHOST_SYS", "");
}

int main(int argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[1], "live-pinsys")) {
        host_abi_init();
        return live_pinsys(argv[2]);
    }
    if (argc >= 2 && !strcmp(argv[1], "live")) {
        host_abi_init();
        return live(argc - 2, argv + 2);
    }
    if (argc < 3) { fprintf(stderr, "usage: test_https BASEPORT CERTDIR [test]\n"); return 2; }
    base = atoi(argv[1]);
    snprintf(certdir, sizeof certdir, "%s", argv[2]);
    only = argc > 3 ? argv[3] : 0;
    host_abi_init();
    __pin_abi->time_set_utc(TEST_UTC * 1000000, PIN_TIME_SYNCED);
    host_set_time_quality(PIN_TIME_SYNCED);
    char p[600];
    snprintf(p, sizeof p, "%s/root.pem", certdir);
    root_pem = slurp(p, &root_len);
    use_test_roots();
    if (!only || !strcmp(only, "get")) t_get_post();
    if (!only || !strcmp(only, "reject")) t_reject();
    if (!only || !strcmp(only, "stream")) { t_stream("/big", 4000000); t_stream("/chunked", 3000000); }
    if (!only || !strcmp(only, "range")) t_range_redirect();
    if (!only || !strcmp(only, "cancel")) t_cancel();
    if (!only || !strcmp(only, "resume")) t_resume();
    if (!only || !strcmp(only, "pinsys")) t_pinsys();
    if (!only || !strcmp(only, "moved")) t_moved();
    if (only && !strcmp(only, "recovery")) t_store_recovery();
    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
