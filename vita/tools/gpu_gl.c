/* gpu.h on OpenGL 3.3, to see the Vita's renderer on a PC; its shaders say what gpu_gxm.c's say. */
#include "gpu_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx/gl.h"
#include "gfx/vif.h"
#include "gpu.h"

#ifndef GL_SRC_COLOR
#define GL_SRC_COLOR 0x0300
#endif
#ifndef GL_REPEAT
#define GL_REPEAT 0x2901
#endif
#ifndef GL_LINEAR_MIPMAP_NEAREST
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#endif

#define FRAME_VERTS 200000

static const char vs_mesh[] = "#version 330 core\n"
    "layout(location=0) in vec3 a_pos; layout(location=1) in vec2 a_tex; layout(location=2) in vec4 a_col;\n"
    "uniform mat4 u_lv; uniform vec4 u_uvoff; uniform vec4 u_scale; out vec4 v_col; out vec2 v_uv; out vec2 v_fog; uniform vec4 u_fog;\n"
    "void main(){ gl_Position = u_lv*vec4(a_pos,1.0); v_uv=(a_tex+u_uvoff.xy)/4096.0; v_col=a_col*u_scale; v_fog=vec2((gl_Position.w-gl_Position.z)*u_fog.x,gl_Position.w); }\n";
static const char vs_clip[] = "#version 330 core\n"
    "layout(location=0) in vec4 a_pos; layout(location=1) in vec2 a_tex; layout(location=2) in vec4 a_col;\n"
    "uniform vec4 u_scale; out vec4 v_col; out vec2 v_uv; out vec2 v_fog; uniform vec4 u_fog;\n"
    "void main(){ gl_Position = a_pos; v_uv=a_tex; v_col=a_col*u_scale; v_fog=vec2((gl_Position.w-gl_Position.z)*u_fog.x,gl_Position.w); }\n";
static const char fs[] =
    "in vec4 v_col; in vec2 v_uv; in vec2 v_fog; uniform sampler2D u_tex; uniform sampler2D u_fogtex; uniform vec4 u_ref; out vec4 o;\n"
    "void main(){ vec4 c=v_col;\n"
    "#if TEX\n c*=texture(u_tex,v_uv);\n#endif\n"
    "#if TEST == 1\n if(c.a<u_ref.x) discard;\n#elif TEST == 2\n if(c.a>=u_ref.x) discard;\n#endif\n"
    "#if FOG\n vec4 f=textureProj(u_fogtex,vec3(v_fog.x,0.25*v_fog.y,v_fog.y));\n"
    "#if FOGCOL\n vec3 m=textureProj(u_fogtex,vec3(v_fog.x,0.75*v_fog.y,v_fog.y)).rgb;\n#else\n float m=f.a;\n#endif\n"
    " c.rgb=min(c.rgb,1.0)*m;\n"
    "#if FOG == 1\n c.rgb+=f.rgb;\n#endif\n#endif\n"
    "#if ASCOL\n c.rgb=c.aaa;\n#endif\n"
    " o=c; }\n";

static struct {
    GLuint prog[2][2][3][6], fogtex, vao_mesh, vao_clip, vbo, ibo, quads, order, fbo, col, depth;
    NvVertex *verts;
    uint32_t nverts;
    float fogscale;
    bool fogcol;
} g;

static GLuint shader(GLenum type, const char *a, const char *b)
{
    const GLchar *src[2] = { a, b };
    GLuint s = glCreateShader(type);
    GLint ok;
    glShaderSource(s, 2, src, NULL);
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), NULL, log);
        SDL_Log("shader: %s", log);
        exit(1);
    }
    return s;
}

/* NV_COUNT=1: the pixels each kind of draw shades, tests or not. A tiled GPU shades an opaque pixel once whatever the
 * overdraw; the rest it shades every time. */
static GLuint state(const NvState *s, int vs);

static struct {
    bool on;
    GLuint query;
    uint64_t opaque, tested, blended, both, fogged;
    void (SDLCALL *gen)(GLsizei, GLuint *), (SDLCALL *begin)(GLenum, GLuint), (SDLCALL *end)(GLenum),
        (SDLCALL *get)(GLuint, GLenum, GLuint *);
} count;

static void count_init(void)
{
    count.on = SDL_getenv("NV_COUNT") != NULL;
    count.gen = (void (SDLCALL *)(GLsizei, GLuint *))SDL_GL_GetProcAddress("glGenQueries");
    count.begin = (void (SDLCALL *)(GLenum, GLuint))SDL_GL_GetProcAddress("glBeginQuery");
    count.end = (void (SDLCALL *)(GLenum))SDL_GL_GetProcAddress("glEndQuery");
    count.get = (void (SDLCALL *)(GLuint, GLenum, GLuint *))SDL_GL_GetProcAddress("glGetQueryObjectuiv");
    if (count.on) {
        count.gen(1, &count.query);
    }
}

static void draw_elements(const NvState *s, int vs, GLsizei n)
{
    if (count.on && !s->depth_only) {
        GLuint pixels = 0;
        glColorMask(0, 0, 0, 0);
        glDepthMask(0);
        if (s->test) { /* every pixel, whatever its alpha */
            GLuint p = g.prog[vs][s->tex != 0][s->test][s->fog ? s->fog + (g.fogcol ? 3 : 0) : 0];
            glUniform4f(glGetUniformLocation(p, "u_ref"), s->test == NV_TEST_PASS ? -1.0f : 1e9f, 0, 0, 0);
        }
        count.begin(0x8914, count.query);
        glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_INT, NULL);
        count.end(0x8914);
        count.get(count.query, 0x8866, &pixels);
        *(s->blend ? s->test ? &count.both : &count.blended : s->test ? &count.tested : &count.opaque) += pixels;
        count.fogged += s->fog ? pixels : 0;
        state(s, vs);
    }
    glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_INT, NULL);
}

bool nv_gpu_init(void)
{
    for (int v = 0; v < 2; v++) {
        for (int t = 0; t < 2; t++) {
            for (int i = 0; i < 18; i++) {
                char head[160];
                int k = i % 3, f = i / 3;
                SDL_snprintf(head, sizeof(head),
                             "#version 330 core\n#define TEX %d\n#define TEST %d\n#define FOG %d\n#define ASCOL %d\n#define FOGCOL %d\n",
                             t, k, f == 3 ? 0 : f % 3, f == 3, f > 3);
                GLuint p = g.prog[v][t][k][f] = glCreateProgram();
                glAttachShader(p, shader(GL_VERTEX_SHADER, v ? vs_clip : vs_mesh, ""));
                glAttachShader(p, shader(GL_FRAGMENT_SHADER, head, fs));
                glLinkProgram(p);
            }
        }
    }
    glGenTextures(1, &g.fogtex);
    glGenVertexArrays(1, &g.vao_mesh);
    glGenVertexArrays(1, &g.vao_clip);
    glGenBuffers(1, &g.vbo);
    glGenBuffers(1, &g.ibo);
    glGenBuffers(1, &g.quads);
    glGenBuffers(1, &g.order);
    uint32_t *q = SDL_malloc(FRAME_VERTS / 4 * 6 * 4);
    static const uint32_t quad[6] = { 0, 1, 2, 1, 3, 2 };
    for (uint32_t i = 0; i < FRAME_VERTS / 4 * 6; i++) {
        q[i] = i / 6 * 4 + quad[i % 6];
    }
    glBindBuffer(GL_ARRAY_BUFFER, g.quads);
    glBufferData(GL_ARRAY_BUFFER, FRAME_VERTS / 4 * 6 * 4, q, GL_STATIC_DRAW);
    for (uint32_t i = 0; i < FRAME_VERTS; i++) {
        q[i] = i;
    }
    glBindBuffer(GL_ARRAY_BUFFER, g.order);
    glBufferData(GL_ARRAY_BUFFER, FRAME_VERTS * 4, q, GL_STATIC_DRAW);
    SDL_free(q);
    count_init();
    g.verts = SDL_malloc(FRAME_VERTS * sizeof(*g.verts));
    glGenFramebuffers(1, &g.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glGenRenderbuffers(1, &g.col);
    glBindRenderbuffer(GL_RENDERBUFFER, g.col);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_RGBA8, NV_WIDTH, NV_HEIGHT);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, g.col);
    glGenRenderbuffers(1, &g.depth);
    glBindRenderbuffer(GL_RENDERBUFFER, g.depth);
    glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_DEPTH24_STENCIL8, NV_WIDTH, NV_HEIGHT);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, g.depth);
    return true;
}

unsigned nv_gpu_buffer(const void *data, size_t size)
{
    GLuint b;
    glGenBuffers(1, &b);
    glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)size, data, GL_STATIC_DRAW);
    return b;
}

unsigned nv_gpu_indices(const uint32_t *idx, uint32_t n, uint32_t nverts)
{
    (void)nverts;
    return nv_gpu_buffer(idx, (size_t)n * 4);
}

void nv_gpu_fog(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, bool coloured)
{
    glActiveTexture(GL_TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, g.fogtex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, NV_FOG_SIZE, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    glActiveTexture(GL_TEXTURE0);
    g.fogcol = coloured;
    g.fogscale = 0.5f * 8388607.0f / zmax;
}

unsigned nv_gpu_texture(const NwTex *t, const NwTex *clut)
{
    GLuint name;
    glGenTextures(1, &name);
    glBindTexture(GL_TEXTURE_2D, name);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, (GLint)t->nlevels - 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (uint32_t l = 0; l < t->nlevels; l++) {
        uint32_t n = t->levels[l].width * t->levels[l].height;
        uint8_t *rgba = SDL_malloc(n * 4);
        for (uint32_t i = 0; i < n; i++) {
            memcpy(rgba + i * 4, t->ncolours ? (clut ? clut : t)->clut[t->levels[l].texels[i]] : t->levels[l].texels + i * 4, 4);
            rgba[i * 4 + 3] = t->tcc ? rgba[i * 4 + 3] : 0x80;
        }
        glTexImage2D(GL_TEXTURE_2D, (GLint)l, GL_RGBA8, (GLsizei)t->levels[l].width, (GLsizei)t->levels[l].height, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, rgba);
        SDL_free(rgba);
    }
    return name;
}

void nv_gpu_buffer_free(unsigned b)
{
    glDeleteBuffers(1, &b);
}

void nv_gpu_texture_free(unsigned t)
{
    glDeleteTextures(1, &t);
}

void nv_gpu_idle(void)
{
}

void nv_gpu_begin(void)
{
    g.nverts = 0;
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glViewport(0, 0, NV_WIDTH, NV_HEIGHT);
    glColorMask(1, 1, 1, 1);
    glDepthMask(1);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void nv_gpu_end(void)
{
    if (count.on) {
        const double screen = NV_WIDTH * NV_HEIGHT;
        printf("screens shaded: opaque %.1f (once each: 1.0), tested %.1f, blended %.1f, blended and tested %.1f; fogged %.1f\n",
               (double)count.opaque / screen, (double)count.tested / screen, (double)count.blended / screen,
               (double)count.both / screen, (double)count.fogged / screen);
        count.opaque = count.tested = count.blended = count.both = count.fogged = 0;
    }
}

NvVertex *nv_gpu_verts(uint32_t n)
{
    if (g.nverts + n > FRAME_VERTS) {
        return NULL;
    }
    g.nverts += n;
    return g.verts + g.nverts - n;
}

unsigned nv_gpu_frame_indices(const uint32_t *idx, uint32_t n)
{
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, g.ibo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * 4, idx, GL_STREAM_DRAW);
    return g.ibo;
}

static GLenum factor(NwBlendFactor f)
{
    static const GLenum map[] = { GL_ZERO, GL_ONE, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_DST_COLOR, GL_DST_ALPHA,
                                  GL_ONE_MINUS_DST_ALPHA };
    return map[f];
}

static GLuint state(const NvState *s, int vs)
{
    static const GLenum eq[] = { GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT };
    GLuint p = g.prog[vs][s->tex != 0][s->test][s->blend && !s->twice && s->mode.as_colour ? 3 : s->fog ? s->fog + (g.fogcol ? 3 : 0) : 0];
    glUseProgram(p);
    glUniform4fv(glGetUniformLocation(p, "u_scale"), 1, s->scale);
    glUniform4f(glGetUniformLocation(p, "u_ref"), s->ref, 0, 0, 0);
    glUniform4f(glGetUniformLocation(p, "u_fog"), g.fogscale, 0, 0, 0);
    glUniform1i(glGetUniformLocation(p, "u_fogtex"), 1);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(s->zalways ? GL_ALWAYS : GL_LEQUAL);
    glDepthMask(s->zwrite);
    glColorMask(!s->depth_only, !s->depth_only, !s->depth_only, s->alpha_write && !s->depth_only);
    if (s->twice) {
        glEnable(GL_BLEND);
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_DST_COLOR, GL_SRC_COLOR, GL_ZERO, GL_ONE);
    } else if (s->blend) {
        glEnable(GL_BLEND);
        glBlendEquationSeparate(eq[s->mode.op], GL_FUNC_ADD);
        glBlendFuncSeparate(factor(s->mode.src), factor(s->mode.dst), GL_ONE, GL_ZERO);
    } else {
        glDisable(GL_BLEND);
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(s->scissor[0], NV_HEIGHT - 1 - s->scissor[3], SDL_max(s->scissor[2] - s->scissor[0] + 1, 0),
              SDL_max(s->scissor[3] - s->scissor[1] + 1, 0));
    if (s->tex) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, s->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, s->clamp_u ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, s->clamp_v ? GL_CLAMP_TO_EDGE : GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, s->linear ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, s->linear ? GL_LINEAR_MIPMAP_NEAREST : GL_NEAREST);
    }
    return p;
}

void nv_gpu_draw_mesh(const NvState *s, const float lv[16], const float uvoff[2], unsigned verts, unsigned idx,
                      uint32_t nidx)
{
    GLuint p = state(s, 0);
    glUniformMatrix4fv(glGetUniformLocation(p, "u_lv"), 1, GL_FALSE, lv);
    glUniform4f(glGetUniformLocation(p, "u_uvoff"), uvoff[0], uvoff[1], 0, 0);
    glBindVertexArray(g.vao_mesh);
    glBindBuffer(GL_ARRAY_BUFFER, verts);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, pos));
    glVertexAttribPointer(1, 2, GL_SHORT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, tex));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, col));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx);
    draw_elements(s, 0, (GLsizei)nidx);
}

void nv_gpu_draw(const NvState *s, const NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx)
{
    state(s, 1);
    glBindVertexArray(g.vao_clip);
    glBindBuffer(GL_ARRAY_BUFFER, g.vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n * sizeof(*v)), v, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(*v), (void *)offsetof(NvVertex, pos));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(*v), (void *)offsetof(NvVertex, uv));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(*v), (void *)offsetof(NvVertex, col));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx == NV_ORDER ? g.order : idx == NV_QUADS ? g.quads : idx);
    draw_elements(s, 1, (GLsizei)nidx);
}

bool gpu_gl_open(void)
{
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_Window *w = SDL_CreateWindow("bench", NV_WIDTH, NV_HEIGHT, SDL_WINDOW_OPENGL | SDL_WINDOW_HIDDEN);
    return w && SDL_GL_CreateContext(w) && nw_gl_load();
}

bool gpu_gl_save(const char *path)
{
    SDL_Surface *shot = SDL_CreateSurface(NV_WIDTH, NV_HEIGHT, SDL_PIXELFORMAT_RGBX32);
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    for (int y = 0; y < NV_HEIGHT; y++) {
        glReadPixels(0, NV_HEIGHT - 1 - y, NV_WIDTH, 1, GL_RGBA, GL_UNSIGNED_BYTE,
                     (uint8_t *)shot->pixels + y * shot->pitch);
    }
    return SDL_SavePNG(shot, path);
}
