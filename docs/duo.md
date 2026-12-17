# Duo on Pinstant

Duo is one dashboard action for playing together on a single console.
A package's implementation determines who runs the session and who draws
the individual views. Players should see the same setup in either case.

| Responsibility | System-managed Duo | Game-managed Duo |
|---|---|---|
| Launch | The OS starts a copy for each player | The OS starts one game or engine instance |
| Simulation | Each copy participates in a multiplayer session | The game manages all players, usually in one world |
| Connection | The copies host and join through a supported multiplayer transport | The game controls its internal multiplayer state |
| Input | Each copy sees its assigned controller as its first local player | The game receives all assigned players in OS order |
| Picture | The OS places a copy in each viewport | The game draws all views according to the shared layout |
| Status in 7.2 RC | Two players using the local DU1L link | Planned |

## What works in the 7.2 release candidate

Declare `"duo": true` on a native game or engine implementing the paired
launch. An installed data game inherits Duo from the engine selected for
its format. Changing engines can therefore enable or remove Play Duo.
There is no need to edit a WAD or add a capability to its package.
The engine page reports the capability. Launch from the game's page.

The dashboard offers Co-op and Deathmatch. Devices assigns the controllers.
Player 1 starts on the left and Player 2 on the right. Home opens the
shared mini-dash. Changing Duo layout moves Player 1 to the top and Player 2
to the bottom or returns them to the original positions. The layout can
change without a relaunch. Both simulations keep running, game input is
neutral while the menu has focus, and Quit Duo closes the pair.

The two processes have separate save roots. The second uses a `~p2`
suffix. Both read the same engine preferences. Each sees its own current
display extent from `display_info`. Recheck it when drawing, including
while the menu is open. Each process gets the DU1L extension from
`pin_boot_info()->get_abi` only for a paired launch. See
`include/pinstant/pin_duo_link.h`. The first process accepts, the second
joins. No LAN service is required. Quake 7 uses this link for its multiplayer
protocol. Doom Engine 5 exchanges commands for the existing 35 Hz simulation.

## Shared design for the next implementation

Keep one Play Duo flow. A player chooses participants and a supported game
mode, without having to choose a transport or a rendering strategy.
The OS owns assignments, the active layout, the Home button, focus changes
and session exit. Retain the same player order when the layout changes or
a controller reconnects. Each controller supplies input to one player only.

For a title with suitable existing networking, the goal is to describe
host and join startup in the manifest so the OS can launch copies with
no game changes. Each copy needs an isolated local endpoint and the same
session settings. A title with no multiplayer protocol cannot gain a
shared world from a flag. The 7.2 flag alone does not wire up arbitrary
network games.

For a game-managed session, launch one instance with the same ordered
participants, mode and viewport rectangles. The engine can simulate once
and render multiple cameras and HUDs. It should receive layout changes
through the SDK. A game-managed session must never launch duplicate copies.

Use two equal halves for two players. For three or four players use a fixed
2 × 2 grid. Each view takes half the width and half the height. Players
1 and 2 occupy the top row and players 3 and 4 the bottom row. With three
players reserve the fourth quadrant. No three- or four-player option is
available in this RC. The implementation and performance still need testing.
