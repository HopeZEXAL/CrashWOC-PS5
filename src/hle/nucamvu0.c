#include <math.h>
#include <stddef.h>

#include "vu0.h"

#include "nu_port.h"
#include "port/wide.h"

static struct numtx_s nw_clip_vpc, nw_clip_sci;

/* xs scales clip x: nw_wide.k gives retail's 4:3 frustum under a wider view. */
#if !defined(NW_VU0_VECTOR) && !defined(NW_VU0_ALTIVEC)
static unsigned nw_clip_flags(const struct numtx_s *m, float x, float y, float z, float xs)
{
    float p[4];
    nw_vu0_xform(p, m, x, y, z, 1.0f);
    p[0] *= xs;
    float w = fabsf(p[3]);
    return (unsigned)(p[0] > w) | (unsigned)(p[0] < -w) << 1 | (unsigned)(p[1] > w) << 2 |
           (unsigned)(p[1] < -w) << 3 | (unsigned)(p[2] > w) << 4 | (unsigned)(p[2] < -w) << 5;
}
#endif

#ifdef NW_VU0_ALTIVEC
/* NuCameraClipTestExtents, the one caller, tests right after: the scissor's matrix is made when it is looked at. */
static const struct numtx_s *nw_clip_wm, *nw_clip_scissor;
#endif

void NuCameraInitClipTestVU0(struct numtx_s *vpc, struct numtx_s *scissor, struct numtx_s *wm)
{
    if (vpc) {
        if (wm) {
            nw_vu0_mtx_mul(&nw_clip_vpc, wm, vpc);
        } else {
            nw_clip_vpc = *vpc;
        }
    }
#ifdef NW_VU0_ALTIVEC
    if (scissor && wm) {
        nw_clip_wm = wm;
        nw_clip_scissor = scissor;
        return;
    }
#endif
    if (scissor) {
        if (wm) {
            nw_vu0_mtx_mul(&nw_clip_sci, wm, scissor);
        } else {
            nw_clip_sci = *scissor;
        }
    }
}

#ifdef NW_VU0_VECTOR
typedef int nw_i4 __attribute__((vector_size(16)));

/* The corners' flags by bits: the box is transformed as a corner and three edges, four corners at a time. */
static void nw_clip_box(const struct numtx_s *m, const struct nuvec_s *min, const struct nuvec_s *max, float wide,
                        unsigned *all, unsigned *any, unsigned *retail)
{
    static const nw_v4 ex = { 0, 1, 0, 1 }, ey = { 0, 0, 1, 1 };
    float p[4], dx[4], dy[4], dz[4];
    nw_vu0_xform(p, m, min->x, min->y, min->z, 1.0f);
    nw_vu0_rotate(dx, m, max->x - min->x, 0.0f, 0.0f);
    nw_vu0_rotate(dy, m, 0.0f, max->y - min->y, 0.0f);
    nw_vu0_rotate(dz, m, 0.0f, 0.0f, max->z - min->z);
    nw_i4 and4 = { -1, -1, -1, -1 }, or4 = { 0 }, wide4 = and4;
    for (int far = 0; far < 2; far++) {
        nw_v4 c[4];
        for (int i = 0; i < 4; i++) {
            c[i] = ex * dx[i] + ey * dy[i] + (p[i] + (far ? dz[i] : 0.0f));
        }
        nw_v4 w = (nw_v4)((nw_i4)c[3] & 0x7FFFFFFF), n = -w, x = c[0] * wide;
        nw_i4 yz = (nw_i4)(c[1] > w & 4) | (nw_i4)(c[1] < n & 8) | (nw_i4)(c[2] > w & 16) | (nw_i4)(c[2] < n & 32);
        nw_i4 f = yz | (nw_i4)(c[0] > w & 1) | (nw_i4)(c[0] < n & 2);
        and4 &= f;
        or4 |= f;
        wide4 &= yz | (nw_i4)(x > w & 1) | (nw_i4)(x < n & 2);
    }
    *all = (unsigned)(and4[0] & and4[1] & and4[2] & and4[3]);
    *any = (unsigned)(or4[0] | or4[1] | or4[2] | or4[3]);
    *retail = (unsigned)(wide4[0] & wide4[1] & wide4[2] & wide4[3]);
}

int NuCameraClipTestExtentsVU0(struct nuvec_s *min, struct nuvec_s *max)
{
    unsigned all, any, retail, unused;
    nw_clip_box(&nw_clip_vpc, min, max, nw_wide.k > 1.0f ? nw_wide.k : 1.0f, &all, &any, &retail);
    nw_wide_clip(retail == 0);
    if (all) {
        return (int)all; /* NuCameraClipTestExtents, the one caller, looks no further */
    }
    nw_clip_box(&nw_clip_sci, min, max, 1.0f, &unused, &any, &unused);
    return (int)(any << 8);
}
#elif defined(NW_VU0_ALTIVEC)
/* The corners' flags: vec_cmpb says of each of x, y, z whether it is over w (the top bit) or under -w (the next). */
typedef struct NwClipBox {
    __vector unsigned all, any, wide;
} NwClipBox;

static inline NwClipBox nw_clip_box(const struct numtx_s *m, nw_v4 lo, nw_v4 hi, nw_v4 wide)
{
    const float *p = (const float *)m;
    const nw_v4 zero = (nw_v4)vec_sl(vec_splat_u32(-1), vec_splat_u32(-1));
    const nw_v4 r0 = nw_v4_load(p, 16), r1 = nw_v4_load(p + 4, 16), r2 = nw_v4_load(p + 8, 16), r3 = nw_v4_load(p + 12, 16);
    const nw_v4 z0 = vec_madd(nw_v4_splat(lo, 2), r2, r3), z1 = vec_madd(nw_v4_splat(hi, 2), r2, r3);
    const nw_v4 y0 = nw_v4_splat(lo, 1), y1 = nw_v4_splat(hi, 1);
    const nw_v4 x0 = vec_madd(nw_v4_splat(lo, 0), r0, zero), x1 = vec_madd(nw_v4_splat(hi, 0), r0, zero);
    const nw_v4 yz[4] = { vec_madd(y0, r1, z0), vec_madd(y1, r1, z0), vec_madd(y0, r1, z1), vec_madd(y1, r1, z1) };
    NwClipBox b = { (__vector unsigned)vec_splat_s32(-1), vec_splat_u32(0), (__vector unsigned)vec_splat_s32(-1) };
    for (int i = 0; i < 4; i++) {
        const nw_v4 c0 = vec_add(yz[i], x0), c1 = vec_add(yz[i], x1);
        const nw_v4 w0 = vec_abs(nw_v4_splat(c0, 3)), w1 = vec_abs(nw_v4_splat(c1, 3));
        const __vector unsigned f0 = (__vector unsigned)vec_cmpb(c0, w0), f1 = (__vector unsigned)vec_cmpb(c1, w1);
        b.all = vec_and(b.all, vec_and(f0, f1));
        b.any = vec_or(b.any, vec_or(f0, f1));
        b.wide = vec_and(b.wide, vec_and((__vector unsigned)vec_cmpb(vec_madd(c0, wide, zero), w0),
                                         (__vector unsigned)vec_cmpb(vec_madd(c1, wide, zero), w1)));
    }
    return b;
}

/* As the scalar one's bits: x over, x under, y over and so on from bit 0. */
static inline unsigned nw_clip_bits(__vector unsigned v)
{
    unsigned f[4] __attribute__((aligned(16)));
    vec_st(v, 0, f);
    return (f[0] >> 31) | (f[0] >> 30 & 1) << 1 | (f[1] >> 31) << 2 | (f[1] >> 30 & 1) << 3 | (f[2] >> 31) << 4 | (f[2] >> 30 & 1) << 5;
}

int NuCameraClipTestExtentsVU0(struct nuvec_s *min, struct nuvec_s *max)
{
    static float widen[4] __attribute__((aligned(16))) = { 1.0f, 1.0f, 1.0f, 1.0f };
    const float k = nw_wide.k > 1.0f ? nw_wide.k : 1.0f;
    if (widen[0] != k) {
        widen[0] = k;
    }
    const nw_v4 lo = nw_v4_load(&min->x, 12), hi = nw_v4_load(&max->x, 12);
    const NwClipBox b = nw_clip_box(&nw_clip_vpc, lo, hi, vec_ld(0, widen));
    const unsigned all = nw_clip_bits(b.all);
    nw_wide_clip(nw_clip_bits(b.wide) == 0);
    if (all) {
        return (int)all;
    }
    if (nw_clip_wm) {
        nw_vu0_mtx_mul(&nw_clip_sci, nw_clip_wm, nw_clip_scissor);
        nw_clip_wm = NULL;
    }
    return (int)(nw_clip_bits(nw_clip_box(&nw_clip_sci, lo, hi, vec_ld(0, widen)).any) << 8);
}
#else
int NuCameraClipTestExtentsVU0(struct nuvec_s *min, struct nuvec_s *max)
{
    float hx = min->x + (max->x - min->x), hy = min->y + (max->y - min->y), hz = min->z + (max->z - min->z);
    unsigned all = 0x3F, any = 0, retail = 0x3F;
    for (int i = 0; i < 8; i++) {
        float x = i & 1 ? hx : min->x, y = i & 2 ? hy : min->y, z = i & 4 ? hz : min->z;
        if (i == 7) {
            x = max->x, y = max->y, z = max->z;
        }
        all &= nw_clip_flags(&nw_clip_vpc, x, y, z, 1.0f);
        any |= nw_clip_flags(&nw_clip_sci, x, y, z, 1.0f);
        retail &= nw_wide.k > 1.0f ? nw_clip_flags(&nw_clip_vpc, x, y, z, nw_wide.k) : all;
    }
    nw_wide_clip(retail == 0);
    return (int)(any << 8 | all);
}
#endif
