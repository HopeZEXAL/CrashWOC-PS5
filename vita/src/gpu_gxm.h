#ifndef NUWORLD_VITA_GPU_GXM_H
#define NUWORLD_VITA_GPU_GXM_H

#include <stdbool.h>

#include "shaders.h"

/* Takes the screen over; shaders stays. */
bool nv_gxm_init(const NvShaders *shaders);
/* Waits until nothing is drawn or shown any more, for the text screen (screen.h). */
void nv_gxm_stop(void);
/* A test build's line for the log, over drawn frames. */
void nv_gxm_took(char *text, size_t size, unsigned drawn);
/* The picture's size from the next frame, one of those the display can stretch over the screen: 0 960x544, 1 720x408,
 * 2 640x368. */
#define NV_SIZES 3
void nv_gxm_set_size(int size);
int nv_gxm_width(void);
int nv_gxm_height(void);

#ifdef NV_EMULATOR_SHADERS
/* A build for an emulator, which has no shader compiler: other people's compiled shaders, not in this repository. */
#include "emulator_shaders.h"
#else
#define NV_NAME_POS "aPos"
#define NV_NAME_TEX "aTex"
#define NV_NAME_COL "aCol"
#define NV_NAME_LV "uLv"
#define NV_NAME_SAMPLER "uTex"
#define NV_NAME_REF "uRef"
#define NV_CLIP_COMPONENTS 4
#define nv_test_fragment(context, program) (void)0
#define nv_test_vertex(program, u, lv, uvoff) (void)0
#define nv_test_clip(v, n) (void)0
#endif

#endif
