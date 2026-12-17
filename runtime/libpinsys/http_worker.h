// http_worker.h - http.c from a worker thread: a transport over worker
// requests (WRQ1, <pinstant/pin_req.h>, docs/worker-requests.md).
//
// Copyright (C) 2026 The Pinstant authors.
// SPDX-License-Identifier: MIT
//
// A worker may not call the net ABI; this transport posts each socket call
// as a worker request instead. Each would-block call (nothing to read yet,
// still connecting, send buffer full, name not resolved yet) lets the kernel
// hold the answer for up to wait_us, so a worker driving http_poll() sleeps
// instead of spinning.
//
// Plain http:// only: https:// fails to connect (libpinhttp's TLS transport
// still uses the main thread's ABI).
//
// http.c keeps its requests and connections in globals: one context drives
// http_* at a time. A program that fetches from a worker does all of its
// libpinsys HTTP there (or keeps the main thread's own use apart in time).
#ifndef LIB_HTTP_WORKER_H
#define LIB_HTTP_WORKER_H
#include "http.h"
#include <pinstant/pin_req.h>

struct http_worker {
    struct http_transport t;             // pass &w->t to http_req.transport or http_set_transport
    const struct pin_req_api *rq;
    uint64_t (*clock_us)(void);          // pin_threads_api.clock_us: worker-safe
    uint64_t wait_us;                    // how long one would-block call may sleep (default 20 ms)
};

void http_worker_init(struct http_worker *w, const struct pin_req_api *rq, uint64_t (*clock_us)(void));

// A whole GET into a buffer, from a worker. HTTP_OK and *len / *status, or
// HTTP_ERR_*. A body bigger than cap is HTTP_ERR_ABORTED (*len = cap bytes
// kept). yield: pin_threads_api.yield, called between polls (may be NULL).
int http_worker_get(struct http_worker *w, const char *url, void *buf, size_t cap,
                    size_t *len, int *status, int (*yield)(void));
#endif
