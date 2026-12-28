#ifndef NUWORLD_MENUS_CHEATS_H
#define NUWORLD_MENUS_CHEATS_H

#include "menus/menu.h"
#include "menus/registry.h"

/* A level's items by the save's flags (gameplay/cheats.h). */
enum {
    NW_HAVE_RELIC = 0x7,
    NW_HAVE_CRYSTAL = 0x8,
    NW_HAVE_CRATE_GEM = 0x10,
    NW_HAVE_CLEAR_GEM = 0x20,
    NW_HAVE_RED_GEM = 0x40,
    NW_HAVE_GREEN_GEM = 0x80,
    NW_HAVE_BLUE_GEM = 0x100,
    NW_HAVE_YELLOW_GEM = 0x200,
    NW_HAVE_PURPLE_GEM = 0x400,
    NW_HAVE_BOSS = 0x800,
    NW_HAVE_ALL = 0xFFF,
};

/* What a change is about: a level or a room of them, or these. */
enum { NW_CHEAT_FOR_LEVEL, NW_CHEAT_FOR_ROOM = 40, NW_CHEAT_FOR_EVERY = 50, NW_CHEAT_FOR_POWERS, NW_CHEAT_FOR_INVINCIBLE };

typedef struct NwCheatAsk {
    int about; /* a level, NW_CHEAT_FOR_ROOM + a room, or one of the others */
    uint16_t mask, value;
} NwCheatAsk;

/* As NW_ROW_CHEATS' value, 1 or more. */
int nw_cheat_value(NwCheatAsk a);
bool nw_cheat_of(int value, NwCheatAsk *a);

#endif
