/* NWGL internals: the GL objects and the Vulkan state behind them. */
#ifndef NWGL_INTERNAL_H
#define NWGL_INTERNAL_H

#include "volk.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "nwgl.h"
#include "nwgl_glsl.h"
#include "vk_mem_alloc.h"

typedef unsigned int GLenum;
typedef unsigned int GLbitfield;
typedef unsigned int GLuint;
typedef int GLint;
typedef int GLsizei;
typedef float GLfloat;
typedef double GLdouble;
typedef unsigned char GLubyte;
typedef unsigned char GLboolean;
typedef char GLchar;
typedef ptrdiff_t GLsizeiptr;
typedef ptrdiff_t GLintptr;

#define NWGL_UNITS 32
#define NWGL_ATTRIBS 16
#define NWGL_FRAMES 2

/* GL enums NWGL reads. */
enum {
    GL_NO_ERROR_ = 0,
    GL_POINTS_ = 0x0000, GL_LINES_ = 0x0001, GL_LINE_STRIP_ = 0x0003, GL_TRIANGLES_ = 0x0004,
    GL_TRIANGLE_STRIP_ = 0x0005, GL_TRIANGLE_FAN_ = 0x0006,
    GL_NEVER_ = 0x0200, GL_LESS_ = 0x0201, GL_EQUAL_ = 0x0202, GL_LEQUAL_ = 0x0203, GL_GREATER_ = 0x0204,
    GL_NOTEQUAL_ = 0x0205, GL_GEQUAL_ = 0x0206, GL_ALWAYS_ = 0x0207,
    GL_ZERO_ = 0, GL_ONE_ = 1, GL_SRC_COLOR_ = 0x0300, GL_ONE_MINUS_SRC_COLOR_ = 0x0301, GL_SRC_ALPHA_ = 0x0302,
    GL_ONE_MINUS_SRC_ALPHA_ = 0x0303, GL_DST_ALPHA_ = 0x0304, GL_ONE_MINUS_DST_ALPHA_ = 0x0305,
    GL_DST_COLOR_ = 0x0306, GL_ONE_MINUS_DST_COLOR_ = 0x0307, GL_SRC_ALPHA_SATURATE_ = 0x0308,
    GL_CONSTANT_COLOR_ = 0x8001, GL_ONE_MINUS_CONSTANT_COLOR_ = 0x8002, GL_CONSTANT_ALPHA_ = 0x8003,
    GL_ONE_MINUS_CONSTANT_ALPHA_ = 0x8004,
    GL_FUNC_ADD_ = 0x8006, GL_MIN_ = 0x8007, GL_MAX_ = 0x8008, GL_FUNC_SUBTRACT_ = 0x800A,
    GL_FUNC_REVERSE_SUBTRACT_ = 0x800B,
    GL_KEEP_ = 0x1E00, GL_REPLACE_ = 0x1E01, GL_INCR_ = 0x1E02, GL_DECR_ = 0x1E03, GL_INVERT_ = 0x150A,
    GL_INCR_WRAP_ = 0x8507, GL_DECR_WRAP_ = 0x8508,
    GL_CULL_FACE_ = 0x0B44, GL_DEPTH_TEST_ = 0x0B71, GL_STENCIL_TEST_ = 0x0B90, GL_BLEND_ = 0x0BE2,
    GL_SCISSOR_TEST_ = 0x0C11, GL_PRIMITIVE_RESTART_ = 0x8F9D, GL_FRAMEBUFFER_SRGB_ = 0x8DB9,
    GL_LINE_ = 0x1B01, GL_FILL_ = 0x1B02,
    GL_BYTE_ = 0x1400, GL_UNSIGNED_BYTE_ = 0x1401, GL_SHORT_ = 0x1402, GL_UNSIGNED_SHORT_ = 0x1403,
    GL_INT_ = 0x1404, GL_UNSIGNED_INT_ = 0x1405, GL_FLOAT_ = 0x1406, GL_HALF_FLOAT_ = 0x140B,
    GL_UNSIGNED_INT_24_8_ = 0x84FA,
    GL_RED_ = 0x1903, GL_ALPHA_ = 0x1906, GL_RGB_ = 0x1907, GL_RGBA_ = 0x1908, GL_BGRA_ = 0x80E1,
    GL_RED_INTEGER_ = 0x8D94, GL_RGBA_INTEGER_ = 0x8D99, GL_DEPTH_STENCIL_ = 0x84F9,
    GL_RGBA8_ = 0x8058, GL_R8_ = 0x8229, GL_R8UI_ = 0x8232, GL_RGBA8UI_ = 0x8D7C, GL_DEPTH24_STENCIL8_ = 0x88F0,
    GL_RGBA32F_ = 0x8814, GL_R32F_ = 0x822E, GL_RGB8_ = 0x8051,
    GL_TEXTURE_2D_ = 0x0DE1, GL_TEXTURE_BUFFER_ = 0x8C2A, GL_TEXTURE0_ = 0x84C0,
    GL_TEXTURE_MAG_FILTER_ = 0x2800, GL_TEXTURE_MIN_FILTER_ = 0x2801, GL_TEXTURE_WRAP_S_ = 0x2802,
    GL_TEXTURE_WRAP_T_ = 0x2803, GL_TEXTURE_MAX_LEVEL_ = 0x813D, GL_TEXTURE_BASE_LEVEL_ = 0x813C,
    GL_NEAREST_ = 0x2600, GL_LINEAR_ = 0x2601, GL_NEAREST_MIPMAP_NEAREST_ = 0x2700,
    GL_LINEAR_MIPMAP_NEAREST_ = 0x2701, GL_NEAREST_MIPMAP_LINEAR_ = 0x2702, GL_LINEAR_MIPMAP_LINEAR_ = 0x2703,
    GL_REPEAT_ = 0x2901, GL_CLAMP_TO_EDGE_ = 0x812F, GL_MIRRORED_REPEAT_ = 0x8370,
    GL_ARRAY_BUFFER_ = 0x8892, GL_ELEMENT_ARRAY_BUFFER_ = 0x8893, GL_PIXEL_UNPACK_BUFFER_ = 0x88EC,
    GL_UNIFORM_BUFFER_ = 0x8A11,
    GL_STREAM_DRAW_ = 0x88E0,
    GL_FRAGMENT_SHADER_ = 0x8B30, GL_VERTEX_SHADER_ = 0x8B31,
    GL_COMPILE_STATUS_ = 0x8B81, GL_LINK_STATUS_ = 0x8B82, GL_INFO_LOG_LENGTH_ = 0x8B84,
    GL_DELETE_STATUS_ = 0x8B80, GL_SHADER_TYPE_ = 0x8B4F,
    GL_FRAMEBUFFER_ = 0x8D40, GL_READ_FRAMEBUFFER_ = 0x8CA8, GL_DRAW_FRAMEBUFFER_ = 0x8CA9,
    GL_RENDERBUFFER_ = 0x8D41, GL_COLOR_ATTACHMENT0_ = 0x8CE0, GL_DEPTH_ATTACHMENT_ = 0x8D00,
    GL_STENCIL_ATTACHMENT_ = 0x8D20, GL_DEPTH_STENCIL_ATTACHMENT_ = 0x821A,
    GL_FRAMEBUFFER_COMPLETE_ = 0x8CD5, GL_FRAMEBUFFER_INCOMPLETE_ATTACHMENT_ = 0x8CD6,
    GL_COLOR_BUFFER_BIT_ = 0x4000, GL_DEPTH_BUFFER_BIT_ = 0x0100, GL_STENCIL_BUFFER_BIT_ = 0x0400,
    GL_UNPACK_ALIGNMENT_ = 0x0CF5, GL_UNPACK_ROW_LENGTH_ = 0x0CF2, GL_PACK_ALIGNMENT_ = 0x0D05,
    GL_UNPACK_SKIP_ROWS_ = 0x0CF3, GL_UNPACK_SKIP_PIXELS_ = 0x0CF4,
    GL_VENDOR_ = 0x1F00, GL_RENDERER_ = 0x1F01, GL_VERSION_ = 0x1F02, GL_EXTENSIONS_ = 0x1F03,
    GL_SHADING_LANGUAGE_VERSION_ = 0x8B8C,
    GL_MAX_TEXTURE_SIZE_ = 0x0D33, GL_MAX_SAMPLES_ = 0x8D57, GL_SAMPLES_ = 0x80A9, GL_VIEWPORT_ = 0x0BA2,
    GL_SCISSOR_BOX_ = 0x0C10, GL_MAJOR_VERSION_ = 0x821B, GL_MINOR_VERSION_ = 0x821C,
    GL_NUM_EXTENSIONS_ = 0x821D, GL_CURRENT_PROGRAM_ = 0x8B8D, GL_ACTIVE_TEXTURE_ = 0x84E0,
    GL_TEXTURE_BINDING_2D_ = 0x8069, GL_ARRAY_BUFFER_BINDING_ = 0x8894,
    GL_ELEMENT_ARRAY_BUFFER_BINDING_ = 0x8895, GL_VERTEX_ARRAY_BINDING_ = 0x85B5,
    GL_FRAMEBUFFER_BINDING_ = 0x8CA6, GL_READ_FRAMEBUFFER_BINDING_ = 0x8CAA, GL_RENDERBUFFER_BINDING_ = 0x8CA7,
    GL_SAMPLER_BINDING_ = 0x8919, GL_POLYGON_MODE_ = 0x0B40, GL_BLEND_SRC_RGB_ = 0x80C9,
    GL_BLEND_DST_RGB_ = 0x80C8, GL_BLEND_SRC_ALPHA_ = 0x80CB, GL_BLEND_DST_ALPHA_ = 0x80CA,
    GL_BLEND_EQUATION_RGB_ = 0x8009, GL_BLEND_EQUATION_ALPHA_ = 0x883D, GL_MAX_TEXTURE_IMAGE_UNITS_ = 0x8872,
    GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS_ = 0x8B4D, GL_MAX_VERTEX_ATTRIBS_ = 0x8869,
    GL_CONTEXT_PROFILE_MASK_ = 0x9126, GL_DEPTH_FUNC_ = 0x0B74, GL_DEPTH_WRITEMASK_ = 0x0B72,
    GL_COLOR_WRITEMASK_ = 0x0C23, GL_MAX_TEXTURE_BUFFER_SIZE_ = 0x8C2B, GL_MAX_UNIFORM_BLOCK_SIZE_ = 0x8A30,
    GL_CLIP_ORIGIN_ = 0x935C, GL_LOWER_LEFT_ = 0x8CA1,
    GL_VERTEX_ATTRIB_ARRAY_ENABLED_ = 0x8622, GL_VERTEX_ATTRIB_ARRAY_SIZE_ = 0x8623,
    GL_VERTEX_ATTRIB_ARRAY_STRIDE_ = 0x8624, GL_VERTEX_ATTRIB_ARRAY_TYPE_ = 0x8625,
    GL_VERTEX_ATTRIB_ARRAY_NORMALIZED_ = 0x886A, GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING_ = 0x889F,
    GL_VERTEX_ATTRIB_ARRAY_POINTER_ = 0x8645, GL_CURRENT_VERTEX_ATTRIB_ = 0x8626,
    GL_INVALID_ENUM_ = 0x0500, GL_INVALID_VALUE_ = 0x0501, GL_INVALID_OPERATION_ = 0x0502,
    GL_OUT_OF_MEMORY_ = 0x0505,
};

/* A suballocation in a frame's ring or a buffer of its own. */
typedef struct NwglSpan {
    VkBuffer buffer;
    VkDeviceSize offset;
    VkDeviceSize size;
    uint8_t *map;
} NwglSpan;

typedef struct NwglTex {
    bool used;
    bool defined;       /* has storage */
    bool renderbuffer;
    GLenum internal;
    VkFormat format;
    VkImageAspectFlags aspect; /* all aspects of the format */
    uint32_t width, height, levels, samples;
    VkImage image;
    VmaAllocation alloc;
    VkImageView view;   /* sampled: every level, depth alone for a depth format */
    VkImageView attach; /* level 0, every aspect */
    uint32_t gen;       /* changes when the image does */
    int max_level;
    bool max_level_set;
    GLenum min_filter, mag_filter, wrap_s, wrap_t;
    /* GL_TEXTURE_BUFFER */
    GLuint buffer;
    GLenum buffer_format;
} NwglTex;

typedef struct NwglBuffer {
    bool used;
    GLsizeiptr size;
    GLenum usage;
    NwglSpan span;      /* where the data is now */
    bool own;           /* span is the buffer's own allocation, not a ring's */
    VmaAllocation alloc;
    uint64_t used_serial; /* the draw serial that last read it */
    uint64_t alloc_serial;
    uint64_t frame_written;
    VkBufferView view;  /* the texel view of span, for view_format */
    VkFormat view_format;
} NwglBuffer;

typedef struct NwglAttrib {
    bool enabled;
    GLint size;
    GLenum type;
    bool normalized;
    bool integer;
    GLsizei stride;
    uintptr_t offset;
    GLuint buffer;
    GLuint divisor;
} NwglAttrib;

typedef struct NwglVao {
    bool used;
    NwglAttrib attribs[NWGL_ATTRIBS];
    GLuint element_buffer;
} NwglVao;

typedef struct NwglAttachment {
    GLuint name;
    bool renderbuffer;
} NwglAttachment;

typedef struct NwglFbo {
    bool used;
    NwglAttachment color, depth, stencil;
} NwglFbo;

typedef struct NwglShader {
    bool used;
    bool deleted;
    GLenum type;
    char *source;
    bool compiled;
    char *log;
    int refs; /* programs it is attached to */
} NwglShader;

typedef struct NwglPipelineEntry NwglPipelineEntry;

typedef struct NwglProgram {
    bool used;
    bool linked;
    GLuint shaders[4];
    int nshaders;
    char *log;
    NwglProgramInfo info;
    uint8_t *block;      /* the default block's values */
    int *units;          /* per uniform: a sampler's texture unit */
    bool block_dirty;
    uint64_t block_frame;
    NwglSpan block_span;
    VkShaderModule vs, fs;
    VkDescriptorSetLayout set_layout;
    VkPipelineLayout layout;
    NwglPipelineEntry *pipelines;
    int npipelines, cap_pipelines;
} NwglProgram;

/* Everything a pipeline is made from but the program. */
typedef struct NwglPipelineKey {
    uint8_t topology;
    uint8_t polygon_line;
    uint8_t samples;
    uint8_t blend;
    uint8_t blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a;
    uint8_t blend_op_rgb, blend_op_a;
    uint8_t color_mask; /* bits RGBA */
    uint8_t depth_test, depth_write, depth_op;
    uint8_t stencil_test, stencil_op, stencil_fail, stencil_zfail, stencil_zpass;
    uint8_t pad[3];
    uint32_t color_format;
    uint32_t depth_format;
    /* per location: VkFormat, 0 when the attribute uses the constant */
    uint32_t attrib_format[NWGL_ATTRIBS];
    uint16_t attrib_stride[NWGL_ATTRIBS];
    uint16_t instance_mask;
    uint16_t pad2;
} NwglPipelineKey;

struct NwglPipelineEntry {
    NwglPipelineKey key;
    VkPipeline pipeline;
};

typedef struct NwglDeferred {
    enum { NWGL_DEFER_IMAGE, NWGL_DEFER_VIEW, NWGL_DEFER_BUFFER, NWGL_DEFER_BUFFER_VIEW, NWGL_DEFER_PIPELINE,
           NWGL_DEFER_MODULE, NWGL_DEFER_LAYOUT, NWGL_DEFER_SET_LAYOUT } kind;
    uint64_t handle;
    VmaAllocation alloc;
} NwglDeferred;

typedef struct NwglRingChunk {
    VkBuffer buffer;
    VmaAllocation alloc;
    uint8_t *map;
    VkDeviceSize size, used;
} NwglRingChunk;

typedef struct NwglFrame {
    VkCommandPool pool;
    VkCommandBuffer *cmds;
    int ncmds, cap_cmds, next_cmd;
    VkFence fence;
    bool submitted;
    VkSemaphore acquired;
    NwglRingChunk *chunks;
    int nchunks, cur_chunk;
    NwglDeferred *deferred;
    int ndeferred, cap_deferred;
    VkBufferView *views;   /* texel views of ring spans, made this frame */
    int nviews, cap_views;
} NwglFrame;

typedef struct NwglState {
    /* binding */
    GLuint active_unit;
    GLuint tex2d[NWGL_UNITS];
    GLuint texbuf[NWGL_UNITS];
    GLuint array_buffer;
    GLuint unpack_buffer;
    GLuint program;
    GLuint vao;
    GLuint draw_fbo, read_fbo;
    GLuint renderbuffer;
    /* raster */
    GLint viewport[4];
    GLint scissor[4];
    bool scissor_test, depth_test, stencil_test, blend, cull;
    GLenum depth_func;
    bool depth_mask;
    bool color_mask[4];
    GLenum blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a;
    GLenum blend_eq_rgb, blend_eq_a;
    GLenum stencil_func;
    GLint stencil_ref;
    GLuint stencil_value_mask, stencil_write_mask;
    GLenum stencil_fail, stencil_zfail, stencil_zpass;
    GLfloat clear_color[4];
    GLdouble clear_depth;
    GLint clear_stencil;
    GLenum polygon_mode;
    GLint unpack_alignment, unpack_row_length, unpack_skip_rows, unpack_skip_pixels, pack_alignment;
} NwglState;

typedef struct NwglGlobals {
    /* Vulkan */
    VkInstance instance;
    VkDebugUtilsMessengerEXT messenger;
    VkPhysicalDevice gpu;
    VkPhysicalDeviceProperties props;
    VkDevice device;
    uint32_t queue_family;
    VkQueue queue;
    VmaAllocator vma;
    VkSurfaceKHR surface;
    VkSwapchainKHR swapchain;
    VkFormat swap_format;
    VkExtent2D swap_extent;
    VkImage *swap_images;
    VkSemaphore *swap_done;
    uint32_t nswap;
    VkPresentModeKHR present_modes[8];
    uint32_t npresent_modes;
    int swap_interval;
    bool swap_dirty;
    bool depth_clip_control;
    bool fill_non_solid;
    VkFormat depth_format;
    VkSampler samplers[64];
    uint32_t sampler_keys[64];
    int nsamplers;
    NwglPlatform platform;

    NwglFrame frames[NWGL_FRAMES];
    uint32_t frame;        /* index into frames */
    uint64_t frame_count;  /* frames begun */
    uint64_t draw_serial;
    VkCommandBuffer cmd;   /* recording */

    /* the current render pass instance */
    bool rendering;
    NwglTex *rt_color, *rt_depth;
    uint32_t rt_color_gen, rt_depth_gen;
    GLuint rt_fbo;
    uint32_t rt_width, rt_height, rt_samples;

    /* default framebuffer */
    NwglTex fb0_color, fb0_depth;
    NwglTex fb0_ms_color, fb0_ms_depth; /* when multisampled */
    uint32_t fb_width, fb_height;
    int fb_samples;

    /* constants */
    NwglTex dummy_float, dummy_uint;
    NwglBuffer dummy_texel;
    NwglSpan const_attrib; /* 32 bytes: float (0,0,0,1), uint (0,0,0,1) */
    VmaAllocation const_alloc;
    GLuint clear_program;
    GLint clear_color_loc, clear_depth_loc;
    GLuint clear_vao;

    /* GL objects, by name */
    NwglTex *textures; GLuint ntextures;
    NwglTex *renderbuffers; GLuint nrenderbuffers;
    NwglBuffer *buffers; GLuint nbuffers;
    NwglVao *vaos; GLuint nvaos;
    NwglFbo *fbos; GLuint nfbos;
    NwglShader *shaders; GLuint nshaders; /* shared with programs' names */
    NwglProgram *programs;
    uint8_t *object_kind; GLuint nobjects; /* shaders and programs share names: 1 shader, 2 program */

    NwglState s;
    GLenum error;
    char error_text[512];
} NwglGlobals;

extern NwglGlobals nwgl;

void nwgl_set_error(const char *fmt, ...);
void nwgl_log(const char *fmt, ...);

/* Vulkan side (nwgl_vk.c) */
NwglSpan nwgl_ring_alloc(VkDeviceSize size, VkDeviceSize align);
void nwgl_defer(int kind, uint64_t handle, VmaAllocation alloc);
void nwgl_end_rendering(void);
void nwgl_barrier(void);
VkCommandBuffer nwgl_cmd(void);
bool nwgl_tex_storage(NwglTex *t, GLenum internal, uint32_t w, uint32_t h, uint32_t levels, uint32_t samples,
                      bool preserve);
void nwgl_tex_release(NwglTex *t);
void nwgl_tex_upload(NwglTex *t, uint32_t level, int x, int y, uint32_t w, uint32_t h, const void *pixels,
                     GLenum format, GLenum type);
void nwgl_tex_mipmaps(NwglTex *t);
VkSampler nwgl_sampler(const NwglTex *t);
VkFormat nwgl_vk_format(GLenum internal, VkImageAspectFlags *aspect, uint32_t *bpp, bool *integer);
bool nwgl_buffer_data(NwglBuffer *b, GLsizeiptr size, const void *data, GLenum usage);
void nwgl_buffer_sub_data(NwglBuffer *b, GLintptr offset, GLsizeiptr size, const void *data);
void nwgl_buffer_release(NwglBuffer *b);
VkBufferView nwgl_buffer_view(NwglBuffer *b, VkFormat format);
uint8_t nwgl_factor_code(GLenum f);
VkPipeline nwgl_pipeline(NwglProgram *p, const NwglPipelineKey *key);
void nwgl_program_vk_release(NwglProgram *p);
bool nwgl_program_vk_create(NwglProgram *p);
bool nwgl_flush_wait(void);
void nwgl_read_image(NwglTex *t, int x, int y, int w, int h, void *out);
void nwgl_blit(NwglTex *src_c, NwglTex *src_d, NwglTex *dst_c, NwglTex *dst_d, const int sr[4], const int dr[4],
               GLbitfield mask, bool linear);

/* GL side (nwgl_gl.c) */
void nwgl_gl_init(void);
void nwgl_gl_shutdown(void);
bool nwgl_internal_programs(void);

#endif
