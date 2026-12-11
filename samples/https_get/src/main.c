// https_get - Pinstant SDK sample: verified HTTPS with libpinhttp.
//
// Runs the requests in targets.txt (a JSON GET, a form POST, a byte range and
// a download by default) and shows, per request: state, HTTP status, TLS
// version and suite, handshake time, bytes and speed; overall: the longest
// pin_http_poll() and frame, the peak heap of libpinhttp + mbedTLS.
//   Enter / A: run all again   B: poll budget 1 ms <-> 8 ms
//   T: TLS 1.2 only on/off (PIN_HTTP_F_TLS12_ONLY)   Esc: exit
// A run again reuses kept TLS sessions (resumed handshakes are cheaper).
// Input keeps being read every frame while DNS, TCP and TLS run: the client
// does bounded work per pin_http_poll() and never blocks.
// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_http.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAXT 6

struct target {
    char name[16], method[8], url[512], arg[256];
    pin_http *h;
    double t_start, t_end;
    uint64_t bytes;
    char text[200];          // start of the response body (shown)
    size_t text_len;
    int err, status;
};

static struct target T[MAXT];
static int nt;
static char *extra_ca;
static size_t extra_ca_len;
static int suspended, net_changed;
static uint32_t budget_us = 1000;
static int tls12_only;
static int logged;                // the summary of this run went to the log (pinctl logs)

static char *read_game_file(const char *path, size_t *len)
{
    const struct pin_abi *A = pin_abi();
    int fd = A->fs_open(PIN_ROOT_GAME, path, PIN_O_READ);
    if (fd < 0) return 0;
    size_t cap = 4096, n = 0;
    char *b = malloc(cap);
    for (;;) {
        if (n + 2048 > cap) b = realloc(b, cap *= 2);
        int64_t k = A->fs_read(fd, b + n, 2048);
        if (k <= 0) break;
        n += (size_t)k;
    }
    A->fs_close(fd);
    b[n] = 0;
    if (len) *len = n + 1;
    return b;
}

static void load_targets(void)
{
    char *cfg = read_game_file("targets.txt", 0);
    if (!cfg) { pin_log("https_get: no targets.txt"); return; }
    for (char *line = strtok(cfg, "\r\n"); line && nt < MAXT; line = strtok(0, "\r\n")) {
        while (*line == ' ') line++;
        if (!*line || *line == '#') continue;
        char a[16] = "", b[512] = "", c[512] = "", d[256] = "";
        int k = sscanf(line, "%15s %511s %511s %255s", a, b, c, d);
        if (!strcmp(a, "ca") && k >= 2) { free(extra_ca); extra_ca = read_game_file(b, &extra_ca_len); continue; }
        if (k < 3) continue;
        struct target *t = &T[nt++];
        snprintf(t->name, sizeof t->name, "%s", a);
        snprintf(t->method, sizeof t->method, "%s", b);
        snprintf(t->url, sizeof t->url, "%s", c);
        snprintf(t->arg, sizeof t->arg, "%s", d);
    }
    free(cfg);
}

static void configure(void)
{
    struct pin_http_config c = { 0 };
    c.poll_budget_us = budget_us;
    c.extra_ca_pem = extra_ca;
    c.extra_ca_pem_len = extra_ca_len;
    pin_http_configure(&c);
}

static void start(struct target *t)
{
    if (t->h) pin_http_close(t->h);
    struct pin_http_request rq;
    pin_http_request_init(&rq);
    rq.url = t->url;
    rq.method = t->method;
    rq.headers = "Accept: application/json, */*\r\n";
    if (!strcmp(t->method, "POST")) {
        rq.content_type = "application/x-www-form-urlencoded";
        rq.body = t->arg;
        rq.body_len = strlen(t->arg);
    } else if (!strncmp(t->arg, "range=", 6)) {
        long long a = -1, b = -1;
        sscanf(t->arg + 6, "%lld-%lld", &a, &b);
        rq.range_from = a;
        rq.range_to = b;
    }
    rq.flags = tls12_only ? PIN_HTTP_F_TLS12_ONLY : 0;
    rq.buffer_bytes = 64 * 1024;   // 4 requests at once: ~1.4 MB of heap with 256 KB each, ~0.6 MB with 64 KB
    t->bytes = 0; t->text_len = 0; t->text[0] = 0; t->err = 0; t->status = 0;
    t->t_start = pin_time(); t->t_end = 0;
    t->err = pin_http_start(&rq, &t->h);
}

static void run_all(void)
{
    for (int i = 0; i < nt; i++) start(&T[i]);
}

static void on_event(const struct pin_event *ev)
{
    if (ev->type == PIN_EV_SUSPENDING) suspended = 1;
    if (ev->type == PIN_EV_NET_CHANGED) net_changed = 1;
    if (ev->type == PIN_EV_RESUMED && suspended) { suspended = 0; net_changed = 1; }
}

static const char *state_name(int s)
{
    static const char *n[] = { "-", "prepare", "dns", "connect", "wait", "body", "done", "FAILED" };
    return s >= 0 && s <= 7 ? n[s] : "?";
}

int pin_main(int argc, char **argv)
{
    struct pin_fb fb;
    if (pin_fb_init(&fb, 960, 540) < 0) pin_panic("https_get: no framebuffer");
    load_targets();
    configure();
    pin_input_event_hook = on_event;
    run_all();
    uint32_t frame_us_max = 0, poll_us_max = 0;
    double t_prev = pin_time();
    static uint8_t sink[65536];

    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE)) break;
        if (pin_key_pressed(PIN_KEY_ENTER) || pin_key_pressed(PIN_KEY_A)) {
            run_all(); poll_us_max = 0; frame_us_max = 0; logged = 0;
        }
        if (pin_key_pressed(PIN_KEY_B)) { budget_us = budget_us == 1000 ? 8000 : 1000; configure(); }
        if (pin_key_pressed(PIN_KEY_T)) tls12_only = !tls12_only;   // takes effect on the next run (Enter)
        if (net_changed) { net_changed = 0; pin_http_discard_connections(); }

        double p0 = pin_time();
        pin_http_poll();
        uint32_t pus = (uint32_t)((pin_time() - p0) * 1e6);
        if (pus > poll_us_max) poll_us_max = pus;

        for (int i = 0; i < nt; i++) {
            struct target *t = &T[i];
            if (!t->h) continue;
            long k;
            while ((k = pin_http_read(t->h, sink, sizeof sink)) > 0) {
                if (t->text_len < sizeof t->text - 1) {
                    size_t c = (size_t)k < sizeof t->text - 1 - t->text_len ? (size_t)k : sizeof t->text - 1 - t->text_len;
                    for (size_t j = 0; j < c; j++) {
                        char ch = (char)sink[j];
                        t->text[t->text_len++] = ch >= 32 && ch < 127 ? ch : ' ';
                    }
                    t->text[t->text_len] = 0;
                }
                t->bytes += (uint64_t)k;
            }
            if (k < 0 && !t->t_end) { t->t_end = pin_time(); if (k != PIN_E_EOF) t->err = (int)k; }
            t->status = pin_http_info(t->h)->status;
        }

        double now = pin_time();
        uint32_t fus = (uint32_t)((now - t_prev) * 1e6);
        t_prev = now;
        if (fus > frame_us_max && frame_us_max != 0xffffffffu) frame_us_max = fus;

        struct pin_http_stats st;
        pin_http_stats(&st);
        int finished = 0;
        for (int i = 0; i < nt; i++)
            finished += !T[i].h || (pin_http_state(T[i].h) >= PIN_HTTP_S_DONE && T[i].t_end);
        if (!logged && finished == nt) {
            logged = 1;
            for (int i = 0; i < nt; i++) {
                if (!T[i].h) continue;
                const struct pin_http_info *in = pin_http_info(T[i].h);
                double el = T[i].t_end - T[i].t_start;
                pin_log("https_get: %s %s HTTP %d TLS1.%d %s hs %u ms%s, %llu bytes %.2f s %.2f MB/s, %s",
                        T[i].name, in->state == PIN_HTTP_S_DONE ? "ok" : pin_http_strerror(in->error),
                        in->status, in->tls_version % 10, in->tls_suite, in->handshake_ms,
                        in->tls_resumed ? " (resumed)" : "",
                        (unsigned long long)T[i].bytes, el, el > 0 ? T[i].bytes / el / 1e6 : 0.0, in->final_url);
            }
            pin_log("https_get: budget %u us%s, poll max %u us (lib %u), frame max %u us, handshake max %u ms, "
                    "slice max %u us, heap peak %llu, roots %u, handshakes %u (%u resumed)", budget_us,
                    tls12_only ? ", TLS 1.2 only" : "", poll_us_max, st.poll_us_max,
                    frame_us_max, st.handshake_ms_max, st.handshake_slice_us_max,
                    (unsigned long long)st.heap_peak, st.roots, st.handshakes, st.handshakes_resumed);
        }
        pin_fb_clear(&fb, PIN_RGB(14, 20, 36));
        pin_fb_text(&fb, 16, 12, 2, PIN_RGB(255, 255, 255), "libpinhttp: verified HTTPS");
        pin_fb_printf(&fb, 16, 40, 1, PIN_RGB(170, 180, 210),
                      "Enter: run again   B: poll budget %u us   T: TLS 1.2 only %s   Esc: exit", budget_us,
                      tls12_only ? "ON" : "off");
        int y = 64;
        for (int i = 0; i < nt; i++) {
            struct target *t = &T[i];
            if (!t->h) {
                pin_fb_printf(&fb, 16, y, 1, PIN_RGB(255, 120, 120), "%-6s start failed: %s", t->name,
                              pin_http_strerror(t->err));
                y += 60;
                continue;
            }
            const struct pin_http_info *in = pin_http_info(t->h);
            double el = (t->t_end ? t->t_end : now) - t->t_start;
            uint32_t col = in->state == PIN_HTTP_S_FAILED ? PIN_RGB(255, 120, 120)
                         : in->state == PIN_HTTP_S_DONE ? PIN_RGB(140, 230, 150) : PIN_RGB(255, 220, 120);
            pin_fb_printf(&fb, 16, y, 1, col, "%-6s %-4s %-7s HTTP %d  %s  %s", t->name, t->method,
                          state_name(in->state), in->status,
                          in->tls_version ? (in->tls_version == 13 ? "TLS 1.3" : "TLS 1.2") : "",
                          in->tls_suite);
            pin_fb_printf(&fb, 16, y + 12, 1, PIN_RGB(200, 205, 225),
                          "       %s", in->final_url);
            pin_fb_printf(&fb, 16, y + 24, 1, PIN_RGB(200, 205, 225),
                          "       handshake %u ms  %llu bytes in %.2f s = %.2f MB/s  redirects %d  %s%s",
                          in->handshake_ms, (unsigned long long)t->bytes, el,
                          el > 0 ? t->bytes / el / 1e6 : 0.0, in->redirects,
                          in->state == PIN_HTTP_S_FAILED ? "error: " : "",
                          in->state == PIN_HTTP_S_FAILED ? pin_http_strerror(in->error) : "");
            if (t->text_len && t->bytes < 100000)
                pin_fb_printf(&fb, 16, y + 36, 1, PIN_RGB(150, 160, 190), "       %.110s", t->text);
            y += 56;
        }
        pin_fb_printf(&fb, 16, 470, 1, PIN_RGB(255, 255, 200),
                      "pin_http_poll: last %u us, max %u us (lib's own: %u)   frame max %.1f ms",
                      st.poll_us_last, poll_us_max, st.poll_us_max, frame_us_max / 1000.0);
        pin_fb_printf(&fb, 16, 484, 1, PIN_RGB(255, 255, 200),
                      "handshakes %u: last %u ms, max %u ms, longest slice %u us",
                      st.handshakes, st.handshake_ms_last, st.handshake_ms_max, st.handshake_slice_us_max);
        pin_fb_printf(&fb, 16, 498, 1, PIN_RGB(255, 255, 200),
                      "heap now %llu KiB, peak %llu KiB   roots %u   sockets %u   TLS %u",
                      (unsigned long long)st.heap_now / 1024, (unsigned long long)st.heap_peak / 1024,
                      st.roots, st.sockets, st.tls_sessions);
        pin_fb_present(&fb);
    }
    for (int i = 0; i < nt; i++) if (T[i].h) pin_http_close(T[i].h);
    pin_http_shutdown();
    pin_fb_free(&fb);
    return 0;
}
