/* NuWorld's window drawn through NWGL: the surface comes from SDL's Vulkan support on a desktop,
 * and from the display (VK_KHR_display) on the PS5, where RADV is linked in. */
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include "nwgl.h"

/* nw_sdlgl.h is force-included: its macros must not rename what this file defines. */
#undef SDL_GL_CreateContext
#undef SDL_GL_GetProcAddress
#undef SDL_GL_SwapWindow

SDL_GLContext nw_sdlgl_create(SDL_Window *window);
void nw_sdlgl_destroy(SDL_GLContext context);
bool nw_sdlgl_swap(SDL_Window *window);
SDL_FunctionPointer nw_sdlgl_proc(const char *name);
bool nw_sdlgl_set_interval(int interval);
bool nw_sdlgl_get_interval(int *interval);

#ifdef __PROSPERO__
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL vk_icdGetInstanceProcAddr(VkInstance instance, const char *name);

/* The first display, plane 0, at the mode nearest 1920x1080 (NW_PS5_WIDTH/HEIGHT pick another). */
static bool nw_sdlgl_surface(void *user, VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR *surface,
                             uint32_t *width, uint32_t *height)
{
    (void)user;
    PFN_vkGetPhysicalDeviceDisplayPropertiesKHR get_displays =
        (PFN_vkGetPhysicalDeviceDisplayPropertiesKHR)vk_icdGetInstanceProcAddr(
            instance, "vkGetPhysicalDeviceDisplayPropertiesKHR");
    PFN_vkGetDisplayModePropertiesKHR get_modes =
        (PFN_vkGetDisplayModePropertiesKHR)vk_icdGetInstanceProcAddr(instance, "vkGetDisplayModePropertiesKHR");
    PFN_vkCreateDisplayPlaneSurfaceKHR create =
        (PFN_vkCreateDisplayPlaneSurfaceKHR)vk_icdGetInstanceProcAddr(instance, "vkCreateDisplayPlaneSurfaceKHR");
    if (!get_displays || !get_modes || !create) {
        return SDL_SetError("VK_KHR_display is missing");
    }
    uint32_t n = 1;
    VkDisplayPropertiesKHR display;
    VkResult r = get_displays(gpu, &n, &display);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0) {
        return SDL_SetError("no display (%d)", (int)r);
    }
    uint32_t nm = 0;
    get_modes(gpu, display.display, &nm, NULL);
    if (nm == 0) {
        return SDL_SetError("the display has no modes");
    }
    VkDisplayModePropertiesKHR *modes = SDL_calloc(nm, sizeof(*modes));
    get_modes(gpu, display.display, &nm, modes);
    const char *ew = SDL_getenv("NW_PS5_WIDTH"), *eh = SDL_getenv("NW_PS5_HEIGHT");
    uint32_t want_w = ew ? (uint32_t)SDL_atoi(ew) : 1920, want_h = eh ? (uint32_t)SDL_atoi(eh) : 1080;
    VkDisplayModePropertiesKHR *mode = &modes[0];
    for (uint32_t i = 0; i < nm; i++) {
        VkExtent2D e = modes[i].parameters.visibleRegion;
        if (e.width == want_w && e.height == want_h) {
            mode = &modes[i];
            break;
        }
    }
    VkDisplaySurfaceCreateInfoKHR si = { VK_STRUCTURE_TYPE_DISPLAY_SURFACE_CREATE_INFO_KHR };
    si.displayMode = mode->displayMode;
    si.planeIndex = 0;
    si.transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    si.globalAlpha = 1.0f;
    si.alphaMode = VK_DISPLAY_PLANE_ALPHA_OPAQUE_BIT_KHR;
    si.imageExtent = mode->parameters.visibleRegion;
    *width = si.imageExtent.width;
    *height = si.imageExtent.height;
    SDL_free(modes);
    r = create(instance, &si, NULL, surface);
    return r == VK_SUCCESS || SDL_SetError("vkCreateDisplayPlaneSurfaceKHR: %d", (int)r);
}
#else
static bool nw_sdlgl_surface(void *user, VkInstance instance, VkPhysicalDevice gpu, VkSurfaceKHR *surface,
                             uint32_t *width, uint32_t *height)
{
    (void)gpu;
    SDL_Window *window = user;
    int w = 0, h = 0;
    if (!SDL_Vulkan_CreateSurface(window, instance, NULL, surface)) {
        return false;
    }
    SDL_GetWindowSizeInPixels(window, &w, &h);
    *width = (uint32_t)w;
    *height = (uint32_t)h;
    return true;
}
#endif

static int nw_sdlgl_context = 1;

static void nw_sdlgl_log(const char *message)
{
    SDL_Log("nwgl: %s", message);
}

SDL_GLContext nw_sdlgl_create(SDL_Window *window)
{
    NwglPlatform p;
    SDL_zero(p);
#ifdef __PROSPERO__
    static const char *const exts[] = { VK_KHR_DISPLAY_EXTENSION_NAME };
    p.get_instance_proc_addr = vk_icdGetInstanceProcAddr;
    p.instance_extensions = exts;
    p.instance_extension_count = 1;
    p.width = 1920;
    p.height = 1080;
#else
    Uint32 n = 0;
    const char *const *exts = SDL_Vulkan_GetInstanceExtensions(&n);
    p.instance_extensions = exts;
    p.instance_extension_count = n;
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    p.width = (uint32_t)w;
    p.height = (uint32_t)h;
#endif
    p.create_surface = nw_sdlgl_surface;
    p.user = window;
    p.samples = 1;
    p.debug = SDL_getenv("NWGL_DEBUG") != NULL;
    p.log = nw_sdlgl_log;
    if (!nwgl_create(&p)) {
        SDL_SetError("NWGL: %s", nwgl_error());
        nwgl_destroy();
        return NULL;
    }
    return (SDL_GLContext)&nw_sdlgl_context;
}

void nw_sdlgl_destroy(SDL_GLContext context)
{
    (void)context;
    nwgl_destroy();
}

#ifdef __PROSPERO__
int sceSystemServiceHideSplashScreen(void);
#endif

bool nw_sdlgl_swap(SDL_Window *window)
{
    bool ok = nwgl_swap();
#ifdef __PROSPERO__
    /* The launch picture (pic1) covers the screen until the title says it has drawn. */
    static bool splash_hidden;
    if (!splash_hidden) {
        splash_hidden = true;
        int r = sceSystemServiceHideSplashScreen();
        SDL_Log("nwgl: splash hidden (%d)", r);
    }
#endif
#ifndef __PROSPERO__
    int w = 0, h = 0;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    if (w > 0 && h > 0) {
        nwgl_resize((uint32_t)w, (uint32_t)h);
    }
#else
    (void)window;
#endif
    return ok;
}

SDL_FunctionPointer nw_sdlgl_proc(const char *name)
{
    return (SDL_FunctionPointer)nwgl_get_proc(name);
}

bool nw_sdlgl_set_interval(int interval)
{
    return nwgl_set_swap_interval(interval < 0 ? 1 : interval);
}

bool nw_sdlgl_get_interval(int *interval)
{
    *interval = nwgl_get_swap_interval();
    return true;
}
