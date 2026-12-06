/* Force-included into NuWorld when it renders through NWGL: SDL's OpenGL calls become NWGL's,
 * so NuWorld's own sources stay as they are. */
#ifndef NW_SDLGL_H
#define NW_SDLGL_H

/* Before any system header: sources that ask for GNU extensions get them. */
#if !defined(_GNU_SOURCE) && !defined(__PROSPERO__)
#define _GNU_SOURCE
#endif

#include <SDL3/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

SDL_GLContext nw_sdlgl_create(SDL_Window *window);
void nw_sdlgl_destroy(SDL_GLContext context);
bool nw_sdlgl_swap(SDL_Window *window);
SDL_FunctionPointer nw_sdlgl_proc(const char *name);
bool nw_sdlgl_set_interval(int interval);
bool nw_sdlgl_get_interval(int *interval);

#ifdef __cplusplus
}
#endif

#undef SDL_WINDOW_OPENGL
#ifdef __PROSPERO__
#define SDL_WINDOW_OPENGL 0
#else
#define SDL_WINDOW_OPENGL SDL_WINDOW_VULKAN
#endif
#define SDL_GL_SetAttribute(attr, value) ((void)(attr), (void)(value), true)
#define SDL_GL_CreateContext(window) nw_sdlgl_create(window)
#define SDL_GL_DestroyContext(context) nw_sdlgl_destroy(context)
#define SDL_GL_GetProcAddress(name) nw_sdlgl_proc(name)
#define SDL_GL_SwapWindow(window) nw_sdlgl_swap(window)
#define SDL_GL_SetSwapInterval(interval) nw_sdlgl_set_interval(interval)
#define SDL_GL_GetSwapInterval(interval) nw_sdlgl_get_interval(interval)
#define SDL_GL_MakeCurrent(window, context) ((void)(window), (void)(context), true)
#define ImGui_ImplSDL3_InitForOpenGL(window, context) ImGui_ImplSDL3_InitForOther(window)

#endif
