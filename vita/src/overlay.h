/* The frame rate over the game's picture. */
#ifndef NUWORLD_VITA_OVERLAY_H
#define NUWORLD_VITA_OVERLAY_H

void nv_overlay_toggle(void);
/* Shows text for two seconds, whether the frame rate is on or not. */
void nv_overlay_say(const char *text);
/* Between nv_gpu_begin and nv_gpu_end; text NULL when it is off. */
void nv_overlay_text(const char *text);
void nv_overlay_draw(void);

#endif
