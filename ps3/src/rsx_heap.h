/* The RSX's own memory shared out. PSL1GHT's rsxMalloc keeps its lists in that memory, which the PPU reads a word at a
 * time and very slowly, and takes nothing back into use until it has gone through all of it once: from then on every
 * mesh of a level searched thousands of pieces. This one keeps its books in the main memory and never touches what it
 * shares out. Only the thread that draws may call it. */
#ifndef NW_PS3_RSX_HEAP_H
#define NW_PS3_RSX_HEAP_H

#include <stdbool.h>
#include <stdint.h>

#define NV_HEAP_UNIT 128u /* what every piece is aligned to */

typedef struct NvHeapState {
    uint32_t used, free, largest; /* bytes */
    uint32_t pieces, holes;
} NvHeapState;

/* `base` is a multiple of NV_HEAP_UNIT and not 0. */
bool nv_heap_init(uint32_t base, uint32_t size);
/* 0: no room. */
uint32_t nv_heap_alloc(uint32_t size);
/* False: not one of its pieces. */
bool nv_heap_free(uint32_t address);
void nv_heap_state(NvHeapState *out);

#endif
