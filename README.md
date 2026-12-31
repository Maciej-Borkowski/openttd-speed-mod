# OpenTTD Speed Mod

Changes the speed of a multiplayer OpenTTD game while it is running.

![Game speed panel](screenshot.png)

Only the host needs it. Other players use the normal game.

Works with the official OpenTTD 15.3 for Windows, both 32-bit and 64-bit.
Needs 64-bit Windows 10 or 11.

## Use

1. Start OpenTTD and host a multiplayer game.
2. Run `OpenTTDSpeedMod.exe`.
3. Pick 1x, 2x, 4x or 8x, or drag the slider (1x to 10x).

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
- Slow computers or connections may not keep up. Start with 2x to 4x.
- Other OpenTTD versions are detected and left untouched.

## Build

    g++ -std=c++20 -O2 -municode -mwindows -static -s source/speedmod.cpp -o OpenTTDSpeedMod.exe -lpsapi -lgdi32

Author: Maciej Borkowski
