/* NUSOUND.IRX runs on the calling thread; its stream thread's ticks catch up at each call. */
#ifndef NUWORLD_AUDIO_NUSOUND_H
#define NUWORLD_AUDIO_NUSOUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NW_NUSOUND_RPC 0x12345
#define NW_NUSOUND_REPLY 0x200

struct NwVfs;

/* now_us is the module's clock (NULL: no time passes). */
void nw_nusound_init(const struct NwVfs *vfs, uint64_t (*now_us)(void));

/* ProcessEECommand: function 0 runs the batch in send; every call copies the reply into recv. */
void nw_nusound_rpc(unsigned fno, const void *send, size_t ssize, void *recv, size_t rsize);

/* Runs the module and the SPU on a thread of their own from now on: a batch waits for nothing but the lock. */
bool nw_nusound_start_thread(void);
/* The thread's working time in us since the last call; behind: how far it is from the clock, in us. */
int nw_nusound_thread_us(int *behind);
/* The time the game waited for the thread at its commands since the last call, in us. */
int nw_nusound_waited_us(void);
/* How long the SPU stood still since the last call as the thread was late (PS3), in ms. */
int nw_nusound_held_ms(void);
/* The effects started since the last call (PS3), for the log: number:times. */
void nw_nusound_played(char *out, size_t size);
/* Once a frame: logs what became of a crystal's or gem's chime (PS3). */
void nw_nusound_chime(void);

void nw_nusound_cd_moved(void);

/* On (the default) the drive and the SPU DMA take their PCSX2 time, off none. Any thread; init keeps it. */
void nw_nusound_set_hardware_speed(bool on);
bool nw_nusound_hardware_speed(void);

/* Streams started from now on start `seconds` in, silent `quiet` seconds, then fade in over `rise` (game thread). */
void nw_nusound_skip(float seconds, float quiet, float rise);

void nw_nusound_set_seamless_music(bool on);

#endif
