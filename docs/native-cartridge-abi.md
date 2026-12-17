# Pinstant native cartridge ABI v1

**[Engine 2.0](engine-2.md)** retains the ABI v1 prefix. The signed cart builder targets ARMv7
(PS101), x86-64 (PC64) and AArch64 (Pi 400) by default. Use
`pin cart build --dual` for the earlier ARMv7 and x86-64 layout.
See [hardware instructions](../../kernel/cart/DASHBOARD.md).
The local Store accepts reviewed native carts when configured with a trusted public key.

PCRT v1 keeps the original asset and ARMv7 offsets. The x86-64 span
includes the AArch64 PNC1 slice and a 16-byte trailer. The trailer
is P64X followed by three little-endian u32 values giving layout 1,
the original x86-64 length and the AArch64 length, both including
their 48-byte headers. The signature covers the entire bundle.
Validate each entry against its own extent. Align the start of the
AArch64 image immediately after its header to 4096 bytes at link and
load time so ADRP addresses the correct page. Synchronize instruction
caches after copying the authenticated code and before calling it.

The first acceptance test is one unchanged native game binary running on
the R40 and PS101. A developer should be able to update the Pinstant
engine on either board without rebuilding that game.

## What ships where

| Owner | Responsibility |
| --- | --- |
| Cart | Game identity, minimum engine level, game logic compiled for each supported CPU ABI, shared content and licences |
| Pinstant engine | Stable calls for the game, shared SDK implementation, PGL, SDL compatibility, resource lifetime and board-specific tuning |
| Hardware profile | Build the engine and board adapters, select usable CPU ABIs, describe available features and limits |
| Kernel and dashboard | Verify packages, resolve the engine, launch it in the game's context and manage saves and permissions |

A CPU ABI specifies instructions, data layout and calling conventions. A
**slice** is the game's native code and initial data for one such ABI.
A new board can reuse an existing slice once its engine passes compatibility
tests. A new CPU ABI needs a new slice. Keep reproducible source builds so
the catalogue can acquire new targets later.

## Packaging and selection

Reuse the existing [engine package model](making-an-engine.md). A proposed
game manifest fragment is shown below. A cart can have one slice or many.
The first content file is an index. Shared assets appear only once.

```json
{
  "type": "game",
  "requires": {"format": "pinstant", "format_api": 1},
  "content": ["cart.json", "code/arm32.pnc", "assets/tiles.png"]
}
```

Proposed contents of `cart.json` for the example:

```json
{
  "layout": 1,
  "abi_major": 1,
  "slices": [{"target": 1, "file": "code/arm32.pnc"}],
  "features": ["draw"]
}
```

Use one game ID, version, save namespace and set of shared assets. Every
slice must implement the same game and declare identical requirements.
Reject duplicate targets, missing files, file paths outside the package and
disagreement between the manifest, index and slice. A Store may deliver
just the matching slice with a verified index for that subset. An offline
archive can carry all slices.

**Native code needs executable-package review and trust.** Existing data-only
cart review is insufficient. Do not pass untrusted code to a shared-address
space engine. Verify provenance and content before loading. A digest alone
detects corruption, not authorship. Do not automatically grant a cart every
permission held by its engine.

### Three independent versions

| Value | Rule |
| --- | --- |
| Engine package version | Changes for each release, including board-specific fixes |
| `format_api` | Minimum compatible Pinstant service level required by a cart. A higher engine level must implement all earlier levels within this ABI major |
| ABI major | Exact calling and data contract. Keep old majors working through adapters or side-by-side engines |

For example, if a new SDL call lands at level 5, the SDK marks a game that
uses it as requiring at least 5. Engines at level 4 must refuse that game.
A faster Mali driver can ship independently without changing level 5.
Coordinate service levels across platforms. Advertise a level only after its
mandatory calls work. Optional features such as networking need independent
capability checks, including when a cart uses an older level.

At install, scan and launch, filter engines by format, supported major,
minimum level, CPU ABI, required capabilities and memory. Apply user
preferences among compatible candidates. Report the missing requirement
and offer an engine update when possible. A missing CPU slice requires a
game update. Recheck at launch after offline transfers or rollbacks.

The general kernel resolver and libpinsys check minimum format API before
preferences. Built-in players validate the signed requirements at install
and launch. The following design notes describe longer-term targets.

## Targets

| Proposed ID | Cart target | Status |
| --- | --- | --- |
| 1 | ARMv7-A little-endian, A32, VFPv3-D16, base AAPCS32 | Executable test below |
| 2 | AArch64 little-endian, Armv8-A, AAPCS64 | Reserved |
| 3 | x86-64 baseline, System V calling convention | Dusk Run trial, immutable code only |
| 4 | RV64GC little-endian, LP64D | Reserved |
| 5 | 32-bit big-endian PowerPC, 750 baseline | Reserved, calling convention to validate |

These IDs are local to this draft. Future ABIs can add IDs without moving
existing entries. Engines skip unknown targets in the index and refuse to
execute a mismatched slice. The SDK should emit only tested targets.
Keep platform-specific SIMD, GPU code and specialised texture conversions
in the engine. Where CPU variants become necessary, define explicit
requirements and retain a baseline version. A common API does not guarantee
equal frame rates or support for every shader.

## ARM32 executable contract

Use the base AAPCS32 convention at every cart boundary, including callbacks.
The game uses `-march=armv7-a -marm -mfpu=vfpv3-d16 -mfloat-abi=softfp`.
Hardware floating-point operations are available. Floating-point arguments
cross the boundary using the base calling convention. A hard-float engine
uses `pcs("aapcs")` wrappers for exported calls and matching function pointer
types. Its private code retains its own convention. No NEON or hardware
integer divide is required by this baseline.

The engine calls `int32_t cart_main(const struct cart_api *)` on its own
8-byte-aligned stack. The table stays valid until return. Zero means normal
exit. All other results report a failure to the host. No OS imports, fixed
host addresses, TLS, constructors, exceptions crossing the interface or
persistent pointers. The experimental table in
[`arm32.h`](../runtime/cart/arm32.h) exposes size in bytes, ABI major,
supported level, feature mask, button state, rectangle drawing and present.
Bit 0 of the feature mask is drawing. Bit 3 of button state is Right.
The draw call uses logical coordinates and a packed 0xRRGGBBAA colour.

Append functions at the end of the table. Keep offsets and signatures
stable. Check table size and required feature bits before accessing entries.
The test table is deliberately small. It establishes a calling convention.
The complete SDK still needs service groups for the following operations.

| Group | Contract to implement |
| --- | --- |
| Memory | Engine-owned per-launch arena, explicit allocation size and alignment, free via the same engine, reclaim on exit |
| PGL and SDL | Shared headers and engine-side implementations, negotiated rendering limits, batched submissions and opaque resource handles |
| Input | Logical actions and snapshots with optional analogue axes, mapped by the platform |
| Audio | Negotiated formats, queued buffers with explicit ownership and an optional device capability |
| Storage | Read-only game assets, atomic per-game saves, separate engine settings |
| Network | Explicit availability and permission checks, bounded calls and cancellation on exit |

Use fixed-width integers for public records, native pointers only within
one running target, and size-checked layouts. Store portable saves and
indexes using explicitly encoded fields. Never dump native structs,
pointers, compiler enums or padding to disk. Multi-byte binary metadata is
little-endian even on a big-endian host. Game-specific save schemas need
their own version and migration tests.

### Test slice layout

The ARM32 proof uses a 48-byte header followed by an initialised image and
a list of 32-bit relocation offsets. All header fields are little-endian
unsigned 32-bit values except the four ASCII magic bytes.

| Byte offset | Meaning |
| --- | --- |
| 0 | `PNC1` |
| 4 | Layout 1 |
| 8 | Target 1 |
| 12 | ABI major 1 |
| 16 | Minimum nonzero service level |
| 20 | Required feature mask |
| 24 | Initialised image bytes, a multiple of four |
| 28 | In-memory bytes including zero-initialised storage |
| 32 | Four-byte aligned entry offset from image start |
| 36 | Number of relocation offsets |
| 40, 44 | Reserved, both zero |

The exact file length is `48 + image + 4 * fixups`. Check bounds without
overflow. The image is linked at zero. Each fixup points to an aligned
word in the initialised image containing an in-range offset into memory.
Only relative relocations are supported. Require strictly increasing offsets.
Validate the whole list before touching the destination.

Use a separate, 16-byte-aligned slot within the board's memory budget.
Copy the initialised image, zero the tail, add the load address to each
listed word, synchronise instruction and data caches, apply the platform's
execution permissions and call the entry. Repeat from pristine bytes on
every launch. The proof runs only a trusted fixture in a QEMU test mapping.
Production loaders still need executable section validation, protection
boundaries where available and board-specific cache handling.

## Reproduce the proof

Run from the superproject root with Python 3, Clang, LLD, GNU readelf and
QEMU user mode for ARM. The test builds in a temporary directory.

```powershell
wsl.exe -d Ubuntu --exec python3 -B sdk/tests/cart/check.py
```

The [test runner](../tests/cart/check.py) compiles the cart once and checks
that both host binaries embed identical bytes. It verifies the host ELF
floating-point attributes, then runs both with `qemu-arm -cpu cortex-a7`.

| Simulated host | Address borrowed from the existing loader | Host float ABI |
| --- | --- | --- |
| R40 | `0x42100000` | softfp |
| PS101 | `0x8a000000` | hard |

Each host checks refusals for incompatible or malformed input, then loads
the fixture at service levels 1 and 2. Each launch starts with fresh state,
relocates a real data pointer and checks three frames of scripted input,
fractional rectangle coordinates, colour and presentation counts. This
exercises CPU calls. The callbacks verify arguments without rendering pixels.

## Two-game hardware trial

The [experimental SDK packer](../tools/pcart.py) implements a deliberately
narrow binary bundle for testing ahead of Store integration. It produces
one little-endian `PCRT` file. Its eight 32-bit words are magic, version
1, total size, shared asset size, ARM32 slice size, x86-64 slice size and
two zeros. The shared sheet and two `PNC1` slices follow in that order.
Each region is a multiple of 16 bytes. This layout is experimental.

Both slices use level 2, which appends a read-only asset pointer and a
32-bit byte length to the level 1 table. Bit 1 requires assets. The host
checks both headers before selecting code and supplies the same asset
bytes to both targets. Button bits 2 through 5 mean Left, Right, accept
and exit. The test engine provides a 320 × 240 logical surface.

The PS101 and PC64 trial engines start with empty RAM slots and accept
the approved Dusk Run and Starfall files independently of the engine
image. The SDK and engine build checks record file sizes, SHA-256 digests
and six-frame reference digests. The trial checks the file digest before
copying a cart, after copying and again before launching it.
Both targets use position-independent code and stack-local state with no
dynamic relocations. The packer rejects writable globals and relocation
tables. The x86-64 slice uses the System V convention without the red zone.
The earlier ARM relocation test remains separate. This experiment tests
the native interface on hardware. See the [trial instructions](../../kernel/cart/README.md)
for the transport, trust boundary and controls.

## Before a catalogue rebuild

1. Add opt-in adapters alongside the current R40 Pocket and PS101 loaders.
   Keep the current games bootable. Verify real input, drawing, exit and
   repeated launches on both boards with a single hashed test cart.
2. Exercise version selection, permissions and package validation end to
   end. Check that an older engine refuses a newer cart before entry.
3. Port one small SDK game and compare frame times, memory and package
   size against its existing native build. Test a shared save across boards.
4. Validate a 64-bit host and a big-endian host before freezing the format.
   Expand the build matrix only after each target has passed its tests.
