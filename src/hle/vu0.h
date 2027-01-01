#ifndef NUWORLD_HLE_VU0_H
#define NUWORLD_HLE_VU0_H

#include <stdint.h>
#include <string.h>

#include "numath/numathtypes.h"

#if defined(NW_NATIVE_FLOAT) && defined(__clang__) && !defined(NW_VU0_SCALAR)
#define NW_VU0_VECTOR 1
typedef float nw_v4 __attribute__((vector_size(16)));

static inline nw_v4 nw_v4_load(const float *p)
{
    nw_v4 v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline nw_v4 nw_vu0_row(const struct numtx_s *m, int row)
{
    return nw_v4_load((const float *)m + row * 4);
}

static inline void nw_vu0_xform(float d[4], const struct numtx_s *m, float x, float y, float z, float w)
{
    nw_v4 r = nw_vu0_row(m, 0) * x + nw_vu0_row(m, 1) * y + nw_vu0_row(m, 2) * z + nw_vu0_row(m, 3) * w;
    memcpy(d, &r, sizeof(r));
}

static inline void nw_vu0_rotate(float d[4], const struct numtx_s *m, float x, float y, float z)
{
    nw_v4 r = nw_vu0_row(m, 0) * x + nw_vu0_row(m, 1) * y + nw_vu0_row(m, 2) * z;
    memcpy(d, &r, sizeof(r));
}

static inline void nw_vu0_mtx_mul(struct numtx_s *dst, const struct numtx_s *a, const struct numtx_s *b)
{
    const float (*ra)[4] = (const float (*)[4])a;
    nw_v4 b0 = nw_vu0_row(b, 0), b1 = nw_vu0_row(b, 1), b2 = nw_vu0_row(b, 2), b3 = nw_vu0_row(b, 3), t[4];
    for (int i = 0; i < 4; i++) {
        t[i] = b0 * ra[i][0] + b1 * ra[i][1] + b2 * ra[i][2] + b3 * ra[i][3];
    }
    memcpy(dst, t, sizeof(t));
}
#else
#if defined(__ALTIVEC__) && defined(__BIG_ENDIAN__) && defined(NW_NATIVE_FLOAT) && !defined(NW_VU0_SCALAR)
/* The PS3: its processor does four at once as fast as one, and waits some 40 cycles for a float that went from one of its
 * halves to the other through the memory, so these take everything from there themselves. */
#define NW_VU0_ALTIVEC 1
#include <altivec.h>
#undef vector
#undef pixel
#undef bool
#define bool _Bool

typedef __vector float nw_v4;

/* GCC 13 makes vec_splat of a float a trip through the memory for the Cell; this it knows for the one instruction. */
#define nw_v4_splat(v, i) \
    vec_perm(v, v, (__vector unsigned char){ (i) * 4, (i) * 4 + 1, (i) * 4 + 2, (i) * 4 + 3, (i) * 4, (i) * 4 + 1, (i) * 4 + 2, \
                                             (i) * 4 + 3, (i) * 4, (i) * 4 + 1, (i) * 4 + 2, (i) * 4 + 3, (i) * 4, (i) * 4 + 1, \
                                             (i) * 4 + 2, (i) * 4 + 3 })

/* n bytes from a float on, to be had without reading past them. */
static inline nw_v4 nw_v4_load(const float *p, int n)
{
    return vec_perm(vec_ld(0, p), vec_ld(n - 1, p), vec_lvsl(0, p));
}

static inline void nw_v4_store(float *p, nw_v4 v)
{
    if (((uintptr_t)p & 15) == 0) {
        vec_st(v, 0, p);
        return;
    }
    v = vec_perm(v, v, vec_lvsr(0, p));
    vec_ste(v, 0, p);
    vec_ste(v, 4, p);
    vec_ste(v, 8, p);
    vec_ste(v, 12, p);
}
#endif

static inline void nw_vu0_xform(float d[4], const struct numtx_s *m, float x, float y, float z, float w)
{
    const float (*r)[4] = (const float (*)[4])m;
    for (int i = 0; i < 4; i++) {
        d[i] = r[0][i] * x + r[1][i] * y + r[2][i] * z + r[3][i] * w;
    }
}

static inline void nw_vu0_rotate(float d[4], const struct numtx_s *m, float x, float y, float z)
{
    const float (*r)[4] = (const float (*)[4])m;
    for (int i = 0; i < 4; i++) {
        d[i] = r[0][i] * x + r[1][i] * y + r[2][i] * z;
    }
}

#ifdef NW_VU0_ALTIVEC
static inline void nw_vu0_mtx_mul(struct numtx_s *dst, const struct numtx_s *a, const struct numtx_s *b)
{
    const float *pa = (const float *)a, *pb = (const float *)b;
    const nw_v4 zero = (nw_v4)vec_sl(vec_splat_u32(-1), vec_splat_u32(-1)); /* -0 */
    const nw_v4 b0 = nw_v4_load(pb, 16), b1 = nw_v4_load(pb + 4, 16), b2 = nw_v4_load(pb + 8, 16), b3 = nw_v4_load(pb + 12, 16);
    nw_v4 t[4];
    for (int i = 0; i < 4; i++) {
        const nw_v4 r = nw_v4_load(pa + i * 4, 16);
        t[i] = vec_madd(nw_v4_splat(r, 3), b3, vec_madd(nw_v4_splat(r, 2), b2, vec_madd(nw_v4_splat(r, 1), b1, vec_madd(nw_v4_splat(r, 0), b0, zero))));
    }
    for (int i = 0; i < 4; i++) {
        nw_v4_store((float *)dst + i * 4, t[i]);
    }
}
#else
static inline void nw_vu0_mtx_mul(struct numtx_s *dst, const struct numtx_s *a, const struct numtx_s *b)
{
    const float (*ra)[4] = (const float (*)[4])a;
    float t[4][4];
    for (int i = 0; i < 4; i++) {
        nw_vu0_xform(t[i], b, ra[i][0], ra[i][1], ra[i][2], ra[i][3]);
    }
    memcpy(dst, t, sizeof t);
}
#endif
#endif

#endif
