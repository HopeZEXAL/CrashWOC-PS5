#include <SDL3/SDL.h>

#include "nu_types.h"
#include "game/creature.h"
#include "game/gametypes.h"
#include "game/panel.retail.h"
#include "nu_port.h"
#include "gameplay/gameplay.h"
#include "gameplay/bosshealth.h"
#include "gameplay/hubcrunch.h"
#include "gameplay/hubgem.h"
#include "gameplay/lowerscreen.h"
#include "gameplay/minigame.h"
#include "gameplay/vehiclehints.h"

/* Declared by no header. */
extern struct game_s Game;
extern char *tLOADING[];
extern f32 NuTrigTable[], TimeTrialWait, TT_SCALE, tt_sx, tt_sy;
extern s32 TimeTrial, Paused;
extern u32 timetrial_frame;
extern struct gtimer_s TimeTrialTimer;
extern struct ldata_s *LDATA;
extern struct game_s Game;
extern s32 Level;
extern struct objtab_s ObjTab[201];
extern struct panelcount_s plr_crates;
void MakeTimeI(s32 time, s32 hours, char *txt);
void Text3D(char *txt, f32 x, f32 y, f32 z, f32 scalex, f32 scaley, f32 scalez, s32 align, s32 colour);

static const float nw_relic_glow_edge = 0.7f;

#define NW_FREEZE_TIMER_OVER 0.14f
#define NW_FREEZE_TIMER_RIGHT 0.1f /* the middle of the clock's digits, its picture left out */
#define NW_FREEZE_TIMER_SIZE 0.8f /* of the clock's */

/* What the time crates have added up to and is not used yet, over the time trial's clock. */
static void nw_freeze_timer(void)
{
    if (!nw_profile.freeze_timer || !TimeTrial || Paused || !player || player->obj.finished || TimeTrialWait <= 0.0f) {
        return;
    }
    NW_DEVIATION(freeze_timer);
    char text[16];
    int hundredths = (int)(TimeTrialWait * 100.0f + 0.5f);
    SDL_snprintf(text, sizeof(text), "%d.%02d", hundredths / 100, hundredths % 100);
    float size = TT_SCALE * NW_FREEZE_TIMER_SIZE;
    Text3D(text, tt_sx + NW_FREEZE_TIMER_RIGHT, tt_sy + NW_FREEZE_TIMER_OVER, 1.0f, size, size, size, 0, 3);
}

#define NW_RELIC_TARGET_X 0.0f /* where the crates are counted, which a time trial does not do */
#define NW_RELIC_TARGET_Y 0.85f
#define NW_RELIC_TARGET_AFTER 1.0f  /* seconds: the clock is still on its way to its place */
#define NW_RELIC_TARGET_WARNS 3.0f  /* seconds before its relic is out of reach it blinks */
#define NW_RELIC_TARGET_POPS 0.5f   /* seconds, when it turns to the next relic */
#define NW_RELIC_TARGET_POP 0.5f    /* how much larger it is then */
#define NW_RELIC_TARGET_UNDER 0.27f /* the count's height: a new start can still show it for a moment */

#define NW_RELIC_TARGET_OWN 4

/* What a time trial's time is still good for: a new record under platinum's time, the object of the best relic (1 platinum,
 * 2 gold, 3 sapphire), 0 nothing. */
static int nw_relic_target(const u32 times[3], u32 own, u32 time)
{
    if (own && own < times[2] && time < own) {
        return NW_RELIC_TARGET_OWN;
    }
    for (int i = 2; i >= 0; i--) {
        if (time < times[i]) {
            return 3 - i;
        }
    }
    return 0;
}

static void nw_relic_target_draw(void)
{
    static int last;
    static u32 since;
    if (!nw_profile.relic_target || !TimeTrial || Paused || !player || player->obj.finished) {
        return;
    }
    const float second = (float)NW_HZ(50, 60);
    if ((float)timetrial_frame < NW_RELIC_TARGET_AFTER * second) {
        last = 0;
        return;
    }
    const struct time_s *own = &Game.level[Level].time[0];
    int relic = nw_relic_target(LDATA->time, own->itime, TimeTrialTimer.itime);
    if (relic != last) {
        since = last ? timetrial_frame : 0; /* the first is not a change */
        last = relic;
    }
    if (!relic) {
        return;
    }
    NW_DEVIATION(relic_target);
    const bool record = relic == NW_RELIC_TARGET_OWN;
    u32 time = record ? own->itime : LDATA->time[3 - relic];
    /* itime: 300 a second */
    if (TimeTrialWait <= 0.0f && (float)(time - TimeTrialTimer.itime) < NW_RELIC_TARGET_WARNS * 300.0f &&
        timetrial_frame % (u32)NW_HZ(12, 14) < (u32)NW_HZ(5, 6)) {
        return;
    }
    char digits[16], text[48];
    MakeTimeI((s32)time, 0, digits);
    if (record) {
        SDL_snprintf(text, sizeof(text), "%s %s", nw_names_time_text(own), digits);
    } else {
        SDL_snprintf(text, sizeof(text), "  %c %s", ObjTab[relic].font3d_letter, digits);
    }
    float left = since ? 1.0f - (float)(timetrial_frame - since) / (NW_RELIC_TARGET_POPS * second) : 0.0f;
    float size = TT_SCALE * (1.0f + NW_RELIC_TARGET_POP * SDL_max(left, 0.0f));
    float y = NW_RELIC_TARGET_Y - NW_RELIC_TARGET_UNDER * SDL_min((float)plr_crates.frame / (float)NW_HZ(25, 30), 1.0f);
    Text3D(text, NW_RELIC_TARGET_X, y, 1.0f, size, size, size, 0, record ? 4 : 0);
}

void DrawGameMessage(char *txt, s32 message_frame, float ys)
{
    if (txt == tLOADING[Game.language] && nw_minigame_playing()) {
        return;
    }
    DrawGameMessage__retail(txt, message_frame, ys);
}

void DrawPanelDebris(void)
{
    nw_boss_health_crunch_time();
    nw_crunch_prompt();
    nw_hubgem_message();
    nw_vehicle_hints_draw();
    nw_freeze_timer();
    nw_relic_target_draw();
    DrawPanelDebris__retail();
}

void ResetPanelDebris(void)
{
    ResetPanelDebris__retail();
    nw_vehicle_hints_reset();
    nw_lowerscreen_start();
}

s32 DrawPanel3DTempCharacter(u16 xrot, u16 yrot, u16 zrot, s32 rot, f32 x, f32 y, f32 z, f32 scale)
{
    if (nw_boss_health_head(xrot, yrot, rot, x, y, z, scale)) {
        return 1;
    }
    return DrawPanel3DTempCharacter__retail(xrot, yrot, zrot, rot, x, y, z, scale);
}

unsigned short nw_relic_spin(unsigned short still, unsigned short turning)
{
    if (!nw_profile.relic_spin) {
        return still;
    }
    NW_DEVIATION(relic_spin);
    return turning;
}

float nw_relic_glow(float scale, unsigned short turning)
{
    if (!nw_profile.relic_spin) {
        return scale;
    }
    NW_DEVIATION(relic_spin);
    float face = NuTrigTable[(unsigned short)(turning + 0x4000)];
    return scale * (nw_relic_glow_edge + (1.0f - nw_relic_glow_edge) * face * face);
}
