#include "audio/readahead.h"

#include <SDL3/SDL.h>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif

#define NW_AHEAD_BLOCK (64 * 1024)
#define NW_AHEAD_BLOCKS 24
#define NW_AHEAD_NEXT 5 /* blocks kept ready of each stream: several seconds */

typedef enum NwAheadState { NW_AHEAD_EMPTY, NW_AHEAD_WANTED, NW_AHEAD_LOADING, NW_AHEAD_READY } NwAheadState;

typedef struct NwAheadBlock {
    NwVfsFile *file;
    int64_t index;
    NwAheadState state;
    bool now;     /* wanted by a stream that waits for it: before those only read ahead */
    int64_t size; /* fewer than a block at the file's end */
    uint64_t used;
    uint8_t *data;
} NwAheadBlock;

static struct {
    SDL_Mutex *io;   /* the files; taken before lock */
    SDL_Mutex *lock; /* the blocks */
    SDL_Condition *wanted;
    uint8_t *memory;
    uint64_t clock;
    bool on;
    bool waiting; /* the reader, for io: it goes first */
    NwAheadBlock blocks[NW_AHEAD_BLOCKS];
} nw_ahead;

static int64_t nw_ahead_file(NwVfsFile *f, int64_t offset, void *dst, size_t size)
{
    return nw_vfs_seek(f, offset, 0) < 0 ? -1 : nw_vfs_read(f, dst, size);
}

static NwAheadBlock *nw_ahead_find(const NwVfsFile *f, int64_t index)
{
    for (int i = 0; i < NW_AHEAD_BLOCKS; i++) {
        NwAheadBlock *b = &nw_ahead.blocks[i];
        if (b->state != NW_AHEAD_EMPTY && b->file == f && b->index == index) {
            return b;
        }
    }
    return NULL;
}

/* The block unused for longest makes room. */
static NwAheadBlock *nw_ahead_take(NwVfsFile *f, int64_t index, NwAheadState state)
{
    NwAheadBlock *best = NULL;
    for (int i = 0; i < NW_AHEAD_BLOCKS; i++) {
        NwAheadBlock *b = &nw_ahead.blocks[i];
        if (b->state == NW_AHEAD_EMPTY) {
            best = b;
            break;
        }
        if (b->state != NW_AHEAD_LOADING && (!best || b->used < best->used)) {
            best = b;
        }
    }
    if (best) {
        best->file = f;
        best->index = index;
        best->state = state;
        best->now = false;
        best->size = 0;
        best->used = ++nw_ahead.clock;
    }
    return best;
}

/* With io and lock held; lock is let go for the read. */
static void nw_ahead_load(NwAheadBlock *b)
{
    b->state = NW_AHEAD_LOADING;
    SDL_UnlockMutex(nw_ahead.lock);
    const int64_t n = nw_ahead_file(b->file, b->index * NW_AHEAD_BLOCK, b->data, NW_AHEAD_BLOCK);
    SDL_LockMutex(nw_ahead.lock);
    b->size = n;
    b->state = n < 0 ? NW_AHEAD_EMPTY : NW_AHEAD_READY;
}

static NwAheadBlock *nw_ahead_oldest_wanted(void)
{
    NwAheadBlock *best = NULL;
    for (int i = 0; i < NW_AHEAD_BLOCKS; i++) {
        NwAheadBlock *b = &nw_ahead.blocks[i];
        if (b->state == NW_AHEAD_WANTED && (!best || b->now > best->now || (b->now == best->now && b->used < best->used))) {
            best = b;
        }
    }
    return best;
}

static int SDLCALL nw_ahead_run(void *user)
{
    (void)user;
#ifdef __vita__
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_2);
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), sceKernelGetThreadCurrentPriority() + 8);
#elif defined(__PS3__)
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_HIGH);
#endif
    for (;;) {
        SDL_LockMutex(nw_ahead.lock);
        while (nw_ahead.waiting || !nw_ahead_oldest_wanted()) {
            SDL_WaitCondition(nw_ahead.wanted, nw_ahead.lock);
        }
        SDL_UnlockMutex(nw_ahead.lock);
        SDL_LockMutex(nw_ahead.io);
        SDL_LockMutex(nw_ahead.lock);
        NwAheadBlock *b = nw_ahead_oldest_wanted();
        if (b) {
            nw_ahead_load(b);
        }
        SDL_UnlockMutex(nw_ahead.lock);
        SDL_UnlockMutex(nw_ahead.io);
    }
    return 0;
}

bool nw_readahead_start(void)
{
    if (nw_ahead.on) {
        return true;
    }
    nw_ahead.io = SDL_CreateMutex();
    nw_ahead.lock = SDL_CreateMutex();
    nw_ahead.wanted = SDL_CreateCondition();
    nw_ahead.memory = SDL_malloc((size_t)NW_AHEAD_BLOCK * NW_AHEAD_BLOCKS);
    SDL_Thread *t = NULL;
    if (nw_ahead.io && nw_ahead.lock && nw_ahead.wanted && nw_ahead.memory) {
        for (int i = 0; i < NW_AHEAD_BLOCKS; i++) {
            nw_ahead.blocks[i].data = nw_ahead.memory + (size_t)i * NW_AHEAD_BLOCK;
        }
        t = SDL_CreateThread(nw_ahead_run, "read ahead", NULL);
    }
    if (!t) {
        SDL_DestroyMutex(nw_ahead.io);
        SDL_DestroyMutex(nw_ahead.lock);
        SDL_DestroyCondition(nw_ahead.wanted);
        SDL_free(nw_ahead.memory);
        SDL_zero(nw_ahead);
        return false;
    }
    SDL_DetachThread(t);
    nw_ahead.on = true;
    return true;
}

/* The block, loaded; with lock held. NULL: failed. */
static NwAheadBlock *nw_ahead_get(NwVfsFile *f, int64_t index)
{
    NwAheadBlock *b = nw_ahead_find(f, index);
    if (!b || b->state != NW_AHEAD_READY) {
        nw_ahead.waiting = true;
        SDL_UnlockMutex(nw_ahead.lock);
        SDL_LockMutex(nw_ahead.io); /* after the read under way, which may be this block's */
        SDL_LockMutex(nw_ahead.lock);
        b = nw_ahead_find(f, index);
        if (!b) {
            b = nw_ahead_take(f, index, NW_AHEAD_WANTED);
        }
        if (b && b->state == NW_AHEAD_WANTED) {
            nw_ahead_load(b);
        }
        nw_ahead.waiting = false;
        SDL_SignalCondition(nw_ahead.wanted);
        SDL_UnlockMutex(nw_ahead.io);
    }
    if (!b || b->state != NW_AHEAD_READY) {
        return NULL;
    }
    b->used = ++nw_ahead.clock;
    return b;
}

int64_t nw_readahead_read(NwVfsFile *f, int64_t offset, void *dst, size_t size)
{
    if (!nw_ahead.on) {
        return nw_ahead_file(f, offset, dst, size);
    }
    if (offset < 0) {
        return -1;
    }
    size_t done = 0;
    SDL_LockMutex(nw_ahead.lock);
    const int64_t first = offset / NW_AHEAD_BLOCK;
    /* A stream comes back for more; a short sound's one read asks for nothing ahead. */
    const bool stream = nw_ahead_find(f, first) || (first > 0 && nw_ahead_find(f, first - 1));
    int64_t last = first;
    bool failed = false, end = false;
    while (done < size && !end) {
        const int64_t at = offset + (int64_t)done;
        last = at / NW_AHEAD_BLOCK;
        const NwAheadBlock *b = nw_ahead_get(f, last);
        if (!b) {
            failed = true;
            break;
        }
        const int64_t in = at % NW_AHEAD_BLOCK, have = b->size - in;
        const size_t n = have > 0 ? SDL_min((size_t)have, size - done) : 0;
        SDL_memcpy((uint8_t *)dst + done, b->data + in, n);
        done += n;
        end = b->size < NW_AHEAD_BLOCK;
    }
    if (stream && !failed && !end) {
        bool more = false;
        for (int64_t i = last + 1; i <= last + NW_AHEAD_NEXT; i++) {
            if (!nw_ahead_find(f, i)) {
                more |= nw_ahead_take(f, i, NW_AHEAD_WANTED) != NULL;
            }
        }
        if (more) {
            SDL_SignalCondition(nw_ahead.wanted);
        }
    }
    SDL_UnlockMutex(nw_ahead.lock);
    return failed && !done ? -1 : (int64_t)done;
}

bool nw_readahead_ready(NwVfsFile *f, int64_t offset, size_t size)
{
    if (!nw_ahead.on || offset < 0 || !size) {
        return true;
    }
    bool ready = true;
    SDL_LockMutex(nw_ahead.lock);
    for (int64_t i = offset / NW_AHEAD_BLOCK; i <= (offset + (int64_t)size - 1) / NW_AHEAD_BLOCK; i++) {
        NwAheadBlock *b = nw_ahead_find(f, i);
        if (b && b->state == NW_AHEAD_READY) {
            if (b->size < NW_AHEAD_BLOCK) {
                break; /* the file's end */
            }
            continue;
        }
        ready = false;
        b = b ? b : nw_ahead_take(f, i, NW_AHEAD_WANTED);
        if (b) {
            b->now = true;
        }
    }
    if (!ready) {
        SDL_SignalCondition(nw_ahead.wanted);
    }
    SDL_UnlockMutex(nw_ahead.lock);
    return ready;
}

void nw_readahead_forget(NwVfsFile *f)
{
    if (!nw_ahead.on || !f) {
        return;
    }
    SDL_LockMutex(nw_ahead.io);
    SDL_LockMutex(nw_ahead.lock);
    for (int i = 0; i < NW_AHEAD_BLOCKS; i++) {
        if (nw_ahead.blocks[i].file == f) {
            nw_ahead.blocks[i].state = NW_AHEAD_EMPTY;
            nw_ahead.blocks[i].file = NULL;
        }
    }
    SDL_UnlockMutex(nw_ahead.lock);
    SDL_UnlockMutex(nw_ahead.io);
}
