/* Assigned-player ABI layout and optional wrapper. MIT. */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <pinstant/pin_input.h>
const struct pin_abi *__pin_abi;
static int calls;
static int read_player(uint32_t player, struct pin_player_state *out)
{
    assert(player == 7 && out->size == 112);
    out->flags = PIN_PLAYER_F_PAD | PIN_PLAYER_F_KEYBOARD | PIN_PLAYER_F_MOUSE;
    out->mouse_x = -1234567890123LL;
    calls++;
    return PIN_E_ACCES;
}
int main(void)
{
    struct pin_abi a = {0};
    struct pin_player_state out = {.size = sizeof out};
    assert(sizeof out == 112 && sizeof a == 1232);
    assert(offsetof(struct pin_player_state, keys) == 32);
    assert(offsetof(struct pin_player_state, mouse_x) == 64);
    assert(offsetof(struct pin_abi, input_player) == 16 + 8 * 150);
    assert(pin_input_player(7, &out) == PIN_E_NOSYS);
    __pin_abi = &a;
    a.size = 1216;
    a.input_player = read_player;
    assert(pin_input_player(7, &out) == PIN_E_NOSYS && !calls);
    a.size = 1223;
    assert(pin_input_player(7, &out) == PIN_E_NOSYS && !calls);
    a.size = sizeof a;
    assert(pin_input_player(7, &out) == PIN_E_ACCES && calls == 1);
    assert(out.flags == 7 && out.mouse_x == -1234567890123LL);
    a.input_player = 0;
    assert(pin_input_player(7, &out) == PIN_E_NOSYS);
    puts("input player: layout, rc14/truncated/null guards and argument/error forwarding passed");
}
