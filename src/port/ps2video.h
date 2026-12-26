/* Vblank start (INTC 2) counts nuvideo_global_vbcnt and runs the start list; end (INTC 3) the swap and end list. */
#ifndef NUWORLD_PORT_PS2VIDEO_H
#define NUWORLD_PORT_PS2VIDEO_H

#include <stdint.h>

/* Clock thread: counts nuvideo_global_vbcnt as the start interrupt would, so a busy wait on it needs no yield point. */
void nw_vblank_count(void *user, unsigned edges);
/* EE thread at a yield point; a masked interrupt stays pending until unmasked, as the INTC's pending bit does. */
void nw_vblank_deliver(unsigned edges);

/* The game's frames since the last call, what its thread spent on them, waits left out, and how much of that went on
 * its steps and on drawing the scene. Any thread. */
int nw_ps2video_busy(int *busy_us, int *steps_us, int *scene_us);

/* Before the game starts, with the game's frameout_count: a swap that comes late does not wait for the next vblank. */
void nw_ps2video_set_late_runs(int64_t *frameout_count);

#endif
