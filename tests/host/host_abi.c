// host_abi.c - a host (Windows/POSIX-ish) implementation of the pin_abi
// subset libpinsys uses: files (all roots map to one folder), time, logging
// and non-blocking TCP + DNS. For testing libpinsys off the console:
//   tests/host/run_pinsys_tests.py builds this with the host clang.
// SPDX-License-Identifier: MIT
#ifdef _WIN32
#define _CRT_SECURE_NO_WARNINGS
#define _CRT_RAND_S             /* rand_s (sys_random) */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <io.h>
#include <direct.h>
#include <sys/stat.h>
#pragma comment(lib, "ws2_32.lib")
#else
#error "host_abi.c: only Windows is implemented"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <fcntl.h>
#include <time.h>
#include <pinstant/pin_abi.h>

static char card_root[512] = "card";
void host_set_card(const char *p) { snprintf(card_root, sizeof card_root, "%s", p); }
// PIN_ROOT_SYSTEM (rc5): env PINHOST_SYS = the system drive's /system/
// folder (unset: no system drive, PIN_E_GONE); PINHOST_SYS_LIMITED=1 = a
// program with "net" but not "system", as the kernel's syspolicy.h:
// stores.json + its temp name, and certs/cacert.pem read-only.
// PINHOST_NO_CARD=1: the card is not mounted (PIN_ROOT_CARD gives PIN_E_GONE).

static int full(uint32_t root, const char *p, char *out, size_t cap, int write)
{
    if (strstr(p, "..") || p[0] == '/') return PIN_E_ACCES;
    const char *base = card_root;
    if (root == PIN_ROOT_SYSTEM) {
        const char *sys = getenv("PINHOST_SYS");
        if (!sys || !sys[0]) return PIN_E_GONE;
        const char *lim = getenv("PINHOST_SYS_LIMITED");
        if (lim && lim[0] == '1' && strcmp(p, "stores.json") && strcmp(p, "stores.json.pin-tmp") &&
            (write || strcmp(p, "certs/cacert.pem"))) return PIN_E_ACCES;
        base = sys;
    } else if (root > PIN_ROOT_SYSTEM) return PIN_E_INVAL;
    else {
        const char *nc = getenv("PINHOST_NO_CARD");
        if (nc && nc[0] == '1') return PIN_E_GONE;
    }
    snprintf(out, cap, "%s%s%s", base, p[0] ? "/" : "", p);
    return 0;
}

#define MAXFD 64
static struct { int used, fd; HANDLE find; WIN32_FIND_DATAA fdat; int first; } fds[MAXFD];

static int h_open(uint32_t root, const char *path, uint32_t flags)
{
    char f[600];
    int e = full(root, path, f, sizeof f,
                 (flags & (PIN_O_WRITE | PIN_O_CREATE | PIN_O_TRUNC | PIN_O_APPEND)) != 0);
    if (e) return e;
    int i;
    for (i = 0; i < MAXFD && fds[i].used; i++) ;
    if (i == MAXFD) return PIN_E_NOMEM;
    if (flags & PIN_O_DIRECTORY) {
        char pat[620];
        snprintf(pat, sizeof pat, "%s/*", f);
        fds[i].find = FindFirstFileA(pat, &fds[i].fdat);
        if (fds[i].find == INVALID_HANDLE_VALUE) return PIN_E_NOENT;
        fds[i].used = 2; fds[i].first = 1;
        return i;
    }
    int of = _O_BINARY;
    if ((flags & PIN_O_READ) && (flags & PIN_O_WRITE)) of |= _O_RDWR;
    else if (flags & PIN_O_WRITE) of |= _O_WRONLY;
    else of |= _O_RDONLY;
    if (flags & PIN_O_CREATE) of |= _O_CREAT;
    if (flags & PIN_O_TRUNC) of |= _O_TRUNC;
    int fd = _open(f, of, _S_IREAD | _S_IWRITE);
    if (fd < 0) return PIN_E_NOENT;
    fds[i].used = 1; fds[i].fd = fd;
    return i;
}
static int64_t h_read(int i, void *b, uint64_t n) { int r = _read(fds[i].fd, b, (unsigned)(n > (1u << 30) ? (1u << 30) : n)); return r < 0 ? PIN_E_IO : r; }
static int64_t h_write(int i, const void *b, uint64_t n) { int r = _write(fds[i].fd, b, (unsigned)n); return r < 0 ? PIN_E_IO : r; }
static int64_t h_seek(int i, int64_t off, int wh) { return _lseeki64(fds[i].fd, off, wh); }
static int h_sync(int i) { (void)i; return 0; }
static int h_close(int i)
{
    if (fds[i].used == 2) FindClose(fds[i].find); else _close(fds[i].fd);
    fds[i].used = 0;
    return 0;
}
static int h_readdir(int i, struct pin_dirent *e)
{
    for (;;) {
        if (!fds[i].first && !FindNextFileA(fds[i].find, &fds[i].fdat)) return 0;
        fds[i].first = 0;
        const char *n = fds[i].fdat.cFileName;
        if (!strcmp(n, ".") || !strcmp(n, "..")) continue;
        memset(e, 0, sizeof *e);
        snprintf(e->name, sizeof e->name, "%s", n);
        e->type = (fds[i].fdat.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? PIN_FT_DIR : PIN_FT_FILE;
        e->size = ((uint64_t)fds[i].fdat.nFileSizeHigh << 32) | fds[i].fdat.nFileSizeLow;
        uint64_t ft = ((uint64_t)fds[i].fdat.ftLastWriteTime.dwHighDateTime << 32) | fds[i].fdat.ftLastWriteTime.dwLowDateTime;
        e->mtime_us = ft >= 116444736000000000ULL ? (int64_t)((ft - 116444736000000000ULL) / 10) : 0;   // FILETIME -> Unix
        return 1;
    }
}
static int h_stat(uint32_t root, const char *p, struct pin_stat *st)
{
    char f[600];
    struct _stat64 s;
    int e = full(root, p, f, sizeof f, 0);
    if (e) return e;
    if (_stat64(f, &s)) return PIN_E_NOENT;
    st->size = (uint64_t)s.st_size;
    st->mtime_us = (int64_t)s.st_mtime * 1000000;
    st->type = (s.st_mode & _S_IFDIR) ? PIN_FT_DIR : PIN_FT_FILE;
    return 0;
}
static int h_rename(uint32_t root, const char *a, const char *b)
{
    char fa[600], fb[600];
    int e = full(root, a, fa, sizeof fa, 1);
    if (!e) e = full(root, b, fb, sizeof fb, 1);
    if (e) return e;
    return MoveFileExA(fa, fb, MOVEFILE_REPLACE_EXISTING) ? 0 : PIN_E_IO;
}
static int h_remove(uint32_t root, const char *p)
{
    char f[600];
    struct pin_stat st;
    int e = h_stat(root, p, &st);
    if (e) return e;
    if ((e = full(root, p, f, sizeof f, 1))) return e;
    if (st.type == PIN_FT_DIR) return _rmdir(f) ? PIN_E_IO : 0;
    return _unlink(f) ? PIN_E_IO : 0;
}
static int h_mkdir(uint32_t root, const char *p)
{
    char f[600];
    int e = full(root, p, f, sizeof f, 1);
    if (e) return e;
    if (_mkdir(f)) return errno == EEXIST ? PIN_E_EXIST : PIN_E_IO;
    return 0;
}

static uint64_t h_time_us(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f); QueryPerformanceCounter(&c);
    return (uint64_t)(c.QuadPart / f.QuadPart * 1000000 + c.QuadPart % f.QuadPart * 1000000 / f.QuadPart);
}
static int64_t set_utc;
static int utc_quality = PIN_TIME_ESTIMATED;
void host_set_time_quality(int q) { utc_quality = q; }       // tests: PIN_TIME_UNKNOWN / ESTIMATED / SYNCED
static int h_time_utc(int64_t *us)
{
    if (utc_quality == PIN_TIME_UNKNOWN) { *us = (int64_t)h_time_us(); return PIN_TIME_UNKNOWN; }   // like the kernel
    *us = set_utc ? set_utc : (int64_t)time(0) * 1000000;
    return utc_quality;
}
static int h_time_set_utc(int64_t us, int q) { (void)q; set_utc = us; return 0; }
static void h_yield(void) { Sleep(0); }

// sys_random: the OS RNG; tests inject failures (n > 0: the next n calls
// fail, < 0: every call fails) like a hardware RNG that is not ready yet.
static int random_fail;
static unsigned random_calls;
void host_set_random_fail(int n) { random_fail = n; }
unsigned host_random_calls(void) { return random_calls; }
static int h_random(void *buf, uint32_t n)
{
    random_calls++;
    if (n > 65536) return PIN_E_INVAL;
    if (random_fail < 0) return PIN_E_IO;
    if (random_fail > 0) { random_fail--; return PIN_E_IO; }
    uint8_t *p = buf;
    for (uint32_t i = 0; i < n; i += 4) {
        unsigned v;
        if (rand_s(&v)) return PIN_E_IO;
        for (uint32_t k = 0; k < 4 && i + k < n; k++) p[i + k] = (uint8_t)(v >> (8 * k));
    }
    return (int)n;
}
static void h_sleep(uint64_t us) { Sleep((DWORD)(us / 1000)); }
static void h_log(int lvl, const char *s, size_t len) { (void)lvl; fprintf(stderr, "[log] %.*s\n", (int)len, s); }

// ---- net: blocking DNS (done at start), non-blocking TCP ----
#define MAXS 16
static struct { int used; SOCKET s; int connected, eof; } socks[MAXS];
static uint32_t dns_ip[8]; static int dns_state[8];
static int h_resolve_start(const char *name)
{
    struct addrinfo hints = { 0 }, *res = 0;
    hints.ai_family = AF_INET;
    int h = 0;
    for (; h < 8 && dns_state[h]; h++) ;
    if (h == 8) return PIN_E_NOMEM;
    if (getaddrinfo(name, 0, &hints, &res) || !res) { dns_state[h] = -1; return h; }
    dns_ip[h] = ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr;
    freeaddrinfo(res);
    dns_state[h] = 1;
    return h;
}
static int h_resolve_result(int h, uint32_t *ip) { int s = dns_state[h]; dns_state[h] = 0; if (s == 1) { *ip = dns_ip[h]; return 1; } return PIN_E_NOTFOUND; }
static void h_resolve_cancel(int h) { dns_state[h] = 0; }
static int h_connect(uint32_t ip, uint16_t port)
{
    int i = 0;
    for (; i < MAXS && socks[i].used; i++) ;
    if (i == MAXS) return PIN_E_NOMEM;
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET; a.sin_port = htons(port); a.sin_addr.s_addr = ip;
    connect(s, (struct sockaddr *)&a, sizeof a);
    socks[i].used = 1; socks[i].s = s; socks[i].connected = 0; socks[i].eof = 0;
    return i;
}
static int h_state(int h)
{
    if (socks[h].eof) return PIN_NET_S_PEER_CLOSED;
    if (socks[h].connected) return PIN_NET_S_OPEN;
    fd_set w, e; FD_ZERO(&w); FD_ZERO(&e); FD_SET(socks[h].s, &w); FD_SET(socks[h].s, &e);
    struct timeval tv = { 0, 0 };
    if (select(0, 0, &w, &e, &tv) > 0) {
        if (FD_ISSET(socks[h].s, &e)) return PIN_E_REFUSED;
        socks[h].connected = 1;
        return PIN_NET_S_OPEN;
    }
    return PIN_NET_S_CONNECTING;
}
static int64_t h_send(int h, const void *p, uint64_t n)
{
    int r = send(socks[h].s, p, (int)n, 0);
    if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : PIN_E_RESET;
    return r;
}
static int64_t h_recv(int h, void *p, uint64_t n)
{
    int r = recv(socks[h].s, p, (int)n, 0);
    if (r == 0) { socks[h].eof = 1; return PIN_E_EOF; }
    if (r < 0) return WSAGetLastError() == WSAEWOULDBLOCK ? 0 : PIN_E_RESET;
    return r;
}
static int h_close_s(int h) { closesocket(socks[h].s); socks[h].used = 0; return 0; }
int host_open_sockets(void) { int n = 0; for (int i = 0; i < MAXS; i++) n += socks[i].used; return n; }
int host_open_resolves(void) { int n = 0; for (int i = 0; i < 8; i++) n += dns_state[i] != 0; return n; }

static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;

void pin_log_str(int level, const char *s) { h_log(level, s, strlen(s)); }
void pin_logl(int level, const char *fmt, ...) { char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); pin_log_str(level, b); }
void pin_log(const char *fmt, ...) { char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap); pin_log_str(1, b); }

void host_abi_init(void)
{
    WSADATA w; WSAStartup(MAKEWORD(2, 2), &w);
    abi.abi_major = 1; abi.size = sizeof abi;
    abi.sys_log = h_log; abi.sys_yield = h_yield;
    abi.fs_open = h_open; abi.fs_read = h_read; abi.fs_write = h_write; abi.fs_seek = h_seek;
    abi.fs_sync = h_sync; abi.fs_close = h_close; abi.fs_readdir = h_readdir; abi.fs_stat = h_stat;
    abi.fs_rename = h_rename; abi.fs_remove = h_remove; abi.fs_mkdir = h_mkdir;
    abi.time_us = h_time_us; abi.time_utc = h_time_utc; abi.time_sleep_us = h_sleep; abi.time_set_utc = h_time_set_utc;
    abi.net_resolve_start = h_resolve_start; abi.net_resolve_result = h_resolve_result; abi.net_resolve_cancel = h_resolve_cancel;
    abi.net_tcp_connect = h_connect; abi.net_state = h_state; abi.net_send = h_send; abi.net_recv = h_recv;
    abi.net_close = h_close_s; abi.net_abort = h_close_s;
    abi.sys_random = h_random;
}
