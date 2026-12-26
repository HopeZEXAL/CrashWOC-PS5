#ifndef NUWORLD_SWITCH_HOST_H
#define NUWORLD_SWITCH_HOST_H

#include <stdbool.h>
#include <stdint.h>

/* The CPU's loading clock, at which the GPU all but stops. */
void nw_switch_boost(bool on);
/* After each frame's swap; start and drawn: when its drawing began and ended. Logs a line every ten seconds. */
void nw_switch_measure(uint64_t start, uint64_t drawn, uint32_t seq, uint32_t cmds, int width, int height);

#endif
