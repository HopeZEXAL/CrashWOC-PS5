<h1 align="center">CrashWOC: NuWorld Ports</h1>

<p align="center">
  <i>Crash Bandicoot: The Wrath of Cortex</i> (PS2), running natively on PS5, PS3, PS Vita/TV and Nintendo Switch
</p>

<p align="center">
  <a href="#download">Download</a> ·
  <a href="#getting-started">Getting started</a> ·
  <a href="#whats-in-it">What's in it</a> ·
  <a href="#problems">Problems</a> ·
  <a href="#credits">Credits</a>
</p>

---

These are console ports of [CrashWOC: NuWorld](https://github.com/denzi-gh/crashwoc-nuworld), the native PC port of
*The Wrath of Cortex* built from its [decompilation](https://github.com/denzi-gh/crashwoc-decomp-ps2). They are not
emulators: the game's own code, rebuilt from the decompilation, runs directly on each console.

**No game data is included.** You need a disc image of your own copy of the game.

## Download

| | Runs on | Download | Setup and controls |
|---|---|---|---|
| **CrashWOC-PS5** | Jailbroken PS5 with ShadowMountPlus | [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases/latest) | [PS5 guide](ps5/README.md) |
| **CrashWOC-PS3** | PS3 with custom firmware or HEN | [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases?q=ps3) | [PS3 guide](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/blob/ps3/ps3/README.md) |
| **CrashWOC-Vita** | PS Vita/TV with HENkaku or Ensō | [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases?q=vita) | [Vita guide](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/blob/vita/vita/README.md) |
| **CrashWOC-Switch** | Nintendo Switch with Atmosphère | [Releases](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/releases?q=switch) | [Switch guide](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/blob/switch/switch/README.md) |

The Switch and PS3 versions are early builds, so expect rough edges.

For Windows, Linux, macOS and Android, use [NuWorld](https://github.com/denzi-gh/crashwoc-nuworld) itself.

## Getting started

It works the same way on every console:

1. Install the download for your console.
2. Put your disc image (`.iso`, or `.bin` with its `.cue`) in the game's `import` folder, or on a USB drive for the PS3. Your
   console's guide says where.
3. Start the game. The first start checks the disc image and copies the game from it, about 450 MB. After that you can delete
   the disc image.

To update, install the new version over the old one. Your saves, settings and imported game stay.

These discs work:

| Region | Release | Version | Serial |
|---|---|---|---|
| PAL | Original | v1.03 | SLES-50386 |
| PAL | Platinum | v2.01 | SLES-50386 |
| USA | Original | v1.00 | SLUS-20238 |
| USA | Greatest Hits | v1.01 | SLUS-20238 |

## What's in it

The goal is the PS2 game as you remember it. Fixes for some of its bugs and a few extras, such as boss health bars, are on
from the start. NuWorld's other additions, such as N. Hanced Movement, are switches in the options.

The four versions share most of their code but don't always get new features at the same time. Each one's guide and release
notes say what it has.

## Problems

Open an [issue](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/issues) and say which console you play on. Attach the game's log: `nuworld.log` from its `crashwoc-nuworld` folder, or `crashwoc-log.txt` from the USB drive on a PS3.

## Source code

Each version has its own branch, and its guide says how to build it:

| Version | Branch | Its own code |
|---|---|---|
| PS5 | [`crashwoc-ps5`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/crashwoc-ps5) | [`ps5/`](ps5) |
| PS3 | [`ps3`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/ps3) | [`ps3/`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/ps3/ps3) |
| Vita | [`vita`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/vita) | [`vita/`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/vita/vita) |
| Switch | [`switch`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/switch) | [`switch/`](https://github.com/HopeZEXAL/CrashWOC-NuWorld-Ports/tree/switch/switch) |

NuWorld's own README, for the PC version, is [README-NuWorld.md](README-NuWorld.md).

## Credits

- **CrashWOC: NuWorld** and its **decompilation**: denzi-gh and contributors
- **The ports**: nearly all of the console code was written by Claude (Anthropic's AI model), directed by
  [HopeZEXAL](https://github.com/HopeZEXAL)

Each version's guide credits the tools and libraries it is built on.

This is a fan project. It is not made, endorsed or supported by Activision, Sony, Nintendo or Traveller's Tales. Crash
Bandicoot is © Activision.

## License

GPL-3.0, as NuWorld: see [LICENSE](LICENSE).
