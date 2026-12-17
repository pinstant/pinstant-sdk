/*
 * host.c - PC harness for the example screensavers: runs pin_main() with
 * the pgl front-end over pglb_host.c and writes chosen frames as PPM.
 *
 *   SS_FRAMES="0,120,3600"   frames to write (60 per second of program time)
 *   SS_OUT=dir               where (frame_NNNNN.ppm), default "."
 *   SS_ARGS="tz=... store=http://store.example.invalid:8095"  argv[1]
 *   SS_REALTIME=1            pace frames at 60 Hz in real time (network tests)
 *   SS_UTC=<unix seconds>    the wall clock at frame 0 (default: now)
 *
 * The network calls go to real sockets (Winsock / BSD), blocking connect.
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The Pinstant SDK authors
 */
#ifdef _WIN32
#define _CRT_RAND_S
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <pinstant/pin.h>
#ifdef SS_HTTPS
#include <pinstant/pin_http.h>
#endif
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef SOCKET sock_t;
#define CLOSESOCK closesocket
#else
#include <sys/socket.h>
#include <netdb.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <unistd.h>
#include <errno.h>
#include <sys/time.h>
typedef int sock_t;
#define CLOSESOCK close
#endif

extern int host_draw_enabled, host_w, host_h;
extern uint32_t *host_color;

static long frame;
static long want[64];
static int nwant;
static long last_want;
static const char *outdir = ".";
static int realtime;
static int64_t utc0;
static double rt0;

static double now_s(void)
{
#ifdef _WIN32
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)f.QuadPart;
#else
    struct timeval tv; gettimeofday(&tv, 0); return tv.tv_sec + tv.tv_usec * 1e-6;
#endif
}

static int wanted(long f) { for (int i = 0; i < nwant; i++) if (want[i] == f) return 1; return 0; }

uint64_t pin_time_us(void)
{
    if (realtime) return (uint64_t)((now_s() - rt0) * 1e6) + 1000000;
    return (uint64_t)frame * 1000000ULL / 60 + 1000000;
}
int pin_utc(int64_t *us) { *us = utc0 * 1000000 + (int64_t)pin_time_us() - 1000000; return PIN_TIME_SYNCED; }
void pin_yield(void) {}
void pin_sleep_us(uint64_t us) { (void)us; }   /* frames are simulated (or paced by realtime) */
void pin_exit(int code) { exit(code); }
void pin_panic(const char *fmt, ...) { (void)fmt; fprintf(stderr, "panic\n"); exit(1); }
void pin_log(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    fprintf(stderr, "[%6.2f] ", (double)pin_time_us() / 1e6 - 1); vfprintf(stderr, fmt, ap); fputc('\n', stderr);
    va_end(ap);
}
void pin_logl(int level, const char *fmt, ...)
{
    (void)level; va_list ap; va_start(ap,fmt); vfprintf(stderr,fmt,ap); fputc('\n',stderr); va_end(ap);
}
static void savepath(char *o, size_t n, const char *p) { snprintf(o, n, "%s/save_%s", outdir, p); for (char *c = o + strlen(outdir) + 1; *c; c++) if (*c == '/') *c = '_'; }
int pin_save_write(const char *path, const void *d, size_t len)
{
    char p[512]; savepath(p, sizeof p, path);
    FILE *f = fopen(p, "wb"); if (!f) return -1;
    fwrite(d, 1, len, f); fclose(f); return 0;
}
int64_t pin_save_read(const char *path, void *buf, size_t cap)
{
    char p[512]; savepath(p, sizeof p, path);
    FILE *f = fopen(p, "rb"); if (!f) return PIN_E_NOENT;
    int64_t n = (int64_t)fread(buf, 1, cap, f); fclose(f); return n;
}

/* ---- frames ---- */
void host_frame_done(void)
{
    if (host_draw_enabled) {
        char p[512];
        snprintf(p, sizeof p, "%s/frame_%05ld.ppm", outdir, frame);
        FILE *f = fopen(p, "wb");
        if (f) {
            fprintf(f, "P6\n%d %d\n255\n", host_w, host_h);
            for (int i = 0; i < host_w * host_h; i++) {
                uint32_t c = host_color[i];
                unsigned char rgb[3] = { (unsigned char)c, (unsigned char)(c >> 8), (unsigned char)(c >> 16) };
                fwrite(rgb, 1, 3, f);
            }
            fclose(f);
            fprintf(stderr, "host: wrote %s\n", p);
        }
    }
    if (frame >= last_want) exit(0);
    frame++;
    if (realtime) {
        double t = rt0 + frame / 60.0;
        while (now_s() < t) {
#ifdef _WIN32
            Sleep(1);
#else
            usleep(1000);
#endif
        }
    }
    host_draw_enabled = wanted(frame);
}

/* ---- network (blocking connect, then non-blocking) ---- */
#define NS 16
static struct { int used; sock_t s; int closed; } socks[NS];
static uint32_t resolved[NS];
static int r_ok[NS];
static int a_resolve_start(const char *name)
{
    for (int h = 0; h < NS; h++) if (!r_ok[h]) {
        struct addrinfo hint, *res = 0;
        memset(&hint, 0, sizeof hint); hint.ai_family = AF_INET;
        if (getaddrinfo(name, 0, &hint, &res) || !res) return -22;
        resolved[h] = ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(res); r_ok[h] = 1; return h;
    }
    return -3;
}
static int a_resolve_result(int h, uint32_t *ip) { *ip = resolved[h]; r_ok[h] = 0; return 1; }
static void a_resolve_cancel(int h) { r_ok[h] = 0; }
static int a_connect(uint32_t ip, uint16_t port)
{
    for (int h = 0; h < NS; h++) if (!socks[h].used) {
        sock_t s = socket(AF_INET, SOCK_STREAM, 0);
        struct sockaddr_in a; memset(&a, 0, sizeof a);
        a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = ip;
        if (connect(s, (struct sockaddr *)&a, sizeof a)) { CLOSESOCK(s); return -19; }
#ifdef _WIN32
        u_long nb = 1; ioctlsocket(s, FIONBIO, &nb);
#else
        fcntl(s, F_SETFL, O_NONBLOCK);
#endif
        socks[h].used = 1; socks[h].s = s; socks[h].closed = 0; return h;
    }
    return -3;
}
static int a_state(int h) { return socks[h].closed ? PIN_NET_S_PEER_CLOSED : PIN_NET_S_OPEN; }
static int would_block(void)
{
#ifdef _WIN32
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EAGAIN || errno == EWOULDBLOCK;
#endif
}
static int64_t a_send(int h, const void *p, uint64_t n)
{
    int r = send(socks[h].s, (const char *)p, (int)n, 0);
    if (r < 0) return would_block() ? 0 : -20;
    return r;
}
static int64_t a_recv(int h, void *p, uint64_t n)
{
    if (socks[h].closed) return PIN_E_EOF;
    int r = recv(socks[h].s, (char *)p, (int)n, 0);
    if (r == 0) { socks[h].closed = 1; return PIN_E_EOF; }
    if (r < 0) return would_block() ? 0 : -20;
    return r;
}
static int a_close(int h) { if (socks[h].used) CLOSESOCK(socks[h].s); socks[h].used = 0; return 0; }
static uint64_t a_time_us(void) { return pin_time_us(); }
static void a_yield(void) {}
static int a_random(void *p, uint32_t n)
{
#ifdef _WIN32
    uint32_t count=n; unsigned char *b=p;
    while(n) { unsigned v; if(rand_s(&v)) return PIN_E_IO; size_t k=n<sizeof v?(size_t)n:sizeof v; memcpy(b,&v,k); b+=k; n-=k; }
    return (int)count;
#else
    FILE *f=fopen("/dev/urandom","rb"); if(!f) return PIN_E_IO;
    size_t got=fread(p,1,(size_t)n,f); fclose(f); return got==n?(int)n:PIN_E_IO;
#endif
}
static int a_open(uint32_t root, const char *p, uint32_t flags) { (void)root; (void)p; (void)flags; return PIN_E_NOENT; }
static const struct pin_abi abi = {
    .abi_major=1, .size=sizeof(struct pin_abi), .time_us=a_time_us, .time_utc=pin_utc, .sys_yield=a_yield,
    .net_resolve_start=a_resolve_start, .net_resolve_result=a_resolve_result, .net_resolve_cancel=a_resolve_cancel,
    .net_tcp_connect=a_connect, .net_state=a_state, .net_send=a_send, .net_recv=a_recv,
    .net_close=a_close, .net_abort=a_close, .sys_random=a_random, .fs_open=a_open,
};
const struct pin_abi *__pin_abi = &abi;

int main(void)
{
#ifdef _WIN32
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
#endif
    const char *fr = getenv("SS_FRAMES");
    if (!fr) fr = "0,60,600";
    for (const char *p = fr; *p && nwant < 64;) {
        want[nwant++] = strtol(p, (char **)&p, 10);
        if (*p == ',') p++;
        else break;
    }
    for (int i = 0; i < nwant; i++) if (want[i] > last_want) last_want = want[i];
    if (getenv("SS_OUT")) outdir = getenv("SS_OUT");
    realtime = getenv("SS_REALTIME") && atoi(getenv("SS_REALTIME"));
    utc0 = getenv("SS_UTC") ? atoll(getenv("SS_UTC")) : (int64_t)time(0);
    rt0 = now_s();
#ifdef SS_HTTPS
    const char *ca=getenv("SS_TEST_CA");
    if(ca) {
        FILE *f=fopen(ca,"rb"); if(!f) return 2;
        fseek(f,0,SEEK_END); long n=ftell(f); rewind(f);
        char *pem=calloc(1,(size_t)n+1); if(!pem) return 2;
        if(fread(pem,1,(size_t)n,f)!=(size_t)n) return 2; fclose(f);
        struct pin_http_config c={0}; c.extra_ca_pem=pem; c.extra_ca_pem_len=(size_t)n+1;
        c.flags=PIN_HTTP_CFG_ONLY_EXTRA_CA;
        if(pin_http_configure(&c)) return 2;
        /* libpinhttp copies the PEM when configured. */
        free(pem);
    }
#endif
    host_draw_enabled = wanted(0);
    char *args = getenv("SS_ARGS");
    char *argv[3] = { "saver", args ? args : "", 0 };
    return pin_main(args ? 2 : 1, argv);
}
