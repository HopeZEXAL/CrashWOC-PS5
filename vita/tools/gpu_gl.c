/* gpu.h on OpenGL 3.3, to see the Vita's renderer on a PC; its shaders say what gpu_gxm.c's say. */
#include "gpu_gl.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "gfx/gl.h"
#include "gfx/vif.h"
#include "gpu.h"

#ifndef GL_EQUAL
#define GL_EQUAL 0x0202
#endif
#ifndef GL_REPLACE
#define GL_REPLACE 0x1E01
#endif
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
#define LIGHTS "uniform vec4 u_light[9];\n" \
    "vec3 lights(vec3 n){ vec3 d=max(u_light[0].xyz*n.x+u_light[1].xyz*n.y+u_light[2].xyz*n.z,vec3(0));\n" \
    " return u_light[3].xyz+u_light[4].xyz*d.x+u_light[5].xyz*d.y+u_light[6].xyz*d.z; }\n"
#define OUTPUT "uniform mat4 u_lv; uniform vec4 u_uvoff; uniform vec4 u_scale; uniform vec4 u_fog; out vec4 v_col; out vec2 v_uv; out vec2 v_fog;\n"
#define FINISH " v_col=col*u_scale; v_fog=vec2((gl_Position.w-gl_Position.z)*u_fog.x,gl_Position.w); }\n"
static const char vs_lit[] = "#version 330 core\n"
    "layout(location=0) in vec4 a_pos; layout(location=1) in vec4 a_tex; layout(location=2) in vec4 a_col;\n" LIGHTS OUTPUT
    "void main(){ gl_Position = u_lv*vec4(a_pos.xyz,1.0); vec3 lit=lights(vec3(a_pos.w,a_tex.zw/4096.0));\n"
    " vec4 col=vec4(min(a_col.xyz*u_light[8].x+a_col.xyz*lit*u_light[8].y+u_light[7].xyz*lit,1.0),a_col.w);\n"
    " v_uv=(a_tex.xy+u_uvoff.xy)/4096.0;\n" FINISH;
static const char vs_skin[] = "#version 330 core\n"
    "layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec2 a_tex;\n"
    "layout(location=3) in vec4 a_weight; layout(location=4) in vec4 a_joint;\n"
    "layout(std140) uniform Joints { vec4 j[192]; };\n" LIGHTS OUTPUT
    "void main(){ vec4 q=vec4(a_pos,1.0); vec3 w=a_weight.xyz/32768.0; int a=int(a_joint.x)*3,b=int(a_joint.y)*3,c=int(a_joint.z)*3,n=int(a_joint.w)*3;\n"
    " vec3 s=vec3(dot(j[a],q),dot(j[a+1],q),dot(j[a+2],q))*w.x+vec3(dot(j[b],q),dot(j[b+1],q),dot(j[b+2],q))*w.y\n"
    "  +vec3(dot(j[c],q),dot(j[c+1],q),dot(j[c+2],q))*w.z;\n"
    " vec3 nrm=vec3(dot(j[n].xyz,a_nrm),dot(j[n+1].xyz,a_nrm),dot(j[n+2].xyz,a_nrm));\n"
    " gl_Position=u_lv*vec4(s,1.0); vec4 col=vec4(min(u_light[7].xyz*lights(nrm),1.0),u_light[7].w); v_uv=a_tex+u_uvoff.xy;\n" FINISH;
/* Worked out with the normal alone */
static const char vs_shine[] = "#version 330 core\n"
    "layout(location=0) in vec4 a_pos; layout(location=1) in vec4 a_tex; layout(location=2) in vec4 a_col; uniform vec4 u_light[9];\n" OUTPUT
    "void main(){ gl_Position = u_lv*vec4(a_pos.xyz,1.0); vec3 n=vec3(a_pos.w,a_tex.zw/4096.0);\n"
    " v_uv=vec2(dot(u_light[0].xyz,n),dot(u_light[1].xyz,n))+u_uvoff.xy; vec4 col=u_light[2];\n" FINISH;
static const char vs_shine_skin[] = "#version 330 core\n"
    "layout(location=0) in vec3 a_pos; layout(location=1) in vec3 a_nrm; layout(location=2) in vec2 a_tex;\n"
    "layout(location=3) in vec4 a_weight; layout(location=4) in vec4 a_joint; uniform vec4 u_light[9];\n"
    "layout(std140) uniform Joints { vec4 j[192]; };\n" OUTPUT
    "void main(){ vec4 q=vec4(a_pos,1.0); vec3 w=a_weight.xyz/32768.0; int a=int(a_joint.x)*3,b=int(a_joint.y)*3,c=int(a_joint.z)*3,n=int(a_joint.w)*3;\n"
    " vec3 s=vec3(dot(j[a],q),dot(j[a+1],q),dot(j[a+2],q))*w.x+vec3(dot(j[b],q),dot(j[b+1],q),dot(j[b+2],q))*w.y\n"
    "  +vec3(dot(j[c],q),dot(j[c+1],q),dot(j[c+2],q))*w.z;\n"
    " vec3 nrm=vec3(dot(j[n].xyz,a_nrm),dot(j[n+1].xyz,a_nrm),dot(j[n+2].xyz,a_nrm));\n"
    " gl_Position=u_lv*vec4(s,1.0); vec4 col=u_light[2]; v_uv=vec2(dot(u_light[0].xyz,nrm),dot(u_light[1].xyz,nrm))+u_uvoff.xy;\n" FINISH;
static const char vs_particle[] = "#version 330 core\n"
    "layout(location=0) in vec4 a_pos; layout(location=1) in vec4 a_mom; layout(location=2) in vec4 a_corner;\n"
    "layout(std140) uniform Table { vec4 tab[192]; }; uniform vec4 u_list; uniform vec4 u_uv[2];\n" OUTPUT
    "void main(){ float t=u_list.y-a_pos.w, k=a_mom.w*t, e=floor(clamp(k,0.0,63.0)), f=k-e; int i=int(e)*3, j=int(min(e+1.0,63.0))*3;\n"
    " vec4 a=tab[i]+(tab[j]-tab[i])*f, b=tab[i+1]+(tab[j+1]-tab[i+1])*f; vec3 s=a_pos.xyz+a_mom.xyz*t; s.y+=u_list.x*t*t;\n"
    " vec4 p=u_lv*vec4(s,1.0); p.xy+=a.xy+(b.xy-a.xy)*a_corner.x+a.zw*a_corner.y; if(t<0.0||k>62.9) p=vec4(2,2,2,1);\n"
    " gl_Position=p; vec2 u0=u_uv[0].xy+(u_uv[0].zw-u_uv[0].xy)*a_corner.x, u1=u_uv[1].xy+(u_uv[1].zw-u_uv[1].xy)*a_corner.x;\n"
    " v_uv=u0+(u1-u0)*a_corner.y; vec4 col=tab[i+2];\n" FINISH;
static const char vs_water[] = "#version 330 core\n"
    "layout(location=0) in vec4 a_pos; layout(location=1) in vec4 a_tex;\n"
    "layout(std140) uniform Wave { vec4 wave[32]; }; uniform vec4 u_light[3];\n" OUTPUT
    "void main(){ float at=a_tex.z-floor(a_tex.z/32.0)*32.0; vec4 w=wave[int(at)]; vec4 p=u_lv*vec4(a_pos.x,a_pos.y+w.w,a_pos.z,1.0);\n"
    " vec2 uv=w.xy*u_light[1].zw; if(p.w>0.01){ p=vec4(p.xyz/p.w,1.0); uv=min(uv+p.xy*u_light[0].xy+u_light[0].zw,u_light[1].xy); }\n"
    " gl_Position=p; v_uv=uv; vec4 col=u_light[2];\n" FINISH;
static const char fs[] =
    "in vec4 v_col; in vec2 v_uv; in vec2 v_fog; uniform sampler2D u_tex; uniform sampler2D u_fogtex; uniform vec4 u_ref; uniform vec4 u_spot; uniform vec4 u_dark; uniform vec4 u_glass; out vec4 o;\n"
    "void main(){ vec4 c=v_col;\n"
    "#if TEX\n if(u_glass.x>0.0){ c.rgb*=texture(u_tex,gl_FragCoord.xy*u_glass.xy+vec2(v_uv.x,-v_uv.y)).rgb;\n"
    "#if FOG\n c.rgb+=textureProj(u_fogtex,vec3(v_fog.x,0.25*v_fog.y,v_fog.y)).rgb*(1.0-v_col.rgb);\n#endif\n"
    " o=c; return; }\n c*=texture(u_tex,v_uv);\n#endif\n"
    "#if TEST == 1\n if(c.a<u_ref.x) discard;\n#elif TEST == 2\n if(c.a>=u_ref.x) discard;\n#endif\n"
    "#if FOG\n vec4 f=textureProj(u_fogtex,vec3(v_fog.x,0.25*v_fog.y,v_fog.y));\n"
    "#if FOGCOL\n vec4 mm=textureProj(u_fogtex,vec3(v_fog.x,0.75*v_fog.y,v_fog.y)); vec3 m=mm.rgb*(mm.a*2.0-1.0);\n#else\n float m=f.a;\n#endif\n"
    " c.rgb=min(c.rgb,1.0)*m;\n"
    "#if FOG == 1\n c.rgb+=f.rgb;\n#endif\n#endif\n"
    "#if DARK\n float far=textureProj(u_fogtex,vec3(v_fog.x,0.25*v_fog.y,v_fog.y)).a; float r=min(length((vec2(gl_FragCoord.x,544.0-gl_FragCoord.y)-u_spot.xy)*u_spot.zw),1.0);\n"
    " c.rgb=min(c.rgb,1.0)*min(far*(u_dark.x+u_dark.y*r),255.0/128.0);\n#endif\n"
    "#if ASCOL\n c.rgb=c.aaa;\n#endif\n"
    " o=c; }\n";

static struct {
    GLuint frame[512], nframe, prog[8][2][3][7], fogtex, vao_mesh, vao_clip, vao_lit, vao_skin, vbo, ibo, quads, order, fbo, col, depth;
    NvVertex *verts;
    uint32_t nverts;
    float fogscale;
    bool fogcol, dark, half;
    float spot[4], light[2];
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
            GLuint p = g.prog[vs][s->tex != 0][s->test][s->fog ? g.dark ? 6 : s->fog + (g.fogcol ? 3 : 0) : 0];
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
    for (int v = 0; v < 8; v++) {
        for (int t = 0; t < 2; t++) {
            for (int i = 0; i < 21; i++) {
                char head[200];
                int k = i % 3, f = i / 3;
                SDL_snprintf(head, sizeof(head),
                             "#version 330 core\n#define TEX %d\n#define TEST %d\n#define FOG %d\n#define ASCOL %d\n#define FOGCOL %d\n#define DARK %d\n",
                             t, k, f == 3 || f == 6 ? 0 : f % 3, f == 3, f == 4 || f == 5, f == 6);
                GLuint p = g.prog[v][t][k][f] = glCreateProgram();
                glAttachShader(p, shader(GL_VERTEX_SHADER, v == 7 ? vs_shine_skin : v == 6 ? vs_shine : v == 5 ? vs_water : v == 4 ? vs_particle : v == 3 ? vs_skin : v == 2 ? vs_lit : v ? vs_clip : vs_mesh, ""));
                glAttachShader(p, shader(GL_FRAGMENT_SHADER, head, fs));
                glLinkProgram(p);
            }
        }
    }
    glGenTextures(1, &g.fogtex);
    glGenVertexArrays(1, &g.vao_mesh);
    glGenVertexArrays(1, &g.vao_clip);
    glGenVertexArrays(1, &g.vao_lit);
    glGenVertexArrays(1, &g.vao_skin);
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
    g.dark = false;
    g.fogscale = 0.5f * 8388607.0f / zmax;
}

bool nv_gpu_dark(const uint8_t rgba[2][NV_FOG_SIZE][4], float zmax, const float at[4], const float light[2])
{
    nv_gpu_fog(rgba, zmax, false);
    memcpy(g.spot, at, sizeof(g.spot));
    memcpy(g.light, light, sizeof(g.light));
    g.dark = true;
    return true;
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

unsigned nv_gpu_texture_recoloured(unsigned tex, const NwTex *t, const NwTex *clut)
{
    return tex ? nv_gpu_texture(t, clut) : 0;
}

void nv_gpu_texture_free(unsigned t)
{
    glDeleteTextures(1, &t);
}

void nv_gpu_idle(void)
{
}

unsigned nv_gpu_frame_copy(void)
{
    static GLuint copy;
    static void (SDLCALL *take)(GLenum, GLint, GLenum, GLint, GLint, GLsizei, GLsizei, GLint);
    if (SDL_getenv("NV_TINT")) {
        return 0;
    }
    if (!copy) {
        glGenTextures(1, &copy);
        take = (void (SDLCALL *)(GLenum, GLint, GLenum, GLint, GLint, GLsizei, GLsizei, GLint))SDL_GL_GetProcAddress("glCopyTexImage2D");
    }
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, copy);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    take(GL_TEXTURE_2D, 0, GL_RGBA8, 0, 0, NV_WIDTH, NV_HEIGHT, 0);
    return copy;
}

static GLuint half_fbo, half_tex;

bool nv_gpu_half_begin(void)
{
    if (SDL_getenv("NV_NOHALF")) {
        return false;
    }
    if (!half_fbo) {
        GLuint depth;
        glGenTextures(1, &half_tex);
        glBindTexture(GL_TEXTURE_2D, half_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, NV_WIDTH / 2, NV_HEIGHT / 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glGenFramebuffers(1, &half_fbo);
        glBindFramebuffer(GL_FRAMEBUFFER, half_fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, half_tex, 0);
        glGenRenderbuffers(1, &depth);
        glBindRenderbuffer(GL_RENDERBUFFER, depth);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, 0, GL_DEPTH24_STENCIL8, NV_WIDTH / 2, NV_HEIGHT / 2);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depth);
    }
    glDisable(GL_SCISSOR_TEST);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, g.fbo);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, half_fbo);
    glDepthMask(1);
    glBlitFramebuffer(0, 0, NV_WIDTH, NV_HEIGHT, 0, 0, NV_WIDTH / 2, NV_HEIGHT / 2, GL_DEPTH_BUFFER_BIT, GL_NEAREST);
    glBindFramebuffer(GL_FRAMEBUFFER, half_fbo);
    glViewport(0, 0, NV_WIDTH / 2, NV_HEIGHT / 2);
    glColorMask(1, 1, 1, 1);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    g.half = true;
    return true;
}

unsigned nv_gpu_half_end(float v[2])
{
    g.half = false;
    glBindFramebuffer(GL_FRAMEBUFFER, g.fbo);
    glViewport(0, 0, NV_WIDTH, NV_HEIGHT);
    v[0] = 1.0f;
    v[1] = 0.0f;
    return half_tex;
}

unsigned nv_gpu_keep(bool keep)
{
    (void)keep;
    return 0;
}

uint32_t nv_gpu_waited_us(void)
{
    return 0;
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
    glClearStencil(0x7F);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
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

void nv_gpu_verts_used(const NvVertex *v, uint32_t used)
{
    g.nverts = (uint32_t)(v + used - g.verts);
}

uint32_t nv_gpu_room(size_t size)
{
    (void)size;
    return SDL_min(FRAME_VERTS - g.nverts, 64000u);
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
    GLuint p = g.prog[vs][s->tex != 0][s->test][s->blend && !s->twice && s->mode.as_colour ? 3 : s->fog ? g.dark ? 6 : s->fog + (g.fogcol ? 3 : 0) : 0];
    glUseProgram(p);
    glUniform4fv(glGetUniformLocation(p, "u_scale"), 1, s->scale);
    glUniform4f(glGetUniformLocation(p, "u_ref"), s->ref, 0, 0, 0);
    glUniform4f(glGetUniformLocation(p, "u_fog"), s->fog_far ? 0.0f : g.fogscale, 0, 0, 0);
    glUniform4fv(glGetUniformLocation(p, "u_spot"), 1, g.spot);
    glUniform4f(glGetUniformLocation(p, "u_dark"), g.light[0], g.light[1], 0, 0);
    glUniform1i(glGetUniformLocation(p, "u_fogtex"), 1);
    glUniform4f(glGetUniformLocation(p, "u_glass"), s->glass ? 1.0f / NV_WIDTH : 0.0f, 1.0f / NV_HEIGHT, 0, 0);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(s->zalways ? GL_ALWAYS : GL_LEQUAL);
    glDepthMask(s->zwrite);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(s->stencil == NV_STENCIL_IN ? GL_LEQUAL : s->stencil == NV_STENCIL_AT || s->stencil == NV_STENCIL_ONCE || s->stencil == NV_STENCIL_AGAIN ? GL_EQUAL : GL_ALWAYS,
                  s->stencil == NV_STENCIL_AT ? 0x7F + s->at : s->stencil == NV_STENCIL_CLEAR || s->stencil == NV_STENCIL_ONCE ? 0x7F : 0x80, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, s->stencil == NV_STENCIL_MORE || s->stencil == NV_STENCIL_ONCE || s->stencil == NV_STENCIL_AGAIN ? GL_INCR_WRAP : s->stencil == NV_STENCIL_LESS ? GL_DECR_WRAP : s->stencil == NV_STENCIL_CLEAR ? GL_REPLACE : GL_KEEP);
    glColorMask(!s->depth_only, !s->depth_only, !s->depth_only, s->alpha_write && !s->depth_only);
    if (s->twice) {
        glEnable(GL_BLEND);
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        glBlendFuncSeparate(GL_DST_COLOR, GL_SRC_COLOR, GL_ZERO, GL_ONE);
    } else if (s->blend) {
        glEnable(GL_BLEND);
        glBlendEquationSeparate(eq[s->mode.op], GL_FUNC_ADD);
        glBlendFuncSeparate(factor(s->mode.src), factor(s->mode.dst), g.half ? GL_ZERO : GL_ONE, g.half ? factor(s->mode.dst) : GL_ZERO);
    } else {
        glDisable(GL_BLEND);
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(s->scissor[0], NV_HEIGHT - 1 - s->scissor[3], SDL_max(s->scissor[2] - s->scissor[0] + 1, 0),
              SDL_max(s->scissor[3] - s->scissor[1] + 1, 0));
    if (g.half) {
        const int x = s->scissor[0] / 2, y = (NV_HEIGHT - 1 - s->scissor[3]) / 2;
        glScissor(x, y, SDL_max((s->scissor[2] + 2) / 2 - x, 0), SDL_max((NV_HEIGHT - s->scissor[1] + 1) / 2 - y, 0));
    }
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

bool nv_gpu_lights(void)
{
    return SDL_getenv("NV_CPU") == NULL;
}

unsigned nv_gpu_frame_data(const void *data, size_t size)
{
    if (!g.frame[0]) {
        glGenBuffers(512, g.frame);
    }
    GLuint b = g.frame[g.nframe++ % 512];
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)size, data, GL_STREAM_DRAW);
    return b;
}

static void light(GLuint p, const NvLight *l, const float *lv, const float *uvoff)
{
    glUniformMatrix4fv(glGetUniformLocation(p, "u_lv"), 1, GL_FALSE, lv);
    glUniform4f(glGetUniformLocation(p, "u_uvoff"), uvoff[0], uvoff[1], 0, 0);
    glUniform4fv(glGetUniformLocation(p, "u_light"), 9, l->dir[0]);
}

static void lit(int vs, const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned verts,
                unsigned idx, uint32_t nidx)
{
    light(state(s, vs), l, lv, uvoff);
    glBindVertexArray(g.vao_lit);
    glBindBuffer(GL_ARRAY_BUFFER, verts);
    for (GLuint i = 0; i < 3; i++) {
        glEnableVertexAttribArray(i);
    }
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, pos));
    glVertexAttribPointer(1, 4, GL_SHORT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, tex));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, col));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx);
    draw_elements(s, vs, (GLsizei)nidx);
}

static void skin(int vs, const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned pos,
                 unsigned verts, unsigned joints, unsigned idx, uint32_t nidx)
{
    light(state(s, vs), l, lv, uvoff);
    static void (SDLCALL *base)(GLenum, GLuint, GLuint);
    base = base ? base : (void (SDLCALL *)(GLenum, GLuint, GLuint))SDL_GL_GetProcAddress("glBindBufferBase");
    base(0x8A11, 0, joints); /* GL_UNIFORM_BUFFER */
    glBindVertexArray(g.vao_skin);
    for (GLuint i = 0; i < 5; i++) {
        glEnableVertexAttribArray(i);
    }
    glBindBuffer(GL_ARRAY_BUFFER, pos);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 12, NULL);
    glBindBuffer(GL_ARRAY_BUFFER, verts);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(NvSkinVertex), (void *)offsetof(NvSkinVertex, nrm));
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(NvSkinVertex), (void *)offsetof(NvSkinVertex, uv));
    glVertexAttribPointer(3, 4, GL_UNSIGNED_SHORT, GL_FALSE, sizeof(NvSkinVertex), (void *)offsetof(NvSkinVertex, weight));
    glVertexAttribPointer(4, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(NvSkinVertex), (void *)offsetof(NvSkinVertex, joint));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx);
    draw_elements(s, vs, (GLsizei)nidx);
}

void nv_gpu_draw_lit(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned verts,
                     unsigned idx, uint32_t nidx)
{
    lit(2, s, l, lv, uvoff, verts, idx, nidx);
}

void nv_gpu_draw_skin(const NvState *s, const NvLight *l, const float lv[16], const float uvoff[2], unsigned pos,
                      unsigned verts, unsigned joints, unsigned idx, uint32_t nidx)
{
    skin(3, s, l, lv, uvoff, pos, verts, joints, idx, nidx);
}

bool nv_gpu_shines(void)
{
    return SDL_getenv("NV_CPU") == NULL && SDL_getenv("NV_NOSHINE") == NULL;
}

void nv_gpu_draw_shine(const NvState *s, const NvShine *l, const float lv[16], const float uvoff[2], unsigned pos,
                       unsigned verts, unsigned joints, unsigned idx, uint32_t nidx)
{
    NvLight as = { .own = { 0 } };
    SDL_memcpy(&as, l, sizeof(*l));
    if (joints) {
        skin(7, s, &as, lv, uvoff, pos, verts, joints, idx, nidx);
    } else {
        lit(6, s, &as, lv, uvoff, verts, idx, nidx);
    }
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

bool nv_gpu_water(void)
{
    return SDL_getenv("NV_CPU") == NULL;
}

void nv_gpu_draw_water(const NvState *s, const NvWater *l, const float lv[16], unsigned wave, unsigned verts, unsigned idx,
                       uint32_t nidx)
{
    static void (SDLCALL *base)(GLenum, GLuint, GLuint);
    base = base ? base : (void (SDLCALL *)(GLenum, GLuint, GLuint))SDL_GL_GetProcAddress("glBindBufferBase");
    GLuint p = state(s, 5);
    glUniformMatrix4fv(glGetUniformLocation(p, "u_lv"), 1, GL_FALSE, lv);
    glUniform4fv(glGetUniformLocation(p, "u_light"), 3, l->by);
    base(0x8A11, 0, wave); /* GL_UNIFORM_BUFFER */
    glBindVertexArray(g.vao_lit);
    glBindBuffer(GL_ARRAY_BUFFER, verts);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, pos));
    glVertexAttribPointer(1, 4, GL_SHORT, GL_FALSE, sizeof(NwVifVertex), (void *)offsetof(NwVifVertex, tex));
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, idx);
    draw_elements(s, 5, (GLsizei)nidx);
}

bool nv_gpu_particles(void)
{
    return SDL_getenv("NV_CPU") == NULL && SDL_getenv("NV_CPU_PARTICLES") == NULL;
}

void nv_gpu_draw_particles(const NvState *s, const float lv[16], const NvParticles *l)
{
    static const float corners[4][4] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } };
    static GLuint vao, corner;
    static void (SDLCALL *base)(GLenum, GLuint, GLuint), (SDLCALL *divisor)(GLuint, GLuint),
        (SDLCALL *instanced)(GLenum, GLsizei, GLenum, const void *, GLsizei);
    if (!vao) {
        base = (void (SDLCALL *)(GLenum, GLuint, GLuint))SDL_GL_GetProcAddress("glBindBufferBase");
        divisor = (void (SDLCALL *)(GLuint, GLuint))SDL_GL_GetProcAddress("glVertexAttribDivisor");
        instanced = (void (SDLCALL *)(GLenum, GLsizei, GLenum, const void *, GLsizei))SDL_GL_GetProcAddress("glDrawElementsInstanced");
        glGenVertexArrays(1, &vao);
        corner = nv_gpu_buffer(corners, sizeof(corners));
    }
    GLuint p = state(s, 4);
    glUniformMatrix4fv(glGetUniformLocation(p, "u_lv"), 1, GL_FALSE, lv);
    glUniform4f(glGetUniformLocation(p, "u_list"), l->gravity, l->time, 0, 0);
    glUniform4fv(glGetUniformLocation(p, "u_uv"), 2, l->uv[0]);
    base(0x8A11, 0, l->table); /* GL_UNIFORM_BUFFER */
    glBindVertexArray(vao);
    for (GLuint i = 0; i < 3; i++) {
        glEnableVertexAttribArray(i);
        divisor(i, i < 2);
    }
    glBindBuffer(GL_ARRAY_BUFFER, l->data);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 32, NULL);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 32, (void *)16);
    glBindBuffer(GL_ARRAY_BUFFER, corner);
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, 16, NULL);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, g.quads);
    instanced(GL_TRIANGLES, 6, GL_UNSIGNED_INT, NULL, (GLsizei)l->count);
}
