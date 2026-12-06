/* NWGL: the slice of OpenGL 3.3 core that NuWorld and Dear ImGui use, on Vulkan.
 *
 * One context, used from one thread. The default framebuffer (0) is an image of the
 * size given at creation (or nwgl_resize), with depth and stencil; nwgl_swap shows it,
 * flipped to the screen's orientation, through a Vulkan swap chain on the surface the
 * platform makes. Everything is recorded into one command buffer per frame. */
#ifndef NWGL_H
#define NWGL_H

#include <stdbool.h>
#include <stdint.h>

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include <vulkan/vulkan.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NwglPlatform {
    /* The instance's vkGetInstanceProcAddr; NULL loads the system's Vulkan loader. */
    PFN_vkGetInstanceProcAddr get_instance_proc_addr;
    /* Instance extensions the surface needs (VK_KHR_surface is added). */
    const char *const *instance_extensions;
    uint32_t instance_extension_count;
    /* Makes the surface; width and height may be updated to the surface's size. */
    bool (*create_surface)(void *user, VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR *surface,
                           uint32_t *width, uint32_t *height);
    void *user;
    uint32_t width, height;
    int samples; /* of the default framebuffer, 1 for none */
    bool debug;  /* the validation layer, when present */
    void (*log)(const char *message); /* NULL: stderr */
} NwglPlatform;

/* false with nwgl_error() set. */
bool nwgl_create(const NwglPlatform *platform);
void nwgl_destroy(void);
const char *nwgl_error(void);

/* Shows the default framebuffer and starts the next frame. */
bool nwgl_swap(void);
/* 0 shows frames as soon as they are done (when the surface can), 1 at vblank. */
bool nwgl_set_swap_interval(int interval);
int nwgl_get_swap_interval(void);
/* A new size of the default framebuffer and the swap chain. */
void nwgl_resize(uint32_t width, uint32_t height);
void nwgl_size(uint32_t *width, uint32_t *height);

/* A GL entry point by name, as SDL_GL_GetProcAddress; NULL for one NWGL lacks. */
void *nwgl_get_proc(const char *name);

#ifdef __cplusplus
}
#endif

#endif
