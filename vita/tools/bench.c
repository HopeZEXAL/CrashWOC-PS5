/* The Vita's timing test on a PC or an emulated ARM: nuworld_bench <root> <level> <warmup> <frames>
 * Prints a hash of what the frames would have drawn, to tell a faster build from a different one. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <SDL3/SDL.h>
#if defined(__x86_64__) && __has_include(<valgrind/callgrind.h>)
#include <valgrind/callgrind.h>
#else
#define CALLGRIND_START_INSTRUMENTATION
#define CALLGRIND_TOGGLE_COLLECT
#endif

#include "audio/nusound.h"
#include "data/image.h"
#include "gfx/packet.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "port/game.h"
#include "port/hz.h"
#include "port/level.h"
#include "port/padscript.h"
#include "port/rev.h"
#include "port/saves.h"
#include "port/stub.h"
#include "shim/shim.h"
#include "vfs/vfs.h"

int nw_game_main(int argc, char **argv);
extern int LANGUAGEOPTION;
void BGLoadLevel(void);

static char arg0[] = "cdrom0:\\SLES_503.86;1";
static char *args[] = { arg0, NULL };
static const char *level_name;
static int warmup, frames, seen, verbose;
static uint64_t hash = 14695981039346656037ull, start, last, worst;
static SDL_AtomicInt done;

static void mix(const void *data, size_t n)
{
    const uint8_t *p = data;
    for (size_t i = 0; i < n; i++) {
        hash = (hash ^ p[i]) * 1099511628211ull;
    }
}

static void on_swap(void)
{
    static NwGpuJob *jobs;
    static uint32_t cap;
    uint64_t now = SDL_GetTicksNS();
    const NwPacket *p = nw_packet_take();
    if (nw_level_arrived()) {
        int n = seen++ - warmup;
        if (n == 0) {
            start = SDL_GetTicksNS();
            CALLGRIND_START_INSTRUMENTATION;
        }
        if (n > 0 && n <= frames) {
            CALLGRIND_TOGGLE_COLLECT;
            worst = SDL_max(worst, now - last);
            if (p) {
                mix(p->joints, p->njoints * sizeof(*p->joints));
                mix(&p->ncmds, sizeof(p->ncmds));
                if (verbose) {
                    printf("%d %u %u %016llx\n", n, p->ncmds, p->njoints, (unsigned long long)hash);
                }
            }
            CALLGRIND_TOGGLE_COLLECT;
        }
        if (n == frames) {
            CALLGRIND_TOGGLE_COLLECT;
            printf("%-9s %d frames avg %.3f ms max %.3f ms hash %016llx\n", level_name, frames,
                   (double)(now - start) / 1e6 / frames, (double)worst / 1e6, (unsigned long long)hash);
            fflush(stdout);
            SDL_SetAtomicInt(&done, 1);
            for (;;) {
                SDL_Delay(1000);
            }
        }
    }
    uint32_t njobs = nw_gpu_take(p ? p->seq : 0, &jobs, &cap);
    for (uint32_t i = 0; i < njobs; i++) {
        if (jobs[i].op == NW_GPU_FREE_HOST) {
            SDL_free(jobs[i].obj);
        }
    }
    last = SDL_GetTicksNS();
}

static int fail(const char *what)
{
    fprintf(stderr, "%s: %s\n", what, SDL_GetError());
    return 1;
}

int main(int argc, char **argv)
{
    static NwVfs vfs;
    static char err[512], saves[512];
    if (argc < 5) {
        return fail("usage: nuworld_bench <root/> <level> <warmup> <frames>");
    }
    level_name = argv[2];
    warmup = atoi(argv[3]);
    frames = atoi(argv[4]);
    verbose = argc > 5;
    if (!SDL_Init(0) || !nw_vfs_init(&vfs, argv[1])) {
        return fail("disc");
    }
    char path[NW_VFS_PATH_MAX];
    snprintf(path, sizeof(path), "cdrom0:\\%s;1", vfs.manifest->boot);
    NwVfsFile *f = nw_vfs_open(&vfs, path, NW_VFS_READ);
    size_t size = f ? (size_t)nw_vfs_size(f) : 0;
    void *elf = f ? SDL_malloc(size) : NULL;
    if (!elf || nw_vfs_read(f, elf, size) != (int64_t)size) {
        return fail("program");
    }
    nw_vfs_close(f);
    snprintf(saves, sizeof(saves), "%s%s", argv[1], "saves/");
    nw_saves_init(saves);
    nw_shim_file_init(&vfs);
    nw_newlib_init();
    NwImageStats stats;
    if (!(vfs.manifest->flags & NW_DISC_DATA_ELF
              ? nw_image_load(&nw_image_tables, elf, size, &stats, err, sizeof(err))
              : nw_image_load_disc(&nw_image_tables, vfs.manifest->name, elf, size, &stats, err, sizeof(err)))) {
        return fail(err);
    }
    if (vfs.manifest->flags & NW_DISC_ENGLISH) {
        LANGUAGEOPTION = 0;
    }
    vfs.canon = &nw_canon_table;
    int hz = nw_hz_set(60);
    nw_hz_patch();
    nw_rev_patch(hz);
    if (!nw_game_init(getenv("BENCH_REAL") ? NW_CLOCK_REALTIME : NW_CLOCK_STEPPED, (unsigned)hz)) {
        return fail("clock");
    }
    nw_nusound_init(&vfs, nw_game_us);
    nw_nusound_set_hardware_speed(false);
    if (getenv("BENCH_SOUND_THREAD") && !nw_nusound_start_thread()) {
        return fail("sound thread");
    }
    nw_ee_set_disc_loader(BGLoadLevel);
    if (!nw_level_start(argv[2])) {
        return fail("level");
    }
    if (!nw_pad_script_start(&vfs, "auto", nw_level_final(), hz) && !nw_pad_script_start(&vfs, "sweep", 0, hz)) {
        return fail("pad script");
    }
    nw_stub_set_continue(true);
    nw_game_on_swap(on_swap);
    if (!nw_game_start(nw_game_main, 1, args)) {
        return fail("game");
    }
    while (!SDL_GetAtomicInt(&done)) {
        if (nw_game_state() != NW_GAME_RUNNING) {
            fprintf(stderr, "stopped: %s\n", nw_game_error());
            return 1;
        }
        SDL_Delay(5);
    }
    _exit(0);
}
