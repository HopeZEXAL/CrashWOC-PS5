# CrashWOC-Switch

*Crash Bandicoot: The Wrath of Cortex* (PS2) as Nintendo Switch homebrew:
[CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld) v0.12.0 with its own OpenGL renderer, on the Switch's
Mesa driver. An early build: expect rough edges. One of the
[CrashWOC: NuWorld Ports](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports); what is new is in the [changelog](CHANGELOG.md).

> **Made with AI.** Nearly all of the Switch code was written by Claude (Anthropic's AI model), directed by
> [HopeZEXAL](https://github.com/HopeZEXAL).

**No game data is included.** You need a disc image of your own copy: PAL v1.03 or v2.01 (SLES-50386), USA v1.00 or v1.01
(SLUS-20238).

## Installing

You need a Switch that runs homebrew (Atmosphère).

1. On your SD card, make the folder `/switch/crashwoc-nuworld/`, put the downloaded `.nro` into it and name it
   `CrashWOC-Switch.nro`, without the version.
2. Make a folder `import` inside it and put your disc image (`.iso`, or `.bin` with its `.cue`) there.
3. Open the homebrew menu by holding R while starting an installed game, and start **Crash Bandicoot: The Wrath of Cortex**.
   Do not open it from the album: programs started there get too little memory.

The first start asks for the disc image, checks it and copies the game (about 450 MB). After that the game starts right away
and the image can be deleted. Saves, settings and the log are in `/switch/crashwoc-nuworld/`.

To update, name the new `.nro` `CrashWOC-Switch.nro` too and copy it over the old one. Your saves, settings and imported disc stay.

### An icon on the HOME menu

A forwarder is a small title that starts the `.nro`. [Sphaira](https://github.com/NaGaa95/sphaira), a homebrew menu, makes one
on the console itself, with the game's icon and name:

1. Put `sphaira.nro` into `/switch/sphaira/` on the SD card and start it like the game above (holding R, not from the album).
2. Find the game in its Homebrew list, open the options and choose to install a forwarder.
3. Start the game from its new icon.

Leave `CrashWOC-Switch.nro` where it is and keep its name: updates then need no new forwarder. Installed homebrew titles can
get a console banned from Nintendo's online services, so use emuMMC if you have it. If the forwarder does not start, your
Atmosphère may lack signature patches; the `.nro` works without them.

## Controls

The pad's buttons by position: B is the PS2's cross, A circle, Y square, X triangle; L and R are L1 and R1, ZL and ZR L2 and
R2, minus is SELECT. Pressing both sticks in opens NuWorld's menu: B chooses, A goes back. The usual settings are in the pause
menu under Options. The HOME button leaves the game.

The picture is 1280x720 in the hands and 1920x1080 in the dock.

## If something goes wrong

The first-time setup takes taps on the touch screen, or the D-pad or left stick with A or B.

Open an [issue](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/issues) with `nuworld.log` from `/switch/crashwoc-nuworld/` and,
after a crash, `crash.log`.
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

`package.sh` writes the release's `CrashWOC-Switch-<version>.nro`. With `NSP=1` it adds `switch/packer`, an unfinished tool that seals the game as an
`.nsp` with your own console's keys.

`switch/tools/symbolize.sh build-switch/CrashWOC-Switch.elf crash.log` names a crash report's addresses.

## Credits

- [CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld) and its
  [decompilation](https://github.com/denzi-gh/crashwoc-decomp-ps2), by denzi-gh and contributors: the game itself, its renderer
  and its menus
- [devkitPro](https://devkitpro.org) and libnx, Mesa, SDL and Dear ImGui

*Crash Bandicoot* belongs to its owners. This project is not affiliated with or endorsed by them, and is under the GPLv3 as
NuWorld is.
