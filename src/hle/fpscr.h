/* The 32-bit ARM VFP's control register. */
#ifndef NUWORLD_HLE_FPSCR_H
#define NUWORLD_HLE_FPSCR_H

#include <stdint.h>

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
