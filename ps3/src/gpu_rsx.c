/* gpu.h on the PS3's RSX. */
#include "gpu_rsx.h"

#include <malloc.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <rsx/rsx.h>
#include <sys/process.h>
#include <sysutil/video.h>

#include "gfx/packet.h"
#include "gfx/vif.h"
#include "gpu.h"
#include "platform/log.h"
#include "rsx_heap.h"
#include "shaders.h"
#include "trace.h"

#define NV_BUFFERS 3 /* one can be kept as a picture (nv_gpu_keep) while two take turns */
#define NV_FRAMES 2
#define NV_FRAME_BYTES (4u * 1024 * 1024)
#define NV_COMMANDS (2u * 1024 * 1024)
#define NV_HOST (NV_COMMANDS + NV_FRAMES * NV_FRAME_BYTES)
#define NV_MAX_VERTS 65535u
#define NV_LABEL 255
#define NV_LABEL_IDLE 254
#define NV_ATTRIBUTES 5

/* GCM's vertex types that PSL1GHT has no names for. */
#define NV_TYPE_S16 5   /* -32768 to 32767 */
#define NV_TYPE_U8_INT 7 /* 0 to 255 */

enum { NV_VS_MESH, NV_VS_CLIP, NV_VS_LIT, NV_VS_SKIN, NV_VS_PARTICLE, NV_VS_WATER, NV_VS_SHINE, NV_VS_SHINE_SKIN, NV_VS_COUNT };
enum { NV_FS_PLAIN, NV_FS_TEXTURE, NV_FS_GLASS, NV_FS_KINDS }; /* the glass has NV_FX_NONE and _MIX alone */
enum { NV_FX_NONE, NV_FX_MIX, NV_FX_DIM, NV_FX_ALPHA, NV_FX_MIX_COLOURED, NV_FX_DIM_COLOURED, NV_FX_DARK, NV_FX_COUNT };
/* ps3/shaders/vertex.vcg's registers. */
enum { NV_C_LV = 0, NV_C_MISC = 4, NV_C_SCALE = 5, NV_C_LIGHT = 6, NV_C_SPOT = 15, NV_C_CONE = 16, NV_C_LIST = 17, NV_C_UV = 18, NV_C_BLOCK = 32 };

typedef struct NvTexture {
    gcmTexture gcm;
    void *mem; /* NULL: another's */
    uint8_t levels;
} NvTexture;

typedef struct NvAttribute {
    uint8_t stream, offset, components, type;
} NvAttribute;

static struct {
    gcmContextData *ctx;
    uint8_t *host;
    uint32_t host_offset, local, local_size;
    char error[128], mode[64];
    videoResolution out;
    uint32_t pitch, out_pitch;
    void *buffer[NV_BUFFERS], *shown[2];
    uint32_t offset[NV_BUFFERS], shown_offset[2], depth;
    int back, front, kept, show;
    bool scaled, drawn, ready, full;
    bool written; /* its own memory since the RSX last forgot what it had read of it */
    NvTexture picture, copy, half;
    uint32_t half_pitch, half_offset, half_depth; /* half_pitch 0: there is none */
    bool halved;      /* it is what is drawn to */

    const rsxVertexProgram *vs[NV_VS_COUNT];
    const void *vs_code[NV_VS_COUNT];
    const rsxFragmentProgram *fs[NV_FS_KINDS][NV_FX_COUNT];
    uint32_t fs_at[NV_FS_KINDS][NV_FX_COUNT];
    uint16_t *quads;
    float *corners;

    uint8_t *frame[NV_FRAMES];
    uint32_t used, slot, fence[NV_FRAMES], fences, waited, idles;
    gcmTexture fog;
    float fog_scale;
    bool has_fog, fog_coloured, dark;
    float spot[4], cone[4];

    /* what the RSX has */
    int now_vs, now_fs, now_depth, now_stencil, now_blend, now_mask, now_test, now_sampler, now_scissor[4];
    unsigned now_tex, now_block;
    bool now_fog, now_glass;
    uint32_t now_verts[2];
} g;

static bool nv_fail(const char *what, int code)
{
    SDL_snprintf(g.error, sizeof(g.error), "%s: 0x%08x", what, (unsigned)code);
    return false;
}

const char *nv_rsx_error(void)
{
    return g.error;
}

const char *nv_rsx_mode(void)
{
    return g.mode;
}

/* What the pictures left of the RSX's memory, in one piece, for rsx_heap.h. */
static bool nv_heap_open(void)
{
    uint32_t lo = 0, hi = g.local_size;
    while (hi - lo > 64u << 10) { /* PSL1GHT's heap tells nobody how large its largest block is */
        const uint32_t mid = lo + (hi - lo) / 2;
        void *p = rsxMemalign(NV_HEAP_UNIT, mid);
        if (p) {
            rsxFree(p);
            lo = mid;
        } else {
            hi = mid;
        }
    }
    void *all = lo ? rsxMemalign(NV_HEAP_UNIT, lo) : NULL;
    return all && nv_heap_init((uint32_t)(uintptr_t)all, lo);
}

static uint32_t nv_address(const void *p)
{
    return (uint32_t)(uintptr_t)p;
}

/* Where the RSX finds an address: its own memory or the part of the main memory it can see. */
static uint32_t nv_at(uint32_t address, uint8_t *location)
{
    if (address >= g.local) {
        *location = GCM_LOCATION_RSX;
        return address - g.local;
    }
    *location = GCM_LOCATION_CELL;
    return address - nv_address(g.host) + g.host_offset;
}

static uint32_t nv_label(uint8_t index)
{
    return *(volatile uint32_t *)gcmGetLabelAddress(index);
}

static void nv_wait_label(uint8_t index, uint32_t value)
{
    const uint64_t start = SDL_GetTicksNS();
    while ((int32_t)(nv_label(index) - value) < 0) {
        SDL_DelayNS(50 * 1000);
        if (SDL_GetTicksNS() - start > 20 * SDL_NS_PER_SECOND) { /* it never will: better the home menu than for ever */
            char state[200];
            nv_rsx_state(state, sizeof(state));
            nw_trace("the RSX has stopped: label %d is not %u; %s", index, (unsigned)value, state);
            sysProcessExit(1);
        }
    }
}

void nv_rsx_state(char *out, size_t size)
{
    if (!g.ctx) {
        SDL_strlcpy(out, "no RSX yet", size);
        return;
    }
    const gcmControlRegister *r = gcmGetControlRegister();
    SDL_snprintf(out, size, "RSX get %x put %x ref %x, labels %u of %u and %u of %u, buffer %d", (unsigned)*(const volatile u32 *)&r->get,
                 (unsigned)*(const volatile u32 *)&r->put, (unsigned)*(const volatile u32 *)&r->ref, (unsigned)nv_label(NV_LABEL),
                 (unsigned)g.fences, (unsigned)nv_label(NV_LABEL_IDLE), (unsigned)g.idles, g.back);
}

static void nv_finish(void)
{
    rsxSetWriteBackendLabel(g.ctx, NV_LABEL_IDLE, ++g.idles);
    rsxFlushBuffer(g.ctx);
    nv_wait_label(NV_LABEL_IDLE, g.idles);
}

static bool nv_video(void)
{
    static const struct {
        uint8_t id;
        const char *name;
    } modes[] = { { VIDEO_RESOLUTION_720, "720p" }, { VIDEO_RESOLUTION_1080, "1080" }, { VIDEO_RESOLUTION_576, "576" }, { VIDEO_RESOLUTION_480, "480" } };
    videoState state;
    for (size_t i = 0; i < SDL_arraysize(modes); i++) {
        if (videoGetResolutionAvailability(VIDEO_PRIMARY, modes[i].id, VIDEO_ASPECT_AUTO, 0) != 1 ||
            videoGetResolution(modes[i].id, &g.out) != 0) {
            continue;
        }
        videoConfiguration config = { 0 };
        config.resolution = modes[i].id;
        config.format = VIDEO_BUFFER_FORMAT_XRGB;
        config.aspect = VIDEO_ASPECT_AUTO;
        config.pitch = gcmGetTiledPitchSize(g.out.width * 4u);
        if (videoConfigure(VIDEO_PRIMARY, &config, NULL, 0) != 0) {
            continue;
        }
        for (int wait = 0; wait < 100 && videoGetState(VIDEO_PRIMARY, 0, &state) == 0 && state.state == VIDEO_STATE_BUSY; wait++) {
            SDL_Delay(10);
        }
        g.out_pitch = config.pitch;
        SDL_snprintf(g.mode, sizeof(g.mode), "%s (%ux%u)", modes[i].name, g.out.width, g.out.height);
        return true;
    }
    return nv_fail("No video mode", 0);
}

/* A buffer in a tile of the RSX's, which it draws to faster; it does without when that fails. */
static void *nv_surface(uint32_t pitch, uint32_t height, int tile, bool depth, uint32_t *offset)
{
    const uint32_t size = rsxAlign(GCM_TILE_ALIGN_OFFSET, pitch * rsxAlign(GCM_TILE_LOCAL_ALIGN_HEIGHT, height));
    void *mem = rsxMemalign(GCM_TILE_ALIGN_SIZE, size);
    if (!mem || rsxAddressToOffset(mem, offset) != 0) {
        nv_fail("No graphics memory for the picture", (int)size);
        return NULL;
    }
    int err = gcmSetTileInfo((uint8_t)tile, GCM_LOCATION_RSX, *offset, size, pitch,
                             GCM_COMPMODE_DISABLED, 0, depth ? 2 : 0);
    err = err ? err : gcmBindTile((uint8_t)tile);
    if (err) {
        SDL_Log("tile %d: 0x%08x", tile, (unsigned)err);
    }
    return mem;
}

bool nv_rsx_open(void)
{
    g.host = memalign(1024 * 1024, NV_HOST);
    if (!g.host) {
        return nv_fail("No memory for the graphics", NV_HOST);
    }
    nw_trace("rsxInit");
    int err = rsxInit(&g.ctx, NV_COMMANDS, NV_HOST, g.host);
    if (err || !g.ctx) {
        return nv_fail("rsxInit", err);
    }
    gcmConfiguration config;
    gcmGetConfiguration(&config);
    g.local = (uint32_t)config.localAddress;
    g.local_size = config.localSize;
    if (rsxAddressToOffset(g.host, &g.host_offset) != 0) {
        return nv_fail("The main memory is not mapped", 0);
    }
    for (int i = 0; i < NV_FRAMES; i++) {
        g.frame[i] = g.host + NV_COMMANDS + (uint32_t)i * NV_FRAME_BYTES;
    }
    nw_trace("video");
    if (!nv_video()) {
        return false;
    }
    gcmSetFlipMode(GCM_FLIP_VSYNC);
    *(volatile uint32_t *)gcmGetLabelAddress(NV_LABEL) = 0;
    *(volatile uint32_t *)gcmGetLabelAddress(NV_LABEL_IDLE) = 0;
    nw_trace("video is %s; the RSX's first commands", g.mode);
    nv_finish();

    nw_trace("buffers");
    g.pitch = gcmGetTiledPitchSize(NV_WIDTH * 4);
    g.scaled = g.out.width != NV_WIDTH || g.out.height != NV_HEIGHT;
    int tile = 0;
    for (int i = 0; i < NV_BUFFERS; i++) {
        if (!(g.buffer[i] = nv_surface(g.pitch, NV_HEIGHT, tile++, false, &g.offset[i]))) {
            return false;
        }
        if (!g.scaled && (err = gcmSetDisplayBuffer((uint8_t)i, g.offset[i], g.pitch, NV_WIDTH, NV_HEIGHT)) != 0) {
            return nv_fail("gcmSetDisplayBuffer", err);
        }
    }
    for (int i = 0; g.scaled && i < 2; i++) {
        if (!(g.shown[i] = nv_surface(g.out_pitch, g.out.height, tile++, false, &g.shown_offset[i]))) {
            return false;
        }
        if ((err = gcmSetDisplayBuffer((uint8_t)i, g.shown_offset[i], g.out_pitch, g.out.width, g.out.height)) != 0) {
            return nv_fail("gcmSetDisplayBuffer", err);
        }
    }
    if (!nv_surface(g.pitch, NV_HEIGHT, tile++, true, &g.depth)) {
        return false;
    }
    g.half_pitch = gcmGetTiledPitchSize(NV_WIDTH / 2 * 4);
    if (!nv_surface(g.half_pitch, NV_HEIGHT / 2, tile++, false, &g.half_offset) ||
        !nv_surface(g.half_pitch, NV_HEIGHT / 2, tile, true, &g.half_depth)) {
        g.half_pitch = 0;
        g.error[0] = 0;
    }
    g.kept = -1;
    g.front = NV_BUFFERS - 1;
    return true;
}

/* The back buffer to the television at its next refresh; the RSX does nothing more until then. */
static void nv_flip(void)
{
    int id = g.back;
    if (g.scaled) {
        id = g.show;
        g.show ^= 1;
        gcmTransferScale scale;
        gcmTransferSurface to;
        SDL_zero(scale);
        SDL_zero(to);
        scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
        scale.format = GCM_TRANSFER_SCALE_FORMAT_X8R8G8B8;
        scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
        scale.clipW = scale.outW = g.out.width;
        scale.clipH = scale.outH = g.out.height;
        scale.ratioX = rsxGetFixedSint32((float)NV_WIDTH / g.out.width);
        scale.ratioY = rsxGetFixedSint32((float)NV_HEIGHT / g.out.height);
        scale.inW = NV_WIDTH;
        scale.inH = NV_HEIGHT;
        scale.pitch = (uint16_t)g.pitch;
        scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
        scale.interp = GCM_TRANSFER_INTERPOLATOR_LINEAR;
        scale.offset = g.offset[g.back];
        to.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
        to.pitch = (uint16_t)g.out_pitch;
        to.offset = g.shown_offset[id];
        rsxSetTransferScaleMode(g.ctx, GCM_TRANSFER_LOCAL_TO_LOCAL, GCM_TRANSFER_SURFACE);
        rsxSetTransferScaleSurface(g.ctx, &scale, &to);
    }
    /* gcmSetFlip moves the RSX's end of the commands on by its own two words from where that was, not from where the
     * commands end. After a step to the buffer's next part, that end lies behind the RSX, which then takes for commands
     * whatever is in the memory. So the end goes to the right place first, with room for the flip in the same part. */
    while ((uint32_t)(uintptr_t)g.ctx->end - (uint32_t)(uintptr_t)g.ctx->current < 512) {
        rsxSetNopCommand(g.ctx, 16);
    }
    rsxFlushBuffer(g.ctx);
    gcmSetFlip(g.ctx, (uint8_t)id);
    rsxFlushBuffer(g.ctx);
    gcmSetWaitFlip(g.ctx);
    g.front = g.back;
    do {
        g.back = (g.back + 1) % NV_BUFFERS;
    } while (g.back == g.kept || g.back == g.front);
}

uint32_t *nv_rsx_picture(void)
{
    nv_finish();
    return (uint32_t *)(void *)g.frame[0];
}

void nv_rsx_show(void)
{
    uint8_t location;
    const uint32_t from = nv_at(nv_address(g.frame[0]), &location);
    rsxSetTransferImage(g.ctx, GCM_TRANSFER_MAIN_TO_LOCAL, g.offset[g.back], g.pitch, 0, 0, from, NV_WIDTH * 4, 0, 0, NV_WIDTH,
                        NV_HEIGHT, 4);
    static int shows;
    if (shows < 3) {
        nw_trace("text screen %d", ++shows);
    }
    nv_flip();
    nv_finish();
}

void nv_rsx_show_again(void)
{
    nv_finish();
    nv_rsx_show();
}

/* ---- the renderer's */

static void *nv_local(size_t size)
{
    void *mem = (void *)(uintptr_t)nv_heap_alloc((uint32_t)size);
    if (!mem && !g.full) {
        g.full = true;
        NvHeapState state;
        nv_heap_state(&state);
        nw_log_error(NW_LOG_GFX, "graphics memory is full (%u KB asked for, %u MB free, %u KB in one piece; reported once)",
                     (unsigned)(size >> 10), (unsigned)(state.free >> 20), (unsigned)(state.largest >> 10));
    }
    g.written = true;
    return mem;
}

/* What goes to the RSX's memory is made here and copied in one go: that memory has no cache. */
static void *nv_staging(size_t size)
{
    static void *mem;
    static size_t cap;
    if (size > cap) {
        SDL_free(mem);
        cap = SDL_max(size, (size_t)512 * 1024);
        mem = SDL_malloc(cap);
        cap = mem ? cap : 0;
    }
    return mem;
}

bool nv_gpu_init(void)
{
    if (g.ready) {
        return true;
    }
    if (!nv_heap_open()) {
        return false;
    }
    for (int i = 0; i < NV_VS_COUNT; i++) {
        uint32_t size;
        void *code;
        g.vs[i] = (const rsxVertexProgram *)(const void *)nv_vertex_programs[i];
        rsxVertexProgramGetUCode(g.vs[i], &code, &size);
        g.vs_code[i] = code;
    }
    for (int i = 0; i < NV_FS_GLASS * NV_FX_COUNT + 2; i++) {
        uint32_t size;
        void *code;
        const rsxFragmentProgram *fs = (const rsxFragmentProgram *)(const void *)nv_fragment_programs[i];
        rsxFragmentProgramGetUCode(fs, &code, &size);
        void *mem = nv_local(size);
        if (!mem) {
            return false;
        }
        memcpy(mem, code, size);
        g.fs[i / NV_FX_COUNT][i % NV_FX_COUNT] = fs;
        g.fs_at[i / NV_FX_COUNT][i % NV_FX_COUNT] = nv_address(mem) - g.local;
    }
    static const float corners[4][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f } };
    static const uint8_t quad[6] = { 0, 1, 2, 1, 3, 2 };
    g.corners = nv_local(sizeof(corners));
    g.quads = nv_local(NV_MAX_VERTS / 4 * 6 * 2);
    if (!g.corners || !g.quads) {
        return false;
    }
    memcpy(g.corners, corners, sizeof(corners));
    for (uint32_t i = 0; i < NV_MAX_VERTS / 4 * 6; i++) {
        g.quads[i] = (uint16_t)(i / 6 * 4 + quad[i % 6]);
    }
    g.ready = true;
    NvHeapState state;
    nv_heap_state(&state);
    nw_log_info(NW_LOG_GFX, "RSX: %s, %u MB for textures and meshes", g.mode, (unsigned)(state.free >> 20));
    return true;
}

unsigned nv_gpu_buffer(const void *data, size_t size)
{
    void *mem = nv_local(size);
    if (mem) {
        memcpy(mem, data, size);
    }
    return nv_address(mem);
}

unsigned nv_gpu_indices(const uint32_t *idx, uint32_t n, uint32_t nverts)
{
    if (nverts > NV_MAX_VERTS) {
        nw_log_warn(NW_LOG_GFX, "a mesh of %u vertices is not drawn", (unsigned)nverts);
        return 0;
    }
    uint16_t *made = nv_staging((size_t)n * 2);
    for (uint32_t i = 0; made && i < n; i++) {
        made[i] = (uint16_t)idx[i];
    }
    return made ? nv_gpu_buffer(made, (size_t)n * 2) : 0;
}

void nv_gpu_buffer_free(unsigned buffer)
{
    if (buffer) {
        nv_heap_free(buffer);
    }
}

/* What a coordinate adds to a texel's place in a swizzled level: the bits of x and y in turn, x's lowest, then those that
 * only the longer side has. */
static void nv_swizzle_steps(uint32_t *out, uint32_t n, uint32_t other, bool y)
{
    for (uint32_t v = 0; v < n; v++) {
        uint32_t at = 0, bit = 0;
        for (uint32_t b = 1; b < SDL_max(n, other); b <<= 1) {
            if (y && b < other) {
                bit++;
            }
            if (b < n) {
                at |= (v & b ? 1u : 0u) << bit++;
            }
            if (!y && b < other) {
                bit++;
            }
        }
        out[v] = at;
    }
}

static inline uint32_t nv_argb(const uint8_t *c, bool alpha)
{
    return (alpha ? (uint32_t)c[3] : 0x80u) << 24 | (uint32_t)c[0] << 16 | (uint32_t)c[1] << 8 | c[2];
}

unsigned nv_gpu_texture(const NwTex *t, const NwTex *clut)
{
    const uint32_t w0 = t->levels[0].width, h0 = t->levels[0].height;
    const bool swizzled = !(w0 & (w0 - 1)) && !(h0 & (h0 - 1));
    if (!w0 || !h0 || w0 > 4096 || h0 > 4096) {
        nw_log_warn(NW_LOG_GFX, "a %ux%u texture is not drawn", (unsigned)w0, (unsigned)h0);
        return 0;
    }
    uint32_t levels = 1, texels = w0 * h0;
    while (swizzled && levels < t->nlevels && (w0 >> levels || h0 >> levels) &&
           t->levels[levels].width == SDL_max(w0 >> levels, 1) && t->levels[levels].height == SDL_max(h0 >> levels, 1)) {
        texels += t->levels[levels].width * t->levels[levels].height;
        levels++;
    }
    NvTexture *tex = SDL_calloc(1, sizeof(*tex));
    uint32_t *made = tex ? nv_staging((size_t)texels * 4) : NULL;
    void *mem = made ? nv_local((size_t)texels * 4) : NULL;
    if (!mem) {
        SDL_free(tex);
        return 0;
    }
    uint32_t palette[256];
    for (uint32_t i = 0; t->ncolours && i < 256; i++) {
        palette[i] = nv_argb((clut ? clut : t)->clut[i], t->tcc);
    }
    static uint32_t xs[4096], ys[4096];
    uint32_t *out = made;
    for (uint32_t l = 0; l < levels; l++) {
        const uint32_t w = t->levels[l].width, h = t->levels[l].height;
        const uint8_t *in = t->levels[l].texels;
        if (swizzled) {
            nv_swizzle_steps(xs, w, h, false);
            nv_swizzle_steps(ys, h, w, true);
        }
        for (uint32_t y = 0; y < h; y++) {
            for (uint32_t x = 0; x < w; x++) {
                const uint32_t c = t->ncolours ? palette[in[x]] : nv_argb(in + x * 4, t->tcc);
                out[swizzled ? xs[x] + ys[y] : y * w + x] = c;
            }
            in += t->ncolours ? w : w * 4;
        }
        out += w * h;
    }
    memcpy(mem, made, (size_t)texels * 4);
    tex->mem = mem;
    tex->levels = (uint8_t)levels;
    tex->gcm.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | (swizzled ? GCM_TEXTURE_FORMAT_SWZ : GCM_TEXTURE_FORMAT_LIN);
    tex->gcm.mipmap = (uint8_t)levels;
    tex->gcm.dimension = GCM_TEXTURE_DIMS_2D;
    tex->gcm.cubemap = GCM_FALSE;
    tex->gcm.remap = GCM_TEXTURE_REMAP_MODE(GCM_TEXTURE_REMAP_ORDER_XYXY, GCM_TEXTURE_REMAP_COLOR_A, GCM_TEXTURE_REMAP_COLOR_R,
                                            GCM_TEXTURE_REMAP_COLOR_G, GCM_TEXTURE_REMAP_COLOR_B, GCM_TEXTURE_REMAP_TYPE_REMAP,
                                            GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP);
    tex->gcm.width = (uint16_t)w0;
    tex->gcm.height = (uint16_t)h0;
    tex->gcm.depth = 1;
    tex->gcm.location = GCM_LOCATION_RSX;
    tex->gcm.pitch = swizzled ? 0 : w0 * 4;
    tex->gcm.offset = nv_address(mem) - g.local;
    return nv_address(tex);
}

void nv_gpu_texture_free(unsigned tex)
{
    NvTexture *t = (NvTexture *)(uintptr_t)tex;
    if (t) {
        nv_heap_free(nv_address(t->mem));
        SDL_free(t);
    }
}

/* The RSX has no palettes: the texels again. */
unsigned nv_gpu_texture_recoloured(unsigned tex, const NwTex *t, const NwTex *clut)
{
    return tex ? nv_gpu_texture(t, clut) : 0;
}

void nv_gpu_idle(void)
{
    nv_finish();
}

static void nv_picture_texture(NvTexture *t, uint32_t offset, uint32_t pitch)
{
    SDL_zerop(t);
    t->levels = 1;
    t->gcm.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
    t->gcm.width = NV_WIDTH;
    t->gcm.height = NV_HEIGHT;
    t->gcm.pitch = pitch;
    t->gcm.mipmap = 1;
    t->gcm.dimension = GCM_TEXTURE_DIMS_2D;
    t->gcm.depth = 1;
    t->gcm.location = GCM_LOCATION_RSX;
    t->gcm.offset = offset;
    t->gcm.remap = GCM_TEXTURE_REMAP_MODE(GCM_TEXTURE_REMAP_ORDER_XYXY, GCM_TEXTURE_REMAP_COLOR_A, GCM_TEXTURE_REMAP_COLOR_R,
                                                 GCM_TEXTURE_REMAP_COLOR_G, GCM_TEXTURE_REMAP_COLOR_B, GCM_TEXTURE_REMAP_TYPE_REMAP,
                                                 GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP,
                                                 GCM_TEXTURE_REMAP_TYPE_REMAP);
}

unsigned nv_gpu_keep(bool keep)
{
    g.kept = -1;
    if (!keep || !g.drawn) {
        return 0;
    }
    nv_picture_texture(&g.picture, g.offset[g.front], g.pitch);
    g.kept = g.front;
    if (g.back == g.kept) {
        g.back = (g.back + 1) % NV_BUFFERS;
    }
    return nv_address(&g.picture);
}

static void nv_forget(void);

unsigned nv_gpu_frame_copy(void)
{
    if (!g.copy.mem) {
        void *mem = nv_local((size_t)g.pitch * NV_HEIGHT);
        if (!mem) {
            return 0;
        }
        nv_picture_texture(&g.copy, nv_address(mem) - g.local, g.pitch);
        g.copy.mem = mem;
    }
    rsxSetWaitForIdle(g.ctx);
    rsxSetTransferImage(g.ctx, GCM_TRANSFER_LOCAL_TO_LOCAL, g.copy.gcm.offset, g.pitch, 0, 0, g.offset[g.back], g.pitch, 0, 0, NV_WIDTH,
                        NV_HEIGHT, 4);
    rsxSetWaitForIdle(g.ctx);
    nv_forget();
    return nv_address(&g.copy);
}

static void *nv_frame_alloc(uint32_t size)
{
    const uint32_t at = (g.used + 127) & ~127u;
    if (at + size > NV_FRAME_BYTES - 128) {
        return NULL;
    }
    g.used = at + size;
    return g.frame[g.slot] + at;
}

NvVertex *nv_gpu_verts(uint32_t n)
{
    return n <= NV_MAX_VERTS ? nv_frame_alloc(n * (uint32_t)sizeof(NvVertex)) : NULL;
}

void nv_gpu_verts_used(const NvVertex *v, uint32_t used)
{
    g.used = (uint32_t)((const uint8_t *)(v + used) - g.frame[g.slot]);
}

uint32_t nv_gpu_room(size_t size)
{
    const uint32_t at = (g.used + 127) & ~127u;
    return at >= NV_FRAME_BYTES - 128 ? 0 : SDL_min((NV_FRAME_BYTES - 128 - at) / (uint32_t)size, 64000u);
}

unsigned nv_gpu_frame_indices(const uint32_t *idx, uint32_t n)
{
    uint16_t *mem = nv_frame_alloc(n * 2);
    for (uint32_t i = 0; mem && i < n; i++) {
        mem[i] = (uint16_t)idx[i];
    }
    return nv_address(mem);
}

unsigned nv_gpu_frame_data(const void *data, size_t size)
{
    void *mem = nv_frame_alloc((uint32_t)size);
    return nv_address(mem ? memcpy(mem, data, size) : NULL);
}

void nv_gpu_fog(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, bool coloured)
{
    uint32_t *mem = nv_frame_alloc(NV_FOG_SIZE * 2 * 4);
    if (!mem) {
        return;
    }
    for (int i = 0; i < NV_FOG_SIZE * 2; i++) {
        mem[i] = nv_argb(rgba[i / NV_FOG_SIZE][i % NV_FOG_SIZE], true);
    }
    SDL_zero(g.fog);
    g.fog.format = GCM_TEXTURE_FORMAT_A8R8G8B8 | GCM_TEXTURE_FORMAT_LIN;
    g.fog.mipmap = 1;
    g.fog.dimension = GCM_TEXTURE_DIMS_2D;
    g.fog.remap = GCM_TEXTURE_REMAP_MODE(GCM_TEXTURE_REMAP_ORDER_XYXY, GCM_TEXTURE_REMAP_COLOR_A, GCM_TEXTURE_REMAP_COLOR_R,
                                         GCM_TEXTURE_REMAP_COLOR_G, GCM_TEXTURE_REMAP_COLOR_B, GCM_TEXTURE_REMAP_TYPE_REMAP,
                                         GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP, GCM_TEXTURE_REMAP_TYPE_REMAP);
    g.fog.width = NV_FOG_SIZE;
    g.fog.height = 2;
    g.fog.depth = 1;
    g.fog.pitch = NV_FOG_SIZE * 4;
    g.fog.offset = nv_at(nv_address(mem), &g.fog.location);
    g.fog_scale = 0.5f * 8388607.0f / zmax;
    g.fog_coloured = coloured;
    g.has_fog = true;
    g.dark = false;
    g.now_fog = false;
}

bool nv_gpu_dark(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, const float at[4], const float light[2])
{
    nv_gpu_fog(rgba, zmax, false);
    memcpy(g.spot, at, sizeof(g.spot));
    g.cone[0] = light[0];
    g.cone[1] = light[1];
    g.dark = true;
    return true;
}

uint32_t nv_gpu_waited_us(void)
{
    const uint32_t us = g.waited;
    g.waited = 0;
    return us;
}

static void nv_forget(void)
{
    g.written = false;
    rsxInvalidateVertexCache(g.ctx);
    rsxInvalidateTextureCache(g.ctx, GCM_INVALIDATE_TEXTURE);
}

static void nv_target(uint32_t colour, uint32_t depth, uint32_t pitch, uint16_t width, uint16_t height)
{
    gcmSurface s;
    SDL_zero(s);
    s.type = GCM_SURFACE_TYPE_LINEAR;
    s.antiAlias = GCM_SURFACE_CENTER_1;
    s.colorFormat = GCM_SURFACE_A8R8G8B8;
    s.colorTarget = GCM_SURFACE_TARGET_0;
    for (int i = 0; i < GCM_MAX_MRT_COUNT; i++) {
        s.colorLocation[i] = GCM_LOCATION_RSX;
        s.colorOffset[i] = i ? 0 : colour;
        s.colorPitch[i] = i ? 64 : pitch;
    }
    s.depthFormat = GCM_SURFACE_ZETA_Z24S8;
    s.depthLocation = GCM_LOCATION_RSX;
    s.depthOffset = depth;
    s.depthPitch = pitch;
    s.width = width;
    s.height = height;
    rsxSetSurface(g.ctx, &s);
    const float scale[4] = { width * 0.5f, height * -0.5f, 0.5f, 0.0f };
    const float offset[4] = { width * 0.5f, height * 0.5f, 0.5f, 0.0f };
    rsxSetViewport(g.ctx, 0, 0, width, height, 0.0f, 1.0f, scale, offset);
    rsxSetViewportClip(g.ctx, 0, width, height);
}

bool nv_gpu_half_begin(void)
{
    if (!g.half_pitch) {
        return false;
    }
    /* Every second point of the frame's depth, its 32 bits as they are. */
    gcmTransferScale scale;
    gcmTransferSurface to;
    SDL_zero(scale);
    SDL_zero(to);
    scale.conversion = GCM_TRANSFER_CONVERSION_TRUNCATE;
    scale.format = GCM_TRANSFER_SCALE_FORMAT_A8R8G8B8;
    scale.operation = GCM_TRANSFER_OPERATION_SRCCOPY;
    scale.clipW = scale.outW = NV_WIDTH / 2;
    scale.clipH = scale.outH = NV_HEIGHT / 2;
    scale.ratioX = scale.ratioY = rsxGetFixedSint32(2.0f);
    scale.inW = NV_WIDTH;
    scale.inH = NV_HEIGHT;
    scale.pitch = (uint16_t)g.pitch;
    scale.origin = GCM_TRANSFER_ORIGIN_CORNER;
    scale.interp = GCM_TRANSFER_INTERPOLATOR_NEAREST;
    scale.offset = g.depth;
    to.format = GCM_TRANSFER_SURFACE_FORMAT_A8R8G8B8;
    to.pitch = (uint16_t)g.half_pitch;
    to.offset = g.half_depth;
    rsxSetWaitForIdle(g.ctx);
    rsxSetTransferScaleMode(g.ctx, GCM_TRANSFER_LOCAL_TO_LOCAL, GCM_TRANSFER_SURFACE);
    rsxSetTransferScaleSurface(g.ctx, &scale, &to);
    rsxSetWaitForIdle(g.ctx);

    nv_target(g.half_offset, g.half_depth, g.half_pitch, NV_WIDTH / 2, NV_HEIGHT / 2);
    rsxSetScissor(g.ctx, 0, 0, NV_WIDTH / 2, NV_HEIGHT / 2);
    rsxSetColorMask(g.ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetClearColor(g.ctx, 0xFF000000u);
    rsxClearSurface(g.ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A);
    g.now_mask = g.now_scissor[0] = g.now_blend = -1;
    g.halved = true;
    return true;
}

unsigned nv_gpu_half_end(float v[2])
{
    rsxSetWaitForIdle(g.ctx);
    nv_target(g.offset[g.back], g.depth, g.pitch, NV_WIDTH, NV_HEIGHT);
    nv_forget();
    nv_picture_texture(&g.half, g.half_offset, g.half_pitch);
    g.half.gcm.width = NV_WIDTH / 2;
    g.half.gcm.height = NV_HEIGHT / 2;
    g.now_mask = g.now_scissor[0] = g.now_blend = -1;
    g.halved = false;
    v[0] = 0.0f;
    v[1] = 1.0f;
    return nv_address(&g.half);
}

void nv_gpu_begin(void)
{
    /* The memory of the frame drawn NV_FRAMES ago must be the RSX's no more. */
    g.slot = (g.slot + 1) % NV_FRAMES;
    if (g.fence[g.slot]) {
        const uint64_t start = SDL_GetTicksNS();
        nv_wait_label(NV_LABEL, g.fence[g.slot]);
        g.waited += (uint32_t)((SDL_GetTicksNS() - start) / 1000);
    }
    g.used = 0;
    g.has_fog = false;

    nv_target(g.offset[g.back], g.depth, g.pitch, NV_WIDTH, NV_HEIGHT);
    nv_forget();
    rsxSetScissor(g.ctx, 0, 0, NV_WIDTH, NV_HEIGHT);
    rsxSetZMinMaxControl(g.ctx, GCM_TRUE, GCM_FALSE, GCM_FALSE);
    rsxSetCullFaceEnable(g.ctx, GCM_FALSE);
    rsxSetTwoSidedStencilTestEnable(g.ctx, GCM_FALSE);
    rsxSetUserClipPlaneControl(g.ctx, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE,
                               GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE, GCM_USER_CLIP_PLANE_DISABLE);
    rsxSetShadeModel(g.ctx, GCM_SHADE_MODEL_SMOOTH);
    rsxSetDitherEnable(g.ctx, GCM_FALSE);
    rsxSetFrequencyDividerOperation(g.ctx, 0);
    rsxSetDepthTestEnable(g.ctx, GCM_TRUE);
    rsxSetStencilTestEnable(g.ctx, GCM_TRUE);
    rsxSetStencilMask(g.ctx, 0xFF);
    rsxSetDepthWriteEnable(g.ctx, GCM_TRUE);
    rsxSetColorMask(g.ctx, GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | GCM_COLOR_MASK_A);
    rsxSetClearColor(g.ctx, 0xFF000000u);
    rsxSetClearDepthStencil(g.ctx, 0xFFFFFF00u | 0x7F);
    rsxClearSurface(g.ctx, GCM_CLEAR_R | GCM_CLEAR_G | GCM_CLEAR_B | GCM_CLEAR_A | GCM_CLEAR_S | GCM_CLEAR_Z);

    g.now_vs = g.now_fs = g.now_depth = g.now_stencil = g.now_blend = g.now_mask = g.now_test = g.now_sampler = -1;
    g.now_scissor[0] = -1;
    g.now_tex = g.now_block = 0;
    g.now_verts[0] = g.now_verts[1] = 0;
    g.now_fog = g.now_glass = false;
    static const float zero[4];
    rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_SPOT, 1, zero);
    rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_CONE, 1, zero);
}

void nv_gpu_end(void)
{
    if (g.fences < 5) {
        nw_trace("frame %u: %u KB of its memory", (unsigned)g.fences + 1, (unsigned)(g.used >> 10));
    }
    g.fence[g.slot] = ++g.fences;
    rsxSetWriteBackendLabel(g.ctx, NV_LABEL, g.fences);
    nv_flip();
    g.drawn = true;
}

static uint16_t nv_factor(NwBlendFactor f)
{
    static const uint16_t map[] = { GCM_ZERO, GCM_ONE, GCM_SRC_ALPHA, GCM_ONE_MINUS_SRC_ALPHA, GCM_DST_COLOR, GCM_DST_ALPHA,
                                    GCM_ONE_MINUS_DST_ALPHA };
    return map[f];
}

static void nv_sampler(uint8_t unit, const NvTexture *t, int sampler)
{
    const bool linear = sampler & 4;
    rsxTextureControl(g.ctx, unit, GCM_TRUE, 0, (uint16_t)((t->levels - 1) << 8), GCM_TEXTURE_MAX_ANISO_1);
    rsxTextureFilter(g.ctx, unit, 0, !linear ? GCM_TEXTURE_NEAREST : t->levels > 1 ? GCM_TEXTURE_LINEAR_MIPMAP_NEAREST : GCM_TEXTURE_LINEAR,
                     linear ? GCM_TEXTURE_LINEAR : GCM_TEXTURE_NEAREST, GCM_TEXTURE_CONVOLUTION_QUINCUNX);
    rsxTextureWrapMode(g.ctx, unit, sampler & 1 ? GCM_TEXTURE_CLAMP_TO_EDGE : GCM_TEXTURE_REPEAT,
                       sampler & 2 ? GCM_TEXTURE_CLAMP_TO_EDGE : GCM_TEXTURE_REPEAT, GCM_TEXTURE_CLAMP_TO_EDGE, 0,
                       GCM_TEXTURE_ZFUNC_LESS, 0);
}

static void nv_state(const NvState *s, int vs)
{
    if (g.written) {
        nv_forget();
    }
    int fx = s->blend && !s->twice && s->mode.as_colour ? NV_FX_ALPHA
             : s->fog == NV_FOG_NONE || !g.has_fog      ? NV_FX_NONE
             : g.dark                                   ? NV_FX_DARK
             : s->fog == NV_FOG_MIX                     ? (g.fog_coloured ? NV_FX_MIX_COLOURED : NV_FX_MIX)
                                                        : (g.fog_coloured ? NV_FX_DIM_COLOURED : NV_FX_DIM);
    /* With no colour to write, only an alpha test needs the texture. */
    const NvTexture *t = (const NvTexture *)(uintptr_t)s->tex;
    if (s->depth_only) {
        fx = NV_FX_NONE;
        t = s->test ? t : NULL;
    }
    if (g.now_vs != vs) {
        const bool particles = vs == NV_VS_PARTICLE;
        if (particles || g.now_vs == NV_VS_PARTICLE) {
            rsxSetFrequencyDividerOperation(g.ctx, particles ? 1 << 2 : 0); /* the corner by its number's rest */
        }
        g.now_vs = vs;
        rsxLoadVertexProgram(g.ctx, g.vs[vs], g.vs_code[vs]);
    }
    const int kind = !t ? NV_FS_PLAIN : s->glass ? NV_FS_GLASS : NV_FS_TEXTURE;
    fx = kind == NV_FS_GLASS && fx != NV_FX_NONE ? NV_FX_MIX : fx;
    const int fs = kind * NV_FX_COUNT + fx;
    if (g.now_fs != fs) {
        g.now_fs = fs;
        rsxLoadFragmentProgramLocation(g.ctx, g.fs[kind][fx], g.fs_at[kind][fx], GCM_LOCATION_RSX);
    }
    if (t) {
        const int sampler = s->clamp_u | s->clamp_v << 1 | s->linear << 2;
        const bool other = g.now_tex != s->tex;
        if (other) {
            g.now_tex = s->tex;
            rsxLoadTexture(g.ctx, 0, &t->gcm);
        }
        if (other || g.now_sampler != sampler) {
            g.now_sampler = sampler;
            nv_sampler(0, t, sampler);
        }
    }
    if (fx != NV_FX_NONE && fx != NV_FX_ALPHA && (!g.now_fog || (fx == NV_FX_DARK && g.now_glass))) {
        g.now_glass = false;
        const NvTexture fog = { .gcm = g.fog, .levels = 1 };
        g.now_fog = true;
        rsxLoadTexture(g.ctx, 1, &g.fog);
        nv_sampler(1, &fog, 7);
        const float cone[4] = { g.cone[0], g.cone[1], NV_WIDTH * 0.5f, NV_HEIGHT * 0.5f };
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_SPOT, 1, g.spot);
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_CONE, 1, cone);
    }
    if (kind == NV_FS_GLASS && !g.now_glass) { /* vSpot is the place on the screen, from 0 to 1 */
        static const float spot[4] = { 0.0f, 0.0f, 1.0f / NV_WIDTH, 1.0f / NV_HEIGHT };
        static const float cone[4] = { 0.0f, 0.0f, NV_WIDTH * 0.5f, NV_HEIGHT * 0.5f };
        g.now_glass = true;
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_SPOT, 1, spot);
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_CONE, 1, cone);
    }
    const int depth = s->zalways | s->zwrite << 1;
    if (g.now_depth != depth) {
        g.now_depth = depth;
        rsxSetDepthFunc(g.ctx, s->zalways ? GCM_ALWAYS : GCM_LEQUAL);
        rsxSetDepthWriteEnable(g.ctx, s->zwrite);
    }
    const int stencil = (int)s->stencil | (s->stencil == NV_STENCIL_AT ? s->at << 8 : 0);
    if (g.now_stencil != stencil) {
        g.now_stencil = stencil;
        const bool in = s->stencil == NV_STENCIL_IN, at = s->stencil == NV_STENCIL_AT, clear = s->stencil == NV_STENCIL_CLEAR;
        const bool once = s->stencil == NV_STENCIL_ONCE || s->stencil == NV_STENCIL_AGAIN;
        rsxSetStencilTestEnable(g.ctx, s->stencil != NV_STENCIL_NONE);
        rsxSetStencilFunc(g.ctx, in ? GCM_LEQUAL : at || once ? GCM_EQUAL : GCM_ALWAYS,
                          at ? 0x7Fu + s->at : clear || s->stencil == NV_STENCIL_ONCE ? 0x7Fu : 0x80u, 0xFF);
        rsxSetStencilOp(g.ctx, GCM_KEEP, GCM_KEEP,
                        s->stencil == NV_STENCIL_MORE || once ? GCM_INCR_WRAP
                        : s->stencil == NV_STENCIL_LESS       ? GCM_DECR_WRAP
                        : clear                               ? GCM_REPLACE
                                                              : GCM_KEEP);
    }
    const int blend = !s->blend && !s->twice ? 0 : s->twice ? 1 : 2 + (int)s->mode.op + (int)s->mode.src * 4 + (int)s->mode.dst * 32;
    if (g.now_blend != blend) {
        static const uint16_t ops[] = { GCM_FUNC_ADD, GCM_FUNC_SUBTRACT, GCM_FUNC_REVERSE_SUBTRACT };
        g.now_blend = blend;
        rsxSetBlendEnable(g.ctx, blend != 0);
        if (blend == 1) {
            rsxSetBlendEquation(g.ctx, GCM_FUNC_ADD, GCM_FUNC_ADD);
            rsxSetBlendFunc(g.ctx, GCM_DST_COLOR, GCM_SRC_COLOR, GCM_ZERO, GCM_ONE);
        } else if (blend) {
            rsxSetBlendEquation(g.ctx, ops[s->mode.op], GCM_FUNC_ADD);
            rsxSetBlendFunc(g.ctx, nv_factor(s->mode.src), nv_factor(s->mode.dst), g.halved ? GCM_ZERO : GCM_ONE,
                            g.halved ? nv_factor(s->mode.dst) : GCM_ZERO);
        }
    }
    const int mask = s->depth_only ? 0
                                   : GCM_COLOR_MASK_R | GCM_COLOR_MASK_G | GCM_COLOR_MASK_B | (s->alpha_write ? GCM_COLOR_MASK_A : 0);
    if (g.now_mask != mask) {
        g.now_mask = mask;
        rsxSetColorMask(g.ctx, (uint32_t)mask);
    }
    /* The test is on the alpha as it would be written, 8 bits of it. */
    const int ref = SDL_clamp((int)(s->ref * 255.0f + 0.5f), 0, 256), test = s->test == NV_TEST_NONE ? 0 : (int)s->test | ref << 2;
    if (g.now_test != test) {
        g.now_test = test;
        rsxSetAlphaTestEnable(g.ctx, test != 0);
        if (test) {
            rsxSetAlphaFunc(g.ctx, s->test == NV_TEST_PASS ? (ref > 255 ? GCM_NEVER : GCM_GEQUAL) : (ref > 255 ? GCM_ALWAYS : GCM_LESS),
                            (uint32_t)SDL_min(ref, 255));
        }
    }
    if (memcmp(g.now_scissor, s->scissor, sizeof(g.now_scissor)) != 0) {
        memcpy(g.now_scissor, s->scissor, sizeof(g.now_scissor));
        int at[4] = { s->scissor[0], s->scissor[1], s->scissor[2] + 1, s->scissor[3] + 1 };
        for (int i = 0; g.halved && i < 4; i++) {
            at[i] = (at[i] + i / 2) / 2;
        }
        rsxSetScissor(g.ctx, (uint16_t)at[0], (uint16_t)at[1], (uint16_t)SDL_max(at[2] - at[0], 0), (uint16_t)SDL_max(at[3] - at[1], 0));
    }
}

static void nv_constants(const NvState *s, const float *lv, const float *uvoff, const float *light, uint32_t nlight)
{
    const float misc[8] = { uvoff ? uvoff[0] : 0.0f, uvoff ? uvoff[1] : 0.0f, s->fog_far ? 0.0f : g.fog_scale, 0.0f,
                            s->scale[0], s->scale[1], s->scale[2], s->scale[3] };
    if (lv) {
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_LV, 4, lv);
    }
    rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_MISC, 2, misc);
    if (light) {
        rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_LIGHT, nlight, light);
    }
}

/* The joints, the particles' table or the wave. */
static void nv_block(unsigned address, uint32_t vectors)
{
    if (g.now_block != address) {
        const float *from = (const float *)(uintptr_t)address;
        g.now_block = address;
        for (uint32_t i = 0; i < vectors; i += 32) {
            rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_BLOCK + i, SDL_min(vectors - i, 32), from + i * 4);
        }
    }
}

static void nv_streams(int vs, uint32_t first, uint32_t second)
{
    static const NvAttribute attributes[NV_VS_COUNT][NV_ATTRIBUTES] = {
        [NV_VS_MESH] = { { 0, offsetof(NwVifVertex, pos), 3, GCM_VERTEX_DATA_TYPE_F32 },
                         { 0, offsetof(NwVifVertex, tex), 2, NV_TYPE_S16 },
                         { 0, offsetof(NwVifVertex, col), 4, GCM_VERTEX_DATA_TYPE_U8 } },
        [NV_VS_CLIP] = { { 0, offsetof(NvVertex, pos), 4, GCM_VERTEX_DATA_TYPE_F32 },
                         { 0, offsetof(NvVertex, uv), 2, GCM_VERTEX_DATA_TYPE_F32 },
                         { 0, offsetof(NvVertex, col), 4, GCM_VERTEX_DATA_TYPE_U8 } },
        [NV_VS_LIT] = { { 0, offsetof(NwVifVertex, pos), 4, GCM_VERTEX_DATA_TYPE_F32 },
                        { 0, offsetof(NwVifVertex, tex), 4, NV_TYPE_S16 },
                        { 0, offsetof(NwVifVertex, col), 4, GCM_VERTEX_DATA_TYPE_U8 } },
        [NV_VS_SKIN] = { { 0, 0, 3, GCM_VERTEX_DATA_TYPE_F32 },
                         { 1, offsetof(NvSkinVertex, nrm), 3, GCM_VERTEX_DATA_TYPE_F32 },
                         { 1, offsetof(NvSkinVertex, uv), 2, GCM_VERTEX_DATA_TYPE_F32 },
                         { 1, offsetof(NvSkinVertex, weight), 4, NV_TYPE_S16 }, /* 32768 comes out below zero */
                         { 1, offsetof(NvSkinVertex, joint), 4, NV_TYPE_U8_INT } },
        [NV_VS_PARTICLE] = { { 0, offsetof(NwPtl, pos), 4, GCM_VERTEX_DATA_TYPE_F32 },
                             { 0, offsetof(NwPtl, mom), 4, GCM_VERTEX_DATA_TYPE_F32 },
                             { 1, 0, 2, GCM_VERTEX_DATA_TYPE_F32 } },
        [NV_VS_WATER] = { { 0, offsetof(NwVifVertex, pos), 4, GCM_VERTEX_DATA_TYPE_F32 },
                          { 0, offsetof(NwVifVertex, tex), 4, NV_TYPE_S16 } },
        [NV_VS_SHINE] = { { 0, offsetof(NwVifVertex, pos), 4, GCM_VERTEX_DATA_TYPE_F32 },
                          { 0, offsetof(NwVifVertex, tex), 4, NV_TYPE_S16 } },
        [NV_VS_SHINE_SKIN] = { { 0, 0, 3, GCM_VERTEX_DATA_TYPE_F32 },
                               { 1, offsetof(NvSkinVertex, nrm), 3, GCM_VERTEX_DATA_TYPE_F32 },
                               { 0 },
                               { 1, offsetof(NvSkinVertex, weight), 4, NV_TYPE_S16 },
                               { 1, offsetof(NvSkinVertex, joint), 4, NV_TYPE_U8_INT } },
    };
    static const uint8_t strides[NV_VS_COUNT][2] = { { sizeof(NwVifVertex) }, { sizeof(NvVertex) }, { sizeof(NwVifVertex) },
                                                     { 12, sizeof(NvSkinVertex) }, { sizeof(NwPtl), 8 }, { sizeof(NwVifVertex) },
                                                     { sizeof(NwVifVertex) }, { 12, sizeof(NvSkinVertex) } };
    static int bound = -1;
    if (bound == vs && g.now_verts[0] == first && g.now_verts[1] == second) {
        return;
    }
    bound = vs;
    g.now_verts[0] = first;
    g.now_verts[1] = second;
    for (uint8_t i = 0; i < NV_ATTRIBUTES; i++) {
        const NvAttribute *a = &attributes[vs][i];
        uint8_t location = GCM_LOCATION_RSX;
        const uint32_t at = a->components ? nv_at((a->stream ? second : first) + a->offset, &location) : 0;
        rsxBindVertexArrayAttrib(g.ctx, i, vs == NV_VS_PARTICLE ? 4 : 0, at, a->components ? strides[vs][a->stream] : 0,
                                 a->components, a->components ? a->type : GCM_VERTEX_DATA_TYPE_F32, location);
    }
}

static void nv_draw_indices(unsigned idx, uint32_t n)
{
    uint8_t location;
    const uint32_t at = nv_at(idx, &location);
    rsxDrawIndexArray(g.ctx, GCM_TYPE_TRIANGLES, at, n, GCM_INDEX_TYPE_16B, location);
}

void nv_gpu_draw_mesh(const NvState *s, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx, uint32_t nidx)
{
    if (!verts || !idx || !nidx) {
        return;
    }
    nv_state(s, NV_VS_MESH);
    nv_constants(s, lv, uvoff, NULL, 0);
    nv_streams(NV_VS_MESH, verts, 0);
    nv_draw_indices(idx, nidx);
}

bool nv_gpu_lights(void)
{
    return true;
}

void nv_gpu_draw_lit(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx,
                     uint32_t nidx)
{
    if (!verts || !idx || !nidx) {
        return;
    }
    nv_state(s, NV_VS_LIT);
    nv_constants(s, lv, uvoff, l->dir[0], sizeof(*l) / 16);
    nv_streams(NV_VS_LIT, verts, 0);
    nv_draw_indices(idx, nidx);
}

void nv_gpu_draw_skin(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned pos, unsigned verts,
                      unsigned joints, unsigned idx, uint32_t nidx)
{
    if (!pos || !verts || !joints || !idx || !nidx) {
        return;
    }
    nv_state(s, NV_VS_SKIN);
    nv_constants(s, lv, uvoff, l->dir[0], sizeof(*l) / 16);
    nv_block(joints, NV_JOINTS * 3);
    nv_streams(NV_VS_SKIN, pos, verts);
    nv_draw_indices(idx, nidx);
}

bool nv_gpu_shines(void)
{
    return true;
}

void nv_gpu_draw_shine(const NvState *s, const NvShine *l, const float lv[16], const float uvoff[2], unsigned pos, unsigned verts,
                       unsigned joints, unsigned idx, uint32_t nidx)
{
    const int vs = joints ? NV_VS_SHINE_SKIN : NV_VS_SHINE;
    if (!verts || (joints && !pos) || !idx || !nidx) {
        return;
    }
    nv_state(s, vs);
    nv_constants(s, lv, uvoff, l->u, sizeof(*l) / 16);
    if (joints) {
        nv_block(joints, NV_JOINTS * 3);
    }
    nv_streams(vs, joints ? pos : verts, joints ? verts : 0);
    nv_draw_indices(idx, nidx);
}

bool nv_gpu_water(void)
{
    return true;
}

void nv_gpu_draw_water(const NvState *s, const NvWater *l, const float lv[16], unsigned wave, unsigned verts, unsigned idx,
                       uint32_t nidx)
{
    if (!wave || !verts || !idx || !nidx) {
        return;
    }
    nv_state(s, NV_VS_WATER);
    nv_constants(s, lv, NULL, l->by, sizeof(*l) / 16);
    nv_block(wave, 32);
    nv_streams(NV_VS_WATER, verts, 0);
    nv_draw_indices(idx, nidx);
}

bool nv_gpu_particles(void)
{
    return true;
}

void nv_gpu_draw_particles(const NvState *s, const float lv[16], const NvParticles *l)
{
    if (!l->table || !l->data || !l->count) {
        return;
    }
    const float list[12] = { l->gravity, l->time,    0.0f,        0.0f,        l->uv[0][0], l->uv[0][1],
                             l->uv[1][0], l->uv[1][1], l->uv[2][0], l->uv[2][1], l->uv[3][0], l->uv[3][1] };
    nv_state(s, NV_VS_PARTICLE);
    nv_constants(s, lv, NULL, NULL, 0);
    rsxLoadVertexProgramParameterBlock(g.ctx, NV_C_LIST, 3, list);
    nv_block(l->table, NV_PARTICLE_STEPS * 3);
    nv_streams(NV_VS_PARTICLE, l->data, nv_address(g.corners));
    rsxDrawVertexArray(g.ctx, GCM_TYPE_QUADS, 0, l->count * 4);
}

void nv_gpu_draw(const NvState *s, const NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx)
{
    (void)n;
    if (!v || !nidx) {
        return;
    }
    nv_state(s, NV_VS_CLIP);
    nv_constants(s, NULL, NULL, NULL, 0);
    nv_streams(NV_VS_CLIP, nv_address(v), 0);
    if (idx == NV_ORDER) {
        rsxDrawVertexArray(g.ctx, GCM_TYPE_TRIANGLES, 0, nidx);
    } else {
        nv_draw_indices(idx == NV_QUADS ? nv_address(g.quads) : idx, nidx);
    }
}
