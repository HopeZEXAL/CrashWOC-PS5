/* The Vita's timing test on a PC or an emulated ARM: nuworld_bench <root> <level> <warmup> <frames>
 * Prints a hash of what the frames would have drawn, to tell a faster build from a different one. */
#include <fenv.h>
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
#include "audio/spu2.h"
#include "data/convert.h"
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

#include "gpu_gl.h"
#include "render.h"

int nw_game_main(int argc, char **argv);
extern int LANGUAGEOPTION;
void BGLoadLevel(void);

static char arg0[] = "cdrom0:\\SLES_503.86;1";
static char *args[] = { arg0, NULL };
static const char *level_name;
static int warmup, frames, seen, verbose;
static uint64_t hash = 14695981039346656037ull, start, last, worst;
static SDL_AtomicInt done;

/* Words, from their lowest byte whatever the host's order. */
static void mix(const void *data, size_t n)
{
    const uint32_t *p = data;
    for (size_t i = 0; i < n / 4; i++) {
        for (int k = 0; k < 32; k += 8) {
            hash = (hash ^ (p[i] >> k & 0xFF)) * 1099511628211ull;
        }
    }
}

/* BENCH_DUMP=<file>: what every frame asks of a renderer as text, to compare a big-endian host's with this one's. */
static FILE *dump_file;

static void dump_floats(const char *what, const float *f, size_t n)
{
    fprintf(dump_file, "%s", what);
    for (size_t i = 0; i < n; i++) {
        fprintf(dump_file, " %.6g", (double)f[i]);
    }
    fputc('\n', dump_file);
}

static void dump_mesh(const NwGpuMesh *m)
{
    enum { SEEN = 65536 };
    static const void *seen[SEEN];
    size_t at = ((uintptr_t)m >> 4) % SEEN;
    uint64_t sum = 14695981039346656037ull;
    for (; seen[at]; at = (at + 1) % SEEN) {
        if (seen[at] == m) {
            return;
        }
    }
    seen[at] = m;
    for (uint32_t i = 0; i < m->mesh.nverts; i++) {
        const NwVifVertex *v = &m->mesh.verts[i];
        uint32_t w[4];
        memcpy(w, v->pos, sizeof(w));
        for (int k = 0; k < 4; k++) {
            sum = (sum ^ w[k]) * 1099511628211ull;
            sum = (sum ^ (uint16_t)v->tex[k]) * 1099511628211ull;
            sum = (sum ^ v->col[k]) * 1099511628211ull;
        }
    }
    for (uint32_t i = 0; i < m->mesh.ntris * 3; i++) {
        sum = (sum ^ m->mesh.tris[i]) * 1099511628211ull;
    }
    fprintf(dump_file, "  mesh %u %u %016llx\n", m->mesh.nverts, m->mesh.ntris, (unsigned long long)sum);
}

static void dump_tex(const NwGpuTex *t)
{
    uint64_t sum = 14695981039346656037ull;
    if (!t) {
        return;
    }
    for (uint32_t i = 0; i < t->tex.ncolours; i++) {
        for (int k = 0; k < 4; k++) {
            sum = (sum ^ t->tex.clut[i][k]) * 1099511628211ull;
        }
    }
    const NwTexLevel *l = &t->tex.levels[0];
    const size_t n = l->texels ? (size_t)l->width * l->height * (t->tex.ncolours ? 1 : 4) : 0;
    for (size_t i = 0; i < n; i += 7) {
        sum = (sum ^ l->texels[i]) * 1099511628211ull;
    }
    fprintf(dump_file, "  tex %u %ux%u %u %016llx\n", t->tex.type, l->width, l->height, t->tex.ncolours,
            (unsigned long long)sum);
}

static void dump(const NwPacket *p, int n)
{
    fprintf(dump_file, "FRAME %d cmds %u\n", n, p->ncmds);
    for (uint32_t i = 0; i < p->nviews; i++) {
        dump_floats(" view", p->views[i].vs, 16);
        dump_floats(" faceon", p->views[i].faceon, 4);
    }
    for (uint32_t i = 0; i < p->nmtls; i++) {
        const NwMtlSnap *m = &p->mtls[i];
        fprintf(dump_file, " mtl abe %d alpha %02x ztst %d zmsk %d ate %d atst %d aref %d afail %d mm %d %d %d %d %d w %d %d row %d %d surf %d wrap %d\n",
                m->gs.abe, m->gs.alpha, m->gs.ztst, m->gs.zmsk, m->gs.ate, m->gs.atst, m->gs.aref, m->gs.afail, m->gs.mmag,
                m->gs.mmin, m->gs.mxl, m->gs.l, m->gs.k, m->gs.wms, m->gs.wmt, m->row[0], m->row[1], m->surf.addr, m->wrap);
        dump_floats("  diffuse", m->diffuse, 4);
        dump_floats("  vu", m->vu, 8);
        dump_tex(m->tex);
    }
    for (uint32_t i = 0; i < p->nlights; i++) {
        dump_floats(" light", (const float *)&p->lights[i], sizeof(NwLights) / 4);
    }
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        const bool world = c->op != NW_CMD_CLEAR && c->op != NW_CMD_RECT && c->op != NW_CMD_TARGET && c->op != NW_CMD_VOLUMES &&
                           c->op != NW_CMD_WAVES;
        fprintf(dump_file, " cmd %d view %u mtl %d light %d %s", c->op, c->view, (int)c->mtl, (int)c->light,
                world && c->mpg ? ((const NwVuProg *)c->mpg)->name : "-");
        if (c->op == NW_CMD_CLEAR) {
            fprintf(dump_file, " %02x%02x%02x%02x z %x mask %d\n", c->clear.rgba[0], c->clear.rgba[1], c->clear.rgba[2],
                    c->clear.rgba[3], c->clear.z, c->clear.mask);
        } else if (c->op == NW_CMD_RECT) {
            fprintf(dump_file, " %d %d %d %d %02x%02x%02x%02x\n", c->rect.xy[0], c->rect.xy[1], c->rect.xy[2], c->rect.xy[3],
                    c->rect.rgba[0], c->rect.rgba[1], c->rect.rgba[2], c->rect.rgba[3]);
        } else if (world) {
            fprintf(dump_file, " count %u weights %u mode %d alpha %x stencil %d exact %d\n", c->count, c->nweights, c->mode,
                    c->alpha, c->stencil, c->exact);
            dump_floats("  local", c->local, 16);
            if (c->op == NW_CMD_DRAW || c->op == NW_CMD_DRAW_OT) {
                dump_mesh(c->mesh);
            }
        } else {
            fputc('\n', dump_file);
        }
    }
    dump_floats(" weights", p->weights, p->nweights);
    for (uint32_t i = 0; i < p->njoints; i++) {
        dump_floats(" joint", p->joints[i], 16);
    }
    for (uint32_t i = 0; i < p->nverts; i++) {
        const NwVuSpriteVertex *v = &p->verts[i];
        fprintf(dump_file, " vert %02x%02x%02x%02x", v->col[0], v->col[1], v->col[2], v->col[3]);
        dump_floats("", v->pos, sizeof(v->pos) / 4);
        dump_floats("  tex", v->tex, sizeof(v->tex) / 4);
    }
    for (uint32_t i = 0; i < p->nptls; i++) {
        dump_floats(" ptl", p->ptls[i].pos, 8);
    }
    for (uint32_t i = 0; i < p->nptllists; i++) {
        const NwPtlList *l = &p->ptllists[i];
        dump_floats(" ptllist", l->head, 4);
        for (int e = 0; e < 64; e++) {
            fprintf(dump_file, "  tri");
            for (int k = 0; k < 8; k++) {
                fprintf(dump_file, " %08x", l->tri[e][k]);
            }
            fputc('\n', dump_file);
        }
    }
    for (uint32_t i = 0; i < p->nzcluts; i++) {
        fprintf(dump_file, " zclut %08x %08x shift %u base %x far %x near %x\n", p->zcluts[i].clut[0], p->zcluts[i].clut[128],
                p->zcluts[i].shift, p->zcluts[i].base, p->zcluts[i].far, p->zcluts[i].near);
    }
    for (uint32_t i = 0; i < p->nwaves; i++) {
        dump_floats(" waves", p->waves[i].wave[0], 128);
    }
}

/* BENCH_STATS: what the last frame asks of a renderer. */
static void stats(const NwPacket *p)
{
    static const char *const ops[] = { "draw", "draw_ot", "clear", "rect", "sprites", "target", "skin", "verts",
                                       "particles", "volumes", "waves" };
    int32_t target = NW_SURF_BACK;
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        if (c->op == NW_CMD_TARGET) {
            target = c->target.surf.addr;
            printf("S target %d %dx%d zback %d tcc %d\n", target, c->target.width, c->target.height, c->target.zback,
                   c->target.surf.tcc);
            continue;
        }
        const NwMtlSnap *m = c->mtl != NW_MTL_NONE && c->op != NW_CMD_CLEAR ? &p->mtls[c->mtl] : NULL;
        const NwVuProg *mpg = c->mpg;
        char mtl[160] = "no material";
        if (m) {
            snprintf(mtl, sizeof(mtl), "abe %d alpha %02x ztst %d zmsk %d ate %d atst %d aref %d afail %d surf %d%s", m->gs.abe,
                     m->gs.alpha, m->gs.ztst, m->gs.zmsk, m->gs.ate, m->gs.atst, m->gs.aref, m->gs.afail, m->surf.addr,
                     m->tex ? m->tex->tex.ncolours ? " clut" : " rgba" : " notex");
        }
        bool world = c->op != NW_CMD_CLEAR && c->op != NW_CMD_RECT && c->op != NW_CMD_WAVES && c->op != NW_CMD_VOLUMES;
        printf("S t%d %s %s mode %d ex %d st %d zc %d sil %d nw %d | %s\n", target, ops[c->op],
               world && mpg ? mpg->name : "-", world ? c->mode : 0, world && c->exact, world ? c->stencil : 0,
               world && c->zclut != 0, world && c->silhouette && c->op == NW_CMD_VERTS, world ? (int)c->nweights : 0, mtl);
    }
    printf("S packet verts %u ptls %u lists %u idx %u joints %u mtls %u\n", p->nverts, p->nptls, p->nptllists, p->nidx,
           p->njoints, p->nmtls);
}

/* BENCH_SHOT=<file prefix>: the main thread draws every frame with the Vita's renderer while the game waits, and saves
 * the last. */
static const char *shot;
static SDL_Semaphore *drawn, *swapped;

/* The level "boot": the game's own start, with START and X pressed in turn from BENCH_PRESS (frames) on. */
static bool booting;

static bool arrived(void)
{
    static int frame;
    if (!booting) {
        return nw_level_arrived();
    }
    const char *from = getenv("BENCH_PRESS");
    NwPadInput in = { .lx = 128, .ly = 128, .rx = 128, .ry = 128 };
    if (from && ++frame > atoi(from)) {
        const int k = (frame - atoi(from)) % 80;
        in.buttons = k < 4 ? NW_PAD_START : k >= 40 && k < 44 ? NW_PAD_CROSS : 0;
    }
    nw_pad_set(&in);
    return true;
}

static void on_swap_draw(void)
{
    static int left;
    if (arrived() && ++left == warmup + frames) {
        SDL_SetAtomicInt(&done, 1);
    }
    SDL_SignalSemaphore(swapped);
    SDL_WaitSemaphore(drawn);
}

/* BENCH_STATE=<frame>:<file>: the game's variables at that frame, as the PS2 lays them out where a type is known. */
static FILE *state_file;

static void *state_ptr(NwXCtx *ctx, uint32_t a, const NwType *t, const char *site)
{
    (void)ctx, (void)a, (void)t, (void)site;
    return NULL;
}

static uint32_t state_ptr_out(NwXCtx *ctx, const void *p, const NwType *t, const char *site)
{
    uint32_t at;
    (void)ctx, (void)t, (void)site;
    return nw_image_ps2(p, &at) ? at : 0xEEEEEEEE;
}

static uint32_t state_addr_out(NwXCtx *ctx, uintptr_t v, const char *site)
{
    return v <= UINT32_MAX && v < 0x100000 ? (uint32_t)v : state_ptr_out(ctx, (const void *)v, NULL, site);
}

static uint32_t state_fn_out(NwXCtx *ctx, NwFuncPtr fn, const char *site)
{
    (void)ctx, (void)fn, (void)site;
    return 0xFFFFFFFE;
}

static void state_obj(const NwImageObj *o, void *user)
{
    static NwXCtx ctx = { .ptr_in = state_ptr, .ptr_out = state_ptr_out, .addr_out = state_addr_out, .vutext_out = state_fn_out };
    static uint8_t rec[1 << 20];
    (void)user;
    const bool typed = o->type && o->type->xr && o->type->ps2_size && o->type->ps2_size <= sizeof(rec) && o->count;
    const size_t each = typed ? o->type->ps2_size : 0, n = typed ? each * o->count : o->size;
    fprintf(state_file, "%s %zu %d %s\n", o->name, n, typed, o->type ? o->type->name : "-");
    if (!typed) {
        fwrite(o->host, 1, n, state_file);
        return;
    }
    for (uint32_t i = 0; i < o->count; i++) {
        nw_xr(&ctx, o->type, rec, (const char *)o->host + i * o->type->host_size, o->name);
        fwrite(rec, 1, each, state_file);
    }
}

static void state(int n)
{
    const char *want = getenv("BENCH_STATE"), *file = want ? strchr(want, ':') : NULL;
    if (file && atoi(want) == n && (state_file = fopen(file + 1, "wb"))) {
        nw_image_each(state_obj, NULL);
        fclose(state_file);
    }
}

static void on_swap(void)
{
    static NwGpuJob *jobs;
    static uint32_t cap;
    uint64_t now = SDL_GetTicksNS();
    const NwPacket *p = nw_packet_take();
    if (arrived()) {
        int n = seen++ - warmup;
        state(n);
        if (n == 0) {
            start = SDL_GetTicksNS();
            CALLGRIND_START_INSTRUMENTATION;
        }
        if (n > 0 && n <= frames) {
            CALLGRIND_TOGGLE_COLLECT;
            worst = SDL_max(worst, now - last);
            if (p && n == frames && getenv("BENCH_STATS")) {
                stats(p);
            }
            if (p && dump_file) {
#ifdef __powerpc__ /* printf goes by the game's rounding there */
                const int round = fegetround();
                fesetround(FE_TONEAREST);
                dump(p, n);
                fesetround(round);
#else
                dump(p, n);
#endif
            }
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
            if (dump_file) {
                fclose(dump_file);
            }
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

/* BENCH_AUDIO=<file>: the SPU's sound, 16-bit little-endian stereo. */
static FILE *audio_file;

static void audio_out(void *user, const int16_t *frames, unsigned count)
{
    (void)user;
    for (unsigned i = 0; i < count * 2; i++) {
        fputc(frames[i] & 0xFF, audio_file);
        fputc(frames[i] >> 8 & 0xFF, audio_file);
    }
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
    if (getenv("BENCH_AUDIO") && (audio_file = fopen(getenv("BENCH_AUDIO"), "wb"))) {
        nw_spu2_set_output(audio_out, NULL);
    }
    if (getenv("BENCH_SOUND_THREAD") && !nw_nusound_start_thread()) {
        return fail("sound thread");
    }
    nw_ee_set_disc_loader(BGLoadLevel);
    booting = SDL_strcmp(argv[2], "boot") == 0;
    if (!booting && !nw_level_start(argv[2])) {
        return fail("level");
    }
    if (!booting && !nw_pad_script_start(&vfs, "auto", nw_level_final(), hz) && !nw_pad_script_start(&vfs, "sweep", 0, hz)) {
        return fail("pad script");
    }
    nw_stub_set_continue(true);
    if (getenv("BENCH_DUMP") && !(dump_file = fopen(getenv("BENCH_DUMP"), "w"))) {
        return fail("BENCH_DUMP");
    }
    shot = getenv("BENCH_SHOT");
    if (shot) {
        drawn = SDL_CreateSemaphore(0);
        swapped = SDL_CreateSemaphore(0);
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO) || !gpu_gl_open() || !nv_render_init()) {
            return fail("OpenGL");
        }
    }
    nw_game_on_swap(shot ? on_swap_draw : on_swap);
    if (!nw_game_start(nw_game_main, 1, args)) {
        return fail("game");
    }
    while (shot && nw_game_state() == NW_GAME_RUNNING) {
        if (!SDL_WaitSemaphoreTimeout(swapped, 100)) {
            continue;
        }
        nv_render_frame();
        if (SDL_GetAtomicInt(&done)) {
            char file[512];
            NvStats st = nv_render_stats();
            snprintf(file, sizeof(file), "%s%s.png", shot, argv[2]);
            printf("%s: vblank %d, %u draws, %u triangles, %u skin vertices, %u dropped, %u us: %s\n", argv[2],
                   nv_render_packet() ? nv_render_packet()->vbcnt : -1, st.draws, st.tris, st.skin_verts, st.dropped,
                   st.cpu_us, gpu_gl_save(file) ? file : SDL_GetError());
            fflush(stdout);
            _exit(0);
        }
        SDL_SignalSemaphore(drawn);
    }
    while (!SDL_GetAtomicInt(&done)) {
        if (nw_game_state() != NW_GAME_RUNNING) {
            fprintf(stderr, "stopped: %s\n", nw_game_error());
            return 1;
        }
        SDL_Delay(5);
    }
    if (audio_file) {
        fflush(audio_file);
    }
    _exit(0);
}
