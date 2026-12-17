// SPDX-License-Identifier: MIT
// The shell's workers (pin_shell_work_*, pin_shell.h).
//
// The dashboard's frame loop (core 3) should only draw and take input, so
// work that is pure computation (decoding art and wordmarks, baking the
// blurred background, parsing JSON) and, from OS 7.1, file reads run on a
// small pool of worker threads (PTH1, pin_threads.h; the kernel puts them on
// core 2). Jobs come in three priorities (what is on screen, a prefetch of
// what is next, idle work); a worker always takes the most urgent one, and a
// job not yet started can be cancelled (its caller scrolled away).
//
// Files from a worker: workers may not make ordinary kernel calls. On a
// kernel with worker requests (WRQ1, pin_req.h; OS 7.1) the shell's file
// helpers (psa_read, psa_list, psa_exists, pin_shell_file_*) notice they run
// on a worker and post their reads to the kernel instead; a job marked
// PIN_SHELL_WORK_F_IO may then run on a worker. Without WRQ1, or without
// workers, an IO job waits on the main context and runs from the shell's
// poll within a small time budget each frame (PS_MAIN_BUDGET_US), so it is
// still never done inside a frame the caller is drawing. A job without the
// flag that finds no worker runs at once on the caller's context, as before.
//
// The workers live only while the shell is in front and has work. They are
// stopped and joined before a game is launched or resumed
// (pin_shell_auto_games_pause, pin_shell_work_stop) and after WORK_IDLE_MS
// without a job. The shell opts in to "quiesce, then freeze"
// (pin_threads_quiesce): while a suspend is under way (pin_suspending) the
// workers are stopped and joined and none starts; after the freeze the
// opt-in is gone, so it is asked for again at the next start. Jobs are short
// (an image, a file, a parse) and a worker yields between them, so a pause
// request is answered long before the kernel's 2 s limit.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_shell.h>
#include "pinshell_int.h"

#define WORK_IDLE_MS     3000
#define WORK_STACK       (256 * 1024)    // stb_image's JPEG/PNG decoders keep their state on the heap
#define PS_MAIN_BUDGET_US 4000           // IO jobs run on the main context: at most this much a poll

#ifndef PS_WORKERS
#define PS_WORKERS 2
#endif

// The queue: one list per priority, guarded by a spin lock (workers are
// cooperative: one holding it is never switched out mid-way).
static struct pin_shell_work *q_first[3], *q_last[3];
static struct pin_shell_work *m_first, *m_last;   // IO jobs waiting for the main context
static volatile uint32_t q_lock, q_count, w_quit, w_stopping;
static volatile uint32_t w_busy[PS_WORKERS];
static uint64_t last_job_ms;
static int done_inline, done_worker;     // jobs so far (pin_shell_work_stats)

static void lock(void) { while (__atomic_exchange_n(&q_lock, 1, __ATOMIC_ACQUIRE)) { } }
static void unlock(void) { __atomic_store_n(&q_lock, 0, __ATOMIC_RELEASE); }
static void finish(struct pin_shell_work *w) { __atomic_store_n(&w->done, 1, __ATOMIC_RELEASE); }
static int prio_of(const struct pin_shell_work *w) { int p = w->prio & 3; return p > 2 ? 2 : p; }
static void push(struct pin_shell_work **first, struct pin_shell_work **last, struct pin_shell_work *w)
{
    w->next_ = 0;
    if (*last) (*last)->next_ = w; else *first = w;
    *last = w;
}
static struct pin_shell_work *pop(struct pin_shell_work **first, struct pin_shell_work **last)
{
    struct pin_shell_work *w = *first;
    if (w) { *first = w->next_; if (!*first) *last = 0; }
    return w;
}
// A job taken off a queue: cancelled ones finish without running.
static void run(struct pin_shell_work *w)
{
    if (!__atomic_load_n(&w->cancel, __ATOMIC_ACQUIRE)) w->fn(w->arg);
    finish(w);
}

#if (defined(__aarch64__) && !defined(PIN_HOST)) || defined(PS_WORK_THREADED)
#include <pinstant/pin_threads.h>
#include <pinstant/pin_thread_libc.h>
#include <pinstant/pin_req.h>

static const struct pin_threads_api *T;
static const struct pin_req_api *RQ;     // WRQ1: files from a worker (OS 7.1)
static int t_state;                      // 0 not tried, 1 usable, -1 not available
static void *stacks[PS_WORKERS];
static uint64_t handles[PS_WORKERS];     // 0: none
static int n_live;
static int quiesce_on;                   // pin_threads_quiesce accepted (until a freeze clears it)
static int was_suspending;

static int worker(void *slot)
{
    int me = (int)(intptr_t)slot;
    for (;;) {
        struct pin_shell_work *w = 0;
        if (__atomic_load_n(&q_count, __ATOMIC_ACQUIRE)) {
            lock();
            for (int p = 0; p < 3 && !w; p++) w = pop(&q_first[p], &q_last[p]);
            if (w) __atomic_sub_fetch(&q_count, 1, __ATOMIC_RELEASE);
            unlock();
        }
        if (w) {
            __atomic_store_n(&w_busy[me], 1, __ATOMIC_RELEASE);
            run(w);
            __atomic_add_fetch(&done_worker, 1, __ATOMIC_RELAXED);
            __atomic_store_n(&w_busy[me], 0, __ATOMIC_RELEASE);
            if (T->yield()) return 1;                         // cancelled (the shell is ending)
            continue;
        }
        if (__atomic_load_n(&w_quit, __ATOMIC_ACQUIRE)) return 0;
        T->wait_word(&q_count, 0, 200000);                    // a lifecycle checkpoint too
        if (T->yield()) return 1;
    }
}

static int threads_ok(void)
{
    if (t_state) return t_state > 0;
    T = pin_threads_get(pin_boot_info());
    struct pin_thread_caps caps = { .size = sizeof caps };
    t_state = T && !T->query(&caps) && caps.min_stack_size <= WORK_STACK && caps.stack_alignment <= 16 &&
              T->abi_minor >= 2 && pin_thread_libc_init(T) == 0 ? 1 : -1;   // malloc on the workers
    if (t_state < 0) { pin_log("shell: no worker threads here: jobs run on the main context"); return 0; }
    RQ = pin_req_get(pin_boot_info());
    pin_log("shell: %d workers; files from workers: %s", PS_WORKERS, RQ ? "yes (WRQ1)" : "no");
    return 1;
}

// At least one worker running (more while there is a queue for them).
static int start(void)
{
    if (!threads_ok() || pin_suspending()) return n_live > 0;  // quiesced for a suspend: none starts
    int want = (int)__atomic_load_n(&q_count, __ATOMIC_ACQUIRE);
    if (want < 1) want = 1;
    if (want > PS_WORKERS) want = PS_WORKERS;
    if (n_live >= want) return 1;
    if (!quiesce_on) quiesce_on = pin_threads_quiesce(T, 1);   // 0 on a kernel without it: never suspended with a worker
    __atomic_store_n(&w_quit, 0, __ATOMIC_RELEASE);
    for (int i = 0; i < PS_WORKERS && n_live < want; i++) {
        if (handles[i]) continue;
        if (!stacks[i] && !(stacks[i] = aligned_alloc(16, WORK_STACK))) break;
        struct pin_thread_desc d = { sizeof d, 0, worker, (void *)(intptr_t)i, stacks[i], WORK_STACK, 0 };
        uint64_t h = 0;
        int r = T->create(&d, &h);
        if (r) { if (r != PIN_E_BUSY && !n_live) t_state = -1; break; }   // busy: the set is full; try later
        handles[i] = h;
        n_live++;
    }
    return n_live > 0;
}

void pin_shell_work_stop(void)
{
    if (!n_live) return;
    __atomic_store_n(&w_stopping, 1, __ATOMIC_RELEASE);
    __atomic_store_n(&w_quit, 1, __ATOMIC_RELEASE);
    T->wake_word(&q_count, PS_WORKERS);
    for (int i = 0; i < PS_WORKERS; i++) {
        if (!handles[i]) continue;
        int res = 0;
        if (T->join(handles[i], &res, 2000000)) {
            // Still running a job: leave it be (the stack stays ours); the next
            // stop or the shell's end joins it.
            pin_log("shell: worker %d did not stop in 2 s", i);
            continue;
        }
        handles[i] = 0;
        n_live--;
    }
    if (n_live) { __atomic_store_n(&w_stopping, 0, __ATOMIC_RELEASE); return; }
    // whatever is left in the queue runs here, so every job is done
    for (;;) {
        struct pin_shell_work *w = 0;
        for (int p = 0; p < 3 && !w; p++) w = pop(&q_first[p], &q_last[p]);
        if (!w) break;
        q_count--;
        run(w); done_inline++;
    }
    __atomic_store_n(&w_stopping, 0, __ATOMIC_RELEASE);
}
static int running(void) { return n_live > 0; }
static void wake(void) { T->wake_word(&q_count, 1); }
static int busy(void) { for (int i = 0; i < PS_WORKERS; i++) if (__atomic_load_n(&w_busy[i], __ATOMIC_ACQUIRE)) return 1; return 0; }
// SUSPENDING: stop and join now (the kernel freezes only once none is left);
// after RESUMED the opt-in is asked for again.
static void quiesce_poll(void)
{
    int s = pin_suspending();
    if (s && n_live) pin_shell_work_stop();
    if (s && !was_suspending) quiesce_on = 0;                 // the freeze resets the worker set
    was_suspending = s;
}
int pin_shell_work_io(void) { return threads_ok() && RQ != 0; }
// This context is one of our workers: its stack is one of theirs.
int ps_on_worker(void)
{
    char here;
    uintptr_t sp = (uintptr_t)&here;
    for (int i = 0; i < PS_WORKERS; i++)
        if (stacks[i] && sp >= (uintptr_t)stacks[i] && sp < (uintptr_t)stacks[i] + WORK_STACK) return 1;
    return 0;
}
const void *ps_worker_req(void) { return RQ && ps_on_worker() ? RQ : 0; }
#else
static int start(void) { return 0; }
void pin_shell_work_stop(void) {}
static int running(void) { return 0; }
static void wake(void) {}
static int busy(void) { return 0; }
static void quiesce_poll(void) {}
int pin_shell_work_io(void) { return 0; }
int ps_on_worker(void) { return 0; }
const void *ps_worker_req(void) { return 0; }
#endif

// A long job (a rescan's prefetch) stops early when the workers are being
// stopped (a launch, a suspend) and is asked for again later.
int ps_work_stopping(void) { return (int)__atomic_load_n(&w_stopping, __ATOMIC_ACQUIRE); }

int pin_shell_work_submit2(struct pin_shell_work *w, int prio_flags)
{
    __atomic_store_n(&w->done, 0, __ATOMIC_RELAXED);
    __atomic_store_n(&w->cancel, 0, __ATOMIC_RELAXED);
    w->prio = prio_flags;
    last_job_ms = psa_now_ms();
    int io = prio_flags & PIN_SHELL_WORK_F_IO;
    if ((!io || pin_shell_work_io()) && start()) {
        lock();
        push(&q_first[prio_of(w)], &q_last[prio_of(w)], w);
        __atomic_add_fetch(&q_count, 1, __ATOMIC_RELEASE);
        unlock();
        start();                                              // a second worker for a longer queue
        wake();
        return 0;
    }
    if (io) {                                                 // files, but only the main context may: from the poll
        push(&m_first, &m_last, w);
        return 2;
    }
    run(w);                                                   // no worker: now
    done_inline++;
    return 1;
}
int pin_shell_work_submit(struct pin_shell_work *w) { return pin_shell_work_submit2(w, PIN_SHELL_WORK_VISIBLE); }

void pin_shell_work_cancel(struct pin_shell_work *w) { if (w) __atomic_store_n(&w->cancel, 1, __ATOMIC_RELEASE); }

int pin_shell_work_done(const struct pin_shell_work *w) { return (int)__atomic_load_n(&w->done, __ATOMIC_ACQUIRE); }

void pin_shell_work_stats(int *on_worker, int *inline_)
{
    if (on_worker) *on_worker = __atomic_load_n(&done_worker, __ATOMIC_RELAXED);
    if (inline_) *inline_ = done_inline;
}

// IO jobs waiting for the main context, most urgent first, for at most
// PS_MAIN_BUDGET_US (one always runs).
static void main_jobs(void)
{
    if (!m_first) return;
    uint64_t t0 = psa_now_us();
    for (int p = 0; p < 3; p++)
        for (struct pin_shell_work **pp = &m_first, *prev = 0; *pp;) {
            struct pin_shell_work *w = *pp;
            if (prio_of(w) != p && !w->cancel) { prev = w; pp = &w->next_; continue; }
            *pp = w->next_;
            if (m_last == w) m_last = prev;
            run(w); done_inline++;
            if (psa_now_us() - t0 >= PS_MAIN_BUDGET_US) return;
        }
}

// Every frame (pin_shell_poll): main-context jobs, and idle workers are
// stopped, so the session is free for whoever comes to the front next.
void ps_work_poll(void)
{
    quiesce_poll();
    main_jobs();
    if (!running()) return;
    if (!__atomic_load_n(&q_count, __ATOMIC_ACQUIRE) && !busy() && psa_now_ms() - last_job_ms >= WORK_IDLE_MS)
        pin_shell_work_stop();
}
