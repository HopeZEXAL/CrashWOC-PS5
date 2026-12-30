/* Every option of the movement profile, a tab for Crash, Coco and each vehicle. English only, as in the debug menu. */
#include "menus/movement.h"

#include <SDL3/SDL.h>

#include "menus/list.h"

#define NW_MOVE_VALUES 4096
#define NW_MOVE_LABEL 64

typedef enum NwMoveTab {
    NW_MOVE_CRASH,
    NW_MOVE_COCO,
    NW_MOVE_MECH,
    NW_MOVE_SUB,
    NW_MOVE_JEEP,
    NW_MOVE_ATLAS,
    NW_MOVE_FIREFLY,
    NW_MOVE_PLANE,
    NW_MOVE_SPACE,
    NW_MOVE_JETPACK,
    NW_MOVE_TRIAL,
    NW_MOVE_TABS,
} NwMoveTab;

static const char *const nw_move_tabs[NW_MOVE_TABS] = { "CRASH", "COCO",    "MECH",  "SUB",   "JEEP",    "SPHERE",
                                                        "FIREFLY", "PLANE", "SPACE", "JETPACK", "TRIALS" };

/* ps2: 1 on what belongs to the switch above it; nuworld: the N. Hanced value. */
#define NW_MOVE_STEP(lo, hi) \
    ((hi) - (lo) <= 30 ? 1 : (hi) - (lo) <= 100 ? 5 : (hi) - (lo) < 500 ? 10 : (hi) - (lo) < 1000 ? 20 : 50)
#define NW_MOVE_BOOL(tab_, part, f, label, on, text, under) \
    { .id = NW_ROW_COUNT, .tab = tab_, .kind = NW_KIND_TOGGLE, .home = NW_HOME_SETTINGS, .run = NW_RUN_FIXED, \
      .type = NW_TYPE_BOOL, .name = label, .hint = text, .field = offsetof(NwSettings, movement.part f), \
      .size = sizeof(bool), .ps2 = under, .nuworld = on },
#define NW_MOVE_INT(tab_, part, f, label, def, lo, hi, text, under) \
    { .id = NW_ROW_COUNT, .tab = tab_, .kind = NW_KIND_SLIDER, .home = NW_HOME_SETTINGS, .run = NW_RUN_FIXED, \
      .type = NW_TYPE_INT, .name = label, .hint = text, .field = offsetof(NwSettings, movement.part f), \
      .size = sizeof(int), .min = lo, .max = hi, .step = NW_MOVE_STEP(lo, hi), .ps2 = under, .nuworld = def },

#define NW_M_SW(f, label, on, text) NW_MOVE_BOOL(NW_M_TAB, NW_M_PART., f, label, on, text, 0)
#define NW_M_FLAG(f, label, on, text) NW_MOVE_BOOL(NW_M_TAB, NW_M_PART., f, label, on, text, 1)
#define NW_M_VAL(f, label, def, lo, hi, text) NW_MOVE_INT(NW_M_TAB, NW_M_PART., f, label, def, lo, hi, text, 1)

static const NwRow nw_move_rows[] = {
#define NW_M_TAB NW_MOVE_CRASH
#define NW_M_PART crash
    NW_CRASH_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
    NW_MOVE_INT(NW_MOVE_CRASH, , monkey_bar_speed, "Monkey bar speed %", 335, 100, 500, "% of PS2", 0)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_COCO
#define NW_M_PART coco
    NW_COCO_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_MECH
#define NW_M_PART mech
    NW_MECH_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_SUB
#define NW_M_PART submarine
    NW_SUB_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_JEEP
#define NW_M_PART jeep
    NW_JEEP_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_ATLAS
#define NW_M_PART atlasphere
    NW_ATLAS_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_FIREFLY
#define NW_M_PART firefly
    NW_FIREFLY_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_PLANE
#define NW_M_PART plane
    NW_PLANE_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_SPACE
#define NW_M_PART spacefighter
    NW_SPACE_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_JETPACK
#define NW_M_PART jetpack
    NW_JETPACK_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
#define NW_M_TAB NW_MOVE_TRIAL
#define NW_M_PART time_trial
    NW_TT_MOVEMENT(NW_M_SW, NW_M_FLAG, NW_M_VAL)
#undef NW_M_TAB
#undef NW_M_PART
};

#define NW_MOVE_ROWS ((int)SDL_arraysize(nw_move_rows))

typedef struct NwMoveState {
    NwListState list;
} NwMoveState;

static const NwMenuView *nw_move_view; /* what the list asks its lines of: the game thread's, set before each use */

const NwRow *nw_move_row(int line)
{
    return line >= 0 && line < NW_MOVE_ROWS ? &nw_move_rows[line] : NULL;
}

int nw_move_value(int line, int value)
{
    return 1 + line * NW_MOVE_VALUES + value;
}

bool nw_move_set(const NwMenuView *v, NwSettings *s, int value)
{
    const NwRow *r = value < 1 ? NULL : nw_move_row((value - 1) / NW_MOVE_VALUES);
    return r && nw_row_set(r, v, s, (value - 1) % NW_MOVE_VALUES);
}

/* A switch's values are listed while it is on. */
static NwLineKind nw_move_kind(int tab, int line)
{
    if (nw_move_rows[line].tab != tab) {
        return NW_LINE_NONE;
    }
    int owner = line;
    while (nw_move_rows[owner].ps2) {
        owner--;
    }
    return owner == line || !nw_move_view || nw_row_get(&nw_move_rows[owner], nw_move_view) ? NW_LINE_ROW : NW_LINE_NONE;
}

static const char *nw_move_tab(int tab, int language)
{
    (void)language;
    return nw_move_tabs[tab];
}

/* In the menu font's letters. */
static void nw_move_capitals(char *out, size_t size, const char *text)
{
    size_t n = 0;
    for (; *text && n + 1 < size; text++) {
        out[n++] = *text == ';' ? ',' : (char)SDL_toupper((unsigned char)*text);
    }
    out[n] = '\0';
}

static bool nw_move_percent(const NwRow *r)
{
    return r->kind == NW_KIND_SLIDER && (r->tab == NW_MOVE_JETPACK || SDL_strstr(r->name, " %"));
}

/* "Top speed %" is TOP SPEED, and its value 120%. */
static void nw_move_label(char *out, size_t size, const NwRow *r)
{
    nw_move_capitals(out, size, r->name);
    char *sign = SDL_strstr(out, " %");
    if (sign) {
        *sign = '\0';
    }
}

static const char *nw_move_text(const NwRow *r, const NwMenuIn *in, int value, char *buf, size_t size)
{
    if (r->kind == NW_KIND_TOGGLE) {
        return value ? in->game->on : in->game->off;
    }
    SDL_snprintf(buf, size, nw_move_percent(r) ? "%d%%" : "%d", value);
    return buf;
}

static void nw_move_item(const NwMenuIn *in, int tab, int line, NwListItem *item)
{
    (void)tab;
    const NwRow *r = &nw_move_rows[line];
    char *value = item->text + NW_MOVE_LABEL;
    const size_t in_by = r->ps2 ? 3 : 0;
    SDL_memset(item->text, ' ', in_by);
    nw_move_label(item->text + in_by, NW_MOVE_LABEL - in_by, r);
    item->id = (uint32_t)line;
    item->label.text = item->text;
    item->closed = !nw_row_open(nw_row(NW_ROW_MOVEMENT_OPTIONS), in->view, in->counted);
    item->arrows = true;
    item->at = nw_row_get(r, in->view);
    item->value = (NwRowText){ nw_move_text(r, in, item->at, value, NW_LIST_TEXT - NW_MOVE_LABEL), true };
    item->slider = r->kind == NW_KIND_SLIDER ? r : NULL;
}

static const NwList nw_move_list = {
    NW_SCREEN_MOVEMENT, NW_MOVE_TABS, NW_MOVE_ROWS, nw_move_kind, nw_move_tab, nw_move_item,
};

static void nw_move_open(void *st, const NwMenuIn *in, int arg)
{
    (void)arg;
    nw_move_view = in->view;
    nw_list_tab(&nw_move_list, &((NwMoveState *)st)->list, NW_MOVE_CRASH);
}

static void nw_move_step(void *st, const NwMenuIn *in, uint32_t key, NwMenuOut *out)
{
    NwListState *s = &((NwMoveState *)st)->list;
    const NwRow *r = &nw_move_rows[s->row];
    nw_move_view = in->view;
    if (nw_list_key(&nw_move_list, s, key)) {
        out->sound = NW_SOUND_MOVE;
    } else if (key == NW_KEY_BACK) {
        out->pop = true;
        out->sound = NW_SOUND_BACK;
    } else if (key & (NW_KEY_LEFT | NW_KEY_RIGHT) || (key == NW_KEY_OK && r->kind == NW_KIND_TOGGLE)) {
        const int now = nw_row_get(r, in->view);
        const int value = nw_row_step(r, in->view, key & NW_KEY_LEFT ? -1 : 1, (key & NW_KEY_AGAIN) != 0);
        if (value != now && nw_row_open(nw_row(NW_ROW_MOVEMENT_OPTIONS), in->view, in->counted)) {
            out->act = NW_ACT_SET;
            out->row = NW_ROW_MOVEMENT_OPTIONS;
            out->value = nw_move_value(s->row, value);
            out->sound = NW_SOUND_MOVE;
        }
    }
}

static void nw_move_draw(const void *st, const NwMenuIn *in, NwPaint *p)
{
    const NwListState *s = &((const NwMoveState *)st)->list;
    const NwRow *r = &nw_move_rows[s->row];
    char text[NW_LIST_TEXT], number[16];
    nw_move_view = in->view;
    nw_list_draw(&nw_move_list, s, in, (NwRowText){ nw_label_word(NW_ROW_MOVEMENT, in->language), false }, p);
    NwListCard c = nw_list_card(&nw_move_list, p);
    nw_move_label(text, sizeof(text), r);
    nw_list_card_name(&c, (uint32_t)s->row, (NwRowText){ text, false });
    nw_move_capitals(text, sizeof(text), r->hint);
    nw_list_card_text(&c, NW_L_HELP, (uint32_t)s->row, NW_TONE_WHITE, text);
    c.y += NW_CARD_GAP;
    SDL_snprintf(text, sizeof(text), "N. HANCED: %s",
                 r->kind == NW_KIND_TOGGLE ? (r->nuworld ? "ON" : "OFF") : nw_move_text(r, in, r->nuworld, number, sizeof(number)));
    nw_list_card_text(&c, NW_L_NOTE, (uint32_t)s->row, NW_TONE_LABEL, text);
    nw_list_card_end(&c);
    const NwBarItem bar[] = { { "<>", nw_word(NW_WORD_CHANGE, in->language) }, { "t", nw_word(NW_WORD_BACK, in->language) } };
    nw_paint_bar(p, bar, 2);
}

const NwScreen nw_screen_movement = {
    sizeof(NwMoveState), nw_move_open, NULL, nw_move_step, nw_move_draw, false,
};
