# Hardware profiles

For the experimental shared game binary and the two emulated handheld
hosts, see [Native cartridge ABI v1](native-cartridge-abi.md). The profiles
below still use their existing production formats.

## PS101 handheld

Use the shared reference CLI in a checkout with the sibling kernel and dashboard.
From the superproject root, build GLQuake once in the Linux toolchain with
`python3 sdk/ports/quake/package_engine.py`. Then run
`python sdk/tools/pin.py package kernel/ps101 --profile ps101`.
The firmware step selects ARMv7 from the shared archive. It does not
compile Quake. See the [provider guide](../ports/quake/README.md).
Use `run` with `--to` or `--card` to export to a blank destination.
Existing files are preserved. The build and install workflow is offline.
The [Wi-Fi setup guide](../../kernel/ps101/handheld/WIFI.md) covers
USB pairing and the subset of pinctl available over the LAN.
The [board guide](../../kernel/ps101/README.md) explains how to obtain
the separate game data and run a RAM-only session. Other SDK games and
the R40 module ABI are not supported by this first PS101 runtime.

## Default and Pocket profiles

Use the Python reference CLI for hardware profiles. The precompiled Windows and Linux tools predate profiles. Install the normal SDK toolchain, Python and zstandard. Run these commands from the SDK root.

```sh
python3 tools/pin.py profiles
python3 tools/pin.py package games/snake
python3 tools/pin.py run games/snake --profile r40 --card /Volumes/HOME
python3 tools/pin.py publish games/snake --store local --channel dev
```

Configure the store named local before publishing. A profile-aware store advertises profile_upload 1 at GET /api/v1/profiles. Use a fresh version number. A paired release shares its version, channel and review. The two archives have different checksums. The Pi 400 remains the default for existing consoles.

For an example, see games/snake/pin.json. Each key in the top-level profiles object names a supported target. An empty object inherits the build settings. Lists in an override replace the shared lists. Projects without a declaration retain the original Pi 400 output paths. Single-cartridge games also select R40 automatically for the formats listed below. Build, package and publish select all declared profiles by default. Repeat --profile to select a subset. Run takes a single target. Output folders are build/PROFILE and dist/PROFILE.

The pi400 target uses the AArch64 ELF loader. The r40 target supports standalone C games with Pocket v1 imports listed in runtime/r40/exports.inc. Compile only the game logic and use the provided graphics, input and save interfaces. The firmware runs bare metal with a shared address space. Only launch trusted software. Persistent saves, networking, GPU shaders and audio are unavailable. Apps and external engine binaries still need platform work.

Existing single-cartridge packages can share one release. Pocket supports NES, Game Boy, Game Boy Color, Atari 2600, Mega Drive and SNES. The R40 reads raw files from roms/nes, roms/gb, roms/gbc, roms/a26, roms/md and roms/sfc. Mega Drive and SNES require the matching megadrive.arm and snes.arm modules under HOME/pinstant. With a trusted Store update plan, download full.url and run the following command with full.sha256. The exporter refuses to overwrite an existing file.

```sh
python3 tools/pocket_export.py package.tar.zst /Volumes/HOME --sha256 "$SHA256"
```

Use X-Pinstant-Profile with value r40 when requesting the catalogue and update plan. The R40 dashboard itself is offline. Mount an existing HOME directory before using --card. Both the exporter and --card refuse to overwrite installed Pocket games. Move the previous file aside before upgrading. Eject the card and reboot after copying files.

## Find and export compatible games

GET /api/v1/profiles returns the selected ID, default ID, names, formats, delivery mode and counts by package type. The browser remembers its selection separately. A console sets PIN_STORE_PROFILE to its registered string ID when compiling libpinsys. Pi 400 is the default. Changing the target never grants permission to run a different architecture.

On the PC preview select pc64 for NES, GB, GBC or Atari 2600 cartridges. Select r40 for Pocket. Pick a title in the Store with that hardware selected and use its game ID. From the SDK root, replace the last argument with the mounted volume.

~~~sh
python3 tools/pocket_export.py --game org.pinstant.gameboy.2048gb --profile pc64 /media/PINSTANT
python3 tools/pocket_export.py --game org.pinstant.gameboy.2048gb --profile r40 /media/HOME
~~~

The tool checks the selected profile, title ID, version, package length and checksum before extracting a supported cartridge. It also checks the individual file checksum and refuses to overwrite a game. It supports another trusted HTTPS Store with --server. An offline archive can be checked against a specific target with --profile and --sha256.

## Registering hardware

PS101 is a pending ARM32 profile. The SDK lists it but rejects builds while its runtime remains unconfirmed. A shared CPU architecture alone cannot establish executable compatibility. Add tested formats in profiles/ps101.json and set the backend and delivery method when the runtime is ready. Keep native publishing disabled until both build and validation work.

To update a standalone Store checkout, regenerate its registry with python3 tools/pin.py profiles --store-json > ../store/app/hardware.json from the SDK root. Compare the generated JSON with GET /api/v1/profiles after deployment.

## PC x64 UEFI preview

The paired LAN kit can receive a replacement runtime from the Python pinctl client. Use python3 tools/pinctl/pinctl.py pc status, then pc deploy with the new PC USB ZIP or BASE.EFI. The running build must be at its dashboard. A --trial deployment stays in memory until pc confirm or pc revert. Only the PC runtime uses the LAN updater. See the superproject kernel/uefi/README.md for pairing and recovery.

The pc64 profile browses and exports NES, Game Boy, Game Boy Color and Atari
2600 cartridges. Select it explicitly. The default output and publication
matrix stay unchanged for existing projects. If the project already
declares profiles, add an empty pc64 entry and select the desired Store
profiles explicitly for publication. The SDK rejects PC publishing and
unsupported native binaries before contacting the Store.

From the superproject root, after extracting the PC USB kit onto a spare
FAT32 volume, run the following with the actual mount location.

~~~sh
python3 sdk/tools/pin.py run projects/nes-engine/games/robotfindskitten --profile pc64 --card /media/PINSTANT
~~~

A successful export adds the raw game under roms/nes. The firmware reads
the USB volume on boot. No executable is built from cartridge data.
Snake is compiled into the firmware when building kernel/uefi/build.sh.
