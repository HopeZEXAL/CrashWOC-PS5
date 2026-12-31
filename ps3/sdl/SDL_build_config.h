/* SDL3 on the PS3 (ps3sys.c): threads, clock, files and sound; no video, events only by hand. */
#ifndef SDL_build_config_h_
#define SDL_build_config_h_

#include <SDL3/SDL_platform_defines.h>

#define HAVE_GCC_ATOMICS 1
#define HAVE_STDARG_H 1
#define HAVE_STDDEF_H 1
#define HAVE_STDINT_H 1
#define HAVE_FLOAT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_LIMITS_H 1
#define HAVE_MATH_H 1
#define HAVE_SIGNAL_H 1
#define HAVE_STDIO_H 1
#define HAVE_STDLIB_H 1
#define HAVE_STRINGS_H 1
#define HAVE_STRING_H 1
#define HAVE_SYS_TYPES_H 1
#define HAVE_WCHAR_H 1
#define HAVE_LIBC 1
#define HAVE_ABS 1
#define HAVE_ATAN2F 1
#define HAVE_ATOF 1
#define HAVE_VSSCANF 1 /* SDL's own has no %n */
#define HAVE_BCOPY 1
#define HAVE_CALLOC 1
#define HAVE_COSF 1
#define HAVE_FABS 1
#define HAVE_FABSF 1
#define HAVE_FREE 1
#define HAVE_FSEEKO 1
#define HAVE_MALLOC 1
#define HAVE_MEMCMP 1
#define HAVE_MEMCPY 1
#define HAVE_MEMMOVE 1
#define HAVE_MEMSET 1
#define HAVE_REALLOC 1
#define HAVE_SINF 1
#define HAVE_SQRT 1
#define HAVE_SQRTF 1
#define HAVE_STRCHR 1
#define HAVE_STRCMP 1
#define HAVE_STRLEN 1
#define HAVE_STRNCMP 1
#define HAVE_STRRCHR 1
#define HAVE_STRSTR 1

#define DYNAPI_NEEDS_DLOPEN 1 /* there is none, so no dynamic API */
#define SDL_THREAD_VITA 1 /* the slot for ps3sys.c's: include/psp2/types.h */
#define SDL_FSOPS_POSIX 1
#define SDL_AUDIO_DRIVER_PS2 1 /* the slot for ps3sys.c's */

#define SDL_VIDEO_DRIVER_DUMMY 1
#define SDL_CAMERA_DRIVER_DUMMY 1
#define SDL_DIALOG_DUMMY 1
#define SDL_GPU_DISABLED 1
#define SDL_HAPTIC_DISABLED 1
#define SDL_HIDAPI_DISABLED 1
#define SDL_JOYSTICK_DISABLED 1
#define SDL_LOADSO_DUMMY 1
#define SDL_PROCESS_DUMMY 1
#define SDL_SENSOR_DISABLED 1
#define SDL_TRAY_DUMMY 1
#define SDL_DISABLE_ALTIVEC 1

#endif
