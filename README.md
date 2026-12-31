# OpenTTD Speed Mod

Changes the speed of a multiplayer OpenTTD game while it is running.

![Game speed panel](screenshot.png)

Only the host needs it. Other players use the normal game.

Works with the official OpenTTD 15.3 for Windows, both 32-bit and 64-bit.
Needs 64-bit Windows 10 or 11.

## Use

1. Start OpenTTD and host a multiplayer game.
2. Run `OpenTTDSpeedMod.exe`.
3. Pick 1x, 2x, 5x, 10x, 25x or 50x, or drag the slider.

The maximum, 50x, is twice the default fast forward limit of OpenTTD. The panel
shows the speed that the game really reaches.

Closing the window sets the speed back to 1x. Run OpenTTD in a window
if the panel is hidden behind a full screen game.

## Good to know

- The mod finds the game by its process name, `openttd.exe`. If several copies
  are running, it picks the one that hosts a server.
- To host several servers at once, start one mod per server with
  `OpenTTDSpeedMod.exe --pid <process id>`.
- If the mod is killed instead of closed, the game keeps its last speed.
  Start the mod again and choose 1x.
- If the game runs as administrator, the mod must too.
- Slow computers or connections may not keep up. Start with 2x to 5x.
- The server drops players who fall too many ticks behind, and at high speed
  those ticks pass quickly. Raise the limit in the host's console:
  `setting network.max_lag_time 5000`
- A dedicated server on Windows stops at about 17x, because it waits for
  keyboard input every tick. A server started from the game menu does not.
- Other OpenTTD versions are detected and left untouched.

## Build

    g++ -std=c++20 -O2 -municode -mwindows -static -s source/speedmod.cpp -o OpenTTDSpeedMod.exe -lpsapi -lgdi32

Author: Maciej Borkowski
