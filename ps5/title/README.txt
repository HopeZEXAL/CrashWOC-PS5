CrashWOC-PS5
============

A PlayStation 5 homebrew port of CrashWOC: NuWorld, the native PC port of
Crash Bandicoot: The Wrath of Cortex (PS2) built from its decompilation.
It plays your own copy of the game: no game data is included.

This is a fan project. It is not made, endorsed or supported by Activision,
Sony or Traveller's Tales. Crash Bandicoot is (c) Activision.

Made with AI: this port was "vibe-coded". Nearly all of its PS5 code was
written by Claude (Anthropic's AI model); HopeZEXAL directed it and tested it
on a real PS5.

What you need
-------------
- A jailbroken PS5 that runs homebrew titles, with ShadowMountPlus.
- A disc image (.iso, or .bin with its .cue) of your own copy of the game:
  PAL v1.03 or v2.01 Platinum (SLES-50386), or USA v1.00 or v1.01 Greatest
  Hits (SLUS-20238).
- About 450 MB free on the console.

Installing
----------
1. Copy the PPSA52050 folder to /data/homebrew/ on the PS5 (FTP), so that
   /data/homebrew/PPSA52050/eboot.bin exists. ShadowMountPlus adds it to
   the home screen.
2. Copy your disc image to /data/crashwoc-nuworld/import/ (make the folders
   if they are not there yet), or put it at the top of a USB drive.
3. Start Crash Bandicoot: The Wrath of Cortex. The first time, it lists the disc images it
   found: pick yours and press Import. It checks every file against the
   known discs and copies them to /data/crashwoc-nuworld/disc/. After that
   the game starts right away, and the disc image can be deleted.

Your settings, saves and the log (nuworld.log, the first thing to look at
when something goes wrong) are in /data/crashwoc-nuworld/.

Controls
--------
The DualSense works as the PS2 pad. The touchpad click is SELECT.
OPTIONS pauses the game: the pause menu has Options (video, audio,
controls and button remapping, gameplay, extras), a level select and your
progress.
L3 + R3 (both sticks pressed in) opens the debug menu, with N. Hanced
Movement, saves and help. D-pad moves, X chooses, O goes back, L3 + R3
closes it. Settings save by themselves.

Defaults
--------
The game plays like the PS2 original, starting at the PS2 title screen, with
NuWorld's full-screen 16:9 video and these extras on: PS2 bug fixes, boss
health, Aku Aku's first-boss cutscene, vehicle controls, the loading
minigame in the Warp Room, the WOMBAT save and subtitles. Every other
NuWorld change (N. Hanced Movement, the PS2's 4:3 look and more) is a switch
in the menu.

Updating
--------
Copy the new PPSA52050 folder over the old one. Your data in
/data/crashwoc-nuworld/ stays. If the home screen keeps old art or an old
name, uninstall the title and install it again: your data is not touched.

Source
------
CrashWOC: NuWorld:      https://github.com/denzi-gh/crashwoc-nuworld
Its decompilation:      https://github.com/denzi-gh/crashwoc-decomp-ps2
The PS5 port's changes are in the same repository layout, under ps5/.
Licence: GPL-3.0. Every project this builds on, and its licence: CREDITS.txt
and the licenses folder.
