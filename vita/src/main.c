/* CrashWOC-Vita: the console's src/main.c. The game's thread has a core, the renderer (this thread) another, and the
 * sound the third. */
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <psp2/ctrl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>

#include "audio/nusound.h"
#include "data/image.h"
#include "frontend/settings.h"
#include "gameplay/previews.h"
#include "gpu.h"
#include "gpu_gxm.h"
#include "options.h"
#include "overlay.h"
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
#include "screen.h"
#include "shim/shim.h"
#include "vfs/extract.h"
#include "vfs/vfs.h"

/* For newlib and the main thread. */
int _newlib_heap_size_user = 192 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;

#define NW_VT_ROOT "ux0:data/" NW_PATHS_APP "/"

int nw_game_main(int argc, char **argv);
extern int LANGUAGEOPTION;
extern volatile int bgload_complete;
extern int64_t frameout_count;
extern int GlobalTimer; /* a gtimer_s, whose first member counts the game's steps */
void BGLoadLevel(void);

static char nw_vt_arg0[] = "cdrom0:\\SLES_503.86;1";
static char *nw_vt_argv[] = { nw_vt_arg0, NULL };

static void nw_vt_title(void)
{
    nw_screen_clear();
    nw_screen_print(0, NW_SCREEN_ORANGE, "CrashWOC-Vita");
}

static _Noreturn void nw_vt_exit(int code)
{
    nw_log_close(code);
    sceKernelExitProcess(code);
    for (;;) {
    }
}

/* Waits for one of the buttons, pressed anew. */
static uint32_t nw_vt_ask(uint32_t buttons)
{
    SceCtrlData pad = { .buttons = buttons };
    for (bool up = false; !up || !(pad.buttons & buttons); up |= !(pad.buttons & buttons)) {
        SDL_Delay(16);
        sceCtrlPeekBufferPositive(0, &pad, 1);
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
    nw_screen_print(15, NW_SCREEN_GREY, "The log is " NW_VT_ROOT NW_PATHS_LOG);
    nw_screen_print(17, NW_SCREEN_WHITE, "X: exit");
    nw_screen_show();
    nw_vt_ask(SCE_CTRL_CROSS);
    nw_vt_exit(1);
}

static const char *nw_vt_doing = "Importing the disc";

static bool nw_vt_progress(void *user, uint64_t done, uint64_t total)
{
    int *percent = user, now = total ? (int)(done * 100 / total) : 100;
    if (now != *percent) {
        *percent = now;
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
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

#define NW_VT_KEEP NW_VT_ROOT "keep-image.txt" /* the player keeps the disc image: not asked again */

/* Asks once whether to delete the disc image, as the game runs from its imported copy, which is read back and checked
 * before anything goes. A cue sheet goes with the .bin of its name. */
static void nw_vt_offer_delete(const char *image)
{
    const char *name = SDL_strrchr(image, '/');
    const size_t stem = SDL_strlen(image) - 4;
    char *bin = NULL;
    SDL_PathInfo info, sheet;
    name = name ? name + 1 : image;
    if (SDL_GetPathInfo(NW_VT_KEEP, NULL) || !SDL_GetPathInfo(image, &info) || info.type != SDL_PATHTYPE_FILE) {
        return;
    }
    if (SDL_strcasecmp(image + stem, ".cue") == 0) {
        sheet = info;
        if (SDL_asprintf(&bin, "%.*s.bin", (int)stem, image) < 0 || !SDL_GetPathInfo(bin, &info)) {
            SDL_free(bin);
            return;
        }
        info.size += sheet.size;
    }
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_GREEN, "The disc is imported.");
    nw_screen_print(5, NW_SCREEN_WHITE, "The game no longer needs the disc image:");
    nw_screen_print(6, NW_SCREEN_GREY, "%.57s", name);
    nw_screen_print(8, NW_SCREEN_WHITE, "Delete it to free %d MB? This cannot be undone.", (int)(info.size >> 20));
    nw_screen_print(11, NW_SCREEN_WHITE, "X:        keep it");
    nw_screen_print(13, NW_SCREEN_ORANGE, "TRIANGLE: delete it");
    nw_screen_show();
    if (nw_vt_ask(SCE_CTRL_CROSS | SCE_CTRL_TRIANGLE) != SCE_CTRL_TRIANGLE) {
        const char *text = "The disc image in import/ is kept. Delete this file to be asked again.\n";
        SDL_SaveFile(NW_VT_KEEP, text, SDL_strlen(text));
        nw_log_info(NW_LOG_APP, "disc image: kept");
        SDL_free(bin);
        return;
    }
    int percent = -1;
    nw_vt_doing = "Checking the imported copy first";
    const NwManifest *m = nw_extract_manifest(NW_VT_ROOT, nw_disc_manifests);
    const char *failed = "The imported copy has a fault, so the image was kept.";
    if (m && nw_extract_verify(NW_VT_ROOT, m, nw_vt_progress, &percent)) {
        failed = "The disc image could not be deleted.";
        if ((!bin || SDL_RemovePath(bin)) && SDL_RemovePath(image)) {
            nw_log_info(NW_LOG_APP, "disc image: deleted %s, %d MB", name, (int)(info.size >> 20));
            failed = NULL;
        }
    }
    if (failed) {
        char why[256];
        SDL_strlcpy(why, SDL_GetError(), sizeof(why));
        nw_log_warn(NW_LOG_APP, "disc image: %s %s", failed, why);
        nw_vt_title();
        nw_screen_print(3, NW_SCREEN_RED, "%s", failed);
        nw_screen_print(5, NW_SCREEN_GREY, "%.57s", why);
        nw_screen_print(8, NW_SCREEN_WHITE, "X: go on");
        nw_screen_show();
        nw_vt_ask(SCE_CTRL_CROSS);
    }
    SDL_free(bin);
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
    SDL_RemovePath(NW_VT_KEEP);
    nw_vt_offer_delete(image);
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
#ifdef NV_EMULATOR_SHADERS
    char *level = SDL_LoadFile(NW_VT_ROOT "level.txt", NULL);
    if (level && !nw_level_start(level)) {
        nw_vt_fail("The disc has no such level.", level);
    }
#endif
}

/* On the game's thread, at the end of its frames: its core. */
static void nw_vt_swap(void)
{
    static bool placed;
    if (!placed) {
        placed = true;
        sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_0);
    }
}

static int nw_vt_sized;

/* The settings' scale: 0 960x544, 1 720x408, 2 640x368. */
static void nw_vt_size(int size)
{
    static bool started;
    nw_vt_sized = SDL_clamp(size, 0, NV_SIZES - 1);
    nv_gxm_set_size(nw_vt_sized);
    if (started) {
        char text[32];
        SDL_snprintf(text, sizeof(text), "Picture: %dx%d", nv_gxm_width(), nv_gxm_height());
        nv_overlay_say(text);
        nw_log_info(NW_LOG_GFX, "picture: %dx%d", nv_gxm_width(), nv_gxm_height());
    }
    started = true;
}

/* The rear touch pad's halves are L2 and R2, the touch screen's lower corners L3 and R3. SELECT with the D-pad: left the
 * frame rate, right the picture's size. */
static void nw_vt_stick(int deadzone, uint8_t *x, uint8_t *y)
{
    const float fx = (float)(*x - 128) / 127.0f, fy = (float)(*y - 128) / 127.0f, r = SDL_sqrtf(fx * fx + fy * fy);
    const float dz = (float)deadzone / 100.0f, k = r > dz ? (r - dz) / (1.0f - dz) / r : 0.0f;
    if (deadzone > 0) {
        *x = (uint8_t)(128 + SDL_lroundf(SDL_clamp(fx * k, -1.0f, 1.0f) * 127.0f));
        *y = (uint8_t)(128 + SDL_lroundf(SDL_clamp(fy * k, -1.0f, 1.0f) * 127.0f));
    }
}

static void nw_vt_pad(NwSettings *settings)
{
    static const struct {
        uint32_t vita;
        uint16_t ps2;
    } map[] = {
        { SCE_CTRL_CROSS, NW_PAD_CROSS },     { SCE_CTRL_CIRCLE, NW_PAD_CIRCLE },     { SCE_CTRL_SQUARE, NW_PAD_SQUARE },
        { SCE_CTRL_TRIANGLE, NW_PAD_TRIANGLE }, { SCE_CTRL_UP, NW_PAD_UP },           { SCE_CTRL_DOWN, NW_PAD_DOWN },
        { SCE_CTRL_LEFT, NW_PAD_LEFT },       { SCE_CTRL_RIGHT, NW_PAD_RIGHT },       { SCE_CTRL_LTRIGGER, NW_PAD_L1 },
        { SCE_CTRL_RTRIGGER, NW_PAD_R1 },     { SCE_CTRL_START, NW_PAD_START },       { SCE_CTRL_SELECT, NW_PAD_SELECT },
    };
    static uint32_t held;
    SceCtrlData pad = { 0 };
    SceTouchData touch = { 0 };
    if (sceCtrlPeekBufferPositive(0, &pad, 1) < 0) {
        return;
    }
    uint32_t combo = pad.buttons & SCE_CTRL_SELECT ? pad.buttons & (SCE_CTRL_LEFT | SCE_CTRL_RIGHT | SCE_CTRL_UP) : 0;
    if (combo & ~held & SCE_CTRL_LEFT) {
        nv_overlay_toggle();
    }
    if (combo & ~held & SCE_CTRL_RIGHT) {
        settings->scale = (nw_vt_sized + 1) % NV_SIZES;
    }
    if (combo & ~held & SCE_CTRL_UP) { /* a test build's: to compare them on the console */
        const bool gpu = nv_render_swap_particles();
        nv_overlay_say(gpu ? "particles: new (GPU)" : "particles: old (CPU)");
        nw_log_info(NW_LOG_GFX, "particles: the %s's", gpu ? "GPU" : "CPU");
    }
    held = combo;
    NwPadInput in = { .lx = pad.lx, .ly = pad.ly, .rx = pad.rx, .ry = pad.ry };
    nw_vt_stick(settings->controls.left_deadzone, &in.lx, &in.ly);
    nw_vt_stick(settings->controls.right_deadzone, &in.rx, &in.ry);
    for (size_t i = 0; i < SDL_arraysize(map); i++) {
        in.buttons |= pad.buttons & map[i].vita ? map[i].ps2 : 0;
    }
    if (combo) {
        in.buttons &= (uint16_t)~(NW_PAD_SELECT | NW_PAD_LEFT | NW_PAD_RIGHT | NW_PAD_UP);
    }
    if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &touch, 1) >= 0) {
        for (SceUInt32 i = 0; i < touch.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
            int x = touch.report[i].x, y = touch.report[i].y; /* 1920 x 1088 */
            in.buttons |= y <= 800 ? 0 : x < 400 ? NW_PAD_L3 : x >= 1520 ? NW_PAD_R3 : 0;
        }
    }
    if (sceTouchPeek(SCE_TOUCH_PORT_BACK, &touch, 1) >= 0) {
        for (SceUInt32 i = 0; i < touch.reportNum && i < SCE_TOUCH_MAX_REPORT; i++) {
            in.buttons |= touch.report[i].x < 960 ? NW_PAD_L2 : NW_PAD_R2;
        }
    }
    in.l2 = in.buttons & NW_PAD_L2 ? 255 : 0;
    in.r2 = in.buttons & NW_PAD_R2 ? 255 : 0;
    nw_pad_set(&in);
}

static void nw_vt_shader(int done, int total)
{
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_WHITE, "Preparing the graphics: %d of %d", done, total);
    nw_screen_print(5, NW_SCREEN_GREY, "Only on the first start.");
    nw_screen_show();
}

static NvShaders nw_vt_shaders;
static char nw_vt_error[512];

static int SDLCALL nw_vt_shader_thread(void *user)
{
    (void)user;
    return nv_shaders_load(&nw_vt_shaders, NW_VT_ROOT "shaders/", nw_vt_shader, nw_vt_error, sizeof(nw_vt_error));
}

static void nw_vt_graphics(void)
{
    /* The compiler wants more stack than this thread has. */
    int ok = 0;
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER, (void *)nw_vt_shader_thread);
    SDL_SetStringProperty(props, SDL_PROP_THREAD_CREATE_NAME_STRING, "shaders");
    SDL_SetNumberProperty(props, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 4 * 1024 * 1024);
    SDL_Thread *thread = SDL_CreateThreadWithProperties(props);
    SDL_DestroyProperties(props);
    if (!thread) {
        nw_vt_fail("The graphics could not be prepared.", SDL_GetError());
    }
    SDL_WaitThread(thread, &ok);
    if (!ok) {
        nw_vt_fail("The graphics could not be prepared.", nw_vt_error);
    }
    if (!nv_gxm_init(&nw_vt_shaders) || !nv_render_init()) {
        nw_vt_fail("The graphics did not start.", "See the log.");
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
    static uint64_t parts[NV_TIMES];
    static unsigned drawn_since;
    static uint32_t draws, tris;
    uint64_t now = SDL_GetTicksNS();
    if (drawn) {
        NvStats s = nv_render_stats();
        frames++;
        cpu += s.cpu_us;
        wait += s.wait_us;
        drawn_since++;
        for (int i = 0; i < NV_TIMES; i++) {
            parts[i] += s.ns[i];
        }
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
    SDL_snprintf(text, sizeof(text), "%.0f FPS  speed %.0f%%  draw %.1f  wait %.1f  %u draws %uk tris  %dp",
                 frames / secs, ((unsigned)GlobalTimer - steps) / secs / 0.6, frames ? cpu / 1000.0 / frames : 0.0, frames ? wait / 1000.0 / frames : 0.0, (unsigned)draws, (unsigned)(tris / 1000), nv_gxm_height());
    nv_overlay_text(text);
    if (since && ++seconds % 10 == 0) {
        struct mallinfo mem = mallinfo();
        nw_log_info(NW_LOG_GFX, "%s, slowest %.1f ms, game at %.1f Hz, heap %d MB, sound %d ms", text, slowest / 1000.0,
                    (double)(e - edges) / secs, (int)(mem.uordblks >> 20), nw_nusound_thread_us(NULL) / 1000);
        if (drawn_since) {
            const double each = 1e6 * drawn_since;
            nw_log_info(NW_LOG_GFX, "  of a frame's drawing: meshes %.1f ms, characters %.1f, particles %.1f, loose triangles %.1f",
                        (double)parts[NV_TIME_MESHES] / each, (double)parts[NV_TIME_SKINS] / each,
                        (double)parts[NV_TIME_PARTICLES] / each, (double)parts[NV_TIME_VERTS] / each);
        }
        int busy = 0, steps = 0, scene = 0;
        const int games = nw_ps2video_busy(&busy, &steps, &scene);
        if (games) {
            nw_log_info(NW_LOG_GAME, "  the game made %d frames: %.1f ms each, %.1f its steps, %.1f its scene, %.2f waiting for the sound", games,
                        busy / 1000.0 / games, steps / 1000.0 / games, scene / 1000.0 / games,
                        nw_nusound_waited_us() / 1000.0 / games);
        }
        slowest = drawn_since = 0;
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
    scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    sceKernelChangeThreadCpuAffinityMask(sceKernelGetThreadId(), SCE_KERNEL_CPU_MASK_USER_1);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_START);
    nw_screen_init();
    sceIoMkdir("ux0:data", 0777);
    sceIoMkdir("ux0:data/" NW_PATHS_APP, 0777);
    sceIoMkdir(NW_VT_ROOT NW_PATHS_IMPORT, 0777);
    sceIoMkdir(NW_VT_ROOT NW_PATHS_SAVES, 0777);
    SDL_SetMainReady();
    if (!SDL_Init(SDL_INIT_AUDIO)) {
        nw_vt_fail("SDL did not start.", SDL_GetError());
    }
    nw_log_init(0, NULL);
    nw_log_open(NW_VT_ROOT);
    nw_log_info(NW_LOG_APP, "CrashWOC-Vita, %s, CPU %d MHz, GPU %d MHz", nw_build_name, scePowerGetArmClockFrequency(),
                scePowerGetGpuClockFrequency());
    nw_game_on_fatal(nw_crash_fatal);
    if (!nw_extract_has_disc(NW_VT_ROOT)) {
        nw_vt_import();
    } else { /* imported by a version that did not ask */
        char *image = NULL;
        SDL_EnumerateDirectory(NW_VT_ROOT NW_PATHS_IMPORT "/", nw_vt_image, &image);
        if (image) {
            nw_vt_offer_delete(image);
        }
        SDL_free(image);
    }
    nw_vt_graphics();
    nw_vt_title();
    nw_screen_print(3, NW_SCREEN_WHITE, "Loading...");
    nw_screen_show();

    NwSettings settings;
    nw_settings_defaults(&settings);
    if (!nw_settings_load(&settings, NW_VT_ROOT)) {
        nw_log_info(NW_LOG_APP, "settings: the defaults (%s)", SDL_GetError());
    }
    char *size = SDL_LoadFile(NW_VT_ROOT "picture.txt", NULL); /* where a version before the options menu kept it */
    if (size) {
        settings.scale = SDL_atoi(size);
        SDL_free(size);
        if (nw_settings_save(&settings, NW_VT_ROOT)) {
            SDL_RemovePath(NW_VT_ROOT "picture.txt");
        }
    }
    settings.scale = SDL_clamp(settings.scale, 0, NV_SIZES - 1);
    nw_vt_size(settings.scale);
    nw_previews_init("app0:");
    nw_vt_prepare(&settings);
    NwProfile profile = nw_settings_profile(&settings);
    nw_profile_apply(&profile);
    nw_wide_keep_hidden(true);
    nw_wide_set(settings.aspect > 0.0f ? settings.aspect : (float)NV_WIDTH / NV_HEIGHT, settings.hud);
    nw_audio_set_buses(settings.master_volume, settings.voice_volume);
    if (!nw_audio_open()) {
        nw_log_warn(NW_LOG_AUDIO, "no sound: %s", SDL_GetError());
    }
    if (!nw_nusound_start_thread()) {
        nw_vt_fail("No sound thread.", SDL_GetError());
    }
    nv_options_start(&settings, NW_VT_ROOT, nw_vt_size);
    nw_stub_set_continue(true);
    nw_cloud_packed = true;
    nw_game_on_swap(nw_vt_swap);
    nw_ee_set_parallel(true);
    nw_ps2video_set_late_runs(&frameout_count);
    if (!nw_game_start(nw_game_main, 1, nw_vt_argv)) {
        nw_vt_fail("No game thread.", SDL_GetError());
    }
    NwGameState state;
    bool first = true;
    while ((state = nw_game_state()) == NW_GAME_RUNNING) {
        nw_vt_pad(&settings);
        nv_options_frame();
        bool drawn = nv_render_frame();
        if (drawn && first) {
            first = false;
            nw_log_info(NW_LOG_GFX, "first frame drawn");
        }
        nw_vt_measure(drawn);
        nw_vt_measure_load(drawn);
        if (!drawn) {
            SDL_Delay(1);
        } else {
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
        }
    }
    if (state == NW_GAME_FATAL) {
        nv_gxm_stop();
        nw_vt_fail("The game stopped.", nw_game_error());
    }
    nw_vt_exit(0);
}
