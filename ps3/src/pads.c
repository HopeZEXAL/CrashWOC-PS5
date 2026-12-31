/* The controllers (vita/src/pads.h) of a PS3: the first one connected. */
#include "pads.h"

#include <io/pad.h>
#include <SDL3/SDL.h>

#include "shim/shim.h"

static struct {
    int port; /* -1 without one */
    bool had, pressure;
    NwVitaPad last;
    uint8_t small, big; /* what the motors were last told */
} nw_pads = { .port = -1 };

static void nw_pads_look(void)
{
    padInfo2 info = { 0 };
    int port = -1;
    if (ioPadGetInfo2(&info) == 0) {
        for (int i = 0; i < MAX_PORT_NUM && port < 0; i++) {
            port = info.port_status[i] & 1 && info.device_type[i] != PAD_TYPE_REMOTE ? i : -1;
        }
    }
    if (port != nw_pads.port) {
        nw_pads.port = port;
        nw_pads.last = (NwVitaPad){ .lx = 128, .ly = 128, .rx = 128, .ry = 128 };
        nw_pads.small = nw_pads.big = 0; /* a controller starts with its motors off */
        nw_pads.pressure = port >= 0 && ioPadInfoPressMode((u32)port) == PAD_INFO_SUPPORTED_PRESS_MODE &&
                           ioPadSetPressMode((u32)port, PAD_PRESS_MODE_ON) == 0;
    }
    nw_pads.had |= port >= 0;
}

void nw_pads_init(void)
{
    ioPadInit(MAX_PORT_NUM);
    nw_pads_look();
}

bool nw_pads_tv(void)
{
    return false;
}

int nw_pads_model(void)
{
    return 3;
}

bool nw_pads_controller(void)
{
    return nw_pads.port >= 0;
}

bool nw_pads_had_controller(void)
{
    return true; /* the options for one always show */
}

const char *nw_pads_name(void)
{
    return nw_pads.port >= 0 ? "a controller" : "no controller";
}

static uint8_t nw_pads_trigger(bool pressed, uint16_t travel, int trigger_press)
{
    return !pressed ? 0 : !nw_pads.pressure || !travel ? 255 : travel >= (trigger_press * 0xFF + 50) / 100 ? (uint8_t)SDL_min(travel, 255) : 0;
}

bool nw_pads_read(NwVitaPad *pad, int trigger_press)
{
    static const struct {
        uint16_t ps3, ps2; /* the first word's buttons in the high byte */
    } map[] = {
        { PAD_CTRL_CROSS, NW_PAD_CROSS },         { PAD_CTRL_CIRCLE, NW_PAD_CIRCLE },       { PAD_CTRL_SQUARE, NW_PAD_SQUARE },
        { PAD_CTRL_TRIANGLE, NW_PAD_TRIANGLE },   { PAD_CTRL_L1, NW_PAD_L1 },               { PAD_CTRL_R1, NW_PAD_R1 },
        { PAD_CTRL_UP << 8, NW_PAD_UP },          { PAD_CTRL_DOWN << 8, NW_PAD_DOWN },      { PAD_CTRL_LEFT << 8, NW_PAD_LEFT },
        { PAD_CTRL_RIGHT << 8, NW_PAD_RIGHT },    { PAD_CTRL_START << 8, NW_PAD_START },    { PAD_CTRL_SELECT << 8, NW_PAD_SELECT },
        { PAD_CTRL_L3 << 8, NW_PAD_L3 },          { PAD_CTRL_R3 << 8, NW_PAD_R3 },
    };
    padData data;
    nw_pads_look();
    SDL_zero(data);
    if (nw_pads.port >= 0 && ioPadGetData((u32)nw_pads.port, &data) == 0 && data.len >= 8) { /* 0: as it was */
        const uint16_t held = (uint16_t)((data.button[2] & 0xFF) << 8 | (data.button[3] & 0xFF));
        NwVitaPad now = { .rx = (uint8_t)data.button[4], .ry = (uint8_t)data.button[5], .lx = (uint8_t)data.button[6],
                          .ly = (uint8_t)data.button[7] };
        for (size_t i = 0; i < SDL_arraysize(map); i++) {
            now.buttons |= held & map[i].ps3 ? map[i].ps2 : 0;
        }
        now.l2 = nw_pads_trigger(held & PAD_CTRL_L2, data.len >= 20 ? data.button[18] : 0, trigger_press);
        now.r2 = nw_pads_trigger(held & PAD_CTRL_R2, data.len >= 20 ? data.button[19] : 0, trigger_press);
        now.buttons |= (now.l2 ? NW_PAD_L2 : 0) | (now.r2 ? NW_PAD_R2 : 0);
        nw_pads.last = now;
    }
    *pad = nw_pads.port >= 0 ? nw_pads.last : (NwVitaPad){ .lx = 128, .ly = 128, .rx = 128, .ry = 128 };
    return true;
}

void nw_pads_rumble(uint8_t small, uint8_t big, int percent)
{
    if (nw_pads.port < 0) {
        return;
    }
    small = small && percent > 0;
    big = (uint8_t)(big * percent / 100);
    if (small != nw_pads.small || big != nw_pads.big) {
        padActParam act = { 0 };
        act.small_motor = small;
        act.large_motor = big;
        if (ioPadSetActDirect((u32)nw_pads.port, &act) == 0) {
            nw_pads.small = small;
            nw_pads.big = big;
        }
    }
}
