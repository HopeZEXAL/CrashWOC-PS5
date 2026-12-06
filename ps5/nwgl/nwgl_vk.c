/* NWGL: the Vulkan side. Every image stays in VK_IMAGE_LAYOUT_GENERAL; a full barrier
 * goes before each render pass instance and each transfer, which orders every write
 * before it against every access after (the GL renderer reads its targets only through
 * copies, so nothing is read and written inside one pass). */
#include "nwgl_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

NwglGlobals nwgl;

#define NWGL_RING_CHUNK (16u << 20)

void nwgl_set_error(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(nwgl.error_text, sizeof(nwgl.error_text), fmt, ap);
    va_end(ap);
    nwgl_log("%s", nwgl.error_text);
}

void nwgl_log(const char *fmt, ...)
{
    char text[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof(text), fmt, ap);
    va_end(ap);
    if (nwgl.platform.log) {
        nwgl.platform.log(text);
    } else {
        fprintf(stderr, "nwgl: %s\n", text);
    }
}

const char *nwgl_error(void)
{
    return nwgl.error_text;
}

#define VKCHECK(expr, what) \
    do { \
        VkResult r_ = (expr); \
        if (r_ < 0) { \
            nwgl_set_error("%s failed (%d)", what, (int)r_); \
            return false; \
        } \
    } while (0)

/* ---- frames, command buffers, the ring ---- */

VkCommandBuffer nwgl_cmd(void)
{
    return nwgl.cmd;
}

static void nwgl_begin_cmd(void)
{
    NwglFrame *f = &nwgl.frames[nwgl.frame];
    if (f->next_cmd == f->ncmds) {
        if (f->ncmds == f->cap_cmds) {
            f->cap_cmds = f->cap_cmds ? f->cap_cmds * 2 : 4;
            f->cmds = realloc(f->cmds, sizeof(*f->cmds) * f->cap_cmds);
        }
        VkCommandBufferAllocateInfo ai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
        ai.commandPool = f->pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        vkAllocateCommandBuffers(nwgl.device, &ai, &f->cmds[f->ncmds++]);
    }
    nwgl.cmd = f->cmds[f->next_cmd++];
    VkCommandBufferBeginInfo bi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(nwgl.cmd, &bi);
}

static void nwgl_free_deferred(NwglFrame *f)
{
    for (int i = 0; i < f->ndeferred; i++) {
        NwglDeferred *d = &f->deferred[i];
        switch (d->kind) {
        case NWGL_DEFER_IMAGE:
            vmaDestroyImage(nwgl.vma, (VkImage)(uintptr_t)d->handle, d->alloc);
            break;
        case NWGL_DEFER_VIEW:
            vkDestroyImageView(nwgl.device, (VkImageView)(uintptr_t)d->handle, NULL);
            break;
        case NWGL_DEFER_BUFFER:
            vmaDestroyBuffer(nwgl.vma, (VkBuffer)(uintptr_t)d->handle, d->alloc);
            break;
        case NWGL_DEFER_BUFFER_VIEW:
            vkDestroyBufferView(nwgl.device, (VkBufferView)(uintptr_t)d->handle, NULL);
            break;
        case NWGL_DEFER_PIPELINE:
            vkDestroyPipeline(nwgl.device, (VkPipeline)(uintptr_t)d->handle, NULL);
            break;
        case NWGL_DEFER_MODULE:
            vkDestroyShaderModule(nwgl.device, (VkShaderModule)(uintptr_t)d->handle, NULL);
            break;
        case NWGL_DEFER_LAYOUT:
            vkDestroyPipelineLayout(nwgl.device, (VkPipelineLayout)(uintptr_t)d->handle, NULL);
            break;
        case NWGL_DEFER_SET_LAYOUT:
            vkDestroyDescriptorSetLayout(nwgl.device, (VkDescriptorSetLayout)(uintptr_t)d->handle, NULL);
            break;
        }
    }
    f->ndeferred = 0;
    for (int i = 0; i < f->nviews; i++) {
        vkDestroyBufferView(nwgl.device, f->views[i], NULL);
    }
    f->nviews = 0;
}

void nwgl_defer(int kind, uint64_t handle, VmaAllocation alloc)
{
    if (!handle) {
        return;
    }
    NwglFrame *f = &nwgl.frames[nwgl.frame];
    if (f->ndeferred == f->cap_deferred) {
        f->cap_deferred = f->cap_deferred ? f->cap_deferred * 2 : 64;
        f->deferred = realloc(f->deferred, sizeof(*f->deferred) * f->cap_deferred);
    }
    f->deferred[f->ndeferred++] = (NwglDeferred){ kind, handle, alloc };
}

static bool nwgl_ring_chunk(NwglFrame *f, VkDeviceSize size)
{
    NwglRingChunk c = { 0 };
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
               VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo ai = { 0 };
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info;
    if (vmaCreateBuffer(nwgl.vma, &bi, &ai, &c.buffer, &c.alloc, &info) != VK_SUCCESS) {
        nwgl_set_error("ring: out of memory for %llu bytes", (unsigned long long)size);
        return false;
    }
    c.map = info.pMappedData;
    c.size = size;
    f->chunks = realloc(f->chunks, sizeof(*f->chunks) * (f->nchunks + 1));
    f->chunks[f->nchunks++] = c;
    return true;
}

NwglSpan nwgl_ring_alloc(VkDeviceSize size, VkDeviceSize align)
{
    NwglFrame *f = &nwgl.frames[nwgl.frame];
    NwglSpan s = { 0 };
    if (size == 0) {
        size = 4;
    }
    if (align < 16) {
        align = 16;
    }
    for (;;) {
        if (f->cur_chunk < f->nchunks) {
            NwglRingChunk *c = &f->chunks[f->cur_chunk];
            VkDeviceSize at = (c->used + align - 1) & ~(align - 1);
            if (at + size <= c->size) {
                c->used = at + size;
                s.buffer = c->buffer;
                s.offset = at;
                s.size = size;
                s.map = c->map + at;
                return s;
            }
            f->cur_chunk++;
            continue;
        }
        VkDeviceSize want = size > NWGL_RING_CHUNK ? (size + 0xFFFF) & ~(VkDeviceSize)0xFFFF : NWGL_RING_CHUNK;
        if (!nwgl_ring_chunk(f, want)) {
            return s;
        }
        f->cur_chunk = f->nchunks - 1;
    }
}

/* Waits for the frame's previous submission and makes it ready to record. */
static void nwgl_frame_start(void)
{
    NwglFrame *f = &nwgl.frames[nwgl.frame];
    if (f->submitted) {
        vkWaitForFences(nwgl.device, 1, &f->fence, VK_TRUE, UINT64_MAX);
        vkResetFences(nwgl.device, 1, &f->fence);
        f->submitted = false;
    }
    nwgl_free_deferred(f);
    vkResetCommandPool(nwgl.device, f->pool, 0);
    f->next_cmd = 0;
    for (int i = 0; i < f->nchunks; i++) {
        f->chunks[i].used = 0;
    }
    f->cur_chunk = 0;
    nwgl.frame_count++;
    nwgl_begin_cmd();
}

void nwgl_barrier(void)
{
    VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(nwgl.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb,
                         0, NULL, 0, NULL);
}

void nwgl_end_rendering(void)
{
    if (nwgl.rendering) {
        vkCmdEndRendering(nwgl.cmd);
        nwgl.rendering = false;
    }
}

/* Submits what is recorded and waits for it; recording goes on in a new command buffer. */
bool nwgl_flush_wait(void)
{
    nwgl_end_rendering();
    vkEndCommandBuffer(nwgl.cmd);
    VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VkFence fence;
    vkCreateFence(nwgl.device, &fi, NULL, &fence);
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &nwgl.cmd;
    VkResult r = vkQueueSubmit(nwgl.queue, 1, &si, fence);
    if (r == VK_SUCCESS) {
        vkWaitForFences(nwgl.device, 1, &fence, VK_TRUE, UINT64_MAX);
    }
    vkDestroyFence(nwgl.device, fence, NULL);
    nwgl_begin_cmd();
    return r == VK_SUCCESS;
}

/* ---- formats, images ---- */

VkFormat nwgl_vk_format(GLenum internal, VkImageAspectFlags *aspect, uint32_t *bpp, bool *integer)
{
    VkImageAspectFlags a = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t b = 4;
    bool i = false;
    VkFormat f;
    switch (internal) {
    case GL_RGBA8UI_:
        f = VK_FORMAT_R8G8B8A8_UINT;
        i = true;
        break;
    case GL_R8UI_:
        f = VK_FORMAT_R8_UINT;
        b = 1;
        i = true;
        break;
    case GL_R8_:
    case GL_RED_:
    case GL_ALPHA_:
        f = VK_FORMAT_R8_UNORM;
        b = 1;
        break;
    case GL_DEPTH24_STENCIL8_:
    case GL_DEPTH_STENCIL_:
        f = nwgl.depth_format;
        a = VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
        b = 4;
        break;
    case GL_RGBA32F_:
        f = VK_FORMAT_R32G32B32A32_SFLOAT;
        b = 16;
        break;
    case GL_R32F_:
        f = VK_FORMAT_R32_SFLOAT;
        b = 4;
        break;
    case GL_RGBA8_:
    case GL_RGBA_:
    case GL_RGB8_:
    case GL_RGB_:
    default:
        f = VK_FORMAT_R8G8B8A8_UNORM;
        break;
    }
    if (aspect) *aspect = a;
    if (bpp) *bpp = b;
    if (integer) *integer = i;
    return f;
}

static VkImageView nwgl_view(VkImage image, VkFormat format, VkImageAspectFlags aspect, uint32_t levels)
{
    VkImageViewCreateInfo vi = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
    vi.image = image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = levels;
    vi.subresourceRange.layerCount = 1;
    VkImageView v = VK_NULL_HANDLE;
    vkCreateImageView(nwgl.device, &vi, NULL, &v);
    return v;
}

static void nwgl_to_general(VkImage image, VkImageAspectFlags aspect)
{
    VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    b.subresourceRange.layerCount = 1;
    vkCmdPipelineBarrier(nwgl.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL,
                         0, NULL, 1, &b);
}

void nwgl_tex_release(NwglTex *t)
{
    if (t->image) {
        if (nwgl.rendering && (nwgl.rt_color == t || nwgl.rt_depth == t)) {
            nwgl_end_rendering();
        }
        nwgl_defer(NWGL_DEFER_VIEW, (uint64_t)(uintptr_t)t->view, NULL);
        if (t->attach != t->view) {
            nwgl_defer(NWGL_DEFER_VIEW, (uint64_t)(uintptr_t)t->attach, NULL);
        }
        nwgl_defer(NWGL_DEFER_IMAGE, (uint64_t)(uintptr_t)t->image, t->alloc);
    }
    t->image = VK_NULL_HANDLE;
    t->view = t->attach = VK_NULL_HANDLE;
    t->alloc = NULL;
    t->defined = false;
    t->gen++;
}

static uint32_t nwgl_full_levels(uint32_t w, uint32_t h)
{
    uint32_t n = 1, m = w > h ? w : h;
    while (m > 1) {
        m >>= 1;
        n++;
    }
    return n;
}

/* Storage of the given shape; with preserve, the old image's matching levels are copied over. */
bool nwgl_tex_storage(NwglTex *t, GLenum internal, uint32_t w, uint32_t h, uint32_t levels, uint32_t samples,
                      bool preserve)
{
    VkImageAspectFlags aspect;
    VkFormat format = nwgl_vk_format(internal, &aspect, NULL, NULL);
    if (w == 0) w = 1;
    if (h == 0) h = 1;
    if (levels == 0) levels = 1;
    uint32_t full = nwgl_full_levels(w, h);
    if (levels > full) levels = full;
    if (samples == 0) samples = 1;
    if (t->image && t->format == format && t->width == w && t->height == h && t->levels == levels &&
        t->samples == samples) {
        t->internal = internal;
        return true;
    }

    VkImageCreateInfo ii = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
    ii.imageType = VK_IMAGE_TYPE_2D;
    ii.format = format;
    ii.extent = (VkExtent3D){ w, h, 1 };
    ii.mipLevels = levels;
    ii.arrayLayers = 1;
    ii.samples = (VkSampleCountFlagBits)samples;
    ii.tiling = VK_IMAGE_TILING_OPTIMAL;
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(nwgl.gpu, format, &fp);
    VkFormatFeatureFlags ff = fp.optimalTilingFeatures;
    ii.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (ff & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) ii.usage |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) {
        ii.usage |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    } else if (ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) {
        ii.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    }
    ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VmaAllocationCreateInfo ai = { 0 };
    ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage image;
    VmaAllocation alloc;
    if (vmaCreateImage(nwgl.vma, &ii, &ai, &image, &alloc, NULL) != VK_SUCCESS) {
        nwgl_set_error("texture %ux%u: out of memory", w, h);
        nwgl.error = GL_OUT_OF_MEMORY_;
        return false;
    }
    nwgl_end_rendering();
    nwgl_to_general(image, aspect);

    if (preserve && t->image && t->format == format && t->samples == samples) {
        nwgl_barrier();
        VkImageCopy regions[16];
        uint32_t n = 0;
        for (uint32_t l = 0; l < t->levels && l < levels && n < 16; l++) {
            uint32_t ow = t->width >> l ? t->width >> l : 1, oh = t->height >> l ? t->height >> l : 1;
            uint32_t nw = w >> l ? w >> l : 1, nh = h >> l ? h >> l : 1;
            if (ow != nw || oh != nh) {
                break;
            }
            VkImageCopy *r = &regions[n++];
            memset(r, 0, sizeof(*r));
            r->srcSubresource = (VkImageSubresourceLayers){ aspect, l, 0, 1 };
            r->dstSubresource = r->srcSubresource;
            r->extent = (VkExtent3D){ nw, nh, 1 };
        }
        if (n) {
            vkCmdCopyImage(nwgl.cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, image, VK_IMAGE_LAYOUT_GENERAL, n, regions);
        }
    }
    nwgl_tex_release(t);
    t->image = image;
    t->alloc = alloc;
    t->format = format;
    t->aspect = aspect;
    t->internal = internal;
    t->width = w;
    t->height = h;
    t->levels = levels;
    t->samples = samples;
    t->defined = true;
    VkImageAspectFlags sampled = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? VK_IMAGE_ASPECT_DEPTH_BIT : aspect;
    t->view = (ii.usage & VK_IMAGE_USAGE_SAMPLED_BIT) ? nwgl_view(image, format, sampled, levels) : VK_NULL_HANDLE;
    t->attach = (levels == 1 && sampled == aspect && t->view) ? t->view : nwgl_view(image, format, aspect, 1);
    return true;
}

void nwgl_tex_upload(NwglTex *t, uint32_t level, int x, int y, uint32_t w, uint32_t h, const void *pixels,
                     GLenum format, GLenum type)
{
    if (!pixels || !w || !h || !t->image) {
        return;
    }
    uint32_t bpp;
    nwgl_vk_format(t->internal, NULL, &bpp, NULL);
    /* The source's pixels are as GL unpacks them. */
    uint32_t src_bpp = bpp;
    bool expand_rgb = false;
    if (format == GL_RGB_ && type == GL_UNSIGNED_BYTE_ && bpp == 4) {
        src_bpp = 3;
        expand_rgb = true;
    } else if ((format == GL_RED_ || format == GL_ALPHA_ || format == GL_RED_INTEGER_) && bpp == 4) {
        src_bpp = 1;
    }
    uint32_t row_pixels = nwgl.s.unpack_row_length > 0 ? (uint32_t)nwgl.s.unpack_row_length : w;
    uint32_t align = nwgl.s.unpack_alignment > 0 ? (uint32_t)nwgl.s.unpack_alignment : 4;
    size_t pitch = ((size_t)row_pixels * src_bpp + align - 1) / align * align;
    const uint8_t *src = (const uint8_t *)pixels + (size_t)nwgl.s.unpack_skip_rows * pitch +
                         (size_t)nwgl.s.unpack_skip_pixels * src_bpp;

    NwglSpan s = nwgl_ring_alloc((VkDeviceSize)w * h * bpp, 16);
    if (!s.map) {
        return;
    }
    for (uint32_t row = 0; row < h; row++) {
        uint8_t *d = s.map + (size_t)row * w * bpp;
        const uint8_t *r = src + row * pitch;
        if (expand_rgb) {
            for (uint32_t i = 0; i < w; i++) {
                d[i * 4 + 0] = r[i * 3 + 0];
                d[i * 4 + 1] = r[i * 3 + 1];
                d[i * 4 + 2] = r[i * 3 + 2];
                d[i * 4 + 3] = 255;
            }
        } else if (src_bpp == 1 && bpp == 4) {
            for (uint32_t i = 0; i < w; i++) {
                d[i * 4 + 0] = d[i * 4 + 1] = d[i * 4 + 2] = 255;
                d[i * 4 + 3] = r[i];
            }
        } else if (format == GL_BGRA_ && bpp == 4) {
            for (uint32_t i = 0; i < w; i++) {
                d[i * 4 + 0] = r[i * 4 + 2];
                d[i * 4 + 1] = r[i * 4 + 1];
                d[i * 4 + 2] = r[i * 4 + 0];
                d[i * 4 + 3] = r[i * 4 + 3];
            }
        } else {
            memcpy(d, r, (size_t)w * bpp);
        }
    }
    nwgl_end_rendering();
    nwgl_barrier();
    VkBufferImageCopy c = { 0 };
    c.bufferOffset = s.offset;
    c.imageSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1 };
    c.imageOffset = (VkOffset3D){ x, y, 0 };
    c.imageExtent = (VkExtent3D){ w, h, 1 };
    vkCmdCopyBufferToImage(nwgl.cmd, s.buffer, t->image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
}

void nwgl_tex_mipmaps(NwglTex *t)
{
    if (!t->image) {
        return;
    }
    uint32_t want = t->max_level_set ? (uint32_t)t->max_level + 1 : nwgl_full_levels(t->width, t->height);
    if (want > t->levels) {
        nwgl_tex_storage(t, t->internal, t->width, t->height, want, t->samples, true);
    }
    nwgl_end_rendering();
    for (uint32_t l = 1; l < t->levels; l++) {
        nwgl_barrier();
        VkImageBlit b = { 0 };
        b.srcSubresource = (VkImageSubresourceLayers){ t->aspect, l - 1, 0, 1 };
        b.dstSubresource = (VkImageSubresourceLayers){ t->aspect, l, 0, 1 };
        int sw = (int)(t->width >> (l - 1)), sh = (int)(t->height >> (l - 1));
        int dw = (int)(t->width >> l), dh = (int)(t->height >> l);
        b.srcOffsets[1] = (VkOffset3D){ sw ? sw : 1, sh ? sh : 1, 1 };
        b.dstOffsets[1] = (VkOffset3D){ dw ? dw : 1, dh ? dh : 1, 1 };
        vkCmdBlitImage(nwgl.cmd, t->image, VK_IMAGE_LAYOUT_GENERAL, t->image, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                       VK_FILTER_LINEAR);
    }
}

static VkFilter nwgl_filter(GLenum f)
{
    return (f == GL_LINEAR_ || f == GL_LINEAR_MIPMAP_NEAREST_ || f == GL_LINEAR_MIPMAP_LINEAR_) ? VK_FILTER_LINEAR
                                                                                               : VK_FILTER_NEAREST;
}

static VkSamplerAddressMode nwgl_wrap(GLenum w)
{
    switch (w) {
    case GL_CLAMP_TO_EDGE_: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case GL_MIRRORED_REPEAT_: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
    }
}

VkSampler nwgl_sampler(const NwglTex *t)
{
    bool integer = false;
    nwgl_vk_format(t->internal, NULL, NULL, &integer);
    GLenum minf = t->min_filter, magf = t->mag_filter;
    bool mip = minf == GL_NEAREST_MIPMAP_NEAREST_ || minf == GL_LINEAR_MIPMAP_NEAREST_ ||
               minf == GL_NEAREST_MIPMAP_LINEAR_ || minf == GL_LINEAR_MIPMAP_LINEAR_;
    bool mip_linear = minf == GL_NEAREST_MIPMAP_LINEAR_ || minf == GL_LINEAR_MIPMAP_LINEAR_;
    bool depth = (t->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    if (integer || depth) {
        minf = magf = GL_NEAREST_;
        mip_linear = false;
    }
    uint32_t max_lod = mip ? (uint32_t)(t->levels - 1) : 0;
    uint32_t key = (nwgl_filter(minf) << 0) | (nwgl_filter(magf) << 1) | (mip_linear << 2) | (mip << 3) |
                   (nwgl_wrap(t->wrap_s) << 4) | (nwgl_wrap(t->wrap_t) << 7) | (max_lod << 10);
    for (int i = 0; i < nwgl.nsamplers; i++) {
        if (nwgl.sampler_keys[i] == key) {
            return nwgl.samplers[i];
        }
    }
    VkSamplerCreateInfo si = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = nwgl_filter(magf);
    si.minFilter = nwgl_filter(minf);
    si.mipmapMode = mip_linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = nwgl_wrap(t->wrap_s);
    si.addressModeV = nwgl_wrap(t->wrap_t);
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.minLod = 0.0f;
    si.maxLod = mip ? (float)max_lod : 0.25f;
    VkSampler s = VK_NULL_HANDLE;
    vkCreateSampler(nwgl.device, &si, NULL, &s);
    if (nwgl.nsamplers < 64) {
        nwgl.sampler_keys[nwgl.nsamplers] = key;
        nwgl.samplers[nwgl.nsamplers++] = s;
    }
    return s;
}

/* ---- buffers ---- */

static bool nwgl_buffer_own(NwglBuffer *b, VkDeviceSize size)
{
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size ? size : 16;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
               VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    VmaAllocationCreateInfo ai = { 0 };
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info;
    VkBuffer buf;
    VmaAllocation alloc;
    if (vmaCreateBuffer(nwgl.vma, &bi, &ai, &buf, &alloc, &info) != VK_SUCCESS) {
        nwgl.error = GL_OUT_OF_MEMORY_;
        return false;
    }
    b->span = (NwglSpan){ buf, 0, bi.size, info.pMappedData };
    b->alloc = alloc;
    b->own = true;
    return true;
}

static void nwgl_buffer_drop(NwglBuffer *b)
{
    if (b->view) {
        nwgl_defer(NWGL_DEFER_BUFFER_VIEW, (uint64_t)(uintptr_t)b->view, NULL);
        b->view = VK_NULL_HANDLE;
    }
    if (b->own && b->span.buffer) {
        nwgl_defer(NWGL_DEFER_BUFFER, (uint64_t)(uintptr_t)b->span.buffer, b->alloc);
    }
    b->own = false;
    b->alloc = NULL;
    memset(&b->span, 0, sizeof(b->span));
}

void nwgl_buffer_release(NwglBuffer *b)
{
    nwgl_buffer_drop(b);
}

/* A ring span lives one frame: a buffer read in a later frame keeps its own allocation. */
bool nwgl_buffer_data(NwglBuffer *b, GLsizeiptr size, const void *data, GLenum usage)
{
    nwgl_buffer_drop(b);
    b->size = size;
    b->usage = usage;
    b->alloc_serial = nwgl.draw_serial;
    if (usage == GL_STREAM_DRAW_) {
        b->span = nwgl_ring_alloc((VkDeviceSize)size, 256);
        b->own = false;
        if (!b->span.map) {
            return false;
        }
    } else if (!nwgl_buffer_own(b, (VkDeviceSize)size)) {
        return false;
    }
    if (data && size) {
        memcpy(b->span.map, data, (size_t)size);
    }
    b->frame_written = nwgl.frame_count;
    return true;
}

void nwgl_buffer_sub_data(NwglBuffer *b, GLintptr offset, GLsizeiptr size, const void *data)
{
    if (!b->span.map || offset < 0 || offset + size > b->size || !data) {
        return;
    }
    bool stale_ring = !b->own && b->frame_written != nwgl.frame_count;
    if (b->used_serial > b->alloc_serial || stale_ring) {
        /* Drawn from since its last allocation: copy on write, as GL keeps what was drawn. */
        NwglSpan old = b->span;
        bool had_own = b->own;
        VmaAllocation old_alloc = b->alloc;
        VkBufferView old_view = b->view;
        b->view = VK_NULL_HANDLE;
        b->own = false;
        if (b->usage == GL_STREAM_DRAW_) {
            b->span = nwgl_ring_alloc((VkDeviceSize)b->size, 256);
        } else {
            nwgl_buffer_own(b, (VkDeviceSize)b->size);
        }
        if (b->span.map && old.map && !stale_ring) {
            memcpy(b->span.map, old.map, (size_t)b->size);
        }
        if (old_view) nwgl_defer(NWGL_DEFER_BUFFER_VIEW, (uint64_t)(uintptr_t)old_view, NULL);
        if (had_own) nwgl_defer(NWGL_DEFER_BUFFER, (uint64_t)(uintptr_t)old.buffer, old_alloc);
        b->alloc_serial = nwgl.draw_serial;
        b->frame_written = nwgl.frame_count;
    }
    if (b->span.map) {
        memcpy(b->span.map + offset, data, (size_t)size);
    }
}

VkBufferView nwgl_buffer_view(NwglBuffer *b, VkFormat format)
{
    if (!b->span.buffer) {
        return VK_NULL_HANDLE;
    }
    if (b->view && b->view_format == format) {
        return b->view;
    }
    if (b->view) {
        nwgl_defer(NWGL_DEFER_BUFFER_VIEW, (uint64_t)(uintptr_t)b->view, NULL);
    }
    VkBufferViewCreateInfo vi = { VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO };
    vi.buffer = b->span.buffer;
    vi.format = format;
    vi.offset = b->span.offset;
    uint32_t texel = format == VK_FORMAT_R32G32B32A32_SFLOAT ? 16 : 4;
    VkDeviceSize range = (VkDeviceSize)b->size / texel * texel;
    if (range == 0) range = texel;
    VkDeviceSize max = (VkDeviceSize)nwgl.props.limits.maxTexelBufferElements * texel;
    vi.range = range < max ? range : max;
    if (vi.offset + vi.range > b->span.offset + b->span.size) {
        vi.range = b->span.size / texel * texel;
    }
    b->view = VK_NULL_HANDLE;
    vkCreateBufferView(nwgl.device, &vi, NULL, &b->view);
    b->view_format = format;
    return b->view;
}

/* ---- programs and pipelines ---- */

static VkShaderModule nwgl_module(const uint32_t *words, size_t n)
{
    VkShaderModuleCreateInfo mi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    mi.codeSize = n * 4;
    mi.pCode = words;
    VkShaderModule m = VK_NULL_HANDLE;
    vkCreateShaderModule(nwgl.device, &mi, NULL, &m);
    return m;
}

bool nwgl_program_vk_create(NwglProgram *p)
{
    p->vs = nwgl_module(p->info.vs, p->info.vs_words);
    p->fs = nwgl_module(p->info.fs, p->info.fs_words);
    VkDescriptorSetLayoutBinding bindings[64];
    uint32_t n = 0;
    if (p->info.block_size > 0) {
        bindings[n++] = (VkDescriptorSetLayoutBinding){ 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1,
                                                        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                                        NULL };
    }
    for (int i = 0; i < p->info.nuniforms && n < 64; i++) {
        const NwglUniformInfo *u = &p->info.uniforms[i];
        if (u->sampler == NWGL_SAMPLER_NONE) {
            continue;
        }
        bindings[n++] = (VkDescriptorSetLayoutBinding){
            (uint32_t)u->binding,
            u->sampler == NWGL_SAMPLER_BUFFER ? VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER
                                              : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
            1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, NULL
        };
    }
    VkDescriptorSetLayoutCreateInfo li = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
    li.bindingCount = n;
    li.pBindings = bindings;
    VKCHECK(vkCreateDescriptorSetLayout(nwgl.device, &li, NULL, &p->set_layout), "vkCreateDescriptorSetLayout");
    VkPipelineLayoutCreateInfo pi = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pi.setLayoutCount = 1;
    pi.pSetLayouts = &p->set_layout;
    VKCHECK(vkCreatePipelineLayout(nwgl.device, &pi, NULL, &p->layout), "vkCreatePipelineLayout");
    return p->vs && p->fs;
}

void nwgl_program_vk_release(NwglProgram *p)
{
    for (int i = 0; i < p->npipelines; i++) {
        nwgl_defer(NWGL_DEFER_PIPELINE, (uint64_t)(uintptr_t)p->pipelines[i].pipeline, NULL);
    }
    free(p->pipelines);
    p->pipelines = NULL;
    p->npipelines = p->cap_pipelines = 0;
    nwgl_defer(NWGL_DEFER_MODULE, (uint64_t)(uintptr_t)p->vs, NULL);
    nwgl_defer(NWGL_DEFER_MODULE, (uint64_t)(uintptr_t)p->fs, NULL);
    nwgl_defer(NWGL_DEFER_LAYOUT, (uint64_t)(uintptr_t)p->layout, NULL);
    nwgl_defer(NWGL_DEFER_SET_LAYOUT, (uint64_t)(uintptr_t)p->set_layout, NULL);
    p->vs = p->fs = VK_NULL_HANDLE;
    p->layout = VK_NULL_HANDLE;
    p->set_layout = VK_NULL_HANDLE;
}

static VkBlendFactor nwgl_blend_factor(int f)
{
    switch ((GLenum)f) {
    case GL_ZERO_: return VK_BLEND_FACTOR_ZERO;
    case GL_ONE_: return VK_BLEND_FACTOR_ONE;
    case GL_SRC_COLOR_: return VK_BLEND_FACTOR_SRC_COLOR;
    case GL_ONE_MINUS_SRC_COLOR_: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case GL_SRC_ALPHA_: return VK_BLEND_FACTOR_SRC_ALPHA;
    case GL_ONE_MINUS_SRC_ALPHA_: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case GL_DST_ALPHA_: return VK_BLEND_FACTOR_DST_ALPHA;
    case GL_ONE_MINUS_DST_ALPHA_: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case GL_DST_COLOR_: return VK_BLEND_FACTOR_DST_COLOR;
    case GL_ONE_MINUS_DST_COLOR_: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case GL_SRC_ALPHA_SATURATE_: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    default: return VK_BLEND_FACTOR_ONE;
    }
}

/* Key bytes hold enums squeezed into 8 bits: these map them back. */
static const GLenum nwgl_factor_table[] = { GL_ZERO_, GL_ONE_, GL_SRC_COLOR_, GL_ONE_MINUS_SRC_COLOR_,
                                            GL_SRC_ALPHA_, GL_ONE_MINUS_SRC_ALPHA_, GL_DST_ALPHA_,
                                            GL_ONE_MINUS_DST_ALPHA_, GL_DST_COLOR_, GL_ONE_MINUS_DST_COLOR_,
                                            GL_SRC_ALPHA_SATURATE_ };

uint8_t nwgl_factor_code(GLenum f)
{
    for (uint8_t i = 0; i < sizeof(nwgl_factor_table) / sizeof(nwgl_factor_table[0]); i++) {
        if (nwgl_factor_table[i] == f) return i;
    }
    return 1;
}

static VkBlendOp nwgl_blend_op(int code)
{
    switch (code) {
    case 1: return VK_BLEND_OP_SUBTRACT;
    case 2: return VK_BLEND_OP_REVERSE_SUBTRACT;
    case 3: return VK_BLEND_OP_MIN;
    case 4: return VK_BLEND_OP_MAX;
    default: return VK_BLEND_OP_ADD;
    }
}

static VkStencilOp nwgl_stencil_op(int code)
{
    static const VkStencilOp ops[] = { VK_STENCIL_OP_KEEP, VK_STENCIL_OP_ZERO, VK_STENCIL_OP_REPLACE,
                                       VK_STENCIL_OP_INCREMENT_AND_CLAMP, VK_STENCIL_OP_DECREMENT_AND_CLAMP,
                                       VK_STENCIL_OP_INVERT, VK_STENCIL_OP_INCREMENT_AND_WRAP,
                                       VK_STENCIL_OP_DECREMENT_AND_WRAP };
    return code >= 0 && code < 8 ? ops[code] : VK_STENCIL_OP_KEEP;
}

VkPipeline nwgl_pipeline(NwglProgram *p, const NwglPipelineKey *key)
{
    for (int i = 0; i < p->npipelines; i++) {
        if (memcmp(&p->pipelines[i].key, key, sizeof(*key)) == 0) {
            return p->pipelines[i].pipeline;
        }
    }

    VkPipelineShaderStageCreateInfo stages[2] = { { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO },
                                                  { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO } };
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = p->vs;
    stages[0].pName = "main";
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = p->fs;
    stages[1].pName = "main";

    VkVertexInputBindingDescription vb[NWGL_ATTRIBS];
    VkVertexInputAttributeDescription va[NWGL_ATTRIBS];
    uint32_t nv = 0;
    for (uint32_t loc = 0; loc < NWGL_ATTRIBS; loc++) {
        if (!(p->info.attrib_mask & (1u << loc))) {
            continue;
        }
        VkFormat f = (VkFormat)key->attrib_format[loc];
        bool constant = f == VK_FORMAT_UNDEFINED;
        if (constant) {
            f = (p->info.attrib_int_mask & (1u << loc)) ? VK_FORMAT_R32G32B32A32_UINT
                                                        : VK_FORMAT_R32G32B32A32_SFLOAT;
        }
        vb[nv] = (VkVertexInputBindingDescription){ loc, constant ? 0 : key->attrib_stride[loc],
                                                    (key->instance_mask & (1u << loc))
                                                        ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                        : VK_VERTEX_INPUT_RATE_VERTEX };
        va[nv] = (VkVertexInputAttributeDescription){ loc, loc, f, 0 };
        nv++;
    }
    VkPipelineVertexInputStateCreateInfo vi = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    vi.vertexBindingDescriptionCount = nv;
    vi.pVertexBindingDescriptions = vb;
    vi.vertexAttributeDescriptionCount = nv;
    vi.pVertexAttributeDescriptions = va;

    VkPipelineInputAssemblyStateCreateInfo ia = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    static const VkPrimitiveTopology topo[] = { VK_PRIMITIVE_TOPOLOGY_POINT_LIST, VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
                                                VK_PRIMITIVE_TOPOLOGY_LINE_STRIP, VK_PRIMITIVE_TOPOLOGY_LINE_STRIP,
                                                VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST,
                                                VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP,
                                                VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN };
    ia.topology = key->topology < 7 ? topo[key->topology] : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineViewportDepthClipControlCreateInfoEXT dcc = {
        VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_DEPTH_CLIP_CONTROL_CREATE_INFO_EXT
    };
    dcc.negativeOneToOne = VK_TRUE;
    if (nwgl.depth_clip_control) {
        vp.pNext = &dcc;
    }

    VkPipelineRasterizationStateCreateInfo rs = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = key->polygon_line && nwgl.fill_non_solid ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
    rs.lineWidth = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = (VkSampleCountFlagBits)(key->samples ? key->samples : 1);

    VkPipelineDepthStencilStateCreateInfo ds = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable = key->depth_test;
    ds.depthWriteEnable = key->depth_write;
    ds.depthCompareOp = (VkCompareOp)key->depth_op;
    ds.stencilTestEnable = key->stencil_test;
    ds.front.failOp = nwgl_stencil_op(key->stencil_fail);
    ds.front.depthFailOp = nwgl_stencil_op(key->stencil_zfail);
    ds.front.passOp = nwgl_stencil_op(key->stencil_zpass);
    ds.front.compareOp = (VkCompareOp)key->stencil_op;
    ds.back = ds.front;

    VkPipelineColorBlendAttachmentState cba = { 0 };
    cba.blendEnable = key->blend;
    cba.srcColorBlendFactor = nwgl_blend_factor((int)nwgl_factor_table[key->blend_src_rgb]);
    cba.dstColorBlendFactor = nwgl_blend_factor((int)nwgl_factor_table[key->blend_dst_rgb]);
    cba.srcAlphaBlendFactor = nwgl_blend_factor((int)nwgl_factor_table[key->blend_src_a]);
    cba.dstAlphaBlendFactor = nwgl_blend_factor((int)nwgl_factor_table[key->blend_dst_a]);
    cba.colorBlendOp = nwgl_blend_op(key->blend_op_rgb);
    cba.alphaBlendOp = nwgl_blend_op(key->blend_op_a);
    cba.colorWriteMask = key->color_mask;
    VkPipelineColorBlendStateCreateInfo cb = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = key->color_format ? 1 : 0;
    cb.pAttachments = &cba;

    VkDynamicState dyn[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR,
                             VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
                             VK_DYNAMIC_STATE_STENCIL_REFERENCE };
    VkPipelineDynamicStateCreateInfo dy = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = sizeof(dyn) / sizeof(dyn[0]);
    dy.pDynamicStates = dyn;

    VkFormat color_format = (VkFormat)key->color_format;
    VkPipelineRenderingCreateInfo ri = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    ri.colorAttachmentCount = key->color_format ? 1 : 0;
    ri.pColorAttachmentFormats = &color_format;
    ri.depthAttachmentFormat = (VkFormat)key->depth_format;
    ri.stencilAttachmentFormat = (VkFormat)key->depth_format;

    VkGraphicsPipelineCreateInfo gi = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gi.pNext = &ri;
    gi.stageCount = 2;
    gi.pStages = stages;
    gi.pVertexInputState = &vi;
    gi.pInputAssemblyState = &ia;
    gi.pViewportState = &vp;
    gi.pRasterizationState = &rs;
    gi.pMultisampleState = &ms;
    gi.pDepthStencilState = &ds;
    gi.pColorBlendState = &cb;
    gi.pDynamicState = &dy;
    gi.layout = p->layout;
    VkPipeline pipe = VK_NULL_HANDLE;
    VkResult r = vkCreateGraphicsPipelines(nwgl.device, VK_NULL_HANDLE, 1, &gi, NULL, &pipe);
    if (r != VK_SUCCESS) {
        nwgl_set_error("vkCreateGraphicsPipelines failed (%d)", (int)r);
        return VK_NULL_HANDLE;
    }
    if (p->npipelines == p->cap_pipelines) {
        p->cap_pipelines = p->cap_pipelines ? p->cap_pipelines * 2 : 8;
        p->pipelines = realloc(p->pipelines, sizeof(*p->pipelines) * p->cap_pipelines);
    }
    p->pipelines[p->npipelines].key = *key;
    p->pipelines[p->npipelines].pipeline = pipe;
    p->npipelines++;
    return pipe;
}

/* ---- copies ---- */

/* A multisampled source resolves through an empty render pass instance with resolve attachments. */
static void nwgl_resolve(NwglTex *src_c, NwglTex *src_d, NwglTex *dst_c, NwglTex *dst_d)
{
    uint32_t w = src_c ? src_c->width : src_d->width, h = src_c ? src_c->height : src_d->height;
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingAttachmentInfo da = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    ri.renderArea.extent = (VkExtent2D){ w, h };
    ri.layerCount = 1;
    if (src_c && dst_c) {
        ca.imageView = src_c->attach;
        ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        bool integer;
        nwgl_vk_format(src_c->internal, NULL, NULL, &integer);
        ca.resolveMode = integer ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_AVERAGE_BIT;
        ca.resolveImageView = dst_c->attach;
        ca.resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
    }
    if (src_d && dst_d) {
        da.imageView = src_d->attach;
        da.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        da.resolveImageView = dst_d->attach;
        da.resolveImageLayout = VK_IMAGE_LAYOUT_GENERAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.pDepthAttachment = &da;
        ri.pStencilAttachment = &da;
    }
    nwgl_barrier();
    vkCmdBeginRendering(nwgl.cmd, &ri);
    vkCmdEndRendering(nwgl.cmd);
}

static void nwgl_copy_or_blit(NwglTex *src, NwglTex *dst, VkImageAspectFlags aspect, const int sr[4],
                              const int dr[4], bool linear)
{
    int sw = sr[2] - sr[0], sh = sr[3] - sr[1], dw = dr[2] - dr[0], dh = dr[3] - dr[1];
    nwgl_barrier();
    if (sw == dw && sh == dh && sw > 0 && sh > 0 && src->format == dst->format) {
        VkImageCopy c = { 0 };
        c.srcSubresource = (VkImageSubresourceLayers){ aspect, 0, 0, 1 };
        c.dstSubresource = c.srcSubresource;
        c.srcOffset = (VkOffset3D){ sr[0], sr[1], 0 };
        c.dstOffset = (VkOffset3D){ dr[0], dr[1], 0 };
        c.extent = (VkExtent3D){ (uint32_t)sw, (uint32_t)sh, 1 };
        vkCmdCopyImage(nwgl.cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        return;
    }
    VkImageBlit b = { 0 };
    b.srcSubresource = (VkImageSubresourceLayers){ aspect, 0, 0, 1 };
    b.dstSubresource = b.srcSubresource;
    b.srcOffsets[0] = (VkOffset3D){ sr[0], sr[1], 0 };
    b.srcOffsets[1] = (VkOffset3D){ sr[2], sr[3], 1 };
    b.dstOffsets[0] = (VkOffset3D){ dr[0], dr[1], 0 };
    b.dstOffsets[1] = (VkOffset3D){ dr[2], dr[3], 1 };
    bool depth = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
    vkCmdBlitImage(nwgl.cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, dst->image, VK_IMAGE_LAYOUT_GENERAL, 1, &b,
                   linear && !depth ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
}

static void nwgl_clamp_rect(const NwglTex *t, const int in[4], int out[4])
{
    for (int i = 0; i < 4; i++) {
        int lim = (i & 1) ? (int)t->height : (int)t->width;
        out[i] = in[i] < 0 ? 0 : in[i] > lim ? lim : in[i];
    }
}

void nwgl_blit(NwglTex *src_c, NwglTex *src_d, NwglTex *dst_c, NwglTex *dst_d, const int sr_in[4],
               const int dr_in[4], GLbitfield mask, bool linear)
{
    nwgl_end_rendering();
    bool color = (mask & GL_COLOR_BUFFER_BIT_) && src_c && dst_c && src_c->image && dst_c->image;
    bool depth = (mask & (GL_DEPTH_BUFFER_BIT_ | GL_STENCIL_BUFFER_BIT_)) && src_d && dst_d && src_d->image &&
                 dst_d->image;
    NwglTex *ref = color ? src_c : depth ? src_d : NULL;
    if (!ref) {
        return;
    }
    int sr[4], dr[4];
    nwgl_clamp_rect(ref, sr_in, sr);
    nwgl_clamp_rect(color ? dst_c : dst_d, dr_in, dr);
    if (ref->samples > 1) {
        nwgl_resolve(color ? src_c : NULL, depth ? src_d : NULL, color ? dst_c : NULL, depth ? dst_d : NULL);
        return;
    }
    if (color) {
        nwgl_copy_or_blit(src_c, dst_c, VK_IMAGE_ASPECT_COLOR_BIT, sr, dr, linear);
    }
    if (depth) {
        VkImageAspectFlags a = 0;
        if (mask & GL_DEPTH_BUFFER_BIT_) a |= VK_IMAGE_ASPECT_DEPTH_BIT;
        if (mask & GL_STENCIL_BUFFER_BIT_) a |= VK_IMAGE_ASPECT_STENCIL_BIT;
        nwgl_copy_or_blit(src_d, dst_d, a & src_d->aspect, sr, dr, false);
    }
}

void nwgl_read_image(NwglTex *t, int x, int y, int w, int h, void *out)
{
    if (!t || !t->image || w <= 0 || h <= 0) {
        return;
    }
    NwglTex *src = t;
    NwglTex resolved = { 0 };
    if (t->samples > 1) {
        nwgl_end_rendering();
        nwgl_tex_storage(&resolved, t->internal, t->width, t->height, 1, 1, false);
        nwgl_resolve(t, NULL, &resolved, NULL);
        src = &resolved;
    }
    uint32_t bpp;
    nwgl_vk_format(src->internal, NULL, &bpp, NULL);
    NwglSpan s = nwgl_ring_alloc((VkDeviceSize)w * h * bpp, 16);
    nwgl_end_rendering();
    nwgl_barrier();
    VkBufferImageCopy c = { 0 };
    c.bufferOffset = s.offset;
    c.imageSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    c.imageOffset = (VkOffset3D){ x, y, 0 };
    c.imageExtent = (VkExtent3D){ (uint32_t)w, (uint32_t)h, 1 };
    vkCmdCopyImageToBuffer(nwgl.cmd, src->image, VK_IMAGE_LAYOUT_GENERAL, s.buffer, 1, &c);
    nwgl_barrier();
    nwgl_flush_wait();
    memcpy(out, s.map, (size_t)w * h * bpp);
    if (src == &resolved) {
        nwgl_tex_release(&resolved);
    }
}

/* ---- swap chain ---- */

static VkPresentModeKHR nwgl_present_mode(void)
{
    if (nwgl.swap_interval == 0) {
        for (uint32_t i = 0; i < nwgl.npresent_modes; i++) {
            if (nwgl.present_modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR) return VK_PRESENT_MODE_IMMEDIATE_KHR;
        }
        for (uint32_t i = 0; i < nwgl.npresent_modes; i++) {
            if (nwgl.present_modes[i] == VK_PRESENT_MODE_MAILBOX_KHR) return VK_PRESENT_MODE_MAILBOX_KHR;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

static void nwgl_swapchain_destroy(void)
{
    for (uint32_t i = 0; i < nwgl.nswap; i++) {
        vkDestroySemaphore(nwgl.device, nwgl.swap_done[i], NULL);
    }
    free(nwgl.swap_images);
    free(nwgl.swap_done);
    nwgl.swap_images = NULL;
    nwgl.swap_done = NULL;
    nwgl.nswap = 0;
}

static bool nwgl_swapchain_create(void)
{
    VkSurfaceCapabilitiesKHR caps;
    VKCHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(nwgl.gpu, nwgl.surface, &caps), "surface capabilities");
    uint32_t nf = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(nwgl.gpu, nwgl.surface, &nf, NULL);
    VkSurfaceFormatKHR formats[32];
    if (nf > 32) nf = 32;
    vkGetPhysicalDeviceSurfaceFormatsKHR(nwgl.gpu, nwgl.surface, &nf, formats);
    VkSurfaceFormatKHR chosen = formats[0];
    for (uint32_t i = 0; i < nf; i++) {
        if ((formats[i].format == VK_FORMAT_B8G8R8A8_UNORM || formats[i].format == VK_FORMAT_R8G8B8A8_UNORM) &&
            formats[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = formats[i];
            break;
        }
    }
    nwgl.npresent_modes = 8;
    vkGetPhysicalDeviceSurfacePresentModesKHR(nwgl.gpu, nwgl.surface, &nwgl.npresent_modes, nwgl.present_modes);

    VkExtent2D extent = caps.currentExtent;
    if (extent.width == UINT32_MAX) {
        extent.width = nwgl.fb_width;
        extent.height = nwgl.fb_height;
    }
    if (extent.width == 0 || extent.height == 0) {
        return true; /* minimised: no swap chain until it has a size */
    }
    uint32_t count = caps.minImageCount + 1;
    if (caps.maxImageCount && count > caps.maxImageCount) count = caps.maxImageCount;

    VkSwapchainCreateInfoKHR si = { VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
    si.surface = nwgl.surface;
    si.minImageCount = count;
    si.imageFormat = chosen.format;
    si.imageColorSpace = chosen.colorSpace;
    si.imageExtent = extent;
    si.imageArrayLayers = 1;
    si.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    si.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    si.preTransform = (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)
                          ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR
                          : caps.currentTransform;
    si.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha &
                                                            -caps.supportedCompositeAlpha);
    si.presentMode = nwgl_present_mode();
    si.clipped = VK_TRUE;
    si.oldSwapchain = nwgl.swapchain;
    VkSwapchainKHR sc;
    VKCHECK(vkCreateSwapchainKHR(nwgl.device, &si, NULL, &sc), "vkCreateSwapchainKHR");
    if (nwgl.swapchain) {
        vkDeviceWaitIdle(nwgl.device);
        vkDestroySwapchainKHR(nwgl.device, nwgl.swapchain, NULL);
    }
    nwgl_swapchain_destroy();
    nwgl.swapchain = sc;
    nwgl.swap_format = chosen.format;
    nwgl.swap_extent = extent;
    vkGetSwapchainImagesKHR(nwgl.device, sc, &nwgl.nswap, NULL);
    nwgl.swap_images = calloc(nwgl.nswap, sizeof(VkImage));
    nwgl.swap_done = calloc(nwgl.nswap, sizeof(VkSemaphore));
    vkGetSwapchainImagesKHR(nwgl.device, sc, &nwgl.nswap, nwgl.swap_images);
    VkSemaphoreCreateInfo semi = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < nwgl.nswap; i++) {
        vkCreateSemaphore(nwgl.device, &semi, NULL, &nwgl.swap_done[i]);
    }
    nwgl.swap_dirty = false;
    return true;
}

static bool nwgl_fb0_create(void)
{
    uint32_t w = nwgl.fb_width ? nwgl.fb_width : 1, h = nwgl.fb_height ? nwgl.fb_height : 1;
    if (!nwgl_tex_storage(&nwgl.fb0_color, GL_RGBA8_, w, h, 1, 1, false) ||
        !nwgl_tex_storage(&nwgl.fb0_depth, GL_DEPTH24_STENCIL8_, w, h, 1, 1, false)) {
        return false;
    }
    nwgl.fb0_color.min_filter = nwgl.fb0_color.mag_filter = GL_NEAREST_;
    if (nwgl.fb_samples > 1) {
        if (!nwgl_tex_storage(&nwgl.fb0_ms_color, GL_RGBA8_, w, h, 1, (uint32_t)nwgl.fb_samples, false) ||
            !nwgl_tex_storage(&nwgl.fb0_ms_depth, GL_DEPTH24_STENCIL8_, w, h, 1, (uint32_t)nwgl.fb_samples,
                              false)) {
            return false;
        }
    }
    /* Black, as a new window. */
    VkClearColorValue black = { { 0, 0, 0, 1 } };
    VkImageSubresourceRange r = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    nwgl_barrier();
    vkCmdClearColorImage(nwgl.cmd, nwgl.fb0_color.image, VK_IMAGE_LAYOUT_GENERAL, &black, 1, &r);
    return true;
}

void nwgl_resize(uint32_t width, uint32_t height)
{
    if (width == nwgl.fb_width && height == nwgl.fb_height) {
        return;
    }
    nwgl.fb_width = width;
    nwgl.fb_height = height;
    nwgl_end_rendering();
    nwgl_fb0_create();
    nwgl.swap_dirty = true;
}

void nwgl_size(uint32_t *width, uint32_t *height)
{
    *width = nwgl.fb_width;
    *height = nwgl.fb_height;
}

bool nwgl_set_swap_interval(int interval)
{
    interval = interval != 0;
    if (interval != nwgl.swap_interval) {
        nwgl.swap_interval = interval;
        nwgl.swap_dirty = true;
    }
    return interval == 1 || nwgl_present_mode() != VK_PRESENT_MODE_FIFO_KHR;
}

int nwgl_get_swap_interval(void)
{
    return nwgl.swap_interval;
}

bool nwgl_swap(void)
{
    NwglFrame *f = &nwgl.frames[nwgl.frame];
    nwgl_end_rendering();
    if (nwgl.fb_samples > 1) {
        nwgl_resolve(&nwgl.fb0_ms_color, NULL, &nwgl.fb0_color, NULL);
    }
    if (nwgl.swap_dirty) {
        vkDeviceWaitIdle(nwgl.device);
        nwgl_swapchain_create();
    }
    uint32_t index = UINT32_MAX;
    VkResult acq = VK_ERROR_OUT_OF_DATE_KHR;
    if (nwgl.swapchain) {
        acq = vkAcquireNextImageKHR(nwgl.device, nwgl.swapchain, UINT64_MAX, f->acquired, VK_NULL_HANDLE, &index);
    }
    bool present = acq == VK_SUCCESS || acq == VK_SUBOPTIMAL_KHR;
    if (present) {
        VkImage dst = nwgl.swap_images[index];
        VkImageMemoryBarrier b = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = dst;
        b.subresourceRange = (VkImageSubresourceRange){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        nwgl_barrier();
        vkCmdPipelineBarrier(nwgl.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                             NULL, 0, NULL, 1, &b);
        VkClearColorValue black = { { 0, 0, 0, 1 } };
        vkCmdClearColorImage(nwgl.cmd, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1,
                             &b.subresourceRange);
        /* The default framebuffer's row 0 is the bottom of the screen. Scaled to fit when the sizes differ. */
        VkImageBlit bl = { 0 };
        bl.srcSubresource = (VkImageSubresourceLayers){ VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
        bl.dstSubresource = bl.srcSubresource;
        bl.srcOffsets[1] = (VkOffset3D){ (int)nwgl.fb_width, (int)nwgl.fb_height, 1 };
        bl.dstOffsets[0] = (VkOffset3D){ 0, (int)nwgl.swap_extent.height, 0 };
        bl.dstOffsets[1] = (VkOffset3D){ (int)nwgl.swap_extent.width, 0, 1 };
        VkMemoryBarrier mb = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
        mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(nwgl.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0,
                             NULL, 0, NULL);
        vkCmdBlitImage(nwgl.cmd, nwgl.fb0_color.image, VK_IMAGE_LAYOUT_GENERAL, dst,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl,
                       (nwgl.fb_width == nwgl.swap_extent.width && nwgl.fb_height == nwgl.swap_extent.height)
                           ? VK_FILTER_NEAREST
                           : VK_FILTER_LINEAR);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = 0;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(nwgl.cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0,
                             NULL, 0, NULL, 1, &b);
    }
    vkEndCommandBuffer(nwgl.cmd);
    VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkSubmitInfo si = { VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.commandBufferCount = 1;
    si.pCommandBuffers = &nwgl.cmd;
    if (present) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f->acquired;
        si.pWaitDstStageMask = &wait_stage;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &nwgl.swap_done[index];
    }
    VkResult r = vkQueueSubmit(nwgl.queue, 1, &si, f->fence);
    f->submitted = r == VK_SUCCESS;
    if (present && r == VK_SUCCESS) {
        VkPresentInfoKHR pi = { VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &nwgl.swap_done[index];
        pi.swapchainCount = 1;
        pi.pSwapchains = &nwgl.swapchain;
        pi.pImageIndices = &index;
        VkResult pr = vkQueuePresentKHR(nwgl.queue, &pi);
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR) {
            nwgl.swap_dirty = true;
        }
    } else if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        nwgl.swap_dirty = true;
    }
    nwgl.frame = (nwgl.frame + 1) % NWGL_FRAMES;
    nwgl_frame_start();
    return r == VK_SUCCESS;
}

/* ---- setup ---- */

static VKAPI_ATTR VkBool32 VKAPI_CALL nwgl_debug_cb(VkDebugUtilsMessageSeverityFlagBitsEXT severity,
                                                    VkDebugUtilsMessageTypeFlagsEXT types,
                                                    const VkDebugUtilsMessengerCallbackDataEXT *data, void *user)
{
    (void)types;
    (void)user;
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        nwgl_log("vulkan: %s", data->pMessage);
    }
    return VK_FALSE;
}

static bool nwgl_has_ext(const VkExtensionProperties *e, uint32_t n, const char *name)
{
    for (uint32_t i = 0; i < n; i++) {
        if (strcmp(e[i].extensionName, name) == 0) return true;
    }
    return false;
}

static bool nwgl_instance(void)
{
    if (nwgl.platform.get_instance_proc_addr) {
        volkInitializeCustom(nwgl.platform.get_instance_proc_addr);
    } else if (volkInitialize() != VK_SUCCESS) {
        nwgl_set_error("no Vulkan loader");
        return false;
    }
    const char *exts[16];
    uint32_t n = 0;
    exts[n++] = VK_KHR_SURFACE_EXTENSION_NAME;
    for (uint32_t i = 0; i < nwgl.platform.instance_extension_count && n < 14; i++) {
        if (strcmp(nwgl.platform.instance_extensions[i], VK_KHR_SURFACE_EXTENSION_NAME) != 0) {
            exts[n++] = nwgl.platform.instance_extensions[i];
        }
    }
    const char *layers[1];
    uint32_t nl = 0;
    if (nwgl.platform.debug) {
        uint32_t ne = 0;
        vkEnumerateInstanceExtensionProperties(NULL, &ne, NULL);
        VkExtensionProperties *ie = calloc(ne ? ne : 1, sizeof(*ie));
        vkEnumerateInstanceExtensionProperties(NULL, &ne, ie);
        if (nwgl_has_ext(ie, ne, VK_EXT_DEBUG_UTILS_EXTENSION_NAME)) {
            exts[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
        }
        free(ie);
        uint32_t nlp = 0;
        vkEnumerateInstanceLayerProperties(&nlp, NULL);
        VkLayerProperties *lp = calloc(nlp ? nlp : 1, sizeof(*lp));
        vkEnumerateInstanceLayerProperties(&nlp, lp);
        for (uint32_t i = 0; i < nlp; i++) {
            if (strcmp(lp[i].layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                layers[nl++] = "VK_LAYER_KHRONOS_validation";
            }
        }
        free(lp);
    }
    VkApplicationInfo app = { VK_STRUCTURE_TYPE_APPLICATION_INFO };
    app.pApplicationName = "NuWorld";
    app.pEngineName = "nwgl";
    app.apiVersion = VK_API_VERSION_1_3;
    VkInstanceCreateInfo ii = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
    ii.pApplicationInfo = &app;
    ii.enabledExtensionCount = n;
    ii.ppEnabledExtensionNames = exts;
    ii.enabledLayerCount = nl;
    ii.ppEnabledLayerNames = layers;
    VKCHECK(vkCreateInstance(&ii, NULL, &nwgl.instance), "vkCreateInstance");
    volkLoadInstance(nwgl.instance);
    if (nwgl.platform.debug && vkCreateDebugUtilsMessengerEXT) {
        VkDebugUtilsMessengerCreateInfoEXT di = { VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT };
        di.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        di.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        di.pfnUserCallback = nwgl_debug_cb;
        vkCreateDebugUtilsMessengerEXT(nwgl.instance, &di, NULL, &nwgl.messenger);
    }
    return true;
}

static bool nwgl_device(void)
{
    uint32_t ngpu = 0;
    vkEnumeratePhysicalDevices(nwgl.instance, &ngpu, NULL);
    if (!ngpu) {
        nwgl_set_error("no Vulkan device");
        return false;
    }
    VkPhysicalDevice gpus[8];
    if (ngpu > 8) ngpu = 8;
    vkEnumeratePhysicalDevices(nwgl.instance, &ngpu, gpus);
    nwgl.gpu = gpus[0];
    for (uint32_t i = 0; i < ngpu; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(gpus[i], &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ||
            p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) {
            nwgl.gpu = gpus[i];
            break;
        }
    }
    vkGetPhysicalDeviceProperties(nwgl.gpu, &nwgl.props);
    if (VK_API_VERSION_MINOR(nwgl.props.apiVersion) < 3 && VK_API_VERSION_MAJOR(nwgl.props.apiVersion) == 1) {
        nwgl_set_error("%s has Vulkan %u.%u; NWGL needs 1.3", nwgl.props.deviceName,
                       VK_API_VERSION_MAJOR(nwgl.props.apiVersion), VK_API_VERSION_MINOR(nwgl.props.apiVersion));
        return false;
    }

    uint32_t w = nwgl.fb_width, h = nwgl.fb_height;
    if (!nwgl.platform.create_surface(nwgl.platform.user, nwgl.instance, nwgl.gpu, &nwgl.surface, &w, &h)) {
        nwgl_set_error("the platform made no surface");
        return false;
    }
    nwgl.fb_width = w;
    nwgl.fb_height = h;

    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(nwgl.gpu, &nq, NULL);
    VkQueueFamilyProperties qf[16];
    if (nq > 16) nq = 16;
    vkGetPhysicalDeviceQueueFamilyProperties(nwgl.gpu, &nq, qf);
    nwgl.queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < nq; i++) {
        VkBool32 present = VK_FALSE;
        vkGetPhysicalDeviceSurfaceSupportKHR(nwgl.gpu, i, nwgl.surface, &present);
        if ((qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
            nwgl.queue_family = i;
            break;
        }
    }
    if (nwgl.queue_family == UINT32_MAX) {
        nwgl_set_error("no queue draws and presents");
        return false;
    }

    uint32_t ne = 0;
    vkEnumerateDeviceExtensionProperties(nwgl.gpu, NULL, &ne, NULL);
    VkExtensionProperties *de = calloc(ne ? ne : 1, sizeof(*de));
    vkEnumerateDeviceExtensionProperties(nwgl.gpu, NULL, &ne, de);
    const char *exts[8];
    uint32_t n = 0;
    exts[n++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    if (!nwgl_has_ext(de, ne, VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME)) {
        free(de);
        nwgl_set_error("%s lacks VK_KHR_push_descriptor", nwgl.props.deviceName);
        return false;
    }
    exts[n++] = VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME;
    nwgl.depth_clip_control = nwgl_has_ext(de, ne, VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME);
    if (nwgl.depth_clip_control) {
        exts[n++] = VK_EXT_DEPTH_CLIP_CONTROL_EXTENSION_NAME;
    }
    free(de);

    VkPhysicalDeviceFeatures supported;
    vkGetPhysicalDeviceFeatures(nwgl.gpu, &supported);
    VkPhysicalDeviceDepthClipControlFeaturesEXT dcc = {
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_CLIP_CONTROL_FEATURES_EXT
    };
    dcc.depthClipControl = VK_TRUE;
    VkPhysicalDeviceVulkan13Features f13 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
    f13.dynamicRendering = VK_TRUE;
    f13.pNext = nwgl.depth_clip_control ? &dcc : NULL;
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2 };
    f2.pNext = &f13;
    nwgl.fill_non_solid = supported.fillModeNonSolid;
    f2.features.fillModeNonSolid = supported.fillModeNonSolid;
    float prio = 1.0f;
    VkDeviceQueueCreateInfo qi = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
    qi.queueFamilyIndex = nwgl.queue_family;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    VkDeviceCreateInfo di = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
    di.pNext = &f2;
    di.queueCreateInfoCount = 1;
    di.pQueueCreateInfos = &qi;
    di.enabledExtensionCount = n;
    di.ppEnabledExtensionNames = exts;
    VKCHECK(vkCreateDevice(nwgl.gpu, &di, NULL, &nwgl.device), "vkCreateDevice");
    volkLoadDevice(nwgl.device);
    vkGetDeviceQueue(nwgl.device, nwgl.queue_family, 0, &nwgl.queue);

    /* D24S8 where it can be drawn to and sampled, else D32S8 (AMD has no D24S8). */
    static const VkFormat depths[] = { VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT };
    nwgl.depth_format = VK_FORMAT_D32_SFLOAT_S8_UINT;
    for (int i = 0; i < 2; i++) {
        VkFormatProperties fp;
        vkGetPhysicalDeviceFormatProperties(nwgl.gpu, depths[i], &fp);
        VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((fp.optimalTilingFeatures & need) == need) {
            nwgl.depth_format = depths[i];
            break;
        }
    }

    VmaVulkanFunctions vf = { 0 };
    vf.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vf.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    VmaAllocatorCreateInfo ai = { 0 };
    ai.vulkanApiVersion = VK_API_VERSION_1_3;
    ai.physicalDevice = nwgl.gpu;
    ai.device = nwgl.device;
    ai.instance = nwgl.instance;
    ai.pVulkanFunctions = &vf;
    VKCHECK(vmaCreateAllocator(&ai, &nwgl.vma), "vmaCreateAllocator");

    for (int i = 0; i < NWGL_FRAMES; i++) {
        NwglFrame *f = &nwgl.frames[i];
        VkCommandPoolCreateInfo pi = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
        pi.queueFamilyIndex = nwgl.queue_family;
        pi.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
        VKCHECK(vkCreateCommandPool(nwgl.device, &pi, NULL, &f->pool), "vkCreateCommandPool");
        VkFenceCreateInfo fi = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
        VKCHECK(vkCreateFence(nwgl.device, &fi, NULL, &f->fence), "vkCreateFence");
        VkSemaphoreCreateInfo si = { VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
        VKCHECK(vkCreateSemaphore(nwgl.device, &si, NULL, &f->acquired), "vkCreateSemaphore");
    }
    nwgl_log("%s, Vulkan %u.%u, %s depth", nwgl.props.deviceName, VK_API_VERSION_MAJOR(nwgl.props.apiVersion),
             VK_API_VERSION_MINOR(nwgl.props.apiVersion),
             nwgl.depth_format == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8");
    return true;
}

static bool nwgl_constants(void)
{
    VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = 64;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
    VmaAllocationCreateInfo ai = { 0 };
    ai.usage = VMA_MEMORY_USAGE_AUTO;
    ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
    VmaAllocationInfo info;
    VKCHECK(vmaCreateBuffer(nwgl.vma, &bi, &ai, &nwgl.const_attrib.buffer, &nwgl.const_alloc, &info),
            "constant buffer");
    nwgl.const_attrib.map = info.pMappedData;
    nwgl.const_attrib.size = 64;
    float fone[4] = { 0, 0, 0, 1 };
    uint32_t uone[4] = { 0, 0, 0, 1 };
    memcpy(nwgl.const_attrib.map, fone, 16);
    memcpy(nwgl.const_attrib.map + 16, uone, 16);
    memset(nwgl.const_attrib.map + 32, 0, 32);

    uint8_t white[4] = { 255, 255, 255, 255 };
    uint8_t zero[4] = { 0, 0, 0, 0 };
    nwgl.dummy_float.min_filter = nwgl.dummy_float.mag_filter = GL_NEAREST_;
    nwgl.dummy_uint.min_filter = nwgl.dummy_uint.mag_filter = GL_NEAREST_;
    if (!nwgl_tex_storage(&nwgl.dummy_float, GL_RGBA8_, 1, 1, 1, 1, false) ||
        !nwgl_tex_storage(&nwgl.dummy_uint, GL_RGBA8UI_, 1, 1, 1, 1, false)) {
        return false;
    }
    nwgl.s.unpack_alignment = 4;
    nwgl_tex_upload(&nwgl.dummy_float, 0, 0, 0, 1, 1, white, GL_RGBA_, GL_UNSIGNED_BYTE_);
    nwgl_tex_upload(&nwgl.dummy_uint, 0, 0, 0, 1, 1, zero, GL_RGBA_INTEGER_, GL_UNSIGNED_BYTE_);
    nwgl_buffer_data(&nwgl.dummy_texel, 64, NULL, 0);
    memset(nwgl.dummy_texel.span.map, 0, 64);
    return true;
}

bool nwgl_create(const NwglPlatform *platform)
{
    memset(&nwgl, 0, sizeof(nwgl));
    nwgl.platform = *platform;
    nwgl.fb_width = platform->width;
    nwgl.fb_height = platform->height;
    nwgl.fb_samples = platform->samples > 1 ? platform->samples : 1;
    nwgl.swap_interval = 1;
    if (!nwgl_instance() || !nwgl_device()) {
        return false;
    }
    nwgl_frame_start();
    nwgl_gl_init();
    if (!nwgl_fb0_create() || !nwgl_constants() || !nwgl_swapchain_create() || !nwgl_internal_programs()) {
        return false;
    }
    return true;
}

void nwgl_destroy(void)
{
    if (!nwgl.device) {
        return;
    }
    vkDeviceWaitIdle(nwgl.device);
    nwgl_gl_shutdown();
    nwgl_tex_release(&nwgl.fb0_color);
    nwgl_tex_release(&nwgl.fb0_depth);
    nwgl_tex_release(&nwgl.fb0_ms_color);
    nwgl_tex_release(&nwgl.fb0_ms_depth);
    nwgl_tex_release(&nwgl.dummy_float);
    nwgl_tex_release(&nwgl.dummy_uint);
    nwgl_buffer_release(&nwgl.dummy_texel);
    for (int i = 0; i < NWGL_FRAMES; i++) {
        NwglFrame *f = &nwgl.frames[i];
        nwgl_free_deferred(f);
    }
    for (int i = 0; i < NWGL_FRAMES; i++) {
        NwglFrame *f = &nwgl.frames[i];
        for (int c = 0; c < f->nchunks; c++) {
            vmaDestroyBuffer(nwgl.vma, f->chunks[c].buffer, f->chunks[c].alloc);
        }
        free(f->chunks);
        free(f->deferred);
        free(f->views);
        free(f->cmds);
        vkDestroyCommandPool(nwgl.device, f->pool, NULL);
        vkDestroyFence(nwgl.device, f->fence, NULL);
        vkDestroySemaphore(nwgl.device, f->acquired, NULL);
    }
    vmaDestroyBuffer(nwgl.vma, nwgl.const_attrib.buffer, nwgl.const_alloc);
    for (int i = 0; i < nwgl.nsamplers; i++) {
        vkDestroySampler(nwgl.device, nwgl.samplers[i], NULL);
    }
    nwgl_swapchain_destroy();
    if (nwgl.swapchain) vkDestroySwapchainKHR(nwgl.device, nwgl.swapchain, NULL);
    vmaDestroyAllocator(nwgl.vma);
    vkDestroyDevice(nwgl.device, NULL);
    if (nwgl.surface) vkDestroySurfaceKHR(nwgl.instance, nwgl.surface, NULL);
    if (nwgl.messenger) vkDestroyDebugUtilsMessengerEXT(nwgl.instance, nwgl.messenger, NULL);
    vkDestroyInstance(nwgl.instance, NULL);
    memset(&nwgl, 0, sizeof(nwgl));
}
