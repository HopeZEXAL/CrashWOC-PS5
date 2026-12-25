/* 32-bit ARM's malloc aligns to 8; the game's records and clang's NEON stores need the 16 of the 64-bit hosts.
 * Linked with --wrap (CMakeLists.txt), so every allocation of the program comes here. */
#include <errno.h>
#include <malloc.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

void *__real_realloc(void *p, size_t size);
void *__wrap_malloc(size_t size);
void *__wrap_calloc(size_t n, size_t size);
void *__wrap_realloc(void *p, size_t size);

void *__wrap_malloc(size_t size)
{
    return memalign(16, size);
}

void *__wrap_calloc(size_t n, size_t size)
{
    size_t bytes;
    if (__builtin_mul_overflow(n, size, &bytes)) {
        errno = ENOMEM;
        return NULL;
    }
    void *p = memalign(16, bytes);
    return p ? memset(p, 0, bytes) : NULL;
}

void *__wrap_realloc(void *p, size_t size)
{
    if (!p) {
        return memalign(16, size);
    }
    void *q = __real_realloc(p, size);
    if (!q || ((uintptr_t)q & 15) == 0) {
        return q;
    }
    void *r = memalign(16, size);
    if (r) {
        memcpy(r, q, size);
        free(q);
        return r;
    }
    return q; /* the old block is gone: a block aligned to 8 beats losing the data */
}
