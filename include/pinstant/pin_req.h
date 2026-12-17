/* SPDX-License-Identifier: MIT
 * Worker requests (WRQ1): file, socket and a few system calls for worker
 * threads (pin_threads.h). A worker may not call the ordinary ABI: the
 * kernel is not re-entrant across cores. Instead it posts a request here;
 * the console carries it out on its system core (core 0's chore loop),
 * with the program's own permissions and sandbox, as if the program had
 * made the call, and the worker collects the answer. The worker blocks
 * only itself: the program's main thread never runs the call (unlike
 * pin_threads_api.main_call). docs/worker-requests.md.
 *
 * An optional side table, separate from ABI 1 and PTH1:
 *
 *     const struct pin_req_api *rq =
 *         (const void *)boot->get_abi(PIN_REQ_ABI, sizeof *rq);
 *
 * NULL on a console without it (or without worker threads).
 *
 * Lifetime: the request is copied at submit (path, host name and the bytes
 * to write or send included), and the answer waits in kernel memory until
 * finish() copies it out. The kernel never keeps a pointer into the
 * program. A ticket belongs to the context (main or worker) that
 * submitted it; when that worker ends, or the program exits, its tickets
 * are cancelled. Files and sockets opened through requests belong to the
 * program: any of its contexts may use them through requests, and they are
 * closed when it exits. */
#ifndef PIN_REQ_H
#define PIN_REQ_H
#include <stdint.h>
#include <stddef.h>
#include <pinstant/pin_abi.h>
#define PIN_REQ_ABI UINT32_C(0x31515257)   /* "WRQ1" */

/* pin_req.op. "->" is the result finish() returns (>= 0) and what it copies
 * to out; any op may instead return a PIN_E_* error. */
#define PIN_REQ_FILE_OPEN    1u   /* a=root (PIN_ROOT_*), b=PIN_O_* flags, str=path -> file handle */
#define PIN_REQ_FILE_CLOSE   2u   /* a=handle -> 0 */
#define PIN_REQ_FILE_READ    3u   /* a=handle, len=most bytes -> bytes read (0 = end); out: the bytes */
#define PIN_REQ_FILE_WRITE   4u   /* a=handle, data/len -> bytes written */
#define PIN_REQ_FILE_SEEK    5u   /* a=handle, b=offset, c=PIN_SEEK_* -> new position */
#define PIN_REQ_FILE_STAT    6u   /* a=root, str=path -> 0; out: struct pin_stat */
#define PIN_REQ_DIR_READ     7u   /* a=handle (opened with PIN_O_DIRECTORY) -> 1 entry, 0 end; out: struct pin_dirent */
#define PIN_REQ_NET_RESOLVE 16u   /* str=host name -> 1; out: uint32_t IPv4, network order.
                                   * Waits for the answer up to timeout_us (0 = 10 s): PIN_E_TIMEDOUT */
#define PIN_REQ_NET_CONNECT 17u   /* a=IPv4 (network order), b=port -> socket handle, still connecting */
#define PIN_REQ_NET_STATE   18u   /* a=socket -> PIN_NET_S_*; waits while CONNECTING */
#define PIN_REQ_NET_SEND    19u   /* a=socket, data/len -> bytes taken; waits while 0 (send buffer full) */
#define PIN_REQ_NET_RECV    20u   /* a=socket, len=most bytes -> bytes (out: them), PIN_E_EOF; waits while 0 */
#define PIN_REQ_NET_CLOSE   21u   /* a=socket, b=1 abort (RST) instead of close -> 0 */
#define PIN_REQ_TIME_UTC    32u   /* -> PIN_TIME_* quality; out: int64_t microseconds since 1970 */
#define PIN_REQ_RANDOM      33u   /* len=bytes (<= 4096) -> bytes; out: hardware random bytes (PIN_E_AGAIN: warming up) */
#define PIN_REQ_SUSPEND_LIST 48u  /* a=first, len=bytes of out (whole struct pin_suspend_entry, <= 48) -> total
                                   * count, as app_suspend_list; out: the entries. Needs "apps_manage" (7.1.1+;
                                   * older kernels answer PIN_E_INVAL) */

/* "waits": the kernel keeps a would-block answer (connecting, nothing to
 * read, no send space) for up to timeout_us, finishing early as soon as
 * there is progress, an error or the end. 0 = answer at once. */

#define PIN_REQ_MAX_DATA   65536u   /* most bytes one READ/WRITE/SEND/RECV moves */
#define PIN_REQ_MAX_STR    255u     /* most bytes of str (path or host name) */

struct pin_req {
    uint32_t size;               /* sizeof(struct pin_req) */
    uint32_t op;                 /* PIN_REQ_* */
    uint32_t flags;              /* 0 */
    uint32_t reserved;           /* 0 */
    int64_t  a, b, c;            /* arguments, per op */
    const char *str;             /* path or host name, copied at submit */
    const void *data;            /* WRITE/SEND: the bytes, copied at submit */
    uint64_t len;                /* WRITE/SEND: bytes in data; READ/RECV/RANDOM: most bytes wanted */
    uint64_t timeout_us;         /* would-block ops: how long the kernel may wait for progress */
};

struct pin_req_caps {
    uint32_t size;               /* sizeof(struct pin_req_caps) */
    uint32_t flags;              /* 0 */
    uint32_t max_pending;        /* tickets one program may hold at once */
    uint32_t max_data;           /* PIN_REQ_MAX_DATA */
};

struct pin_req_api {
    uint32_t abi_major, abi_minor, size, reserved;
    int (*query)(struct pin_req_caps *caps);
    /* Post a request. A ticket > 0, or PIN_E_INVAL (bad request or
     * pointer), PIN_E_AGAIN (this program holds max_pending tickets, or
     * the console's queue is full: finish some first), PIN_E_NOMEM,
     * PIN_E_ACCES (not a worker or the program in front). */
    int64_t (*submit)(const struct pin_req *req);
    /* Sleep until the ticket's answer is ready: 0, PIN_E_TIMEDOUT, or
     * PIN_E_NOENT (not this context's ticket). 0 polls; UINT64_MAX waits
     * as long as it takes. A cooperative checkpoint: pause, resume and
     * cancellation are handled inside, as in pin_threads_api.yield. */
    int (*wait)(int64_t ticket, uint64_t timeout_us);
    /* Collect a ready answer: copies the op's output (see the ops) into out
     * and frees the ticket, returning the op's result. PIN_E_AGAIN: not
     * ready yet (the ticket stays). PIN_E_INVAL: out is too small for the
     * output (the ticket stays). PIN_E_NOENT: not this context's ticket. */
    int64_t (*finish)(int64_t ticket, void *out, uint64_t out_cap);
    /* Give the ticket up: its answer is thrown away. An op already being
     * carried out still completes (a file written, a socket opened: the
     * program closes those as usual). 0 or PIN_E_NOENT. */
    int (*cancel)(int64_t ticket);
};
/* ---- helpers (SDK only) ----
 * Each one is a whole request: submit, sleep in wait() until the answer is
 * ready, finish. Call them from a worker; they are lifecycle checkpoints.
 * Results as the ops above (PIN_E_* on failure). */
static inline const struct pin_req_api *pin_req_get(const struct pin_boot *boot)
{
    if (!boot || boot->magic != PIN_BOOT_MAGIC ||
        boot->size < offsetof(struct pin_boot, get_abi) + sizeof(boot->get_abi) || !boot->get_abi) return NULL;
    const struct pin_req_api *rq = (const struct pin_req_api *)boot->get_abi(PIN_REQ_ABI, sizeof(struct pin_req_api));
    return rq && rq->abi_major == PIN_REQ_ABI && rq->size >= sizeof(struct pin_req_api) ? rq : NULL;
}
static inline int64_t pin_req_call(const struct pin_req_api *rq, const struct pin_req *r, void *out, uint64_t cap)
{
    int64_t t = rq->submit(r);
    if (t < 0) return t;
    int e = rq->wait(t, UINT64_MAX);
    if (e) { rq->cancel(t); return e; }
    return rq->finish(t, out, cap);
}
static inline struct pin_req pin_req_make(uint32_t op, int64_t a, int64_t b, int64_t c)
{
    struct pin_req r = { sizeof(struct pin_req), op, 0, 0, a, b, c, NULL, NULL, 0, 0 };
    return r;
}
static inline int pin_req_open(const struct pin_req_api *rq, uint32_t root, const char *path, uint32_t flags)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_OPEN, root, flags, 0); r.str = path; return (int)pin_req_call(rq, &r, NULL, 0); }
static inline int pin_req_close(const struct pin_req_api *rq, int h)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_CLOSE, h, 0, 0); return (int)pin_req_call(rq, &r, NULL, 0); }
static inline int64_t pin_req_read(const struct pin_req_api *rq, int h, void *buf, uint64_t n)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_READ, h, 0, 0); r.len = n; return pin_req_call(rq, &r, buf, n); }
static inline int64_t pin_req_write(const struct pin_req_api *rq, int h, const void *buf, uint64_t n)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_WRITE, h, 0, 0); r.data = buf; r.len = n; return pin_req_call(rq, &r, NULL, 0); }
static inline int64_t pin_req_seek(const struct pin_req_api *rq, int h, int64_t off, int whence)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_SEEK, h, off, whence); return pin_req_call(rq, &r, NULL, 0); }
static inline int pin_req_stat(const struct pin_req_api *rq, uint32_t root, const char *path, struct pin_stat *out)
{ struct pin_req r = pin_req_make(PIN_REQ_FILE_STAT, root, 0, 0); r.str = path; return (int)pin_req_call(rq, &r, out, sizeof *out); }
static inline int pin_req_readdir(const struct pin_req_api *rq, int h, struct pin_dirent *out)
{ struct pin_req r = pin_req_make(PIN_REQ_DIR_READ, h, 0, 0); return (int)pin_req_call(rq, &r, out, sizeof *out); }
/* 1 and *ip_be, or PIN_E_* (PIN_E_TIMEDOUT after timeout_us; 0 = 10 s). */
static inline int pin_req_resolve(const struct pin_req_api *rq, const char *host, uint32_t *ip_be, uint64_t timeout_us)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_RESOLVE, 0, 0, 0); r.str = host; r.timeout_us = timeout_us; return (int)pin_req_call(rq, &r, ip_be, sizeof *ip_be); }
static inline int pin_req_connect(const struct pin_req_api *rq, uint32_t ip_be, uint16_t port)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_CONNECT, ip_be, port, 0); return (int)pin_req_call(rq, &r, NULL, 0); }
static inline int pin_req_net_state(const struct pin_req_api *rq, int s, uint64_t wait_us)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_STATE, s, 0, 0); r.timeout_us = wait_us; return (int)pin_req_call(rq, &r, NULL, 0); }
static inline int64_t pin_req_send(const struct pin_req_api *rq, int s, const void *p, uint64_t n, uint64_t wait_us)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_SEND, s, 0, 0); r.data = p; r.len = n; r.timeout_us = wait_us; return pin_req_call(rq, &r, NULL, 0); }
static inline int64_t pin_req_recv(const struct pin_req_api *rq, int s, void *p, uint64_t n, uint64_t wait_us)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_RECV, s, 0, 0); r.len = n; r.timeout_us = wait_us; return pin_req_call(rq, &r, p, n); }
static inline int pin_req_net_close(const struct pin_req_api *rq, int s, int abort_)
{ struct pin_req r = pin_req_make(PIN_REQ_NET_CLOSE, s, abort_, 0); return (int)pin_req_call(rq, &r, NULL, 0); }
#endif
