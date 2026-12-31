#include "rsx_heap.h"

#include <stdlib.h>
#include <string.h>

#define NV_HASH 8192u /* a power of two */
#define NV_FINE 3     /* sizes from one power of two to the next are in 1 << NV_FINE lists */
#define NV_LISTS (32u << NV_FINE)

/* Piece 0 is none. */
typedef struct NvPiece {
    uint32_t at, size;    /* in units */
    uint32_t before, after; /* its neighbours in memory */
    uint32_t prev, next;  /* holes: in the list of its size; used: next is in the hash; spare: next is the next spare */
    bool used;
} NvPiece;

static struct {
    uint32_t base, units, used, pieces, holes;
    NvPiece *piece;
    uint32_t cap, spare;
    uint32_t list[NV_LISTS];
    uint32_t lists[NV_LISTS / 32]; /* a bit for each list that has any */
    uint32_t hash[NV_HASH];
} h;

static uint32_t nv_list_of(uint32_t size)
{
    if (size < 1u << NV_FINE) {
        return size;
    }
    const uint32_t top = 31u - (uint32_t)__builtin_clz(size);
    return (top - NV_FINE + 1) << NV_FINE | (size >> (top - NV_FINE) & ((1u << NV_FINE) - 1));
}

static bool nv_pieces_grow(void)
{
    const uint32_t cap = h.cap ? h.cap * 2 : 16384;
    NvPiece *piece = realloc(h.piece, cap * sizeof(*piece));
    if (!piece) {
        return false;
    }
    h.piece = piece;
    for (uint32_t i = cap; i-- > (h.cap ? h.cap : 1);) {
        piece[i].next = h.spare;
        h.spare = i;
    }
    h.cap = cap;
    return true;
}

static void nv_hole_add(uint32_t i)
{
    NvPiece *p = &h.piece[i];
    const uint32_t l = nv_list_of(p->size);
    p->used = false;
    p->prev = 0;
    p->next = h.list[l];
    if (p->next) {
        h.piece[p->next].prev = i;
    }
    h.list[l] = i;
    h.lists[l / 32] |= 1u << l % 32;
    h.holes++;
}

static void nv_hole_remove(uint32_t i)
{
    const NvPiece *p = &h.piece[i];
    const uint32_t l = nv_list_of(p->size);
    if (p->next) {
        h.piece[p->next].prev = p->prev;
    }
    if (p->prev) {
        h.piece[p->prev].next = p->next;
    } else if (!(h.list[l] = p->next)) {
        h.lists[l / 32] &= ~(1u << l % 32);
    }
    h.holes--;
}

/* A hole of `size` units or more: any of the first list whose holes all are, or one of the size's own list. */
static uint32_t nv_hole_find(uint32_t size)
{
    const uint32_t own = nv_list_of(size);
    for (uint32_t l = own + 1; l < NV_LISTS;) {
        const uint32_t bits = h.lists[l / 32] >> l % 32;
        if (bits) {
            return h.list[l + (uint32_t)__builtin_ctz(bits)];
        }
        l = (l / 32 + 1) * 32;
    }
    uint32_t i = h.list[own];
    while (i && h.piece[i].size < size) {
        i = h.piece[i].next;
    }
    return i;
}

static uint32_t nv_hash_of(uint32_t at)
{
    return (at * 2654435761u >> 16) & (NV_HASH - 1);
}

bool nv_heap_init(uint32_t base, uint32_t size)
{
    memset(&h, 0, sizeof(h));
    if (!nv_pieces_grow()) {
        return false;
    }
    h.base = base;
    h.units = size / NV_HEAP_UNIT;
    const uint32_t i = h.spare;
    h.spare = h.piece[i].next;
    h.piece[i] = (NvPiece){ .size = h.units };
    nv_hole_add(i);
    return h.units != 0;
}

uint32_t nv_heap_alloc(uint32_t size)
{
    const uint32_t units = size / NV_HEAP_UNIT + (size % NV_HEAP_UNIT != 0) + (size == 0);
    if (!h.spare && !nv_pieces_grow()) {
        return 0;
    }
    const uint32_t i = nv_hole_find(units);
    if (!i) {
        return 0;
    }
    nv_hole_remove(i);
    NvPiece *p = &h.piece[i];
    if (p->size > units) {
        const uint32_t rest = h.spare;
        NvPiece *r = &h.piece[rest];
        h.spare = r->next;
        *r = (NvPiece){ .at = p->at + units, .size = p->size - units, .before = i, .after = p->after };
        if (p->after) {
            h.piece[p->after].before = rest;
        }
        p->after = rest;
        p->size = units;
        nv_hole_add(rest);
    }
    const uint32_t slot = nv_hash_of(p->at);
    p->used = true;
    p->next = h.hash[slot];
    h.hash[slot] = i;
    h.used += units;
    h.pieces++;
    return h.base + p->at * NV_HEAP_UNIT;
}

/* Piece b, right after a, becomes part of it. */
static void nv_join(uint32_t a, uint32_t b)
{
    NvPiece *p = &h.piece[a], *q = &h.piece[b];
    p->size += q->size;
    p->after = q->after;
    if (q->after) {
        h.piece[q->after].before = a;
    }
    q->next = h.spare;
    h.spare = b;
}

bool nv_heap_free(uint32_t address)
{
    const uint32_t at = (address - h.base) / NV_HEAP_UNIT;
    if (address < h.base || (address - h.base) % NV_HEAP_UNIT || at >= h.units) {
        return false;
    }
    uint32_t *from = &h.hash[nv_hash_of(at)];
    while (*from && h.piece[*from].at != at) {
        from = &h.piece[*from].next;
    }
    uint32_t i = *from;
    if (!i) {
        return false;
    }
    *from = h.piece[i].next;
    h.used -= h.piece[i].size;
    h.pieces--;
    const uint32_t before = h.piece[i].before, after = h.piece[i].after;
    if (after && !h.piece[after].used) {
        nv_hole_remove(after);
        nv_join(i, after);
    }
    if (before && !h.piece[before].used) {
        nv_hole_remove(before);
        nv_join(before, i);
        i = before;
    }
    nv_hole_add(i);
    return true;
}

void nv_heap_state(NvHeapState *out)
{
    uint32_t largest = 0;
    for (uint32_t l = NV_LISTS; l-- && !largest;) {
        for (uint32_t i = h.list[l]; i; i = h.piece[i].next) {
            largest = h.piece[i].size > largest ? h.piece[i].size : largest;
        }
    }
    *out = (NvHeapState){ h.used * NV_HEAP_UNIT, (h.units - h.used) * NV_HEAP_UNIT, largest * NV_HEAP_UNIT, h.pieces, h.holes };
}
