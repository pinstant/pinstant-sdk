// test_lifecycle.c - host test of libpin's app lifecycle requests
// (runtime/libpin/lifecycle.c + the event side in input.c): pin_request_quit
// / pin_request_suspend against a fake kernel table, the one-save-path edge
// (pin_save_requested), and the fallbacks on a kernel without the rc9 calls.
// Built and run by tests/host/run_lifecycle_tests.py.
// SPDX-License-Identifier: MIT
#define PIN_ALLOW_DIRECT_INPUT 1   /* a fake kernel */
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

const struct pin_abi *__pin_abi;
const struct pin_boot *pin_boot_info(void) { return 0; }   /* no INP1 here (OS 7.2 input: input_sdk.py) */
static struct pin_abi T;
static int fails, runs;
#define CHECK(c) do { runs++; if (!(c)) { fails++; printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// ---- fake kernel: an event queue + the two requests
static struct pin_event q[16];
static int qn;
static void push(int type, int value) { memset(&q[qn], 0, sizeof q[qn]); q[qn].type = (uint16_t)type; q[qn].value = value; qn++; }
static int f_event_poll(struct pin_event *out, uint32_t max)
{
    int n = qn < (int)max ? qn : (int)max;
    memcpy(out, q, (size_t)n * sizeof *out);
    memmove(q, q + n, (size_t)(qn - n) * sizeof *q);
    qn -= n;
    return n;
}
static void f_yield(void) {}
void pin_yield(void) { __pin_abi->sys_yield(); }   // start.c's, without the rest of crt0

#ifdef PIN_REQUEST_CHECK
static int answer_quit, answer_susp, calls_quit, calls_susp;
static uint32_t last_flags;
static int f_req_quit(uint32_t f)
{
    calls_quit++; last_flags = f;
    if (answer_quit == 0 && !(f & PIN_REQUEST_CHECK)) push(PIN_EV_QUIT_REQUEST, 5000);
    return answer_quit;
}
static uint32_t loading_asked;
static int f_loading(uint32_t ms) { loading_asked = ms; return (int)(ms > 30000 ? 30000 : ms); }
static int f_req_suspend(uint32_t f)
{
    calls_susp++; last_flags = f;
    if (answer_susp == 0 && !(f & PIN_REQUEST_CHECK)) push(PIN_EV_SUSPENDING, 0);
    return answer_susp;
}
#endif

static void table(size_t size)
{
    memset(&T, 0, sizeof T);
    T.size = (uint32_t)size;
    T.event_poll = f_event_poll;
    T.sys_yield = f_yield;
#ifdef PIN_REQUEST_CHECK
    T.sys_request_quit = f_req_quit;
    T.sys_request_suspend = f_req_suspend;
    T.sys_loading = f_loading;
#endif
    __pin_abi = &T;
}

static void old_kernel(void)
{
    // a kernel table that ends before the rc9 entries: quit still works
    // (libpin raises it itself), suspend says NOSYS
    printf("old kernel (table without sys_request_*):\n");
#ifdef PIN_REQUEST_CHECK
    table(offsetof(struct pin_abi, sys_request_quit));
#else
    table(sizeof(struct pin_abi));
#endif
    CHECK(pin_can_request_quit() == 0);
    CHECK(pin_can_request_suspend() == PIN_E_NOSYS);
    CHECK(pin_request_suspend() == PIN_E_NOSYS);
    CHECK(pin_loading(5000) == PIN_E_NOSYS);
    pin_input_update();
    CHECK(!pin_quit_requested() && !pin_save_requested());
    CHECK(pin_request_quit() == 0);
    CHECK(!pin_save_requested());               // seen at the next update, like a kernel event
    pin_input_update();
    CHECK(pin_quit_requested());
    CHECK(pin_save_requested());                // the one save path
    pin_input_update();
    CHECK(pin_quit_requested() && !pin_save_requested());   // an edge: once
    CHECK(pin_request_quit() == 0);             // asking again: nothing new
    pin_input_update();
    CHECK(!pin_save_requested());
}

#ifdef PIN_REQUEST_CHECK
static void new_kernel(void)
{
    printf("kernel with rc9:\n");
    table(sizeof(struct pin_abi));
    answer_susp = 0;
    CHECK(pin_can_request_suspend() == 0 && calls_susp == 1 && last_flags == PIN_REQUEST_CHECK);
    pin_input_update();
    CHECK(!pin_save_requested());               // a check changes nothing
    CHECK(pin_request_suspend() == 0 && last_flags == 0);
    pin_input_update();
    CHECK(pin_suspending() && pin_save_requested());
    CHECK(!pin_quit_requested());
    push(PIN_EV_RESUMED, 1234);                 // the player resumed us
    pin_input_update();
    CHECK(!pin_suspending() && !pin_save_requested());
    // refusals come back as they are
    static const int codes[] = { PIN_E_NOTSUP, PIN_E_ACCES, PIN_E_NOSPC, PIN_E_BUSY, PIN_E_AGAIN };
    for (int i = 0; i < 5; i++) {
        answer_susp = codes[i];
        CHECK(pin_request_suspend() == codes[i]);
        CHECK(pin_can_request_suspend() == codes[i]);
        pin_input_update();
        CHECK(!pin_suspending() && !pin_save_requested());
    }
    answer_quit = PIN_E_NOTSUP;                 // e.g. a shell: no local fallback for a refusal
    CHECK(pin_request_quit() == PIN_E_NOTSUP && pin_can_request_quit() == PIN_E_NOTSUP);
    pin_input_update();
    CHECK(!pin_quit_requested());
    answer_quit = 0;
    CHECK(pin_request_quit() == 0);
    pin_input_update();
    CHECK(pin_quit_requested() && pin_save_requested());
    // the loading hint goes straight to the kernel
    CHECK(pin_loading(12000) == 12000 && loading_asked == 12000);
    CHECK(pin_loading(60000) == 30000);
    CHECK(pin_loading(0) == 0 && loading_asked == 0);
}
#endif

static void minidash_pause(void)
{
    struct pin_event ev;
    CHECK(!pin_paused());
    push(PIN_EV_INPUT_FOCUS, 0);
    pin_input_update();
    CHECK(!pin_paused());                     // default is live
    pin_set_pause_on_minidash(1);
    CHECK(pin_paused());                      // can opt in with the panel open
    pin_set_pause_on_minidash(0);
    CHECK(!pin_paused());
    pin_set_pause_on_minidash(1);
    push(PIN_EV_INPUT_FOCUS, 1);
    CHECK(pin_input_poll(&ev) && !pin_paused());

    push(PIN_EV_INPUT_FOCUS, 0);
    CHECK(pin_input_poll(&ev) && pin_paused());
    push(PIN_EV_OVERLAY_ACTIVATE, 2);
    pin_input_update();
    CHECK(pin_paused() && pin_overlay_next(&ev) && ev.value == 2);
    push(PIN_EV_PAUSED, 0);
    push(PIN_EV_INPUT_FOCUS, 1);
    pin_input_update();
    CHECK(pin_paused());                      // focus cannot resume a system pause
    pin_set_pause_on_minidash(0);
    CHECK(pin_paused());
    push(PIN_EV_RESUMED, 1234);
    pin_input_update();
    CHECK(!pin_paused());

    pin_set_pause_on_minidash(1);
    push(PIN_EV_INPUT_FOCUS, 0);
    push(PIN_EV_INPUT_FOCUS, 0);
    pin_input_update();
    CHECK(pin_paused() && !pin_suspending() && !pin_save_requested());
    push(PIN_EV_INPUT_FOCUS, 1);
    pin_input_update();
    CHECK(!pin_paused());                     // duplicate focus events are harmless
    push(PIN_EV_INPUT_FOCUS, 0);
    push(PIN_EV_INPUT_FOCUS, 1);
    pin_input_update();
    CHECK(!pin_paused());                     // both edges in one frame
    pin_set_pause_on_minidash(0);
}

// libpin keeps its state in statics: one mode per process ("old" / "new").
int main(int argc, char **argv)
{
    table(sizeof T);
    push(PIN_EV_KEY_DOWN, 1); q[0].code=4;
    pin_input_update();
    CHECK(pin_key_down(4) && pin_key_pressed(4));
    push(PIN_EV_INPUT_FOCUS, 0);
    pin_input_update();
    CHECK(!pin_paused() && !pin_key_down(4) && !pin_key_pressed(4));
    push(PIN_EV_INPUT_FOCUS, 1);
    pin_input_update();
    CHECK(!pin_paused() && !pin_key_down(4));
    minidash_pause();
    const char *mode = argc > 1 ? argv[1] : "old";
    if (!strcmp(mode, "new")) {
#ifdef PIN_REQUEST_CHECK
        new_kernel();
#else
        printf("kernel with rc9: skipped (pin_abi.h has no sys_request_* yet)\n");
#endif
    } else old_kernel();
    printf("lifecycle (%s): %d checks, %d failed\n", mode, runs, fails);
    return fails != 0;
}
