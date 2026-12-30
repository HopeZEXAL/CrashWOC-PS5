/* Reads a stream's next blocks on a thread of its own, so a busy memory card does not hold the sound, and the game that waits
 * for it. One reader at a time; without nw_readahead_start every read goes straight to the file. */
#ifndef NUWORLD_AUDIO_READAHEAD_H
#define NUWORLD_AUDIO_READAHEAD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vfs/vfs.h"

bool nw_readahead_start(void);
/* Bytes read, fewer at the file's end; below 0: failed. */
int64_t nw_readahead_read(NwVfsFile *f, int64_t offset, void *dst, size_t size);
/* Whether nw_readahead_read has all of it at hand; if not, it is asked for ahead of the rest. */
bool nw_readahead_ready(NwVfsFile *f, int64_t offset, size_t size);
/* Before the file is closed. */
void nw_readahead_forget(NwVfsFile *f);

#endif
