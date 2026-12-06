/* NWGL: GLSL 3.30 programs compiled to SPIR-V for Vulkan, with what the GL API needs to know of them. */
#ifndef NWGL_GLSL_H
#define NWGL_GLSL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum NwglSamplerKind {
    NWGL_SAMPLER_NONE = 0,
    NWGL_SAMPLER_2D,     /* combined image sampler */
    NWGL_SAMPLER_BUFFER, /* uniform texel buffer */
} NwglSamplerKind;

typedef struct NwglUniformInfo {
    char name[64];
    unsigned type;     /* GL type enum, as glGetActiveUniform's */
    int count;         /* array size, 1 for none */
    int offset;        /* bytes into the default block, -1 for a sampler */
    int array_stride;  /* bytes between elements */
    int binding;       /* a sampler's binding in set 0, -1 otherwise */
    NwglSamplerKind sampler;
} NwglUniformInfo;

typedef struct NwglProgramInfo {
    uint32_t *vs;
    size_t vs_words;
    uint32_t *fs;
    size_t fs_words;
    int block_size;    /* the default uniform block, binding 0; 0 when the program has none */
    int nuniforms;
    NwglUniformInfo *uniforms;
    uint32_t attrib_mask;       /* vertex inputs by location */
    uint32_t attrib_int_mask;   /* those read as integers */
    int max_binding;
    int nattribs;
    char attrib_names[16][48];
    int attrib_locations[16];
} NwglProgramInfo;

/* Compiles one stage to check it, as glCompileShader; 0 on failure with log filled. */
int nwgl_glsl_check(int fragment, const char *source, char *log, size_t log_size);
/* Compiles and links both stages; 0 on failure with log filled. */
int nwgl_glsl_link(const char *vs, const char *fs, NwglProgramInfo *out, char *log, size_t log_size);
void nwgl_glsl_free(NwglProgramInfo *info);

#ifdef __cplusplus
}
#endif

#endif
