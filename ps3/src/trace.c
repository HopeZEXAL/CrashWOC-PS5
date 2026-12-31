#include "trace.h"

#include <stdarg.h>

#include <SDL3/SDL.h>
#include <lv2/sysfs.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <sys/thread.h>

#include "gpu_rsx.h"

#define NW_TRACE_DIR "/dev_hdd0/game/NWCRASH01/USRDIR/"
#define NW_TRACE_END "closed as it should"

static struct {
    s32 fd[2];
    uint64_t start;
    char step[128], last[96];
    volatile unsigned beats;
    volatile bool open;
} nw_tr = { .fd = { -1, -1 } };

static unsigned nw_trace_ms(void)
{
    return (unsigned)((SDL_GetPerformanceCounter() - nw_tr.start) * 1000 / SDL_GetPerformanceFrequency());
}

void nw_trace_text(const char *text, size_t size)
{
    for (int i = 0; i < 2 && nw_tr.open; i++) {
        u64 wrote;
        if (nw_tr.fd[i] >= 0) {
            if (sysLv2FsWrite(nw_tr.fd[i], text, size, &wrote) != 0) {
                nw_tr.fd[i] = -1; /* the drive was pulled out */
                continue;
            }
            sysLv2FsFsync(nw_tr.fd[i]);
        }
    }
}

static void nw_trace_line(const char *what, const char *text)
{
    char line[400];
    const int n = SDL_snprintf(line, sizeof(line), "%7u %s%s\n", nw_trace_ms(), what, text);
    nw_trace_text(line, (size_t)SDL_clamp(n, 0, (int)sizeof(line) - 1));
}

void nw_trace(const char *fmt, ...)
{
    char text[sizeof(nw_tr.step)];
    va_list ap;
    va_start(ap, fmt);
    SDL_vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    SDL_strlcpy(nw_tr.step, text, sizeof(nw_tr.step));
    nw_tr.beats++;
    nw_trace_line("- ", text);
}

void nw_trace_beat(void)
{
    nw_tr.beats++;
}

/* Above the title's own threads: one of them that never waits does not stop it. */
static void nw_trace_watch(void *arg)
{
    (void)arg;
    unsigned seen = nw_tr.beats, still = 0;
    while (nw_tr.open) {
        sysUsleep(1000 * 1000 - 1);
        if (seen != nw_tr.beats) {
            if (still >= 5) {
                nw_trace_line("  ", "goes on");
            }
            seen = nw_tr.beats;
            still = 0;
        } else if (++still == 5 || still == 15 || still == 60) {
            char text[300], rsx[200];
            nv_rsx_state(rsx, sizeof(rsx));
            SDL_snprintf(text, sizeof(text), "STUCK for %u s after \"%s\"; %s", still, nw_tr.step, rsx);
            nw_trace_line("! ", text);
        }
    }
    sysThreadExit(0);
}

/* The last line that is a step, of the last start's file. */
static void nw_trace_read_last(void)
{
    static char text[4096];
    s32 fd;
    u64 pos, n = 0;
    if (sysLv2FsOpen(NW_TRACE_DIR "boot.txt", SYS_O_RDONLY, &fd, 0, NULL, 0) != 0) {
        return;
    }
    sysFSStat stat;
    if (sysLv2FsFStat(fd, &stat) == 0) {
        const s64 from = (s64)stat.st_size - (s64)sizeof(text) + 1;
        sysLv2FsLSeek64(fd, from > 0 ? from : 0, 0, &pos);
        sysLv2FsRead(fd, text, sizeof(text) - 1, &n);
    }
    sysLv2FsClose(fd);
    text[n] = 0;
    if (!n || SDL_strstr(text, NW_TRACE_END)) {
        return;
    }
    for (char *line = text, *end; line && *line; line = end ? end + 1 : NULL) {
        end = SDL_strchr(line, '\n');
        if (end) {
            *end = 0;
        }
        const char *step = SDL_strstr(line, " - ");
        if (step && step - line < 9) {
            SDL_strlcpy(nw_tr.last, step + 3, sizeof(nw_tr.last));
        }
    }
}

const char *nw_trace_last(void)
{
    return nw_tr.last[0] ? nw_tr.last : NULL;
}

void nw_trace_open(void)
{
    nw_tr.start = SDL_GetPerformanceCounter();
    nw_trace_read_last();
    sysLv2FsUnlink(NW_TRACE_DIR "boot-last.txt");
    sysLv2FsRename(NW_TRACE_DIR "boot.txt", NW_TRACE_DIR "boot-last.txt");
    const s32 flags = SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC;
    if (sysLv2FsOpen(NW_TRACE_DIR "boot.txt", flags, &nw_tr.fd[0], 0666, NULL, 0) != 0) {
        nw_tr.fd[0] = -1;
    }
    nw_tr.fd[1] = -1;
    for (int i = 0; i < 8 && nw_tr.fd[1] < 0; i++) {
        char path[48];
        SDL_snprintf(path, sizeof(path), "/dev_usb%03d/crashwoc-boot.txt", i);
        if (sysLv2FsOpen(path, flags, &nw_tr.fd[1], 0666, NULL, 0) != 0) {
            nw_tr.fd[1] = -1;
        }
    }
    nw_tr.open = true;
    sys_ppu_thread_t id;
    static char name[] = "trace";
    sysThreadCreate(&id, nw_trace_watch, NULL, 150, 32 * 1024, 0, name);
}

void nw_trace_close(void)
{
    nw_trace_line("", NW_TRACE_END);
    nw_tr.open = false;
    for (int i = 0; i < 2; i++) {
        if (nw_tr.fd[i] >= 0) {
            sysLv2FsClose(nw_tr.fd[i]);
        }
    }
}
