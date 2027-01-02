# CrashWOC-PS3

*Crash Bandicoot: The Wrath of Cortex* (PS2) as a native PS3 title: one of the [CrashWOC: NuWorld Ports](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports), built on
[CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld), with a renderer of its own for the PS3's graphics chip (RSX). The
campaign has been played to the end on a real PS3; not everything on the way to 106% has, so expect a few rough edges.

> **Made with AI.** Nearly all of the PS3 code was written by Claude (Anthropic's AI model).
> [HopeZEXAL](https://github.com/HopeZEXAL) directed it and tested it on a real PS3.

**No game data is included.** You need a disc image of your own copy (these [discs](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports#getting-started) work).

## Installing

You need a PS3 that installs homebrew packages (custom firmware, or HEN switched on).

1. Copy the `.pkg` from [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases?q=ps3) to a FAT32 USB drive, and
   install it with Package Manager > Install Package Files.
2. Put your disc on the USB drive too, at the top or in a folder named `import`: the image (`.iso`, or `.cue` with its
   `.bin`), or a folder with the disc's files.
3. Start the game with the drive plugged in. The first start copies the game from it, about 450 MB. After that the game no
   longer needs the disc image.

Without a USB drive, send the disc image by FTP to `/dev_hdd0/game/NWCRASH01/USRDIR/import/`.

## Controls

The buttons are the PS2's. SELECT + left on the D-pad shows the frame rate.

The pause menu is NuWorld 0.12's: options in tabs, a level select and the save's progress.

## Updating

Install the new `.pkg` over the old one. Saves, settings and the imported game stay.

Saves and settings are in the game's own folder, `/dev_hdd0/game/NWCRASH01/USRDIR/`. **Deleting the game from the home menu
deletes them too.**

## Not there yet

- Heat haze does not bend what is behind it
- Buttons cannot be changed in the options
- A slight slowdown with many explosions at once, such as the nitro crates at the end of Cortex Vortex

## Problems

Plug in a USB drive before you start the game: the log, `crashwoc-log.txt`, is written to the top of it. Without one it is in
`/dev_hdd0/game/NWCRASH01/USRDIR/`. The logs of the last few starts are kept beside it, as `crashwoc-log-1.txt` and on. Attach it
to an [issue](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/issues).

## Building

[ps3toolchain and PSL1GHT](https://github.com/ps3dev), with GCC 13:

    export PS3DEV=/usr/local/ps3dev
    cmake -S . -B build-ps3 -G Ninja -DCMAKE_TOOLCHAIN_FILE=ps3/cmake/ps3.cmake -DCMAKE_BUILD_TYPE=Release
    cmake --build build-ps3 --target pkg

`vita/src/render.c`, shared with the Vita, turns the game's frames into draws, and `ps3/src/gpu_rsx.c` draws them on the RSX.
The patches in `port/patches/15-byte-order` let the game read its little-endian files on a big-endian processor.

## Credits

CrashWOC: NuWorld and its decompilation are by denzi-gh and contributors; SDL 3 is by Sam Lantinga and contributors; PSL1GHT
and ps3toolchain are by their contributors. The full list is in [title/CREDITS.txt](title/CREDITS.txt) and in the package.
Licence: GPL-3.0.

This is a fan project. It is not made, endorsed or supported by Activision, Sony or Traveller's Tales. Crash Bandicoot is
© Activision.
