/* What NuWorld expects of its host and the Switch lacks. */
#include "host.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#include <SDL3/SDL.h>

#include <switch.h>

#include "audio/nusound.h"
#include "gfx/backend.h"
#include "platform/discord.h"
#include "platform/log.h"
#include "port/game.h"
#include "port/ps2video.h"

/* Horizon renames onto nothing that exists. The old file steps aside first, so one of the two always stays whole. */
int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to);

int __wrap_rename(const char *from, const char *to)
{
    if (__real_rename(from, to) == 0) {
        return 0;
    }
    int why = errno;
    char aside[1024];
    if (access(from, F_OK) != 0 || access(to, F_OK) != 0 ||
        snprintf(aside, sizeof(aside), "%s.aside", to) >= (int)sizeof(aside)) {
        errno = why;
        return -1;
    }
    unlink(aside);
    if (__real_rename(to, aside) != 0) {
        return -1;
    }
    if (__real_rename(from, to) != 0) {
        why = errno;
        __real_rename(aside, to);
        errno = why;
        return -1;
    }
    unlink(aside);
    return 0;
}

/* The game's threads outlive main, so the program ends with its process rather than returning to the homebrew loader. */
u32 __nx_applet_exit_mode = 1;

/* The console stays awake during cutscenes; both undone when the game closes. */
void userAppInit(void)
{
    setenv("MESA_NO_ERROR", "1", 1); /* the driver checks no call's arguments, which costs it a lot of the CPU */
    appletSetMediaPlaybackState(true);
}

void userAppExit(void)
{
    appletSetMediaPlaybackState(false);
}

/* In the hands a game gets a 307 MHz GPU unless it asks for more; these are the console's own settings for games. */
static void nw_switch_gpu(void)
{
    static const u32 configs[] = { 0x92220007, 0x92220008, 0x00020004 }; /* 460, 460 and 384 MHz */
    if (R_FAILED(apmInitialize())) {
        return;
    }
    u32 hand = 0, dock = 0;
    for (size_t i = 0; i < SDL_arraysize(configs); i++) {
        if (R_SUCCEEDED(apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, configs[i]))) {
            break;
        }
    }
    apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &hand);
    apmGetPerformanceConfiguration(ApmPerformanceMode_Boost, &dock);
    apmExit();
    nw_log_info(NW_LOG_APP, "clocks: handheld 0x%08x, docked 0x%08x", hand, dock);
}

void nw_switch_boost(bool on)
{
    appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    if (!on) {
        nw_switch_gpu();
    }
}

#define NW_MEASURE_NS (10 * SDL_NS_PER_SECOND)

void nw_switch_measure(uint64_t start, uint64_t drawn, uint32_t seq, uint32_t cmds, int width, int height)
{
    static uint64_t since, last, draw, swap, slowest, edges, total_cmds;
    static unsigned frames, fresh, late;
    static uint32_t seen;
    uint64_t now = SDL_GetTicksNS();
    if (last) {
        slowest = SDL_max(slowest, now - last);
        late += now - last > 25 * SDL_NS_PER_MS;
    }
    last = now;
    frames++;
    fresh += seq != seen;
    seen = seq;
    draw += drawn - start;
    swap += now - drawn;
    total_cmds += cmds;
    if (!since) {
        since = now;
        edges = nw_game_edges();
    }
    if (now - since < NW_MEASURE_NS) {
        return;
    }
    const double secs = (double)(now - since) / 1e9, n = frames;
    int busy, steps, scene;
    const int games = nw_ps2video_busy(&busy, &steps, &scene);
    const double g = games ? games : 1;
    double gpu, build, scale;
    nw_backend_times(&gpu, &build, &scale);
    nw_log_info(NW_LOG_GFX, "%dx%d at %.2fx: %.1f fps (%.1f new), slowest %.0f ms, %u over 25 ms; GPU %.1f ms, CPU %.1f, "
                "both and the screen %.1f, %.0f commands", width, height, scale, n / secs, fresh / secs,
                (double)slowest / 1e6, late, gpu, build, (double)(draw + swap) / n / 1e6, (double)total_cmds / n);
    nw_log_info(NW_LOG_GAME, "clock %.1f Hz, %.1f game frames a second: %.1f ms each, %.1f steps, %.1f scene; sound %.0f ms a "
                "second", (double)(nw_game_edges() - edges) / secs, games / secs, busy / g / 1e3, steps / g / 1e3,
                scene / g / 1e3, nw_nusound_thread_us(NULL) / 1e3 / secs);
    since = 0;
    frames = fresh = late = 0;
    draw = swap = slowest = total_cmds = 0;
}

/* No Discord. */
bool nw_discord_start(const NwDiscordConfig *config)
{
    (void)config;
    return false;
}

void nw_discord_enable(bool on)
{
    (void)on;
}

void nw_discord_set(const NwActivity *activity)
{
    (void)activity;
}

void nw_discord_stop(void)
{
}

bool nw_discord_ready(void)
{
    return false;
}
