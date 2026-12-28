/* Text on the Vita's screen, without a renderer: a framebuffer and SDL's 8x8 font at twice its size. */
#ifndef NUWORLD_VITA_SCREEN_H
#define NUWORLD_VITA_SCREEN_H

#include <stdbool.h>
#include <stdint.h>

#define NW_SCREEN_COLS 58
#define NW_SCREEN_ROWS 26

#define NW_SCREEN_WHITE 0xFFF0F0F0u /* ABGR */
#define NW_SCREEN_GREY 0xFFA0A0A0u
#define NW_SCREEN_ORANGE 0xFF30A0FFu
#define NW_SCREEN_GREEN 0xFF70E080u
#define NW_SCREEN_RED 0xFF6060FFu

/* Only its memory: what the console shows while a title starts stays until nw_screen_show. */
bool nw_screen_init(void);
/* Draws to the back buffer; nw_screen_show shows it. */
void nw_screen_clear(void);
void nw_screen_print(int row, uint32_t colour, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
void nw_screen_show(void);
bool nw_screen_shown(void);

#endif
