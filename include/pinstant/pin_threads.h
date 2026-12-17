/* SPDX-License-Identifier: MIT
 * Cooperative multiplexed thread extension. Not a general CLR thread PAL.
 * Request from boot.get_abi(PIN_THREADS_ABI, sizeof(struct pin_threads_api)).
 * The ordinary v1 ABI layout is unchanged; old kernels return NULL.
 */
#ifndef PIN_THREADS_H
#define PIN_THREADS_H
#include <stdint.h>
#include <stddef.h>
#include <pinstant/pin_abi.h>
#define PIN_THREADS_ABI 0x50544831u
#define PIN_THREAD_FIXED_CORES 1u
#define PIN_THREAD_COOPERATIVE 2u
#define PIN_THREAD_EXPLICIT_TLS 4u
#define PIN_THREAD_MULTIPLEXED 8u
#define PIN_THREAD_CONTEXT_INDEX 16u
#define PIN_THREAD_MAIN_CALL 32u
#define PIN_THREAD_GPU_ASYNC 64u
#define PIN_THREAD_GPU_WAIT 128u
/* Display main_call callbacks defer lifecycle pumping to the outer checkpoint. */
#define PIN_THREAD_MAIN_CALL_DISPLAY 256u
#define PIN_THREAD_GPU_CSD 512u
/* The kernel understands the core request below (pin_threads_shared_core). */
#define PIN_THREAD_CORE_REQUEST 1024u
/* pin_thread_desc.flags of a core request: not a thread. The low bits are
 * the number of cores this program's workers are spread over from now on:
 * 1 = its own worker core (the default), 2 = also the core it shares with
 * the dashboard. entry and stack are unused; *handle receives the number
 * granted. Use pin_threads_shared_core(). */
#define PIN_THREAD_DESC_CORES 0x80000000u
/* The kernel quiesces a program's workers before a suspend when the program
 * asked for it (pin_threads_quiesce): it waits for them to be joined
 * instead of refusing. */
#define PIN_THREAD_QUIESCE 2048u
/* pin_thread_desc.flags of a quiesce opt-in: not a thread. Low bit: 1 = on,
 * 0 = off. *handle receives 1 when on. Use pin_threads_quiesce(). */
#define PIN_THREAD_DESC_QUIESCE 0x40000000u
#define PIN_THREAD_MAX_WORKERS 16u
struct pin_thread_caps {
    uint32_t size, flags, max_workers, stack_alignment;
    uint64_t min_stack_size;
};
struct pin_thread_desc {
    uint32_t size, flags;
    int (*entry)(void *);
    void *arg, *stack;
    uint64_t stack_size;
    void *tls;
};
struct pin_v3d_submit_cl;
struct pin_v3d_submit_csd;
struct pin_threads_api {
    uint32_t abi_major, abi_minor, size, reserved;
    int (*query)(struct pin_thread_caps *);
    int (*create)(const struct pin_thread_desc *, uint64_t *handle);
    /* Main context only. Timeout leaves the handle and stack owned/live. */
    int (*join)(uint64_t handle, int *result, uint64_t timeout_us);
    uint64_t (*current)(void); /* 0 main, >0 worker handle */
    int (*tls_set)(void *);
    void *(*tls_get)(void);
    int (*yield)(void); /* required cooperative lifecycle checkpoint */
    int (*wait_word)(volatile uint32_t *, uint32_t expected, uint64_t timeout_us);
    int (*wake_word)(volatile uint32_t *, uint32_t max_waiters);
    void (*exit)(int result); /* worker only, never returns */
    /* Minor 1: raw monotonic time, safe on workers; no app pause offset. */
    uint64_t (*clock_us)(void);
    /* Minor 2: dense per-context cache slot; pair with current() for reuse.
     * 0 main, 1..max_workers worker, UINT32_MAX invalid. */
    uint32_t (*context_index)(void);
    /* Minor 3: synchronous explicit dispatch to main's next cooperative pump.
     * Callback executes with MAIN context/TLS. Keep args alive until return;
     * do not hold locks main/callback needs, or exit/suspend from callbacks. */
    int (*main_call)(int64_t (*callback)(void *), void *arg, int64_t *result);
    /* Minor 4: worker-safe CL admission and nonblocking fence polling. No
     * main-thread pump is required. Submit may return PIN_E_AGAIN while busy;
     * keep command/BO memory live until its returned fence completes. These
     * are cooperative lifecycle checkpoints. Ordinary ABI calls stay main-only. */
    int64_t (*gpu_submit_cl)(const struct pin_v3d_submit_cl *);
    int (*gpu_poll)(int64_t fence);
    /* Minor 5: worker-only cooperative fence sleep, woken by OS completion.
     * Timeout is in microseconds; zero polls, UINT64_MAX waits indefinitely.
     * Old kernels expose the table only through gpu_poll. */
    int (*gpu_wait)(int64_t fence, uint64_t timeout_us);
    /* Minor 6: nonblocking worker-safe compute admission, sharing CL fence
     * ownership, backpressure and cooperative lifecycle semantics. */
    int64_t (*gpu_submit_csd)(const struct pin_v3d_submit_csd *);
};

/* Optional extension; retain the minor-4 prefix on older providers. Callers
 * must guard appended functions by returned minor, size and function pointer. */
static inline const struct pin_threads_api *pin_threads_get(const struct pin_boot *boot)
{
    if (!boot || boot->magic != PIN_BOOT_MAGIC ||
        boot->size < offsetof(struct pin_boot, get_abi) + sizeof(boot->get_abi) ||
        !boot->get_abi) return NULL;
    const struct pin_threads_api *api=(const struct pin_threads_api *)boot->get_abi(PIN_THREADS_ABI,sizeof(struct pin_threads_api));
    if(!api)api=(const struct pin_threads_api *)boot->get_abi(PIN_THREADS_ABI,offsetof(struct pin_threads_api,gpu_submit_csd));
    if(!api)api=(const struct pin_threads_api *)boot->get_abi(PIN_THREADS_ABI,offsetof(struct pin_threads_api,gpu_wait));
    return api && api->abi_major==PIN_THREADS_ABI && api->size>=offsetof(struct pin_threads_api,gpu_wait)?api:NULL;
}

/* Ask for the shared core, or give it back.
 *
 * Every program's workers run on the worker core (front program first, then
 * a game running under the dashboard, then the rest). A program that wants
 * more asks for the core the dashboard also uses: its workers then spill
 * there while the worker core is busy and the dashboard is not on it, so do
 * not put work on them that must never be late.
 *
 *   const struct pin_threads_api *t = pin_threads_get(pin_boot_info());
 *   int cores = pin_threads_shared_core(t, 1);     // before creating workers,
 *                                                  // and before Vulkan starts
 *
 * Main context only, at any time; it applies to all the program's workers
 * from their next yield. on = 0 gives the core back. pin_sys_info.cpu_count
 * follows (1 + worker cores).
 *
 * Returns the number of cores later workers are spread over: 2 or 1. Never
 * fails: 1 means it was not granted (no threads on this console, or not
 * called from the main context). A kernel from before the request existed
 * spreads every program's workers over both cores, so 2 there.
 *
 * Screensavers, apps and the dashboard ask the same way as games. */
static inline int pin_threads_shared_core(const struct pin_threads_api *t, int on)
{
    struct pin_thread_caps caps = { sizeof caps, 0, 0, 0, 0 };
    if (!t || !t->query || !t->create || t->query(&caps) != 0) return 1;
    if (!(caps.flags & PIN_THREAD_CORE_REQUEST)) return 2;
    struct pin_thread_desc d = { sizeof d, PIN_THREAD_DESC_CORES | (on ? 2u : 1u), 0, 0, 0, 0, 0 };
    uint64_t got = 1;
    if (t->create(&d, &got) != 0) return 1;
    return got >= 2 ? 2 : 1;
}
/* Let the console suspend you while you have workers ("quiesce, then freeze").
 *
 * Without this, a program with live workers cannot be suspended (frozen in
 * RAM or snapshotted to the card): Suspend is not offered and Home keeps it
 * running under the dashboard where the console can. After
 * pin_threads_quiesce(t, 1) returned 1, a suspend goes ahead like this:
 *
 *   1. PIN_EV_SUSPENDING arrives as usual. Flush your saves, then stop every
 *      worker and join it (finish any main_call and loading job too). You
 *      have about two seconds.
 *   2. Once none is left the console freezes you after your next frame. Your
 *      worker set goes with it: main TLS (tls_set), the shared-core request
 *      and this opt-in are back to their defaults.
 *   3. On PIN_EV_RESUMED (from RAM, or from the card after a reboot) call
 *      pin_threads_quiesce / pin_threads_shared_core / tls_set again as
 *      needed and start your workers again.
 *
 * If workers are still alive at the deadline the suspend is called off
 * (the console logs "did not stop its workers for SUSPENDING in time") and
 * PIN_EV_RESUMED arrives at once: start them again and carry on.
 *
 * Main context only. Returns 1 when on, 0 when off or when the console
 * cannot quiesce (no PIN_THREAD_QUIESCE in query's flags: an older kernel,
 * where a program with workers is never suspended). on = 0 withdraws it. */
static inline int pin_threads_quiesce(const struct pin_threads_api *t, int on)
{
    struct pin_thread_caps caps = { sizeof caps, 0, 0, 0, 0 };
    if (!t || !t->query || !t->create || t->query(&caps) != 0) return 0;
    if (!(caps.flags & PIN_THREAD_QUIESCE)) return 0;
    struct pin_thread_desc d = { sizeof d, PIN_THREAD_DESC_QUIESCE | (on ? 1u : 0u), 0, 0, 0, 0, 0 };
    uint64_t got = 0;
    if (t->create(&d, &got) != 0) return 0;
    return got ? 1 : 0;
}
#endif
