/* CrashWOC-PS3: the console's src/main.c, after vita/src/main.c. The game has a thread, the renderer (this one) another; the
 * sound's goes before both on the console's two. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <sys/process.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <sysutil/sysutil.h>

#include "audio/nusound.h"
#include "data/image.h"
#include "frontend/settings.h"
#include "gameplay/previews.h"
#include "gpu.h"
#include "gpu_rsx.h"
#include "options.h"
#include "overlay.h"
#include "pads.h"
#include "platform/audio.h"
#include "platform/buildid.h"
#include "platform/crash.h"
#include "platform/log.h"
#include "platform/paths.h"
#include "port/game.h"
#include "port/hz.h"
#include "port/level.h"
#include "port/ps2video.h"
#include "port/rev.h"
#include "port/saves.h"
#include "port/stub.h"
#include "port/wide.h"
#include "render.h"
#include "rsx_heap.h"
#include "screen.h"
#include "shim/shim.h"
#include "vfs/extract.h"
#include "trace.h"
#include "vfs/vfs.h"

/* The main thread's priority and stack. */
SYS_PROCESS_PARAM(1001, 0x100000)

void nw_screen_again(void); /* screen.c: the same text, so that the title goes on showing pictures */

#define NW_VT_ROOT "/dev_hdd0/game/NWCRASH01/USRDIR/"
#define NW_VT_USB 8 /* /dev_usb000 to /dev_usb007 */

int nw_game_main(int argc, char **argv);
extern int LANGUAGEOPTION;
extern volatile int bgload_complete;
extern uint16_t plr_items; /* src/game/game.c */
extern int64_t frameout_count;
extern int GlobalTimer; /* a gtimer_s, whose first member counts the game's steps */
void BGLoadLevel(void);

static char nw_vt_arg0[] = "cdrom0:\\SLES_503.86;1";
static char *nw_vt_argv[] = { nw_vt_arg0, NULL };

static bool nw_vt_leave; /* the player ends the game from the PS button's menu */

static void nw_vt_system(u64 status, u64 param, void *user)
{
    (void)param, (void)user;
    nw_vt_leave |= status == SYSUTIL_EXIT_GAME;
}

static _Noreturn void nw_vt_exit(int code);

static void nw_vt_title(void)
{
    nw_screen_clear();
    nw_screen_print(0, NW_SCREEN_ORANGE, "CrashWOC-PS3");
    if (nw_trace_last()) {
        nw_screen_print(1, NW_SCREEN_GREY, "The last start stopped at: %s", nw_trace_last());
    }
}

/* The system's messages; ends the title when it is asked to. */
static void nw_vt_poll(void)
{
    sysUtilCheckCallback();
    if (nw_vt_leave) {
        nw_vt_exit(0);
    }
}

static _Noreturn void nw_vt_exit(int code)
{
    nw_pads_rumble(0, 0, 0);
    nw_log_close(code);
    nw_trace_close();
    exit(code);
}

/* Waits for one of the buttons (NW_PAD_*), pressed anew. */
static uint32_t nw_vt_ask(uint32_t buttons)
{
    NwVitaPad pad = { .buttons = (uint16_t)buttons };
    for (bool up = false; !up || !(pad.buttons & buttons); up |= !(pad.buttons & buttons)) {
        SDL_Delay(16);
        nw_trace_beat();
        nw_vt_poll();
        nw_screen_again();
        nw_pads_read(&pad, 25);
    }
    return pad.buttons & buttons;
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
    nw_screen_print(15, NW_SCREEN_GREY, "The log is %s", nw_trace_path());
    nw_screen_print(17, NW_SCREEN_WHITE, "X: exit");
    nw_screen_show();
    nw_vt_ask(NW_PAD_CROSS);
    nw_vt_exit(1);
}

static const char *nw_vt_doing = "Importing the disc";

static bool nw_vt_progress(void *user, uint64_t done, uint64_t total)
{
    int *percent = user, now = total ? (int)(done * 100 / total) : 100;
    nw_trace_beat();
    if (now == *percent) {
        nw_vt_poll();
        nw_screen_again();
    } else {
        *percent = now;
        if (now % 10 == 0) {
            nw_trace("import %d%%", now);
        }
        nw_vt_poll();
        nw_vt_title();
        nw_screen_print(3, NW_SCREEN_WHITE, "%s: %d%%", nw_vt_doing, now);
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

/* A folder with a disc's files: the one given, or one in it. */
static SDL_EnumerationResult SDLCALL nw_vt_folder(void *user, const char *dir, const char *name)
{
    char *path = NULL, *cnf = NULL;
    SDL_EnumerationResult next = SDL_ENUM_CONTINUE;
    if (name[0] != '.' && SDL_asprintf(&path, "%s%s", dir, name) >= 0 && SDL_asprintf(&cnf, "%s/SYSTEM.CNF", path) >= 0 &&
        SDL_GetPathInfo(cnf, NULL)) {
        *(char **)user = path;
        path = NULL;
        next = SDL_ENUM_SUCCESS;
    }
    SDL_free(cnf);
    SDL_free(path);
    return next;
}

/* The disc to import: an image or a folder of its files, in the title's import folder or on a USB drive. */
static char *nw_vt_find(bool *folder)
{
    char *found = NULL;
    for (int i = -1; i < NW_VT_USB; i++) {
        static const char *const places[] = { "", "import/", "crashwoc/", "PS3/" };
        for (size_t k = 0; k < (i < 0 ? 1 : SDL_arraysize(places)); k++) {
            char dir[64];
            if (i < 0) {
                SDL_strlcpy(dir, NW_VT_ROOT NW_PATHS_IMPORT "/", sizeof(dir));
            } else {
                SDL_snprintf(dir, sizeof(dir), "/dev_usb%03d/%s", i, places[k]);
            }
            if (!SDL_GetPathInfo(dir, NULL)) {
                continue;
            }
            char cnf[80];
            SDL_snprintf(cnf, sizeof(cnf), "%sSYSTEM.CNF", dir);
            *folder = true;
            if (SDL_GetPathInfo(cnf, NULL)) {
                return SDL_strdup(dir);
            }
            SDL_EnumerateDirectory(dir, nw_vt_folder, &found);
            if (found) {
                return found;
            }
            *folder = false;
            SDL_EnumerateDirectory(dir, nw_vt_image, &found);
            if (found) {
                return found;
            }
        }
    }
    return NULL;
}

static void nw_vt_import(void)
{
    bool folder = false;
    char *from;
    int looks = 0;
    while (nw_trace("looking for the disc"), !(from = nw_vt_find(&folder))) {
        nw_vt_title();
        if (looks++) {
            nw_screen_print(12, NW_SCREEN_RED, "Looked %d times: nothing found.", looks);
        }
        nw_screen_print(3, NW_SCREEN_WHITE, "No game disc yet.");
        nw_screen_print(5, NW_SCREEN_WHITE, "Put your own Crash Bandicoot: The Wrath of Cortex");
        nw_screen_print(6, NW_SCREEN_WHITE, "(PlayStation 2) on a USB drive: the disc image");
        nw_screen_print(7, NW_SCREEN_WHITE, "(.iso, or .cue with .bin), or a folder of its files.");
        nw_screen_print(9, NW_SCREEN_GREY, "Or send it by FTP to");
        nw_screen_print(10, NW_SCREEN_GREY, NW_VT_ROOT NW_PATHS_IMPORT "/");
        nw_screen_print(13, NW_SCREEN_ORANGE, "X:      look again");
        nw_screen_print(15, NW_SCREEN_WHITE, "CIRCLE: exit");
        nw_screen_show();
        if (nw_vt_ask(NW_PAD_CROSS | NW_PAD_CIRCLE) & NW_PAD_CIRCLE) {
            nw_vt_exit(0);
        }
    }
    nw_log_info(NW_LOG_APP, "importing %s", from);
    int percent = -1;
    const NwManifest *m = NULL;
    if (folder) {
        m = nw_extract_folder(from, nw_disc_manifests, NW_VT_ROOT, nw_vt_progress, &percent);
    } else {
        NwDisc disc;
        NwIso iso;
        if (nw_disc_open(&disc, from)) {
            if (nw_iso_index(&iso, &disc)) {
                m = nw_extract_disc(&disc, &iso, nw_disc_manifests, NW_VT_ROOT, nw_vt_progress, &percent);
                nw_iso_free(&iso);
            }
            nw_disc_close(&disc);
        }
    }
    if (!m) {
        nw_vt_fail("The disc could not be imported.", SDL_GetError());
    }
    nw_log_info(NW_LOG_APP, "imported: %s", m->name);
    SDL_free(from);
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

/* src/main.c's nw_boot_prepare. */
static void nw_vt_prepare(const NwSettings *settings)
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
    nw_log_info(NW_LOG_LOAD, "disc: %s at %d Hz, revision %s", vfs.manifest->name, hz, nw_rev_name());
    nw_hz_patch();
    nw_rev_patch(hz);
    if (!nw_game_init(NW_CLOCK_REALTIME, (unsigned)hz)) {
        nw_vt_fail("No clock.", SDL_GetError());
    }
    nw_nusound_init(&vfs, nw_game_us);
    nw_nusound_set_hardware_speed(settings->hardware_speed);
    nw_ee_set_disc_loader(BGLoadLevel);
#ifdef NW_PS3_LEVEL_TXT
    char *level = SDL_LoadFile(NW_VT_ROOT "level.txt", NULL);
    if (level && !nw_level_start(level)) {
        nw_vt_fail("The disc has no such level.", level);
    }
#endif
}

static void nw_vt_stick(int deadzone, uint8_t *x, uint8_t *y)
{
    const float fx = (float)(*x - 128) / 127.0f, fy = (float)(*y - 128) / 127.0f, r = SDL_sqrtf(fx * fx + fy * fy);
    const float dz = (float)deadzone / 100.0f, k = r > dz ? (r - dz) / (1.0f - dz) / r : 0.0f;
    if (deadzone > 0) {
        *x = (uint8_t)(128 + SDL_lroundf(SDL_clamp(fx * k, -1.0f, 1.0f) * 127.0f));
        *y = (uint8_t)(128 + SDL_lroundf(SDL_clamp(fy * k, -1.0f, 1.0f) * 127.0f));
    }
}

/* SELECT with the D-pad's left: the frame rate. */
static void nw_vt_pad(NwSettings *settings)
{
    static bool held, controller, asked;
    NwVitaPad pad;
    if (!nw_pads_read(&pad, settings->controls.trigger_press)) {
        return;
    }
    if (!asked) { /* the start's log line has it */
        controller = nw_pads_controller();
        asked = true;
    }
    if (nw_pads_controller() != controller) {
        controller = !controller;
        nw_log_info(NW_LOG_APP, "played with: %s", nw_pads_name());
        nv_overlay_say(controller ? "Controller connected" : "Controller disconnected");
    }
    const bool combo = pad.buttons & NW_PAD_SELECT && pad.buttons & NW_PAD_LEFT;
    if (combo && !held) {
        nv_overlay_toggle();
    }
    held = combo;
    NwPadInput in = { .buttons = pad.buttons, .lx = pad.lx, .ly = pad.ly, .rx = pad.rx, .ry = pad.ry, .l2 = pad.l2, .r2 = pad.r2 };
    nw_vt_stick(settings->controls.left_deadzone, &in.lx, &in.ly);
    nw_vt_stick(settings->controls.right_deadzone, &in.rx, &in.ry);
    if (combo) {
        in.buttons &= (uint16_t)~(NW_PAD_SELECT | NW_PAD_LEFT);
    }
    nw_pad_set(&in);
    uint8_t small, big;
    nw_pad_motors(&small, &big);
    nw_pads_rumble(small, big, settings->controls.rumble);
}

static void nw_vt_graphics(void)
{
    if (!nv_gpu_init() || !nv_render_init()) {
        nw_vt_fail("The graphics did not start.", nv_rsx_error()[0] ? nv_rsx_error() : "See the log.");
    }
}

/* Once a second for the screen, every ten for the log. */
/* How smoothly a loading screen ran: one line for each. */
static void nw_vt_measure_load(bool drawn)
{
    static uint64_t since, last, longest;
    static unsigned frames;
    const uint64_t now = SDL_GetTicksNS();
    if (bgload_complete) {
        if (since && now - since > SDL_NS_PER_SECOND / 2) {
            nw_log_info(NW_LOG_GFX, "a loading screen: %.1f s at %.0f FPS, longest stop %d ms", (now - since) / 1e9,
                        frames * 1e9 / (double)(now - since), (int)(longest / 1000000));
        }
        since = 0;
        return;
    }
    if (!since) {
        since = last = now;
        frames = 0;
        longest = 0;
    }
    if (drawn) {
        longest = SDL_max(longest, now - last);
        last = now;
        frames++;
    }
}

static void nw_vt_measure(bool drawn)
{
    static uint64_t since, edges;
    static unsigned steps;
    static unsigned frames, seconds;
    static uint32_t cpu, wait, slowest;
    static uint64_t parts[NV_TIMES], gpu, copies;
    static unsigned drawn_since;
    static uint32_t draws, tris;
    uint64_t now = SDL_GetTicksNS();
    if (drawn) {
        NvStats s = nv_render_stats();
        copies += s.copies;
        frames++;
        cpu += s.cpu_us;
        wait += s.wait_us;
        drawn_since++;
        for (int i = 0; i < NV_TIMES; i++) {
            parts[i] += s.ns[i];
        }
        gpu += s.gpu_us;
        slowest = SDL_max(slowest, s.cpu_us);
        draws = s.draws;
        tris = s.tris;
    }
    if (now - since < SDL_NS_PER_SECOND) {
        return;
    }
    double secs = (double)(now - since) / 1e9;
    uint64_t e = nw_game_edges();
    char text[128];
    SDL_snprintf(text, sizeof(text), "%.0f FPS  speed %.0f%%  draw %.1f  wait %.1f  %u draws %uk tris",
                 frames / secs, ((unsigned)GlobalTimer - steps) / secs / 0.6, frames ? cpu / 1000.0 / frames : 0.0, frames ? wait / 1000.0 / frames : 0.0, (unsigned)draws, (unsigned)(tris / 1000));
    nv_overlay_text(text);
    if (since && ++seconds % 10 == 0) {
        struct mallinfo mem = mallinfo();
        nw_log_info(NW_LOG_GFX, "%s, slowest %.1f ms, game at %.1f Hz, heap %d MB, sound %d ms", text, slowest / 1000.0,
                    (double)(e - edges) / secs, (int)(mem.uordblks >> 20), nw_nusound_thread_us(NULL) / 1000);
        if (drawn_since) {
            const double each = 1e6 * drawn_since;
            nw_log_info(NW_LOG_GFX, "  of a frame's drawing: meshes %.1f ms, characters %.1f, particles %.1f, loose triangles %.1f, waiting for the GPU %.1f; %.1f copies of it for the glass",
                        (double)parts[NV_TIME_MESHES] / each, (double)parts[NV_TIME_SKINS] / each,
                        (double)parts[NV_TIME_PARTICLES] / each, (double)parts[NV_TIME_VERTS] / each,
                        (double)gpu / 1000.0 / drawn_since, (double)copies / drawn_since);
        }
        NvHeapState rsx;
        nv_heap_state(&rsx);
        nw_log_info(NW_LOG_GFX, "  graphics memory: %u MB in %u pieces, %u MB free in %u, the largest %u MB", (unsigned)(rsx.used >> 20),
                    (unsigned)rsx.pieces, (unsigned)(rsx.free >> 20), (unsigned)rsx.holes, (unsigned)(rsx.largest >> 20));
        int busy = 0, steps = 0, scene = 0;
        const int games = nw_ps2video_busy(&busy, &steps, &scene);
        if (games) {
            nw_log_info(NW_LOG_GAME, "  the game made %d frames: %.1f ms each, %.1f its steps, %.1f its scene, %.2f waiting for the sound; sound held %d ms, left out %d ms", games,
                        busy / 1000.0 / games, steps / 1000.0 / games, scene / 1000.0 / games,
                        nw_nusound_waited_us() / 1000.0 / games, nw_nusound_held_ms(), nw_audio_left_out_ms());
    static char played[600];
    nw_nusound_played(played, sizeof(played));
    nw_log_info(NW_LOG_GAME, "sounds started:%s", played[0] ? played : " none");
        }
        slowest = drawn_since = 0;
        gpu = 0;
        copies = 0;
        SDL_zeroa(parts);
    }
    since = now;
    edges = e;
    steps = (unsigned)GlobalTimer;
    frames = 0;
    cpu = wait = 0;
}

int main(void)
{
    nw_trace_open();
    nw_trace("start");
    const bool picture = nw_screen_init();
    nw_trace("controllers");
    nw_pads_init();
    sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, nw_vt_system, NULL);
    SDL_CreateDirectory(NW_VT_ROOT NW_PATHS_IMPORT);
    SDL_CreateDirectory(NW_VT_ROOT NW_PATHS_SAVES);
    SDL_SetMainReady();
    nw_trace("SDL and the log");
    const bool started = SDL_Init(0);
    nw_log_init(0, NULL);
    nw_log_open(NW_VT_ROOT);
    nw_log_info(NW_LOG_APP, "CrashWOC-PS3, %s, played with: %s", nw_build_name, nw_pads_name());
    if (!picture) {
        nw_log_error(NW_LOG_GFX, "no picture: %s", nv_rsx_error());
        nw_vt_exit(1);
    }
    nw_log_info(NW_LOG_GFX, "video: %s", nv_rsx_mode());
    if (!started) {
        nw_vt_fail("SDL did not start.", SDL_GetError());
    }
    nw_game_on_fatal(nw_crash_fatal);
    if (!nw_extract_has_disc(NW_VT_ROOT)) {
        nw_vt_import();
    }
    nw_trace("shaders");
    nw_vt_graphics();
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_WHITE, "Loading...");
    nw_screen_show();

    NwSettings settings;
    nw_settings_defaults(&settings);
    if (!nw_settings_load(&settings, NW_VT_ROOT)) {
        nw_log_info(NW_LOG_APP, "settings: the defaults (%s)", SDL_GetError());
    }
    nw_previews_init(NW_VT_ROOT);
    nw_trace("the game's program");
    nw_vt_prepare(&settings);
    NwProfile profile = nw_settings_profile(&settings);
    nw_profile_apply(&profile);
    nw_wide_keep_hidden(true);
    nw_wide_set(settings.aspect > 0.0f ? settings.aspect : (float)NV_WIDTH / NV_HEIGHT, settings.hud);
    nw_audio_set_buses(settings.master_volume, settings.voice_volume);
    nw_trace("sound");
    if (!nw_audio_open()) {
        nw_log_warn(NW_LOG_AUDIO, "no sound: %s", SDL_GetError());
    }
    nw_trace("sound thread");
    if (!nw_nusound_start_thread()) {
        nw_vt_fail("No sound thread.", SDL_GetError());
    }
    nv_options_start(&settings, NW_VT_ROOT);
    nw_stub_set_continue(true);
    nw_cloud_packed = true;
    nw_ee_set_parallel(true);
    nw_ps2video_set_late_runs(&frameout_count);
    nw_trace("game thread");
    if (!nw_game_start(nw_game_main, 1, nw_vt_argv)) {
        nw_vt_fail("No game thread.", SDL_GetError());
    }
    NwGameState state;
    bool first = true;
    while ((state = nw_game_state()) == NW_GAME_RUNNING) {
        nw_trace_beat();
        nw_vt_poll();
        nw_vt_pad(&settings);
        nv_options_frame();
        bool drawn = nv_render_frame();
        nw_nusound_chime();
        static unsigned had;
        if (plr_items != had) {
            had = plr_items;
            if (had) {
                nw_log_info(NW_LOG_GAME, "picked up: crystal, gems and relics now %x", had);
            }
        }
        if (drawn && first) {
            first = false;
            nw_log_info(NW_LOG_GFX, "first frame drawn");
            nw_trace("the game runs");
        }
        nw_vt_measure(drawn);
        nw_vt_measure_load(drawn);
        if (!drawn) {
            SDL_Delay(1);
        }
    }
    if (state == NW_GAME_FATAL) {
        nv_gpu_idle();
        nw_vt_fail("The game stopped.", nw_game_error());
    }
    nw_vt_exit(0);
}
