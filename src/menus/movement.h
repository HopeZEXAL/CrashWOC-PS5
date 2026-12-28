#ifndef NUWORLD_MENUS_MOVEMENT_H
#define NUWORLD_MENUS_MOVEMENT_H

#include "menus/menu.h"
#include "menus/registry.h"

/* The movement's options, each as a row of its own (outside nw_rows). NULL past the last. */
const NwRow *nw_move_row(int line);
/* A change as NW_ROW_MOVEMENT_OPTIONS' value, 1 or more. */
int nw_move_value(int line, int value);
bool nw_move_set(const NwMenuView *v, NwSettings *s, int value);

#endif
