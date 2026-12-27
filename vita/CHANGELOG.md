# CrashWOC-Vita changes

What goes into the next release's notes. Each fix or change is added here as it is made.

## Next release

### 0.26

- **Trying:** more room for the graphics library's queues, which the Warp Room may have been filling (to confirm on a Vita).
- A test build's log also has the graphics chip's time and how long draws waited for it (to take out before the release,
  with SELECT + up).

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
