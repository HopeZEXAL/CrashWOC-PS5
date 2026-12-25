/* The Vita writes its own core dump (ux0:data/psp2core-*), so the desktop's crash reports are only these. */
#include "platform/crash.h"

#include <SDL3/SDL.h>

#include "platform/log.h"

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

void nw_crash_fatal(const char *message)
{
    nw_log_error(NW_LOG_GAME, "FATAL: %s", message);
}
