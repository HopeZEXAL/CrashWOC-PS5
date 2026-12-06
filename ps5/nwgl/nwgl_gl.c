/* NWGL: the GL entry points. */
#include "nwgl_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GLAPI_ __attribute__((visibility("default")))

static char *nwgl_strdup(const char *s)
{
    size_t n = strlen(s ? s : "") + 1;
    char *d = malloc(n);
    if (d) memcpy(d, s ? s : "", n);
    return d;
}
#define strdup nwgl_strdup

/* ---- object names ---- */

#define NWGL_GROW(arr, count, need) \
    do { \
        if ((need) >= (count)) { \
            GLuint n_ = (count) ? (count) : 16; \
            while (n_ <= (need)) n_ *= 2; \
            arr = realloc(arr, sizeof(*(arr)) * n_); \
            memset(&(arr)[count], 0, sizeof(*(arr)) * (n_ - (count))); \
            count = n_; \
        } \
    } while (0)

static void nwgl_tex_defaults(NwglTex *t)
{
    memset(t, 0, sizeof(*t));
    t->used = true;
    t->min_filter = GL_NEAREST_MIPMAP_LINEAR_;
    t->mag_filter = GL_LINEAR_;
    t->wrap_s = t->wrap_t = GL_REPEAT_;
    t->max_level = 1000;
}

static NwglTex *nwgl_texture(GLuint name, bool create)
{
    if (name == 0) return NULL;
    if (name >= nwgl.ntextures) {
        if (!create) return NULL;
        NWGL_GROW(nwgl.textures, nwgl.ntextures, name);
    }
    NwglTex *t = &nwgl.textures[name];
    if (!t->used) {
        if (!create) return NULL;
        nwgl_tex_defaults(t);
    }
    return t;
}

static NwglTex *nwgl_rb(GLuint name, bool create)
{
    if (name == 0) return NULL;
    if (name >= nwgl.nrenderbuffers) {
        if (!create) return NULL;
        NWGL_GROW(nwgl.renderbuffers, nwgl.nrenderbuffers, name);
    }
    NwglTex *t = &nwgl.renderbuffers[name];
    if (!t->used) {
        if (!create) return NULL;
        nwgl_tex_defaults(t);
        t->renderbuffer = true;
        t->min_filter = t->mag_filter = GL_NEAREST_;
    }
    return t;
}

static NwglBuffer *nwgl_buffer(GLuint name, bool create)
{
    if (name == 0) return NULL;
    if (name >= nwgl.nbuffers) {
        if (!create) return NULL;
        NWGL_GROW(nwgl.buffers, nwgl.nbuffers, name);
    }
    NwglBuffer *b = &nwgl.buffers[name];
    if (!b->used) {
        if (!create) return NULL;
        memset(b, 0, sizeof(*b));
        b->used = true;
    }
    return b;
}

static NwglVao *nwgl_vao(GLuint name, bool create)
{
    if (name >= nwgl.nvaos) {
        if (!create) return NULL;
        NWGL_GROW(nwgl.vaos, nwgl.nvaos, name);
    }
    NwglVao *v = &nwgl.vaos[name];
    if (!v->used) {
        if (!create && name != 0) return NULL;
        memset(v, 0, sizeof(*v));
        v->used = true;
        for (int i = 0; i < NWGL_ATTRIBS; i++) {
            v->attribs[i].size = 4;
            v->attribs[i].type = GL_FLOAT_;
        }
    }
    return v;
}

static NwglFbo *nwgl_fbo(GLuint name, bool create)
{
    if (name == 0) return NULL;
    if (name >= nwgl.nfbos) {
        if (!create) return NULL;
        NWGL_GROW(nwgl.fbos, nwgl.nfbos, name);
    }
    NwglFbo *f = &nwgl.fbos[name];
    if (!f->used) {
        if (!create) return NULL;
        memset(f, 0, sizeof(*f));
        f->used = true;
    }
    return f;
}

/* Shaders and programs share one name space. */
static GLuint nwgl_object_name(uint8_t kind)
{
    GLuint name = 1;
    while (name < nwgl.nobjects && nwgl.object_kind[name]) name++;
    if (name >= nwgl.nobjects) {
        GLuint n = nwgl.nobjects ? nwgl.nobjects : 16;
        while (n <= name) n *= 2;
        nwgl.object_kind = realloc(nwgl.object_kind, n);
        nwgl.shaders = realloc(nwgl.shaders, sizeof(*nwgl.shaders) * n);
        nwgl.programs = realloc(nwgl.programs, sizeof(*nwgl.programs) * n);
        memset(nwgl.object_kind + nwgl.nobjects, 0, n - nwgl.nobjects);
        memset(nwgl.shaders + nwgl.nobjects, 0, sizeof(*nwgl.shaders) * (n - nwgl.nobjects));
        memset(nwgl.programs + nwgl.nobjects, 0, sizeof(*nwgl.programs) * (n - nwgl.nobjects));
        nwgl.nobjects = n;
        nwgl.nshaders = n;
    }
    nwgl.object_kind[name] = kind;
    return name;
}

static NwglShader *nwgl_shader(GLuint name)
{
    return name && name < nwgl.nobjects && nwgl.object_kind[name] == 1 ? &nwgl.shaders[name] : NULL;
}

static NwglProgram *nwgl_program(GLuint name)
{
    return name && name < nwgl.nobjects && nwgl.object_kind[name] == 2 ? &nwgl.programs[name] : NULL;
}

/* ---- the framebuffer being drawn ---- */

static NwglTex *nwgl_attachment_tex(const NwglAttachment *a)
{
    NwglTex *t = a->renderbuffer ? nwgl_rb(a->name, false) : nwgl_texture(a->name, false);
    return t && t->image ? t : NULL;
}

static void nwgl_targets(GLuint fbo, NwglTex **color, NwglTex **depth)
{
    if (fbo == 0) {
        bool ms = nwgl.fb_samples > 1;
        *color = ms ? &nwgl.fb0_ms_color : &nwgl.fb0_color;
        *depth = ms ? &nwgl.fb0_ms_depth : &nwgl.fb0_depth;
        return;
    }
    NwglFbo *f = nwgl_fbo(fbo, false);
    *color = f ? nwgl_attachment_tex(&f->color) : NULL;
    *depth = f ? nwgl_attachment_tex(&f->depth) : NULL;
    if (f && !*depth) {
        *depth = nwgl_attachment_tex(&f->stencil);
    }
}

/* Starts a render pass instance on the draw framebuffer unless one is going on it already. */
static bool nwgl_ensure_rendering(void)
{
    NwglTex *color, *depth;
    nwgl_targets(nwgl.s.draw_fbo, &color, &depth);
    if (!color && !depth) {
        return false;
    }
    if (nwgl.rendering && nwgl.rt_color == color && nwgl.rt_depth == depth && nwgl.rt_fbo == nwgl.s.draw_fbo &&
        (!color || nwgl.rt_color_gen == color->gen) && (!depth || nwgl.rt_depth_gen == depth->gen)) {
        return true;
    }
    nwgl_end_rendering();
    nwgl_barrier();
    uint32_t w = UINT32_MAX, h = UINT32_MAX;
    VkRenderingAttachmentInfo ca = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingAttachmentInfo da = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
    VkRenderingInfo ri = { VK_STRUCTURE_TYPE_RENDERING_INFO };
    if (color) {
        ca.imageView = color->attach;
        ca.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        w = color->width;
        h = color->height;
    }
    if (depth) {
        da.imageView = depth->attach;
        da.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.pDepthAttachment = &da;
        if (depth->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) {
            ri.pStencilAttachment = &da;
        }
        if (depth->width < w) w = depth->width;
        if (depth->height < h) h = depth->height;
        if (color && depth->samples != color->samples) {
            /* GL would call this framebuffer incomplete: draw to the colour alone. */
            ri.pDepthAttachment = ri.pStencilAttachment = NULL;
            depth = NULL;
            w = color->width;
            h = color->height;
        }
    }
    ri.renderArea.extent = (VkExtent2D){ w, h };
    ri.layerCount = 1;
    vkCmdBeginRendering(nwgl.cmd, &ri);
    nwgl.rendering = true;
    nwgl.rt_color = color;
    nwgl.rt_depth = depth;
    nwgl.rt_color_gen = color ? color->gen : 0;
    nwgl.rt_depth_gen = depth ? depth->gen : 0;
    nwgl.rt_fbo = nwgl.s.draw_fbo;
    nwgl.rt_width = w;
    nwgl.rt_height = h;
    nwgl.rt_samples = color ? color->samples : depth->samples;
    return true;
}

static VkRect2D nwgl_scissor_rect(void)
{
    VkRect2D r = { { 0, 0 }, { nwgl.rt_width, nwgl.rt_height } };
    if (nwgl.s.scissor_test) {
        int x0 = nwgl.s.scissor[0], y0 = nwgl.s.scissor[1];
        int x1 = x0 + nwgl.s.scissor[2], y1 = y0 + nwgl.s.scissor[3];
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > (int)nwgl.rt_width) x1 = (int)nwgl.rt_width;
        if (y1 > (int)nwgl.rt_height) y1 = (int)nwgl.rt_height;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
        r.offset = (VkOffset2D){ x0, y0 };
        r.extent = (VkExtent2D){ (uint32_t)(x1 - x0), (uint32_t)(y1 - y0) };
    }
    return r;
}

/* ---- draws ---- */

static VkCompareOp nwgl_compare(GLenum f)
{
    switch (f) {
    case GL_NEVER_: return VK_COMPARE_OP_NEVER;
    case GL_LESS_: return VK_COMPARE_OP_LESS;
    case GL_EQUAL_: return VK_COMPARE_OP_EQUAL;
    case GL_LEQUAL_: return VK_COMPARE_OP_LESS_OR_EQUAL;
    case GL_GREATER_: return VK_COMPARE_OP_GREATER;
    case GL_NOTEQUAL_: return VK_COMPARE_OP_NOT_EQUAL;
    case GL_GEQUAL_: return VK_COMPARE_OP_GREATER_OR_EQUAL;
    default: return VK_COMPARE_OP_ALWAYS;
    }
}

static uint8_t nwgl_stencil_code(GLenum op)
{
    switch (op) {
    case GL_ZERO_: return 1;
    case GL_REPLACE_: return 2;
    case GL_INCR_: return 3;
    case GL_DECR_: return 4;
    case GL_INVERT_: return 5;
    case GL_INCR_WRAP_: return 6;
    case GL_DECR_WRAP_: return 7;
    default: return 0;
    }
}

static uint8_t nwgl_blend_code(GLenum eq)
{
    switch (eq) {
    case GL_FUNC_SUBTRACT_: return 1;
    case GL_FUNC_REVERSE_SUBTRACT_: return 2;
    case GL_MIN_: return 3;
    case GL_MAX_: return 4;
    default: return 0;
    }
}

static VkFormat nwgl_attrib_format(const NwglAttrib *a, uint32_t *bytes)
{
    int n = a->size < 1 ? 1 : a->size > 4 ? 4 : a->size;
    static const VkFormat f32[] = { VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT,
                                    VK_FORMAT_R32G32B32A32_SFLOAT };
    static const VkFormat u8n[] = { VK_FORMAT_R8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8B8_UNORM,
                                    VK_FORMAT_R8G8B8A8_UNORM };
    static const VkFormat u8s[] = { VK_FORMAT_R8_USCALED, VK_FORMAT_R8G8_USCALED, VK_FORMAT_R8G8B8_USCALED,
                                    VK_FORMAT_R8G8B8A8_USCALED };
    static const VkFormat u8i[] = { VK_FORMAT_R8_UINT, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8B8_UINT,
                                    VK_FORMAT_R8G8B8A8_UINT };
    static const VkFormat s8n[] = { VK_FORMAT_R8_SNORM, VK_FORMAT_R8G8_SNORM, VK_FORMAT_R8G8B8_SNORM,
                                    VK_FORMAT_R8G8B8A8_SNORM };
    static const VkFormat s8s[] = { VK_FORMAT_R8_SSCALED, VK_FORMAT_R8G8_SSCALED, VK_FORMAT_R8G8B8_SSCALED,
                                    VK_FORMAT_R8G8B8A8_SSCALED };
    static const VkFormat s8i[] = { VK_FORMAT_R8_SINT, VK_FORMAT_R8G8_SINT, VK_FORMAT_R8G8B8_SINT,
                                    VK_FORMAT_R8G8B8A8_SINT };
    static const VkFormat u16n[] = { VK_FORMAT_R16_UNORM, VK_FORMAT_R16G16_UNORM, VK_FORMAT_R16G16B16_UNORM,
                                     VK_FORMAT_R16G16B16A16_UNORM };
    static const VkFormat u16s[] = { VK_FORMAT_R16_USCALED, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16G16B16_USCALED,
                                     VK_FORMAT_R16G16B16A16_USCALED };
    static const VkFormat u16i[] = { VK_FORMAT_R16_UINT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16B16_UINT,
                                     VK_FORMAT_R16G16B16A16_UINT };
    static const VkFormat s16n[] = { VK_FORMAT_R16_SNORM, VK_FORMAT_R16G16_SNORM, VK_FORMAT_R16G16B16_SNORM,
                                     VK_FORMAT_R16G16B16A16_SNORM };
    static const VkFormat s16s[] = { VK_FORMAT_R16_SSCALED, VK_FORMAT_R16G16_SSCALED, VK_FORMAT_R16G16B16_SSCALED,
                                     VK_FORMAT_R16G16B16A16_SSCALED };
    static const VkFormat s16i[] = { VK_FORMAT_R16_SINT, VK_FORMAT_R16G16_SINT, VK_FORMAT_R16G16B16_SINT,
                                     VK_FORMAT_R16G16B16A16_SINT };
    static const VkFormat u32i[] = { VK_FORMAT_R32_UINT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32B32_UINT,
                                     VK_FORMAT_R32G32B32A32_UINT };
    static const VkFormat s32i[] = { VK_FORMAT_R32_SINT, VK_FORMAT_R32G32_SINT, VK_FORMAT_R32G32B32_SINT,
                                     VK_FORMAT_R32G32B32A32_SINT };
    uint32_t size;
    const VkFormat *t;
    switch (a->type) {
    case GL_UNSIGNED_BYTE_:
        size = 1;
        t = a->integer ? u8i : a->normalized ? u8n : u8s;
        break;
    case GL_BYTE_:
        size = 1;
        t = a->integer ? s8i : a->normalized ? s8n : s8s;
        break;
    case GL_UNSIGNED_SHORT_:
        size = 2;
        t = a->integer ? u16i : a->normalized ? u16n : u16s;
        break;
    case GL_SHORT_:
        size = 2;
        t = a->integer ? s16i : a->normalized ? s16n : s16s;
        break;
    case GL_UNSIGNED_INT_:
        size = 4;
        t = u32i;
        break;
    case GL_INT_:
        size = 4;
        t = s32i;
        break;
    default:
        size = 4;
        t = f32;
        break;
    }
    *bytes = size * (uint32_t)n;
    return t[n - 1];
}

static void nwgl_state_key(NwglProgram *p, GLenum mode, NwglVao *vao, NwglPipelineKey *k)
{
    memset(k, 0, sizeof(*k));
    k->topology = mode <= GL_TRIANGLE_FAN_ ? (uint8_t)mode : GL_TRIANGLES_;
    k->polygon_line = nwgl.s.polygon_mode == GL_LINE_;
    k->samples = (uint8_t)nwgl.rt_samples;
    NwglTex *color = nwgl.rt_color, *depth = nwgl.rt_depth;
    k->color_format = color ? (uint32_t)color->format : 0;
    k->depth_format = depth ? (uint32_t)depth->format : 0;
    bool integer = false;
    if (color) nwgl_vk_format(color->internal, NULL, NULL, &integer);
    k->blend = nwgl.s.blend && color && !integer;
    if (k->blend) {
        k->blend_src_rgb = nwgl_factor_code(nwgl.s.blend_src_rgb);
        k->blend_dst_rgb = nwgl_factor_code(nwgl.s.blend_dst_rgb);
        k->blend_src_a = nwgl_factor_code(nwgl.s.blend_src_a);
        k->blend_dst_a = nwgl_factor_code(nwgl.s.blend_dst_a);
        k->blend_op_rgb = nwgl_blend_code(nwgl.s.blend_eq_rgb);
        k->blend_op_a = nwgl_blend_code(nwgl.s.blend_eq_a);
    }
    k->color_mask = (uint8_t)((nwgl.s.color_mask[0] ? VK_COLOR_COMPONENT_R_BIT : 0) |
                              (nwgl.s.color_mask[1] ? VK_COLOR_COMPONENT_G_BIT : 0) |
                              (nwgl.s.color_mask[2] ? VK_COLOR_COMPONENT_B_BIT : 0) |
                              (nwgl.s.color_mask[3] ? VK_COLOR_COMPONENT_A_BIT : 0));
    k->depth_test = nwgl.s.depth_test && depth;
    k->depth_write = k->depth_test && nwgl.s.depth_mask;
    k->depth_op = k->depth_test ? (uint8_t)nwgl_compare(nwgl.s.depth_func) : 0;
    k->stencil_test = nwgl.s.stencil_test && depth && (depth->aspect & VK_IMAGE_ASPECT_STENCIL_BIT);
    if (k->stencil_test) {
        k->stencil_op = (uint8_t)nwgl_compare(nwgl.s.stencil_func);
        k->stencil_fail = nwgl_stencil_code(nwgl.s.stencil_fail);
        k->stencil_zfail = nwgl_stencil_code(nwgl.s.stencil_zfail);
        k->stencil_zpass = nwgl_stencil_code(nwgl.s.stencil_zpass);
    }
    for (int loc = 0; loc < NWGL_ATTRIBS; loc++) {
        if (!(p->info.attrib_mask & (1u << loc)) || !vao) {
            continue;
        }
        NwglAttrib *a = &vao->attribs[loc];
        if (!a->enabled || !nwgl_buffer(a->buffer, false)) {
            continue;
        }
        uint32_t bytes;
        k->attrib_format[loc] = (uint32_t)nwgl_attrib_format(a, &bytes);
        k->attrib_stride[loc] = (uint16_t)(a->stride ? (uint32_t)a->stride : bytes);
        if (a->divisor) {
            k->instance_mask |= (uint16_t)(1u << loc);
        }
    }
}

static bool nwgl_warned_stale;

static void nwgl_bind_vertex(NwglProgram *p, NwglVao *vao, const NwglPipelineKey *k)
{
    for (uint32_t loc = 0; loc < NWGL_ATTRIBS; loc++) {
        if (!(p->info.attrib_mask & (1u << loc))) {
            continue;
        }
        VkBuffer buf = nwgl.const_attrib.buffer;
        VkDeviceSize off = (p->info.attrib_int_mask & (1u << loc)) ? 16 : 0;
        if (k->attrib_format[loc]) {
            NwglAttrib *a = &vao->attribs[loc];
            NwglBuffer *b = nwgl_buffer(a->buffer, false);
            if (b && b->span.buffer) {
                if (!b->own && b->frame_written != nwgl.frame_count) {
                    if (!nwgl_warned_stale) {
                        nwgl_log("a stream buffer was drawn from in a later frame than it was filled");
                        nwgl_warned_stale = true;
                    }
                } else {
                    buf = b->span.buffer;
                    off = b->span.offset + a->offset;
                    b->used_serial = nwgl.draw_serial;
                }
            }
        }
        vkCmdBindVertexBuffers(nwgl.cmd, loc, 1, &buf, &off);
    }
}

/* Uniform block and textures, as push descriptors. */
static void nwgl_bind_resources(NwglProgram *p)
{
    VkWriteDescriptorSet writes[64];
    VkDescriptorBufferInfo ubo;
    VkDescriptorImageInfo images[64];
    VkBufferView views[64];
    uint32_t n = 0;
    if (p->info.block_size > 0) {
        if (p->block_dirty || p->block_frame != nwgl.frame_count || !p->block_span.buffer) {
            p->block_span = nwgl_ring_alloc((VkDeviceSize)p->info.block_size,
                                            nwgl.props.limits.minUniformBufferOffsetAlignment);
            if (p->block_span.map) {
                memcpy(p->block_span.map, p->block, (size_t)p->info.block_size);
            }
            p->block_dirty = false;
            p->block_frame = nwgl.frame_count;
        }
        ubo = (VkDescriptorBufferInfo){ p->block_span.buffer, p->block_span.offset, (VkDeviceSize)p->info.block_size };
        writes[n] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[n].dstBinding = 0;
        writes[n].descriptorCount = 1;
        writes[n].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writes[n].pBufferInfo = &ubo;
        n++;
    }
    for (int i = 0; i < p->info.nuniforms && n < 64; i++) {
        const NwglUniformInfo *u = &p->info.uniforms[i];
        if (u->sampler == NWGL_SAMPLER_NONE) {
            continue;
        }
        int unit = p->units[i];
        if (unit < 0 || unit >= NWGL_UNITS) unit = 0;
        writes[n] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        writes[n].dstBinding = (uint32_t)u->binding;
        writes[n].descriptorCount = 1;
        if (u->sampler == NWGL_SAMPLER_BUFFER) {
            NwglTex *t = nwgl_texture(nwgl.s.texbuf[unit], false);
            NwglBuffer *b = t ? nwgl_buffer(t->buffer, false) : NULL;
            VkFormat f = t && t->buffer_format == GL_R32F_ ? VK_FORMAT_R32_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT;
            VkBufferView v = VK_NULL_HANDLE;
            if (b && b->span.buffer && (b->own || b->frame_written == nwgl.frame_count)) {
                v = nwgl_buffer_view(b, f);
                b->used_serial = nwgl.draw_serial;
            }
            if (!v) {
                v = nwgl_buffer_view(&nwgl.dummy_texel, f);
            }
            views[n] = v;
            writes[n].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER;
            writes[n].pTexelBufferView = &views[n];
        } else {
            NwglTex *t = nwgl_texture(nwgl.s.tex2d[unit], false);
            bool want_uint = u->type == 0x8DD2 || u->type == 0x8DCA;
            if (!t || !t->image || !t->view || t->samples > 1 || t == nwgl.rt_color || t == nwgl.rt_depth) {
                t = want_uint ? &nwgl.dummy_uint : &nwgl.dummy_float;
            }
            images[n] = (VkDescriptorImageInfo){ nwgl_sampler(t), t->view, VK_IMAGE_LAYOUT_GENERAL };
            writes[n].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[n].pImageInfo = &images[n];
        }
        n++;
    }
    if (n) {
        vkCmdPushDescriptorSetKHR(nwgl.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p->layout, 0, n, writes);
    }
}

static bool nwgl_draw_setup(NwglProgram *p, NwglVao *vao, const NwglPipelineKey *key, const VkViewport *viewport,
                            VkRect2D scissor, uint32_t stencil_ref, uint32_t stencil_compare, uint32_t stencil_write)
{
    VkPipeline pipe = nwgl_pipeline(p, key);
    if (!pipe) {
        return false;
    }
    vkCmdBindPipeline(nwgl.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdSetViewport(nwgl.cmd, 0, 1, viewport);
    vkCmdSetScissor(nwgl.cmd, 0, 1, &scissor);
    vkCmdSetStencilReference(nwgl.cmd, VK_STENCIL_FACE_FRONT_AND_BACK, stencil_ref);
    vkCmdSetStencilCompareMask(nwgl.cmd, VK_STENCIL_FACE_FRONT_AND_BACK, stencil_compare);
    vkCmdSetStencilWriteMask(nwgl.cmd, VK_STENCIL_FACE_FRONT_AND_BACK, stencil_write);
    nwgl_bind_resources(p);
    nwgl_bind_vertex(p, vao, key);
    return true;
}

static bool nwgl_draw_prepare(NwglVao **out_vao, NwglProgram **out_p, GLenum mode)
{
    NwglProgram *p = nwgl_program(nwgl.s.program);
    if (!p || !p->linked) {
        return false;
    }
    NwglVao *vao = nwgl_vao(nwgl.s.vao, false);
    if (!nwgl_ensure_rendering()) {
        return false;
    }
    NwglPipelineKey key;
    nwgl_state_key(p, mode, vao, &key);
    VkViewport vp = { (float)nwgl.s.viewport[0], (float)nwgl.s.viewport[1], (float)nwgl.s.viewport[2],
                      (float)nwgl.s.viewport[3], 0.0f, 1.0f };
    if (vp.width <= 0) vp.width = 1;
    if (vp.height <= 0) vp.height = 1;
    VkRect2D sc = nwgl_scissor_rect();
    if (sc.extent.width == 0 || sc.extent.height == 0) {
        return false;
    }
    if (!nwgl_draw_setup(p, vao, &key, &vp, sc, (uint32_t)nwgl.s.stencil_ref & 0xFF,
                         nwgl.s.stencil_value_mask & 0xFF, nwgl.s.stencil_write_mask & 0xFF)) {
        return false;
    }
    *out_vao = vao;
    *out_p = p;
    nwgl.draw_serial++;
    return true;
}

GLAPI_ void glDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei instances)
{
    NwglVao *vao;
    NwglProgram *p;
    if (count <= 0 || instances <= 0 || !nwgl_draw_prepare(&vao, &p, mode)) {
        return;
    }
    vkCmdDraw(nwgl.cmd, (uint32_t)count, (uint32_t)instances, (uint32_t)first, 0);
}

GLAPI_ void glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
    glDrawArraysInstanced(mode, first, count, 1);
}

static void nwgl_draw_elements(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei instances,
                               GLint basevertex)
{
    NwglVao *vao;
    NwglProgram *p;
    if (count <= 0 || instances <= 0) {
        return;
    }
    NwglVao *v = nwgl_vao(nwgl.s.vao, false);
    NwglBuffer *eb = v ? nwgl_buffer(v->element_buffer, false) : NULL;
    if (!eb || !eb->span.buffer || (!eb->own && eb->frame_written != nwgl.frame_count)) {
        return; /* client-side indices are not core GL */
    }
    if (!nwgl_draw_prepare(&vao, &p, mode)) {
        return;
    }
    VkIndexType it = type == GL_UNSIGNED_SHORT_ ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
    if (type == GL_UNSIGNED_BYTE_) {
        /* Widened to 16 bits. */
        const uint8_t *src = eb->span.map + (uintptr_t)indices;
        NwglSpan s = nwgl_ring_alloc((VkDeviceSize)count * 2, 16);
        uint16_t *d = (uint16_t *)s.map;
        for (GLsizei i = 0; i < count; i++) d[i] = src[i];
        vkCmdBindIndexBuffer(nwgl.cmd, s.buffer, s.offset, VK_INDEX_TYPE_UINT16);
    } else {
        vkCmdBindIndexBuffer(nwgl.cmd, eb->span.buffer, eb->span.offset + (uintptr_t)indices, it);
    }
    eb->used_serial = nwgl.draw_serial;
    vkCmdDrawIndexed(nwgl.cmd, (uint32_t)count, (uint32_t)instances, 0, basevertex, 0);
}

GLAPI_ void glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices)
{
    nwgl_draw_elements(mode, count, type, indices, 1, 0);
}

GLAPI_ void glDrawElementsBaseVertex(GLenum mode, GLsizei count, GLenum type, const void *indices, GLint basevertex)
{
    nwgl_draw_elements(mode, count, type, indices, 1, basevertex);
}

GLAPI_ void glDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void *indices, GLsizei n)
{
    nwgl_draw_elements(mode, count, type, indices, n, 0);
}

/* ---- clears ---- */

static void nwgl_uniform_raw(NwglProgram *p, GLint loc, const void *data, size_t bytes);

GLAPI_ void glClear(GLbitfield mask)
{
    NwglTex *color, *depth;
    nwgl_targets(nwgl.s.draw_fbo, &color, &depth);
    bool any_color = nwgl.s.color_mask[0] || nwgl.s.color_mask[1] || nwgl.s.color_mask[2] || nwgl.s.color_mask[3];
    bool all_color = nwgl.s.color_mask[0] && nwgl.s.color_mask[1] && nwgl.s.color_mask[2] && nwgl.s.color_mask[3];
    bool c = (mask & GL_COLOR_BUFFER_BIT_) && color && any_color;
    bool d = (mask & GL_DEPTH_BUFFER_BIT_) && depth && nwgl.s.depth_mask;
    bool st = (mask & GL_STENCIL_BUFFER_BIT_) && depth && (depth->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) &&
              (nwgl.s.stencil_write_mask & 0xFF);
    if (!c && !d && !st) {
        return;
    }
    if (!nwgl_ensure_rendering()) {
        return;
    }
    if (nwgl.rt_color != color) c = false;
    if (nwgl.rt_depth != depth) d = st = false;
    VkRect2D rect = nwgl_scissor_rect();
    if (rect.extent.width == 0 || rect.extent.height == 0) {
        return;
    }
    bool partial_stencil = st && (nwgl.s.stencil_write_mask & 0xFF) != 0xFF;
    if ((!c || all_color) && !partial_stencil) {
        VkClearAttachment atts[2];
        uint32_t n = 0;
        if (c) {
            bool integer;
            nwgl_vk_format(color->internal, NULL, NULL, &integer);
            atts[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            atts[n].colorAttachment = 0;
            if (integer) {
                for (int i = 0; i < 4; i++) atts[n].clearValue.color.uint32[i] = (uint32_t)nwgl.s.clear_color[i];
            } else {
                memcpy(atts[n].clearValue.color.float32, nwgl.s.clear_color, sizeof(float) * 4);
            }
            n++;
        }
        if (d || st) {
            atts[n].aspectMask = (d ? VK_IMAGE_ASPECT_DEPTH_BIT : 0) | (st ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
            atts[n].colorAttachment = 0;
            atts[n].clearValue.depthStencil.depth = (float)nwgl.s.clear_depth;
            atts[n].clearValue.depthStencil.stencil = (uint32_t)nwgl.s.clear_stencil & 0xFF;
            n++;
        }
        VkClearRect cr = { rect, 0, 1 };
        vkCmdClearAttachments(nwgl.cmd, n, atts, 1, &cr);
        return;
    }
    /* Masked: a full-screen triangle writes the clear values through the masks. */
    NwglProgram *p = nwgl_program(nwgl.clear_program);
    NwglVao *vao = nwgl_vao(nwgl.clear_vao, false);
    float z = (float)(nwgl.s.clear_depth * 2.0 - 1.0);
    nwgl_uniform_raw(p, nwgl.clear_color_loc, nwgl.s.clear_color, sizeof(float) * 4);
    nwgl_uniform_raw(p, nwgl.clear_depth_loc, &z, sizeof(float));
    NwglPipelineKey key;
    memset(&key, 0, sizeof(key));
    key.topology = GL_TRIANGLES_;
    key.samples = (uint8_t)nwgl.rt_samples;
    key.color_format = nwgl.rt_color ? (uint32_t)nwgl.rt_color->format : 0;
    key.depth_format = nwgl.rt_depth ? (uint32_t)nwgl.rt_depth->format : 0;
    key.color_mask = c ? (uint8_t)((nwgl.s.color_mask[0] ? 1 : 0) | (nwgl.s.color_mask[1] ? 2 : 0) |
                                   (nwgl.s.color_mask[2] ? 4 : 0) | (nwgl.s.color_mask[3] ? 8 : 0))
                       : 0;
    key.depth_test = d;
    key.depth_write = d;
    key.depth_op = (uint8_t)VK_COMPARE_OP_ALWAYS;
    key.stencil_test = st;
    key.stencil_op = (uint8_t)VK_COMPARE_OP_ALWAYS;
    key.stencil_zpass = 2; /* replace */
    VkViewport vp = { 0, 0, (float)nwgl.rt_width, (float)nwgl.rt_height, 0.0f, 1.0f };
    if (nwgl_draw_setup(p, vao, &key, &vp, rect, (uint32_t)nwgl.s.clear_stencil & 0xFF, 0xFF,
                        nwgl.s.stencil_write_mask & 0xFF)) {
        vkCmdDraw(nwgl.cmd, 3, 1, 0, 0);
    }
}

GLAPI_ void glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
    nwgl.s.clear_color[0] = r;
    nwgl.s.clear_color[1] = g;
    nwgl.s.clear_color[2] = b;
    nwgl.s.clear_color[3] = a;
}

GLAPI_ void glClearDepth(GLdouble d) { nwgl.s.clear_depth = d; }
GLAPI_ void glClearDepthf(GLfloat d) { nwgl.s.clear_depth = d; }
GLAPI_ void glClearStencil(GLint s) { nwgl.s.clear_stencil = s; }

/* ---- state ---- */

GLAPI_ void glViewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
    nwgl.s.viewport[0] = x;
    nwgl.s.viewport[1] = y;
    nwgl.s.viewport[2] = w;
    nwgl.s.viewport[3] = h;
}

GLAPI_ void glScissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
    nwgl.s.scissor[0] = x;
    nwgl.s.scissor[1] = y;
    nwgl.s.scissor[2] = w;
    nwgl.s.scissor[3] = h;
}

static bool *nwgl_cap(GLenum cap)
{
    switch (cap) {
    case GL_DEPTH_TEST_: return &nwgl.s.depth_test;
    case GL_STENCIL_TEST_: return &nwgl.s.stencil_test;
    case GL_BLEND_: return &nwgl.s.blend;
    case GL_SCISSOR_TEST_: return &nwgl.s.scissor_test;
    case GL_CULL_FACE_: return &nwgl.s.cull;
    default: return NULL;
    }
}

GLAPI_ void glEnable(GLenum cap)
{
    bool *b = nwgl_cap(cap);
    if (b) *b = true;
}

GLAPI_ void glDisable(GLenum cap)
{
    bool *b = nwgl_cap(cap);
    if (b) *b = false;
}

GLAPI_ GLboolean glIsEnabled(GLenum cap)
{
    bool *b = nwgl_cap(cap);
    return b && *b;
}

GLAPI_ void glDepthFunc(GLenum f) { nwgl.s.depth_func = f; }
GLAPI_ void glDepthMask(GLboolean f) { nwgl.s.depth_mask = f != 0; }

GLAPI_ void glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a)
{
    nwgl.s.color_mask[0] = r != 0;
    nwgl.s.color_mask[1] = g != 0;
    nwgl.s.color_mask[2] = b != 0;
    nwgl.s.color_mask[3] = a != 0;
}

GLAPI_ void glStencilFunc(GLenum func, GLint ref, GLuint mask)
{
    nwgl.s.stencil_func = func;
    nwgl.s.stencil_ref = ref;
    nwgl.s.stencil_value_mask = mask;
}

GLAPI_ void glStencilOp(GLenum sfail, GLenum dpfail, GLenum dppass)
{
    nwgl.s.stencil_fail = sfail;
    nwgl.s.stencil_zfail = dpfail;
    nwgl.s.stencil_zpass = dppass;
}

GLAPI_ void glStencilMask(GLuint mask) { nwgl.s.stencil_write_mask = mask; }

GLAPI_ void glBlendFuncSeparate(GLenum srgb, GLenum drgb, GLenum sa, GLenum da)
{
    nwgl.s.blend_src_rgb = srgb;
    nwgl.s.blend_dst_rgb = drgb;
    nwgl.s.blend_src_a = sa;
    nwgl.s.blend_dst_a = da;
}

GLAPI_ void glBlendFunc(GLenum s, GLenum d) { glBlendFuncSeparate(s, d, s, d); }

GLAPI_ void glBlendEquationSeparate(GLenum rgb, GLenum a)
{
    nwgl.s.blend_eq_rgb = rgb;
    nwgl.s.blend_eq_a = a;
}

GLAPI_ void glBlendEquation(GLenum e) { glBlendEquationSeparate(e, e); }
GLAPI_ void glPolygonMode(GLenum face, GLenum mode) { (void)face; nwgl.s.polygon_mode = mode; }
GLAPI_ void glCullFace(GLenum mode) { (void)mode; }
GLAPI_ void glFrontFace(GLenum mode) { (void)mode; }

GLAPI_ void glPixelStorei(GLenum pname, GLint param)
{
    switch (pname) {
    case GL_UNPACK_ALIGNMENT_: nwgl.s.unpack_alignment = param; break;
    case GL_UNPACK_ROW_LENGTH_: nwgl.s.unpack_row_length = param; break;
    case GL_UNPACK_SKIP_ROWS_: nwgl.s.unpack_skip_rows = param; break;
    case GL_UNPACK_SKIP_PIXELS_: nwgl.s.unpack_skip_pixels = param; break;
    case GL_PACK_ALIGNMENT_: nwgl.s.pack_alignment = param; break;
    default: break;
    }
}

GLAPI_ GLenum glGetError(void)
{
    GLenum e = nwgl.error;
    nwgl.error = 0;
    return e;
}

GLAPI_ const GLubyte *glGetString(GLenum name)
{
    static char renderer[300];
    switch (name) {
    case GL_VENDOR_: return (const GLubyte *)"NuWorld";
    case GL_RENDERER_:
        snprintf(renderer, sizeof(renderer), "NWGL on %s", nwgl.props.deviceName);
        return (const GLubyte *)renderer;
    case GL_VERSION_: return (const GLubyte *)"3.3 (Core Profile) NWGL";
    case GL_SHADING_LANGUAGE_VERSION_: return (const GLubyte *)"3.30 NWGL";
    case GL_EXTENSIONS_: return (const GLubyte *)"";
    default: return NULL;
    }
}

GLAPI_ const GLubyte *glGetStringi(GLenum name, GLuint index)
{
    (void)name;
    (void)index;
    return (const GLubyte *)"";
}

GLAPI_ void glGetIntegerv(GLenum pname, GLint *v)
{
    switch (pname) {
    case GL_MAX_TEXTURE_SIZE_: *v = (GLint)nwgl.props.limits.maxImageDimension2D; break;
    case GL_MAX_SAMPLES_: {
        VkSampleCountFlags c = nwgl.props.limits.framebufferColorSampleCounts &
                               nwgl.props.limits.framebufferDepthSampleCounts;
        *v = (c & VK_SAMPLE_COUNT_8_BIT) ? 8 : (c & VK_SAMPLE_COUNT_4_BIT) ? 4 : (c & VK_SAMPLE_COUNT_2_BIT) ? 2 : 1;
        break;
    }
    case GL_SAMPLES_: *v = nwgl.s.draw_fbo == 0 && nwgl.fb_samples > 1 ? nwgl.fb_samples : 0; break;
    case GL_VIEWPORT_: memcpy(v, nwgl.s.viewport, sizeof(GLint) * 4); break;
    case GL_SCISSOR_BOX_: memcpy(v, nwgl.s.scissor, sizeof(GLint) * 4); break;
    case GL_MAJOR_VERSION_: *v = 3; break;
    case GL_MINOR_VERSION_: *v = 3; break;
    case GL_NUM_EXTENSIONS_: *v = 0; break;
    case GL_CONTEXT_PROFILE_MASK_: *v = 1; break;
    case GL_CURRENT_PROGRAM_: *v = (GLint)nwgl.s.program; break;
    case GL_ACTIVE_TEXTURE_: *v = (GLint)(GL_TEXTURE0_ + nwgl.s.active_unit); break;
    case GL_TEXTURE_BINDING_2D_: *v = (GLint)nwgl.s.tex2d[nwgl.s.active_unit]; break;
    case GL_SAMPLER_BINDING_: *v = 0; break;
    case GL_ARRAY_BUFFER_BINDING_: *v = (GLint)nwgl.s.array_buffer; break;
    case GL_ELEMENT_ARRAY_BUFFER_BINDING_: {
        NwglVao *vao = nwgl_vao(nwgl.s.vao, false);
        *v = vao ? (GLint)vao->element_buffer : 0;
        break;
    }
    case GL_VERTEX_ARRAY_BINDING_: *v = (GLint)nwgl.s.vao; break;
    case GL_FRAMEBUFFER_BINDING_: *v = (GLint)nwgl.s.draw_fbo; break;
    case GL_READ_FRAMEBUFFER_BINDING_: *v = (GLint)nwgl.s.read_fbo; break;
    case GL_RENDERBUFFER_BINDING_: *v = (GLint)nwgl.s.renderbuffer; break;
    case GL_POLYGON_MODE_: v[0] = v[1] = (GLint)nwgl.s.polygon_mode; break;
    case GL_BLEND_SRC_RGB_: *v = (GLint)nwgl.s.blend_src_rgb; break;
    case GL_BLEND_DST_RGB_: *v = (GLint)nwgl.s.blend_dst_rgb; break;
    case GL_BLEND_SRC_ALPHA_: *v = (GLint)nwgl.s.blend_src_a; break;
    case GL_BLEND_DST_ALPHA_: *v = (GLint)nwgl.s.blend_dst_a; break;
    case GL_BLEND_EQUATION_RGB_: *v = (GLint)nwgl.s.blend_eq_rgb; break;
    case GL_BLEND_EQUATION_ALPHA_: *v = (GLint)nwgl.s.blend_eq_a; break;
    case GL_DEPTH_FUNC_: *v = (GLint)nwgl.s.depth_func; break;
    case GL_DEPTH_WRITEMASK_: *v = nwgl.s.depth_mask; break;
    case GL_COLOR_WRITEMASK_:
        for (int i = 0; i < 4; i++) v[i] = nwgl.s.color_mask[i];
        break;
    case GL_MAX_TEXTURE_IMAGE_UNITS_:
    case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS_: *v = NWGL_UNITS; break;
    case GL_MAX_VERTEX_ATTRIBS_: *v = NWGL_ATTRIBS; break;
    case GL_MAX_TEXTURE_BUFFER_SIZE_: *v = (GLint)nwgl.props.limits.maxTexelBufferElements; break;
    case GL_MAX_UNIFORM_BLOCK_SIZE_: *v = (GLint)nwgl.props.limits.maxUniformBufferRange; break;
    case GL_UNPACK_ALIGNMENT_: *v = nwgl.s.unpack_alignment; break;
    case GL_UNPACK_ROW_LENGTH_: *v = nwgl.s.unpack_row_length; break;
    case GL_PACK_ALIGNMENT_: *v = nwgl.s.pack_alignment; break;
    case GL_CLIP_ORIGIN_: *v = GL_LOWER_LEFT_; break;
    default: *v = 0; break;
    }
}

GLAPI_ void glGetFloatv(GLenum pname, GLfloat *v)
{
    GLint i[4] = { 0 };
    glGetIntegerv(pname, i);
    v[0] = (GLfloat)i[0];
}

GLAPI_ void glGetBooleanv(GLenum pname, GLboolean *v)
{
    GLint i[4] = { 0 };
    glGetIntegerv(pname, i);
    v[0] = i[0] != 0;
}

GLAPI_ void glFlush(void) {}
GLAPI_ void glFinish(void) { nwgl_flush_wait(); }

/* ---- textures ---- */

GLAPI_ void glGenTextures(GLsizei n, GLuint *names)
{
    GLuint next = 1;
    for (GLsizei i = 0; i < n; i++) {
        while (next < nwgl.ntextures && nwgl.textures[next].used) next++;
        nwgl_texture(next, true);
        names[i] = next++;
    }
}

GLAPI_ void glDeleteTextures(GLsizei n, const GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) {
        NwglTex *t = nwgl_texture(names[i], false);
        if (!t) continue;
        nwgl_tex_release(t);
        t->used = false;
        for (int u = 0; u < NWGL_UNITS; u++) {
            if (nwgl.s.tex2d[u] == names[i]) nwgl.s.tex2d[u] = 0;
            if (nwgl.s.texbuf[u] == names[i]) nwgl.s.texbuf[u] = 0;
        }
    }
}

GLAPI_ void glActiveTexture(GLenum unit)
{
    GLuint u = unit - GL_TEXTURE0_;
    nwgl.s.active_unit = u < NWGL_UNITS ? u : 0;
}

GLAPI_ void glBindTexture(GLenum target, GLuint name)
{
    if (name) nwgl_texture(name, true);
    if (target == GL_TEXTURE_BUFFER_) {
        nwgl.s.texbuf[nwgl.s.active_unit] = name;
    } else {
        nwgl.s.tex2d[nwgl.s.active_unit] = name;
    }
}

static NwglTex *nwgl_bound_tex(GLenum target)
{
    return nwgl_texture(target == GL_TEXTURE_BUFFER_ ? nwgl.s.texbuf[nwgl.s.active_unit]
                                                     : nwgl.s.tex2d[nwgl.s.active_unit],
                        false);
}

GLAPI_ void glTexParameteri(GLenum target, GLenum pname, GLint param)
{
    NwglTex *t = nwgl_bound_tex(target);
    if (!t) return;
    switch (pname) {
    case GL_TEXTURE_MIN_FILTER_: t->min_filter = (GLenum)param; break;
    case GL_TEXTURE_MAG_FILTER_: t->mag_filter = (GLenum)param; break;
    case GL_TEXTURE_WRAP_S_: t->wrap_s = (GLenum)param; break;
    case GL_TEXTURE_WRAP_T_: t->wrap_t = (GLenum)param; break;
    case GL_TEXTURE_MAX_LEVEL_:
        t->max_level = param;
        t->max_level_set = true;
        break;
    default: break;
    }
}

GLAPI_ void glTexParameterf(GLenum target, GLenum pname, GLfloat param)
{
    glTexParameteri(target, pname, (GLint)param);
}

GLAPI_ void glTexImage2D(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border,
                         GLenum format, GLenum type, const void *pixels)
{
    (void)border;
    NwglTex *t = nwgl_bound_tex(target);
    if (!t || level < 0 || w <= 0 || h <= 0) return;
    GLenum fmt = (GLenum)internal;
    if (fmt == GL_RGBA_ && format == GL_RGBA_INTEGER_) fmt = GL_RGBA8UI_;
    if (level == 0) {
        uint32_t levels = t->max_level_set ? (uint32_t)t->max_level + 1 : 1;
        if (t->image && t->internal == fmt && t->width == (uint32_t)w && t->height == (uint32_t)h &&
            t->levels >= levels) {
            levels = t->levels;
        }
        if (!nwgl_tex_storage(t, fmt, (uint32_t)w, (uint32_t)h, levels, 1, false)) return;
    } else {
        if (!t->image) {
            nwgl_tex_storage(t, fmt, (uint32_t)w << level, (uint32_t)h << level, (uint32_t)level + 1, 1, false);
        } else if ((uint32_t)level >= t->levels) {
            nwgl_tex_storage(t, t->internal, t->width, t->height, (uint32_t)level + 1, 1, true);
        }
        if ((uint32_t)level >= t->levels) return;
    }
    if (pixels) {
        nwgl_tex_upload(t, (uint32_t)level, 0, 0, (uint32_t)w, (uint32_t)h, pixels, format, type);
    }
}

GLAPI_ void glTexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format,
                            GLenum type, const void *pixels)
{
    NwglTex *t = nwgl_bound_tex(target);
    if (!t || !t->image || level < 0 || (uint32_t)level >= t->levels) return;
    nwgl_tex_upload(t, (uint32_t)level, x, y, (uint32_t)w, (uint32_t)h, pixels, format, type);
}

GLAPI_ void glGenerateMipmap(GLenum target)
{
    NwglTex *t = nwgl_bound_tex(target);
    if (t) nwgl_tex_mipmaps(t);
}

GLAPI_ void glTexBuffer(GLenum target, GLenum internal, GLuint buffer)
{
    (void)target;
    NwglTex *t = nwgl_texture(nwgl.s.texbuf[nwgl.s.active_unit], false);
    if (!t) return;
    t->buffer = buffer;
    t->buffer_format = internal;
}

/* ---- buffers ---- */

GLAPI_ void glGenBuffers(GLsizei n, GLuint *names)
{
    GLuint next = 1;
    for (GLsizei i = 0; i < n; i++) {
        while (next < nwgl.nbuffers && nwgl.buffers[next].used) next++;
        nwgl_buffer(next, true);
        names[i] = next++;
    }
}

GLAPI_ void glDeleteBuffers(GLsizei n, const GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) {
        NwglBuffer *b = nwgl_buffer(names[i], false);
        if (!b) continue;
        nwgl_buffer_release(b);
        b->used = false;
        if (nwgl.s.array_buffer == names[i]) nwgl.s.array_buffer = 0;
        for (GLuint v = 0; v < nwgl.nvaos; v++) {
            if (!nwgl.vaos[v].used) continue;
            if (nwgl.vaos[v].element_buffer == names[i]) nwgl.vaos[v].element_buffer = 0;
            for (int a = 0; a < NWGL_ATTRIBS; a++) {
                if (nwgl.vaos[v].attribs[a].buffer == names[i]) nwgl.vaos[v].attribs[a].buffer = 0;
            }
        }
    }
}

static GLuint *nwgl_buffer_target(GLenum target)
{
    static GLuint other;
    switch (target) {
    case GL_ARRAY_BUFFER_: return &nwgl.s.array_buffer;
    case GL_ELEMENT_ARRAY_BUFFER_: {
        NwglVao *v = nwgl_vao(nwgl.s.vao, true);
        return &v->element_buffer;
    }
    case GL_PIXEL_UNPACK_BUFFER_: return &nwgl.s.unpack_buffer;
    default: return &other; /* GL_TEXTURE_BUFFER and the rest: the name alone matters */
    }
}

static GLuint nwgl_texture_buffer_binding;

GLAPI_ void glBindBuffer(GLenum target, GLuint name)
{
    if (name) nwgl_buffer(name, true);
    if (target == GL_TEXTURE_BUFFER_) {
        nwgl_texture_buffer_binding = name;
        return;
    }
    *nwgl_buffer_target(target) = name;
}

static NwglBuffer *nwgl_bound_buffer(GLenum target)
{
    if (target == GL_TEXTURE_BUFFER_) return nwgl_buffer(nwgl_texture_buffer_binding, false);
    return nwgl_buffer(*nwgl_buffer_target(target), false);
}

GLAPI_ void glBufferData(GLenum target, GLsizeiptr size, const void *data, GLenum usage)
{
    NwglBuffer *b = nwgl_bound_buffer(target);
    if (b) nwgl_buffer_data(b, size, data, usage);
}

GLAPI_ void glBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void *data)
{
    NwglBuffer *b = nwgl_bound_buffer(target);
    if (b) nwgl_buffer_sub_data(b, offset, size, data);
}

/* ---- vertex arrays ---- */

GLAPI_ void glGenVertexArrays(GLsizei n, GLuint *names)
{
    GLuint next = 1;
    for (GLsizei i = 0; i < n; i++) {
        while (next < nwgl.nvaos && nwgl.vaos[next].used) next++;
        nwgl_vao(next, true);
        names[i] = next++;
    }
}

GLAPI_ void glDeleteVertexArrays(GLsizei n, const GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) {
        if (names[i] && names[i] < nwgl.nvaos) {
            nwgl.vaos[names[i]].used = false;
            if (nwgl.s.vao == names[i]) nwgl.s.vao = 0;
        }
    }
}

GLAPI_ void glBindVertexArray(GLuint name)
{
    nwgl_vao(name, true);
    nwgl.s.vao = name;
}

GLAPI_ void glEnableVertexAttribArray(GLuint i)
{
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    if (i < NWGL_ATTRIBS) v->attribs[i].enabled = true;
}

GLAPI_ void glDisableVertexAttribArray(GLuint i)
{
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    if (i < NWGL_ATTRIBS) v->attribs[i].enabled = false;
}

static void nwgl_attrib(GLuint i, GLint size, GLenum type, bool normalized, bool integer, GLsizei stride,
                        const void *ptr)
{
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    if (i >= NWGL_ATTRIBS) return;
    NwglAttrib *a = &v->attribs[i];
    a->size = size;
    a->type = type;
    a->normalized = normalized;
    a->integer = integer;
    a->stride = stride;
    a->offset = (uintptr_t)ptr;
    a->buffer = nwgl.s.array_buffer;
}

GLAPI_ void glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void *p)
{
    nwgl_attrib(i, size, type, norm != 0, false, stride, p);
}

GLAPI_ void glVertexAttribIPointer(GLuint i, GLint size, GLenum type, GLsizei stride, const void *p)
{
    nwgl_attrib(i, size, type, false, true, stride, p);
}

GLAPI_ void glVertexAttribDivisor(GLuint i, GLuint divisor)
{
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    if (i < NWGL_ATTRIBS) v->attribs[i].divisor = divisor;
}

GLAPI_ void glGetVertexAttribiv(GLuint i, GLenum pname, GLint *out)
{
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    if (i >= NWGL_ATTRIBS) return;
    NwglAttrib *a = &v->attribs[i];
    switch (pname) {
    case GL_VERTEX_ATTRIB_ARRAY_ENABLED_: *out = a->enabled; break;
    case GL_VERTEX_ATTRIB_ARRAY_SIZE_: *out = a->size; break;
    case GL_VERTEX_ATTRIB_ARRAY_STRIDE_: *out = a->stride; break;
    case GL_VERTEX_ATTRIB_ARRAY_TYPE_: *out = (GLint)a->type; break;
    case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED_: *out = a->normalized; break;
    case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING_: *out = (GLint)a->buffer; break;
    default: *out = 0; break;
    }
}

GLAPI_ void glGetVertexAttribPointerv(GLuint i, GLenum pname, void **out)
{
    (void)pname;
    NwglVao *v = nwgl_vao(nwgl.s.vao, true);
    *out = i < NWGL_ATTRIBS ? (void *)v->attribs[i].offset : NULL;
}

/* ---- shaders and programs ---- */

GLAPI_ GLuint glCreateShader(GLenum type)
{
    GLuint name = nwgl_object_name(1);
    NwglShader *s = &nwgl.shaders[name];
    memset(s, 0, sizeof(*s));
    s->used = true;
    s->type = type;
    return name;
}

GLAPI_ void glShaderSource(GLuint shader, GLsizei count, const GLchar *const *strings, const GLint *lengths)
{
    NwglShader *s = nwgl_shader(shader);
    if (!s) return;
    size_t total = 0;
    for (GLsizei i = 0; i < count; i++) {
        total += lengths && lengths[i] >= 0 ? (size_t)lengths[i] : strlen(strings[i]);
    }
    free(s->source);
    s->source = malloc(total + 1);
    size_t at = 0;
    for (GLsizei i = 0; i < count; i++) {
        size_t n = lengths && lengths[i] >= 0 ? (size_t)lengths[i] : strlen(strings[i]);
        memcpy(s->source + at, strings[i], n);
        at += n;
    }
    s->source[at] = 0;
}

GLAPI_ void glCompileShader(GLuint shader)
{
    NwglShader *s = nwgl_shader(shader);
    if (!s || !s->source) return;
    char log[4096];
    if (getenv("NWGL_DUMP")) {
        static int dumped;
        char path[256];
        snprintf(path, sizeof(path), "%s/shader%03d.%s", getenv("NWGL_DUMP"), dumped++,
                 s->type == GL_FRAGMENT_SHADER_ ? "frag" : "vert");
        FILE *f = fopen(path, "w");
        if (f) {
            fputs(s->source, f);
            fclose(f);
        }
    }
    s->compiled = nwgl_glsl_check(s->type == GL_FRAGMENT_SHADER_, s->source, log, sizeof(log)) != 0;
    free(s->log);
    s->log = strdup(log);
    if (!s->compiled) {
        nwgl_log("shader compile failed: %s", log);
    }
}

static void nwgl_info_log(const char *log, GLsizei size, GLsizei *length, GLchar *out)
{
    if (!log) log = "";
    GLsizei n = (GLsizei)strlen(log);
    if (size > 0) {
        if (n > size - 1) n = size - 1;
        memcpy(out, log, (size_t)n);
        out[n] = 0;
    } else {
        n = 0;
    }
    if (length) *length = n;
}

static void nwgl_shader_free(GLuint name)
{
    NwglShader *s = nwgl_shader(name);
    if (!s) return;
    free(s->source);
    free(s->log);
    memset(s, 0, sizeof(*s));
    nwgl.object_kind[name] = 0;
}

GLAPI_ void glGetShaderiv(GLuint shader, GLenum pname, GLint *v)
{
    NwglShader *s = nwgl_shader(shader);
    if (!s) { *v = 0; return; }
    switch (pname) {
    case GL_COMPILE_STATUS_: *v = s->compiled; break;
    case GL_INFO_LOG_LENGTH_: *v = s->log ? (GLint)strlen(s->log) + 1 : 0; break;
    case GL_SHADER_TYPE_: *v = (GLint)s->type; break;
    case GL_DELETE_STATUS_: *v = s->deleted; break;
    default: *v = 0; break;
    }
}

GLAPI_ void glGetShaderInfoLog(GLuint shader, GLsizei size, GLsizei *length, GLchar *log)
{
    NwglShader *s = nwgl_shader(shader);
    nwgl_info_log(s ? s->log : "", size, length, log);
}

GLAPI_ void glDeleteShader(GLuint shader)
{
    NwglShader *s = nwgl_shader(shader);
    if (!s) return;
    s->deleted = true;
    if (s->refs <= 0) nwgl_shader_free(shader);
}

GLAPI_ GLuint glCreateProgram(void)
{
    GLuint name = nwgl_object_name(2);
    NwglProgram *p = &nwgl.programs[name];
    memset(p, 0, sizeof(*p));
    p->used = true;
    return name;
}

GLAPI_ void glAttachShader(GLuint program, GLuint shader)
{
    NwglProgram *p = nwgl_program(program);
    NwglShader *s = nwgl_shader(shader);
    if (!p || !s || p->nshaders >= 4) return;
    p->shaders[p->nshaders++] = shader;
    s->refs++;
}

GLAPI_ void glDetachShader(GLuint program, GLuint shader)
{
    NwglProgram *p = nwgl_program(program);
    if (!p) return;
    for (int i = 0; i < p->nshaders; i++) {
        if (p->shaders[i] == shader) {
            p->shaders[i] = p->shaders[--p->nshaders];
            NwglShader *s = nwgl_shader(shader);
            if (s && --s->refs <= 0 && s->deleted) nwgl_shader_free(shader);
            return;
        }
    }
}

static void nwgl_program_clear(NwglProgram *p)
{
    if (p->linked) {
        nwgl_program_vk_release(p);
        nwgl_glsl_free(&p->info);
    }
    free(p->block);
    free(p->units);
    p->block = NULL;
    p->units = NULL;
    p->linked = false;
    memset(&p->block_span, 0, sizeof(p->block_span));
}

GLAPI_ void glLinkProgram(GLuint program)
{
    NwglProgram *p = nwgl_program(program);
    if (!p) return;
    const char *vs = NULL, *fs = NULL;
    for (int i = 0; i < p->nshaders; i++) {
        NwglShader *s = nwgl_shader(p->shaders[i]);
        if (!s) continue;
        if (s->type == GL_VERTEX_SHADER_) vs = s->source;
        if (s->type == GL_FRAGMENT_SHADER_) fs = s->source;
    }
    nwgl_program_clear(p);
    free(p->log);
    p->log = NULL;
    if (!vs || !fs) {
        p->log = strdup("a program needs a vertex and a fragment shader");
        return;
    }
    char log[4096];
    NwglProgramInfo info;
    if (!nwgl_glsl_link(vs, fs, &info, log, sizeof(log))) {
        p->log = strdup(log);
        nwgl_log("program link failed: %s", log);
        return;
    }
    p->info = info;
    p->block = calloc(1, info.block_size > 0 ? (size_t)info.block_size : 1);
    p->units = calloc((size_t)(info.nuniforms ? info.nuniforms : 1), sizeof(int));
    p->block_dirty = true;
    p->log = strdup(log);
    if (!nwgl_program_vk_create(p)) {
        free(p->log);
        p->log = strdup(nwgl.error_text);
        nwgl_glsl_free(&p->info);
        return;
    }
    p->linked = true;
}

GLAPI_ void glGetProgramiv(GLuint program, GLenum pname, GLint *v)
{
    NwglProgram *p = nwgl_program(program);
    if (!p) { *v = 0; return; }
    switch (pname) {
    case GL_LINK_STATUS_: *v = p->linked; break;
    case GL_INFO_LOG_LENGTH_: *v = p->log ? (GLint)strlen(p->log) + 1 : 0; break;
    case GL_DELETE_STATUS_: *v = 0; break;
    default: *v = 0; break;
    }
}

GLAPI_ void glGetProgramInfoLog(GLuint program, GLsizei size, GLsizei *length, GLchar *log)
{
    NwglProgram *p = nwgl_program(program);
    nwgl_info_log(p ? p->log : "", size, length, log);
}

GLAPI_ void glUseProgram(GLuint program)
{
    nwgl.s.program = program;
}

GLAPI_ GLboolean glIsProgram(GLuint program)
{
    return nwgl_program(program) != NULL;
}

GLAPI_ GLboolean glIsShader(GLuint shader)
{
    return nwgl_shader(shader) != NULL;
}

GLAPI_ void glDeleteProgram(GLuint program)
{
    NwglProgram *p = nwgl_program(program);
    if (!p) return;
    for (int i = 0; i < p->nshaders; i++) {
        NwglShader *s = nwgl_shader(p->shaders[i]);
        if (s && --s->refs <= 0 && s->deleted) nwgl_shader_free(p->shaders[i]);
    }
    nwgl_program_clear(p);
    free(p->log);
    memset(p, 0, sizeof(*p));
    nwgl.object_kind[program] = 0;
    if (nwgl.s.program == program) nwgl.s.program = 0;
}

GLAPI_ GLint glGetAttribLocation(GLuint program, const GLchar *name)
{
    NwglProgram *p = nwgl_program(program);
    if (!p || !p->linked) return -1;
    for (int i = 0; i < p->info.nattribs; i++) {
        if (strcmp(p->info.attrib_names[i], name) == 0) return p->info.attrib_locations[i];
    }
    return -1;
}

GLAPI_ void glBindAttribLocation(GLuint program, GLuint index, const GLchar *name)
{
    (void)program;
    (void)index;
    (void)name;
}

/* Locations: (uniform index + 1) << 12 | array element. */
GLAPI_ GLint glGetUniformLocation(GLuint program, const GLchar *name)
{
    NwglProgram *p = nwgl_program(program);
    if (!p || !p->linked || !name) return -1;
    char base[64];
    int element = 0;
    const char *br = strchr(name, '[');
    size_t n = br ? (size_t)(br - name) : strlen(name);
    if (n >= sizeof(base)) return -1;
    memcpy(base, name, n);
    base[n] = 0;
    if (br) element = atoi(br + 1);
    for (int i = 0; i < p->info.nuniforms; i++) {
        if (strcmp(p->info.uniforms[i].name, base) == 0) {
            if (element < 0 || element >= p->info.uniforms[i].count) return -1;
            return ((i + 1) << 12) | element;
        }
    }
    return -1;
}

static NwglUniformInfo *nwgl_uniform_at(NwglProgram *p, GLint loc, int *index, int *element)
{
    if (!p || !p->linked || loc < 0) return NULL;
    int i = (loc >> 12) - 1, e = loc & 0xFFF;
    if (i < 0 || i >= p->info.nuniforms) return NULL;
    *index = i;
    *element = e;
    return &p->info.uniforms[i];
}

static void nwgl_uniform_raw(NwglProgram *p, GLint loc, const void *data, size_t bytes)
{
    int i, e;
    NwglUniformInfo *u = nwgl_uniform_at(p, loc, &i, &e);
    if (!u || u->offset < 0) return;
    size_t at = (size_t)u->offset + (size_t)e * (size_t)u->array_stride;
    if (at + bytes > (size_t)p->info.block_size) bytes = (size_t)p->info.block_size - at;
    memcpy(p->block + at, data, bytes);
    p->block_dirty = true;
}

/* count elements of `comps` 4-byte values each. */
static void nwgl_uniform(GLint loc, GLsizei count, int comps, const void *data)
{
    NwglProgram *p = nwgl_program(nwgl.s.program);
    int i, e;
    NwglUniformInfo *u = nwgl_uniform_at(p, loc, &i, &e);
    if (!u) return;
    if (u->sampler != NWGL_SAMPLER_NONE) {
        p->units[i] = *(const GLint *)data;
        return;
    }
    const uint8_t *src = data;
    for (GLsizei k = 0; k < count && e + k < u->count; k++) {
        size_t stride = u->array_stride ? (size_t)u->array_stride : 16;
        size_t at = (size_t)u->offset + (size_t)(e + k) * stride;
        size_t bytes = (size_t)comps * 4;
        if (at + bytes > (size_t)p->info.block_size) break;
        memcpy(p->block + at, src + (size_t)k * bytes, bytes);
    }
    p->block_dirty = true;
}

GLAPI_ void glUniform1i(GLint l, GLint a) { nwgl_uniform(l, 1, 1, &a); }
GLAPI_ void glUniform2i(GLint l, GLint a, GLint b) { GLint v[2] = { a, b }; nwgl_uniform(l, 1, 2, v); }
GLAPI_ void glUniform3i(GLint l, GLint a, GLint b, GLint c) { GLint v[3] = { a, b, c }; nwgl_uniform(l, 1, 3, v); }
GLAPI_ void glUniform4i(GLint l, GLint a, GLint b, GLint c, GLint d)
{
    GLint v[4] = { a, b, c, d };
    nwgl_uniform(l, 1, 4, v);
}
GLAPI_ void glUniform1ui(GLint l, GLuint a) { nwgl_uniform(l, 1, 1, &a); }
GLAPI_ void glUniform2ui(GLint l, GLuint a, GLuint b) { GLuint v[2] = { a, b }; nwgl_uniform(l, 1, 2, v); }
GLAPI_ void glUniform3ui(GLint l, GLuint a, GLuint b, GLuint c)
{
    GLuint v[3] = { a, b, c };
    nwgl_uniform(l, 1, 3, v);
}
GLAPI_ void glUniform4ui(GLint l, GLuint a, GLuint b, GLuint c, GLuint d)
{
    GLuint v[4] = { a, b, c, d };
    nwgl_uniform(l, 1, 4, v);
}
GLAPI_ void glUniform1f(GLint l, GLfloat a) { nwgl_uniform(l, 1, 1, &a); }
GLAPI_ void glUniform2f(GLint l, GLfloat a, GLfloat b) { GLfloat v[2] = { a, b }; nwgl_uniform(l, 1, 2, v); }
GLAPI_ void glUniform3f(GLint l, GLfloat a, GLfloat b, GLfloat c)
{
    GLfloat v[3] = { a, b, c };
    nwgl_uniform(l, 1, 3, v);
}
GLAPI_ void glUniform4f(GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d)
{
    GLfloat v[4] = { a, b, c, d };
    nwgl_uniform(l, 1, 4, v);
}
GLAPI_ void glUniform1iv(GLint l, GLsizei n, const GLint *v) { nwgl_uniform(l, n, 1, v); }
GLAPI_ void glUniform2iv(GLint l, GLsizei n, const GLint *v) { nwgl_uniform(l, n, 2, v); }
GLAPI_ void glUniform3iv(GLint l, GLsizei n, const GLint *v) { nwgl_uniform(l, n, 3, v); }
GLAPI_ void glUniform4iv(GLint l, GLsizei n, const GLint *v) { nwgl_uniform(l, n, 4, v); }
GLAPI_ void glUniform1uiv(GLint l, GLsizei n, const GLuint *v) { nwgl_uniform(l, n, 1, v); }
GLAPI_ void glUniform2uiv(GLint l, GLsizei n, const GLuint *v) { nwgl_uniform(l, n, 2, v); }
GLAPI_ void glUniform3uiv(GLint l, GLsizei n, const GLuint *v) { nwgl_uniform(l, n, 3, v); }
GLAPI_ void glUniform4uiv(GLint l, GLsizei n, const GLuint *v) { nwgl_uniform(l, n, 4, v); }
GLAPI_ void glUniform1fv(GLint l, GLsizei n, const GLfloat *v) { nwgl_uniform(l, n, 1, v); }
GLAPI_ void glUniform2fv(GLint l, GLsizei n, const GLfloat *v) { nwgl_uniform(l, n, 2, v); }
GLAPI_ void glUniform3fv(GLint l, GLsizei n, const GLfloat *v) { nwgl_uniform(l, n, 3, v); }
GLAPI_ void glUniform4fv(GLint l, GLsizei n, const GLfloat *v) { nwgl_uniform(l, n, 4, v); }

static void nwgl_uniform_matrix(GLint loc, GLsizei count, GLboolean transpose, const GLfloat *v, int dim)
{
    NwglProgram *p = nwgl_program(nwgl.s.program);
    int i, e;
    NwglUniformInfo *u = nwgl_uniform_at(p, loc, &i, &e);
    if (!u || u->offset < 0) return;
    /* std140: each column padded to a vec4. */
    size_t mat_bytes = (size_t)16 * (size_t)dim;
    size_t stride = u->array_stride ? (size_t)u->array_stride : mat_bytes;
    for (GLsizei k = 0; k < count && e + k < u->count; k++) {
        size_t at = (size_t)u->offset + (size_t)(e + k) * stride;
        if (at + mat_bytes > (size_t)p->info.block_size) break;
        const GLfloat *m = v + (size_t)k * dim * dim;
        float *dst = (float *)(p->block + at);
        for (int c = 0; c < dim; c++) {
            for (int r = 0; r < dim; r++) {
                dst[c * 4 + r] = transpose ? m[r * dim + c] : m[c * dim + r];
            }
        }
    }
    p->block_dirty = true;
}

GLAPI_ void glUniformMatrix4fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { nwgl_uniform_matrix(l, n, t, v, 4); }
GLAPI_ void glUniformMatrix3fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { nwgl_uniform_matrix(l, n, t, v, 3); }
GLAPI_ void glUniformMatrix2fv(GLint l, GLsizei n, GLboolean t, const GLfloat *v) { nwgl_uniform_matrix(l, n, t, v, 2); }

/* ---- framebuffers ---- */

GLAPI_ void glGenFramebuffers(GLsizei n, GLuint *names)
{
    GLuint next = 1;
    for (GLsizei i = 0; i < n; i++) {
        while (next < nwgl.nfbos && nwgl.fbos[next].used) next++;
        nwgl_fbo(next, true);
        names[i] = next++;
    }
}

GLAPI_ void glDeleteFramebuffers(GLsizei n, const GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) {
        NwglFbo *f = nwgl_fbo(names[i], false);
        if (!f) continue;
        f->used = false;
        if (nwgl.s.draw_fbo == names[i]) nwgl.s.draw_fbo = 0;
        if (nwgl.s.read_fbo == names[i]) nwgl.s.read_fbo = 0;
        if (nwgl.rendering && nwgl.rt_fbo == names[i]) nwgl_end_rendering();
    }
}

GLAPI_ void glBindFramebuffer(GLenum target, GLuint name)
{
    if (name) nwgl_fbo(name, true);
    if (target == GL_FRAMEBUFFER_ || target == GL_DRAW_FRAMEBUFFER_) nwgl.s.draw_fbo = name;
    if (target == GL_FRAMEBUFFER_ || target == GL_READ_FRAMEBUFFER_) nwgl.s.read_fbo = name;
}

static NwglFbo *nwgl_target_fbo(GLenum target)
{
    return nwgl_fbo(target == GL_READ_FRAMEBUFFER_ ? nwgl.s.read_fbo : nwgl.s.draw_fbo, false);
}

static void nwgl_attach(GLenum target, GLenum attachment, GLuint name, bool rb)
{
    NwglFbo *f = nwgl_target_fbo(target);
    if (!f) return;
    NwglAttachment a = { name, rb };
    switch (attachment) {
    case GL_COLOR_ATTACHMENT0_: f->color = a; break;
    case GL_DEPTH_ATTACHMENT_: f->depth = a; break;
    case GL_STENCIL_ATTACHMENT_: f->stencil = a; break;
    case GL_DEPTH_STENCIL_ATTACHMENT_: f->depth = f->stencil = a; break;
    default: break;
    }
}

GLAPI_ void glFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level)
{
    (void)textarget;
    (void)level;
    nwgl_attach(target, attachment, texture, false);
}

GLAPI_ void glFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum rbtarget, GLuint rb)
{
    (void)rbtarget;
    nwgl_attach(target, attachment, rb, true);
}

GLAPI_ GLenum glCheckFramebufferStatus(GLenum target)
{
    if ((target == GL_READ_FRAMEBUFFER_ ? nwgl.s.read_fbo : nwgl.s.draw_fbo) == 0) return GL_FRAMEBUFFER_COMPLETE_;
    NwglFbo *f = nwgl_target_fbo(target);
    if (!f) return GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT_;
    return nwgl_attachment_tex(&f->color) || nwgl_attachment_tex(&f->depth) ? GL_FRAMEBUFFER_COMPLETE_
                                                                           : GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT_;
}

GLAPI_ void glGenRenderbuffers(GLsizei n, GLuint *names)
{
    GLuint next = 1;
    for (GLsizei i = 0; i < n; i++) {
        while (next < nwgl.nrenderbuffers && nwgl.renderbuffers[next].used) next++;
        nwgl_rb(next, true);
        names[i] = next++;
    }
}

GLAPI_ void glDeleteRenderbuffers(GLsizei n, const GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) {
        NwglTex *t = nwgl_rb(names[i], false);
        if (!t) continue;
        nwgl_tex_release(t);
        t->used = false;
        if (nwgl.s.renderbuffer == names[i]) nwgl.s.renderbuffer = 0;
    }
}

GLAPI_ void glBindRenderbuffer(GLenum target, GLuint name)
{
    (void)target;
    if (name) nwgl_rb(name, true);
    nwgl.s.renderbuffer = name;
}

GLAPI_ void glRenderbufferStorageMultisample(GLenum target, GLsizei samples, GLenum internal, GLsizei w, GLsizei h)
{
    (void)target;
    NwglTex *t = nwgl_rb(nwgl.s.renderbuffer, false);
    if (!t) return;
    nwgl_tex_storage(t, internal, (uint32_t)w, (uint32_t)h, 1, samples > 1 ? (uint32_t)samples : 1, false);
}

GLAPI_ void glRenderbufferStorage(GLenum target, GLenum internal, GLsizei w, GLsizei h)
{
    glRenderbufferStorageMultisample(target, 0, internal, w, h);
}

GLAPI_ void glBlitFramebuffer(GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1,
                              GLbitfield mask, GLenum filter)
{
    NwglTex *sc, *sd, *dc, *dd;
    nwgl_targets(nwgl.s.read_fbo, &sc, &sd);
    nwgl_targets(nwgl.s.draw_fbo, &dc, &dd);
    int sr[4] = { sx0, sy0, sx1, sy1 }, dr[4] = { dx0, dy0, dx1, dy1 };
    nwgl_blit(sc, sd, dc, dd, sr, dr, mask, filter == GL_LINEAR_);
}

GLAPI_ void glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, void *data)
{
    (void)format;
    (void)type;
    NwglTex *c, *d;
    nwgl_targets(nwgl.s.read_fbo, &c, &d);
    nwgl_read_image(c, x, y, w, h, data);
}

/* GL sampler objects: NWGL keeps sampling state on the texture, so these do nothing. */
GLAPI_ void glGenSamplers(GLsizei n, GLuint *names)
{
    for (GLsizei i = 0; i < n; i++) names[i] = (GLuint)(i + 1);
}
GLAPI_ void glDeleteSamplers(GLsizei n, const GLuint *names) { (void)n; (void)names; }
GLAPI_ void glBindSampler(GLuint unit, GLuint sampler) { (void)unit; (void)sampler; }
GLAPI_ void glSamplerParameteri(GLuint sampler, GLenum pname, GLint param) { (void)sampler; (void)pname; (void)param; }

/* ---- setup ---- */

void nwgl_gl_init(void)
{
    memset(&nwgl.s, 0, sizeof(nwgl.s));
    nwgl.s.depth_func = GL_LESS_;
    nwgl.s.depth_mask = true;
    for (int i = 0; i < 4; i++) nwgl.s.color_mask[i] = true;
    nwgl.s.blend_src_rgb = nwgl.s.blend_src_a = GL_ONE_;
    nwgl.s.blend_dst_rgb = nwgl.s.blend_dst_a = GL_ZERO_;
    nwgl.s.blend_eq_rgb = nwgl.s.blend_eq_a = GL_FUNC_ADD_;
    nwgl.s.stencil_func = GL_ALWAYS_;
    nwgl.s.stencil_value_mask = nwgl.s.stencil_write_mask = 0xFFFFFFFFu;
    nwgl.s.stencil_fail = nwgl.s.stencil_zfail = nwgl.s.stencil_zpass = GL_KEEP_;
    nwgl.s.clear_depth = 1.0;
    nwgl.s.polygon_mode = GL_FILL_;
    nwgl.s.unpack_alignment = nwgl.s.pack_alignment = 4;
    nwgl.s.viewport[2] = nwgl.s.scissor[2] = (GLint)nwgl.fb_width;
    nwgl.s.viewport[3] = nwgl.s.scissor[3] = (GLint)nwgl.fb_height;
    nwgl_vao(0, true);
}

bool nwgl_internal_programs(void)
{
    static const char *vs =
        "#version 330 core\n"
        "uniform float u_depth;\n"
        "void main()\n"
        "{\n"
        "    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);\n"
        "    gl_Position = vec4(p * 2.0 - 1.0, u_depth, 1.0);\n"
        "}\n";
    static const char *fs =
        "#version 330 core\n"
        "uniform vec4 u_color;\n"
        "out vec4 o_col;\n"
        "void main()\n"
        "{\n"
        "    o_col = u_color;\n"
        "}\n";
    GLuint v = glCreateShader(GL_VERTEX_SHADER_), f = glCreateShader(GL_FRAGMENT_SHADER_);
    glShaderSource(v, 1, &vs, NULL);
    glShaderSource(f, 1, &fs, NULL);
    GLuint p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    glDeleteShader(v);
    glDeleteShader(f);
    if (!nwgl_program(p) || !nwgl_program(p)->linked) {
        nwgl_set_error("the clear program did not link");
        return false;
    }
    nwgl.clear_program = p;
    nwgl.clear_color_loc = glGetUniformLocation(p, "u_color");
    nwgl.clear_depth_loc = glGetUniformLocation(p, "u_depth");
    glGenVertexArrays(1, &nwgl.clear_vao);
    return true;
}

void nwgl_gl_shutdown(void)
{
    for (GLuint i = 0; i < nwgl.ntextures; i++) {
        if (nwgl.textures[i].used) nwgl_tex_release(&nwgl.textures[i]);
    }
    for (GLuint i = 0; i < nwgl.nrenderbuffers; i++) {
        if (nwgl.renderbuffers[i].used) nwgl_tex_release(&nwgl.renderbuffers[i]);
    }
    for (GLuint i = 0; i < nwgl.nbuffers; i++) {
        if (nwgl.buffers[i].used) nwgl_buffer_release(&nwgl.buffers[i]);
    }
    for (GLuint i = 0; i < nwgl.nobjects; i++) {
        if (nwgl.object_kind[i] == 2) nwgl_program_clear(&nwgl.programs[i]);
    }
    free(nwgl.textures);
    free(nwgl.renderbuffers);
    free(nwgl.buffers);
    free(nwgl.vaos);
    free(nwgl.fbos);
    free(nwgl.shaders);
    free(nwgl.programs);
    free(nwgl.object_kind);
}

/* ---- by name ---- */

typedef struct NwglProc {
    const char *name;
    void *fn;
} NwglProc;

#define P(f) { #f, (void *)f }
static const NwglProc nwgl_procs[] = {
    P(glClear), P(glClearColor), P(glClearDepth), P(glClearDepthf), P(glClearStencil), P(glViewport), P(glScissor),
    P(glEnable), P(glDisable), P(glIsEnabled), P(glDepthFunc), P(glDepthMask), P(glColorMask), P(glStencilFunc),
    P(glStencilOp), P(glStencilMask), P(glBlendFunc), P(glBlendFuncSeparate), P(glBlendEquation),
    P(glBlendEquationSeparate), P(glPolygonMode), P(glCullFace), P(glFrontFace), P(glPixelStorei), P(glGetError),
    P(glGetString), P(glGetStringi), P(glGetIntegerv), P(glGetFloatv), P(glGetBooleanv), P(glFlush), P(glFinish),
    P(glGenTextures), P(glDeleteTextures), P(glActiveTexture), P(glBindTexture), P(glTexParameteri),
    P(glTexParameterf), P(glTexImage2D), P(glTexSubImage2D), P(glGenerateMipmap), P(glTexBuffer), P(glGenBuffers),
    P(glDeleteBuffers), P(glBindBuffer), P(glBufferData), P(glBufferSubData), P(glGenVertexArrays),
    P(glDeleteVertexArrays), P(glBindVertexArray), P(glEnableVertexAttribArray), P(glDisableVertexAttribArray),
    P(glVertexAttribPointer), P(glVertexAttribIPointer), P(glVertexAttribDivisor), P(glGetVertexAttribiv),
    P(glGetVertexAttribPointerv), P(glCreateShader), P(glShaderSource), P(glCompileShader), P(glGetShaderiv),
    P(glGetShaderInfoLog), P(glDeleteShader), P(glIsShader), P(glCreateProgram), P(glAttachShader),
    P(glDetachShader), P(glLinkProgram), P(glGetProgramiv), P(glGetProgramInfoLog), P(glUseProgram),
    P(glIsProgram), P(glDeleteProgram), P(glGetAttribLocation), P(glBindAttribLocation), P(glGetUniformLocation),
    P(glUniform1i), P(glUniform2i), P(glUniform3i), P(glUniform4i), P(glUniform1ui), P(glUniform2ui),
    P(glUniform3ui), P(glUniform4ui), P(glUniform1f), P(glUniform2f), P(glUniform3f), P(glUniform4f),
    P(glUniform1iv), P(glUniform2iv), P(glUniform3iv), P(glUniform4iv), P(glUniform1uiv), P(glUniform2uiv),
    P(glUniform3uiv), P(glUniform4uiv), P(glUniform1fv), P(glUniform2fv), P(glUniform3fv), P(glUniform4fv),
    P(glUniformMatrix2fv), P(glUniformMatrix3fv), P(glUniformMatrix4fv), P(glDrawArrays), P(glDrawArraysInstanced),
    P(glDrawElements), P(glDrawElementsBaseVertex), P(glDrawElementsInstanced), P(glGenFramebuffers),
    P(glDeleteFramebuffers), P(glBindFramebuffer), P(glFramebufferTexture2D), P(glFramebufferRenderbuffer),
    P(glCheckFramebufferStatus), P(glGenRenderbuffers), P(glDeleteRenderbuffers), P(glBindRenderbuffer),
    P(glRenderbufferStorage), P(glRenderbufferStorageMultisample), P(glBlitFramebuffer), P(glReadPixels),
    P(glGenSamplers), P(glDeleteSamplers), P(glBindSampler), P(glSamplerParameteri),
};
#undef P

void *nwgl_get_proc(const char *name)
{
    for (size_t i = 0; i < sizeof(nwgl_procs) / sizeof(nwgl_procs[0]); i++) {
        if (strcmp(nwgl_procs[i].name, name) == 0) return nwgl_procs[i].fn;
    }
    return NULL;
}
