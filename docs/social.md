# Social: friends, the "playing" line and invites (SOC1)

Players have friends on their store account (the store's website: Friends, and
the **Social** microapp in the mini-dash). Games can use that without network
access and without ever seeing the player's account:

| Call (`#include <pinstant/pin_social.h>`) | What it does |
|---|---|
| `pin_social_status(&gen)` | `PIN_SOCIAL_S_NONE` (no data yet), `_SIGNED_OUT`, `_READY`; `gen` changes when the friends list or your invites change |
| `pin_social_friends(out, max)` | copies up to `max` friends (who is about first): name, display name, state (offline / online / away / playing), what they play and the line that game set; returns how many there are |
| `pin_social_set_detail("Lap 2 of 3")` | your "playing" line, 63 bytes at most; friends see "Playing Kart - Lap 2 of 3" while your game runs. `""` clears it; a new run starts without one |
| `pin_social_invite("ann", data, len)` | invite a friend to your game with up to 256 bytes of join data (room code, host address...). Queued; the console sends it within seconds |
| `pin_social_invite_take(&in)` | the next invite to your game: who from, and the join data. 1 = got one, 0 = none |
| `in.flags & PIN_SOCIAL_INV_ACCEPTED` | the player accepted this invite in the Social app, which started (or resumed) your game for it with the argument `--social-join`: join without asking. Check `invite_take` at start-up and when the generation changes |

All of them return at once (nothing blocks) and need no permission.

**Older consoles.** OS 6 and older have no SOC1 table: every call returns
`PIN_E_NOSYS`. Check `pin_social_available()` and hide social features when
it is 0. The helpers do the version check (`get_abi(PIN_SOCIAL_ABI, ...)`),
so your game runs everywhere.

```c
static uint32_t seen = ~0u;
uint32_t gen;
if (pin_social_status(&gen) == PIN_SOCIAL_S_READY && gen != seen) {
    seen = gen;
    struct pin_social_friend f[16];
    int n = pin_social_friends(f, 16);      /* n may be more than 16 */
    ...
    struct pin_social_invite in;
    while (pin_social_invite_take(&in) == 1) join_room(in.from, in.data, in.len);
}
pin_social_set_detail("In the lobby");
```

## How it works

- The **Social microapp** (`org.pinstant.micro.social`, `apps/micro/social`)
  has a background tick (docs/modal-apps.md in the kernel: 2 ms slices between
  frames). It polls the store's `/api/v1/social/pulse` every 20 s, publishes
  the friends list into the kernel's SOC1 table, sends the invites games
  queued, hands incoming invites to the game they are for, and posts toasts
  for new messages, friend requests and invites (Home on a toast opens the
  app on that chat or the Requests tab).
- The kernel keeps the table in RAM (`src/kernel/social.c`): games read and
  queue, only the Social app may publish. The account token stays in the app.
- The store shows a line only while that console really runs that game, and
  only to friends. Invites are between friends only and expire after 10
  minutes. Chat is not available to games (by design).

## Limits (v1)

- An invite reaches the game when it is running: the toast says who invited
  you to what; start the game and it gets the invite. Launching a game from an
  invite is a later step.
- Signing in after boot: the background tick picks the account up at the next
  restart (it may not read files once running). The window itself works at once.
- Text entry is pinui's text field (docs/on-screen-keyboard.md): the OS
  on-screen keyboard (OSK1, it works over the mini-dash), pinui's own on an
  older OS (the native text entry is refused while the mini-dash is up).

Tests: `python tests/host/run_social.py` (the helpers and the version gate),
`python apps/micro/social/test/run.py` (the app's model and its window in the
PC harness against a fake store), kernel `python test/social_host/run.py`.
