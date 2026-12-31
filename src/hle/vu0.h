#ifndef NUWORLD_HLE_VU0_H
#define NUWORLD_HLE_VU0_H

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
