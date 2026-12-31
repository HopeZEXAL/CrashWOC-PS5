/* The game's files are little-endian: on a big-endian host (the PS3) their numbers are turned round where they are
 * read, here or by the generated converters. Everywhere else these cost nothing. */
#ifndef NUWORLD_PORT_LE_H
#define NUWORLD_PORT_LE_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define NW_BE 1
#else
#define NW_BE 0
#endif

static inline uint16_t nw_le16(uint16_t v)
{
    return NW_BE ? __builtin_bswap16(v) : v;
}

static inline uint32_t nw_le32(uint32_t v)
{
    return NW_BE ? __builtin_bswap32(v) : v;
}

static inline uint32_t nw_le_rd32(const void *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return nw_le32(v);
}

static inline uint16_t nw_le_rd16(const void *p)
{
    uint16_t v;
    memcpy(&v, p, 2);
    return nw_le16(v);
}

/* size bytes of unit-sized numbers, copied (dst and src may be the same, not overlap). */
static inline void nw_le_copy(void *dst, const void *src, size_t size, size_t unit)
{
#if NW_BE
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (unit == 4) {
        for (size_t i = 0; i + 4 <= size; i += 4) {
            uint32_t v;
            memcpy(&v, s + i, 4);
            v = __builtin_bswap32(v);
            memcpy(d + i, &v, 4);
        }
        return;
    }
    if (unit == 8) {
        for (size_t i = 0; i + 8 <= size; i += 8) {
            uint64_t v;
            memcpy(&v, s + i, 8);
            v = __builtin_bswap64(v);
            memcpy(d + i, &v, 8);
        }
        return;
    }
    if (unit == 2) {
        for (size_t i = 0; i + 2 <= size; i += 2) {
            uint16_t v;
            memcpy(&v, s + i, 2);
            v = __builtin_bswap16(v);
            memcpy(d + i, &v, 2);
        }
        return;
    }
#endif
    (void)unit;
    if (dst != src) {
        memcpy(dst, src, size);
    }
}

/* Turned round where they are. */
static inline void nw_le_fix(void *p, size_t size, size_t unit)
{
    nw_le_copy(p, p, size, unit);
}

/* A file whose records share data in place: each byte is turned round once. Only a big-endian host has a map. */
typedef struct NwLeOnce {
    char *base;
    size_t size;
    uint8_t *seen; /* a bit for every two bytes */
} NwLeOnce;

void nw_le_once_begin(NwLeOnce *o, void *base, size_t size);
void nw_le_once(NwLeOnce *o, void *p, size_t size, size_t unit);
void nw_le_once_end(NwLeOnce *o);

#endif
