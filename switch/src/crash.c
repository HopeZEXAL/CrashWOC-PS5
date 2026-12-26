/* The Switch's crash report (src/platform/crash.h): the registers and a stack of offsets into the .nro, at the end of
 * nuworld.log and in crash.log. switch/tools/symbolize.sh turns the offsets into names. */
#include "platform/crash.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <switch.h>

#include "platform/log.h"
#include "platform/paths.h"

#define NW_CRASH_STACK 32
#define NW_CRASH_LOG NW_PATHS_SWITCH_ROOT "crash.log"

alignas(16) u8 __nx_exception_stack[0x8000];
u64 __nx_exception_stack_size = sizeof(__nx_exception_stack);

extern const char __start__[]; /* the image's first byte (switch.ld) */

static size_t (*nw_crash_state)(char *out, size_t size);
static const char *nw_crash_what;
static unsigned nw_crash_i, nw_crash_n;
static SDL_AtomicInt nw_crash_entered;

const char *nw_crash_symbol(const void *addr, uintptr_t *offset)
{
    (void)addr;
    (void)offset;
    return NULL;
}

void nw_crash_install(void)
{
}

void nw_crash_sink(intptr_t file, bool to_stderr)
{
    (void)file;
    (void)to_stderr;
}

void nw_crash_dumps(const char *dir)
{
    (void)dir;
}

void nw_crash_arm(void)
{
}

void nw_crash_on_state(size_t (*fn)(char *out, size_t size))
{
    nw_crash_state = fn;
}

void nw_crash_phase(const char *what, unsigned i, unsigned n)
{
    nw_crash_i = i;
    nw_crash_n = n;
    nw_crash_what = what;
}

static bool nw_crash_readable(uintptr_t at)
{
    MemoryInfo m;
    u32 page;
    return at && !(at & 7) && R_SUCCEEDED(svcQueryMemory(&m, &page, at)) && (m.perm & Perm_R) &&
           at + 16 <= m.addr + m.size;
}

static void nw_crash_at(FILE *f, const char *name, uintptr_t at)
{
    MemoryInfo m;
    u32 page;
    bool code = R_SUCCEEDED(svcQueryMemory(&m, &page, at)) && (m.perm & Perm_X);
    fprintf(f, code ? "  %s nuworld+0x%llx\n" : "  %s 0x%llx\n", name,
            (unsigned long long)(code ? at - (uintptr_t)__start__ : at));
}

static void nw_crash_walk(FILE *f, uintptr_t fp)
{
    for (int i = 0; i < NW_CRASH_STACK && nw_crash_readable(fp); i++) {
        const uintptr_t *frame = (const uintptr_t *)fp;
        if (!frame[1] || frame[0] <= fp) {
            break;
        }
        nw_crash_at(f, "  ", frame[1]);
        fp = frame[0];
    }
}

static FILE *nw_crash_begin(const char *what)
{
    if (!SDL_CompareAndSwapAtomicInt(&nw_crash_entered, 0, 1)) {
        return NULL;
    }
    FILE *f = fopen(NW_CRASH_LOG, "w");
    if (f) {
        fprintf(f, "CRASH: %s on thread %s\n", what, nw_log_thread_name());
    }
    return f;
}

static void nw_crash_end(FILE *f)
{
    static char text[16384];
    if (nw_crash_what) {
        fprintf(f, "while: %s %u of %u\n", nw_crash_what, nw_crash_i, nw_crash_n);
    }
    fflush(f);
    if (nw_crash_state && nw_crash_state(text, sizeof(text))) {
        fprintf(f, "state: %s\n", text);
    }
    fflush(f);
    if (nw_log_recent(text, sizeof(text))) {
        fprintf(f, "last log lines:\n%s", text);
    }
    fclose(f);
}

/* libnx calls it for a fault on any thread, on the stack above. */
void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    char what[96];
    snprintf(what, sizeof(what), "exception 0x%x at address 0x%llx", ctx->error_desc, (unsigned long long)ctx->far.x);
    FILE *f = nw_crash_begin(what);
    if (f) {
        nw_crash_at(f, "pc", ctx->pc.x);
        nw_crash_at(f, "lr", ctx->lr.x);
        for (int i = 0; i < 29; i++) {
            fprintf(f, "  x%-2d %016llx%s", i, (unsigned long long)ctx->cpu_gprs[i].x, i % 4 == 3 ? "\n" : "");
        }
        fprintf(f, "\nstack:\n");
        nw_crash_walk(f, ctx->fp.x);
        fflush(f);
        nw_crash_end(f);
    }
    svcExitProcess();
}

void nw_crash_fatal(const char *message)
{
    FILE *f = nw_crash_begin(message);
    if (f) {
        fprintf(f, "stack:\n");
        nw_crash_walk(f, (uintptr_t)__builtin_frame_address(0));
        nw_crash_end(f);
        SDL_SetAtomicInt(&nw_crash_entered, 0);
    }
}

_Noreturn void nw_crash_test(const char *kind)
{
    if (strcmp(kind, "segv") == 0) {
        *(volatile int *)(uintptr_t)16 = 0;
    }
    nw_crash_fatal("crash test");
    exit(1);
}
