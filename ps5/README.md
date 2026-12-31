<h1 align="center">CrashWOC-PS5</h1>

<p align="center">
  <i>Crash Bandicoot: The Wrath of Cortex</i> (PS2), running natively on a jailbroken PlayStation 5
</p>

<p align="center">
  <a href="#installing">Installing</a> ·
  <a href="#controls">Controls</a> ·
  <a href="#whats-different-from-the-ps2">What's different</a> ·
  <a href="#building-from-source">Building</a> ·
  <a href="#credits">Credits</a>
</p>

---

The Vita and Switch versions are on the [front page](../README.md).

> **Made with AI.** This port was "vibe-coded": nearly all of its PS5 code was written by Claude (Anthropic's AI
> model). [HopeZEXAL](https://github.com/HopeZEXAL) directed it and tested it on a real PS5.

This is a PS5 port of [CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld), the native PC port of
*The Wrath of Cortex* built from its [decompilation](https://github.com/denzi-gh/crashwoc-decomp-ps2). It is not an
emulator: the game's own code, rebuilt from the decompilation, runs as a native PS5 app with its own home screen tile.

The goal is the PS2 game as you remember it. NuWorld's additions are still here, each one a switch in the menu,
but out of the box the game plays like the PS2 original, with a handful of fixes and extras on and a full-screen
16:9 picture.

**No game data is included.** You need a disc image of your own copy of the game, which the app imports on its
first start.

| Region | Release | Version | Serial |
|---|---|---|---|
| PAL | Original | v1.03 | SLES-50386 |
| PAL | Platinum | v2.01 | SLES-50386 |
| USA | Original | v1.00 | SLUS-20238 |
| USA | Greatest Hits | v1.01 | SLUS-20238 |

This is a fan project. It is not made, endorsed or supported by Activision, Sony or Traveller's Tales. Crash
Bandicoot is © Activision.

## What you need

- A jailbroken PS5 that runs homebrew titles, with [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus)
  and FTP access (ftpsrv or similar)
- A disc image (`.iso`, or `.bin` with its `.cue`) of one of the discs above, made from your own copy
- About 450 MB free on the console

## Installing

1. Download the latest zip from this repository's [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases/latest) page and unzip it.
2. Copy the `PPSA52050` folder to `/data/homebrew/` on the PS5 over FTP, so that
   `/data/homebrew/PPSA52050/eboot.bin` exists. ShadowMountPlus adds **Crash Bandicoot: The Wrath of Cortex** to
   the home screen.
3. Put your disc image in `/data/crashwoc-nuworld/import/` (make the folders if they aren't there), or at the top
   of a USB drive plugged into the PS5.
4. Start the game. The first time, it lists the disc images it found: pick yours and press Import. Every file is
   checked against the known discs and copied to `/data/crashwoc-nuworld/disc/`. After that the game starts
   straight away, and you can delete the disc image.

Settings, saves and the log are in `/data/crashwoc-nuworld/`. If something goes wrong, `nuworld.log` there is the
first thing to look at, and the thing to attach to a bug report.

### Updating

Copy the new `PPSA52050` folder over the old one. Everything in `/data/crashwoc-nuworld/` (your saves, settings and
imported disc) stays. If the home screen still shows old art or an old name, uninstall the title and install it
again: your data is not touched.

## Controls

The DualSense works as the PS2 pad. Clicking the touchpad is **SELECT**.

**OPTIONS** pauses the game. The pause menu has **Options** (video, audio, controls with button remapping,
gameplay with every N. Hanced move by itself, extras with cheats, time trials and system), a **level select** and
your progress. The title screen has **CONTINUE**, which loads the autosave you played last.

**L3 + R3** (both sticks pressed in) opens the debug menu at any time, with N. Hanced Movement, saves and help:

| Button | In the menu |
|---|---|
| D-pad | Move |
| ✕ | Choose, open a list, change a value |
| ○ | Back: closes a list or submenu, then the open window, then the menu itself |
| L3 + R3 | Close the menu |
| Hold □ + L1 / R1 | Switch between open windows |

Settings save by themselves a second after you change them.

## What's different from the PS2

**On by default:**

- The logos and intro are skipped: the game starts at the PS2 title screen
- NuWorld's pause menu, with Options, button remapping, a level select and a progress card
- CONTINUE on the title screen: the autosave played last
- Time trials show, above the clock, how long the time crates still freeze it, and the best relic still to be had
  with its time
- Full-screen 16:9 picture, 400 % draw distance, lighter fog, no distance blur or heat haze, enhanced gems and
  relics, frame interpolation (NuWorld's video defaults)
- Fixes for PS2 bugs (a body slam that starts on the ground, missed exit portals while sliding, invisible spots in
  Crashteroids and more)
- Boss health bars
- Aku Aku's cutscene after Warp Room 1's boss, which the PS2 never showed
- Vehicle controls in a corner the first time a save rides each vehicle
- The cut loading-screen minigame, playable with Crunch in the Warp Room
- The WOMBAT save: a new game named WOMBAT starts with everything unlocked, as on GameCube and Xbox
- Subtitles for cutscenes

**Off by default, one switch away:**

- PS2 video: 4:3, 100 % draw distance and fog, blur and haze (Video)
- N. Hanced Movement for Crash, Coco and every vehicle, and camera stability (Gameplay)
- Air indicator (Gameplay); turning relic and 8-letter names on time trial records (Time Trials); holiday
  decorations and the Warp Room teaser gem (Extras)
- The minigame from a September 2001 prototype, played on loading screens (Extras)
- The PS2's pause screen in place of NuWorld's (debug menu: Settings → System → Native menus)
- No disc or sound loading delays (the PS2's are copied by default)
- The full intro with logos (Retail menu)

PC-only features of NuWorld are left out: window and resolution options, Discord, and NuWorld's own updater. The
PS5 build never connects to the internet.

## Building from source

The PS5 build uses Linux (or WSL) and these projects, built for the PS5 first:

- [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan) with its native dependencies (`.deps/native`: the payload
  SDK and RADV, the PS5 Vulkan driver). Set `PS5_VULKAN` to the checkout.
- SDL 3.4 (release-3.4.16) with `ps5/patches/sdl3-ps5-drivers.patch` applied, built with this repository's
  `ps5/cmake/ps5-title.cmake` toolchain and installed to a prefix
- glslang (HLSL off), built with the same toolchain and installed to a prefix
- [volk](https://github.com/zeux/volk) and
  [Vulkan Memory Allocator](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator) source trees

```sh
export PS5_VULKAN=/path/to/PS5_Vulkan
cmake -S . -B build/ps5 -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE=ps5/cmake/ps5-title.cmake \
  -DCMAKE_PREFIX_PATH=/path/to/sdl3-ps5 -DNUWORLD_SYSTEM_SDL3=ON -DNUWORLD_NWGL=ON \
  -DNW_NWGL_GLSLANG_ROOT=/path/to/glslang-ps5 \
  -DNW_NWGL_VULKAN_HEADERS=$PS5_VULKAN/.deps/native/radv-release/include \
  -DNW_NWGL_VOLK=/path/to/volk -DNW_NWGL_VMA=/path/to/VulkanMemoryAllocator/include
cmake --build build/ps5
ps5/title/make_title.sh build/ps5    # the title folder: build/ps5/dist/PPSA52050
```

The release build uses `-O2`: clang 18's optimizer crashes on the decompilation's `terrain.c` at `-O3` for this
target.

### What the port adds to NuWorld

| Path | What it is |
|---|---|
| `ps5/nwgl/` | NWGL: the OpenGL 3.3 subset NuWorld draws with, implemented on Vulkan 1.3 (RADV on the PS5) |
| `ps5/cmake/` | The PS5 toolchain for CMake |
| `ps5/title/` | Linking, signing and packaging the title; its home screen art and `param.json` |
| `ps5/patches/` | SDL 3's PS5 video, audio and DualSense drivers |
| `src/` | PS5 changes inside NuWorld, each marked `__PROSPERO__`: paths, defaults, the disc import screen, menus, the debug menu on a gamepad |

NWGL also builds on Linux (`-DNUWORLD_NWGL=ON` without the toolchain), so the renderer can be tested on a desktop
against NuWorld's normal OpenGL output.

NuWorld's own README, for the PC version, is [README-NuWorld.md](../README-NuWorld.md).

## Credits

- **CrashWOC: NuWorld** and its **decompilation**: denzi-gh and contributors (GPL-3.0)
- **PS5_Vulkan**, **PS5_Mesa** and **PS5_PayloadSDK**: Mihawk-99, on ps5-payload-dev's SDK by John Törnblom
- **SDL 3**: Sam Lantinga and contributors; its PS5 drivers adapted from ps5-payload-dev's SDL 2 port
- **glslang** (Khronos Group), **volk** (Arseny Kapoulkine), **Vulkan Memory Allocator** (AMD),
  **Dear ImGui** (Omar Cornut)
- **ShadowMountPlus** (drakmor), which puts the title on the home screen
- Home screen art: the game's cover art and logo, © Activision

The full list, with every licence, is in `ps5/title/CREDITS.txt` and the `licenses` folder of each release.

## License

GPL-3.0, as NuWorld: see [LICENSE](../LICENSE). The PS5 code written for this port (NWGL, the packaging and the
changes under `src/`) is GPL-3.0 too.
