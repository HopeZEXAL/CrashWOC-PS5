#include "trace.h"

#include <stdarg.h>
#include <time.h>

#include <SDL3/SDL.h>
#include <lv2/sysfs.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <sys/thread.h>

#include "gpu_rsx.h"

#define NW_TRACE_DISK "/dev_hdd0/game/NWCRASH01/USRDIR"
#define NW_TRACE_KEEP 4 /* starts before this one, crashwoc-log-1.txt the last */
#define NW_TRACE_END "closed as it should"

static struct {
    s32 fd;
    bool usb;
    SDL_AtomicInt lost;
    char path[80];
    uint64_t start;
    char step[128], last[96];
    volatile unsigned beats;
    volatile bool open;
} nw_tr = { .fd = -1 };

static unsigned nw_trace_ms(void)
{
    return (unsigned)((SDL_GetPerformanceCounter() - nw_tr.start) * 1000 / SDL_GetPerformanceFrequency());
}

static void nw_trace_name(char *out, size_t size, const char *folder, int old)
{
    char number[8] = "";
    if (old) {
        SDL_snprintf(number, sizeof(number), "-%d", old);
    }
    SDL_snprintf(out, size, "%s/crashwoc-log%s.txt", folder, number);
}

/* A new file in the folder, the ones there each a number older. */
static bool nw_trace_start(const char *folder)
{
    char from[80], to[80];
    sysFSStat stat;
    if (sysLv2FsStat(folder, &stat) != 0) {
        return false;
    }
    nw_trace_name(to, sizeof(to), folder, NW_TRACE_KEEP);
    sysLv2FsUnlink(to);
    for (int i = NW_TRACE_KEEP; i > 0; i--) {
        nw_trace_name(to, sizeof(to), folder, i);
        nw_trace_name(from, sizeof(from), folder, i - 1);
        sysLv2FsRename(from, to);
    }
    s32 fd;
    if (sysLv2FsOpen(from, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0666, NULL, 0) != 0) {
        return false;
    }
    SDL_strlcpy(nw_tr.path, from, sizeof(nw_tr.path));
    nw_tr.fd = fd;
    return true;
}

static bool nw_trace_write(const char *text, size_t size)
{
    u64 wrote = 0;
    return nw_tr.fd >= 0 && sysLv2FsWrite(nw_tr.fd, text, size, &wrote) == 0 && wrote == size && sysLv2FsFsync(nw_tr.fd) == 0;
}

void nw_trace_text(const char *text, size_t size)
{
    if (!nw_tr.open || !size || nw_trace_write(text, size)) {
        return;
    }
    /* The drive was pulled out or is full: the rest goes to the hard drive. */
    if (nw_tr.usb && SDL_CompareAndSwapAtomicInt(&nw_tr.lost, 0, 1)) {
        static const char note[] = "(The start of this is on the USB drive, which was pulled out or is full.)\n";
        sysLv2FsClose(nw_tr.fd);
        nw_tr.fd = -1;
        if (nw_trace_start(NW_TRACE_DISK)) {
            nw_tr.usb = false;
            nw_trace_write(note, sizeof(note) - 1);
            nw_trace_write(text, size);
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
static void nw_trace_read_last(const char *path)
{
    static char text[4096];
    s32 fd;
    u64 pos, n = 0;
    if (sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0) {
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

const char *nw_trace_path(void)
{
    return nw_tr.path;
}

/* On the first USB drive that takes it, else on the hard drive. */
void nw_trace_open(void)
{
    nw_tr.start = SDL_GetPerformanceCounter();
    char folder[32], path[80], last[80] = "";
    time_t newest = 0;
    for (int i = -1; i < 8; i++) { /* the last start's is the newest, wherever it went */
        sysFSStat stat;
        SDL_snprintf(folder, sizeof(folder), "/dev_usb%03d", i);
        nw_trace_name(path, sizeof(path), i < 0 ? NW_TRACE_DISK : folder, 0);
        if (sysLv2FsStat(path, &stat) == 0 && (!last[0] || (time_t)stat.st_mtime > newest)) {
            newest = (time_t)stat.st_mtime;
            SDL_strlcpy(last, path, sizeof(last));
        }
    }
    if (last[0]) {
        nw_trace_read_last(last);
    }
    for (int i = 0; i < 8 && !nw_tr.usb; i++) {
        SDL_snprintf(folder, sizeof(folder), "/dev_usb%03d", i);
        nw_tr.usb = nw_trace_start(folder);
    }
    if (!nw_tr.usb) {
        nw_trace_start(NW_TRACE_DISK);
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
    if (nw_tr.fd >= 0) {
        sysLv2FsClose(nw_tr.fd);
    }
}
