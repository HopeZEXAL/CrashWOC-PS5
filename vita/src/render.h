/* Draws NwPackets (gfx/packet.h) with vita/src/gpu.h, in place of src/gfx/backend.c. */
#ifndef NUWORLD_VITA_RENDER_H
#define NUWORLD_VITA_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#include "gfx/packet.h"

/* Where the time to make the draws goes. */
enum { NV_TIME_MESHES, NV_TIME_SKINS, NV_TIME_PARTICLES, NV_TIME_VERTS, NV_TIMES };

typedef struct NvStats {
    uint32_t draws, tris, skin_verts, dropped;
    uint32_t copies;  /* of the frame, for the glass */
    uint32_t cpu_us;  /* making the draws */
    uint32_t gpu_us;  /* of cpu_us: waiting for the GPU to be done with an earlier frame */
    uint32_t wait_us; /* for the GPU, before that */
    uint32_t ns[NV_TIMES];
} NvStats;

bool nv_render_init(void);
/* The newest packet when it is a new one: true once it is drawn and shown. */
bool nv_render_frame(void);
/* The packet drawn last; NULL before one. */
const NwPacket *nv_render_packet(void);
NvStats nv_render_stats(void);

#endif
