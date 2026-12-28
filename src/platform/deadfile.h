/* A file whose handle the system closed (the Vita, vita/src/files.c). */
#ifndef NUWORLD_PLATFORM_DEADFILE_H
#define NUWORLD_PLATFORM_DEADFILE_H

#include <SDL3/SDL.h>

#ifdef __vita__
void nw_close_dead(SDL_IOStream *io);
#else
static inline void nw_close_dead(SDL_IOStream *io)
{
    SDL_CloseIO(io);
}
#endif

#endif
