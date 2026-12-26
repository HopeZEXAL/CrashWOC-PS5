# CrashWOC-Switch

*Crash Bandicoot: The Wrath of Cortex* (PS2) as Nintendo Switch homebrew:
[CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld) v0.12.0 with its own OpenGL renderer, on the Switch's
Mesa driver. An early build: expect rough edges.

> **Made with AI.** Nearly all of the Switch code was written by Claude (Anthropic's AI model), directed by
> [HopeZEXAL](https://github.com/HopeZEXAL).

**No game data is included.** You need a disc image of your own copy: PAL v1.03 or v2.01 (SLES-50386), USA v1.00 or v1.01
(SLUS-20238).

## Installing

You need a Switch that runs homebrew (Atmosphère). Copy the zip's `SD card` folder's contents to the top of the SD card, and
your disc image (`.iso`, or `.bin` with its `.cue`) into `/switch/crashwoc-nuworld/import/`.

**As a title on the HOME menu.** The `.nsp` has to be sealed with keys from your own Switch, which cannot be shared, so you
make it on a PC:

1. Dump your console's keys with Lockpick_RCM and put `prod.keys` into the zip's `NSP` folder, next to `Make NSP.exe`.
2. Run `Make NSP.exe`. It writes `CrashWOC-Switch.nsp` beside itself. The keys stay on your PC.
3. Install that file with a homebrew title installer. As with any homebrew title, Atmosphère needs signature patches to accept it.

**From the homebrew menu**, without keys or installing: start `CrashWOC-Switch.nro`. Open the menu by holding R while starting
an installed game; the album's homebrew menu leaves programs little memory.

The first start asks for the disc image, checks it and copies the game (about 450 MB); after that the game starts right away.
The image can be deleted then. Both versions share their saves, settings and log in `/switch/crashwoc-nuworld/`.

## Controls

The pad's buttons by position: B is the PS2's cross, A circle, Y square, X triangle; L and R are L1 and R1, ZL and ZR L2 and
R2, minus is SELECT. Pressing both sticks in opens NuWorld's menu: B chooses, A goes back. The usual settings are in the pause
menu under Options.

The picture is 1280x720 in the hands and 1920x1080 in the dock.

## If something goes wrong

The first-time setup takes taps on the touch screen, or the D-pad or left stick with A or B.

Send `nuworld.log` from `/switch/crashwoc-nuworld/` and, after a crash, `crash.log`.
While a game runs the log gets a line of timings every ten seconds: frames a second, and where each frame's time went.
"Internal scale: auto" follows the GPU: up to 1.5x in the hands and 2x in the dock, down to 1x in heavy scenes.
Settings are in `switch.toml` there; deleting it brings the defaults back.

## Building

devkitA64, libnx, switch-tools, switch-mesa and clang, then:

    export DEVKITPRO=/opt/devkitpro
    cmake -S . -B build-switch -G Ninja -DCMAKE_TOOLCHAIN_FILE=switch/cmake/switch.cmake -DCMAKE_BUILD_TYPE=Release \
      -DNUWORLD_TESTS=OFF
    ninja -C build-switch
    switch/tools/package.sh build-switch dist

`switch/packer/pack.c` is the packer; `package.sh` builds it for Windows with MinGW.

`switch/tools/symbolize.sh build-switch/CrashWOC-Switch.elf crash.log` names a crash report's addresses.
