/* The timing test: runs the game with no renderer and shows how long its frames take on the console.
 *
 * Each level runs in a process of its own (the game cannot be started twice in one), at the game's own speed: when a frame
 * takes more than one vblank the next runs two or more steps of the game's logic, as on a slow PS2. The game, the sound
 * and the renderer's share that is certain, skinning, each have a core. A level that crashes is skipped on the next
 * start. */
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <psp2/appmgr.h>
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>

#include "audio/nusound.h"
#include "audio/spu2.h"
#include "data/image.h"
#include "gfx/packet.h"
#include "platform/buildid.h"
#include "platform/crash.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "port/game.h"
#include "port/hz.h"
#include "port/level.h"
#include "port/padscript.h"
#include "port/rev.h"
#include "port/saves.h"
#include "port/stub.h"
#include "screen.h"
#include "shim/shim.h"
#include "skin.h"
#include "vfs/extract.h"
#include "vfs/sha256.h"
#include "vfs/vfs.h"

/* For newlib and the main thread. */
int _newlib_heap_size_user = 224 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;

#define NW_VT_BASE "ux0:data/" NW_PATHS_APP
#define NW_VT_ROOT NW_VT_BASE "/"
#define NW_VT_RESULTS NW_VT_ROOT "timing.txt"
#define NW_VT_STATE NW_VT_ROOT "timing.state"
#define NW_VT_WARMUP 60
#define NW_VT_FRAMES 900
#define NW_VT_LIMIT_MS 240000
#define NW_VT_SKIN_VERTS 16384

int nw_game_main(int argc, char **argv);
extern int LANGUAGEOPTION;
void BGLoadLevel(void);

static const char *const nw_vt_levels[] = { "hub", "jungle", "snow", "farm", "coral", "western", "volcano", "castle" };

static char nw_vt_arg0[] = "cdrom0:\\SLES_503.86;1";
static char *nw_vt_argv[] = { nw_vt_arg0, NULL };

/* The game thread's; the main thread reads them after done. */
static struct {
    uint64_t last, waited, start, end;
    uint64_t edge0, edge1;
    uint32_t seen;
    uint32_t us[NW_VT_FRAMES];
    SDL_AtomicInt n, done;
} nw_vt;

/* The main thread's, on the core the renderer will have. */
static struct {
    uint64_t seq, us, packets;
    uint64_t cmds, skins, skin_verts, tris;
    uint32_t max_skin_verts, max_cmds;
    uint64_t tex_bytes, mesh_bytes;
    NwSkinnedVertex *out;
    NwGpuJob *jobs;
    uint32_t jobcap;
} nw_vr;

static void nw_vt_jobs(uint64_t seq)
{
    uint32_t n = nw_gpu_take(seq, &nw_vr.jobs, &nw_vr.jobcap);
    for (uint32_t i = 0; i < n; i++) {
        const NwGpuJob *job = &nw_vr.jobs[i];
        if (job->op == NW_GPU_FREE_HOST) {
            SDL_free(job->obj);
        } else if (job->op == NW_GPU_UPLOAD_TEX) {
            const NwTex *t = &((const NwGpuTex *)job->obj)->tex;
            for (uint32_t l = 0; l < t->nlevels; l++) {
                nw_vr.tex_bytes += (uint64_t)t->levels[l].width * t->levels[l].height * (t->ncolours ? 1 : 4);
            }
        } else if (job->op == NW_GPU_UPLOAD_MESH) {
            const NwVifMesh *m = &((const NwGpuMesh *)job->obj)->mesh;
            nw_vr.mesh_bytes += (uint64_t)m->nverts * sizeof(*m->verts) + (uint64_t)m->ntris * 6;
        }
    }
}

/* What the renderer will do on the CPU for certain; true for a new frame. */
static bool nw_vt_render(void)
{
    const NwPacket *p = nw_packet_take();
    if (!p || p->seq == nw_vr.seq) {
        nw_vt_jobs(nw_vr.seq);
        return false;
    }
    nw_vr.seq = p->seq;
    uint32_t verts = 0, skins = 0;
    uint64_t start = SDL_GetTicksNS();
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        if (c->op == NW_CMD_SKIN && c->skin && c->skin->skin.nverts <= NW_VT_SKIN_VERTS &&
            c->first + c->count <= p->njoints) {
            nw_skin_run(nw_vr.out, &c->skin->skin, (const float (*)[16])&p->joints[c->first], c->count);
            verts += c->skin->skin.nverts;
            skins++;
        }
    }
    uint64_t us = (SDL_GetTicksNS() - start) / 1000;
    if (SDL_GetAtomicInt(&nw_vt.n) && !SDL_GetAtomicInt(&nw_vt.done)) {
        nw_vr.us += us;
        nw_vr.packets++;
        for (uint32_t i = 0; i < p->ncmds; i++) {
            const NwCmd *c = &p->cmds[i];
            nw_vr.tris += c->op == NW_CMD_DRAW && c->mesh   ? c->mesh->mesh.ntris
                          : c->op == NW_CMD_DRAW_OT         ? c->count / 3
                          : c->op == NW_CMD_SKIN && c->skin ? c->skin->skin.ntris
                                                            : 0;
        }
        nw_vr.cmds += p->ncmds;
        nw_vr.skins += skins;
        nw_vr.skin_verts += verts;
        nw_vr.max_cmds = SDL_max(nw_vr.max_cmds, p->ncmds);
        nw_vr.max_skin_verts = SDL_max(nw_vr.max_skin_verts, verts);
    }
    nw_vt_jobs(p->seq);
    return true;
}

static void nw_vt_swap(void)
{
    static bool placed;
    if (!placed) {
        placed = true;
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
    }
    uint64_t now = SDL_GetTicksNS(), waited = nw_game_waited();
    int n = SDL_GetAtomicInt(&nw_vt.n);
    if (nw_level_arrived() && n < NW_VT_FRAMES) {
        if (nw_vt.seen++ >= NW_VT_WARMUP) {
            uint64_t spent = now - nw_vt.last, idle = waited - nw_vt.waited;
            nw_vt.us[n] = (uint32_t)((spent > idle ? spent - idle : 0) / 1000);
            if (n == 0) {
                nw_vt.start = nw_vt.last;
                nw_vt.edge0 = nw_game_edges();
                nw_nusound_thread_us(NULL);
            }
            SDL_SetAtomicInt(&nw_vt.n, n + 1);
            if (n + 1 == NW_VT_FRAMES) {
                nw_vt.end = now;
                nw_vt.edge1 = nw_game_edges();
                SDL_SetAtomicInt(&nw_vt.done, 1);
            }
        }
    }
    nw_vt.last = now;
    nw_vt.waited = waited;
}

/* The sound is mixed as it will be, and heard by nobody. */
static void nw_vt_sound(void *user, const int16_t *frames, unsigned count)
{
    (void)user, (void)frames, (void)count;
}

static int nw_vt_cmp(const void *a, const void *b)
{
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static float nw_vt_mean(const uint32_t *us, int n)
{
    uint64_t sum = 0;
    for (int i = 0; i < n; i++) {
        sum += us[i];
    }
    return n ? (float)sum / (float)n / 1000.0f : 0.0f;
}

static void nw_vt_append(const char *text)
{
    FILE *f = fopen(NW_VT_RESULTS, "a");
    if (f) {
        fputs(text, f);
        fclose(f);
    }
}

/* The next level's index, and whether it was started and never ended. */
static int nw_vt_state(bool *started)
{
    int level = -1, running = 0;
    FILE *f = fopen(NW_VT_STATE, "r");
    if (f) {
        if (fscanf(f, "%d %d", &level, &running) != 2) {
            level = -1;
        }
        fclose(f);
    }
    *started = running != 0;
    return level;
}

static void nw_vt_set_state(int level, bool running)
{
    FILE *f = fopen(NW_VT_STATE, "w");
    if (f) {
        fprintf(f, "%d %d\n", level, running);
        fclose(f);
    }
}

static _Noreturn void nw_vt_restart(void)
{
    nw_log_close(0);
    sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
    sceKernelExitProcess(0);
    for (;;) {
    }
}

static uint32_t nw_vt_pressed(void)
{
    static uint32_t before = ~0u;
    SceCtrlData pad = { 0 };
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t down = pad.buttons & ~before;
    before = pad.buttons;
    return down;
}

static uint32_t nw_vt_wait(uint32_t buttons)
{
    for (;;) {
        uint32_t down = nw_vt_pressed() & buttons;
        if (down) {
            return down;
        }
        SDL_Delay(16);
    }
}

static void nw_vt_title(void)
{
    nw_screen_clear();
    nw_screen_print(0, NW_SCREEN_ORANGE, "CrashWOC: NuWorld for PS Vita - timing test 2");
}

static _Noreturn void nw_vt_fail(const char *what, const char *why)
{
    nw_log_error(NW_LOG_APP, "%s: %s", what, why);
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_RED, "%s", what);
    for (int i = 0; i < 8 && *why; i++) {
        nw_screen_print(5 + i, NW_SCREEN_WHITE, "%s", why);
        why += SDL_min(SDL_strlen(why), NW_SCREEN_COLS);
    }
    nw_screen_print(15, NW_SCREEN_GREY, "The log is " NW_VT_ROOT NW_PATHS_LOG);
    nw_screen_print(17, NW_SCREEN_WHITE, "X: exit");
    nw_screen_show();
    nw_vt_wait(SCE_CTRL_CROSS);
    nw_log_close(1);
    sceKernelExitProcess(1);
    for (;;) {
    }
}

static bool nw_vt_progress(void *user, uint64_t done, uint64_t total)
{
    int *percent = user, now = total ? (int)(done * 100 / total) : 100;
    if (now != *percent) {
        *percent = now;
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        nw_vt_title();
        nw_screen_print(3, NW_SCREEN_WHITE, "Importing the disc: %d%%", now);
        nw_screen_print(5, NW_SCREEN_GREY, "%d of %d MB", (int)(done >> 20), (int)(total >> 20));
        nw_screen_show();
    }
    return true;
}

static SDL_EnumerationResult SDLCALL nw_vt_image(void *user, const char *dir, const char *name)
{
    const char *dot = SDL_strrchr(name, '.');
    if (dot && (SDL_strcasecmp(dot, ".iso") == 0 || SDL_strcasecmp(dot, ".cue") == 0)) {
        SDL_asprintf((char **)user, "%s%s", dir, name);
        return SDL_ENUM_SUCCESS;
    }
    return SDL_ENUM_CONTINUE;
}

static void nw_vt_import(void)
{
    char *image = NULL;
    SDL_EnumerateDirectory(NW_VT_ROOT NW_PATHS_IMPORT "/", nw_vt_image, &image);
    if (!image) {
        nw_vt_fail("No game disc.", "Copy a disc image (.iso) of your own copy to " NW_VT_ROOT NW_PATHS_IMPORT
                                    "/ and start this again.");
    }
    NwDisc disc;
    NwIso iso;
    int percent = -1;
    const NwManifest *m = NULL;
    if (nw_disc_open(&disc, image)) {
        if (nw_iso_index(&iso, &disc)) {
            m = nw_extract_disc(&disc, &iso, nw_disc_manifests, NW_VT_ROOT, nw_vt_progress, &percent);
            nw_iso_free(&iso);
        }
        nw_disc_close(&disc);
    }
    if (!m) {
        nw_vt_fail("The disc could not be imported.", SDL_GetError());
    }
    SDL_free(image);
}

static void *nw_vt_elf(const NwVfs *vfs, size_t *size)
{
    char path[NW_VFS_PATH_MAX];
    SDL_snprintf(path, sizeof(path), "cdrom0:\\%s;1", vfs->manifest->boot);
    NwVfsFile *f = nw_vfs_open(vfs, path, NW_VFS_READ);
    if (!f) {
        return NULL;
    }
    int64_t n = nw_vfs_size(f);
    void *data = n > 0 ? SDL_malloc((size_t)n) : NULL;
    bool ok = data && nw_vfs_read(f, data, (size_t)n) == n;
    nw_vfs_close(f);
    if (!ok) {
        SDL_free(data);
        return NULL;
    }
    *size = (size_t)n;
    return data;
}

/* src/main.c's nw_boot_prepare, for one level. */
static void nw_vt_boot(const char *level)
{
    static NwVfs vfs;
    static char err[512];
    size_t size = 0;
    if (!nw_vfs_init(&vfs, NW_VT_ROOT)) {
        nw_vt_fail("The imported disc could not be read.", SDL_GetError());
    }
    void *elf = nw_vt_elf(&vfs, &size);
    if (!elf) {
        nw_vt_fail("The game's program could not be read.", SDL_GetError());
    }
    nw_saves_init(NW_VT_ROOT NW_PATHS_SAVES "/");
    nw_shim_file_init(&vfs);
    nw_newlib_init();
    NwImageStats stats;
    bool ok = vfs.manifest->flags & NW_DISC_DATA_ELF
                  ? nw_image_load(&nw_image_tables, elf, size, &stats, err, sizeof(err))
                  : nw_image_load_disc(&nw_image_tables, vfs.manifest->name, elf, size, &stats, err, sizeof(err));
    SDL_free(elf);
    if (!ok) {
        nw_vt_fail("The game's data could not be loaded.", err);
    }
    if (vfs.manifest->flags & NW_DISC_ENGLISH) {
        LANGUAGEOPTION = 0;
    }
    vfs.canon = &nw_canon_table;
    int hz = nw_hz_set(60);
    nw_hz_patch();
    nw_rev_patch(hz);
    if (!nw_game_init(NW_CLOCK_REALTIME, (unsigned)hz)) {
        nw_vt_fail("No clock.", SDL_GetError());
    }
    nw_nusound_init(&vfs, nw_game_us);
    nw_nusound_set_hardware_speed(false);
    nw_spu2_set_output(nw_vt_sound, NULL);
    if (!nw_nusound_start_thread()) {
        nw_vt_fail("No sound thread.", SDL_GetError());
    }
    nw_ee_set_disc_loader(BGLoadLevel);
    if (!nw_level_start(level)) {
        nw_vt_fail("The disc has no such level.", level);
    }
    if (!nw_pad_script_start(&vfs, "auto", nw_level_final(), hz) && !nw_pad_script_start(&vfs, "sweep", 0, hz)) {
        nw_vt_fail("No input script.", SDL_GetError());
    }
    nw_stub_set_continue(true);
    nw_game_on_swap(nw_vt_swap);
    if (!nw_game_start(nw_game_main, 1, nw_vt_argv)) {
        nw_vt_fail("No game thread.", SDL_GetError());
    }
}

static void nw_vt_level(int index)
{
    const char *level = nw_vt_levels[index];
    char line[512];
    nw_vt_set_state(index, true);
    nw_vr.out = SDL_malloc(NW_VT_SKIN_VERTS * sizeof(*nw_vr.out));
    if (!nw_vr.out) {
        nw_vt_fail("Out of memory.", level);
    }
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_WHITE, "Level %d of %d: %s", index + 1, (int)SDL_arraysize(nw_vt_levels), level);
    nw_screen_print(5, NW_SCREEN_GREY, "Starting...");
    nw_screen_show();
    nw_vt_boot(level);
    uint64_t start = SDL_GetTicks();
    NwGameState state = NW_GAME_RUNNING;
    while (state == NW_GAME_RUNNING && !SDL_GetAtomicInt(&nw_vt.done) && SDL_GetTicks() - start < NW_VT_LIMIT_MS) {
        int n = SDL_GetAtomicInt(&nw_vt.n);
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        nw_vt_title();
        nw_screen_print(3, NW_SCREEN_WHITE, "Level %d of %d: %s", index + 1, (int)SDL_arraysize(nw_vt_levels), level);
        if (n) {
            nw_screen_print(5, NW_SCREEN_WHITE, "Playing: frame %d of %d", n, NW_VT_FRAMES);
        } else {
            nw_screen_print(5, NW_SCREEN_GREY, "Loading: %d s", (int)((SDL_GetTicks() - start) / 1000));
        }
        nw_screen_print(8, NW_SCREEN_GREY, "There is no picture in this test. It goes on by itself.");
        nw_screen_show();
        for (uint64_t until = SDL_GetTicks() + 1000; SDL_GetTicks() < until && !SDL_GetAtomicInt(&nw_vt.done);) {
            if (!nw_vt_render()) {
                SDL_Delay(1);
            }
        }
        state = nw_game_state();
    }
    int behind, sound = nw_nusound_thread_us(&behind), n = SDL_GetAtomicInt(&nw_vt.n);
    if (!SDL_GetAtomicInt(&nw_vt.done)) {
        SDL_snprintf(line, sizeof(line), "%-9s FAILED after %d s, %d frames: %s\n", level,
                     (int)((SDL_GetTicks() - start) / 1000), n,
                     state == NW_GAME_FATAL ? nw_game_error() : "it took too long");
    } else {
        struct mallinfo mem = mallinfo();
        double secs = (double)(nw_vt.end - nw_vt.start) / 1e9, mean = (double)nw_vt_mean(nw_vt.us, n);
        unsigned packets = (unsigned)SDL_max(nw_vr.packets, 1);
        qsort(nw_vt.us, (size_t)n, sizeof(*nw_vt.us), nw_vt_cmp);
        SDL_snprintf(line, sizeof(line),
                     "%-8s %4.1f fps  game %4.1f max %4.1f skin %3.1f sound %2.0f%%\n"
                     "#  p95 %.1f, steps a frame %.2f, clock %.1f Hz, sound behind %d us, cmds %d (max %u), skins %d, "
                     "skin verts %d (max %u), triangles %d, textures %d KB, meshes %d KB, heap %d KB\n",
                     level, n / secs, mean, nw_vt.us[n - 1] / 1000.0, (double)nw_vr.us / packets / 1000.0,
                     sound / secs / 1e4, nw_vt.us[n * 95 / 100] / 1000.0, (double)(nw_vt.edge1 - nw_vt.edge0) / n,
                     (double)(nw_vt.edge1 - nw_vt.edge0) / secs, behind, (int)(nw_vr.cmds / packets),
                     (unsigned)nw_vr.max_cmds, (int)(nw_vr.skins / packets), (int)(nw_vr.skin_verts / packets),
                     (unsigned)nw_vr.max_skin_verts, (int)(nw_vr.tris / packets), (int)(nw_vr.tex_bytes >> 10),
                     (int)(nw_vr.mesh_bytes >> 10), (int)(mem.uordblks >> 10));
    }
    nw_vt_append(line);
    nw_vt_set_state(index + 1, false);
    nw_vt_restart();
}

static void nw_vt_summary(void)
{
    char text[256];
    int row = 3;
    nw_vt_title();
    nw_screen_print(row++, NW_SCREEN_GREY, "Frame rate before drawing; game and skin in ms a frame");
    row++;
    FILE *f = fopen(NW_VT_RESULTS, "r");
    while (f && fgets(text, sizeof(text), f) && row < 17) {
        if (text[0] == '#') {
            /* a detail line, which may be longer than text */
            while (!SDL_strchr(text, '\n') && fgets(text, sizeof(text), f)) {
            }
            continue;
        }
        text[strcspn(text, "\n")] = '\0';
        nw_screen_print(row++, SDL_strstr(text, "FAILED") || SDL_strstr(text, "CRASHED") ? NW_SCREEN_RED : NW_SCREEN_GREEN,
                        "%s", text);
    }
    if (f) {
        fclose(f);
    }
    nw_screen_print(18, NW_SCREEN_WHITE, "Done. A photo of this screen is enough, but the file");
    nw_screen_print(19, NW_SCREEN_WHITE, NW_VT_RESULTS " says more.");
    nw_screen_print(21, NW_SCREEN_WHITE, "Triangle: run it again    X: exit");
    nw_screen_show();
    uint32_t down = nw_vt_wait(SCE_CTRL_CROSS | SCE_CTRL_TRIANGLE);
    remove(NW_VT_STATE);
    if (down & SCE_CTRL_TRIANGLE) {
        nw_vt_restart();
    }
}

int main(void)
{
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    nw_screen_init();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir(NW_VT_BASE, 0777);
    sceIoMkdir(NW_VT_ROOT NW_PATHS_IMPORT, 0777);
    sceIoMkdir(NW_VT_ROOT NW_PATHS_SAVES, 0777);
    SDL_SetMainReady();
    if (!SDL_Init(0)) {
        nw_vt_fail("SDL did not start.", SDL_GetError());
    }
    nw_log_init(0, NULL);
    nw_log_open(NW_VT_ROOT);
    nw_game_on_fatal(nw_crash_fatal);
    if (!nw_extract_has_disc(NW_VT_ROOT)) {
        nw_vt_import();
    }
    bool started;
    int level = nw_vt_state(&started);
    if (level < 0) {
        nw_vt_title();
        nw_screen_print(3, NW_SCREEN_WHITE, "This plays %d levels by itself, without a picture,",
                        (int)SDL_arraysize(nw_vt_levels));
        nw_screen_print(4, NW_SCREEN_WHITE, "at real speed, and shows the frame rate it could reach.");
        nw_screen_print(6, NW_SCREEN_WHITE, "The app restarts between levels. If it crashes, open it");
        nw_screen_print(7, NW_SCREEN_WHITE, "again: it goes on with the next level.");
        nw_screen_print(10, NW_SCREEN_ORANGE, "X: start");
        nw_screen_show();
        nw_vt_wait(SCE_CTRL_CROSS);
        remove(NW_VT_RESULTS);
        char head[128];
        SDL_snprintf(head, sizeof(head), "# %s, test 2, CPU %d MHz, float %s\n", nw_build_name, scePowerGetArmClockFrequency(),
#ifdef NW_NATIVE_FLOAT
                     "native"
#else
                     "EE"
#endif
        );
        nw_vt_append(head);
        level = 0;
    } else if (started) {
        char line[64];
        SDL_snprintf(line, sizeof(line), "%-9s CRASHED\n",
                     level < (int)SDL_arraysize(nw_vt_levels) ? nw_vt_levels[level] : "?");
        nw_vt_append(line);
        nw_vt_set_state(++level, false);
    }
    if (level < (int)SDL_arraysize(nw_vt_levels)) {
        nw_vt_level(level);
    }
    nw_vt_summary();
    nw_log_close(0);
    sceKernelExitProcess(0);
    return 0;
}
