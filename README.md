# Doom 64 for the AGSP console

The project behind the native ARM version of *Doom 64* (N64, 1997) for the AGSP, an RK3036 retro console (two Cortex-A7 cores at 1.2 GHz, Mali-400 graphics, 32-bit ARM Linux). On the console it runs as a program of its own, not in an emulator.

**Status:** plays on the console, and is in the AGSP Game Tool. It has not had the re-write for speed that the newer ports got.

This repository holds the project the port was made from, unchanged. The console's own source code is not here yet: the finished console program is in the
[AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool).

## You need your own ROM

The **US v1.0** (SHA-1 `799a588d73da3fcce8031026a8187da92b91c817`) or **v1.1** (SHA-1 `6fb0ce9c75bbe54b6e1ede337652b0221e5f2aad`) release, `.z64`. It was tested with v1.1. No game data is in this repository.

## What the console version does

* The game from the Dreamcast port, drawn at 360 lines as it comes
* Quality Low and Medium: the bump mapping of the higher ones needs something this console's graphics chip doesn't have
* Made for a gamepad with two sticks; the console's own joystick has no second stick to turn with

## Getting it onto the console

The [AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool) (Windows) makes the finished game folder from your ROM. Copy it to `Games/Native/` on the SD card and start it from the Native Launcher.

## Controls

| Game | Standard / PlayStation pad |
| --- | --- |
| Walk, strafe | left stick |
| Turn | right stick |
| Fire | R2 |
| Run | L2 |
| Use | A / Cross |
| Previous, next weapon | X / Square or L1, Y / Triangle or R1 |
| Automap | Back / Share |

Any button can be moved on the Game Tool's Controls tab, which writes a `buttons.txt` next to the game. Hold **Home** (the PS button) for about a second to leave.

## Settings

`doom64.ini` next to the game: `renderheight` (360).

## Where it comes from

[Doom-64-DC-X](https://github.com/Team-Resurgent/Doom-64-DC-X) by Team Resurgent, made from [doom64-dc](https://github.com/jnmartin84/doom64-dc), jnmartin84's Dreamcast port.

The original README, about the Xbox version, is kept as [README.xbox.md](README.xbox.md), and the Dreamcast one as [README.dreamcast.md](README.dreamcast.md).
