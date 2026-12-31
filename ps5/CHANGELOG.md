# CrashWOC-PS5 changes

What goes into the next release's notes. Each fix or change is added here as it is made. Versions count builds, as
CrashWOC-Vita's do: 0.15 was published as v1.0 and 0.16 as v1.1.

## Next release

## 0.20 (test build)

From CrashWOC-Vita 0.45 and 0.46.

- **New:** Restart Level in the pause menu starts the level again from the beginning, with a yes or no first. Crates and
  gems start over; fruit and lives stay as they are. It is not there in the Warp Room, and time trials keep their own.
- **New:** once your best time beats platinum, the time to beat at the top of a time trial is your own record, in green with
  your name. If you miss it, platinum's, gold's and sapphire's follow as before. Relic Time to Beat turns it off too.
- **New:** Options > Gameplay > Auto-Collect Fruit: the wumpa fruit of a broken crate comes straight to you, where most of it
  drops to the ground in the original. Off to start with.
- Bug reports point at the repository's new name, CrashWOC-NuWorld-Ports.

## 0.19 (test build)

What only a PC has is out of sight. The same switch (NW_CONSOLE) covers CrashWOC-Vita and CrashWOC-Switch, so the
three can hide the same things.

- Button pictures are always the PlayStation's; the Button Prompts option is gone.
- The Change Buttons help reads "For the controller."; the debug menu's control panel has no keyboard column.
- The debug menu shows no keyboard shortcuts, and its movement panels have no Copy to clipboard.
- Movement profiles leave out Import, Paste, Open Folder and Copy to Clipboard.
- Help > Report a Bug says where to report bugs and which log to attach, in place of web links.
- A time trial's name is always picked from the letter table, even with no controller connected.

## 0.18 (2026-12-29)

The changes from CrashWOC-Vita that are the game's own, so the two play the same.

- **New:** CONTINUE on the title screen loads the autosave you played last.
- **New:** Options > Gameplay > Movement Options sets every N. Hanced move by itself.
- **New:** Options > Extras > Cheats: invincibility, powers and each level's items.
- **New:** in time trials, a second smaller timer over the clock counts down how long it is still frozen, all the time
  crates' seconds together. Options > Time Trials > Frozen Time Countdown turns it off.
- **New:** time trials show the time to beat at the top of the screen: platinum's, then gold's, then sapphire's as each is
  missed. Options > Time Trials > Relic Time to Beat turns it off.
- **Fixed:** an animated object still inside its start delay takes its first frame (the crash loading Bonzai Bonsai on
  the Vita).
- Turning a page of the save menu no longer holds up the sound.
- The version on the pause menu and in the game's information reads 0.18.

## 0.17 (test build)

NuWorld v0.12.0.

- **New:** NuWorld's pause menu: Options (video, audio, controls with button remapping, gameplay, extras, time trials,
  system), a level select and a progress card. The PS2's pause screen is a switch away.
- NuWorld's faster renderer. NWGL gives every texture its own slot, which the new renderer's shaders needed.
- On the PS5 the options leave out the window, resolution, VSync, graphics card, Discord and update rows and the keyboard
  tab; the pause menu names the PS5 release; the laser gates are off, as on the PS2.

## 0.16 (released as v1.1, 2026-12-12)

NuWorld v0.11.3.

- **Fixed:** crates in The Gauntlet came back after a death and were missing from the count.
- **Fixed:** splash effects not drawn with the longer draw distance.
- **New:** the minigame from a September 2001 prototype on loading screens (off; Extras).
- The debug menu's switches are grouped into Gameplay, Extras and Time Trials.

## 0.15 (released as v1.0, 2026-12-06)

The first release, after the test builds 0.01 to 0.14: NuWorld on the PS5 through NWGL (OpenGL on Vulkan), the disc
imported on the console, the PS2 title screen, PS2 gameplay with a few of NuWorld's changes on, NuWorld's video, the
debug menu on the controller (L3 + R3, ○ to back out), and the home screen art.
