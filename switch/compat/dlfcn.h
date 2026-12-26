/* Only for Dear ImGui's OpenGL loader, which asks libGL for its functions: SDL has them from EGL. */
#ifndef NUWORLD_SWITCH_DLFCN_H
#define NUWORLD_SWITCH_DLFCN_H

#include <string.h>

#include <SDL3/SDL_video.h>

#define RTLD_LAZY 1
#define RTLD_LOCAL 0
#define RTLD_NOLOAD 4

static inline SDL_FunctionPointer nw_switch_gl(const unsigned char *name)
{
    return SDL_GL_GetProcAddress((const char *)name);
}

static inline void *dlopen(const char *name, int mode)
{
    (void)name;
    (void)mode;
    return (void *)&nw_switch_gl;
}

static inline void *dlsym(void *lib, const char *name)
{
    (void)lib;
    return strncmp(name, "glXGetProcAddress", 17) == 0 ? (void *)&nw_switch_gl : (void *)SDL_GL_GetProcAddress(name);
}

static inline int dlclose(void *lib)
{
    (void)lib;
    return 0;
}

#endif
