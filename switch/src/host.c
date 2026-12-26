/* What NuWorld expects of its host and the Switch lacks. */
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

#include <switch.h>

#include "platform/discord.h"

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
    appletSetMediaPlaybackState(true);
}

void userAppExit(void)
{
    appletSetMediaPlaybackState(false);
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
