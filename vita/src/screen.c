#include "screen.h"

#include <stdarg.h>

#include <SDL3/SDL.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>

#include "SDL_render_debug_font.h"

#define NW_SCREEN_W 960
#define NW_SCREEN_H 544
#define NW_SCREEN_BYTES (NW_SCREEN_W * NW_SCREEN_H * 4)
#define NW_SCREEN_X 16
#define NW_SCREEN_Y 12
#define NW_SCREEN_LINE 20
#define NW_SCREEN_BACK 0xFF281810u

static uint32_t *nw_screen[2];
static int nw_screen_back;
static bool nw_screen_up;

bool nw_screen_init(void)
{
    /* CDRAM blocks come in 256 KB. */
    SceSize size = (2 * NW_SCREEN_BYTES + 0x3FFFF) & ~0x3FFFFu;
    SceUID block = sceKernelAllocMemBlock("nw_screen", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size, NULL);
    void *base = NULL;
    if (block < 0 || sceKernelGetMemBlockBase(block, &base) < 0) {
        return false;
    }
    nw_screen[0] = base;
    nw_screen[1] = nw_screen[0] + NW_SCREEN_W * NW_SCREEN_H;
    return true;
}

void nw_screen_clear(void)
{
    uint32_t *p = nw_screen[nw_screen_back];
    for (int i = 0; p && i < NW_SCREEN_W * NW_SCREEN_H; i++) {
        p[i] = NW_SCREEN_BACK;
    }
}

static void nw_screen_glyph(int x, int y, uint32_t colour, unsigned char c)
{
    if (c <= ' ' || c > '~') {
        return;
    }
    const unsigned char *rows = &SDL_RenderDebugTextFontData[(c - 33) * 8];
    for (int gy = 0; gy < 16; gy++) {
        uint32_t *out = nw_screen[nw_screen_back] + (y + gy) * NW_SCREEN_W + x;
        for (int gx = 0; gx < 16; gx++) {
            if (rows[gy / 2] >> (gx / 2) & 1) {
                out[gx] = colour;
            }
        }
    }
}

void nw_screen_print(int row, uint32_t colour, const char *fmt, ...)
{
    char text[NW_SCREEN_COLS + 1];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (!nw_screen[0] || row < 0 || row >= NW_SCREEN_ROWS) {
        return;
    }
    for (int i = 0; text[i]; i++) {
        nw_screen_glyph(NW_SCREEN_X + i * 16, NW_SCREEN_Y + row * NW_SCREEN_LINE, colour, (unsigned char)text[i]);
    }
}

void nw_screen_show(void)
{
    if (!nw_screen[0]) {
        return;
    }
    SceDisplayFrameBuf fb = { .size = sizeof(fb),
                              .base = nw_screen[nw_screen_back],
                              .pitch = NW_SCREEN_W,
                              .pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,
                              .width = NW_SCREEN_W,
                              .height = NW_SCREEN_H };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitSetFrameBuf();
    nw_screen_back ^= 1;
    nw_screen_up = true;
}

bool nw_screen_shown(void)
{
    return nw_screen_up;
}
