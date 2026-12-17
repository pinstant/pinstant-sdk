/* OS 7.2 pin_input.h: text (INP1 PIN_EV_TEXT), the pad deadzone switch and
 * pin_input_resync, against a fake kernel. MIT. */
#define PIN_ALLOW_DIRECT_INPUT 1   /* a fake kernel */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_input_abi.h>
const struct pin_abi *__pin_abi;
void pin_yield(void) {}
static struct pin_event q[16]; static int nq;
static int poll(struct pin_event *out, uint32_t max) { int n = nq < (int)max ? nq : (int)max; memcpy(out, q, (size_t)n * sizeof *out); memmove(q, q + n, (size_t)(nq - n) * sizeof *q); nq -= n; return n; }
static uint8_t kstate[32];
static int keys(uint8_t s[32]) { memcpy(s, kstate, 32); return 0; }
static uint32_t flags_set = 0xFFFF, dz_s, dz_t; static int set_calls;
static int set_flags(uint32_t f) { flags_set = f; set_calls++; return 0; }
static int deadzone(uint32_t s, uint32_t t) { dz_s = s; dz_t = t; return 0; }
static const struct pin_input_api inp = { PIN_INPUT_ABI, 0, sizeof inp, 0, set_flags, deadzone };
static int have_inp = 1;
static const void *get_abi(uint32_t major, uint32_t size) { return have_inp && major == PIN_INPUT_ABI && size <= sizeof inp ? (const void *)&inp : 0; }
static struct pin_boot boot;
const struct pin_boot *pin_boot_info(void) { return &boot; }
static void push(int type, int code, int value) { q[nq++] = (struct pin_event){ .type = (uint16_t)type, .code = (uint16_t)code, .value = value }; }
int main(void)
{
    static struct pin_abi abi; abi.size = sizeof abi; abi.event_poll = poll; abi.input_keys = keys; __pin_abi = &abi;
    boot.size = sizeof boot; boot.get_abi = (void *)get_abi;
    assert(pin_text_next() == 0 && set_calls == 1 && (flags_set & PIN_INPUT_F_TEXT));   /* first call asks the kernel */
    push(PIN_EV_KEY_DOWN, PIN_KEY_A, 0); push(PIN_EV_TEXT, PIN_KEY_A, 'a');
    push(PIN_EV_KEY_DOWN, 0x08, 0); push(PIN_EV_TEXT, 0x08, 0x20AC);
    pin_input_update();
    assert(pin_key_pressed(PIN_KEY_A));
    assert(pin_text_next() == 'a' && pin_text_next() == 0x20AC && pin_text_next() == 0 && set_calls == 1);
    assert(pin_text_enable(0) == 0 && !(flags_set & PIN_INPUT_F_TEXT));
    assert(pin_pad_deadzone(0, 0) == 0 && (flags_set & PIN_INPUT_F_PAD_DEADZONE) && dz_s == 0 && dz_t == 0);
    assert(pin_pad_deadzone(6000, 1000) == 0 && dz_s == 6000 && dz_t == 1000);
    assert(pin_pad_deadzone(-1, 0) == 0 && !(flags_set & PIN_INPUT_F_PAD_DEADZONE));
    /* resync: a key whose release was lost stops being held; no new presses */
    push(PIN_EV_KEY_DOWN, PIN_KEY_UP, 0); pin_input_update(); assert(pin_key_down(PIN_KEY_UP));
    memset(kstate, 0, sizeof kstate); kstate[PIN_KEY_SPACE >> 3] |= (uint8_t)(1u << (PIN_KEY_SPACE & 7));
    assert(pin_input_resync() == 0 && !pin_key_down(PIN_KEY_UP) && !pin_key_down(PIN_KEY_SPACE));
    uint8_t ks[32]; assert(pin_input_keys_held(ks) == 0 && (ks[PIN_KEY_SPACE >> 3] & (1u << (PIN_KEY_SPACE & 7))) && !pin_key_down(PIN_KEY_SPACE));
    puts("input text/deadzone/resync: all passed");
    return 0;
}
