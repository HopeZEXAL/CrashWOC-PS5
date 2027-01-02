/* What the Vita's renderer needs of a GPU: sceGxm on the console (gpu_gxm.c), the PS3's RSX (ps3/src/gpu_rsx.c), OpenGL on
 * a PC to look at it (vita/tools/gpu_gl.c). Clip space is OpenGL's; one thread. */
#ifndef NUWORLD_VITA_GPU_H
#define NUWORLD_VITA_GPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx/mtl.h"
#include "gfx/tex.h"

#ifdef __PS3__
#define NV_WIDTH 1280
#define NV_HEIGHT 720
#else
#define NV_WIDTH 960
#define NV_HEIGHT 544
#endif

/* Already in clip space. */
typedef struct NvVertex {
    float pos[4];
    float uv[2];
    uint8_t col[4];
} NvVertex;

typedef enum NvTest { NV_TEST_NONE, NV_TEST_PASS, NV_TEST_FAIL } NvTest; /* alpha >= ref, alpha < ref */

/* NV_FOG_MIX: colour x the table's factor + its colour; NV_FOG_DIM: the factor alone, for draws that add or subtract. */
typedef enum NvFog { NV_FOG_NONE, NV_FOG_MIX, NV_FOG_DIM } NvFog;

/* The frame starts at none; NV_STENCIL_IN draws where more was counted in than out, NV_STENCIL_AT where NvState.at was
 * counted; NV_STENCIL_ONCE draws where none was, and counts itself, NV_STENCIL_AGAIN once more where
 * that was; NV_STENCIL_CLEAR takes it back to none. */
typedef enum NvStencil {
    NV_STENCIL_NONE,
    NV_STENCIL_MORE,
    NV_STENCIL_LESS,
    NV_STENCIL_IN,
    NV_STENCIL_AT,
    NV_STENCIL_ONCE,
    NV_STENCIL_AGAIN,
    NV_STENCIL_CLEAR,
} NvStencil;

typedef struct NvState {
    bool depth_only; /* no colour, and no shading for it */
    bool blend, zwrite, zalways, alpha_write;
    NwMtlBlend mode; /* as_colour: the shader writes the alpha as the colour */
    bool twice;      /* the blend is 2 x source x destination instead of mode */
    NvStencil stencil;
    uint8_t at;
    NvTest test;
    NvFog fog;
    bool fog_far; /* the fog of the farthest depth, not of its own */
    float ref;
    unsigned tex; /* 0 none */
    bool glass;   /* tex is nv_gpu_frame_copy's, read at the pixel itself moved by the texcoords; the fog (NV_FOG_MIX) is in it */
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
/* tex, made from t, under clut's colours: it shares tex's texels, so it goes before tex does. */
unsigned nv_gpu_texture_recoloured(unsigned tex, const NwTex *t, const NwTex *clut);
/* The GPU has to be done with them: nv_gpu_idle first. */
void nv_gpu_buffer_free(unsigned buffer);
void nv_gpu_texture_free(unsigned tex);
void nv_gpu_idle(void);
/* Between frames: keeps the last one as a texture until the next call; 0 when it cannot, or keep is false. */
unsigned nv_gpu_keep(bool keep);
/* The frame as it is now, for NvState.glass, until the next call; 0: this cannot. */
unsigned nv_gpu_frame_copy(void);

/* The first waits for the GPU to be done with an earlier frame: that long, in microseconds, since the last call. */
uint32_t nv_gpu_waited_us(void);
void nv_gpu_begin(void);
void nv_gpu_end(void);
/* The frame's fog by GS depth, 0 to zmax (farther is less); past it the last entry. Before the first fogged draw.
 * coloured: the factor is the second row's rgb, not the first's alpha, and below zero where its alpha is 0. */
#define NV_FOG_SIZE 512
void nv_gpu_fog(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, bool coloured);
/* Instead of the frame's fog, darkness but for a light: colour x min(the first's alpha x (light[0] + light[1] x r), 255 / 128),
 * r from 0 at the light's middle to 1 at its rim and past it. at: the middle's x and y in pixels, 1 / its radii.
 * false: this cannot. */
bool nv_gpu_dark(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, const float at[4], const float light[2]);
/* This frame's vertices, NULL when the frame's memory is full; written, in order and not read, before they are drawn. */
NvVertex *nv_gpu_verts(uint32_t n);
/* Gives back the end of the last nv_gpu_verts: only used of it are. */
void nv_gpu_verts_used(const NvVertex *v, uint32_t used);
/* How many things of this size a frame still has room for, 64000 at most. */
uint32_t nv_gpu_room(size_t size);
/* This frame's copy of an index list, 0 when there is no memory. */
unsigned nv_gpu_frame_indices(const uint32_t *idx, uint32_t n);
/* NwVifVertex: position x lv, texcoords (tex + uvoff) / 4096. */
void nv_gpu_draw_mesh(const NvState *s, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx,
                      uint32_t nidx);
/* The lights of a draw the GPU lights itself, in the object's space; colours in GS units / 255. */
typedef struct NvLight {
    float dir[3][4]; /* x, y, z of the three lights by column */
    float ambient[4];
    float col[3][4];
    float diffuse[4];
    float own[4]; /* LIT: how much of the vertex colour stays, how much is lit */
} NvLight;

/* A skin's vertex but for its position, which is in a buffer of its own (three floats). */
typedef struct NvSkinVertex {
    float nrm[3];
    float uv[2];
    uint16_t weight[4]; /* three, 32768 = 1.0 */
    uint8_t joint[4];   /* theirs, and the normal's */
} NvSkinVertex;

#define NV_JOINTS 64
/* Whether nv_gpu_draw_lit and _skin work. */
bool nv_gpu_lights(void);
/* This frame's copy of data; 0 when there is no memory. */
unsigned nv_gpu_frame_data(const void *data, size_t size);
/* NwVifVertex with its normal. uvoff in 1 / 4096. */
void nv_gpu_draw_lit(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned verts,
                     unsigned idx, uint32_t nidx);
/* joints: NV_JOINTS x 3 rows (x, y, z of p x joint) of four floats, for column vectors. uvoff in whole textures. */
void nv_gpu_draw_skin(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned pos,
                      unsigned verts, unsigned joints, unsigned idx, uint32_t nidx);
/* One colour and a texture by the normal: the shine on metal, and glass. Where it lies on a draw_lit's or draw_skin's surface
 * it is at the same depth to the last bit, which the processor's own sums are not. */
typedef struct NvShine {
    float u[4], v[4]; /* the normal x these */
    float col[4];     /* 0 to 1 */
} NvShine;

/* Whether nv_gpu_draw_shine works. */
bool nv_gpu_shines(void);
/* joints 0: verts are NwVifVertex and pos is not read; else as nv_gpu_draw_skin. uvoff in whole textures. */
void nv_gpu_draw_shine(const NvState *s, const NvShine *l, const float lv[16], const float uvoff[2], unsigned pos,
                       unsigned verts, unsigned joints, unsigned idx, uint32_t nidx);
/* A particle as its set holds it (NwPtl): place, birth, way, how fast it ages. */
typedef struct NvParticles {
    unsigned table; /* nv_gpu_frame_data's: NV_PARTICLE_STEPS x three of four floats, as the shader says */
    unsigned data;  /* nv_gpu_frame_data's: count particles */
    uint32_t count;
    float gravity, time;
    float uv[4][2];
} NvParticles;

#define NV_PARTICLE_STEPS 64
/* Whether nv_gpu_draw_particles works. */
bool nv_gpu_particles(void);
void nv_gpu_draw_particles(const NvState *s, const float lv[16], const NvParticles *l);
/* What comes after the first, blended and without depth to write, is drawn at half the size in both ways, behind what the frame
 * has so far; the first is false where this cannot. The second gives it as a texture, whose alpha is how much of the frame still
 * shows through, and v of its top and bottom. */
bool nv_gpu_half_begin(void);
unsigned nv_gpu_half_end(float v[2]);
/* The moving water of a mesh of NwVifVertex: the texcoords from the place on the screen and the wave. */
typedef struct NvWater {
    float by[2], from[2], most[2], share, share_v; /* share_v: share, but where the draw is glass */
    float col[4]; /* 0 to 1 */
} NvWater;

/* Whether nv_gpu_draw_water works. */
bool nv_gpu_water(void);
/* wave: nv_gpu_frame_data's, 32 of four floats: the texcoords' two, none, the height. */
void nv_gpu_draw_water(const NvState *s, const NvWater *l, const float lv[16], unsigned wave, unsigned verts, unsigned idx,
                       uint32_t nidx);
/* NV_ORDER: triangles in the vertices' order; NV_QUADS: four corners each, 0 1 2 1 3 2. */
#define NV_ORDER 0u
#define NV_QUADS 1u
void nv_gpu_draw(const NvState *s, const NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx);

#endif
