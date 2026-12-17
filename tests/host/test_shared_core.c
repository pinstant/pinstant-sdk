/* SPDX-License-Identifier: MIT
 * pin_threads_shared_core() against three consoles: one from before the
 * request existed, one that grants it, one that does not. */
#include <stdio.h>
#include <string.h>
#include <pinstant/pin_threads.h>

static int checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint32_t caps_flags;
static int creates, last_want, grant, create_rc, query_rc;
static int q(struct pin_thread_caps *c)
{
    if (query_rc) return query_rc;
    c->flags = caps_flags; c->max_workers = PIN_THREAD_MAX_WORKERS;
    return 0;
}
static int cr(const struct pin_thread_desc *d, uint64_t *h)
{
    creates++;
    if (d->size != sizeof *d || !(d->flags & PIN_THREAD_DESC_CORES) || d->entry || d->stack || d->stack_size) return PIN_E_INVAL;
    last_want = (int)(d->flags & ~PIN_THREAD_DESC_CORES);
    if (create_rc) return create_rc;
    *h = (uint64_t)(last_want < grant ? last_want : grant);
    return 0;
}

int main(void)
{
    struct pin_threads_api t;
    memset(&t, 0, sizeof t);
    t.query = q; t.create = cr;

    /* no threads at all */
    CHECK(pin_threads_shared_core(0, 1) == 1);
    query_rc = PIN_E_NOSYS; CHECK(pin_threads_shared_core(&t, 1) == 1 && creates == 0); query_rc = 0;

    /* an older kernel: no request, and it spreads workers over both cores anyway. Nothing is sent to it. */
    caps_flags = PIN_THREAD_MULTIPLEXED;
    CHECK(pin_threads_shared_core(&t, 1) == 2 && creates == 0);

    /* a kernel with the request */
    caps_flags = PIN_THREAD_MULTIPLEXED | PIN_THREAD_CORE_REQUEST;
    grant = 2;
    CHECK(pin_threads_shared_core(&t, 1) == 2 && creates == 1 && last_want == 2);
    CHECK(pin_threads_shared_core(&t, 0) == 1 && creates == 2 && last_want == 1);
    grant = 1;                                   /* not granted: not an error */
    CHECK(pin_threads_shared_core(&t, 1) == 1 && last_want == 2);
    create_rc = PIN_E_ACCES;                     /* called from a worker: still no failure for the caller */
    CHECK(pin_threads_shared_core(&t, 1) == 1);

    printf("shared core: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
