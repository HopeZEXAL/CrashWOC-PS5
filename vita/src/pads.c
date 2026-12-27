#include "pads.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/touch.h>
#include <SDL3/SDL.h>

#include "shim/shim.h"

#define NW_PADS_MODEL_TV 0x20000
#define NW_PADS_LOOK_MS 250

static struct {
    int model;
    bool tv, had;
    int port, type; /* the controller's; port -1 without one */
    uint64_t looked;
    uint8_t small, big; /* what the motors were last told */
} nw_pads = { .port = -1 };

static bool nw_pads_is_controller(int type)
{
    return type == SCE_CTRL_TYPE_DS3 || type == SCE_CTRL_TYPE_DS4;
}

static void nw_pads_look(void)
{
    const uint64_t now = SDL_GetTicks();
    if (nw_pads.looked && now - nw_pads.looked < NW_PADS_LOOK_MS) {
        return;
    }
    nw_pads.looked = now ? now : 1;
    SceCtrlPortInfo info = { 0 };
    int port = -1;
    if (sceCtrlGetControllerPortInfo(&info) >= 0) {
        /* Port 0 is the console's own; on a PS TV it repeats port 1. */
        for (int i = 1; i <= (int)SDL_arraysize(info.port) && port < 0; i++) {
            const int at = i % (int)SDL_arraysize(info.port);
            port = nw_pads_is_controller(info.port[at]) ? at : -1;
        }
    }
    if (port != nw_pads.port) {
        nw_pads.small = nw_pads.big = 0; /* a controller starts with its motors off */
    }
    nw_pads.port = port;
    nw_pads.type = port < 0 ? SCE_CTRL_TYPE_UNPAIRED : info.port[port];
    nw_pads.had |= port >= 0;
}

void nw_pads_init(void)
{
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceCtrlSetSamplingModeExt(SCE_CTRL_MODE_ANALOG_WIDE);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    nw_pads.model = sceKernelGetModel();
    SceCtrlPortInfo info = { 0 };
    const bool own = sceCtrlGetControllerPortInfo(&info) >= 0 && info.port[0] == SCE_CTRL_TYPE_PHY;
    nw_pads.tv = nw_pads.model == NW_PADS_MODEL_TV && !own;
    nw_pads_look();
}

bool nw_pads_tv(void)
{
    return nw_pads.tv;
}

int nw_pads_model(void)
{
    return nw_pads.model;
}

bool nw_pads_controller(void)
{
    return nw_pads.port >= 0;
}

bool nw_pads_had_controller(void)
{
    return nw_pads.had;
}

const char *nw_pads_name(void)
{
    return nw_pads.type == SCE_CTRL_TYPE_DS4 ? "DualShock 4" : nw_pads.type == SCE_CTRL_TYPE_DS3 ? "DualShock 3" : "the console's buttons";
}

/* A trigger counts from trigger_press on; a plugin may give its button without how far it went. */
static uint8_t nw_pads_trigger(uint32_t button, uint8_t travel, int trigger_press)
{
    return !button ? 0 : !travel ? 255 : travel >= (trigger_press * 0xFF + 50) / 100 ? travel : 0;
}

static void nw_pads_stick(uint8_t *x, uint8_t *y, uint8_t ox, uint8_t oy)
{
    const int dx = *x - 128, dy = *y - 128, ex = ox - 128, ey = oy - 128;
    if (ex * ex + ey * ey > dx * dx + dy * dy) {
        *x = ox;
        *y = oy;
    }
}

/* Adds a port's pad. The functions ending in 2 give L1, R1, L2 and R2 each their own bit, a Vita's L and R as L1 and R1. */
static bool nw_pads_add(NwVitaPad *pad, int port, int trigger_press)
{
    static const struct {
        uint32_t vita;
        uint16_t ps2;
    } map[] = {
        { SCE_CTRL_CROSS, NW_PAD_CROSS },       { SCE_CTRL_CIRCLE, NW_PAD_CIRCLE }, { SCE_CTRL_SQUARE, NW_PAD_SQUARE },
        { SCE_CTRL_TRIANGLE, NW_PAD_TRIANGLE }, { SCE_CTRL_UP, NW_PAD_UP },         { SCE_CTRL_DOWN, NW_PAD_DOWN },
        { SCE_CTRL_LEFT, NW_PAD_LEFT },         { SCE_CTRL_RIGHT, NW_PAD_RIGHT },   { SCE_CTRL_L1, NW_PAD_L1 },
        { SCE_CTRL_R1, NW_PAD_R1 },             { SCE_CTRL_START, NW_PAD_START },   { SCE_CTRL_SELECT, NW_PAD_SELECT },
        { SCE_CTRL_L3, NW_PAD_L3 },             { SCE_CTRL_R3, NW_PAD_R3 },
    };
    SceCtrlData in = { 0 };
    if (sceCtrlPeekBufferPositive2(port, &in, 1) < 0) {
        if (port != 0 || sceCtrlPeekBufferPositive(0, &in, 1) < 0) {
            return false;
        }
        in.buttons |= (in.buttons & SCE_CTRL_LTRIGGER ? SCE_CTRL_L1 : 0) | (in.buttons & SCE_CTRL_RTRIGGER ? SCE_CTRL_R1 : 0);
        in.buttons &= ~(uint32_t)(SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER);
    }
    for (size_t i = 0; i < SDL_arraysize(map); i++) {
        pad->buttons |= in.buttons & map[i].vita ? map[i].ps2 : 0;
    }
    const uint8_t l2 = nw_pads_trigger(in.buttons & SCE_CTRL_L2, in.lt, trigger_press);
    const uint8_t r2 = nw_pads_trigger(in.buttons & SCE_CTRL_R2, in.rt, trigger_press);
    pad->l2 = SDL_max(pad->l2, l2);
    pad->r2 = SDL_max(pad->r2, r2);
    nw_pads_stick(&pad->lx, &pad->ly, in.lx, in.ly);
    nw_pads_stick(&pad->rx, &pad->ry, in.rx, in.ry);
    return true;
}

/* The rear touch pad's halves are L2 and R2, the touch screen's lower corners L3 and R3. */
static void nw_pads_touch(NwVitaPad *pad)
{
    SceTouchData touch = { 0 };
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) >= 0) {
        for (SceUInt32 i = 0; i < touch.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
            const int x = touch.report[i].x, y = touch.report[i].y; /* 1920 x 1088 */
            pad->buttons |= y <= 800 ? 0 : x < 400 ? NW_PAD_L3 : x >= 1520 ? NW_PAD_R3 : 0;
        }
    }
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &touch, 1) >= 0) {
        for (SceUInt32 i = 0; i < touch.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
            *(touch.report[i].x < 960 ? &pad->l2 : &pad->r2) = 255;
        }
    }
}

bool nw_pads_read(NwVitaPad *pad, int trigger_press)
{
    nw_pads_look();
    *pad = (NwVitaPad){ .lx = 128, .ly = 128, .rx = 128, .ry = 128 };
    bool read = nw_pads_add(pad, 0, trigger_press);
    if (nw_pads.port > 0) {
        read |= nw_pads_add(pad, nw_pads.port, trigger_press);
    }
    if (nw_pads.port < 0) { /* with a controller in hand, the Vita may lie on its rear touch pad */
        nw_pads_touch(pad);
    }
    pad->buttons |= (pad->l2 ? NW_PAD_L2 : 0) | (pad->r2 ? NW_PAD_R2 : 0);
    return read;
}

void nw_pads_rumble(uint8_t small, uint8_t big, int percent)
{
    if (nw_pads.port < 0) {
        return;
    }
    small = (uint8_t)(small ? 0xFF * percent / 100 : 0);
    big = (uint8_t)(big * percent / 100);
    if (small != nw_pads.small || big != nw_pads.big) {
        const SceCtrlActuator act = { .small = small, .large = big };
        if (sceCtrlSetActuator(nw_pads.port, &act) >= 0) {
            nw_pads.small = small;
            nw_pads.big = big;
        }
    }
}
