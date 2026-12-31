/* The control register of the 32-bit ARM's VFP, and of a PowerPC. */
#ifndef NUWORLD_HLE_FPSCR_H
#define NUWORLD_HLE_FPSCR_H

#include <stdint.h>

#ifdef __powerpc__
#define NW_FPSCR_RZ 0x1u /* round toward zero */
#define NW_FPSCR_FZ 0x4u /* NI: no denormals */
#define NW_FPSCR_EE (NW_FPSCR_RZ | NW_FPSCR_FZ)

static inline uint32_t nw_fpscr_get(void)
{
    union {
        double d;
        uint64_t bits;
    } v;
    __asm__ volatile("mffs %0" : "=f"(v.d) : : "memory");
    return (uint32_t)v.bits & 7u;
}

static inline void nw_fpscr_set(uint32_t mode)
{
    const union {
        uint64_t bits;
        double d;
    } v = { .bits = mode };
    __asm__ volatile("mtfsf 0x01,%0" : : "f"(v.d) : "memory");
}
#else
#define NW_FPSCR_RZ 0x00C00000u /* round toward zero */
#define NW_FPSCR_FZ 0x01000000u /* no denormals */
#define NW_FPSCR_EE (NW_FPSCR_RZ | NW_FPSCR_FZ)

/* The memory clobbers keep the compiler from moving loads and stores of the operands across. */
static inline uint32_t nw_fpscr_get(void)
{
    uint32_t v;
    __asm__ volatile("vmrs %0, fpscr" : "=r"(v) : : "memory");
    return v;
}

static inline void nw_fpscr_set(uint32_t v)
{
    __asm__ volatile("vmsr fpscr, %0" : : "r"(v) : "memory");
}
#endif

#endif
