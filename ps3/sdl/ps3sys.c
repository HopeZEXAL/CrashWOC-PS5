/* What SDL3 needs of the PS3: lv2's threads, mutexes and semaphores, its clock, and libaudio. */
#include "SDL_internal.h"

#include <errno.h>
#include <stdio.h>

#include <audio/audio.h>
#include <ppu-lv2.h>
#include <sys/event_queue.h>
#include <sys/file.h>
#include <sys/mutex.h>
#include <sys/sem.h>
#include <sys/stat.h>
#include <sys/systime.h>
#include <sys/thread.h>
#include <time.h>

#include "audio/SDL_sysaudio.h"
#include "filesystem/SDL_sysfilesystem.h"
#include "thread/SDL_systhread.h"
#include "thread/SDL_thread_c.h"
#include "time/SDL_time_c.h"
#include "timer/SDL_timer_c.h"

/* ---- threads: smaller numbers go first */
#define PS3_PRIO_TIME_CRITICAL 200
#define PS3_PRIO_HIGH 600
#define PS3_PRIO_NORMAL 1001 /* the main thread's */
#define PS3_PRIO_LOW 1600

static void ps3_thread(void *arg)
{
    SDL_RunThread((SDL_Thread *)arg);
    sysThreadExit(0);
}

bool SDL_SYS_CreateThread(SDL_Thread *thread, SDL_FunctionPointer begin, SDL_FunctionPointer end)
{
    (void)begin, (void)end;
    sys_ppu_thread_t id = 0;
    const u64 stack = SDL_max(thread->stacksize ? thread->stacksize : 256 * 1024, 16 * 1024);
    static char name[] = "SDL";
    if (sysThreadCreate(&id, ps3_thread, thread, PS3_PRIO_NORMAL, (stack + 4095) & ~(u64)4095, THREAD_JOINABLE,
                        thread->name ? thread->name : name) != 0) {
        return SDL_SetError("Not enough resources to create thread");
    }
    thread->handle = id;
    return true;
}

void SDL_SYS_SetupThread(const char *name)
{
    (void)name;
}

SDL_ThreadID SDL_GetCurrentThreadID(void)
{
    sys_ppu_thread_t id = 0;
    sysThreadGetId(&id);
    return (SDL_ThreadID)id;
}

bool SDL_SYS_SetThreadPriority(SDL_ThreadPriority priority)
{
    sys_ppu_thread_t id = 0;
    sysThreadGetId(&id);
    const int prio = priority == SDL_THREAD_PRIORITY_LOW    ? PS3_PRIO_LOW
                     : priority == SDL_THREAD_PRIORITY_HIGH ? PS3_PRIO_HIGH
                     : priority == SDL_THREAD_PRIORITY_TIME_CRITICAL ? PS3_PRIO_TIME_CRITICAL
                                                                     : PS3_PRIO_NORMAL;
    return sysThreadSetPriority(id, prio) == 0 || SDL_SetError("sysThreadSetPriority failed");
}

void SDL_SYS_WaitThread(SDL_Thread *thread)
{
    u64 code;
    sysThreadJoin(thread->handle, &code);
}

void SDL_SYS_DetachThread(SDL_Thread *thread)
{
    sysThreadDetach(thread->handle);
}

/* ---- mutexes, recursive as SDL's are */
struct SDL_Mutex {
    sys_lwmutex_t id;
};

SDL_Mutex *SDL_CreateMutex(void)
{
    SDL_Mutex *mutex = (SDL_Mutex *)SDL_aligned_alloc(16, sizeof(*mutex));
    if (mutex) {
        sys_lwmutex_attr_t attr;
        SDL_zero(attr);
        SDL_zerop(mutex);
        attr.attr_protocol = SYS_LWMUTEX_PROTOCOL_PRIO;
        attr.attr_recursive = SYS_LWMUTEX_ATTR_RECURSIVE;
        if (sysLwMutexCreate(&mutex->id, &attr) != 0) {
            SDL_aligned_free(mutex);
            SDL_SetError("sysLwMutexCreate failed");
            return NULL;
        }
    }
    return mutex;
}

void SDL_DestroyMutex(SDL_Mutex *mutex)
{
    if (mutex) {
        sysLwMutexDestroy(&mutex->id);
        SDL_aligned_free(mutex);
    }
}

void SDL_LockMutex(SDL_Mutex *mutex) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    if (mutex) {
        sysLwMutexLock(&mutex->id, 0);
    }
}

bool SDL_TryLockMutex(SDL_Mutex *mutex)
{
    return !mutex || sysLwMutexTryLock(&mutex->id) == 0;
}

void SDL_UnlockMutex(SDL_Mutex *mutex) SDL_NO_THREAD_SAFETY_ANALYSIS
{
    if (mutex) {
        sysLwMutexUnlock(&mutex->id);
    }
}

/* ---- semaphores; conditions are SDL's generic ones, made of these */
struct SDL_Semaphore {
    sys_sem_t id;
};

SDL_Semaphore *SDL_CreateSemaphore(Uint32 initial)
{
    SDL_Semaphore *sem = (SDL_Semaphore *)SDL_calloc(1, sizeof(*sem));
    if (sem) {
        sys_sem_attr_t attr;
        SDL_zero(attr);
        attr.attr_protocol = SYS_SEM_ATTR_PROTOCOL;
        attr.attr_pshared = SYS_SEM_ATTR_PSHARED;
        if (sysSemCreate(&sem->id, &attr, (s32)initial, 0x7FFFFFFF) != 0) {
            SDL_free(sem);
            SDL_SetError("sysSemCreate failed");
            return NULL;
        }
    }
    return sem;
}

void SDL_DestroySemaphore(SDL_Semaphore *sem)
{
    if (sem) {
        sysSemDestroy(sem->id);
        SDL_free(sem);
    }
}

bool SDL_WaitSemaphoreTimeoutNS(SDL_Semaphore *sem, Sint64 timeout)
{
    if (!sem) {
        return true;
    }
    if (timeout == 0) {
        return sysSemTryWait(sem->id) == 0;
    }
    /* 0 is for ever */
    return sysSemWait(sem->id, timeout < 0 ? 0 : (u64)SDL_max(SDL_NS_TO_US(timeout), 1)) == 0;
}

Uint32 SDL_GetSemaphoreValue(SDL_Semaphore *sem)
{
    s32 count = 0;
    if (sem) {
        sysSemGetValue(sem->id, &count);
    }
    return (Uint32)count;
}

void SDL_SignalSemaphore(SDL_Semaphore *sem)
{
    if (sem) {
        sysSemPost(sem->id, 1);
    }
}

/* ---- the clock */
Uint64 SDL_GetPerformanceCounter(void)
{
    Uint64 t;
    __asm__ volatile("1: mftb %0\n cmpdi 7,%0,0\n beq- 7,1b" : "=r"(t) : : "cr7"); /* the Cell can read a 0 */
    return t;
}

Uint64 SDL_GetPerformanceFrequency(void)
{
    static Uint64 frequency;
    if (!frequency) {
        frequency = sysGetTimebaseFrequency();
        frequency = frequency ? frequency : 79800000;
    }
    return frequency;
}

void SDL_SYS_DelayNS(Uint64 ns)
{
    const Uint64 us = (ns + 999) / 1000;
    if (us >= 1000000) {
        sysSleep((u32)(us / 1000000));
    }
    if (us % 1000000) {
        sysUsleep((u32)(us % 1000000));
    }
}

void SDL_GetSystemTimeLocalePreferences(SDL_DateFormat *df, SDL_TimeFormat *tf)
{
    (void)df, (void)tf;
}

bool SDL_GetCurrentTime(SDL_Time *ticks)
{
    u64 sec = 0, nsec = 0;
    CHECK_PARAM(!ticks)
    {
        return SDL_InvalidParamError("ticks");
    }
    sysGetCurrentTime(&sec, &nsec);
    *ticks = SDL_SECONDS_TO_NS((Sint64)sec) + (Sint64)nsec;
    return true;
}

bool SDL_TimeToDateTime(SDL_Time ticks, SDL_DateTime *dt, bool local)
{
    CHECK_PARAM(!dt)
    {
        return SDL_InvalidParamError("dt");
    }
    (void)local; /* the title has no time zone: UTC */
    const time_t t = (time_t)SDL_NS_TO_SECONDS(ticks);
    struct tm tm;
    if (!gmtime_r(&t, &tm)) {
        return SDL_SetError("SDL_DateTime conversion failed");
    }
    dt->year = tm.tm_year + 1900;
    dt->month = tm.tm_mon + 1;
    dt->day = tm.tm_mday;
    dt->hour = tm.tm_hour;
    dt->minute = tm.tm_min;
    dt->second = tm.tm_sec;
    dt->nanosecond = (int)(ticks % SDL_NS_PER_SECOND);
    dt->day_of_week = tm.tm_wday;
    dt->utc_offset = 0;
    return true;
}

/* ---- folders */
char *SDL_SYS_GetBasePath(void)
{
    return SDL_strdup("/dev_hdd0/game/NWCRASH01/USRDIR/");
}

char *SDL_SYS_GetExeName(void)
{
    return NULL;
}

char *SDL_SYS_GetPrefPath(const char *org, const char *app)
{
    (void)org, (void)app;
    return SDL_SYS_GetBasePath();
}

char *SDL_SYS_GetUserFolder(SDL_Folder folder)
{
    (void)folder;
    SDL_Unsupported();
    return NULL;
}

/* ---- sound: a port of blocks of 256 frames, two floats each, that the console reads round */
#define PS3_AUDIO_BLOCKS AUDIO_BLOCK_16

struct SDL_PrivateAudioData {
    u32 port;
    audioPortConfig config;
    sys_event_queue_t queue;
    sys_ipc_key_t key;
    u32 next;
    bool open, notified;
    float *mix;
};

static bool ps3_audio_open(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *h = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*h));
    if (!h) {
        return false;
    }
    device->hidden = h;
    device->spec.format = SDL_AUDIO_F32;
    device->spec.channels = 2;
    device->spec.freq = 48000;
    device->sample_frames = AUDIO_BLOCK_SAMPLES;
    SDL_UpdatedAudioDeviceFormat(device);
    audioPortParam param;
    SDL_zero(param);
    param.numChannels = AUDIO_PORT_2CH;
    param.numBlocks = PS3_AUDIO_BLOCKS;
    param.level = 1.0f;
    s32 error = audioPortOpen(&param, &h->port);
    if (error) {
        return SDL_SetError("audioPortOpen: 0x%x", (unsigned)error);
    }
    h->open = true;
    h->mix = (float *)SDL_aligned_alloc(128, (size_t)device->buffer_size);
    if (!h->mix || audioGetPortConfig(h->port, &h->config) != 0) {
        return SDL_SetError("audioGetPortConfig");
    }
    SDL_memset((void *)(uintptr_t)h->config.audioDataStart, 0, h->config.portSize);
    h->notified = audioCreateNotifyEventQueue(&h->queue, &h->key) == 0 && audioSetNotifyEventQueue(h->key) == 0;
    if (h->notified) {
        sysEventQueueDrain(h->queue);
    }
    error = audioPortStart(h->port);
    h->next = 1;
    return error == 0 || SDL_SetError("audioPortStart: 0x%x", (unsigned)error);
}

static u32 ps3_audio_reading(const struct SDL_PrivateAudioData *h)
{
    return (u32)(*(const volatile u64 *)(uintptr_t)h->config.readIndex) % PS3_AUDIO_BLOCKS;
}

/* Keeps two blocks between the one read and the one written. */
static bool ps3_audio_wait(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *h = device->hidden;
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        const u32 ahead = (h->next + PS3_AUDIO_BLOCKS - ps3_audio_reading(h)) % PS3_AUDIO_BLOCKS;
        if (ahead >= 1 && ahead <= 3) {
            break;
        }
        if (ahead == 0 || ahead > 5) { /* the console has overtaken this */
            h->next = (ps3_audio_reading(h) + 2) % PS3_AUDIO_BLOCKS;
            break;
        }
        sys_event_t event;
        if (!h->notified || sysEventQueueReceive(h->queue, &event, 20000) != 0) {
            sysUsleep(1000);
        }
    }
    return true;
}

static bool ps3_audio_play(SDL_AudioDevice *device, const Uint8 *buffer, int size)
{
    struct SDL_PrivateAudioData *h = device->hidden;
    float *out = (float *)(uintptr_t)h->config.audioDataStart + h->next * AUDIO_BLOCK_SAMPLES * 2;
    SDL_memcpy(out, buffer, (size_t)size);
    __asm__ volatile("lwsync");
    h->next = (h->next + 1) % PS3_AUDIO_BLOCKS;
    return true;
}

static Uint8 *ps3_audio_buffer(SDL_AudioDevice *device, int *size)
{
    (void)size;
    return (Uint8 *)device->hidden->mix;
}

static void ps3_audio_close(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *h = device->hidden;
    if (h) {
        if (h->open) {
            audioPortStop(h->port);
            if (h->notified) {
                audioRemoveNotifyEventQueue(h->key);
                sysEventQueueDestroy(h->queue, 0);
            }
            audioPortClose(h->port);
        }
        SDL_aligned_free(h->mix);
        SDL_free(h);
        device->hidden = NULL;
    }
}

static void ps3_audio_thread(SDL_AudioDevice *device)
{
    (void)device;
    SDL_SetCurrentThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
}

static void ps3_audio_quit(void)
{
    audioQuit();
}

static bool ps3_audio_init(SDL_AudioDriverImpl *impl)
{
    const s32 error = audioInit();
    if (error != 0) {
        return SDL_SetError("audioInit: 0x%x", (unsigned)error);
    }
    impl->OpenDevice = ps3_audio_open;
    impl->PlayDevice = ps3_audio_play;
    impl->WaitDevice = ps3_audio_wait;
    impl->GetDeviceBuf = ps3_audio_buffer;
    impl->CloseDevice = ps3_audio_close;
    impl->ThreadInit = ps3_audio_thread;
    impl->Deinitialize = ps3_audio_quit;
    impl->OnlyHasDefaultPlaybackDevice = true;
    return true;
}

AudioBootStrap PS2AUDIO_bootstrap = { "ps3", "PS3 libaudio", ps3_audio_init, false, false };

/* What SDL_iostream.c opens files with: newlib's buffer of 1 KB would be a system call for every one. */
FILE *nw_ps3_fopen(const char *path, const char *mode)
{
    FILE *f = fopen(path, mode);
    if (f) {
        setvbuf(f, NULL, _IOFBF, 32 * 1024);
    }
    return f;
}

/* What SDL_sysfsops.c removes with: newlib's remove() only does files. */
int nw_ps3_remove(const char *path)
{
    if (sysLv2FsUnlink(path) == 0 || sysLv2FsRmdir(path) == 0) {
        return 0;
    }
    struct stat st;
    const bool there = stat(path, &st) == 0;
    errno = !there ? ENOENT : S_ISDIR(st.st_mode) ? ENOTEMPTY : EACCES;
    return -1;
}

static bool ps3_is(const char *path, mode_t type)
{
    struct stat st;
    return stat(path, &st) == 0 && (st.st_mode & S_IFMT) == type;
}

/* And makes folders with: of one that is there the console says "is a directory", not "exists". */
int nw_ps3_mkdir(const char *path, mode_t mode)
{
    if (ps3_is(path, S_IFDIR)) {
        errno = EEXIST;
        return -1;
    }
    return mkdir(path, mode);
}

/* And renames with: the console renames onto no file that is there. */
int nw_ps3_rename(const char *from, const char *to)
{
    if (rename(from, to) == 0) {
        return 0;
    }
    const int error = errno;
    if (ps3_is(from, S_IFREG) && ps3_is(to, S_IFREG) && sysLv2FsUnlink(to) == 0) {
        return rename(from, to);
    }
    errno = error;
    return -1;
}
