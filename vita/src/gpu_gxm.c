/* gpu.h on sceGxm. */
#include "gpu_gxm.h"

#include <string.h>

#include <arm_neon.h>

#include <SDL3/SDL.h>
#include <psp2/display.h>
#include <psp2/gxm.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>

#include "gfx/packet.h"
#include "gfx/vif.h"
#include "gpu.h"
#include "platform/log.h"

#define NV_BUFFERS 3
#define NV_FRAMES 3
#define NV_FRAME_BYTES (4u * 1024 * 1024)
#define NV_VDM_RING (1024u * 1024)
#define NV_VERTEX_RING (4u * 1024 * 1024)
#define NV_FRAGMENT_RING (4u * 1024 * 1024)
#define NV_USSE_RING (128u * 1024)
#define NV_POOL_BYTES (88u * 1024 * 1024)
#define NV_MAX_VERTS 64000u /* sceGxm's for 16-bit indices */
#define NV_PATCHER_BUFFER (256u * 1024)
#define NV_PATCHER_VERTEX (64u * 1024)
#define NV_PATCHER_FRAGMENT (512u * 1024)

typedef struct NvTexture {
    SceGxmTexture gxm;
    uint8_t sampler; /* clamp_u | clamp_v << 1 | linear << 2 */
    uint8_t *palette; /* of a recoloured one, whose texels are another's */
} NvTexture;

typedef struct NvProgram {
    uint32_t key;
    SceGxmFragmentProgram *program;
    const SceGxmProgramParameter *ref, *spot, *light;
    int8_t tex, fog; /* the units, -1 none */
} NvProgram;

typedef struct NvFlip {
    void *address;
} NvFlip;

static struct {
    SceGxmContext *context;
    SceGxmRenderTarget *target;
    SceGxmShaderPatcher *patcher;
    void *buffer[NV_BUFFERS];
    SceGxmColorSurface surface[NV_BUFFERS];
    SceGxmSyncObject *sync[NV_BUFFERS];
    SceGxmDepthStencilSurface depth;
    int back, front;
    void *pool;
    uint8_t *frame[NV_FRAMES];
    uint8_t *work; /* the frame's memory is made here, in cached memory, and copied: the GPU's is far too slow for that */
    uint32_t pushed, used, slot, fence[NV_FRAMES], fences, waited;
    uint16_t *quads, *order;
    int kept; /* nv_gpu_keep's buffer, -1 none: the frames take turns in the others */
    NvTexture picture;
    bool drawn;
    const NvShaders *shaders;
    SceGxmShaderPatcherId fs_id[NV_FS_COUNT];
    SceGxmVertexProgram *vs[NV_VS_COUNT];
    const SceGxmProgramParameter *lv[NV_VS_COUNT], *light[NV_VS_COUNT], *misc[NV_VS_COUNT], *scale[NV_VS_COUNT], *joint, *table, *list, *uv, *wave;
    bool particles, water;
    float *corners;
    bool lights;
    NvProgram programs[256];
    uint32_t nprograms;
    uint16_t find[512]; /* programs by their key's hash, 1 more; 0 none */
    SceGxmTexture fog;
    float fog_scale;
    bool fog_coloured, dark;
    float spot[4], cone[4];
    /* what the context has */
    int now_vs;
    const NvProgram *now_fs;
    unsigned now_tex;
    int now_sampler, now_depth, now_stencil, now_scissor[4];
    bool now_fog, now_depth_only, scene, full;
} g;

#define NV_TRY(call) \
    do { \
        int err_ = (call); \
        if (err_ < 0) { \
            nw_log_error(NW_LOG_GFX, "%s: 0x%08x", #call, (unsigned)err_); \
            return false; \
        } \
    } while (0)

static void *nv_block(const char *name, SceKernelMemBlockType type, uint32_t size, SceGxmMemoryAttribFlags attrib)
{
    uint32_t align = type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW ? 256 * 1024 : 4096;
    void *base = NULL;
    size = (size + align - 1) & ~(align - 1);
    SceUID id = sceKernelAllocMemBlock(name, type, size, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0) {
        nw_log_error(NW_LOG_GFX, "%s: no %u KB: 0x%08x", name, (unsigned)(size >> 10), (unsigned)id);
        return NULL;
    }
    int err = attrib ? sceGxmMapMemory(base, size, attrib) : 0;
    if (err < 0) {
        nw_log_error(NW_LOG_GFX, "%s: not mapped: 0x%08x", name, (unsigned)err);
        return NULL;
    }
    return base;
}

static void *nv_main_block(const char *name, uint32_t size)
{
    return nv_block(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size,
                    SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
}

static void *nv_usse_block(const char *name, uint32_t size, bool fragment, unsigned int *offset)
{
    void *base = nv_block(name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, size, 0);
    size = (size + 4095) & ~4095u;
    if (base && (fragment ? sceGxmMapFragmentUsseMemory(base, size, offset)
                          : sceGxmMapVertexUsseMemory(base, size, offset)) < 0) {
        nw_log_error(NW_LOG_GFX, "%s: not mapped", name);
        return NULL;
    }
    return base;
}

static void nv_flip(const void *data)
{
    const NvFlip *flip = data;
    SceDisplayFrameBuf fb = { sizeof(fb), flip->address, NV_WIDTH, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,
                              NV_WIDTH, NV_HEIGHT };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
}

static void *nv_host_alloc(void *user, SceSize size)
{
    (void)user;
    return SDL_malloc(size);
}

static void nv_host_free(void *user, void *mem)
{
    (void)user;
    SDL_free(mem);
}

static const SceGxmProgramParameter *nv_parameter(const SceGxmProgram *p, const char *name)
{
    return sceGxmProgramFindParameterByName(p, name);
}

typedef struct NvAttribute {
    const char *name;
    uint8_t stream, offset, format, components;
} NvAttribute;

static bool nv_vertex_program(int which)
{
    static const NvAttribute attributes[NV_VS_COUNT][5] = {
        [NV_VS_MESH] = { { NV_NAME_POS, 0, offsetof(NwVifVertex, pos), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3 },
                         { NV_NAME_TEX, 0, offsetof(NwVifVertex, tex), SCE_GXM_ATTRIBUTE_FORMAT_S16, 2 },
                         { NV_NAME_COL, 0, offsetof(NwVifVertex, col), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 } },
        [NV_VS_CLIP] = { { NV_NAME_POS, 0, offsetof(NvVertex, pos), SCE_GXM_ATTRIBUTE_FORMAT_F32, NV_CLIP_COMPONENTS },
                         { NV_NAME_TEX, 0, offsetof(NvVertex, uv), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2 },
                         { NV_NAME_COL, 0, offsetof(NvVertex, col), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 } },
        [NV_VS_LIT] = { { "aPos", 0, offsetof(NwVifVertex, pos), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 },
                        { "aTex", 0, offsetof(NwVifVertex, tex), SCE_GXM_ATTRIBUTE_FORMAT_S16, 4 },
                        { "aCol", 0, offsetof(NwVifVertex, col), SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4 } },
        [NV_VS_SKIN] = { { "aPos", 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3 },
                         { "aNrm", 1, offsetof(NvSkinVertex, nrm), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3 },
                         { "aTex", 1, offsetof(NvSkinVertex, uv), SCE_GXM_ATTRIBUTE_FORMAT_F32, 2 },
                         { "aWeight", 1, offsetof(NvSkinVertex, weight), SCE_GXM_ATTRIBUTE_FORMAT_U16, 4 },
                         { "aJoint", 1, offsetof(NvSkinVertex, joint), SCE_GXM_ATTRIBUTE_FORMAT_U8, 4 } },
        [NV_VS_PARTICLE] = { { "aPos", 0, offsetof(NwPtl, pos), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 },
                             { "aMom", 0, offsetof(NwPtl, mom), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 },
                             { "aCorner", 1, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 } },
        [NV_VS_WATER] = { { "aPos", 0, offsetof(NwVifVertex, pos), SCE_GXM_ATTRIBUTE_FORMAT_F32, 4 },
                          { "aTex", 0, offsetof(NwVifVertex, tex), SCE_GXM_ATTRIBUTE_FORMAT_S16, 4 } },
    };
    static const uint16_t strides[NV_VS_COUNT] = { sizeof(NwVifVertex), sizeof(NvVertex), sizeof(NwVifVertex),
                                                   3 * sizeof(float), sizeof(NwPtl), sizeof(NwVifVertex) };
    const SceGxmProgram *p = g.shaders->vs[which];
    if (!p) {
        return false;
    }
    SceGxmVertexAttribute a[5];
    unsigned n = 0;
    for (; n < 5 && attributes[which][n].name; n++) {
        const NvAttribute *from = &attributes[which][n];
        const SceGxmProgramParameter *param = nv_parameter(p, from->name);
        if (!param) {
            nw_log_error(NW_LOG_GFX, "vertex program %d has no %s", which, from->name);
            return false;
        }
        a[n] = (SceGxmVertexAttribute){ from->stream, from->offset, from->format, from->components,
                                        (uint16_t)sceGxmProgramParameterGetResourceIndex(param) };
    }
    const bool particles = which == NV_VS_PARTICLE;
    const SceGxmVertexStream streams[2] = {
        { strides[which], particles ? SCE_GXM_INDEX_SOURCE_INSTANCE_16BIT : SCE_GXM_INDEX_SOURCE_INDEX_16BIT },
        { particles ? 4 * sizeof(float) : sizeof(NvSkinVertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT } };
    SceGxmShaderPatcherId id;
    NV_TRY(sceGxmShaderPatcherRegisterProgram(g.patcher, p, &id));
    NV_TRY(sceGxmShaderPatcherCreateVertexProgram(g.patcher, id, a, n, streams,
                                                   which == NV_VS_SKIN || particles ? 2 : 1, &g.vs[which]));
    g.misc[which] = nv_parameter(p, "uMisc");
    g.scale[which] = nv_parameter(p, "uScale");
    g.lv[which] = nv_parameter(p, NV_NAME_LV);
    g.light[which] = nv_parameter(p, "uLight");
    g.joint = which == NV_VS_SKIN ? nv_parameter(p, "uJoint") : g.joint;
    if (which == NV_VS_WATER) {
        g.wave = nv_parameter(p, "uWave");
        return g.wave && g.light[which] && sceGxmProgramParameterGetContainerIndex(g.wave) < SCE_GXM_MAX_UNIFORM_BUFFERS;
    }
    if (particles) {
        g.table = nv_parameter(p, "uTable");
        g.list = nv_parameter(p, "uList");
        g.uv = nv_parameter(p, "uUv");
        return g.table && g.list && g.uv && sceGxmProgramParameterGetContainerIndex(g.table) < SCE_GXM_MAX_UNIFORM_BUFFERS;
    }
    return true;
}

bool nv_gxm_init(const NvShaders *shaders)
{
    g.shaders = shaders;
    SceGxmInitializeParams init = { 0 };
    init.displayQueueMaxPendingCount = NV_BUFFERS - 1;
    init.displayQueueCallback = nv_flip;
    init.displayQueueCallbackDataSize = sizeof(NvFlip);
    init.parameterBufferSize = SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;
    NV_TRY(sceGxmInitialize(&init));

    SceGxmContextParams cp = { 0 };
    unsigned int usse = 0;
    cp.hostMem = SDL_malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    /* Each holds what NV_FRAMES frames of a thousand draws put there: with one full, a draw waits for the GPU. */
    cp.vdmRingBufferMem = nv_main_block("nv_vdm", NV_VDM_RING);
    cp.vdmRingBufferMemSize = NV_VDM_RING;
    cp.vertexRingBufferMem = nv_main_block("nv_vertex", NV_VERTEX_RING);
    cp.vertexRingBufferMemSize = NV_VERTEX_RING;
    cp.fragmentRingBufferMem = nv_main_block("nv_fragment", NV_FRAGMENT_RING);
    cp.fragmentRingBufferMemSize = NV_FRAGMENT_RING;
    cp.fragmentUsseRingBufferMem = nv_usse_block("nv_usse", NV_USSE_RING, true, &usse);
    cp.fragmentUsseRingBufferMemSize = NV_USSE_RING;
    cp.fragmentUsseRingBufferOffset = usse;
    if (!cp.hostMem || !cp.vdmRingBufferMem || !cp.vertexRingBufferMem || !cp.fragmentRingBufferMem ||
        !cp.fragmentUsseRingBufferMem) {
        return false;
    }
    NV_TRY(sceGxmCreateContext(&cp, &g.context));

    SceGxmRenderTargetParams rt = { 0 };
    rt.scenesPerFrame = 1;
    rt.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rt.driverMemBlock = -1;
    rt.width = NV_WIDTH;
    rt.height = NV_HEIGHT;
    NV_TRY(sceGxmCreateRenderTarget(&rt, &g.target));

    for (int i = 0; i < NV_BUFFERS; i++) {
        g.buffer[i] = nv_block("nv_display", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, NV_WIDTH * NV_HEIGHT * 4,
                               SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
        if (!g.buffer[i]) {
            return false;
        }
        memset(g.buffer[i], 0, NV_WIDTH * NV_HEIGHT * 4);
        NV_TRY(sceGxmColorSurfaceInit(&g.surface[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                      SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, NV_WIDTH,
                                      NV_HEIGHT, NV_WIDTH, g.buffer[i]));
        NV_TRY(sceGxmSyncObjectCreate(&g.sync[i]));
    }
    const uint32_t dw = (NV_WIDTH + SCE_GXM_TILE_SIZEX - 1) & ~(SCE_GXM_TILE_SIZEX - 1u),
                   dh = (NV_HEIGHT + SCE_GXM_TILE_SIZEY - 1) & ~(SCE_GXM_TILE_SIZEY - 1u);
    void *depth = nv_main_block("nv_depth", dw * dh * 4);
    if (!depth) {
        return false;
    }
    NV_TRY(sceGxmDepthStencilSurfaceInit(&g.depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24, SCE_GXM_DEPTH_STENCIL_SURFACE_TILED,
                                         dw, depth, NULL));
    sceGxmDepthStencilSurfaceSetBackgroundDepth(&g.depth, 1.0f);
    sceGxmDepthStencilSurfaceSetBackgroundStencil(&g.depth, 0x7F);

    SceGxmShaderPatcherParams pp = { 0 };
    unsigned int vo = 0, fo = 0;
    pp.hostAllocCallback = nv_host_alloc;
    pp.hostFreeCallback = nv_host_free;
    pp.bufferMem = nv_main_block("nv_patcher", NV_PATCHER_BUFFER);
    pp.bufferMemSize = NV_PATCHER_BUFFER;
    pp.vertexUsseMem = nv_usse_block("nv_patcher_v", NV_PATCHER_VERTEX, false, &vo);
    pp.vertexUsseMemSize = NV_PATCHER_VERTEX;
    pp.vertexUsseOffset = vo;
    pp.fragmentUsseMem = nv_usse_block("nv_patcher_f", NV_PATCHER_FRAGMENT, true, &fo);
    pp.fragmentUsseMemSize = NV_PATCHER_FRAGMENT;
    pp.fragmentUsseOffset = fo;
    if (!pp.bufferMem || !pp.vertexUsseMem || !pp.fragmentUsseMem) {
        return false;
    }
    NV_TRY(sceGxmShaderPatcherCreate(&pp, &g.patcher));
    for (int i = 0; i < NV_VS_COUNT; i++) {
        bool ok = nv_vertex_program(i);
        if (!ok && i < NV_VS_NEEDED) {
            return false;
        }
        if (i == NV_VS_PARTICLE) {
            g.particles = ok;
        } else if (i == NV_VS_WATER) {
            g.water = ok;
        } else {
            g.lights = i < NV_VS_NEEDED || (g.lights && ok);
        }
    }
    if (g.lights) {
        const unsigned at = sceGxmProgramParameterGetContainerIndex(g.joint);
        nw_log_info(NW_LOG_GFX, "characters and lights: the GPU's (joints in buffer %u)", at);
        g.lights = at < SCE_GXM_MAX_UNIFORM_BUFFERS;
    } else {
        nw_log_info(NW_LOG_GFX, "characters and lights: the CPU's");
    }

    static const float corners[4][4] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { 1.0f, 1.0f } };
    g.corners = nv_main_block("nv_corners", sizeof(corners));
    g.particles = g.particles && g.corners;
    if (g.particles) {
        memcpy(g.corners, corners, sizeof(corners));
    }
    nw_log_info(NW_LOG_GFX, "particles: the %s's, water: the %s's", g.particles ? "GPU" : "CPU", g.water ? "GPU" : "CPU");
    for (int i = 0; i < NV_FRAMES; i++) {
        if (!(g.frame[i] = nv_main_block("nv_frame", NV_FRAME_BYTES))) {
            return false;
        }
    }
    if (!(g.work = SDL_aligned_alloc(64, NV_FRAME_BYTES))) {
        return false;
    }
    g.order = nv_main_block("nv_order", NV_MAX_VERTS * 2);
    g.kept = -1;
    g.quads = nv_main_block("nv_quads", NV_MAX_VERTS / 4 * 6 * 2);
    if (!g.order || !g.quads) {
        return false;
    }
    static const uint8_t quad[6] = { 0, 1, 2, 1, 3, 2 };
    for (uint32_t i = 0; i < NV_MAX_VERTS; i++) {
        g.order[i] = (uint16_t)i;
    }
    for (uint32_t i = 0; i < NV_MAX_VERTS / 4 * 6; i++) {
        g.quads[i] = (uint16_t)(i / 6 * 4 + quad[i % 6]);
    }

    /* Textures and meshes: as much of the video memory as they could need. */
    SceKernelFreeMemorySizeInfo info = { .size = sizeof(info) };
    sceKernelGetFreeMemorySize(&info);
    uint32_t size = SDL_min(NV_POOL_BYTES, (uint32_t)info.size_cdram & ~0x3FFFFu);
    void *pool = nv_block("nv_pool", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, size,
                          SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE);
    g.pool = pool ? sceClibMspaceCreate(pool, size) : NULL;
    nw_log_info(NW_LOG_GFX, "sceGxm: %u MB for textures and meshes; %d KB of main memory left", (unsigned)(size >> 20),
                info.size_user >> 10);
    volatile unsigned int *fences = sceGxmGetNotificationRegion();
    for (int i = 0; i < NV_FRAMES; i++) {
        fences[i] = 0;
    }
    return g.pool != NULL;
}

void nv_gxm_stop(void)
{
    sceGxmFinish(g.context);
    sceGxmDisplayQueueFinish();
}

bool nv_gpu_init(void)
{
    return g.pool != NULL;
}

static void *nv_pool_alloc(size_t align, size_t size)
{
    void *mem = sceClibMspaceMemalign(g.pool, align, size);
    if (!mem && !g.full) {
        g.full = true;
        nw_log_error(NW_LOG_GFX, "video memory is full (%u KB asked for; reported once)", (unsigned)(size >> 10));
    }
    return mem;
}

unsigned nv_gpu_buffer(const void *data, size_t size)
{
    void *mem = nv_pool_alloc(16, size);
    if (mem) {
        memcpy(mem, data, size);
    }
    return (unsigned)(uintptr_t)mem;
}

unsigned nv_gpu_indices(const uint32_t *idx, uint32_t n, uint32_t nverts)
{
    if (nverts > NV_MAX_VERTS) {
        nw_log_warn(NW_LOG_GFX, "a mesh of %u vertices is not drawn", (unsigned)nverts);
        return 0;
    }
    uint16_t *mem = nv_pool_alloc(16, (size_t)n * 2);
    for (uint32_t i = 0; mem && i < n; i++) {
        mem[i] = (uint16_t)idx[i];
    }
    return (unsigned)(uintptr_t)mem;
}

void nv_gpu_buffer_free(unsigned buffer)
{
    if (buffer) {
        sceClibMspaceFree(g.pool, (void *)(uintptr_t)buffer);
    }
}

static uint32_t nv_spread(uint32_t v)
{
    v = (v | v << 8) & 0x00FF00FF;
    v = (v | v << 4) & 0x0F0F0F0F;
    v = (v | v << 2) & 0x33333333;
    return (v | v << 1) & 0x55555555;
}

/* Swizzled: squares of the shorter side one after the other, in each the bits of y and x in turn, y's lowest. A level
 * thinner than 8 texels is widened to 8. */
static void nv_swizzle(uint8_t *out, const NwTexLevel *l, uint32_t w, uint32_t h, uint32_t bytes)
{
    uint32_t side = SDL_min(w, h);
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *row = l->texels + y * l->height / h * l->width * bytes;
        uint32_t yb = nv_spread(y & (side - 1)), ysq = y / side;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t at = (x / side + ysq) * side * side + (nv_spread(x & (side - 1)) << 1 | yb);
            const uint8_t *in = row + x * l->width / w * bytes;
            if (bytes == 1) {
                out[at] = *in;
            } else {
                memcpy(out + at * bytes, in, bytes);
            }
        }
    }
}

/* One whose sides are no powers of two, clamped: in rows, without mipmaps. */
static unsigned nv_gpu_picture(const NwTex *t, uint32_t w, uint32_t h)
{
    NvTexture *tex = SDL_calloc(1, sizeof(*tex));
    void *mem = tex ? nv_pool_alloc(64, w * h * 4) : NULL;
    if (!mem || sceGxmTextureInitLinear(&tex->gxm, memcpy(mem, t->levels[0].texels, w * h * 4),
                                        SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w, h, 1) < 0) {
        if (mem) {
            sceClibMspaceFree(g.pool, mem);
        }
        SDL_free(tex);
        return 0;
    }
    tex->sampler = 0xFF;
    return (unsigned)(uintptr_t)tex;
}

unsigned nv_gpu_texture(const NwTex *t, const NwTex *clut)
{
    const uint32_t bytes = t->ncolours ? 1 : 4, w0 = SDL_max(t->levels[0].width, 8), h0 = SDL_max(t->levels[0].height, 8);
    if (!t->ncolours && (w0 & (w0 - 1) || h0 & (h0 - 1)) && w0 % 8 == 0 && w0 <= 4096 && h0 <= 4096) {
        return nv_gpu_picture(t, w0, h0);
    }
    if (w0 & (w0 - 1) || h0 & (h0 - 1) || w0 > 4096 || h0 > 4096) {
        nw_log_warn(NW_LOG_GFX, "a %ux%u texture is not drawn", (unsigned)w0, (unsigned)h0);
        return 0;
    }
    uint32_t levels = 1, size = w0 * h0;
    while (levels < t->nlevels && w0 >> levels >= 8 && h0 >> levels >= 8 && t->levels[levels].width == w0 >> levels &&
           t->levels[levels].height == h0 >> levels) {
        size += (w0 >> levels) * (h0 >> levels);
        levels++;
    }
    size = size * bytes + 63 & ~63u;
    NvTexture *tex = SDL_calloc(1, sizeof(*tex));
    uint8_t *mem = tex ? nv_pool_alloc(64, size + (t->ncolours ? 1024 : 0)) : NULL;
    /* Swizzled in cached memory: the pool's is slow to write a byte at a time. */
    uint8_t *work = mem ? SDL_malloc(size) : NULL;
    if (!work) {
        if (mem) {
            sceClibMspaceFree(g.pool, mem);
        }
        SDL_free(tex);
        return 0;
    }
    uint8_t *out = work;
    for (uint32_t l = 0; l < levels; l++) {
        uint32_t w = w0 >> l, h = h0 >> l;
        nv_swizzle(out, &t->levels[l], w, h, bytes);
        if (bytes == 4 && !t->tcc) {
            for (uint32_t i = 0; i < w * h; i++) {
                out[i * 4 + 3] = 0x80;
            }
        }
        out += w * h * bytes;
    }
    memcpy(mem, work, size);
    SDL_free(work);
    int err;
    if (t->ncolours) {
        uint8_t palette[256][4];
        memcpy(palette, (clut ? clut : t)->clut, sizeof(palette));
        for (int i = 0; i < 256 && !t->tcc; i++) {
            palette[i][3] = 0x80;
        }
        memcpy(mem + size, palette, sizeof(palette));
        err = sceGxmTextureInitSwizzled(&tex->gxm, mem, SCE_GXM_TEXTURE_FORMAT_P8_ABGR, w0, h0, levels);
        if (err >= 0) {
            err = sceGxmTextureSetPalette(&tex->gxm, mem + size);
        }
    } else {
        err = sceGxmTextureInitSwizzled(&tex->gxm, mem, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, w0, h0, levels);
    }
    if (err < 0) {
        nw_log_error(NW_LOG_GFX, "a %ux%u texture: 0x%08x", (unsigned)w0, (unsigned)h0, (unsigned)err);
        sceClibMspaceFree(g.pool, mem);
        SDL_free(tex);
        return 0;
    }
    tex->sampler = 0xFF;
    return (unsigned)(uintptr_t)tex;
}

void nv_gpu_texture_free(unsigned tex)
{
    NvTexture *t = (NvTexture *)(uintptr_t)tex;
    if (t) {
        sceClibMspaceFree(g.pool, t->palette ? t->palette : sceGxmTextureGetData(&t->gxm));
        SDL_free(t);
    }
}

unsigned nv_gpu_texture_recoloured(unsigned tex, const NwTex *t, const NwTex *clut)
{
    const NvTexture *from = (const NvTexture *)(uintptr_t)tex;
    NvTexture *made = from ? SDL_malloc(sizeof(*made)) : NULL;
    uint8_t *mem = made ? nv_pool_alloc(64, 1024) : NULL;
    if (!mem) {
        SDL_free(made);
        return 0;
    }
    uint8_t palette[256][4];
    memcpy(palette, clut->clut, sizeof(palette));
    for (int i = 0; i < 256 && !t->tcc; i++) {
        palette[i][3] = 0x80;
    }
    memcpy(mem, palette, sizeof(palette));
    *made = *from;
    made->palette = mem;
    if (sceGxmTextureSetPalette(&made->gxm, mem) < 0) {
        sceClibMspaceFree(g.pool, mem);
        SDL_free(made);
        return 0;
    }
    return (unsigned)(uintptr_t)made;
}

void nv_gpu_idle(void)
{
    sceGxmFinish(g.context);
}

/* Reading a frame ends its scene, and a tile GPU stores and loads it all for that. */
unsigned nv_gpu_frame_copy(void)
{
    return 0;
}

bool nv_gpu_shines(void)
{
    return false;
}

void nv_gpu_draw_shine(const NvState *s, const NvShine *l, const float lv[16], const float uvoff[2], unsigned pos,
                       unsigned verts, unsigned joints, unsigned idx, uint32_t nidx)
{
    (void)s, (void)l, (void)lv, (void)uvoff, (void)pos, (void)verts, (void)joints, (void)idx, (void)nidx;
}

bool nv_gpu_half_begin(void)
{
    return false;
}

unsigned nv_gpu_half_end(float v[2])
{
    (void)v;
    return 0;
}

unsigned nv_gpu_keep(bool keep)
{
    g.kept = -1;
    if (!keep || !g.drawn) {
        return 0;
    }
    int err = sceGxmTextureInitLinearStrided(&g.picture.gxm, g.buffer[g.front], SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR,
                                             NV_WIDTH, NV_HEIGHT, NV_WIDTH * 4);
    if (err < 0) {
        nw_log_warn(NW_LOG_GFX, "the picture for the pause screen: 0x%08x", (unsigned)err);
        return 0;
    }
    g.kept = g.front;
    g.picture.sampler = 0xFF;
    return (unsigned)(uintptr_t)&g.picture;
}

static void *nv_frame_alloc(uint32_t size)
{
    uint32_t at = (g.used + 63) & ~63u;
    if (at + size > NV_FRAME_BYTES - 64) {
        return NULL;
    }
    g.used = at + size;
    return g.work + at;
}

/* What was written since the last time, to where the GPU reads it. */
static void nv_frame_push(void)
{
    const uint8_t *from = g.work + g.pushed;
    uint8_t *to = g.frame[g.slot] + g.pushed;
    for (uint32_t n = (g.used - g.pushed + 63) / 64; n; n--, from += 64, to += 64) {
        __builtin_prefetch(from + 256);
        vst1q_u8(to, vld1q_u8(from));
        vst1q_u8(to + 16, vld1q_u8(from + 16));
        vst1q_u8(to + 32, vld1q_u8(from + 32));
        vst1q_u8(to + 48, vld1q_u8(from + 48));
    }
    g.pushed = g.used;
}

static void *nv_frame_gpu(const void *work)
{
    return g.frame[g.slot] + ((const uint8_t *)work - g.work);
}

NvVertex *nv_gpu_verts(uint32_t n)
{
    return n <= NV_MAX_VERTS ? nv_frame_alloc(n * (uint32_t)sizeof(NvVertex)) : NULL;
}

void nv_gpu_verts_used(const NvVertex *v, uint32_t used)
{
    g.used = (uint32_t)((const uint8_t *)(v + used) - g.work);
}

uint32_t nv_gpu_room(size_t size)
{
    const uint32_t at = (g.used + 63) & ~63u;
    return at >= NV_FRAME_BYTES - 64 ? 0 : SDL_min((NV_FRAME_BYTES - 64 - at) / (uint32_t)size, NV_MAX_VERTS);
}

unsigned nv_gpu_frame_indices(const uint32_t *idx, uint32_t n)
{
    uint16_t *mem = nv_frame_alloc(n * 2);
    for (uint32_t i = 0; mem && i < n; i++) {
        mem[i] = (uint16_t)idx[i];
    }
    return mem ? (unsigned)(uintptr_t)nv_frame_gpu(mem) : 0;
}

void nv_gpu_fog(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, bool coloured)
{
    void *mem = nv_frame_alloc(NV_FOG_SIZE * 2 * 4);
    if (!mem) {
        return;
    }
    memcpy(mem, rgba, NV_FOG_SIZE * 2 * 4);
    nv_frame_push();
    sceGxmTextureInitLinear(&g.fog, nv_frame_gpu(mem), SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, NV_FOG_SIZE, 2, 1);
    sceGxmTextureSetMinFilter(&g.fog, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&g.fog, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&g.fog, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&g.fog, SCE_GXM_TEXTURE_ADDR_CLAMP);
    g.fog_scale = 0.5f * 8388607.0f / zmax;
    g.fog_coloured = coloured;
    g.dark = false;
    g.now_fog = false;
}

bool nv_gpu_dark(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, const float at[4], const float light[2])
{
    for (int i = 0; i < 2 * 3; i++) {
        if (!g.shaders->fs[i * NV_FX_COUNT + NV_FX_DARK]) {
            return false;
        }
    }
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

void nv_gpu_begin(void)
{
    /* The memory of the frame drawn NV_FRAMES ago must be the GPU's no more. */
    g.slot = (g.slot + 1) % NV_FRAMES;
    SceGxmNotification fence = { sceGxmGetNotificationRegion() + g.slot, g.fence[g.slot] };
    if (g.fence[g.slot]) {
        const uint64_t start = SDL_GetTicksNS();
        sceGxmNotificationWait(&fence);
        g.waited += (uint32_t)((SDL_GetTicksNS() - start) / 1000);
    }
    g.pushed = g.used = 0;
    int err = sceGxmBeginScene(g.context, 0, g.target, NULL, NULL, g.sync[g.back], &g.surface[g.back], &g.depth);
    g.scene = err >= 0;
    if (err < 0) {
        nw_log_error(NW_LOG_GFX, "sceGxmBeginScene: 0x%08x", (unsigned)err);
        return;
    }
    g.now_vs = -1;
    g.now_fs = NULL;
    g.now_tex = 0;
    g.now_depth = g.now_sampler = -1;
    g.now_scissor[0] = -1;
    g.now_fog = false;
    const float w = NV_WIDTH / 2.0f, h = NV_HEIGHT / 2.0f;
    sceGxmSetViewport(g.context, w, w, h, -h, 0.5f, 0.5f);
    g.now_depth_only = false;
    sceGxmSetFrontFragmentProgramEnable(g.context, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetCullMode(g.context, SCE_GXM_CULL_NONE);
    sceGxmSetFrontStencilRef(g.context, 0x80);
    g.now_stencil = -1;
    /* The game clears what it wants cleared; this is for what it leaves. */
    NvVertex *v = nv_gpu_verts(4);
    for (int k = 0; v && k < 4; k++) {
        v[k] = (NvVertex){ { k & 1 ? 1.0f : -1.0f, k & 2 ? -1.0f : 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f }, { 0, 0, 0, 255 } };
    }
    const NvState black = { .zalways = true, .alpha_write = true, .scissor = { 0, 0, NV_WIDTH - 1, NV_HEIGHT - 1 },
                            .scale = { 1.0f, 1.0f, 1.0f, 1.0f } };
    nv_gpu_draw(&black, v, 4, NV_QUADS, 6);
}

void nv_gpu_end(void)
{
    if (!g.scene) {
        return;
    }
    g.scene = false;
    g.fence[g.slot] = ++g.fences;
    SceGxmNotification fence = { sceGxmGetNotificationRegion() + g.slot, g.fence[g.slot] };
    sceGxmEndScene(g.context, NULL, &fence);
    sceGxmPadHeartbeat(&g.surface[g.back], g.sync[g.back]);
    NvFlip flip = { g.buffer[g.back] };
    sceGxmDisplayQueueAddEntry(g.sync[g.front], g.sync[g.back], &flip);
    g.front = g.back;
    g.drawn = true;
    do {
        g.back = (g.back + 1) % NV_BUFFERS;
    } while (g.back == g.kept || g.back == g.front);
}

static uint8_t nv_factor(NwBlendFactor f)
{
    static const uint8_t map[] = { SCE_GXM_BLEND_FACTOR_ZERO,      SCE_GXM_BLEND_FACTOR_ONE,
                                   SCE_GXM_BLEND_FACTOR_SRC_ALPHA, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                   SCE_GXM_BLEND_FACTOR_DST_COLOR, SCE_GXM_BLEND_FACTOR_DST_ALPHA,
                                   SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA };
    return map[f];
}

static const NvProgram *nv_program(const NvState *s, int vs)
{
    static const uint8_t ops[] = { SCE_GXM_BLEND_FUNC_ADD, SCE_GXM_BLEND_FUNC_SUBTRACT, SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT };
    int fx = s->blend && !s->twice && s->mode.as_colour ? NV_FX_ALPHA
             : s->fog != NV_FOG_NONE && g.dark          ? NV_FX_DARK
             : s->fog == NV_FOG_MIX                     ? (g.fog_coloured ? NV_FX_MIX_COLOURED : NV_FX_MIX)
             : s->fog == NV_FOG_DIM                     ? (g.fog_coloured ? NV_FX_DIM_COLOURED : NV_FX_DIM)
                                                        : NV_FX_NONE;
    int fs = NV_FS(s->tex != 0, s->test, fx);
    uint32_t blend = !s->blend ? 0 : s->twice ? 1 : 2u + s->mode.op + s->mode.src * 4u + s->mode.dst * 32u;
    uint32_t key = 1u | (uint32_t)vs << 1 | (uint32_t)fs << 4 | (uint32_t)s->alpha_write << 11 | blend << 12;
    if (g.now_fs && g.now_fs->key == key) {
        return g.now_fs;
    }
    uint32_t slot = key * 0x9E3779B1u >> 23;
    for (; g.find[slot]; slot = (slot + 1) & 511u) {
        const NvProgram *had = &g.programs[g.find[slot] - 1];
        if (had->key == key) {
            return had->program ? had : NULL;
        }
    }
    if (g.nprograms == SDL_arraysize(g.programs)) {
        return NULL;
    }
    NvProgram *p = &g.programs[g.nprograms++];
    g.find[slot] = (uint16_t)g.nprograms;
    SceGxmBlendInfo info = {
        .colorMask = s->alpha_write ? SCE_GXM_COLOR_MASK_ALL
                                    : SCE_GXM_COLOR_MASK_R | SCE_GXM_COLOR_MASK_G | SCE_GXM_COLOR_MASK_B,
        .colorFunc = SCE_GXM_BLEND_FUNC_NONE, .alphaFunc = SCE_GXM_BLEND_FUNC_NONE,
    };
    if (s->blend) {
        info.colorFunc = s->twice ? SCE_GXM_BLEND_FUNC_ADD : ops[s->mode.op];
        info.colorSrc = s->twice ? SCE_GXM_BLEND_FACTOR_DST_COLOR : nv_factor(s->mode.src);
        info.colorDst = s->twice ? SCE_GXM_BLEND_FACTOR_SRC_COLOR : nv_factor(s->mode.dst);
        info.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
        info.alphaSrc = s->twice ? SCE_GXM_BLEND_FACTOR_ZERO : SCE_GXM_BLEND_FACTOR_ONE;
        info.alphaDst = s->twice ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO;
    }
    const SceGxmProgram *code = g.shaders->fs[fs];
    p->key = key;
    int err = g.fs_id[fs] ? 0 : sceGxmShaderPatcherRegisterProgram(g.patcher, code, &g.fs_id[fs]);
    if (err >= 0) {
        err = sceGxmShaderPatcherCreateFragmentProgram(g.patcher, g.fs_id[fs], SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                       SCE_GXM_MULTISAMPLE_NONE, s->blend || !s->alpha_write ? &info : NULL,
                                                       g.shaders->vs[vs], &p->program);
    }
    if (err < 0) {
        nw_log_error(NW_LOG_GFX, "fragment program %d, key 0x%08x: 0x%08x", fs, (unsigned)key, (unsigned)err);
        p->program = NULL;
        return NULL;
    }
    const SceGxmProgramParameter *tex = nv_parameter(code, NV_NAME_SAMPLER), *fog = nv_parameter(code, "uFog");
    p->ref = nv_parameter(code, NV_NAME_REF);
    p->spot = nv_parameter(code, "uSpot");
    p->light = nv_parameter(code, "uLight");
    p->tex = tex ? (int8_t)sceGxmProgramParameterGetResourceIndex(tex) : -1;
    p->fog = fog ? (int8_t)sceGxmProgramParameterGetResourceIndex(fog) : -1;
    return p;
}

static bool nv_state(const NvState *s, int vs)
{
    const NvProgram *p = g.scene ? nv_program(s, vs) : NULL;
    if (!p) {
        return false;
    }
    if (g.now_vs != vs) {
        g.now_vs = vs;
        sceGxmSetVertexProgram(g.context, g.vs[vs]);
    }
    if (g.now_fs != p) {
        g.now_fs = p;
        g.now_tex = 0;
        g.now_fog = false;
        sceGxmSetFragmentProgram(g.context, p->program);
    }
    if (g.now_depth_only != s->depth_only) {
        g.now_depth_only = s->depth_only;
        sceGxmSetFrontFragmentProgramEnable(g.context, s->depth_only ? SCE_GXM_FRAGMENT_PROGRAM_DISABLED
                                                                     : SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    }
    int depth = s->zalways | s->zwrite << 1;
    if (g.now_depth != depth) {
        g.now_depth = depth;
        sceGxmSetFrontDepthFunc(g.context, s->zalways ? SCE_GXM_DEPTH_FUNC_ALWAYS : SCE_GXM_DEPTH_FUNC_LESS_EQUAL);
        sceGxmSetFrontDepthWriteEnable(g.context, s->zwrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
    }
    const int stencil = (int)s->stencil | (s->stencil == NV_STENCIL_AT ? s->at << 8 : 0);
    if (g.now_stencil != stencil) {
        g.now_stencil = stencil;
        const bool in = s->stencil == NV_STENCIL_IN, at = s->stencil == NV_STENCIL_AT;
        const bool again = s->stencil == NV_STENCIL_AGAIN, once = s->stencil == NV_STENCIL_ONCE || again;
        const bool clear = s->stencil == NV_STENCIL_CLEAR;
        const bool counts = s->stencil != NV_STENCIL_NONE && !in && !at;
        sceGxmSetFrontStencilRef(g.context, at ? 0x7Fu + s->at : clear || s->stencil == NV_STENCIL_ONCE ? 0x7Fu : 0x80u);
        sceGxmSetFrontStencilFunc(g.context, in ? SCE_GXM_STENCIL_FUNC_LESS_EQUAL
                                             : at || once ? SCE_GXM_STENCIL_FUNC_EQUAL : SCE_GXM_STENCIL_FUNC_ALWAYS,
                                  SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                                  s->stencil == NV_STENCIL_MORE || once ? SCE_GXM_STENCIL_OP_INCR_WRAP
                                  : s->stencil == NV_STENCIL_LESS ? SCE_GXM_STENCIL_OP_DECR_WRAP
                                  : clear                         ? SCE_GXM_STENCIL_OP_REPLACE
                                                                  : SCE_GXM_STENCIL_OP_KEEP,
                                  0xFF, counts ? 0xFF : 0);
    }
    if (memcmp(g.now_scissor, s->scissor, sizeof(g.now_scissor)) != 0) {
        memcpy(g.now_scissor, s->scissor, sizeof(g.now_scissor));
        bool all = s->scissor[0] <= 0 && s->scissor[1] <= 0 && s->scissor[2] >= NV_WIDTH - 1 && s->scissor[3] >= NV_HEIGHT - 1;
        /* By 32x32 tiles: the game's smaller scissors only bound what its own geometry covers. */
        sceGxmSetRegionClip(g.context, all ? SCE_GXM_REGION_CLIP_NONE : SCE_GXM_REGION_CLIP_OUTSIDE,
                            (unsigned)s->scissor[0], (unsigned)s->scissor[1],
                            (unsigned)s->scissor[2], (unsigned)s->scissor[3]);
    }
    if (p->tex >= 0 && s->tex) {
        NvTexture *t = (NvTexture *)(uintptr_t)s->tex;
        int sampler = s->clamp_u | s->clamp_v << 1 | s->linear << 2;
        if (g.now_tex != s->tex || g.now_sampler != sampler) {
            if (t->sampler != sampler) {
                SceGxmTextureFilter f = s->linear ? SCE_GXM_TEXTURE_FILTER_LINEAR : SCE_GXM_TEXTURE_FILTER_POINT;
                t->sampler = (uint8_t)sampler;
                sceGxmTextureSetMinFilter(&t->gxm, f);
                sceGxmTextureSetMagFilter(&t->gxm, f);
                sceGxmTextureSetMipFilter(&t->gxm, SCE_GXM_TEXTURE_MIP_FILTER_DISABLED);
                sceGxmTextureSetUAddrMode(&t->gxm, s->clamp_u ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
                sceGxmTextureSetVAddrMode(&t->gxm, s->clamp_v ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT);
            }
            g.now_tex = s->tex;
            g.now_sampler = sampler;
            sceGxmSetFragmentTexture(g.context, (unsigned)p->tex, &t->gxm);
        }
    }
    if (p->fog >= 0 && !g.now_fog) {
        g.now_fog = true;
        sceGxmSetFragmentTexture(g.context, (unsigned)p->fog, &g.fog);
    }
    if (p->ref || p->spot) {
        void *u = NULL;
        sceGxmReserveFragmentDefaultUniformBuffer(g.context, &u);
        if (p->ref) {
            sceGxmSetUniformDataF(u, p->ref, 0, 1, &s->ref);
        }
        if (p->spot) {
            sceGxmSetUniformDataF(u, p->spot, 0, 4, g.spot);
        }
        if (p->light) {
            sceGxmSetUniformDataF(u, p->light, 0, 4, g.cone);
        }
    }
    nv_test_fragment(g.context, p->program);
    return true;
}

/* float4s: sceGxmSetUniformDataF without its going over every number. */
static void nv_uniform(void *buffer, const SceGxmProgramParameter *p, const float *f, uint32_t vectors)
{
    if (p && sceGxmProgramParameterGetType(p) == SCE_GXM_PARAMETER_TYPE_F32) {
        float *to = (float *)buffer + sceGxmProgramParameterGetResourceIndex(p);
        for (; vectors; vectors--, f += 4, to += 4) {
            vst1q_f32(to, vld1q_f32(f));
        }
    } else if (p) {
        sceGxmSetUniformDataF(buffer, p, 0, vectors * 4, f);
    }
}

static void nv_uniforms(const NvState *s, int vs, const NvLight *light, const float *lv, const float *uvoff)
{
    void *u = NULL;
    if (sceGxmReserveVertexDefaultUniformBuffer(g.context, &u) < 0) {
        return;
    }
    const float misc[4] = { uvoff ? uvoff[0] : 0.0f, uvoff ? uvoff[1] : 0.0f, s->fog_far ? 0.0f : g.fog_scale, 0.0f };
    if (lv) {
        nv_uniform(u, g.lv[vs], lv, 4);
    }
    if (light) {
        nv_uniform(u, g.light[vs], light->dir[0], sizeof(*light) / 16);
    }
    nv_uniform(u, g.misc[vs], misc, 1);
    nv_uniform(u, g.scale[vs], s->scale, 1);
    nv_test_vertex(g.shaders->vs[vs], u, lv, uvoff);
}

void nv_gpu_draw_mesh(const NvState *s, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx,
                      uint32_t nidx)
{
    if (!nv_state(s, NV_VS_MESH)) {
        return;
    }
    nv_uniforms(s, NV_VS_MESH, NULL, lv, uvoff);
    nv_frame_push();
    sceGxmSetVertexStream(g.context, 0, (const void *)(uintptr_t)verts);
    sceGxmDraw(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, (const void *)(uintptr_t)idx, nidx);
}

bool nv_gpu_lights(void)
{
    return g.lights;
}

unsigned nv_gpu_frame_data(const void *data, size_t size)
{
    void *mem = nv_frame_alloc((uint32_t)size);
    if (!mem) {
        return 0;
    }
    memcpy(mem, data, size);
    return (unsigned)(uintptr_t)nv_frame_gpu(mem);
}

void nv_gpu_draw_lit(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned verts,
                     unsigned idx, uint32_t nidx)
{
    if (!nv_state(s, NV_VS_LIT)) {
        return;
    }
    nv_uniforms(s, NV_VS_LIT, l, lv, uvoff);
    nv_frame_push();
    sceGxmSetVertexStream(g.context, 0, (const void *)(uintptr_t)verts);
    sceGxmDraw(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, (const void *)(uintptr_t)idx, nidx);
}

void nv_gpu_draw_skin(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned pos,
                      unsigned verts, unsigned joints, unsigned idx, uint32_t nidx)
{
    if (!nv_state(s, NV_VS_SKIN)) {
        return;
    }
    nv_uniforms(s, NV_VS_SKIN, l, lv, uvoff);
    nv_frame_push();
    sceGxmSetVertexUniformBuffer(g.context, sceGxmProgramParameterGetContainerIndex(g.joint),
                                 (const void *)(uintptr_t)joints);
    sceGxmSetVertexStream(g.context, 0, (const void *)(uintptr_t)pos);
    sceGxmSetVertexStream(g.context, 1, (const void *)(uintptr_t)verts);
    sceGxmDraw(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, (const void *)(uintptr_t)idx, nidx);
}

bool nv_gpu_water(void)
{
    return g.water;
}

void nv_gpu_draw_water(const NvState *s, const NvWater *l, const float lv[16], unsigned wave, unsigned verts, unsigned idx,
                       uint32_t nidx)
{
    void *u = NULL;
    if (!nv_state(s, NV_VS_WATER) || sceGxmReserveVertexDefaultUniformBuffer(g.context, &u) < 0) {
        return;
    }
    const float misc[4] = { 0.0f, 0.0f, s->fog_far ? 0.0f : g.fog_scale, 0.0f };
    nv_uniform(u, g.lv[NV_VS_WATER], lv, 4);
    nv_uniform(u, g.light[NV_VS_WATER], l->by, sizeof(*l) / 16);
    nv_uniform(u, g.misc[NV_VS_WATER], misc, 1);
    nv_uniform(u, g.scale[NV_VS_WATER], s->scale, 1);
    nv_frame_push();
    sceGxmSetVertexUniformBuffer(g.context, sceGxmProgramParameterGetContainerIndex(g.wave), (const void *)(uintptr_t)wave);
    sceGxmSetVertexStream(g.context, 0, (const void *)(uintptr_t)verts);
    sceGxmDraw(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, (const void *)(uintptr_t)idx, nidx);
}

bool nv_gpu_particles(void)
{
    return g.particles;
}

void nv_gpu_draw_particles(const NvState *s, const float lv[16], const NvParticles *l)
{
    void *u = NULL;
    if (!nv_state(s, NV_VS_PARTICLE) || sceGxmReserveVertexDefaultUniformBuffer(g.context, &u) < 0) {
        return;
    }
    const float misc[4] = { 0.0f, 0.0f, g.fog_scale, 0.0f }, list[4] = { l->gravity, l->time };
    nv_uniform(u, g.lv[NV_VS_PARTICLE], lv, 4);
    nv_uniform(u, g.list, list, 1);
    nv_uniform(u, g.uv, l->uv[0], 2);
    nv_uniform(u, g.misc[NV_VS_PARTICLE], misc, 1);
    nv_uniform(u, g.scale[NV_VS_PARTICLE], s->scale, 1);
    nv_frame_push();
    sceGxmSetVertexUniformBuffer(g.context, sceGxmProgramParameterGetContainerIndex(g.table),
                                 (const void *)(uintptr_t)l->table);
    sceGxmSetVertexStream(g.context, 0, (const void *)(uintptr_t)l->data);
    sceGxmSetVertexStream(g.context, 1, g.corners);
    sceGxmDrawInstanced(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, g.quads, l->count * 6, 6);
}

void nv_gpu_draw(const NvState *s, const NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx)
{
    (void)n;
    if (!v || !nv_state(s, NV_VS_CLIP)) {
        return;
    }
    nv_test_clip(v, n);
    nv_uniforms(s, NV_VS_CLIP, NULL, NULL, NULL);
    nv_frame_push();
    sceGxmSetVertexStream(g.context, 0, nv_frame_gpu(v));
    sceGxmDraw(g.context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16,
               idx == NV_ORDER   ? (const void *)g.order
               : idx == NV_QUADS ? (const void *)g.quads
                                 : (const void *)(uintptr_t)idx,
               nidx);
}
