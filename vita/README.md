# CrashWOC-Vita

*Crash Bandicoot: The Wrath of Cortex* (PS2) as a native PS Vita title: [CrashWOC-PS5](../README.md) and
[CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld), with a renderer of its own for the Vita's GPU. An early
build: the whole game has not been played through yet, so expect rough edges.

> **Made with AI.** Nearly all of the Vita code was written by Claude (Anthropic's AI model).
> [HopeZEXAL](https://github.com/HopeZEXAL) directed it and tested it on a real Vita.

**No game data is included.** You need a disc image of your own copy (the discs in the [main README](../README.md)).

## Installing

You need a Vita that runs homebrew (HENkaku or Ensō, with unsafe homebrew enabled) and `libshacccg.suprx` in `ur0:data/`
(the ShaRKF00D app installs it).

1. Install `CrashWOC-Vita.vpk` from [Releases](../../../releases) with VitaShell.
2. Put the disc image (`.iso`, or `.bin` with its `.cue`) in `ux0:data/crashwoc-nuworld/import/`.
3. Start it. The first start imports the disc (about 450 MB) and prepares the graphics; both happen once. It then
   asks whether to delete the disc image, which the game no longer needs.

Saves, settings and the log (`nuworld.log`) are in `ux0:data/crashwoc-nuworld/`.

## Controls

The buttons are the PS2's. L and R are L1 and R1; the left and right halves of the rear touch pad are L2 and R2, the lower
corners of the touch screen L3 and R3.

A DualShock 3 or 4 works on a PS TV, and on a Vita with a plugin such as MiniVitaTV: all its buttons are its own, and it
vibrates. While one is connected the touch pads do nothing.

SELECT + left on the D-pad shows the frame rate; SELECT + right changes the picture's
size (720x408 at first, 640x368, 960x544), which the display stretches over the screen: smaller is faster.

The pause menu is NuWorld 0.12's: options in seven tabs, a level select and the save's progress.

## Updating

Install the new `.vpk` over the old one. Saves, settings and the imported game stay.

## Not there yet

- Water and glass are tinted but do not bend what is behind them; heat haze, the soft focus and the submarine's lamp beam
- Changing the buttons in the options menu, and NuWorld's L3 + R3 menu

## Building

[VitaSDK](https://vitasdk.org) and clang:

    export VITASDK=/usr/local/vitasdk PATH=$VITASDK/bin:$PATH
    cmake -S . -B build-vita -G Ninja -DCMAKE_TOOLCHAIN_FILE=vita/cmake/vita.cmake -DCMAKE_BUILD_TYPE=Release
    ninja -C build-vita

`vita/src/render.c` turns the game's frames into draws, `gpu_gxm.c` draws them with sceGxm, and `vita/tools/gpu_gl.c` draws
the same ones with OpenGL on a PC (`-DNUWORLD_BENCH=ON`, `BENCH_SHOT=<prefix>`), to look at the picture without a Vita.

## Problems

Attach `ux0:data/crashwoc-nuworld/nuworld.log` to a report, and after a crash the newest `psp2core` file in `ux0:data/`.

## Credits

CrashWOC: NuWorld and its decompilation are by denzi-gh and contributors; SDL 3 is by Sam Lantinga and contributors; VitaSDK
is by its contributors. The full list is in [title/CREDITS.txt](title/CREDITS.txt) and in the app. Licence: GPL-3.0.

This is a fan project. It is not made, endorsed or supported by Activision, Sony or Traveller's Tales. Crash Bandicoot is
© Activision.
