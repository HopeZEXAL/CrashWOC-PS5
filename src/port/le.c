#include "port/le.h"

#include <SDL3/SDL.h>

void nw_le_once_begin(NwLeOnce *o, void *base, size_t size)
{
    *o = (NwLeOnce){ .base = base, .size = size };
#if NW_BE
    o->seen = SDL_calloc(1, size / 16 + 1);
#endif
}

void nw_le_once(NwLeOnce *o, void *p, size_t size, size_t unit)
{
#if NW_BE
    const size_t at = (size_t)((char *)p - o->base);
    if (!o->seen || at >= o->size) {
        return;
    }
    if (size > o->size - at) {
        size = o->size - at;
    }
    for (size_t i = 0; i + unit <= size; i += unit) {
        const size_t bit = (at + i) / 2;
        if (!(o->seen[bit / 8] & 1u << (bit % 8))) {
            for (size_t k = 0; k < unit / 2; k++) {
                o->seen[(bit + k) / 8] |= (uint8_t)(1u << ((bit + k) % 8));
            }
            nw_le_fix((char *)p + i, unit, unit);
        }
    }
#else
    (void)o, (void)p, (void)size, (void)unit;
#endif
}

void nw_le_once_end(NwLeOnce *o)
{
    SDL_free(o->seen);
    o->seen = NULL;
}

void nw_le_file(void *p, int size, int unit);
void nw_le_file(void *p, int size, int unit)
{
    nw_le_fix(p, (size_t)size, (size_t)unit);
}
