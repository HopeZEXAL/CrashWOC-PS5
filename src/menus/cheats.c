/* The cheats: invincibility and powers, and what each level of a Warp Room gave. English only, as in the debug menu. */
#include "menus/cheats.h"

#include <SDL3/SDL.h>

#include "menus/list.h"

#define NW_C_TABS (1 + NW_ROOMS)
#define NW_C_CARD 11 /* lines a level can have: its name, the items, the relic */
#define NW_C_LINES (2 + NW_ROOM_CARDS * NW_C_CARD)
#define NW_C_RELIC (NW_C_CARD - 1)

enum { /* the first tab's */
    NW_C_INVINCIBLE,
    NW_C_POWERS,
    NW_C_POWER,
    NW_C_ALL_POWERS = NW_C_POWER + NW_POWERS,
    NW_C_NO_POWERS,
    NW_C_ITEMS,
    NW_C_EVERYTHING,
    NW_C_NOTHING,
    NW_C_FIRST_TAB,
};
enum { NW_C_ROOM_ALL, NW_C_ROOM_NONE, NW_C_ROOM_CARDS }; /* a room's */

typedef struct NwCheatsState {
    NwListState list;
    bool armed;
} NwCheatsState;

static const char *const nw_c_tabs[NW_C_TABS] = { "CHEATS", "ROOM 1", "ROOM 2", "ROOM 3", "ROOM 4", "ROOM 5", "ROOM 6" };
static const char *const nw_c_powers[NW_POWERS] = { "SNEAK SHOES",   "DOUBLE JUMP", "DEATH TORNADO SPIN",
                                                    "FRUIT BAZOOKA", "SPEED SHOES", "SUPER BELLY FLOP" };
static const struct {
    uint16_t item;
    const char *name;
} nw_c_items[] = {
    { NW_HAVE_BOSS, "BEATEN" },          { NW_HAVE_CRYSTAL, "CRYSTAL" },       { NW_HAVE_CRATE_GEM, "CRATE GEM" },
    { NW_HAVE_CLEAR_GEM, "CLEAR GEM" },  { NW_HAVE_RED_GEM, "RED GEM" },       { NW_HAVE_GREEN_GEM, "GREEN GEM" },
    { NW_HAVE_BLUE_GEM, "BLUE GEM" },    { NW_HAVE_YELLOW_GEM, "YELLOW GEM" }, { NW_HAVE_PURPLE_GEM, "PURPLE GEM" },
};
_Static_assert(SDL_arraysize(nw_c_items) == NW_C_RELIC - 1, "a line per item");

static const NwMenuIn *nw_c_in; /* what the list asks its lines of: the game thread's, set before each use */

int nw_cheat_value(NwCheatAsk a)
{
    return 1 + (a.about << 24 | a.mask << 12 | a.value);
}

bool nw_cheat_of(int value, NwCheatAsk *a)
{
    const int v = value - 1;
    *a = (NwCheatAsk){ v >> 24, (uint16_t)(v >> 12 & 0xFFF), (uint16_t)(v & 0xFFF) };
    return value > 0 && a->about <= NW_CHEAT_FOR_INVINCIBLE;
}

/* The level a room's line belongs to, -1 none; k: which of its lines. */
static int nw_c_level(int tab, int line, int *k)
{
    const int at = line - NW_C_ROOM_CARDS;
    *k = at % NW_C_CARD;
    const int level = at >= 0 ? nw_c_in->progress->room[tab - 1].card[at / NW_C_CARD].level : -1;
    return level >= 0 && level < NW_LEVELS && nw_c_in->view->save.cheats.items[level] ? level : -1;
}

static NwLineKind nw_c_kind(int tab, int line)
{
    if (!tab) {
        return line >= NW_C_FIRST_TAB ? NW_LINE_NONE : line == NW_C_POWERS || line == NW_C_ITEMS ? NW_LINE_SECTION : NW_LINE_ROW;
    }
    if (line < NW_C_ROOM_CARDS) {
        return NW_LINE_ROW;
    }
    int k;
    const int level = nw_c_level(tab, line, &k);
    if (level < 0 || !k) {
        return level < 0 ? NW_LINE_NONE : NW_LINE_SECTION;
    }
    const int item = k == NW_C_RELIC ? NW_HAVE_RELIC : nw_c_items[k - 1].item;
    return nw_c_in->view->save.cheats.items[level] & item ? NW_LINE_ROW : NW_LINE_NONE;
}

static const char *nw_c_tab(int tab, int language)
{
    (void)language;
    return nw_c_tabs[tab];
}

/* What the line asks for when it is chosen, by: -1 or 1. */
static NwCheatAsk nw_c_ask(int tab, int line, int by)
{
    static const uint16_t tiers[] = { 0, 1, 3, 7 };
    const NwCheatsHave *h = &nw_c_in->view->save.cheats;
    const uint16_t powers = (1u << NW_POWERS) - 1;
    if (!tab) {
        const uint16_t bit = (uint16_t)(1u << SDL_clamp(line - NW_C_POWER, 0, NW_POWERS - 1));
        switch (line) {
        case NW_C_INVINCIBLE: return (NwCheatAsk){ NW_CHEAT_FOR_INVINCIBLE, 1, !h->invincible };
        case NW_C_ALL_POWERS: return (NwCheatAsk){ NW_CHEAT_FOR_POWERS, powers, powers };
        case NW_C_NO_POWERS: return (NwCheatAsk){ NW_CHEAT_FOR_POWERS, powers, 0 };
        case NW_C_EVERYTHING: return (NwCheatAsk){ NW_CHEAT_FOR_EVERY, NW_HAVE_ALL, NW_HAVE_ALL };
        case NW_C_NOTHING: return (NwCheatAsk){ NW_CHEAT_FOR_EVERY, NW_HAVE_ALL, 0 };
        default: return (NwCheatAsk){ NW_CHEAT_FOR_POWERS, bit, (uint16_t)(h->powers & bit ? 0 : bit) };
        }
    }
    if (line < NW_C_ROOM_CARDS) {
        return (NwCheatAsk){ NW_CHEAT_FOR_ROOM + tab - 1, NW_HAVE_ALL, line == NW_C_ROOM_ALL ? NW_HAVE_ALL : 0 };
    }
    int k;
    const int level = nw_c_level(tab, line, &k);
    const uint16_t flags = h->flags[level];
    if (k != NW_C_RELIC) {
        const uint16_t item = nw_c_items[k - 1].item;
        return (NwCheatAsk){ level, item, (uint16_t)(flags & item ? 0 : item) };
    }
    const int tier = flags & 4 ? 3 : flags & 2 ? 2 : flags & 1;
    return (NwCheatAsk){ level, NW_HAVE_RELIC, tiers[(tier + by + 4) % 4] };
}

static bool nw_c_loses(NwCheatAsk a)
{
    const NwCheatsHave *h = &nw_c_in->view->save.cheats;
    const uint16_t gone = a.mask & (uint16_t)~a.value;
    if (a.about == NW_CHEAT_FOR_INVINCIBLE || a.about == NW_CHEAT_FOR_POWERS) {
        return a.about == NW_CHEAT_FOR_POWERS && (h->powers & gone);
    }
    for (int i = 0; i < NW_LEVELS; i++) {
        bool in = a.about == i || a.about == NW_CHEAT_FOR_EVERY;
        for (int c = 0; !in && a.about >= NW_CHEAT_FOR_ROOM && a.about < NW_CHEAT_FOR_ROOM + NW_ROOMS && c < NW_ROOM_CARDS; c++) {
            in = nw_c_in->progress->room[a.about - NW_CHEAT_FOR_ROOM].card[c].level == i;
        }
        if (in && (h->flags[i] & gone)) {
            return true;
        }
    }
    return false;
}

static bool nw_c_open_now(const NwMenuIn *in)
{
    return in->view->save.cheats.valid && nw_row_open(nw_row(NW_ROW_CHEATS), in->view, in->counted);
}

static const char *nw_c_name(int tab, int line)
{
    static const char *const first[NW_C_FIRST_TAB] = {
        [NW_C_INVINCIBLE] = "INVINCIBILITY", [NW_C_POWERS] = "POWERS", [NW_C_ALL_POWERS] = "ALL POWERS",
        [NW_C_NO_POWERS] = "NO POWERS", [NW_C_ITEMS] = "CRYSTALS, GEMS AND RELICS",
        [NW_C_EVERYTHING] = "EVERYTHING, EVERY LEVEL", [NW_C_NOTHING] = "NOTHING, EVERY LEVEL",
    };
    if (!tab) {
        return line >= NW_C_POWER && line < NW_C_ALL_POWERS ? nw_c_powers[line - NW_C_POWER] : first[line];
    }
    if (line < NW_C_ROOM_CARDS) {
        return line == NW_C_ROOM_ALL ? "EVERYTHING IN THIS ROOM" : "NOTHING IN THIS ROOM";
    }
    const int k = (line - NW_C_ROOM_CARDS) % NW_C_CARD;
    return k == NW_C_RELIC ? "RELIC" : nw_c_items[SDL_max(k - 1, 0)].name;
}

/* -1: a line that is done, not switched. */
static int nw_c_on(int tab, int line)
{
    const NwCheatsHave *h = &nw_c_in->view->save.cheats;
    int k;
    if (!tab) {
        return line == NW_C_INVINCIBLE ? h->invincible
               : line >= NW_C_POWER && line < NW_C_ALL_POWERS ? h->powers >> (line - NW_C_POWER) & 1 : -1;
    }
    const int level = line < NW_C_ROOM_CARDS ? -1 : nw_c_level(tab, line, &k);
    return level < 0 || !k || k == NW_C_RELIC ? -1 : (h->flags[level] & nw_c_items[k - 1].item) != 0;
}

static void nw_c_item(const NwMenuIn *in, int tab, int line, NwListItem *item)
{
    static const char *const relics[] = { "NONE", "SAPPHIRE", "GOLD", "PLATINUM" };
    int k = 1;
    const int level = tab && line >= NW_C_ROOM_CARDS ? nw_c_level(tab, line, &k) : -1;
    item->id = (uint32_t)(line | tab << 7);
    item->label = !k ? (NwRowText){ in->game->levels[level], true } : (NwRowText){ nw_c_name(tab, line), false };
    item->value.text = "";
    if (nw_c_kind(tab, line) == NW_LINE_SECTION) {
        return;
    }
    item->closed = !nw_c_open_now(in);
    const int on = nw_c_on(tab, line);
    item->arrows = on >= 0 || k == NW_C_RELIC;
    if (on >= 0) {
        item->value = (NwRowText){ on ? in->game->on : in->game->off, true };
    } else if (level >= 0) {
        const uint16_t flags = in->view->save.cheats.flags[level];
        item->value.text = relics[flags & 4 ? 3 : flags & 2 ? 2 : flags & 1];
    }
}

static const NwList nw_c_list = { NW_SCREEN_CHEATS, NW_C_TABS, NW_C_LINES, nw_c_kind, nw_c_tab, nw_c_item };

static void nw_c_open(void *st, const NwMenuIn *in, int arg)
{
    (void)arg;
    nw_c_in = in;
    nw_list_tab(&nw_c_list, &((NwCheatsState *)st)->list, 0);
}

static void nw_c_step(void *st, const NwMenuIn *in, uint32_t key, NwMenuOut *out)
{
    NwCheatsState *s = st;
    const uint32_t sides = NW_KEY_LEFT | NW_KEY_RIGHT;
    nw_c_in = in;
    if (nw_list_key(&nw_c_list, &s->list, key)) {
        s->armed = false;
        out->sound = NW_SOUND_MOVE;
    } else if (key == NW_KEY_BACK) {
        out->pop = !s->armed;
        s->armed = false;
        out->sound = NW_SOUND_BACK;
    } else if ((key & sides || key == NW_KEY_OK) && !(key & NW_KEY_AGAIN) && nw_c_open_now(in)) {
        NwListItem item = { 0 };
        nw_c_item(in, s->list.tab, s->list.row, &item);
        if (key != NW_KEY_OK && !item.arrows) {
            return;
        }
        const NwCheatAsk a = nw_c_ask(s->list.tab, s->list.row, key & NW_KEY_LEFT ? -1 : 1);
        if (!s->armed && nw_c_loses(a)) {
            s->armed = true;
            out->sound = NW_SOUND_MOVE;
            return;
        }
        s->armed = false;
        out->act = NW_ACT_SET;
        out->row = NW_ROW_CHEATS;
        out->value = nw_cheat_value(a);
        out->sound = NW_SOUND_OK;
    }
}

static void nw_c_draw(const void *st, const NwMenuIn *in, NwPaint *p)
{
    const NwCheatsState *s = st;
    const NwProgress *g = in->progress;
    nw_c_in = in;
    nw_list_draw(&nw_c_list, &s->list, in, (NwRowText){ nw_label_word(NW_ROW_CHEATS_SECTION, in->language), false }, p);
    NwListCard c = nw_list_card(&nw_c_list, p);
    const int id = s->list.row | s->list.tab << 7;
    nw_list_card_name(&c, (uint32_t)id, (NwRowText){ nw_c_name(s->list.tab, s->list.row), false });
    if (!nw_c_open_now(in)) {
        nw_list_card_text(&c, NW_L_NOTE, NW_WORD_NOT_HERE, NW_TONE_LABEL, nw_word(NW_WORD_NOT_HERE, in->language));
    } else if (s->armed) {
        nw_list_card_text(&c, NW_L_NOTE, NW_WORD_COUNT, NW_TONE_SELECTED, "THIS TAKES IT AWAY. PRESS AGAIN TO DO IT.");
    } else if (!s->list.tab && s->list.row == NW_C_INVINCIBLE) {
        nw_list_card_text(&c, NW_L_HELP, 0, NW_TONE_WHITE, "NOTHING CAN KILL CRASH. IT IS OFF AGAIN AT THE NEXT START.");
    } else {
        nw_list_card_text(&c, NW_L_HELP, 1, NW_TONE_WHITE, "SAVED WITH YOUR GAME, AUTOSAVES TOO.");
    }
    c.y += NW_CARD_GAP;
    char have[96];
    SDL_snprintf(have, sizeof(have), "%d%%  CRYSTALS %d/%d  GEMS %d/%d  RELICS %d/%d", g->percent.won, g->crystals.won,
                 g->crystals.all, g->gems.won, g->gems.all, g->relics.won, g->relics.all);
    nw_list_card_text(&c, NW_L_NOTE, NW_WORD_COUNT + 1, NW_TONE_LABEL, have);
    nw_list_card_end(&c);
    NwListItem item = { 0 };
    nw_c_item(in, s->list.tab, s->list.row, &item);
    const NwBarItem bar[] = { { item.arrows ? "<>" : "x", nw_word(item.arrows ? NW_WORD_CHANGE : NW_WORD_SELECT, in->language) },
                              { "t", nw_word(NW_WORD_BACK, in->language) } };
    nw_paint_bar(p, bar, 2);
}

const NwScreen nw_screen_cheats = {
    sizeof(NwCheatsState), nw_c_open, NULL, nw_c_step, nw_c_draw, false,
};
