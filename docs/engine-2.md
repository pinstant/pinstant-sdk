# Pinstant Engine 2.0

One signed game contains three native slices and one asset sheet. The
same Store archive works with the Pi 400 engine app and the built-in
PS101 and PC64 players. R40 still uses its Pocket runtime. Quake, NES
and other engine-specific game data keep their existing formats.

## Build a game

Start with samples/prism for PGL or samples/tidepool for rectangle drawing.
Change the identity, title, creator and version in cart.json. Run these
commands at the superproject root with Clang, LLD, OpenSSL and the SDK
packaging dependencies installed. Use the signing key trusted by the
players. A new key requires new player builds.

```sh
python3 sdk/tools/pin.py cart publish sdk/samples/prism out/engine2
python3 sdk/tools/pin.py cart package out/engine2/org.pinstant.prism-3.pcart out/engine2/store --creator pinstant --license MIT --pegi 3
```

Both commands operate locally. The release JSON lists compatible profiles
based on the CPU, services and engine version declared in sdk/profiles.
The package command creates placeholder
artwork. Use the game's actual license, creator ID and age rating.
Supply --source for copyleft software. Keep each published version
immutable. A rebuilt binary needs a higher integer version.

Install the engine archive first on Pi. Then install a game using the
appropriate command for the paired device. The desktop client needs the
Python zstandard module to read a Store archive for a built-in player.

```sh
pinpkg=out/engine2/store/org.pinstant.prism-3.tar.zst
pinctl deploy-app "$pinpkg"
pinctl cart --pc run "$pinpkg"
pinctl --host "$PS101_HOST" cart run "$pinpkg"
```

## Compatibility contract

| Layer | Value |
| --- | --- |
| Package format | pinstant, format_api 2 through 32 KiB and 3 above it |
| Signed PCT2 engine word | 0x00020000 |
| PNC1 calling convention | ABI 1, level 5, three slices |
| Core features | 31, covering drawing, assets, surface, PGL and services |
| Optional required features | save 32, audio 64, udp 128 |

Engine 2.0 keeps all 1.x calls in their original positions. Old engines
reject 2.0 before entry. New engines can run 1.2–1.4. The general kernel
and SDK select compatible engines before applying preferences. A package
update alone cannot upgrade an older system's resolver.

Include runtime/cart/dual.h and check `cart_engine(api)` at entry. For
timing and allocation, include cart_sdl.h, call `cart_sdl_init(api)` once,
then use SDL_GetTicks, SDL_malloc and SDL_free. Sample at least once per
32-bit microsecond clock wrap. The player reclaims outstanding allocations
on exit. The limit is 64 live allocations of at most 8 MiB each, subject
to available memory. Use cart_pgl.h for textured quads and the level 4 draw API.

### Large native cartridges

The default budget is **8 MiB (8,388,608 bytes)** per signed .pcart before
Store compression. This includes the 384-byte header, 256-byte signature,
three native code slices, alignment, directory and shared assets. Saves,
Store artwork and engine-specific data such as Quake PAKs are separate.
A build can lower PCART_MAX to suit a smaller machine. The SDK and Store
still enforce the 8 MiB upper bound.

Build a universal Engine 2.0 game as usual. Above 32 KiB the packager
automatically requires **pinstant format API 3**. The game call ABI stays
at Engine 2.0. Existing small packages retain their original requirement
and signatures. Update the Pi native player to package 7 or later first.
PC64 and PS101 need a rebuilt dashboard. Updated pinctl asks those hosts
for their limit before sending a large file and treats an unknown command
as the legacy limit. R40 Pocket is outside this format.

Place optional shared files under the cart source folder's assets/
directory. Relative names are case sensitive and limited to 55 ASCII
bytes using letters, digits, dots, underscores, hyphens and slashes.
The packer keeps base art at byte zero and appends a sorted PAS1 index.
Each file occurs once regardless of CPU count. Avoid empty files and links.

```c
#include "cart_assets.h"
uint32_t size;
const uint8_t *map = cart_asset((const struct cart_level2 *)api, "levels/one.bin", &size);
if (!map) return -1;
```

The view is read-only and valid until cart_main returns. Lookup allocates
nothing. Players first authenticate the complete cart, copy the selected
CPU image and shared data, then release the staging buffer before entry.
Allow RAM for both copies during launch. All assets stay resident during
play. Large streaming formats still need a dedicated provider.

Run `python3 -B sdk/tests/cart/large.py out/large/test` with the existing
signing key and the Clang, LLD, QEMU and SDK packaging tools. The test
executes one fixture on all three targets, builds an exact 8 MiB boundary
case and checks oversized input rejection. Use PIN_LARGE_CART pointing
to the resulting org.pinstant.large-1.pcart with the Store migration
test or kernel/cart/smoke_shelf.py for integration coverage.

For a mandatory service put e.g. `"requires":["save"]` in cart.json.
For optional behavior check api->features and handle service errors.
The Pi player supplies game-scoped save access and signed 16-bit PCM.
Audio open returns the actual rate or a negative error. Audio write returns
frames taken. Network support is opt-in on Pi via PIN_CART_UDP=1 and the
net permission. The default engine and Store exclude UDP-required games.
The updated PS101 and PC64 players provide core and save support.
The PS101 audio dashboard also supports speaker playback.
This SDL subset cannot link arbitrary SDL applications or existing native ELFs.

## Stereo effects

Include `cart_audio.h`. The mixer owns eight mono voices and submits a
single 48 kHz interleaved signed 16-bit stereo stream. It is allocation
free. Call it from the cart thread and keep sample memory valid until
the voice completes, stops or is replaced. Each gain is 0 to 256.
The example below assumes `pcm` points to mono 48 kHz signed 16-bit data.

```c
struct cart_mixer mix;
int sound = cart_audio_open(&mix, api) == 0;
while (!(api->buttons() & 32)) {
    if (sound && jump_pressed())
        cart_audio_play(&mix, 0, pcm, frames, 192, 128, 0);
    draw_game();
    if (cart_audio_pump(&mix) < 0) sound = 0;
    api->present();
}
cart_audio_close(&mix);
```

Call the pump before every present, including quiet frames. It primes
2048 frames, tracks fractional time and clock wrap, and retains short
writes for the next call. A full queue never blocks the game. Avoid
long stalls. The last play argument selects looping. Use
`cart_audio_stop(&mix, slot)` to stop a loop. Previously submitted PCM
can still play. Close before opening another stream. Check the return
from open even if the API advertises audio. Games with optional effects
should omit audio from their required features. See samples/tidepool.

Run the mixer tests from the project root.

```sh
clang -O2 -Isdk/runtime/cart sdk/tests/cart/audio.c -o /tmp/audio2
/tmp/audio2
bash sdk/tests/cart/mix-cart.sh
```

## Local saves

Include `cart_save.h` alongside `dual.h`. Check `cart_has_saves(api)` when
saving is optional. The original Engine 2.0 builds on PS101 and PC64
lack this feature. Require it in cart.json only if gameplay depends on it.

```c
uint32_t best = 0, prior;
if (cart_save_read(api, "best.dat", &prior, sizeof prior) == sizeof prior)
    best = prior;
/* At the end of a round, when the record changes */
if (score > best && cart_has_saves(api)) {
    if (cart_save_write(api, "best.dat", &score, sizeof score) == 0)
        best = score;
}
```

Use case-consistent keys of 1 to 31 ASCII letters, digits, underscores,
hyphens or dots, with no leading dot. Write whole records up to 4096 bytes.
Reads return the full file length even if the buffer was shorter. Negative
results indicate missing data or an error. Writes return zero on success.
Keep records versioned, use fixed-width fields and compare lengths before
decoding. Avoid saving in the frame loop. Storage can be full or unavailable
even on a supported player. See games/snake/cart/game.c for an example.

The Pi uses libpin storage. Built-in players alternate checksummed records
on their local boot media and verify writes by reading them back. The PS101
writer still accepts only the configured bench card. These calls provide
local persistence without a cross-device sync guarantee.

## Store and testing

Set PIN_CART_PUBLIC_KEY on the Store to the RSA-2048 public PEM corresponding
to the player key. Only trust reviewed sources. Native code runs with the
engine's privileges. The server checks the envelope, signature, identity,
version, API and all slice extents. Non-admin uploads require review.
PC64 and PS101 views share approved portable game archives through
X-Pinstant-Profile. Their engine comes with the dashboard. Compatibility
filtering excludes Pi-only capabilities and R40.

```sh
openssl pkey -in "$PIN_CART_KEY" -pubout -out out/engine2/signing-public.pem
export PIN_CART_PUBLIC_KEY="$PWD/out/engine2/signing-public.pem"
export PIN_CART_TEST_PACKAGES="$PWD/out/engine2/store"
python3 -m pytest -q store/tests/test_native_carts.py store/tests/test_engines.py
clang -O2 -ffunction-sections -fdata-sections -Isdk/include -Isdk/runtime/cart sdk/tests/cart/engine2.c -Wl,--gc-sections -o /tmp/engine2
/tmp/engine2 out/engine2/org.pinstant.prism-3.pcart
```

The signed integration tests need the engine and all five example releases.
The test Store is isolated. No public release is made by this procedure.


## Full-resolution SDK games

Pinstant Native v8 also provides format API 4. Use
`tools/full_cart.py` and its `package(project, dest, version, release)`
helper on a disposable copy of a trusted AArch64 SDK project. It updates
the staged manifest and builds a signed PCT3 executable plus the original
assets, media and licenses in one Store game package. Set PIN_CART_KEY to
the matching RSA-2048 private key. Keep the key outside the project.
The executable signature covers the game ID, version, target, relocation
table and image. The package manifest hashes separate assets. Games run
with the player's privileges. Only package reviewed code.

The PCT3 header is little-endian `<4s7I64s` with magic, total size,
game version, target (2 for AArch64), entry offset, initialized image
size, memory size, relocation count and NUL-terminated game ID.
Each relocation is an offset and addend pair of 32-bit integers.
The image follows, then a 256-byte RSA PKCS#1 v1.5 SHA-256 signature.
The player zeroes the remaining memory and writes base plus addend
at each relocation. The image budget is 96 MiB in memory and the signed
file budget is 8 MiB. Game data files are outside these limits.

One Store archive carries the Pi executable, a signed PCE1 companion
for ARMv7 and x86-64, and one copy of the game assets. The companion
binds the ID, version, both slices and an ordered table of asset names,
sizes and offsets with a SHA-256 digest over their bytes. Each slice
contains a position-independent image and relative fixups. This SDK
path supports the framebuffer games using libpin input, 48 kHz stereo
PCM, one audio stream and saves up to 256 KiB. No GPU API or network
library is exposed to these slices. Keep using PCT2 for compact PGL games.

Build with AArch64 SDK tools, arm-none-eabi-gcc, native x86-64 gcc,
OpenSSL and PIN_CART_KEY. Keep game IDs within 32 ASCII bytes. The
embedded player reserves 80 MiB for game heap and up to another 80 MiB
for data and the relocated image. Install the Pi archive as usual.
For updated PC64 or PS101 dashboards stage to a mounted volume with
a free slot (0 to 7), the matching public key and Python zstandard.

```sh
python3 tools/stage_embedded.py GAME.tar.zst /media/console --key player.pem --slot 0
```

The tool refuses occupied slots and asset collisions. The root gets
one PCB2 bank and a digest-named data file. Never overwrite an existing
bank by copying files from a staging folder. The raw PCT2 network
installer handles compact carts only. Back up saves before updating.
