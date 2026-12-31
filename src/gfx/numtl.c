/* nu3d/numtl override (port/units.toml): material state kept for the renderer instead of retail's DMA packet. */
#include <string.h>

#include "gfx/rndr.h"
#include "nu3d/numtl.h"
#include "nu3d/nustream.h"
#include "nu3d/nutex.h"
#include "port/le.h"

extern struct nutexslot_s *tinfo;
#define TexList tinfo
extern int numtl_force_mipmap;
extern int sys_mm_k;
extern int sys_mm_l;
extern struct rndrstream_s *rndrstream_mtl_sort;

_Static_assert(sizeof(NwStateBlock) <= sizeof(((struct numtl_s *)0)->sbdata), "the state block fits sbdata");

/* keep leaves the VU 0x14-0x15 words (NuMtlAnimate's offset); the row is zeroed either way, as retail's STROW. */
int CreateStateBlock(struct numtl_s *mtl, int keep)
{
    NwStateBlock *sb = (NwStateBlock *)mtl->sbdata;
    uint32_t attrib[2];
    nw_le_copy(attrib, &mtl->attrib, sizeof(attrib), 4); /* kept as the file has it (NW_LE_RECORD) */
    int k = numtl_force_mipmap ? sys_mm_k : mtl->K;
    int l = numtl_force_mipmap ? sys_mm_l : mtl->L;
    uint32_t levels = mtl->tid > 0 ? TexList[mtl->tid - 1].ps2tex.mipcount : 0;
    sb->gs = nw_mtl_state(attrib, (int16_t)k, (uint8_t)l, levels);
    sb->diffuse[0] = mtl->diffuse.r * 128.0f;
    sb->diffuse[1] = mtl->diffuse.g * 128.0f;
    sb->diffuse[2] = mtl->diffuse.b * 128.0f;
    sb->diffuse[3] = mtl->alpha * 128.0f;
    if (!keep) {
        memset(sb->vuattr, 0, 8 * sizeof(uint32_t));
    }
    memset(sb->vuattr + 8, 0, 5 * sizeof(uint32_t));
    mtl->vuattr.u32 = sb->vuattr;
    return 1;
}

const NwStateBlock *nw_rndr_state(const struct numtl_s *mtl)
{
    return (const NwStateBlock *)mtl->sbdata;
}

void NuMtlBuildRenderList(void)
{
    /* Of a level's hundreds of materials a scene uses some, and the reset of an unused one's stream changes nothing. */
    uint32_t left = nw_rndr_mtls_used;
    for (struct numtl_s *mtl = left ? NuMtlIterate(1) : NULL; mtl && left; mtl = mtl->snext) {
        __builtin_prefetch(&mtl->snext->rs);
        __builtin_prefetch(&mtl->snext->snext);
        if (!mtl->rs.t_base.voidptr) {
            continue;
        }
        nw_rndr_splice(rndrstream_mtl_sort, &mtl->rs);
        NuRndrStreamResetStream(&mtl->rs, 1);
        mtl->rs.mtl = mtl;
        left--;
    }
    nw_rndr_mtls_used = 0;
}
