# Doom 64 for the AGSP console

A native ARM version of *Doom 64* (N64, 1997) for the AGSP, an RK3036 retro console (two Cortex-A7 cores at 1.2 GHz, Mali-400 graphics, 32-bit ARM Linux). It is the game's own code compiled for the console, with its own drawing and sound. It is not an emulator.

**Status:** finished, tested on the console, and in the AGSP Game Tool.

The console port is on the [`agsp-arm-port`](https://github.com/jjjwelch/Doom-64-DC-X-AGSP/tree/agsp-arm-port) branch. The default branch is the project it was made from.

## You need your own ROM

The **US v1.0** (SHA-1 `799a588d73da3fcce8031026a8187da92b91c817`) or **v1.1** (SHA-1 `6fb0ce9c75bbe54b6e1ede337652b0221e5f2aad`) release, `.z64`. No game data is in this repository.

## What it does

* The whole game with its secret levels, and the Dreamcast port's extra episode, Knee-Deep in the Dead
* 1280x720 in 16:9, with more of the level to see at the sides
* 60 pictures a second, with monsters, doors and lifts moving smoothly in between the game's own 30 steps
* The N64's fog, coloured light and skies; shots and explosions light up what is near them
* Saves, options and the button layout are kept in a save folder
* Quality Low and Medium: the Dreamcast version's bump mapping is left out
* Made for a gamepad with two sticks; the console's own joystick has no second stick to turn with

## Getting it onto the console

The [AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool) (Windows) makes the finished game folder from your ROM. Copy it to `Games/Native/` on the SD card and start it from the Native Launcher.

## Controls

| Game | Standard / PlayStation pad | The console's own joystick |
| --- | --- | --- |
| Walk | left stick or D-pad | stick |
| Strafe | left stick | |
| Turn | right stick or D-pad | stick |
| Fire | R2 | Trigger (right bumper) |
| Walk slowly (or run, by the Autorun option) | L2 | |
| Use, open | A / Cross | A |
| Previous, next weapon | X / Square or L1, Y / Triangle or R1 | Menu (left bumper), B |
| Automap | Back / Share | Select |

Player 1 is the first pad that is plugged in or paired; the console's own joystick comes after those. Any button can be moved on the
[AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool)'s Controls tab, which writes a `buttons.txt` next to the game. Hold **Home** (the PS button) for about a second to leave.

## Settings

`doom64.ini` next to the game: `renderheight` (720), `renderwidth`, `audiolatency`, `renderthread`. They are explained in the [README that comes with the game](https://github.com/jjjwelch/Doom-64-DC-X-AGSP/blob/agsp-arm-port/tools/arm/package/README.txt).

## How it is put together

Nothing of the N64's or the Dreamcast's chips is imitated. The game is in [`src`](https://github.com/jjjwelch/Doom-64-DC-X-AGSP/tree/agsp-arm-port/src), shared with the Dreamcast and Xbox versions; what is the console's own there is under `TARGET_ARM`. The rest is in [`Platform/arm`](https://github.com/jjjwelch/Doom-64-DC-X-AGSP/tree/agsp-arm-port/Platform/arm):

* `r_world_arm.c`, `r_sky_arm.c` and `hud_arm.c` turn what the level's BSP walk finds into triangles, `doom_draw.c` puts them in one compact description of the picture
* `gpu_draw_arm.c` draws it with OpenGL ES 2 on the second processor core, near things first, with small shaders built at the start
* `snd_mix_arm.c` mixes the effects and the music (Ogg Opus)
* `arm_*.c` is what the console ports share: pads, sound output, saves, settings, logs and the way back to RetroArch

[`tools/arm/test`](https://github.com/jjjwelch/Doom-64-DC-X-AGSP/tree/agsp-arm-port/tools/arm/test) runs the game on a PC under qemu, with made-up pads and pictures saved to files.

## Building

```
tools/arm/get_opus.sh                       # once: the Opus decoder's source
python3 tools/arm/build.py --sdl PATH       # build/arm/doom64.arm
python3 tools/arm/pack.py DATA OUT.zip      # the folder for the console, from data converted from your ROM
```

The compiler is `pip install ziglang`; the static SDL2 all these ports use is built by [`build_sdl.sh`](https://github.com/jjjwelch/Diddy-Kong-Racing-X-AGSP/blob/agsp-arm-port/tools/arm/build_sdl.sh). The converted data (the Game Tool makes it, or wadtool from [doom64-dc](https://github.com/jnmartin84/doom64-dc)) comes from your ROM: it is git-ignored, and not to be shared. `tools/arm/audit_clean.py ROM` checks that nothing of it is in the repository.

## Where it comes from

[Doom-64-DC-X](https://github.com/Team-Resurgent/Doom-64-DC-X) by Team Resurgent, made from [doom64-dc](https://github.com/jnmartin84/doom64-dc), jnmartin84's Dreamcast port.

The original README, about the Xbox version, is kept as [README.xbox.md](README.xbox.md), and the Dreamcast one as [README.dreamcast.md](README.dreamcast.md).
