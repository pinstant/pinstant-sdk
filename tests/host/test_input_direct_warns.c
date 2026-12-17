/* Direct use of the input entries warns (OS 7.2, pin_abi.h PIN_SDK_INPUT).
 * Built by input_sdk.py with -Werror=deprecated-declarations: it must FAIL. */
#include <pinstant/pin.h>
int direct(struct pin_event *e) { return pin_abi()->event_poll(e, 1); }
