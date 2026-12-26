/* Draws NwPackets (gfx/packet.h) with vita/src/gpu.h, in place of src/gfx/backend.c. */
#ifndef NUWORLD_VITA_RENDER_H
#define NUWORLD_VITA_RENDER_H

#include <stdbool.h>
#include <stdint.h>

#include "gfx/packet.h"

typedef struct NvStats {
    uint32_t draws, tris, skin_verts, dropped;
    uint32_t cpu_us;  /* making the draws */
    uint32_t wait_us; /* for the GPU, before that */
} NvStats;

bool nv_render_init(void);
/* The newest packet when it is a new one: true once it is drawn and shown. */
bool nv_render_frame(void);
/* The packet drawn last; NULL before one. */
const NwPacket *nv_render_packet(void);
NvStats nv_render_stats(void);

#endif
