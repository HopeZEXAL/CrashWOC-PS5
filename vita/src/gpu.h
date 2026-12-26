/* What the Vita's renderer needs of a GPU: sceGxm on the console (gpu_gxm.c), OpenGL on a PC to look at it (vita/tools/
 * gpu_gl.c). Clip space is OpenGL's; one thread. */
#ifndef NUWORLD_VITA_GPU_H
#define NUWORLD_VITA_GPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx/mtl.h"
#include "gfx/tex.h"

#define NV_WIDTH 960
#define NV_HEIGHT 544

/* Already in clip space. */
typedef struct NvVertex {
    float pos[4];
    float uv[2];
    uint8_t col[4];
} NvVertex;

typedef enum NvTest { NV_TEST_NONE, NV_TEST_PASS, NV_TEST_FAIL } NvTest; /* alpha >= ref, alpha < ref */

/* NV_FOG_MIX: colour x the table's factor + its colour; NV_FOG_DIM: the factor alone, for draws that add or subtract. */
typedef enum NvFog { NV_FOG_NONE, NV_FOG_MIX, NV_FOG_DIM } NvFog;

typedef struct NvState {
    bool depth_only; /* no colour, and no shading for it */
    bool blend, zwrite, zalways, alpha_write;
    NwMtlBlend mode; /* as_colour: the shader writes the alpha as the colour */
    bool twice;      /* the blend is 2 x source x destination instead of mode */
    NvTest test;
    NvFog fog;
    float ref;
    unsigned tex; /* 0 none */
    bool clamp_u, clamp_v, linear;
    int scissor[4]; /* x0, y0, x1, y1 in pixels, inclusive */
    float scale[4]; /* on the vertex colour */
} NvState;

bool nv_gpu_init(void);
/* Static memory the GPU reads; 0 when there is none left. */
unsigned nv_gpu_buffer(const void *data, size_t size);
/* 32-bit indices, kept in 16 bits when nverts allows it. */
unsigned nv_gpu_indices(const uint32_t *idx, uint32_t n, uint32_t nverts);
/* clut NULL: the texture's own. */
unsigned nv_gpu_texture(const NwTex *t, const NwTex *clut);
/* The GPU has to be done with them: nv_gpu_idle first. */
void nv_gpu_buffer_free(unsigned buffer);
void nv_gpu_texture_free(unsigned tex);
void nv_gpu_idle(void);

void nv_gpu_begin(void);
void nv_gpu_end(void);
/* The frame's fog by GS depth, 0 to zmax (farther is less); past it the last entry. Before the first fogged draw.
 * coloured: the factor is the second row's rgb, not the first's alpha. */
#define NV_FOG_SIZE 512
void nv_gpu_fog(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, bool coloured);
/* This frame's vertices, NULL when the frame's memory is full; written, in order and not read, before they are drawn. */
NvVertex *nv_gpu_verts(uint32_t n);
/* This frame's copy of an index list, 0 when there is no memory. */
unsigned nv_gpu_frame_indices(const uint32_t *idx, uint32_t n);
/* NwVifVertex: position x lv, texcoords (tex + uvoff) / 4096. */
void nv_gpu_draw_mesh(const NvState *s, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx,
                      uint32_t nidx);
/* NV_ORDER: triangles in the vertices' order; NV_QUADS: four corners each, 0 1 2 1 3 2. */
#define NV_ORDER 0u
#define NV_QUADS 1u
void nv_gpu_draw(const NvState *s, const NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx);

#endif
