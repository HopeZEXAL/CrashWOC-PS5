# CrashWOC-Vita changes

What goes into the next release's notes. Each fix or change is added here as it is made.

## 0.46 (2026-12-30)

### 0.46

- **New:** Restart Level in the pause menu starts the level again from the beginning, with a yes or no first. Crates and
  gems start over; fruit and lives stay as they are. It is not there in the Warp Room, and time trials keep their own.
- **New:** once your best time beats platinum, the time to beat at the top of a time trial is your own record, in green with
  your name. If you miss it, platinum's, gold's and sapphire's follow as before. Relic Time to Beat turns it off too.

### 0.45

- **New:** Options > Gameplay > Auto-Collect Fruit: the wumpa fruit of a broken crate comes straight to you, where most of it
  drops to the ground in the original. Off to start with.

## 0.44 (2026-12-29)

In place of 0.43, which was up for less than an hour; it has all of 0.43's changes.

- **New:** time trials show the time to beat at the top of the screen: platinum's, then gold's, then sapphire's as each is
  missed. It blinks for the last 3 seconds of a relic. Options > Time Trials > Relic Time to Beat turns it off.

## 0.43 (2026-12-29)

The test builds 0.32 to 0.43. The campaign has been played to the end.

### 0.43

- **New:** in time trials, a second smaller timer over the clock counts down how long it is still frozen, all the time
  crates' seconds together. Options > Time Trials > Frozen Time Countdown turns it off.

### 0.42

- **Fixed:** the bug's light in Knight Time had steps and blocks, most of all on the stairs. It fades smoothly now, and what
  is out of its reach is black. The same goes for Crate Balls of Fire and Droid Void's dark path.
- The submarine's lamp and the space station's lights fade in finer steps.

### 0.41

Every level against the PC version, spot by spot.

- **Fixed:** the lights that move with the game were missing. Knight Time is dark away from the bug, the submarine's lamp
  lights the sea floor, and the coloured lights go over the walls of the space station.
- **Fixed:** walls, bridges and pillars close by that could be missing in some levels.
- **Fixed:** the Atlasphere's glass and rings, which were black in some levels and washed out in others.
- **Fixed:** outline crates were nearly black instead of see-through, and black in Fahrenheit Frenzy's X-rays.
- **Fixed:** signs and panels that stayed out of the X-rays' colours.
- **Fixed:** the lights on Force of Nature's trees had lost their colours.
- **Fixed:** a dark band over the water in Tsunami's haze, mist that showed through the water in Jungle Rumble, and the glints
  on H2 Oh No's glass.
- **Fixed:** the pattern in the electric balls of the weather boss.

### 0.40

- **Fixed:** walls and whole rooms missing in the mech parts of Droid Void.
- **Changed:** crystals and gems are stones of their own colour, partly see-through. They were nearly invisible.
- **Faster:** the water, most of all in Tsunami: the graphics chip moves it now.
- The log says how long a frame waits for the graphics chip.

### 0.39

- **Fixed:** the game slowed down for a moment where a new voice line or music began, as in the Warp Room's scenes: it
  waited for the memory card. The sound now waits by itself.

### 0.38

- **Changed:** Choose Cheats is under Options > Extras now.

### 0.37

- **Fixed:** the black box around the paper screens in Bonzai Bonsai, which also showed through walls. It was the place of
  Coco's shadow: she now casts it, on the paper too.
- **Fixed:** black squares in place of characters' shadows, after enough different ones had been drawn in a level.

### 0.36

- **Fixed:** the X-rays in Fahrenheit Frenzy covered the screen in solid green. The room and Crash's skeleton show through
  the green again, and the rest of the level has its warm brown back.

### 0.35

- **New:** Options > Gameplay > Choose Cheats: invincibility, the powers, and every level's crystal, gems and relic.

### 0.34

- **New:** Options > Gameplay > Movement Options sets every N. Hanced move by itself, for Crash, Coco and each vehicle.
  Before, it was all or nothing with Profile.

### 0.33

- **Changed:** the picture is always the Vita's own 960x544. The smaller sizes, their option and SELECT + right are gone.

### 0.32

- **Faster:** gems, glass and water, which the processor makes each frame. The second Warp Room has the most of them and ran
  at about 50 frames a second.

## 0.31 (2026-12-28)

In place of 0.28, which crashed in Bonzai Bonsai.

- **Fixed:** a crash at the end of loading Bonzai Bonsai. An object there waits before it starts to move, and the game posed
  it at a time that was never set.
- **Changed:** the text screen before the game only shows when there is something to do or to say: an import, new shaders, the
  question about the disc image, or an error.
- **New:** CONTINUE on top of the title menu, once there is an autosave: it loads the one played last.

## 0.28 (2026-12-27)

In place of 0.27, which was up for a few hours; it has all of 0.27's changes.

- **Fixed:** on some consoles (seen on a PS TV), after a visit to the home screen the music stopped and the next level was a
  black screen. The system closes a program's files then; the game opens them again.

## 0.27 (2026-12-27)

The test builds 0.23 to 0.26, tested on a Vita and on a PS TV with a DualShock 4.

### 0.26

- **Fixed:** the Warp Room dropped to about 37 frames a second after loading a save, and in other views. The graphics
  library's queues were too small for what the room draws, so the game waited for the graphics chip in the middle of a frame.

### 0.25

- **New:** DualShock 3 and 4 controllers, on a PS TV or on a Vita with a plugin for them: L1, L2, L3, R1, R2 and R3 are the
  controller's own, with vibration. The options show the vibration's strength and the triggers' press point.
- **New:** the game tells a PS TV from a Vita. With a controller connected it leaves the touch pads alone.

### 0.24

- **Faster:** the Warp Room, and other places with many particles, grass or plants. The graphics chip now moves the particles,
  and runs of small plants are drawn together.

### 0.23

- **Fixed:** the game slowed down for a while when the memory card was slow to answer, seen in Sea Shell Shenanigans with a
  microSD card in an SD2Vita. The game no longer waits for its log to be written, and music is read a few seconds ahead.
- **Building:** the package step could fail, depending on the size of the program ("Cannot allocate ... bytes for SCE data").

## 0.22 (released 2026-12-26)

- The first public release.
