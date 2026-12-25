#include "skin.h"

#include <arm_neon.h>

static inline float32x4_t nw_skin_mul(const float m[16], float x, float y, float z)
{
    float32x4_t r = vmulq_n_f32(vld1q_f32(m), x);
    r = vmlaq_n_f32(r, vld1q_f32(m + 4), y);
    return vmlaq_n_f32(r, vld1q_f32(m + 8), z);
}

void nw_skin_run(NwSkinnedVertex *out, const NwVifSkin *skin, const float (*joints)[16], uint32_t njoints)
{
    for (uint32_t i = 0; i < skin->nverts; i++) {
        const NwVifSkinVertex *v = &skin->verts[i];
        __builtin_prefetch(v + 3);
        float32x4_t pos = vdupq_n_f32(0.0f);
        for (int k = 0; k < 8 && v->weight[k]; k++) {
            if (v->joint[k] < njoints) {
                const float *m = joints[v->joint[k]];
                float32x4_t p = vaddq_f32(nw_skin_mul(m, v->pos[0], v->pos[1], v->pos[2]), vld1q_f32(m + 12));
                pos = vmlaq_n_f32(pos, p, (float)v->weight[k] * (1.0f / 32768.0f));
            }
        }
        const float *n = joints[v->nrmjoint < njoints ? v->nrmjoint : 0];
        vst1q_f32(out[i].pos, pos);
        vst1q_f32(out[i].nrm, nw_skin_mul(n, v->nrm[0], v->nrm[1], v->nrm[2]));
    }
}
