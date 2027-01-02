#include "render.h"

#include <math.h>
#include <string.h>

#include <SDL3/SDL.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "data/image_tables.h"
#include "gfx/vu.h"
#include "gpu.h"
#include "overlay.h"
#include "platform/log.h"

/* Everything but the plain triangle geoms (nine draws in ten) is transformed here and drawn in clip space. */
typedef float nv4 __attribute__((vector_size(16)));
typedef int32_t nv4i __attribute__((vector_size(16)));

static struct {
    const NwPacket *p;
    uint64_t seq;
    NwGpuJob *jobs;
    uint32_t jobcap;
    int width, height; /* the back buffer's, in GS pixels */
    bool back;         /* the draws go to the back buffer; the other targets are not made yet */
    int target, shadows; /* the target's address, and that of the volume shadows' mask: the frame's stencil here */
    const NwWaves *waves;
    unsigned gpu_waves; /* the GPU's copy, 0 none yet */
    float (*joints)[16];
    uint32_t jointcap;
    uint32_t fog_end; /* the draws before this command are under the frame's fog */
    bool dark;      /* the fog is nv_dark's */
    bool hazy;      /* the fog has a colour that shows */
    bool negative;  /* the fog has a part that turns the frame into its negative: the X-rays */
    float fog_step; /* of GS depth, from one of fog's to the next */
    uint8_t fog[2][NV_FOG_SIZE][4]; /* nv_gpu_fog's */
    uint32_t cmd;
    struct {
        const NwGpuTex *tex, *clut;
        unsigned gpu;
    } recoloured[1024]; /* textures under another's palette (a character's shadow: four to an animation) */
    uint32_t view; /* whose screen it is */
    float screen[16];
    struct {
        uint32_t first, count;
        unsigned gpu;
    } palette; /* the joints the GPU got last */
    struct {
        const NwPtlList *list;
        unsigned gpu;
    } tables[16]; /* the particle tables the GPU has this frame */
    uint32_t ntables;
    unsigned snapshot; /* the picture behind the pause screen, 0 none */
    bool snapped;
    unsigned copy; /* nv_gpu_frame_copy's, 0 none */
    int taken;     /* the target the game itself copied the frame to, whose copy it is; 0 none */
    uint32_t copied, drawn, copies; /* the last draws that read it and that drew at all, their commands + 1 */
    bool tinted;   /* NV_STENCIL_ONCE left its counts in the stencil */
    float part[2]; /* of the frame's width, from and to */
    NvStats stats;
} nv = { .width = 640, .height = 256, .back = true };

static nv4 nv_load(const float *p)
{
    nv4 v;
    memcpy(&v, p, sizeof(v));
    return v;
}

static inline void nv_put(float *to, nv4 v)
{
    memcpy(to, &v, sizeof(v));
}

/* c as bytes, cut to 0-255. NEON's results stay in NEON: moving each to the ARM side stalls it. */
static inline void nv_put_bytes(uint8_t to[4], nv4 c)
{
#ifdef __ARM_NEON
    uint16x4_t h = vqmovn_u32(vcvtq_u32_f32((float32x4_t)c));
    vst1_lane_u32((uint32_t *)(void *)to, vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(h, h))), 0);
#else
    for (int k = 0; k < 4; k++) {
        to[k] = (uint8_t)(c[k] < 0.0f ? 0.0f : c[k] > 255.0f ? 255.0f : c[k]);
    }
#endif
}

bool nv_render_init(void)
{
    return nv_gpu_init();
}

const NwPacket *nv_render_packet(void)
{
    return nv.p;
}

NvStats nv_render_stats(void)
{
    return nv.stats;
}

static void nv_recoloured_free(const NwGpuTex *t)
{
    for (size_t i = 0; i < SDL_arraysize(nv.recoloured); i++) {
        if (nv.recoloured[i].gpu && (nv.recoloured[i].tex == t || nv.recoloured[i].clut == t)) {
            nv_gpu_texture_free(nv.recoloured[i].gpu);
            nv.recoloured[i].gpu = 0;
        }
    }
}

static unsigned nv_recoloured(const NwGpuTex *t, const NwGpuTex *clut, unsigned own)
{
    size_t slot = SDL_arraysize(nv.recoloured);
    for (size_t i = 0; i < SDL_arraysize(nv.recoloured); i++) {
        if (!nv.recoloured[i].gpu) {
            slot = i;
        } else if (nv.recoloured[i].tex == t && nv.recoloured[i].clut == clut) {
            return nv.recoloured[i].gpu;
        }
    }
    if (slot == SDL_arraysize(nv.recoloured) || !t->tex.nlevels || !t->tex.ncolours || !clut->tex.ncolours) {
        return 0;
    }
    nv.recoloured[slot].tex = t;
    nv.recoloured[slot].clut = clut;
    return nv.recoloured[slot].gpu = nv_gpu_texture_recoloured(own, &t->tex, &clut->tex);
}

static void nv_skin_free(NwGpuSkin *sk);

static void nv_job(const NwGpuJob *job)
{
    NwGpuMesh *m = job->obj;
    NwGpuTex *t = job->obj;
    NwGpuSkin *sk = job->obj;
    NwGpuSprites *sp = job->obj;
    switch (job->op) {
    case NW_GPU_UPLOAD_MESH:
        if (m->mesh.nverts && m->mesh.ntris) {
            m->vbo = nv_gpu_buffer(m->mesh.verts, (size_t)m->mesh.nverts * sizeof(*m->mesh.verts));
            m->ibo = nv_gpu_indices(m->mesh.tris, m->mesh.ntris * 3, m->mesh.nverts);
        }
        break;
    case NW_GPU_UPLOAD_TEX:
        t->gl.index = t->tex.nlevels ? nv_gpu_texture(&t->tex, NULL) : 0;
        break;
    case NW_GPU_UPLOAD_SKIN:
        if (sk->skin.nverts && sk->skin.ntris) {
            sk->ibo = nv_gpu_indices(sk->skin.tris, sk->skin.ntris * 3, sk->skin.nverts);
        }
        break;
    case NW_GPU_UPLOAD_SPRITES:
        break;
    case NW_GPU_FREE_MESH:
        nv_gpu_buffer_free(m->vbo);
        nv_gpu_buffer_free(m->ibo);
        nw_vif_free(&m->mesh);
        SDL_free(m);
        break;
    case NW_GPU_FREE_TEX:
        nv_recoloured_free(t);
        nv_gpu_texture_free(t->gl.index);
        nw_tex_free(&t->tex);
        SDL_free(t);
        break;
    case NW_GPU_FREE_SKIN:
        nv_skin_free(sk);
        nv_gpu_buffer_free(sk->ibo);
        nw_vif_skin_free(&sk->skin);
        SDL_free(sk);
        break;
    case NW_GPU_FREE_SPRITES:
        nw_vif_sprites_free(&sp->sprites);
        SDL_free(sp);
        break;
    case NW_GPU_FREE_HOST:
        SDL_free(job->obj);
        break;
    }
}

static void nv_mul(float out[16], const float a[16], const float b[16])
{
    nv4 b0 = nv_load(b), b1 = nv_load(b + 4), b2 = nv_load(b + 8), b3 = nv_load(b + 12), t[4];
    for (int i = 0; i < 4; i++) {
        t[i] = b0 * a[i * 4] + b1 * a[i * 4 + 1] + b2 * a[i * 4 + 2] + b3 * a[i * 4 + 3];
    }
    memcpy(out, t, sizeof(t));
}

/* As backend.c's nw_be_gs: GS coordinates to clip space. */
static void nv_gs(const NwView *v, float g[16])
{
    memset(g, 0, 16 * sizeof(float));
    g[0] = 1.0f / (8.0f * (float)nv.width);
    g[5] = -1.0f / (8.0f * (float)nv.height);
    g[10] = -2.0f / 8388607.0f;
    g[12] = -(float)v->xyoffset[0] / (8.0f * (float)nv.width) - 1.0f;
    g[13] = (float)v->xyoffset[1] / (8.0f * (float)nv.height) + 1.0f;
    g[14] = 1.0f;
    g[15] = 1.0f;
}

static void nv_screen(const NwView *v, float out[16])
{
    float g[16];
    nv_gs(v, g);
    nv_mul(out, v->vs, g);
}

typedef struct NvMaterial {
    NwMtlState gs;
    float diffuse[4], uvoff[2], row[2], vu[8];
    const NwGpuTex *tex;
    unsigned gpu, own;  /* tex's, or a recoloured one; tex's */
    bool picture;       /* the pause screen's */
    const NwSurf *surf; /* it reads the frame: drawn as a tint over what is there, without the ripples */
    bool glass;         /* or it does read it: gpu is a copy, the texcoords how far it is bent */
    bool shadows; /* the volume shadows' mask */
} NvMaterial;

/* What the alphas of a mesh or a texture span, in GS units (0x80 = 1.0); edges: only a cutout's rims are in between. It
 * tells the draws that need no blend and no test, which the GPU does many times faster. */
typedef struct NvAlpha {
    uint8_t min, max;
    bool edges;
} NvAlpha;

#define NV_ALPHA_KNOWN 0x80000000u

static NvAlpha nv_alpha_unpack(uint32_t a)
{
    return (NvAlpha){ (uint8_t)a, (uint8_t)(a >> 8), a >> 16 & 1 };
}

static NvAlpha nv_mesh_alpha(const NwGpuMesh *shared)
{
    NwGpuMesh *m = (NwGpuMesh *)shared;
    if (!m->alpha) {
        uint32_t lo = 255, hi = 0;
        for (uint32_t i = 0; i < m->mesh.nverts; i++) {
            uint32_t a = m->mesh.verts[i].col[3];
            lo = SDL_min(lo, a);
            hi = SDL_max(hi, a);
        }
        m->alpha = NV_ALPHA_KNOWN | lo | hi << 8;
    }
    return nv_alpha_unpack(m->alpha);
}

static uint32_t nv_texel_alpha(const NwTex *t, const NwTex *clut)
{
    uint32_t count[256] = { 0 }, lo = 255, hi = 0, between = 0;
    if (!t->tcc) {
        return NV_ALPHA_KNOWN | 0x8080u;
    }
    const uint32_t n = t->levels[0].width * t->levels[0].height;
    for (uint32_t i = 0; i < n; i++) {
        count[t->ncolours ? t->levels[0].texels[i] : t->levels[0].texels[i * 4 + 3]]++;
    }
    for (uint32_t i = 0; i < 256; i++) {
        if (count[i]) {
            uint32_t a = t->ncolours ? clut->clut[i][3] : i;
            lo = SDL_min(lo, a);
            hi = SDL_max(hi, a);
            between += a > 8 && a < 120 ? count[i] : 0;
        }
    }
    return NV_ALPHA_KNOWN | lo | hi << 8 | (uint32_t)(between * 8 < n) << 16;
}

static NvAlpha nv_tex_alpha(const NwGpuTex *shared)
{
    NwGpuTex *t = (NwGpuTex *)shared;
    if (!t->alpha) {
        t->alpha = t->tex.nlevels ? nv_texel_alpha(&t->tex, &t->tex) : NV_ALPHA_KNOWN | 0xFF00u;
    }
    return nv_alpha_unpack(t->alpha);
}

static NvMaterial nv_material(const NwCmd *c)
{
    NvMaterial m = { .gs = { .ztst = 2 } };
    if (c->mtl != NW_MTL_NONE) {
        const NwMtlSnap *s = &nv.p->mtls[c->mtl];
        m.gs = s->gs;
        memcpy(m.diffuse, s->diffuse, sizeof(m.diffuse));
        memcpy(m.vu, s->vu, sizeof(m.vu));
        m.uvoff[0] = s->vu[0];
        m.uvoff[1] = s->vu[1];
        m.row[0] = (float)s->row[0];
        m.row[1] = (float)s->row[1];
        m.tex = s->surf.addr ? NULL : s->tex;
        m.gpu = m.tex ? m.tex->gl.index : 0;
        m.own = m.gpu;
        m.surf = s->surf.addr ? &s->surf : NULL;
    }
    return m;
}

/* The passes a material's test needs, as nw_mtl_passes; the GS's units (0x80 = 1.0) go into the colour's scale. */
static const NvAlpha nv_alpha_any = { 0, 255, false };

static NvAlpha nv_one_alpha(uint8_t a)
{
    return (NvAlpha){ a, a, false };
}

static NwVuProgram nv_program_of(const NwVuProg *mpg, bool skin);

static uint32_t nv_states(const NwCmd *c, const NvMaterial *m, NvAlpha va, NvState out[2])
{
    NvState s = { .zalways = m->gs.ztst < 2, .zwrite = !m->gs.zmsk, .alpha_write = true };
    const int32_t *sc = nv.p->views[c->view].scissor;
    s.scissor[0] = SDL_clamp(sc[0] * NV_WIDTH / nv.width, 0, NV_WIDTH - 1);
    s.scissor[1] = SDL_clamp(sc[1] * NV_HEIGHT / nv.height, 0, NV_HEIGHT - 1);
    s.scissor[2] = SDL_clamp((sc[2] + 1) * NV_WIDTH / nv.width - 1, 0, NV_WIDTH - 1);
    s.scissor[3] = SDL_clamp((sc[3] + 1) * NV_HEIGHT / nv.height - 1, 0, NV_HEIGHT - 1);
    s.blend = m->gs.abe && nw_mtl_blend(m->gs.alpha, &s.mode);
    s.tex = m->gpu;
    s.clamp_u = m->gs.wms != 0;
    s.clamp_v = m->gs.wmt != 0;
    s.linear = m->gs.mmag != 0;
    float rgb = s.tex ? 255.0f / 128.0f : 1.0f;
    s.scale[0] = s.scale[1] = s.scale[2] = rgb;
    s.scale[3] = s.tex ? 255.0f / 128.0f * 255.0f / 128.0f : 255.0f / 128.0f;
    s.ref = ((float)m->gs.aref - 0.5f) / 128.0f;
    if (nv.cmd < nv.fog_end && !(s.blend && s.mode.as_colour)) {
        s.fog = s.blend && s.mode.dst == NW_BLEND_ONE ? NV_FOG_DIM : NV_FOG_MIX;
    }
    if (c->op == NW_CMD_VERTS && c->stencil) { /* a shadow's volume: counted where the scene is behind it */
        s.depth_only = true;
        s.blend = s.zwrite = s.alpha_write = false;
        s.tex = 0;
        s.fog = NV_FOG_NONE;
        s.stencil = c->stencil > 0 ? NV_STENCIL_MORE : NV_STENCIL_LESS;
        out[0] = s;
        return 1;
    }
    if (m->shadows) {
        s.stencil = NV_STENCIL_IN;
        s.zwrite = s.alpha_write = false;
        s.fog = NV_FOG_NONE;
        out[0] = s;
        return 1;
    }
    if (m->picture) { /* the frame's alpha is not the picture's to change */
        s.blend = s.alpha_write = false;
        s.fog = NV_FOG_NONE;
        out[0] = s;
        return 1;
    }
    if (m->glass) { /* the copy's alpha does not count */
        s.glass = true;
        s.linear = s.clamp_u = s.clamp_v = true;
        s.scale[3] = 255.0f / 128.0f;
    }
    if (m->surf && !m->glass) { /* nv_tint made its colours */
        s.blend = s.twice = true;
        s.fog = NV_FOG_NONE;
        s.stencil = NV_STENCIL_ONCE; /* the game lays the near side over the far one, all of the same copy of the frame */
        nv.tinted = true;
        s.scale[0] = s.scale[1] = s.scale[2] = s.scale[3] = 1.0f;
        out[0] = s;
        if (nv.cmd >= nv.fog_end || !nv.hazy) {
            return 1;
        }
        /* The frame has its fog already, whose own colour the tint is not meant for: that much of it back. */
        s.twice = false;
        s.mode = (NwMtlBlend){ NW_BLEND_ADD, NW_BLEND_SRC_ALPHA, NW_BLEND_ONE, false };
        s.zwrite = false;
        s.fog = NV_FOG_MIX;
        s.stencil = NV_STENCIL_AGAIN;
        s.scale[0] = s.scale[1] = s.scale[2] = 0.0f;
        out[1] = s;
        return 2;
    }
    /* A recoloured texture's alphas are not known. */
    NvAlpha ta = !m->tex ? (NvAlpha){ 128, 128, false } : m->gpu != m->own ? (NvAlpha){ 0, 255, false } : nv_tex_alpha(m->tex);
    const uint32_t lo = (uint32_t)va.min * ta.min / 128, hi = (uint32_t)va.max * ta.max / 128;
    const bool mix = s.blend && s.mode.op == NW_BLEND_ADD && s.mode.src == NW_BLEND_SRC_ALPHA &&
                     s.mode.dst == NW_BLEND_ONE_MINUS_SRC_ALPHA;
    if (mix && lo >= 126) {
        s.blend = false; /* all of it opaque */
    }
    out[0] = s;
    /* Every material's test is GEQUAL in the game's data. */
    if (!m->gs.ate || m->gs.atst == 1 || m->gs.aref == 0 || lo >= m->gs.aref) {
        return 1;
    }
    if (hi < m->gs.aref) { /* none passes */
        out[0].zwrite = out[0].alpha_write = false;
        /* The game's fog goes by the Z in the frame, which a pane leaves alone: it has the fog of what is behind it. Only the
         * X-rays tell, where it may be past the change; the rest is near enough what it is on. */
        out[0].fog_far = nv.negative && mix && va.min == va.max && c->op == NW_CMD_DRAW &&
                         nv_program_of(c->mpg, false) == NW_VU_TRICU;
        return m->gs.afail & 1;
    }
    if (mix && ta.edges && va.min >= 126 && m->gs.afail & 1 && !m->gs.zmsk) {
        out[0].test = NV_TEST_PASS; /* a cutout: its rims, blended, are the second pass's only pixels */
        out[0].ref = SDL_min(s.ref, 0.5f);
        return 1;
    }
    /* A mesh's glow hides what comes behind it where it is strongest, as the weather boss's bolts do. */
    bool additive = s.blend && s.mode.dst == NW_BLEND_ONE && c->op != NW_CMD_DRAW;
    if (m->gs.afail & 1 && (m->gs.zmsk || additive)) {
        out[0].zwrite = false; /* both passes write the colour alone */
        return 1;
    }
    out[0].test = NV_TEST_PASS;
    if (!(m->gs.afail & 1)) {
        return 1;
    }
    out[1] = s;
    out[1].test = NV_TEST_FAIL;
    out[1].zwrite = out[1].alpha_write = false;
    return 2;
}

static uint8_t nv_byte(float v)
{
    return (uint8_t)(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v);
}

/* What reads the frame gets a copy of it, one for all such draws in a row: retail's read what the ones before them drew,
 * a pixel late. Each copy is a millisecond of the RSX's, so past a few a frame they are not taken again. */
#define NV_COPIES 3

static void nv_copy(void)
{
    nv.copy = nv_gpu_frame_copy();
    nv.copies++;
    nv.stats.copies++;
    nv.taken = 0;
}

/* The game's own copy for its glass characters (DoGlass), before they are drawn: the water boss and a fading Crash are
 * drawn as they are first and then as glass, which is not to show them a second time, bent. */
static void nv_take(const NwPacket *p, uint32_t at)
{
    for (uint32_t i = at + 1; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        if ((c->op == NW_CMD_SKIN || c->op == NW_CMD_DRAW) && c->mtl != NW_MTL_NONE && p->mtls[c->mtl].surf.addr == nv.target &&
            nv_program_of(c->mpg, c->op == NW_CMD_SKIN) == (c->op == NW_CMD_SKIN ? NW_VU_SKNGLASS : NW_VU_TRIGLASS)) {
            nv_copy();
            nv.taken = nv.copy ? nv.target : 0;
            return;
        }
    }
}

static void nv_glass(NvMaterial *m)
{
    if (!m->surf || (nv.shadows && m->surf->addr == nv.shadows)) {
        return;
    }
    const bool taken = nv.taken && m->surf->addr == nv.taken;
    if (!taken && (!nv.copy || nv.taken || (nv.copied != nv.drawn && nv.copies < NV_COPIES))) {
        nv_copy();
    }
    if (nv.copy) {
        nv.copied = nv.cmd + 1;
        m->glass = true;
        m->gpu = m->own = nv.copy;
    }
}

/* What the glass's texcoords, in parts of the game's texture, are of the frame. */
static void nv_glass_scale(const NvMaterial *m, float out[2])
{
    out[0] = m->vu[2] * (float)m->surf->tw / (float)nv.width;
    out[1] = m->vu[2] * (float)m->surf->th / (float)nv.height;
}

/* A copy of the frame x colour, laid over the frame it came from: what is there x (1 + alpha x (colour - 1)). */
static void nv_tint(const NvMaterial *m, NvVertex *v, uint32_t n)
{
    bool mix = m->gs.abe && m->gs.alpha == 0x44;
    for (uint32_t i = 0; i < n; i++) {
        float a = mix ? SDL_min((float)v[i].col[3] / 128.0f, 1.0f) : 1.0f, all = 0.0f;
        for (int k = 0; k < 3; k++) {
            float t = 1.0f + a * ((float)v[i].col[k] / 128.0f - 1.0f);
            v[i].col[k] = (uint8_t)(t * 127.5f + 0.5f);
            all += t;
        }
        v[i].col[3] = nv_byte((1.0f - all / 3.0f) * 255.0f); /* nv_states' second pass */
    }
}

/* v's colours are tinted already where the material reads the frame. */
static void nv_draw_made(const NwCmd *c, const NvMaterial *m, NvAlpha va, const NvVertex *v, uint32_t n, unsigned idx,
                         uint32_t nidx)
{
    NvState s[2];
    uint32_t passes = nv_states(c, m, va, s);
    for (uint32_t k = 0; k < passes; k++) {
        nv_gpu_draw(&s[k], v, n, idx, nidx);
        nv.stats.draws++;
        nv.stats.tris += nidx / 3;
    }
}

static void nv_draw(const NwCmd *c, const NvMaterial *m, NvAlpha va, NvVertex *v, uint32_t n, unsigned idx, uint32_t nidx)
{
    if (m->surf) {
        nv_tint(m, v, n);
    }
    nv_draw_made(c, m, va, v, n, idx, nidx);
}

static void nv_clear(const NwCmd *c)
{
    if (!(c->clear.mask & 1) && c->clear.z == 0 && !nv.stats.draws) {
        return; /* a new scene's Z is that already */
    }
    NvMaterial m = { .gs = { .ztst = 1, .zmsk = !(c->clear.mask & 2) } };
    NvState s[2];
    nv_states(c, &m, nv_alpha_any, s);
    s[0].depth_only = !(c->clear.mask & 1);
    NvVertex *v = nv_gpu_verts(4);
    if (!v) {
        return;
    }
    float z = 1.0f - 2.0f * (float)c->clear.z / 8388607.0f;
    s[0].scale[3] = 1.0f;
    for (int k = 0; k < 4; k++) {
        v[k] = (NvVertex){ { k & 1 ? 1.0f : -1.0f, k & 2 ? -1.0f : 1.0f, z, 1.0f }, { 0 }, { 0 } };
        memcpy(v[k].col, c->clear.rgba, 4);
    }
    nv_gpu_draw(&s[0], v, 4, NV_QUADS, 6);
}

/* A paused game does not draw its scene: retail copies the last picture into a texture and draws that, in a corner. Here
 * the picture itself is kept, as the game's thread pauses. */
extern volatile int Paused;

static void nv_pause_picture(void)
{
    if (nv.snapped != (Paused != 0)) {
        nv.snapped = Paused != 0;
        nv.snapshot = nv_gpu_keep(nv.snapped);
    }
}

/* The game's copy, which is not made: the part of the frame it takes is what the picture's rectangles show. */
static void nv_pause_part(const NwCmd *c)
{
    const NwMtlSnap *m = c->mtl != NW_MTL_NONE ? &nv.p->mtls[c->mtl] : NULL;
    if (m && m->surf.addr < 0 && nv.width > 0) {
        const float all = (float)m->surf.tw / (float)nv.width;
        nv.part[0] = SDL_clamp(c->rect.st[0] * all, 0.0f, 1.0f);
        nv.part[1] = SDL_clamp(c->rect.st[2] * all, 0.0f, 1.0f);
    }
}

static void nv_rect(const NwCmd *c)
{
    NvMaterial m = nv_material(c);
    const bool picture = m.surf && m.surf->addr > 0 && !m.gs.abe && nv.snapshot;
    const float from = picture ? nv.part[0] : 0.0f, across = picture ? nv.part[1] - nv.part[0] : 1.0f;
    if (picture) {
        m.surf = NULL;
        m.picture = true;
        m.gpu = m.own = nv.snapshot;
        m.gs.wms = m.gs.wmt = 1;
    }
    float g[16];
    NvVertex *v = nv_gpu_verts(4);
    if (!v) {
        nv.stats.dropped++;
        return;
    }
    nv_gs(&nv.p->views[c->view], g);
    for (int k = 0; k < 4; k++) {
        float x = (float)c->rect.xy[k & 1 ? 2 : 0], y = (float)c->rect.xy[k & 2 ? 3 : 1];
        v[k] = (NvVertex){ { x * g[0] + g[12], y * g[5] + g[13], 1.0f, 1.0f },
                           { from + across * c->rect.st[k & 1 ? 2 : 0], c->rect.st[k & 2 ? 3 : 1] }, { 0 } };
        memcpy(v[k].col, c->rect.rgba, 4);
    }
    nv_draw(c, &m, nv_one_alpha(c->rect.rgba[3]), v, 4, NV_QUADS, 6);
}

/* A triangle geom's vertex through its program (gfx/vu.c's vertex shader). */
typedef struct NvLit {
    NwVuObject o;
    NwVuProgram program;
    const NvMaterial *m;
    float row[2];
} NvLit;

static void nv_light(const NvLit *l, const float n[3], float lit[3])
{
    const NwVuObject *o = &l->o;
    lit[0] = o->ambient[0];
    lit[1] = o->ambient[1];
    lit[2] = o->ambient[2];
    for (int i = 0; i < 3; i++) {
        float d = o->lightdir[i][0] * n[0] + o->lightdir[i][1] * n[1] + o->lightdir[i][2] * n[2];
        if (d > 0.0f) {
            for (int k = 0; k < 3; k++) {
                lit[k] += o->lightcol[i][k] * d;
            }
        }
    }
}

static void nv_vertex(const NvLit *l, NvVertex *to, const float pos[4], const float tex[4], const uint8_t col[4])
{
    NvVertex vertex, *out = &vertex;
    const NvMaterial *m = l->m;
    const float *lv = l->o.lv;
    float n[3] = { pos[3], tex[2] / 4096.0f, tex[3] / 4096.0f }, y = pos[1], lit[3];
    out->uv[0] = (tex[0] + l->row[0]) / 4096.0f;
    out->uv[1] = (tex[1] + l->row[1]) / 4096.0f;
    memcpy(out->col, col, 4);
    switch (l->program) {
    case NW_VU_TRIC:
        nv_light(l, n, lit);
        for (int k = 0; k < 3; k++) {
            out->col[k] = nv_byte((float)col[k] + m->diffuse[k] * lit[k]);
        }
        break;
    case NW_VU_TRICDV:
        nv_light(l, n, lit);
        for (int k = 0; k < 3; k++) {
            out->col[k] = nv_byte((float)col[k] * lit[k]);
        }
        out->uv[0] += m->uvoff[0];
        out->uv[1] += m->uvoff[1];
        break;
    case NW_VU_TRICA:
        out->col[3] = 0; /* the lights' w is 0 */
        break;
    case NW_VU_TRIXUV:
    case NW_VU_TRIGLASS:
        for (int k = 0; k < 4; k++) {
            out->col[k] = nv_byte(m->diffuse[k]);
        }
        for (int k = 0; k < 2; k++) {
            const float *u = l->o.uv[k];
            out->uv[k] = u[0] * n[0] + u[1] * n[1] + u[2] * n[2] + l->o.uv[3][k];
        }
        break;
    case NW_VU_WATER:
    case NW_VU_WATERUV: {
        const float *wave = nv.waves ? nv.waves->wave[(int)tex[2] & 31] : (const float[4]){ 0 };
        y += wave[3];
        if (l->program == NW_VU_WATER) {
            for (int k = 0; k < 4; k++) {
                out->col[k] = nv_byte(m->diffuse[k]);
            }
            out->uv[0] = out->uv[1] = 0.0f;
        }
        out->uv[0] += wave[0] * m->vu[2];
        out->uv[1] += wave[1] * m->vu[2];
        break;
    }
    default:
        break;
    }
    nv4 r = nv_load(lv) * pos[0] + nv_load(lv + 4) * y + nv_load(lv + 8) * pos[2] + nv_load(lv + 12);
    memcpy(out->pos, &r, sizeof(r));
    *to = vertex;
}

/* The view's matrix to clip space, which most draws share. */
static const float *nv_view(uint32_t view)
{
    if (nv.view != view) {
        nv.view = view;
        nv_screen(&nv.p->views[view], nv.screen);
    }
    return nv.screen;
}

/* nw_vu_program and nw_vu_skin_program go by the name; the packages stay where they are. */
static NwVuProgram nv_program_of(const NwVuProg *mpg, bool skin)
{
    static struct {
        const NwVuProg *mpg;
        NwVuProgram program[2];
    } known[32];
    static uint32_t n;
    for (uint32_t i = 0; i < n; i++) {
        if (known[i].mpg == mpg) {
            return known[i].program[skin];
        }
    }
    const char *name = mpg ? mpg->name : NULL;
    if (n < SDL_arraysize(known)) {
        known[n].mpg = mpg;
        known[n].program[0] = nw_vu_program(name);
        known[n++].program[1] = nw_vu_skin_program(name);
    }
    return skin ? nw_vu_skin_program(name) : nw_vu_program(name);
}

static void nv_object(const NwCmd *c, NwVuProgram program, NwVuObject *o)
{
    memset(o, 0, sizeof(*o));
    nv_mul(o->lv, c->local, nv_view(c->view));
    if (c->light == NW_LIGHT_NONE) {
        return;
    }
    if (program == NW_VU_TRIXUV || program == NW_VU_SKINXUV || program == NW_VU_TRIGLASS || program == NW_VU_SKNGLASS) {
        nw_vu1init_uv(o, c->local, &nv.p->lights[c->light]);
    } else {
        nw_vu1init_lights(o, c->local, &nv.p->lights[c->light]);
    }
}

static void nv_lights(NvLight *out, const NwVuObject *o, const float diffuse[4])
{
    memset(out, 0, sizeof(*out));
    for (int i = 0; i < 3; i++) {
        for (int k = 0; k < 3; k++) {
            out->dir[k][i] = o->lightdir[i][k];
            out->col[i][k] = o->lightcol[i][k];
        }
        out->ambient[i] = o->ambient[i];
    }
    for (int k = 0; k < 4; k++) {
        out->diffuse[k] = SDL_clamp(diffuse[k], 0.0f, 255.0f) / 255.0f;
    }
}

static inline nv4 nv_over(float w)
{
#ifdef __ARM_NEON
    float32x2_t d = vdup_n_f32(w), r = vrecpe_f32(d);
    r = vmul_f32(r, vrecps_f32(d, r));
    r = vmul_f32(r, vrecps_f32(d, r));
    return (nv4)vcombine_f32(r, r);
#else
    const float r = 1.0f / w;
    return (nv4){ r, r, r, r };
#endif
}

static inline void nv_put_uv(float to[2], nv4 v)
{
#ifdef __ARM_NEON
    vst1_f32(to, vget_low_f32((float32x4_t)v));
#else
    to[0] = v[0];
    to[1] = v[1];
#endif
}

/* The gems, the glass and the water, as nv_vertex makes them: one colour, so a vertex is a few products. The Warp
 * Room has thousands of them in view. water.vsm's texcoords go by the pixel, not the surface: w 1 makes them linear
 * across the screen. */
static void nv_shiny(const NwCmd *c, const NvLit *l, NvVertex *v, const NwVifMesh *mesh)
{
    const NvMaterial *m = l->m;
    const nv4 r0 = nv_load(l->o.lv), r1 = nv_load(l->o.lv + 4), r2 = nv_load(l->o.lv + 8), r3 = nv_load(l->o.lv + 12);
    const NwVifVertex *in = mesh->verts;
    const uint32_t n = mesh->nverts;
    NvVertex one = { .col = { nv_byte(m->diffuse[0]), nv_byte(m->diffuse[1]), nv_byte(m->diffuse[2]), nv_byte(m->diffuse[3]) } };
    float bend[2] = { 1.0f, 1.0f };
    if (m->glass) {
        nv_glass_scale(m, bend);
    } else if (m->surf) {
        nv_tint(m, &one, 1);
    }
    uint32_t col;
    memcpy(&col, one.col, sizeof(col));
    if (l->program != NW_VU_WATER) {
        const float (*u)[4] = l->o.uv;
        const float bu = bend[0], bv = bend[1], tu = bu / 4096.0f, tv = bv / 4096.0f;
        const nv4 u0 = { u[0][0] * bu, u[1][0] * bv }, u1 = { u[0][1] * tu, u[1][1] * tv },
                  u2 = { u[0][2] * tu, u[1][2] * tv }, u3 = { u[3][0] * bu, u[3][1] * bv };
        for (uint32_t i = 0; i < n; i++, in++, v++) {
            __builtin_prefetch(in + 6);
            nv_put(v->pos, r0 * in->pos[0] + r1 * in->pos[1] + r2 * in->pos[2] + r3);
            nv_put_uv(v->uv, u0 * in->pos[3] + u1 * (float)in->tex[2] + u2 * (float)in->tex[3] + u3);
            memcpy(v->col, &col, sizeof(col));
        }
        return;
    }
    static const float still[32][4];
    const float (*wave)[4] = nv.waves ? (const float (*)[4])nv.waves->wave : still;
    if (m->surf) { /* no texture */
        for (uint32_t i = 0; i < n; i++, in++, v++) {
            __builtin_prefetch(in + 6);
            nv_put(v->pos, r0 * in->pos[0] + r1 * (in->pos[1] + wave[in->tex[2] & 31][3]) + r2 * in->pos[2] + r3);
            v->uv[0] = v->uv[1] = 0.0f;
            memcpy(v->col, &col, sizeof(col));
        }
        return;
    }
    const NwView *view = &nv.p->views[c->view];
    const float half[2] = { 8.0f * (float)nv.width, 8.0f * (float)nv.height };
    nv4 by = { 0 }, from = { 0 };
    for (int k = 0; k < 2; k++) {
        const float scale = m->vu[4 + k], size = m->vu[6 + k];
        by[k] = k ? -half[k] * scale : half[k] * scale;
        from[k] = (half[k] + (float)view->xyoffset[k] + size * 8.0f - 32768.0f) * scale;
    }
    for (uint32_t i = 0; i < n; i++, in++, v++) {
        __builtin_prefetch(in + 6);
        const float *w = wave[in->tex[2] & 31];
        nv4 p = r0 * in->pos[0] + r1 * (in->pos[1] + w[3]) + r2 * in->pos[2] + r3, uv = nv_load(w) * m->vu[2];
        if (p[3] > 0.0f) {
            const nv4 at = p * nv_over(p[3]);
            uv += at * by + from;
            if (p[3] > 0.01f) {
                p = at;
                p[3] = 1.0f;
            }
        }
        nv_put(v->pos, p);
        nv_put_uv(v->uv, uv);
        memcpy(v->col, &col, sizeof(col));
    }
}

#define NV_GEM_ALPHA 74 /* of 128 */

/* A crystal's or a gem's stone. The PS2 bends the frame behind it, without which it is hardly there: a stone of its own
 * colour, partly seen through, whose sides catch a light as it turns. */
static bool nv_gem(const NwCmd *c, NvLit *l, const NwGpuMesh *mesh, unsigned ibo, uint32_t nidx)
{
    const NwGemInfo *gem = &nv.p->mtls[c->mtl].gem;
    float tint[3] = { 0.80f, 0.92f, 1.0f };
    if (gem->kind == NW_GEM_CRYSTAL) {
        tint[0] = 0.86f;
        tint[1] = 0.28f;
        tint[2] = 1.0f;
    } else if (gem->kind == NW_GEM_COLOUR) {
        const float most = SDL_max(SDL_max(gem->tint[0], gem->tint[1]), SDL_max(gem->tint[2], 0.01f));
        for (int k = 0; k < 3; k++) {
            tint[k] = gem->tint[k] / most;
        }
    }
    const uint32_t n = mesh->mesh.nverts;
    NvVertex *v = nv_gpu_verts(n);
    if (!v) {
        return false;
    }
    const nv4 r0 = nv_load(l->o.lv), r1 = nv_load(l->o.lv + 4), r2 = nv_load(l->o.lv + 8), r3 = nv_load(l->o.lv + 12);
    const float *m = c->local;
    /* The light, in the object's space; the object's size goes out of it below. */
    static const float from[3] = { 0.42f, 0.80f, -0.42f };
    float light[3], size = 0.0f;
    for (int k = 0; k < 3; k++) {
        light[k] = m[k * 4] * from[0] + m[k * 4 + 1] * from[1] + m[k * 4 + 2] * from[2];
        size += light[k] * light[k];
    }
    size = size > 0.0f ? 1.0f / SDL_sqrtf(size) : 0.0f;
    const NwVifVertex *in = mesh->mesh.verts;
    for (uint32_t i = 0; i < n; i++, in++) {
        nv_put(v[i].pos, r0 * in->pos[0] + r1 * in->pos[1] + r2 * in->pos[2] + r3);
        v[i].uv[0] = v[i].uv[1] = 0.0f;
        const float d = (in->pos[3] * light[0] + (float)in->tex[2] * light[1] / 4096.0f +
                         (float)in->tex[3] * light[2] / 4096.0f) * size;
        const float lit = 0.42f + 0.29f * (d + 1.0f), glint = d > 0.7f ? (d - 0.7f) * 2.4f : 0.0f;
        for (int k = 0; k < 3; k++) {
            v[i].col[k] = nv_byte(255.0f * (tint[k] * lit + glint));
        }
        v[i].col[3] = NV_GEM_ALPHA;
    }
    NvMaterial stone = *l->m;
    stone.surf = NULL;
    stone.tex = NULL;
    stone.gpu = stone.own = 0;
    stone.gs.abe = 1;
    stone.gs.alpha = 0x44;
    stone.gs.ate = 0;
    nv_draw_made(c, &stone, nv_one_alpha(NV_GEM_ALPHA), v, n, ibo, nidx);
    return true;
}

/* nv_shiny's water, on the GPU. */
static bool nv_water(const NwCmd *c, const NvLit *l, const NwGpuMesh *mesh, unsigned ibo, uint32_t nidx)
{
    static const float still[32][4];
    if (!nv.gpu_waves) {
        nv.gpu_waves = nv_gpu_frame_data(nv.waves ? nv.waves->wave : still, sizeof(still));
        if (!nv.gpu_waves) {
            return false;
        }
    }
    const NvMaterial *m = l->m;
    NvVertex one = { .col = { nv_byte(m->diffuse[0]), nv_byte(m->diffuse[1]), nv_byte(m->diffuse[2]), nv_byte(m->diffuse[3]) } };
    NvWater w = { .by = { 0 } };
    if (m->glass) {
        float bend[2];
        nv_glass_scale(m, bend);
        w.share = bend[0];
        w.share_v = bend[1];
        w.most[0] = w.most[1] = 1e6f;
    } else if (m->surf) { /* no texture */
        nv_tint(m, &one, 1);
    } else {
        const NwView *view = &nv.p->views[c->view];
        const float half[2] = { 8.0f * (float)nv.width, 8.0f * (float)nv.height };
        for (int k = 0; k < 2; k++) {
            const float scale = m->vu[4 + k], size = m->vu[6 + k];
            w.by[k] = k ? -half[k] * scale : half[k] * scale;
            w.from[k] = (half[k] + (float)view->xyoffset[k] + size * 8.0f - 32768.0f) * scale;
            w.most[k] = 1e6f; /* the game's holds the last pixel, which by the vertex bends all of a large triangle */
        }
        w.share = w.share_v = m->vu[2];
    }
    for (int k = 0; k < 4; k++) {
        w.col[k] = (float)one.col[k] / 255.0f;
    }
    NvState s[2];
    const uint32_t passes = nv_states(c, m, nv_one_alpha(nv_byte(m->diffuse[3])), s);
    for (uint32_t k = 0; k < passes; k++) {
        nv_gpu_draw_water(&s[k], &w, l->o.lv, nv.gpu_waves, mesh->vbo, ibo, nidx);
        nv.stats.draws++;
        nv.stats.tris += nidx / 3;
    }
    return true;
}

/* A mesh's or a skin's texture by its normals: its shine, or the frame behind glass. */
static void nv_shine(const NwCmd *c, const NvMaterial *m, const NwVuObject *o, unsigned pos, unsigned verts, unsigned joints,
                     unsigned ibo, uint32_t nidx)
{
    float bend[2] = { 1.0f, 1.0f };
    if (m->glass) {
        nv_glass_scale(m, bend);
    }
    NvShine l;
    for (int k = 0; k < 4; k++) {
        l.u[k] = o->uv[0][k] * bend[0];
        l.v[k] = o->uv[1][k] * bend[1];
        l.col[k] = (float)nv_byte(m->diffuse[k]) / 255.0f;
    }
    const float offset[2] = { o->uv[3][0] * bend[0], o->uv[3][1] * bend[1] };
    NvState s[2];
    const uint32_t passes = nv_states(c, m, nv_one_alpha(nv_byte(m->diffuse[3])), s);
    for (uint32_t k = 0; k < passes; k++) {
        nv_gpu_draw_shine(&s[k], &l, o->lv, offset, pos, verts, joints, ibo, nidx);
        nv.stats.draws++;
        nv.stats.tris += nidx / 3;
    }
}

static void nv_mesh(const NwCmd *c)
{
    const NwGpuMesh *mesh = c->mesh;
    const NwVuProg *mpg = c->mpg;
    if (!mesh || !mesh->vbo || !mesh->ibo) {
        return;
    }
    NwVuProgram program = nv_program_of(mpg, false);
    NvMaterial m = nv_material(c);
    NvLit l = { .program = program, .m = &m };
    if (mesh->mesh.uvrow) {
        l.row[0] = m.row[0];
        l.row[1] = m.row[1];
    }
    uint32_t nidx = mesh->mesh.ntris * 3;
    unsigned ibo = mesh->ibo;
    if (c->op == NW_CMD_DRAW_OT) {
        nidx = c->count;
        ibo = c->first + nidx <= nv.p->nidx ? nv_gpu_frame_indices(nv.p->idx + c->first, nidx) : 0;
        if (!ibo) {
            nv.stats.dropped++;
            return;
        }
    }
    if (program == NW_VU_TRICU && !m.surf) {
        NvState s[2];
        float lv[16];
        nv_mul(lv, c->local, nv_view(c->view));
        uint32_t passes = nv_states(c, &m, nv_mesh_alpha(mesh), s);
        for (uint32_t k = 0; k < passes; k++) {
            nv_gpu_draw_mesh(&s[k], lv, l.row, mesh->vbo, ibo, nidx);
            nv.stats.draws++;
            nv.stats.tris += nidx / 3;
        }
        return;
    }
    nv_object(c, program, &l.o);
    if (program == NW_VU_TRIGLASS || (program == NW_VU_WATER && nv_gpu_water())) {
        nv_glass(&m);
    }
    if (((program == NW_VU_TRIXUV && !m.surf) || (program == NW_VU_TRIGLASS && m.glass)) && nv_gpu_shines()) {
        nv_shine(c, &m, &l.o, 0, mesh->vbo, 0, ibo, nidx);
        return;
    }
    if ((program == NW_VU_TRIC || program == NW_VU_TRICDV) && !m.surf && nv_gpu_lights()) {
        NvLight light;
        const bool all = program == NW_VU_TRICDV; /* the light is over the vertex colour, not added to it */
        const float zero[4] = { 0 }, offset[2] = { l.row[0] + (all ? m.uvoff[0] * 4096.0f : 0.0f),
                                                   l.row[1] + (all ? m.uvoff[1] * 4096.0f : 0.0f) };
        nv_lights(&light, &l.o, all ? zero : m.diffuse);
        light.own[0] = all ? 0.0f : 1.0f;
        light.own[1] = all ? 1.0f : 0.0f;
        NvState s[2];
        uint32_t passes = nv_states(c, &m, nv_mesh_alpha(mesh), s);
        for (uint32_t k = 0; k < passes; k++) {
            nv_gpu_draw_lit(&s[k], &light, l.o.lv, offset, mesh->vbo, ibo, nidx);
            nv.stats.draws++;
            nv.stats.tris += nidx / 3;
        }
        return;
    }
    if (program == NW_VU_TRIGLASS && m.surf && !m.glass && c->mtl != NW_MTL_NONE && nv.p->mtls[c->mtl].gem.role == NW_GEM_BODY &&
        nv_gem(c, &l, mesh, ibo, nidx)) {
        return;
    }
    if (program == NW_VU_WATER && nv_gpu_water() && nv_water(c, &l, mesh, ibo, nidx)) {
        return;
    }
    NvVertex *v = nv_gpu_verts(mesh->mesh.nverts);
    if (!v) {
        nv.stats.dropped++;
        return;
    }
    if (program == NW_VU_TRIXUV || program == NW_VU_TRIGLASS || program == NW_VU_WATER) {
        nv_shiny(c, &l, v, &mesh->mesh);
        nv_draw_made(c, &m, nv_one_alpha(nv_byte(m.diffuse[3])), v, mesh->mesh.nverts, ibo, nidx);
        return;
    }
    for (uint32_t i = 0; i < mesh->mesh.nverts; i++) {
        const NwVifVertex *in = &mesh->mesh.verts[i];
        const float tex[4] = { in->tex[0], in->tex[1], in->tex[2], in->tex[3] };
        nv_vertex(&l, &v[i], in->pos, tex, in->col);
    }
    NvAlpha alpha = nv_mesh_alpha(mesh);
    if (program == NW_VU_TRICA) {
        alpha = nv_one_alpha(0);
    } else if (program != NW_VU_TRICU && program != NW_VU_TRIC && program != NW_VU_TRICDV) {
        alpha = program == NW_VU_WATERUV ? nv_alpha_any : nv_one_alpha(nv_byte(m.diffuse[3]));
    }
    nv_draw(c, &m, alpha, v, mesh->mesh.nverts, ibo, nidx);
}

/* What a skin needs besides itself: its vertices for the GPU, and its blend shapes one by one. The game's data has the
 * shapes by vertex, a dozen each, of which a frame uses a few. */
typedef struct NvDelta {
    uint32_t vertex;
    float d[3];
} NvDelta;

typedef struct NvSkin {
    float (*base)[3], (*moved)[3];
    NvDelta *deltas;
    uint32_t *start; /* by shape, and the end */
    uint32_t shapes;
    float *weights;  /* moved is for these */
    bool gpu;        /* three joints a vertex, NV_JOINTS in all */
    unsigned pos, verts;
} NvSkin;

#define NV_SMALL_VERTS 32 /* a mesh whose draw costs more than its corners */
#define NV_SMALL_RUN 4
#define NV_SMALL_TOTAL 12288

static bool nv_small(const NwPacket *p, uint32_t i)
{
    const NwCmd *c = &p->cmds[i];
    return c->op == NW_CMD_DRAW && c->mesh && c->mesh->vbo && c->mesh->ibo && c->mesh->mesh.nverts <= NV_SMALL_VERTS;
}

/* Small meshes of one material in a row (grass, plants) as one draw, their corners moved here; how many commands. */
static uint32_t nv_small_run(const NwPacket *p, uint32_t i)
{
    const NwCmd *c = &p->cmds[i];
    if (!nv_small(p, i) || c->mtl == NW_MTL_NONE || nv_program_of(c->mpg, false) != NW_VU_TRICU) {
        return 0;
    }
    const NvAlpha alpha = nv_mesh_alpha(c->mesh);
    uint32_t n = 0, nverts = 0, nidx = 0;
    for (; i + n < p->ncmds && nv_small(p, i + n); n++) {
        const NwCmd *o = &p->cmds[i + n];
        const NwVifMesh *mesh = &o->mesh->mesh;
        if (o->mtl != c->mtl || o->view != c->view || o->mpg != c->mpg || (i < nv.fog_end) != (i + n < nv.fog_end) ||
            nverts + mesh->nverts > NV_SMALL_TOTAL || nidx + mesh->ntris * 3 > NV_SMALL_TOTAL) {
            break;
        }
        if (o->mesh != c->mesh) {
            const NvAlpha a = nv_mesh_alpha(o->mesh);
            if (a.min != alpha.min || a.max != alpha.max || a.edges != alpha.edges) {
                break;
            }
        }
        nverts += mesh->nverts;
        nidx += mesh->ntris * 3;
        if (i + n + 4 < p->ncmds) {
            const char *next = (const char *)&p->cmds[i + n + 4];
            for (size_t at = 0; at < 160; at += 32) {
                __builtin_prefetch(next + at);
            }
        }
    }
    if (n < NV_SMALL_RUN) {
        return 0;
    }
    NvMaterial m = nv_material(c);
    NvVertex *v = m.surf ? NULL : nv_gpu_verts(nverts);
    if (!v) {
        return 0;
    }
    static uint32_t idx[NV_SMALL_TOTAL];
    uint32_t at = 0, nx = 0;
    const float *view = nv_view(c->view);
    for (uint32_t k = 0; k < n; k++) {
        const NwCmd *o = &p->cmds[i + k];
        const NwVifMesh *mesh = &o->mesh->mesh;
        float lv[16];
        nv_mul(lv, o->local, view);
        const nv4 r0 = nv_load(lv), r1 = nv_load(lv + 4), r2 = nv_load(lv + 8), r3 = nv_load(lv + 12);
        const float ru = mesh->uvrow ? m.row[0] : 0.0f, rv = mesh->uvrow ? m.row[1] : 0.0f;
        for (uint32_t j = 0; j < mesh->ntris * 3; j++) {
            idx[nx++] = at + mesh->tris[j];
        }
        for (uint32_t j = 0; j < mesh->nverts; j++) {
            const NwVifVertex *in = &mesh->verts[j];
            NvVertex *to = &v[at++];
            nv_put(to->pos, r0 * in->pos[0] + r1 * in->pos[1] + r2 * in->pos[2] + r3);
            to->uv[0] = ((float)in->tex[0] + ru) * (1.0f / 4096.0f);
            to->uv[1] = ((float)in->tex[1] + rv) * (1.0f / 4096.0f);
            memcpy(to->col, in->col, 4);
        }
    }
    const unsigned ibo = nv_gpu_frame_indices(idx, nx);
    if (ibo) {
        nv_draw(c, &m, alpha, v, nverts, ibo, nx);
    } else {
        nv.stats.dropped += n;
    }
    return n;
}

static void nv_skin_free(NwGpuSkin *sk)
{
    NvSkin *k = sk->vita;
    if (k) {
        nv_gpu_buffer_free(k->pos);
        nv_gpu_buffer_free(k->verts);
        SDL_free(k->base);
        SDL_free(k->moved);
        SDL_free(k->deltas);
        SDL_free(k->start);
        SDL_free(k->weights);
        SDL_free(k);
        sk->vita = NULL;
    }
}

static NvSkin *nv_skin_make(NwGpuSkin *sk)
{
    const NwVifSkin *s = &sk->skin;
    NvSkin *k = SDL_calloc(1, sizeof(*k));
    if (!k) {
        return NULL;
    }
    sk->vita = k;
    for (uint32_t i = 0; i < s->ndeltas; i++) {
        k->shapes = SDL_max(k->shapes, (uint32_t)s->deltas[i][3] + 1);
    }
    k->base = SDL_malloc((size_t)s->nverts * sizeof(*k->base));
    k->moved = SDL_malloc((size_t)s->nverts * sizeof(*k->moved));
    k->start = SDL_calloc(k->shapes + 2, sizeof(*k->start));
    k->weights = SDL_calloc(k->shapes + 1, sizeof(*k->weights));
    k->deltas = SDL_malloc(((size_t)s->ndeltas + 1) * sizeof(*k->deltas));
    NvSkinVertex *out = SDL_malloc((size_t)s->nverts * sizeof(*out));
    if (!k->base || !k->moved || !k->start || !k->weights || !k->deltas || !out) {
        SDL_free(out);
        nv_skin_free(sk);
        return NULL;
    }
    k->gpu = true;
    for (int pass = 0; pass < 2; pass++) { /* count, then place */
        for (uint32_t i = 0; i < s->nverts; i++) {
            const NwVifSkinVertex *v = &s->verts[i];
            for (uint32_t j = 0; j < v->ndeltas; j++) {
                const float *d = s->deltas[v->delta + j];
                uint32_t shape = (uint32_t)d[3];
                if (d[0] == 0.0f && d[1] == 0.0f && d[2] == 0.0f) {
                    continue;
                }
                if (pass) {
                    k->deltas[k->start[shape + 1]++] = (NvDelta){ i, { d[0], d[1], d[2] } };
                } else {
                    k->start[shape + 2]++;
                }
            }
        }
        for (uint32_t j = 2; !pass && j < k->shapes + 2; j++) {
            k->start[j] += k->start[j - 1];
        }
    }
    for (uint32_t i = 0; i < s->nverts; i++) {
        const NwVifSkinVertex *v = &s->verts[i];
        int n = 0;
        memcpy(k->base[i], v->pos, sizeof(k->base[i]));
        out[i] = (NvSkinVertex){ .nrm = { v->nrm[0], v->nrm[1], v->nrm[2] }, .uv = { v->uv[0], v->uv[1] } };
        for (int j = 0; j < 8; j++) {
            if (v->weight[j]) {
                k->gpu &= n < 3 && v->joint[j] < NV_JOINTS;
                if (n < 3) {
                    out[i].weight[n] = v->weight[j];
                    out[i].joint[n++] = v->joint[j];
                }
            }
        }
        k->gpu &= v->nrmjoint < NV_JOINTS;
        out[i].joint[3] = v->nrmjoint;
    }
    memcpy(k->moved, k->base, (size_t)s->nverts * sizeof(*k->base));
    if (k->gpu) {
        k->pos = nv_gpu_buffer(k->base, (size_t)s->nverts * sizeof(*k->base));
        k->verts = nv_gpu_buffer(out, (size_t)s->nverts * sizeof(*out));
        k->gpu = k->pos && k->verts;
    }
    SDL_free(out);
    return k;
}

/* The positions under the frame's blend shapes; the base when none is on. */
static const float (*nv_skin_shape(NvSkin *k, uint32_t nverts, const float *weights, uint32_t n))[3]
{
    bool same = true, any = false;
    for (uint32_t i = 0; i < k->shapes; i++) {
        float w = i < n ? weights[i] : 0.0f;
        same &= w == k->weights[i];
        any |= w != 0.0f;
        k->weights[i] = w;
    }
    if (!same && any) {
        memcpy(k->moved, k->base, (size_t)nverts * sizeof(*k->base));
        for (uint32_t i = 0; i < k->shapes; i++) {
            const float w = k->weights[i];
            for (uint32_t j = k->start[i]; w != 0.0f && j < k->start[i + 1]; j++) {
                const NvDelta *d = &k->deltas[j];
                __builtin_prefetch(d + 8);
                float *to = k->moved[d->vertex];
                to[0] += w * d->d[0];
                to[1] += w * d->d[1];
                to[2] += w * d->d[2];
            }
        }
    }
    return (const float (*)[3])(any ? k->moved : k->base);
}

/* The palette for the GPU: x, y and z of p x joint as rows to multiply p with. Parts of one body share theirs. */
static unsigned nv_skin_palette(const NwCmd *c)
{
    static float rows[NV_JOINTS][3][4];
    if (nv.palette.gpu && nv.palette.first == c->first && nv.palette.count == c->count) {
        return nv.palette.gpu;
    }
    for (uint32_t j = 0; j < SDL_min(c->count, NV_JOINTS); j++) {
        const float *m = nv.p->joints[c->first + j];
#ifdef __ARM_NEON
        const float32x4x4_t t = vld4q_f32(m);
        vst1q_f32(rows[j][0], t.val[0]);
        vst1q_f32(rows[j][1], t.val[1]);
        vst1q_f32(rows[j][2], t.val[2]);
#else
        for (int r = 0; r < 3; r++) {
            for (int k = 0; k < 4; k++) {
                rows[j][r][k] = m[k * 4 + r];
            }
        }
#endif
    }
    nv.palette.first = c->first;
    nv.palette.count = c->count;
    return nv.palette.gpu = nv_gpu_frame_data(rows, sizeof(rows));
}

static void nv_skin(const NwCmd *c)
{
    NwGpuSkin *s = (NwGpuSkin *)c->skin;
    const NwVuProg *mpg = c->mpg;
    NwVuProgram program = nv_program_of(mpg, true);
    if (!s || !s->ibo || program == NW_VU_PROGRAMS || c->first + c->count > nv.p->njoints || !c->count ||
        c->weights + c->nweights > nv.p->nweights) {
        return;
    }
    NvMaterial m = nv_material(c);
    NvSkin *k = s->vita ? s->vita : nv_skin_make(s);
    if (!k) {
        return;
    }
    const float (*shape)[3] = nv_skin_shape(k, s->skin.nverts, c->nweights ? &nv.p->weights[c->weights] : NULL, c->nweights);
    if (k->gpu && program == NW_VU_SKIN && !m.surf && nv_gpu_lights()) {
        NwVuObject o;
        NvLight light;
        NvState states[2];
        nv_object(c, program, &o);
        nv_lights(&light, &o, m.diffuse);
        unsigned joints = nv_skin_palette(c);
        unsigned pos = shape == (const float (*)[3])k->base ? k->pos
                                                              : nv_gpu_frame_data(shape, s->skin.nverts * sizeof(*shape));
        if (!joints || !pos) {
            nv.stats.dropped++;
            return;
        }
        uint32_t passes = nv_states(c, &m, nv_one_alpha(nv_byte(m.diffuse[3])), states);
        for (uint32_t i = 0; i < passes; i++) {
            nv_gpu_draw_skin(&states[i], &light, o.lv, m.uvoff, pos, k->verts, joints, s->ibo, s->skin.ntris * 3);
            nv.stats.draws++;
            nv.stats.tris += s->skin.ntris;
        }
        nv.stats.skin_verts += s->skin.nverts;
        return;
    }
    if (program == NW_VU_SKNGLASS) {
        nv_glass(&m);
    }
    if (k->gpu && nv_gpu_shines() && ((program == NW_VU_SKINXUV && !m.surf) || (program == NW_VU_SKNGLASS && m.glass))) {
        NwVuObject o;
        nv_object(c, program, &o);
        const unsigned joints = nv_skin_palette(c);
        const unsigned pos = shape == (const float (*)[3])k->base ? k->pos : nv_gpu_frame_data(shape, s->skin.nverts * sizeof(*shape));
        if (!joints || !pos) {
            nv.stats.dropped++;
            return;
        }
        nv_shine(c, &m, &o, pos, k->verts, joints, s->ibo, s->skin.ntris * 3);
        return;
    }
    NvVertex *out = nv_gpu_verts(s->skin.nverts);
    if (!out) {
        nv.stats.dropped++;
        return;
    }
    if (c->count > nv.jointcap) {
        float (*grown)[16] = SDL_realloc(nv.joints, (size_t)c->count * sizeof(*grown));
        if (!grown) {
            return;
        }
        nv.joints = grown;
        nv.jointcap = c->count;
    }
    NvLit l = { .program = program, .m = &m };
    nv_object(c, program, &l.o);
    float bend[2] = { 1.0f, 1.0f };
    if (m.glass) {
        nv_glass_scale(&m, bend);
    }
    const float (*joints)[16] = (const float (*)[16])&nv.p->joints[c->first];
    for (uint32_t j = 0; j < c->count; j++) {
        /* The palette's last column is not meant to count: the VU transforms by three rows and adds the fourth. */
        float jm[16];
        memcpy(jm, joints[j], sizeof(jm));
        jm[3] = jm[7] = jm[11] = 0.0f;
        jm[15] = 1.0f;
        nv_mul(nv.joints[j], jm, l.o.lv);
    }
    const uint8_t base[4] = { nv_byte(m.diffuse[0]), nv_byte(m.diffuse[1]), nv_byte(m.diffuse[2]), nv_byte(m.diffuse[3]) };
    /* nv_light by columns; the colour's fourth is the alpha. */
    const NwVuObject *lo = &l.o;
    const nv4 lx = { lo->lightdir[0][0], lo->lightdir[1][0], lo->lightdir[2][0], 0.0f },
              ly = { lo->lightdir[0][1], lo->lightdir[1][1], lo->lightdir[2][1], 0.0f },
              lz = { lo->lightdir[0][2], lo->lightdir[1][2], lo->lightdir[2][2], 0.0f },
              ambient = { lo->ambient[0], lo->ambient[1], lo->ambient[2], 1.0f },
              col0 = { lo->lightcol[0][0], lo->lightcol[0][1], lo->lightcol[0][2], 0.0f },
              col1 = { lo->lightcol[1][0], lo->lightcol[1][1], lo->lightcol[1][2], 0.0f },
              col2 = { lo->lightcol[2][0], lo->lightcol[2][1], lo->lightcol[2][2], 0.0f }, diffuse = nv_load(m.diffuse);
    for (uint32_t i = 0; i < s->skin.nverts; i++) {
        const NwVifSkinVertex *v = &s->skin.verts[i];
        __builtin_prefetch(v + 3);
        __builtin_prefetch(out + i + 4, 1);
        const float *q = shape[i];
        /* The weights need not add up to one, and an empty one can come before the last. */
        nv4 p = { 0 };
        float rest = 1.0f;
        for (int k = 0; k < 8; k++) {
            if (v->weight[k] && v->joint[k] < c->count) {
                rest -= (float)v->weight[k] * (1.0f / 32768.0f);
                const float *j = nv.joints[v->joint[k]];
                nv4 r = nv_load(j) * q[0] + nv_load(j + 4) * q[1] + nv_load(j + 8) * q[2] + nv_load(j + 12);
                p += r * ((float)v->weight[k] * (1.0f / 32768.0f));
            }
        }
        p += nv_load(l.o.lv + 12) * rest;
        NvVertex *o = &out[i];
        nv_put(o->pos, p);
        const float *nj = joints[v->nrmjoint < c->count ? v->nrmjoint : 0];
        nv4 n = nv_load(nj) * v->nrm[0] + nv_load(nj + 4) * v->nrm[1] + nv_load(nj + 8) * v->nrm[2];
        if (program == NW_VU_SKIN) {
            nv4 d = lx * n[0] + ly * n[1] + lz * n[2];
            d = (nv4)((nv4i)d & (d > 0.0f));
            nv_put_bytes(o->col, diffuse * (ambient + col0 * d[0] + col1 * d[1] + col2 * d[2]));
            o->uv[0] = v->uv[0] + m.uvoff[0];
            o->uv[1] = v->uv[1] + m.uvoff[1];
        } else {
            memcpy(o->col, base, 4);
            for (int k = 0; k < 2; k++) {
                const float *u = l.o.uv[k];
                o->uv[k] = (u[0] * n[0] + u[1] * n[1] + u[2] * n[2] + l.o.uv[3][k]) * bend[k];
            }
        }
    }
    nv.stats.skin_verts += s->skin.nverts;
    if (m.glass) {
        nv_draw_made(c, &m, nv_one_alpha(base[3]), out, s->skin.nverts, s->ibo, s->skin.ntris * 3);
        return;
    }
    nv_draw(c, &m, nv_one_alpha(base[3]), out, s->skin.nverts, s->ibo, s->skin.ntris * 3);
}

/* faceon: corner sizes in GS units scaled by VU 0x16; facey: along the camera's right in local space. */
static void nv_sprites(const NwCmd *c)
{
    const NwGpuSprites *s = c->sprites;
    NvMaterial m = nv_material(c);
    uint32_t n = s ? s->sprites.count : 0;
    NvVertex *v = n && !m.surf ? nv_gpu_verts(n * 4) : NULL;
    if (!v) {
        nv.stats.dropped += n != 0;
        return;
    }
    const NwView *view = &nv.p->views[c->view];
    float lv[16], dir[3] = { 0 };
    nv_mul(lv, c->local, nv_view(c->view));
    if (s->sprites.facey) {
        float len = 0.0f;
        for (int r = 0; r < 3; r++) {
            dir[r] = c->local[r * 4] * view->faceon[0] + c->local[r * 4 + 2] * view->faceon[2];
            len += dir[r] * dir[r];
        }
        for (int r = 0; r < 3; r++) {
            dir[r] /= sqrtf(len);
        }
    }
    float sx = view->faceon[1] / (8.0f * (float)nv.width), sy = -view->faceon[3] / (8.0f * (float)nv.height);
    nv4 r0 = nv_load(lv), r1 = nv_load(lv + 4), r2 = nv_load(lv + 8), r3 = nv_load(lv + 12);
    for (uint32_t i = 0; i < n; i++) {
        const NwVifSprite *sp = &s->sprites.sprites[i];
        nv4 p = r0 * sp->pos[0] + r1 * sp->pos[1] + r2 * sp->pos[2] + r3;
        for (int k = 0; k < 4; k++) {
            float cx = k & 1 ? -1.0f : 1.0f, cy = k & 2 ? -1.0f : 1.0f;
            nv4 q = p;
            if (s->sprites.facey) {
                float w = -cx * sp->size[0], h = cy * sp->size[1];
                q += r0 * (w * dir[0]) + r1 * (w * dir[1] + h) + r2 * (w * dir[2]);
            } else {
                q += (nv4){ cx * sp->size[0] * sx, cy * sp->size[1] * sy, 0.0f, 0.0f };
            }
            NvVertex o = { .uv = { (float)(k & 1), (float)(k >> 1) } };
            memcpy(o.pos, &q, sizeof(q));
            memcpy(o.col, sp->col, 4);
            v[i * 4 + (uint32_t)k] = o;
        }
    }
    nv_draw(c, &m, nv_alpha_any, v, n * 4, NV_QUADS, n * 6);
}

/* clouds.vsm (src/port/cloudfx.c): flakes in 1/16 units, moved and folded into +-range about a centre, a quad on each.
 * Most are beside or behind the camera and end here. */
static void nv_cloud(const NwCmd *c, const NvMaterial *m)
{
    const NwVuSpriteVertex *head = nv.p->verts + c->first;
    const int16_t (*flake)[4] = (const int16_t (*)[4])(const void *)(head + 1);
    const uint32_t n = c->count > 1 ? (uint16_t)flake[0][3] : 0;
    if (!n || c->count < 1 + (n * 8 + sizeof(*head) - 1) / sizeof(*head)) {
        return;
    }
    const uint32_t before = nv_gpu_room(sizeof(NvVertex)) / 4;
    NvVertex *v = nv_gpu_verts(SDL_min(n, before) * 4);
    if (!v) {
        nv.stats.dropped++;
        return;
    }
    const float *lv = nv_view(c->view); /* the flakes are in the world */
    const nv4 r0 = nv_load(lv), r1 = nv_load(lv + 4), r2 = nv_load(lv + 8), r3 = nv_load(lv + 12);
    const float range = head->pos[3], size = head->tex[3];
    const float w = -size / (8.0f * (float)nv.width), h = -size * 0.5f / (-8.0f * (float)nv.height);
    const nv4 centre = { head->pos[0], head->pos[1], head->pos[2], 0.0f }, scroll = { head->tex[0], head->tex[1], head->tex[2], 0.0f };
    const nv4 above = { range + 1e-6f, range + 1e-6f, range + 1e-6f, 1e30f }, wrap = above - above + 2.0f * range;
    const nv4 corner[4] = { { w, h, 0.0f, 0.0f }, { -w, h, 0.0f, 0.0f }, { w, -h, 0.0f, 0.0f }, { -w, -h, 0.0f, 0.0f } };
    const float mw = fabsf(w), mh = fabsf(h);
    uint32_t made = 0;
    for (uint32_t i = 0; i < n && made < before; i++) {
#ifdef __ARM_NEON
        nv4 d = (nv4)vcvtq_n_f32_s32(vmovl_s16(vld1_s16(flake[i])), 4) - scroll;
#else
        nv4 d = (nv4){ flake[i][0], flake[i][1], flake[i][2], 0.0f } * (1.0f / 16.0f) - scroll;
#endif
        d -= (nv4)((nv4i)wrap & (d >= above));
        d += (nv4)((nv4i)wrap & (d <= -above));
        d += centre;
        nv4 p = r0 * d[0] + r1 * d[1] + r2 * d[2] + r3;
        if (!(fabsf(p[0]) <= p[3] + mw && fabsf(p[1]) <= p[3] + mh)) {
            continue;
        }
        NvVertex *o = v + made * 4;
        for (int k = 0; k < 4; k++) {
            nv_put(o[k].pos, p + corner[k]);
            o[k].uv[0] = (float)(k & 1);
            o[k].uv[1] = (float)(k >> 1);
            memcpy(o[k].col, head->col, 4);
        }
        made++;
    }
    nv_gpu_verts_used(v, made * 4);
    if (made) {
        nv_draw(c, m, nv_one_alpha(head->col[3]), v, made * 4, NV_QUADS, made * 6);
    }
}

static uint32_t nv_zclut(const NwZClut *t, uint32_t z)
{
    uint32_t i = z < t->base ? t->far : z - t->base >= 256u << t->shift ? t->near : (z >> t->shift) & 0xFFu;
    uint32_t c = i == NW_ZCLUT_ZERO ? 0 : t->clut[i == NW_ZCLUT_WRAP ? (z >> t->shift) & 0xFFu : i & 0xFFu];
    uint32_t a = c >> 24;
    if (t->spot) {
        return a >= 128 && ((t->clear_z[0] && z <= t->clear_z[0]) || (t->clear_z[1] && z >= t->clear_z[1])) ? 0 : c;
    }
    if (t->clear) {
        a = a < 128 && z <= t->clear_z[0] ? 128 : a;
        a = a >= 128 && z >= t->clear_z[1] ? 0 : a;
    }
    return (c & 0xFFFFFFu) | a << 24;
}

/* The blend of the draws that go by a table over the depth: 0x44 a fog, 0x54 the soft focus, the others a light's; 0 for the
 * other draws. */
static unsigned nv_zmode(const NwPacket *p, const NwCmd *c)
{
    if (c->op != NW_CMD_VERTS || !c->zclut || c->zclut > p->nzcluts || !c->count || c->first + c->count > p->nverts ||
        c->mtl == NW_MTL_NONE) {
        return 0;
    }
    return c->alpha ? c->alpha & 0xFFu : p->mtls[c->mtl].gs.alpha;
}

static void nv_untint(void)
{
    NvVertex *v = nv.tinted ? nv_gpu_verts(4) : NULL;
    if (!v) {
        return;
    }
    for (int k = 0; k < 4; k++) {
        v[k] = (NvVertex){ { k & 1 ? 1.0f : -1.0f, k >> 1 ? 1.0f : -1.0f, 0.0f, 1.0f }, { 0.0f, 0.0f }, { 0 } };
    }
    const NvState s = { .depth_only = true, .zalways = true, .stencil = NV_STENCIL_CLEAR,
                        .scissor = { 0, 0, NV_WIDTH - 1, NV_HEIGHT - 1 } };
    nv_gpu_draw(&s, v, 4, NV_QUADS, 6);
    nv.stats.draws++;
    nv.tinted = false;
}

/* A light on what is there within its reach (NuLightProcessSpot): the console's GPU cannot read the depth a table goes by,
 * so the stencil counts how many of the table's steps the scene is behind, and each step is drawn where that is its count.
 * 0x48 adds the light's colour, 0x41 brightens the frame, 0x09 darkens it away from the light. */
#define NV_SPOT_BANDS 24

static void nv_spot(const NwCmd *c)
{
    nv_untint();
    const NwZClut *t = &nv.p->zcluts[c->zclut - 1];
    const NwVuSpriteVertex *in = nv.p->verts + c->first;
    const unsigned mode = nv_zmode(nv.p, c);
    /* The table's steps, from the farthest; the first and the last are all that is past them. */
    struct { float alpha; uint32_t z; } cell[258], band[NV_SPOT_BANDS + 1];
    const uint32_t step = 1u << t->shift, from = t->base >> t->shift;
    uint32_t cells = 0, bands = 0, rgb = 0;
    float swing = 0.0f;
    for (uint32_t k = 0; k < 258; k++) {
        const uint32_t z = k ? (from + k - 1) << t->shift : 0;
        const uint32_t at = !k ? (t->base ? t->base - 1 : 0) : SDL_max(z + step / 2, t->base);
        if (z > 0x7FFFFFu) {
            break;
        }
        const uint32_t e = nv_zclut(t, at);
        cell[cells].alpha = (float)(e >> 24) / 128.0f;
        cell[cells].z = z;
        swing += cells ? fabsf(cell[cells].alpha - cell[cells - 1].alpha) : 0.0f;
        rgb = (e >> 24) > (rgb >> 24) ? e : rgb;
        cells++;
    }
    const float most = swing / (float)(mode == 0x09 ? NV_SPOT_BANDS - 2 : mode == 0x41 ? 16 : 12) + 1e-4f;
    for (uint32_t k = 0; k < cells;) {
        float sum = 0.0f;
        uint32_t n = 0;
        while (k + n < cells && (fabsf(cell[k + n].alpha - cell[k].alpha) <= most || bands == NV_SPOT_BANDS)) {
            sum += cell[k + n++].alpha;
        }
        band[bands].alpha = sum / (float)n < 1.0f / 128.0f ? 0.0f : sum / (float)n;
        band[bands++].z = cell[k].z;
        k += n;
    }
    float all = 0.0f, g[16];
    for (uint32_t i = 0; i < c->count; i++) {
        all = SDL_max(all, (float)in[i].col[3]);
    }
    NvVertex *mark = nv_gpu_verts(bands * 4);
    NvVertex *v = mark ? nv_gpu_verts(c->count) : NULL;
    if (!v) {
        nv.stats.dropped++;
        return;
    }
    nv_gs(&nv.p->views[c->view], g);
    g[12] += 1.0f / (float)nv.width;
    g[13] -= 1.0f / (float)nv.height;
    float x0 = 1.0f, y0 = 1.0f, x1 = -1.0f, y1 = -1.0f;
    for (uint32_t i = 0; i < c->count; i++) {
        const float x = in[i].pos[0] * g[0] + g[12], y = in[i].pos[1] * g[5] + g[13];
        x0 = SDL_min(x0, x);
        x1 = SDL_max(x1, x);
        y0 = SDL_min(y0, y);
        y1 = SDL_max(y1, y);
        const uint8_t a = in[i].col[3];
        v[i] = (NvVertex){ { x, y, 0.0f, 1.0f }, { 0.0f, 0.0f }, { a, a, a, a } };
    }
    /* A band's quad is at its near end: the scene is behind one more for each band it is farther. */
    for (uint32_t b = 0; b < bands; b++) {
        const float z = b + 1 < bands ? (float)band[b + 1].z * g[10] + g[14] : 1.0f;
        for (int k = 0; k < 4; k++) {
            mark[b * 4 + (uint32_t)k] = (NvVertex){ { k & 1 ? x1 : x0, k >> 1 ? y1 : y0, z, 1.0f }, { 0.0f, 0.0f }, { 0 } };
        }
    }
    const int32_t *sc = nv.p->views[c->view].scissor;
    NvState s = { .depth_only = true, .stencil = NV_STENCIL_MORE };
    s.scissor[0] = SDL_clamp(sc[0] * NV_WIDTH / nv.width, 0, NV_WIDTH - 1);
    s.scissor[1] = SDL_clamp(sc[1] * NV_HEIGHT / nv.height, 0, NV_HEIGHT - 1);
    s.scissor[2] = SDL_clamp((sc[2] + 1) * NV_WIDTH / nv.width - 1, 0, NV_WIDTH - 1);
    s.scissor[3] = SDL_clamp((sc[3] + 1) * NV_HEIGHT / nv.height - 1, 0, NV_HEIGHT - 1);
    if (bands > 1) {
        nv_gpu_draw(&s, mark, (bands - 1) * 4, NV_QUADS, (bands - 1) * 6);
        nv.stats.draws++;
    }
    s.depth_only = false;
    s.blend = s.zalways = true;
    s.stencil = NV_STENCIL_AT;
    for (uint32_t b = 0; b < bands; b++) {
        const float a = band[b].alpha;
        /* The game's fog comes after the lights: of what one adds the fog keeps a part, and its own colour is not lit. */
        float keep[3] = { 1.0f, 1.0f, 1.0f }, fog[3] = { 0.0f, 0.0f, 0.0f };
        if (nv.cmd < nv.fog_end) {
            const float z = b + 1 < bands ? 0.5f * (float)(band[b].z + band[b + 1].z) : (float)band[b].z;
            const int at = (int)SDL_min(z / nv.fog_step, (float)(NV_FOG_SIZE - 1));
            for (int k = 0; k < 3; k++) {
                keep[k] = nv.fog[1][at][3] ? (float)nv.fog[1][at][k] / 255.0f : 0.0f;
                fog[k] = (float)nv.fog[0][at][k] / 255.0f;
            }
        }
        const float over = SDL_min(a * all / 128.0f, 255.0f / 128.0f); /* the most of it */
        s.at = (uint8_t)(bands - 1 - b);
        if (mode == 0x09) {
            s.twice = true;
            s.scale[0] = s.scale[1] = s.scale[2] = a * 255.0f / 256.0f;
            nv_gpu_draw(&s, v, c->count, NV_ORDER, c->count);
            nv.stats.draws++;
            continue;
        }
        if (over <= 0.0f) {
            continue;
        }
        if (mode == 0x48) {
            s.mode = (NwMtlBlend){ NW_BLEND_ADD, NW_BLEND_ONE, NW_BLEND_ONE, false };
            for (int k = 0; k < 3; k++) {
                s.scale[k] = keep[k] * (float)(rgb >> (k * 8) & 0xFFu) / 255.0f * a * 255.0f / 128.0f;
            }
            nv_gpu_draw(&s, v, c->count, NV_ORDER, c->count);
            nv.stats.draws++;
            continue;
        }
        /* The frame x (1 + over), past twice what it is in two goes. */
        const bool twice = over > 1.0f;
        s.mode = (NwMtlBlend){ NW_BLEND_ADD, NW_BLEND_DST_COLOUR, NW_BLEND_ONE, false };
        s.scale[0] = s.scale[1] = s.scale[2] = (twice ? sqrtf(1.0f + over) - 1.0f : over) * 255.0f / all;
        for (int k = 0; k <= twice; k++) {
            nv_gpu_draw(&s, v, c->count, NV_ORDER, c->count);
            nv.stats.draws++;
        }
        float less = 0.0f;
        for (int k = 0; k < 3; k++) {
            s.scale[k] = (keep[k] * (float)(rgb >> (k * 8) & 0xFFu) / 255.0f + fog[k]) * a * 255.0f / 128.0f;
            less = SDL_max(less, s.scale[k]);
        }
        if (less > 0.03f) {
            s.mode = (NwMtlBlend){ NW_BLEND_REVERSE_SUBTRACT, NW_BLEND_ONE, NW_BLEND_ONE, false };
            nv_gpu_draw(&s, v, c->count, NV_ORDER, c->count);
            nv.stats.draws++;
        }
    }
    s.depth_only = true;
    s.blend = false;
    s.stencil = NV_STENCIL_CLEAR;
    nv_gpu_draw(&s, mark, 4, NV_QUADS, 6);
    nv.stats.draws++;
}

static void nv_verts(const NwCmd *c)
{
    const unsigned zmode = nv_zmode(nv.p, c);
    if (zmode == 0x09 && nv.dark) {
        return; /* in the draws already */
    }
    if (zmode == 0x09 || zmode == 0x48 || zmode == 0x41) {
        nv_spot(c);
        return;
    }
    NvMaterial m = nv_material(c);
    if (c->alpha) {
        m.gs.alpha = (uint8_t)c->alpha;
    }
    if (c->clut && m.tex) {
        m.gpu = nv_recoloured(m.tex, c->clut, m.own);
        if (!m.gpu) { /* without its texture it is a black square */
            nv.stats.dropped++;
            return;
        }
    }
    if (c->zclut && nv.fog_end) {
        return; /* in the draws already */
    }
    if (m.surf && nv.shadows && m.surf->addr == nv.shadows) { /* taken off the frame where the volumes counted */
        m.surf = NULL;
        m.shadows = true;
    }
    if (c->zclut || c->exact || c->stencil == NW_STENCIL_SHADOWED || c->silhouette || c->first + c->count > nv.p->nverts ||
        !c->count) {
        nv.stats.dropped++;
        return;
    }
    if (c->mode == NW_VERTS_CLOUD) {
        nv_cloud(c, &m);
        return;
    }
    NvVertex *v = nv_gpu_verts(c->count);
    if (!v) {
        nv.stats.dropped++;
        return;
    }
    const NwVuSpriteVertex *in = nv.p->verts + c->first;
    const NwVuProg *mpg = c->mpg;
    NvLit l = { .program = NW_VU_TRICU, .m = &m };
    float sx = 1.0f / (8.0f * (float)nv.width), sy = -1.0f / (8.0f * (float)nv.height);
    if (c->mode == NW_VERTS_GS) {
        memset(&l.o, 0, sizeof(l.o));
        nv_gs(&nv.p->views[c->view], l.o.lv);
        l.o.lv[12] += 1.0f / (float)nv.width;
        l.o.lv[13] -= 1.0f / (float)nv.height;
    } else {
        l.program = c->mode == NW_VERTS_SPRITE ? NW_VU_TRICU : nv_program_of(mpg, false);
        nv_object(c, l.program, &l.o);
    }
    NvAlpha alpha = { 255, 0, false };
    if (l.program == NW_VU_TRICU && c->mode != NW_VERTS_SPRITE) { /* the most by far: snow, rain, trails */
        const nv4 r0 = nv_load(l.o.lv), r1 = nv_load(l.o.lv + 4), r2 = nv_load(l.o.lv + 8), r3 = nv_load(l.o.lv + 12);
        uint32_t lo = 255, hi = 0;
        for (uint32_t i = 0; i < c->count; i++) {
            const NwVuSpriteVertex *q = &in[i];
            __builtin_prefetch(q + 6);
            __builtin_prefetch(v + i + 6, 1);
            lo = SDL_min(lo, q->col[3]);
            hi = SDL_max(hi, q->col[3]);
            nv_put(v[i].pos, r0 * q->pos[0] + r1 * q->pos[1] + r2 * q->pos[2] + r3);
            v[i].uv[0] = q->tex[0] * (1.0f / 4096.0f);
            v[i].uv[1] = q->tex[1] * (1.0f / 4096.0f);
            memcpy(v[i].col, q->col, 4);
        }
        nv_draw(c, &m, (NvAlpha){ (uint8_t)lo, (uint8_t)hi, false }, v, c->count, NV_ORDER, c->count);
        return;
    }
    for (uint32_t i = 0; i < c->count; i++) {
        NvVertex o;
        alpha.min = SDL_min(alpha.min, in[i].col[3]);
        alpha.max = SDL_max(alpha.max, in[i].col[3]);
        nv_vertex(&l, &o, in[i].pos, in[i].tex, in[i].col);
        if (c->mode == NW_VERTS_SPRITE) {
            o.uv[0] = in[i].tex[0];
            o.uv[1] = in[i].tex[1];
            o.pos[0] += (1.0f - 2.0f * in[i].tex[0]) * in[i].tex[2] * sx;
            o.pos[1] += (1.0f - 2.0f * in[i].tex[1]) * in[i].tex[3] * sy;
        }
        v[i] = o;
    }
    nv_draw(c, &m, l.program == NW_VU_TRICU ? alpha : nv_alpha_any, v, c->count, NV_ORDER, c->count);
}

/* ptl.vsm: the entry rate * (time - birth) gives the corners' offsets; dead before birth or past 62.9. */
/* The GPU's copy of a list's 64 steps; the lists of one effect share it. */
static unsigned nv_particle_table(const NwPtlList *l)
{
    for (uint32_t i = 0; i < nv.ntables; i++) {
        if (memcmp(nv.tables[i].list->tri, l->tri, sizeof(l->tri)) == 0) {
            return nv.tables[i].gpu;
        }
    }
    static float table[NV_PARTICLE_STEPS][3][4];
    const float sx = 1.0f / (8.0f * (float)nv.width), sy = -1.0f / (8.0f * (float)nv.height);
    for (int e = 0; e < NV_PARTICLE_STEPS; e++) {
        float t[8];
        memcpy(t, l->tri[e], sizeof(t));
        const float edge[2][4] = { { t[0] * sx, t[1] * sy, t[2] * sx, t[3] * sy }, { t[4] * sx, t[5] * sy } };
        memcpy(table[e], edge, sizeof(edge));
        for (int k = 0; k < 4; k++) {
            table[e][2][k] = (float)(uint8_t)l->tri[e][k] / 255.0f;
        }
    }
    const unsigned gpu = nv_gpu_frame_data(table, sizeof(table));
    if (gpu && nv.ntables < SDL_arraysize(nv.tables)) {
        nv.tables[nv.ntables].list = l;
        nv.tables[nv.ntables++].gpu = gpu;
    }
    return gpu;
}

/* Each particle once, as its set holds it: the GPU ages it, moves it and makes its corners. */
static bool nv_particles_gpu(const NwCmd *c, const NvMaterial *m, const NwPtlList *l)
{
    NvParticles d = { .count = c->count, .gravity = l->head[1], .time = l->head[3] };
    d.table = nv_particle_table(l);
    d.data = d.table ? nv_gpu_frame_data(&nv.p->ptls[c->first], c->count * sizeof(NwPtl)) : 0;
    if (!d.data) {
        return false;
    }
    float su = 0.0f, sv = 0.0f;
    if (m->tex && m->tex->tex.nlevels) {
        su = 1.0f / (16.0f * (float)m->tex->tex.levels[0].width);
        sv = 1.0f / (16.0f * (float)m->tex->tex.levels[0].height);
    }
    static const uint8_t uvs[4] = { 0, 2, 1, 3 }; /* as in nv_particles */
    for (int k = 0; k < 4; k++) {
        d.uv[k][0] = (float)((uint32_t)l->uv[uvs[k]][0] & 0x3FFFu) * su;
        d.uv[k][1] = (float)((uint32_t)l->uv[uvs[k]][1] & 0x3FFFu) * sv;
    }
    NwVuObject obj;
    nv_object(c, NW_VU_PTL, &obj);
    NvState s[2];
    const uint32_t passes = nv_states(c, m, nv_alpha_any, s);
    for (uint32_t k = 0; k < passes; k++) {
        nv_gpu_draw_particles(&s[k], obj.lv, &d);
        nv.stats.draws++;
        nv.stats.tris += c->count * 2;
    }
    return true;
}

static void nv_particles(const NwCmd *c);

/* About how many times over these fill the screen; 0 for what nv_smoke cannot draw. */
static float nv_particles_cover(const NwCmd *c)
{
    NvMaterial m = nv_material(c);
    if (m.surf || c->ptllist >= nv.p->nptllists || c->first + c->count > nv.p->nptls || !c->count) {
        return 0.0f;
    }
    NvState s[2];
    if (nv_states(c, &m, nv_alpha_any, s) != 1 || !s[0].blend || s[0].twice || s[0].zwrite || s[0].stencil != NV_STENCIL_NONE ||
        s[0].mode.as_colour || s[0].mode.op != NW_BLEND_ADD || (s[0].mode.dst != NW_BLEND_ONE && s[0].mode.dst != NW_BLEND_ONE_MINUS_SRC_ALPHA)) {
        return 0.0f;
    }
    const NwPtlList *l = &nv.p->ptllists[c->ptllist];
    NwVuObject obj;
    nv_object(c, NW_VU_PTL, &obj);
    const float *lv = obj.lv, sx = 1.0f / (8.0f * (float)nv.width), sy = 1.0f / (8.0f * (float)nv.height);
    const uint32_t step = c->count >= 16 ? 4 : 1;
    float cover = 0.0f;
    for (uint32_t i = 0; i < c->count; i += step) {
        const NwPtl *o = &nv.p->ptls[c->first + i];
        const float t = l->head[3] - o->birth, k = o->rate * t;
        if (!(t >= 0.0f && k <= 62.9f)) {
            continue;
        }
        float at[3], tri[6];
        at[0] = o->pos[0] + o->mom[0] * t;
        at[1] = o->pos[1] + (o->mom[1] + l->head[1] * t) * t;
        at[2] = o->pos[2] + o->mom[2] * t;
        memcpy(tri, l->tri[(int)k & 63], sizeof(tri));
        const float w = lv[3] * at[0] + lv[7] * at[1] + lv[11] * at[2] + lv[15];
        if (w < 0.05f) {
            continue;
        }
        const float x = lv[0] * at[0] + lv[4] * at[1] + lv[8] * at[2] + lv[12], y = lv[1] * at[0] + lv[5] * at[1] + lv[9] * at[2] + lv[13];
        /* The corners around x, y, and how much of the box they make the screen cuts off. */
        const float ax = tri[0] * sx, ay = -tri[1] * sy, bx = tri[4] * sx, by = -tri[5] * sy, dx = tri[2] * sx, dy = -tri[3] * sy;
        const float x0 = x + SDL_min(ax, bx) + SDL_min(dx, 0.0f), x1 = x + SDL_max(ax, bx) + SDL_max(dx, 0.0f);
        const float y0 = y + SDL_min(ay, by) + SDL_min(dy, 0.0f), y1 = y + SDL_max(ay, by) + SDL_max(dy, 0.0f);
        const float in = SDL_max(SDL_min(x1, w) - SDL_max(x0, -w), 0.0f) * SDL_max(SDL_min(y1, w) - SDL_max(y0, -w), 0.0f);
        const float box = (x1 - x0) * (y1 - y0), area = SDL_fabsf((bx - ax) * dy - (by - ay) * dx);
        if (box > 0.0f) {
            cover += in * (area / box) / (4.0f * w * w);
        }
    }
    return cover * (float)step;
}

/* Smoke that fills the screen many times over is more than the GPU can blend in a frame: from this many times on it is drawn
 * at half the size, a quarter of the points, and laid over the frame in one go. What is small stays sharp, in front of it. */
#define NV_SMOKE 2.0f
#define NV_SMOKE_EACH 0.1f
#define NV_SMOKE_RUN 64

static uint32_t nv_smoke(const NwPacket *p, uint32_t at)
{
    static uint32_t none; /* up to here it is not worth it */
    static const NwPacket *of;
    static uint32_t seq;
    if (!nv_gpu_particles() || (of == p && seq == p->seq && at < none)) {
        return 0;
    }
    float cover[NV_SMOKE_RUN], all = 0.0f;
    uint32_t n = 0;
    for (; n < NV_SMOKE_RUN && at + n < p->ncmds && p->cmds[at + n].op == NW_CMD_PARTICLES; n++) {
        cover[n] = nv_particles_cover(&p->cmds[at + n]);
        all += cover[n] >= NV_SMOKE_EACH ? cover[n] : 0.0f;
    }
    of = p;
    seq = p->seq;
    none = at + n;
    NvVertex *v = all >= NV_SMOKE ? nv_gpu_verts(4) : NULL;
    if (!v || !nv_gpu_half_begin()) {
        return 0;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (cover[i] >= NV_SMOKE_EACH) {
            nv_particles(&p->cmds[at + i]);
        }
    }
    float top[2];
    NvState s = { .tex = nv_gpu_half_end(top), .blend = true, .mode = { NW_BLEND_ADD, NW_BLEND_ONE, NW_BLEND_SRC_ALPHA, false },
                  .zalways = true, .linear = true, .clamp_u = true, .clamp_v = true, .scissor = { 0, 0, NV_WIDTH - 1, NV_HEIGHT - 1 },
                  .scale = { 1.0f, 1.0f, 1.0f, 1.0f } };
    for (int k = 0; k < 4; k++) {
        v[k] = (NvVertex){ { k & 1 ? 1.0f : -1.0f, k & 2 ? -1.0f : 1.0f, 0.0f, 1.0f }, { (float)(k & 1), top[k >> 1] }, { 255, 255, 255, 255 } };
    }
    nv_gpu_draw(&s, v, 4, NV_QUADS, 6);
    nv.stats.draws++;
    nv.stats.tris += 2;
    for (uint32_t i = 0; i < n; i++) {
        if (cover[i] < NV_SMOKE_EACH) {
            nv_particles(&p->cmds[at + i]);
        }
    }
    return n;
}

static void nv_particles(const NwCmd *c)
{
    NvMaterial m = nv_material(c);
    if (m.surf || c->ptllist >= nv.p->nptllists || c->first + c->count > nv.p->nptls || !c->count) {
        return;
    }
    const NwPtlList *l = &nv.p->ptllists[c->ptllist];
    if (nv_gpu_particles() && nv_particles_gpu(c, &m, l)) {
        return;
    }
    const NwPtl *ptl = &nv.p->ptls[c->first];
    uint32_t live = 0;
    for (uint32_t i = 0; i < c->count; i++) {
        float t = l->head[3] - ptl[i].birth;
        live += t >= 0.0f && ptl[i].rate * t <= 62.9f;
    }
    NvVertex *v = live ? nv_gpu_verts(live * 4) : NULL;
    if (!v) {
        nv.stats.dropped += live != 0;
        return;
    }
    NwVuObject obj;
    nv_object(c, NW_VU_PTL, &obj);
    const float *lv = obj.lv;
    nv4 r0 = nv_load(lv), r1 = nv_load(lv + 4), r2 = nv_load(lv + 8), r3 = nv_load(lv + 12);
    float sx = 1.0f / (8.0f * (float)nv.width), sy = -1.0f / (8.0f * (float)nv.height);
    float su = 0.0f, sv = 0.0f;
    if (m.tex && m.tex->tex.nlevels) {
        su = 1.0f / (16.0f * (float)m.tex->tex.levels[0].width);
        sv = 1.0f / (16.0f * (float)m.tex->tex.levels[0].height);
    }
    /* The shader's (word 1 or 2, xy or zw) by corner: 1 xy, 2 xy, 1 zw, 2 zw. */
    static const uint8_t uvs[4] = { 0, 2, 1, 3 };
    float uv[4][2];
    for (int k = 0; k < 4; k++) {
        uv[k][0] = (float)((uint32_t)l->uv[uvs[k]][0] & 0x3FFFu) * su;
        uv[k][1] = (float)((uint32_t)l->uv[uvs[k]][1] & 0x3FFFu) * sv;
    }
    uint32_t n = 0;
    const nv4 scale = { sx, sy, 0.0f, 0.0f };
    for (uint32_t i = 0; i < c->count && n < live; i++) {
        __builtin_prefetch(ptl + i + 4);
        __builtin_prefetch(v + n * 4 + 8, 1);
        float t = l->head[3] - ptl[i].birth, k = ptl[i].rate * t;
        if (t < 0.0f || k > 62.9f) {
            continue;
        }
        int e = (int)k & 63, next = SDL_min(e + 1, 63);
        float f = k - (float)(int)k, tri[8], then[8];
        memcpy(tri, l->tri[e], sizeof(tri));
        memcpy(then, l->tri[next], sizeof(then));
        const uint8_t col[4] = { (uint8_t)l->tri[e][0], (uint8_t)l->tri[e][1], (uint8_t)l->tri[e][2], (uint8_t)l->tri[e][3] };
        const nv4 a = nv_load(tri) + (nv_load(then) - nv_load(tri)) * f,
                  b = nv_load(tri + 4) + (nv_load(then + 4) - nv_load(tri + 4)) * f;
        const nv4 near = __builtin_shufflevector(a, a, 0, 1, 0, 1) * scale, far = __builtin_shufflevector(b, b, 0, 1, 0, 1) * scale,
                  side = __builtin_shufflevector(a, a, 2, 3, 2, 3) * scale;
        nv4 p = r0 * (ptl[i].pos[0] + ptl[i].mom[0] * t) +
                r1 * (ptl[i].pos[1] + ptl[i].mom[1] * t + l->head[1] * t * t) +
                r2 * (ptl[i].pos[2] + ptl[i].mom[2] * t) + r3;
        const nv4 corner[4] = { p + near, p + far, p + near + side, p + far + side };
        /* Out of the picture: every corner past the same side of it. */
        const float w = p[3], left = SDL_min(SDL_min(near[0], far[0]), SDL_min(near[0], far[0]) + side[0]),
                    right = SDL_max(SDL_max(near[0], far[0]), SDL_max(near[0], far[0]) + side[0]),
                    low = SDL_min(SDL_min(near[1], far[1]), SDL_min(near[1], far[1]) + side[1]),
                    high = SDL_max(SDL_max(near[1], far[1]), SDL_max(near[1], far[1]) + side[1]);
        if (w <= 0.0f || p[0] + right < -w || p[0] + left > w || p[1] + high < -w || p[1] + low > w) {
            continue;
        }
        for (int j = 0; j < 4; j++) {
            NvVertex *o = &v[n * 4 + (uint32_t)j];
            nv_put(o->pos, corner[j]);
            o->uv[0] = uv[j][0];
            o->uv[1] = uv[j][1];
            memcpy(o->col, col, 4);
        }
        n++;
    }
    nv_gpu_verts_used(v, n * 4);
    if (!n) {
        return;
    }
    nv_draw(c, &m, nv_alpha_any, v, n * 4, NV_QUADS, n * 6);
}

/* The bug's light in Knight Time and the mech's in Crate Balls of Fire: the game takes the finished frame x what a palette gives for each
 * pixel's Z x a cone around the light, twice over at most. Neither has a fog, so the draws do it in place of one, which is
 * smooth where nv_spot has steps. */
static void nv_dark(const NwPacket *p, uint32_t i)
{
    const NwCmd *c = &p->cmds[i];
    const NwZClut *t = &p->zcluts[c->zclut - 1];
    const NwVuSpriteVertex *v = &p->verts[c->first]; /* a fan of 64: middle, rim, rim */
    static uint8_t bytes[2][NV_FOG_SIZE][4];
    if (c->count != 64 * 3) {
        return;
    }
    /* All of the palette, and past it the last entry. */
    const float zmax = (float)SDL_min(((t->base >> t->shift) + 257) << t->shift, 0x7FFFFFu);
    const float step = zmax / (float)(NV_FOG_SIZE - 2);
    for (int k = 0; k < NV_FOG_SIZE; k++) {
        const uint8_t a = (uint8_t)(nv_zclut(t, (uint32_t)(((float)k + 0.5f) * step)) >> 24);
        for (int j = 0; j < 3; j++) {
            bytes[0][k][j] = 0;
            bytes[1][k][j] = 255;
        }
        bytes[0][k][3] = bytes[1][k][3] = a;
    }
    float g[16];
    nv_gs(&p->views[c->view], g);
    const float x = (v[0].pos[0] * g[0] + g[12]) * 0.5f + 0.5f, y = 0.5f - (v[0].pos[1] * g[5] + g[13]) * 0.5f;
    const float rx = fabsf((v[1].pos[0] - v[0].pos[0]) * g[0]) * 0.5f, ry = fabsf((v[16 * 3 + 1].pos[1] - v[0].pos[1]) * g[5]) * 0.5f;
    if (rx <= 0.0f || ry <= 0.0f) {
        return;
    }
    const float at[4] = { x * NV_WIDTH, y * NV_HEIGHT, 1.0f / (rx * NV_WIDTH), 1.0f / (ry * NV_HEIGHT) };
    const float all = 255.0f / (128.0f * 128.0f), light[2] = { (float)v[0].col[3] * all,
                                                               ((float)v[1].col[3] - (float)v[0].col[3]) * all };
    if (!nv_gpu_dark((const uint8_t(*)[NV_FOG_SIZE][4])bytes, step * (float)NV_FOG_SIZE, at, light)) {
        return;
    }
    nv.dark = true;
    nv.hazy = nv.negative = false;
    nv.fog_end = i;
}

/* The game lays its fog over the finished frame, coloured by each pixel's Z through a palette. Every layer turns what is
 * there into there x m + a with m and a the Z's alone, so all of them make one table that the draws themselves apply. */
static uint32_t nv_hash(uint32_t h, const void *data, size_t size)
{
    const uint32_t *w = data;
    for (size_t i = 0; i < size / 4; i++) {
        h = (h ^ w[i]) * 0x01000193u;
    }
    return h;
}

static void nv_fog(const NwPacket *p)
{
    static float table[NV_FOG_SIZE][3], keep[NV_FOG_SIZE][3];
    uint8_t(*bytes)[NV_FOG_SIZE][4] = nv.fog;
    bool back = true, coloured = false;
    float zmax = 0.0f;
    nv.fog_end = 0;
    nv.dark = false;
    uint32_t dark = 0;
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        back = c->op == NW_CMD_TARGET ? c->target.surf.addr == NW_SURF_BACK : back;
        if (back && nv_zmode(p, c) == 0x44) {
            nv.fog_end = nv.fog_end ? nv.fog_end : i;
            zmax = SDL_max(zmax, p->verts[c->first].pos[2]);
        }
        dark = back && !dark && nv_zmode(p, c) == 0x09 ? i : dark;
    }
    if (!nv.fog_end || zmax <= 0.0f) {
        nv.fog_end = 0;
        if (dark) {
            nv_dark(p, dark);
        }
        return;
    }
    /* The same palettes and colours most frames. */
    static uint32_t made;
    static bool was_coloured;
    uint32_t key = 0x811C9DC5u;
    back = true;
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        back = c->op == NW_CMD_TARGET ? c->target.surf.addr == NW_SURF_BACK : back;
        if (back && nv_zmode(p, c) == 0x44) {
            const NwVuSpriteVertex *v = &p->verts[c->first];
            key = nv_hash(key, &p->zcluts[c->zclut - 1], sizeof(NwZClut));
            key = nv_hash(key, v->col, 4);
            key = nv_hash(key, &v->pos[2], 4);
        }
    }
    const float reach = zmax * (float)NV_FOG_SIZE / (float)(NV_FOG_SIZE - 2);
    nv.fog_step = zmax / (float)(NV_FOG_SIZE - 2);
    if (key == made) {
        nv_gpu_fog((const uint8_t(*)[NV_FOG_SIZE][4])bytes, reach, was_coloured);
        return;
    }
    made = key;
    const float step = nv.fog_step;
    for (int i = 0; i < NV_FOG_SIZE; i++) {
        for (int j = 0; j < 3; j++) {
            table[i][j] = 0.0f;
            keep[i][j] = 1.0f;
        }
    }
    back = true;
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        back = c->op == NW_CMD_TARGET ? c->target.surf.addr == NW_SURF_BACK : back;
        if (!back || nv_zmode(p, c) != 0x44) {
            continue;
        }
        const NwZClut *t = &p->zcluts[c->zclut - 1];
        const NwVuSpriteVertex *v = &p->verts[c->first];
        for (int k = 0; k < NV_FOG_SIZE - 1; k++) {
            float z = ((float)k + 0.5f) * step;
            if (z > v->pos[2] + step) {
                break;
            }
            uint32_t e = nv_zclut(t, (uint32_t)z);
            float a = (float)(e >> 24) * (float)v->col[3] / (128.0f * 128.0f), *o = table[k], *m = keep[k];
            a = SDL_min(a, t->alpha ? 1.0f : 255.0f / 128.0f); /* past 1 it turns the frame into its negative: the X-rays */
            for (int j = 0; j < 3; j++) {
                float col = (float)v->col[j] / 128.0f;
                if (t->alpha) { /* the haze: the frame itself x the colour (and bent, which is left out) */
                    float tint = 1.0f - a + a * col;
                    o[j] *= tint;
                    m[j] *= tint;
                } else {
                    float s = (float)(e >> (j * 8) & 0xFFu) / 255.0f * col * a;
                    o[j] = o[j] * (1.0f - a) + s;
                    m[j] *= 1.0f - a;
                }
            }
        }
    }
    bool negative = false;
    nv.hazy = false;
    for (int i = 0; i < NV_FOG_SIZE; i++) {
        nv.hazy |= table[i][0] + table[i][1] + table[i][2] > 0.1f;
        negative |= keep[i][1] < -0.2f; /* the fogs that only just pass 1 are not worth the slower shader */
    }
    for (int i = 0; i < NV_FOG_SIZE; i++) {
        const bool flip = negative && keep[i][1] < 0.0f;
        for (int j = 0; j < 3; j++) {
            keep[i][j] = flip ? -keep[i][j] : keep[i][j];
            bytes[0][i][j] = nv_byte(table[i][j] * 255.0f + 0.5f);
            bytes[1][i][j] = nv_byte(keep[i][j] * 255.0f + 0.5f);
        }
        const uint8_t *m = bytes[1][i];
        coloured |= SDL_abs(m[0] - m[1]) > 2 || SDL_abs(m[1] - m[2]) > 2;
        bytes[0][i][3] = m[1];
        bytes[1][i][3] = flip ? 0 : 255;
    }
    coloured |= negative;
    nv.negative = negative;
    was_coloured = coloured;
    nv_gpu_fog((const uint8_t(*)[NV_FOG_SIZE][4])bytes, reach, coloured);
}

/* The console's memory answers slowly and nothing fetches ahead of a program that jumps about as this does. */
static void nv_ahead(const NwPacket *p, uint32_t i)
{
    if (i + 4 >= p->ncmds) {
        return;
    }
    const char *cmd = (const char *)&p->cmds[i + 4];
    for (size_t at = 0; at < sizeof(NwCmd); at += 32) {
        __builtin_prefetch(cmd + at);
    }
    const NwCmd *c = &p->cmds[i + 3];
    if (c->op == NW_CMD_TARGET || c->op == NW_CMD_CLEAR || c->op == NW_CMD_WAVES) {
        return;
    }
    if (c->mtl != NW_MTL_NONE) {
        const char *mtl = (const char *)&p->mtls[c->mtl];
        for (size_t at = 0; at < sizeof(NwMtlSnap); at += 32) {
            __builtin_prefetch(mtl + at);
        }
    }
    if (c->op == NW_CMD_DRAW || c->op == NW_CMD_DRAW_OT) {
        __builtin_prefetch(c->mesh);
        __builtin_prefetch((const char *)c->mesh + 32);
    }
    c = &p->cmds[i + 1];
    if (c->op != NW_CMD_TARGET && c->op != NW_CMD_CLEAR && c->op != NW_CMD_WAVES && c->mtl != NW_MTL_NONE &&
        p->mtls[c->mtl].tex) {
        const NwGpuTex *t = p->mtls[c->mtl].tex;
        __builtin_prefetch(&t->alpha);
        __builtin_prefetch(&t->gl);
        __builtin_prefetch((const void *)(uintptr_t)t->gl.index);
    }
}

static void nv_run(const NwPacket *p)
{
    nv.view = UINT32_MAX;
    nv.palette.gpu = 0;
    nv.ntables = 0;
    int now = NV_TIME_MESHES;
    uint64_t since = SDL_GetTicksNS();
    nv_fog(p);
    nv.back = true;
    nv.shadows = 0;
    nv.tinted = false;
    nv.gpu_waves = 0;
    nv.copy = 0;
    nv.copied = nv.drawn = nv.copies = 0;
    nv.taken = 0;
    for (uint32_t i = 0; i < p->ncmds; i++) {
        const NwCmd *c = &p->cmds[i];
        nv_ahead(p, i);
        nv.cmd = i;
        static const uint8_t kinds[] = { [NW_CMD_SKIN] = NV_TIME_SKINS, [NW_CMD_SPRITES] = NV_TIME_PARTICLES,
                                         [NW_CMD_PARTICLES] = NV_TIME_PARTICLES, [NW_CMD_VERTS] = NV_TIME_VERTS };
        const int kind = c->op < SDL_arraysize(kinds) ? kinds[c->op] : NV_TIME_MESHES;
        if (kind != now) {
            uint64_t t = SDL_GetTicksNS();
            nv.stats.ns[now] += (uint32_t)(t - since);
            since = t;
            now = kind;
        }
        if (c->op == NW_CMD_TARGET) {
            nv.back = c->target.surf.addr == NW_SURF_BACK;
            nv.target = c->target.surf.addr;
            if (nv.back) {
                nv.width = c->target.width;
                nv.height = c->target.height;
                nv.view = UINT32_MAX;
            }
            continue;
        }
        if (c->op == NW_CMD_WAVES) {
            nv.waves = c->first < p->nwaves ? &p->waves[c->first] : NULL;
            nv.gpu_waves = 0;
            continue;
        }
        if (c->op == NW_CMD_VOLUMES) { /* the mask is as wide as this; its volumes are drawn over the frame */
            nv_untint();
            nv.shadows = nv.target;
            nv.width = c->volumes.width;
            nv.view = UINT32_MAX;
            continue;
        }
        if (!nv.back && c->op == NW_CMD_VERTS && nv.shadows == nv.target && nv.shadows && c->stencil &&
            c->stencil != NW_STENCIL_SHADOWED) {
            nv_verts(c);
            continue;
        }
        if (!nv.back) {
            if (c->op == NW_CMD_RECT) {
                nv_pause_part(c);
                nv_take(p, i);
            }
            nv.stats.dropped++;
            continue;
        }
        switch (c->op) {
        case NW_CMD_DRAW: {
            const uint32_t run = nv_small_run(p, i);
            if (run) {
                i += run - 1;
                break;
            }
        }
        /* fall through */
        case NW_CMD_DRAW_OT:
            nv_mesh(c);
            break;
        case NW_CMD_CLEAR:
            nv_clear(c);
            break;
        case NW_CMD_RECT:
            nv_rect(c);
            break;
        case NW_CMD_SPRITES:
            nv_sprites(c);
            break;
        case NW_CMD_SKIN:
            nv_skin(c);
            break;
        case NW_CMD_VERTS:
            nv_verts(c);
            break;
        case NW_CMD_PARTICLES: {
            const uint32_t run = nv_smoke(p, i);
            if (run) {
                i += run - 1;
                break;
            }
            nv_particles(c);
            break;
        }
        default:
            break;
        }
        nv.drawn = i + 1;
    }
    nv.waves = NULL;
    nv.stats.ns[now] += (uint32_t)(SDL_GetTicksNS() - since);
}

bool nv_render_frame(void)
{
    const NwPacket *p = nw_packet_take();
    uint32_t njobs = nw_gpu_take(p ? p->seq : 0, &nv.jobs, &nv.jobcap);
    bool idle = false;
    const uint64_t jobs = SDL_GetTicksNS();
    for (uint32_t i = 0; i < njobs; i++) {
        if (nv.jobs[i].op >= NW_GPU_FREE_MESH && nv.jobs[i].op != NW_GPU_FREE_HOST && !idle) {
            nv_gpu_idle();
            idle = true;
        }
        nv_job(&nv.jobs[i]);
    }
    const uint64_t took = njobs ? SDL_GetTicksNS() - jobs : 0;
    if (took > 250 * SDL_NS_PER_MS) {
        nw_log_warn(NW_LOG_GFX, "%u meshes and textures to load or free took %u ms", (unsigned)njobs, (unsigned)(took / SDL_NS_PER_MS));
    }
    if (!p || p->seq == nv.seq) {
        return false;
    }
    nv.p = p;
    nv.seq = p->seq;
    nv.stats = (NvStats){ 0 };
    uint64_t wait = SDL_GetTicksNS();
    nv_pause_picture();
    nv_gpu_begin();
    uint64_t start = SDL_GetTicksNS();
    nv.stats.wait_us = (uint32_t)((start - wait) / 1000);
    nv_run(p);
    nv_overlay_draw();
    nv.stats.cpu_us = (uint32_t)((SDL_GetTicksNS() - start) / 1000);
    nv.stats.gpu_us = nv_gpu_waited_us();
    nv_gpu_end();
    return true;
}
