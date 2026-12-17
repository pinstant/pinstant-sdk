# UZDoom for Pinstant

A single-player `doom-wad` engine for Pi 400, based on
[UZDoom e802644](https://github.com/UZDoom/UZDoom/tree/e80264406d2f6d6f4995a387dd2e39aabaa350d2).
Install a compatible IWAD cart separately. On 7.3.0 select **Details > Runs on > UZDoom**.
Choose **Use system default** to clear your selection. Choose Crispy Doom for Duo.

## Play

Start or Escape opens the menu. Use the D-pad or left stick, A to select and
B to go back. In a confirmation dialog use Left or Right to change the answer.
Use WASD or the left stick to move, arrows or the right stick to turn, Shift
or LT to run, A or X to use, RT or Y for the primary action, LB and RB or Q
and R to cycle equipment and Back or Tab for the map. The first port translates
stick movement into digital controls. Assigned pads share one player.

The cart's save folder contains the separate `uzdoom/` directory. F5 or
the left stick click overwrites the dedicated `pinstant.zds` quicksave.
F8 reloads it in play. F2 opens Save and F3 or the right stick click opens
Load. Save files from other Doom ports stay separate. Save before leaving.
The game menu's Quit command performs a normal shutdown.

## Scope

The port draws through the SDK's static Mesa GLES driver at 960×540. It
uses one render thread. Hardware tests covered the opening areas of
Freedoom Phase 1 and Doom shareware. Extensive maps and add-ons have not
been tested. The target is a single classic IWAD. No external mods, Duo,
network, desktop windows, native mouse handling, video codecs, arbitrary
compressed audio, persistent OS suspension or desktop MIDI synthesizers.
Some upstream settings reflect features unavailable in this build.

The adapter reads the IWAD from the game and the PK3s from the engine,
with independent read cursors. The OS mixer plays DMX effects. UZDoom's
music lookup passes MUS or MIDI and GENMIDI to the shared Pinstant OPL3
implementation in `ports/doom`. The SDK supplies the C and C++ runtime,
graphics, sound, input, filesystem sandbox and engine context. The link
script keeps exception unwind tables and the SDK note. The assembly shim
in `stubgen` supplies unsupported desktop hooks and returns failure for
socket calls. The manifest requests no network permissions. No game WAD
is bundled. See [NOTICE](store/NOTICE) and the individual licence files.

## Build

Use a fresh Linux build directory (Ubuntu 22.04 on x86-64 was tested).
Install native GCC and G++, AArch64 GCC and G++ 11 with the cross C++ runtime,
LLD 14, Git, pkg-config, Ninja, CMake 3.31, Python 3, Cairo and the usual
native CMake build dependencies. Python needs zstandard, cairosvg and
Pillow. The SDK must be built first, including the GLES sample which
unpacks the driver. See [GLES](../../docs/gles.md) and the
[driver recipe](../../prebuilt/pgl-gles/README.md).

```sh
# From the SDK root
sdk=$PWD
python3 tools/pin.py sdk
python3 tools/pin.py build samples/gles
work=$(mktemp -d)
cp -R ports/uzdoom/. "$work/"
cd "$work"
JOBS=16 bash build.sh "$sdk" "$work/out"
```

The script fetches pinned UZDoom and SDL commits only if `src/` and
`SDL/` are missing. To use the corresponding source archives offline,
extract the UZDoom archive into `$work/src/` and SDL headers into
`$work/SDL/` with `tar --strip-components=1` before the build.
Keep the upstream directory structure within each root. The generated
version stamp can differ without Git metadata. The build generates only
the engine and game-support archives and excludes non-free resource packs.
Run from a new directory when changing the sources or toolchain.

For a local check, install the package and pick UZDoom for a trusted
Doom cart. Check the title music, the menu, a moving level, saving,
relaunching, loading from the menu and exiting. Verify the original
engine preference and any other save files when restoring the console.
