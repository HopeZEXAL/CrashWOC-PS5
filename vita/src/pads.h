/* The console the game runs on and what plays it: the Vita's own buttons, or a DualShock 3 or 4 (a PS TV, or a Vita with a
 * plugin for them). */
#ifndef NW_VITA_PADS_H
#define NW_VITA_PADS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct NwVitaPad {
    uint16_t buttons; /* NW_PAD_* */
    uint8_t lx, ly, rx, ry, l2, r2;
} NwVitaPad;

void nw_pads_init(void);
/* A PS TV. A plugin that lets a Vita use controllers can make it look like one, so only names go by this. */
bool nw_pads_tv(void);
/* The model as the system names it, for the log. */
int nw_pads_model(void);
/* A controller is connected now. */
bool nw_pads_controller(void);
/* One was since the start: the options keep its rows, so none goes away under the cursor. */
bool nw_pads_had_controller(void);
/* "DualShock 4", "DualShock 3", or "the console's buttons". */
const char *nw_pads_name(void);
/* trigger_press: percent of a controller's trigger that presses L2 or R2. False when nothing could be read. */
bool nw_pads_read(NwVitaPad *pad, int trigger_press);
/* The controller's motors: small on or off, big 0 to 255, at percent of their strength. */
void nw_pads_rumble(uint8_t small, uint8_t big, int percent);

#endif
