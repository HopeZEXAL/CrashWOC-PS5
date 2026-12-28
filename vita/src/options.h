/* The pause menu's options (src/menus/) on the Vita: hands the game's menu the settings and applies what it changes. The
 * main thread's. */
#ifndef NUWORLD_VITA_OPTIONS_H
#define NUWORLD_VITA_OPTIONS_H

#include "frontend/settings.h"

void nv_options_start(NwSettings *s, const char *root);
/* Once a turn of the main loop; a change is saved a little later. */
void nv_options_frame(void);

#endif
