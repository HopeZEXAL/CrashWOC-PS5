/* Bone skinning on the CPU: the Vita's GPU has none of the PS2's vector units to emulate. */
#ifndef NUWORLD_VITA_SKIN_H
#define NUWORLD_VITA_SKIN_H

#include <stdint.h>

#include "gfx/vif.h"

typedef struct NwSkinnedVertex {
    float pos[4], nrm[4];
} NwSkinnedVertex;

/* joints: row-major, row vectors. Blend shapes are left out. */
void nw_skin_run(NwSkinnedVertex *out, const NwVifSkin *skin, const float (*joints)[16], uint32_t njoints);

#endif
