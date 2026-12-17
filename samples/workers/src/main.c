// SPDX-License-Identifier: MIT
#include <pinstant/pin.h>
#include <pinstant/pin_threads.h>
#include <stdlib.h>

static const struct pin_threads_api *threads;
static uint32_t total;
struct work { unsigned marker; };
static struct work work[2] = {{11}, {22}};

static int compute(void *argument)
{
    struct work *task = argument;
    // Workers use only PTH1, atomics and owned memory. No malloc, logging,
    // errno, libc, input, graphics or ordinary ABI calls on these contexts.
    if (threads->tls_get() != task) return -1;
    for (unsigned i = 0; i < 10000; i++) {
        __atomic_add_fetch(&total, 1, __ATOMIC_RELAXED);
        if (!(i & 63) && threads->yield()) return -2;
    }
    return (int)task->marker;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    threads = pin_threads_get(pin_boot_info());
    if (!threads) { pin_log("PTH1 unavailable; optional worker sample skipped"); return 0; }
    struct pin_thread_caps caps = {.size = sizeof(caps)};
    if (threads->query(&caps) || caps.min_stack_size > 65536 || caps.stack_alignment > 16) return 1;
    // Two workers: ask for the shared core as well as our own worker core, so
    // they get one each. Without this both run on the one core. It never
    // fails; the answer is how many cores the workers are spread over.
    pin_log("workers are spread over %d core(s)", pin_threads_shared_core(threads, 1));
    // SDK malloc is 16-byte aligned. Allocation/free stay on the main context.
    void *stacks[2] = {malloc(65536), malloc(65536)};
    if (!stacks[0] || !stacks[1]) { free(stacks[0]); free(stacks[1]); return 1; }
    uint64_t handles[2];
    unsigned launched = 0;
    for (unsigned i = 0; i < 2; i++) {
        struct pin_thread_desc desc = {sizeof(desc), 0, compute, &work[i], stacks[i], 65536, &work[i]};
        int status = threads->create(&desc, &handles[i]);
        if (status == PIN_E_BUSY) { pin_log("worker core busy; continuing with %u workers", launched); break; }
        if (status) return 1; // kernel teardown cancels/joins before releasing our heap
        launched++;
    }
    for (unsigned i = 0; i < launched; i++) {
        int result;
        if (threads->join(handles[i], &result, 2000000) || result != (int)work[i].marker) {
            // Timeout never transfers stack ownership. Keep all allocations
            // until normal sys_exit performs the kernel's bounded teardown.
            pin_log("worker join failed; leaving stacks for kernel teardown");
            return 1;
        }
    }
    unsigned result = __atomic_load_n(&total, __ATOMIC_ACQUIRE);
    free(stacks[0]); free(stacks[1]); // every launched stack has now retired/joined
    pin_log("PTH1 sample: %u workers, %u atomic increments", launched, result);
    return result == launched * 10000 ? 0 : 1;
}
