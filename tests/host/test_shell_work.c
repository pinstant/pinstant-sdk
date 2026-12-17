// SPDX-License-Identifier: MIT
// libpinshell's decode worker (shell_work.c) over a pthread stand-in for
// PTH1: jobs run on the worker, in order, all of them before a stop
// returns; an idle worker is stopped; a busy session (PIN_E_BUSY) and no
// provider run jobs on the caller; the quiesce opt-in is asked for, a
// suspend stops the worker and keeps it off, and the opt-in is renewed
// after the freeze. Linux host:
//   cc -std=gnu11 -O1 -g -pthread -fsanitize=address,undefined -DPS_WORK_THREADED \
//      -Iinclude -Iruntime/libpinshell tests/host/test_shell_work.c runtime/libpinshell/shell_work.c
#include <pinstant/pin.h>
#include <pinstant/pin_threads.h>
#include <pinstant/pin_shell.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

void ps_work_poll(void);
static int fails;
#define CHECK(c, what) do { if (c) printf("  ok   %s\n", what); else { printf("  FAIL %s\n", what); fails++; } } while (0)

static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
static uint64_t fake_ms_offset;
uint64_t psa_now_ms(void) { return now_us() / 1000 + fake_ms_offset; }
void pin_log(const char *fmt, ...) { (void)fmt; }
int pin_thread_libc_init(const struct pin_threads_api *t) { (void)t; return 0; }

// ---- PTH1 stand-in
static pthread_t worker_thread;
static pthread_t main_thread;
static int live, busy_mode, created, joined, quiesce_calls, quiesce_state, suspending;
int pin_suspending(void) { return suspending; }
struct start { struct pin_thread_desc d; int result; };
static struct start st;
static void *trampoline(void *a) { struct start *s = a; s->result = s->d.entry(s->d.arg); return 0; }
static int q(struct pin_thread_caps *c) { c->max_workers = 16; c->stack_alignment = 16; c->min_stack_size = 16384; c->flags = PIN_THREAD_QUIESCE; return 0; }
static int create(const struct pin_thread_desc *d, uint64_t *h)
{
    if (d->flags & PIN_THREAD_DESC_QUIESCE) { quiesce_calls++; quiesce_state = d->flags & 1; *h = quiesce_state; return 0; }
    if (busy_mode) return PIN_E_BUSY;
    if (live) return PIN_E_BUSY;
    st.d = *d; live = 1; created++;
    pthread_create(&worker_thread, 0, trampoline, &st);
    *h = 7;
    return 0;
}
static int join(uint64_t h, int *r, uint64_t to)
{
    (void)to;
    if (h != 7 || !live) return PIN_E_INVAL;
    pthread_join(worker_thread, 0);
    live = 0; joined++;
    if (r) *r = st.result;
    return 0;
}
static int yield_(void) { sched_yield(); return 0; }
static int wait_word(volatile uint32_t *w, uint32_t exp, uint64_t to)
{
    uint64_t end = now_us() + to;
    while (__atomic_load_n(w, __ATOMIC_ACQUIRE) == exp && now_us() < end) usleep(200);
    return __atomic_load_n(w, __ATOMIC_ACQUIRE) == exp ? PIN_E_TIMEDOUT : 0;
}
static int wake_word(volatile uint32_t *w, uint32_t n) { (void)w; (void)n; return 0; }
static uint64_t current(void) { return pthread_equal(pthread_self(), main_thread) ? 0 : 7; }
static struct pin_threads_api api = { .abi_major = PIN_THREADS_ABI, .abi_minor = 5, .size = sizeof(struct pin_threads_api),
                                      .query = q, .create = create, .join = join, .current = current, .yield = yield_,
                                      .wait_word = wait_word, .wake_word = wake_word };
static int provide = 1;
static const struct pin_abi *get_abi(uint32_t major, uint32_t min) { (void)min; return provide && major == PIN_THREADS_ABI ? (const struct pin_abi *)&api : 0; }
static struct pin_boot boot = { .magic = PIN_BOOT_MAGIC, .size = sizeof(struct pin_boot), .get_abi = get_abi };
const struct pin_boot *pin_boot_info(void) { return &boot; }

// ---- jobs
struct job { struct pin_shell_work w; int n; pthread_t ran_on; int order; };
static int seq;
static void run(void *a)
{
    struct job *j = a;
    j->ran_on = pthread_self();
    usleep(2000);
    j->order = __atomic_add_fetch(&seq, 1, __ATOMIC_ACQ_REL);
}

int main(void)
{
    main_thread = pthread_self();
    struct job jobs[40];
    memset(jobs, 0, sizeof jobs);
    for (int i = 0; i < 40; i++) { jobs[i].w.fn = run; jobs[i].w.arg = &jobs[i]; }

    int queued = 0;
    for (int i = 0; i < 10; i++) queued += pin_shell_work_submit(&jobs[i].w) == 0;
    CHECK(queued == 10 && created == 1, "ten jobs queued on one worker");
    uint64_t t0 = now_us();
    int all = 0;
    while (!all && now_us() - t0 < 2000000) { all = 1; for (int i = 0; i < 10; i++) all &= pin_shell_work_done(&jobs[i].w); usleep(500); }
    CHECK(all, "all done");
    int on_worker = 1, in_order = 1;
    for (int i = 0; i < 10; i++) { on_worker &= !pthread_equal(jobs[i].ran_on, main_thread); in_order &= jobs[i].order == i + 1; }
    CHECK(on_worker && in_order, "on the worker, in order");

    // a stop with jobs queued: every job is done when it returns
    for (int i = 10; i < 40; i++) pin_shell_work_submit(&jobs[i].w);   // 32 fit; the rest run here
    pin_shell_work_stop();
    all = 1; for (int i = 10; i < 40; i++) all &= pin_shell_work_done(&jobs[i].w);
    CHECK(all && joined == 1 && !live, "stop joins the worker and leaves nothing undone");

    // idle: stopped by the poll after a while
    struct job one = { .w = { run, 0, 0 } }; one.w.arg = &one;
    pin_shell_work_submit(&one.w);
    while (!pin_shell_work_done(&one.w)) usleep(500);
    ps_work_poll();
    CHECK(live, "not stopped while recently used");
    fake_ms_offset += 5000;
    ps_work_poll();
    CHECK(!live && joined == 2, "an idle worker is stopped");

    // another program's workers: run here
    busy_mode = 1;
    struct job two = { .w = { run, 0, 0 } }; two.w.arg = &two;
    CHECK(pin_shell_work_submit(&two.w) == 1 && pin_shell_work_done(&two.w) && pthread_equal(two.ran_on, main_thread),
          "session busy: the job runs on the caller");
    busy_mode = 0;
    struct job three = { .w = { run, 0, 0 } }; three.w.arg = &three;
    CHECK(pin_shell_work_submit(&three.w) == 0, "and the worker comes back once it is free");
    CHECK(quiesce_calls == 1 && quiesce_state == 1, "opted in to quiesce once");
    // a suspend: SUSPENDING stops and joins the worker; jobs run here until the freeze
    struct job four = { .w = { run, 0, 0 } }; four.w.arg = &four;
    CHECK(pin_shell_work_submit(&four.w) == 0 && live, "worker up before the suspend");
    suspending = 1;
    ps_work_poll();
    CHECK(!live && pin_shell_work_done(&four.w), "SUSPENDING: worker joined, its jobs done");
    struct job five = { .w = { run, 0, 0 } }; five.w.arg = &five;
    CHECK(pin_shell_work_submit(&five.w) == 1 && !live && pthread_equal(five.ran_on, main_thread), "while suspending: no new worker");
    suspending = 0;                                           // RESUMED (the freeze reset the set)
    ps_work_poll();
    struct job six = { .w = { run, 0, 0 } }; six.w.arg = &six;
    CHECK(pin_shell_work_submit(&six.w) == 0 && live && quiesce_calls == 2, "after RESUMED: worker back, opt-in renewed");
    pin_shell_work_stop();
    int w, m;
    pin_shell_work_stats(&w, &m);
    printf("  jobs: %d on the worker, %d on the caller\n", w, m);
    printf(fails ? "shell_work: %d FAILED\n" : "shell_work: PASS\n", fails);
    return fails != 0;
}
