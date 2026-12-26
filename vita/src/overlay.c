#include "overlay.h"

#include <string.h>

#include <SDL3/SDL.h>

#include "SDL_render_debug_font.h"
#include "gpu.h"

static struct {
    bool on;
    char text[128], said[64];
    Uint64 until;
    unsigned font;
} nv_overlay;

void nv_overlay_toggle(void)
{
    nv_overlay.on = !nv_overlay.on;
}

void nv_overlay_say(const char *text)
{
    SDL_strlcpy(nv_overlay.said, text, sizeof(nv_overlay.said));
    nv_overlay.until = SDL_GetTicks() + 2000;
}

void nv_overlay_text(const char *text)
{
    SDL_strlcpy(nv_overlay.text, text, sizeof(nv_overlay.text));
}

/* 16 x 8 letters of 8 x 8, from ' '. */
static unsigned nv_overlay_font(void)
{
    static uint8_t texels[128 * 64];
    static NwTex t = { .tcc = true, .ncolours = 2, .nlevels = 1, .levels = { { 128, 64, texels } } };
    memset(t.clut[1], 0x80, 4);
    for (int c = 1; c < 95; c++) {
        const unsigned char *rows = &SDL_RenderDebugTextFontData[(c - 1) * 8];
        for (int y = 0; y < 8; y++) {
            for (int x = 0; x < 8; x++) {
                texels[(c / 16 * 8 + y) * 128 + c % 16 * 8 + x] = rows[y] >> x & 1;
            }
        }
    }
    return nv_gpu_texture(&t, NULL);
}

void nv_overlay_draw(void)
{
    const bool said = SDL_GetTicks() < nv_overlay.until;
    const char *text = said ? nv_overlay.said : nv_overlay.text;
    uint32_t n = (uint32_t)strlen(text);
    if ((!nv_overlay.on && !said) || !n) {
        return;
    }
    if (!nv_overlay.font && !(nv_overlay.font = nv_overlay_font())) {
        return;
    }
    NvVertex *v = nv_gpu_verts(n * 4);
    if (!v) {
        return;
    }
    const float w = 16.0f / NV_WIDTH * 2.0f, h = 16.0f / NV_HEIGHT * 2.0f, x0 = -1.0f + w, y0 = 1.0f - h;
    for (uint32_t i = 0; i < n; i++) {
        int c = SDL_clamp(text[i] - ' ', 0, 94);
        for (int k = 0; k < 4; k++) {
            NvVertex o = { { x0 + w * (float)((int)i + (k & 1)), y0 - h * (float)(k >> 1), -1.0f, 1.0f },
                           { (float)(c % 16 + (k & 1)) / 16.0f, (float)(c / 16 + (k >> 1)) / 8.0f },
                           { 255, 230, 120, 255 } };
            v[i * 4 + (uint32_t)k] = o;
        }
    }
    const NvState s = { .zalways = true, .test = NV_TEST_PASS, .ref = 0.5f, .tex = nv_overlay.font, .clamp_u = true,
                        .clamp_v = true, .scissor = { 0, 0, NV_WIDTH - 1, NV_HEIGHT - 1 },
                        .scale = { 2.0f, 2.0f, 2.0f, 2.0f } };
    nv_gpu_draw(&s, v, n * 4, NV_QUADS, n * 6);
}
