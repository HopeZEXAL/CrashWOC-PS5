/* The Vita closes a program's files while the home screen is up or the console sleeps. newlib keeps the place of a file
 * that sceIoClose does not know in its table of 256, so one more is lost with each: here the file is given something to
 * close. */
#include "platform/deadfile.h"

#include <psp2/io/fcntl.h>
#include <stdio.h>

typedef struct NwFdEntry { /* newlib's, to where it is used here */
    int uid;
    uint8_t type; /* 0 a file */
} NwFdEntry;

extern NwFdEntry *__vita_fdmap[256];

void nw_close_dead(SDL_IOStream *io)
{
    FILE *fp = SDL_GetPointerProperty(SDL_GetIOProperties(io), SDL_PROP_IOSTREAM_STDIO_FILE_POINTER, NULL);
    const int fd = fp ? fileno(fp) : -1;
    if (fd > 2 && fd < 256 && __vita_fdmap[fd] && __vita_fdmap[fd]->type == 0) {
        sceIoClose(__vita_fdmap[fd]->uid);
        const int uid = sceIoOpen("app0:CREDITS.txt", SCE_O_RDONLY, 0);
        if (uid >= 0) {
            __vita_fdmap[fd]->uid = uid;
        }
    }
    SDL_CloseIO(io);
}
