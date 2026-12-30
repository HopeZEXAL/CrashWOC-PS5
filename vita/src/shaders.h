/* The renderer's Cg, compiled on the console by its own libshacccg.suprx (vita/src/shaders.c), and kept as .gxp files. */
#ifndef NUWORLD_VITA_SHADERS_H
#define NUWORLD_VITA_SHADERS_H

#include <stdbool.h>

#include <psp2/gxm.h>

/* From NV_VS_NEEDED on the renderer can do without: vs is NULL when they do not compile. So is fs for NV_FX_DARK. */
enum { NV_VS_MESH, NV_VS_CLIP, NV_VS_NEEDED, NV_VS_LIT = NV_VS_NEEDED, NV_VS_SKIN, NV_VS_PARTICLE, NV_VS_WATER, NV_VS_COUNT };

/* A fragment program: textured, the alpha test, and what happens to the colour. */
enum { NV_FX_NONE, NV_FX_MIX, NV_FX_DIM, NV_FX_MIX_COLOURED, NV_FX_DIM_COLOURED, NV_FX_ALPHA, NV_FX_DARK, NV_FX_COUNT };
#define NV_FS_COUNT (2 * 3 * NV_FX_COUNT)
#define NV_FS(tex, test, fx) (((tex) * 3 + (test)) * NV_FX_COUNT + (fx))

typedef struct NvShaders {
    const SceGxmProgram *vs[NV_VS_COUNT], *fs[NV_FS_COUNT];
} NvShaders;

/* dir: where the .gxp files are kept, with a slash. progress: before each one that has to be compiled. false: error says
 * why, for the screen. Needs a stack of a few MB. */
bool nv_shaders_load(NvShaders *out, const char *dir, void (*progress)(int done, int total), char *error, int size);

#endif
