/* pin_input.h on a kernel without INP1: the 7.2 calls say NOSYS. MIT. */
#define PIN_ALLOW_DIRECT_INPUT 1
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <pinstant/pin.h>
const struct pin_abi *__pin_abi;
void pin_yield(void) {}
static int poll(struct pin_event *o, uint32_t m) { (void)o; (void)m; return 0; }
static struct pin_boot boot;
const struct pin_boot *pin_boot_info(void) { return &boot; }
int main(void)
{
    static struct pin_abi abi; abi.size = sizeof abi; abi.event_poll = poll; __pin_abi = &abi; boot.size = sizeof boot;
    assert(pin_text_next() == PIN_E_NOSYS && pin_pad_deadzone(0, 0) == PIN_E_NOSYS && pin_text_enable(1) == PIN_E_NOSYS);
    puts("input 7.2 calls on an old kernel: NOSYS");
    return 0;
}
