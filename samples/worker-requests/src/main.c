// SPDX-License-Identifier: MIT
// Worker requests (WRQ1): a worker writes, reads and lists save files and
// does a plain HTTP GET, without the main thread doing any of it. The main
// thread only starts the worker, keeps its frame loop going and joins it.
// docs/worker-requests.md.
#include <pinstant/pin.h>
#include <pinstant/pin_threads.h>
#include <pinstant/pin_req.h>
#include <stdlib.h>
#include <string.h>
#include "http_worker.h"

static const struct pin_threads_api *threads;
static const struct pin_req_api *rq;
static struct {                     // the worker's results, read by main after join
    int64_t wrote, read;
    int entries, http_err, http_status;
    size_t http_len;
    int match;
} out;
static char page[4096];

static int worker(void *arg)
{
    (void)arg;
    // Files: the same save folder and rules as fs_open on the main thread.
    static const char text[] = "written by a worker";
    int f = pin_req_open(rq, PIN_ROOT_SAVE, "worker.txt", PIN_O_WRITE | PIN_O_CREATE | PIN_O_TRUNC);
    if (f < 0) return f;
    out.wrote = pin_req_write(rq, f, text, sizeof text);
    pin_req_close(rq, f);
    char back[64];
    f = pin_req_open(rq, PIN_ROOT_SAVE, "worker.txt", PIN_O_READ);
    if (f < 0) return f;
    out.read = pin_req_read(rq, f, back, sizeof back);
    pin_req_close(rq, f);
    out.match = out.read == (int64_t)sizeof text && !memcmp(back, text, sizeof text);
    int d = pin_req_open(rq, PIN_ROOT_SAVE, "", PIN_O_DIRECTORY);
    if (d >= 0) {
        struct pin_dirent e;
        while (pin_req_readdir(rq, d, &e) == 1) out.entries++;
        pin_req_close(rq, d);
    }
    // HTTP: libpinsys' client, its sockets posted as worker requests.
    struct http_worker w;
    http_worker_init(&w, rq, threads->clock_us);
    out.http_err = http_worker_get(&w, "http://neverssl.com/", page, sizeof page,
                                   &out.http_len, &out.http_status, threads->yield);
    return 0;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    threads = pin_threads_get(pin_boot_info());
    rq = pin_req_get(pin_boot_info());
    if (!threads || !rq) { pin_log("worker requests unavailable; sample skipped"); return 0; }
    void *stack = malloc(65536);
    struct pin_thread_desc desc = {sizeof desc, 0, worker, 0, stack, 65536, 0};
    uint64_t h;
    if (!stack || threads->create(&desc, &h)) { pin_log("no worker"); return 1; }
    int result;
    // The main thread stays free: a game would keep drawing frames here.
    while (threads->join(h, &result, 16000) == PIN_E_TIMEDOUT) pin_yield();
    free(stack);
    pin_log("worker requests: result %d, wrote %lld read %lld match %d, %d entries; GET err %d status %d %u bytes",
            result, (long long)out.wrote, (long long)out.read, out.match, out.entries,
            out.http_err, out.http_status, (unsigned)out.http_len);
    return result == 0 && out.match ? 0 : 1;
}
