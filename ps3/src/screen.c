/* The text screen (vita/src/screen.h) on the PS3: a picture in the main memory and SDL's 8x8 font at twice its size. */
#include "screen.h"

#include <stdarg.h>

#include <SDL3/SDL.h>

#include "SDL_render_debug_font.h"
#include "gpu.h"
#include "gpu_rsx.h"

#define NW_SCREEN_LINE 20
#define NW_SCREEN_X ((NV_WIDTH - NW_SCREEN_COLS * 16) / 2)
#define NW_SCREEN_Y ((NV_HEIGHT - NW_SCREEN_ROWS * NW_SCREEN_LINE) / 2)
#define NW_SCREEN_BACK 0xFF101828u

static uint32_t *nw_screen;
static bool nw_screen_open, nw_screen_up;

bool nw_screen_init(void)
{
    return nw_screen_open = nv_rsx_open();
}

void nw_screen_clear(void)
{
    nw_screen = nw_screen_open ? nv_rsx_picture() : NULL;
    for (int i = 0; nw_screen && i < NV_WIDTH * NV_HEIGHT; i++) {
        nw_screen[i] = NW_SCREEN_BACK;
    }
}

static void nw_screen_glyph(int x, int y, uint32_t argb, unsigned char c)
{
    if (c <= ' ' || c > '~') {
        return;
    }
    const unsigned char *rows = &SDL_RenderDebugTextFontData[(c - 33) * 8];
    for (int gy = 0; gy < 16; gy++) {
        uint32_t *out = nw_screen + (y + gy) * NV_WIDTH + x;
        for (int gx = 0; gx < 16; gx++) {
            if (rows[gy / 2] >> (gx / 2) & 1) {
                out[gx] = argb;
            }
        }
    }
}

void nw_screen_print(int row, uint32_t colour, const char *fmt, ...)
{
    char text[NW_SCREEN_COLS + 1];
    const uint32_t argb = (colour & 0xFF00FF00u) | (colour & 0xFF) << 16 | (colour >> 16 & 0xFF);
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (!nw_screen || row < 0 || row >= NW_SCREEN_ROWS) {
        return;
    }
    for (int i = 0; text[i]; i++) {
        nw_screen_glyph(NW_SCREEN_X + i * 16, NW_SCREEN_Y + row * NW_SCREEN_LINE, argb, (unsigned char)text[i]);
    }
}

void nw_screen_show(void)
{
    if (nw_screen) {
        nv_rsx_show();
        nw_screen = NULL;
        nw_screen_up = true;
    }
}

bool nw_screen_shown(void)
{
    return nw_screen_up;
}

void nw_screen_again(void)
{
    static const char turning[] = "|/-\\";
    static uint64_t at;
    static unsigned step;
    const uint64_t now = SDL_GetTicks();
    if (!nw_screen_open || nw_screen || now - at < 100) {
        return;
    }
    at = now;
    /* The corner's mark turns: what does not turn hangs. */
    nw_screen = nv_rsx_picture();
    const int x = NW_SCREEN_X + (NW_SCREEN_COLS - 1) * 16;
    for (int y = 0; y < 16; y++) {
        for (int i = 0; i < 16; i++) {
            nw_screen[(NW_SCREEN_Y + y) * NV_WIDTH + x + i] = NW_SCREEN_BACK;
        }
    }
    nw_screen_glyph(x, NW_SCREEN_Y, 0xFFC0C0C0u, (unsigned char)turning[step++ % 4]);
    nv_rsx_show();
    nw_screen = NULL;
}
