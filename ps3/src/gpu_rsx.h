/* The PS3's video output, for the text screen (screen.c) and then for the renderer (vita/src/gpu.h). */
#ifndef NUWORLD_PS3_GPU_RSX_H
#define NUWORLD_PS3_GPU_RSX_H

#include <stdbool.h>
#include <stdint.h>

/* The first thing the title does; false: why is in nv_rsx_error. */
bool nv_rsx_open(void);
const char *nv_rsx_error(void);
/* A picture of NV_WIDTH x NV_HEIGHT to write (ARGB), shown by nv_rsx_show. Only while the renderer draws no frame. */
uint32_t *nv_rsx_picture(void);
void nv_rsx_show(void);
/* What the television gets. */
const char *nv_rsx_mode(void);
/* The graphics memory left, in bytes. */
uint32_t nv_rsx_free(void);

#endif
