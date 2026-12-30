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
