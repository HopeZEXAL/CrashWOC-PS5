#include "shaders.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/shacccg.h>

#include "gpu_gxm.h"
#include "platform/log.h"

/* uLv is rows for row vectors, as four vectors so that no matrix convention matters. uMisc: the texcoords' offset, the
 * fog's scale. The colour goes through a texcoord: past 1.0 it must not be clamped before the texture. */
static const char nv_vs_out[] =
    "    float4 out vPos : POSITION, float2 out vUv : TEXCOORD0, half4 out vCol : TEXCOORD1,\n"
    "    float3 out vFog : TEXCOORD2)\n"
    "{\n";

static const char nv_vs_mesh[] =
    "void main(float3 aPos, float2 aTex, float4 aCol,\n"
    "    uniform float4 uLv[4], uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_mesh_body[] =
    "    float4 p = uLv[0] * aPos.x + uLv[1] * aPos.y + uLv[2] * aPos.z + uLv[3];\n"
    "    vUv = (aTex + uMisc.xy) * (1.0f / 4096.0f);\n";

static const char nv_vs_clip[] =
    "void main(float4 aPos, float2 aTex, float4 aCol, uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_clip_body[] =
    "    float4 p = aPos;\n"
    "    vUv = aTex;\n";

/* uLight: x, y and z of the three lights' directions, the ambient light, their three colours, the material's colour, and how
 * much of the vertex colour stays as it is and is lit. */
static const char nv_vs_lights[] =
    "float3 lights(float3 n, uniform float4 uLight[9])\n"
    "{\n"
    "    float3 d = max(uLight[0].xyz * n.x + uLight[1].xyz * n.y + uLight[2].xyz * n.z, float3(0.0f, 0.0f, 0.0f));\n"
    "    return uLight[3].xyz + uLight[4].xyz * d.x + uLight[5].xyz * d.y + uLight[6].xyz * d.z;\n"
    "}\n";

static const char nv_vs_lit[] =
    "void main(float4 aPos, float4 aTex, float4 aCol,\n"
    "    uniform float4 uLv[4], uniform float4 uLight[9], uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_lit_body[] =
    "    float4 p = uLv[0] * aPos.x + uLv[1] * aPos.y + uLv[2] * aPos.z + uLv[3];\n"
    "    float3 lit = lights(float3(aPos.w, aTex.z * (1.0f / 4096.0f), aTex.w * (1.0f / 4096.0f)), uLight);\n"
    "    float3 rgb = aCol.xyz * uLight[8].x + aCol.xyz * lit * uLight[8].y + uLight[7].xyz * lit;\n"
    "    float4 col = float4(min(rgb, float3(1.0f, 1.0f, 1.0f)), aCol.w);\n"
    "    vUv = (aTex.xy + uMisc.xy) * (1.0f / 4096.0f);\n";

/* The weights need not add up to one; the normal turns under one joint. */
static const char nv_vs_skin[] =
    "void main(float3 aPos, float3 aNrm, float2 aTex, float4 aWeight, float4 aJoint,\n"
    "    uniform float4 uJoint[192] : BUFFER[0],\n"
    "    uniform float4 uLv[4], uniform float4 uLight[9], uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_skin_body[] =
    "    float4 q = float4(aPos, 1.0f);\n"
    "    float3 w = aWeight.xyz * (1.0f / 32768.0f);\n"
    "    int a = int(aJoint.x) * 3;\n"
    "    int b = int(aJoint.y) * 3;\n"
    "    int c = int(aJoint.z) * 3;\n"
    "    int n = int(aJoint.w) * 3;\n"
    "    float3 s = float3(dot(uJoint[a], q), dot(uJoint[a + 1], q), dot(uJoint[a + 2], q)) * w.x\n"
    "        + float3(dot(uJoint[b], q), dot(uJoint[b + 1], q), dot(uJoint[b + 2], q)) * w.y\n"
    "        + float3(dot(uJoint[c], q), dot(uJoint[c + 1], q), dot(uJoint[c + 2], q)) * w.z;\n"
    "    float3 nrm = float3(dot(uJoint[n].xyz, aNrm), dot(uJoint[n + 1].xyz, aNrm), dot(uJoint[n + 2].xyz, aNrm));\n"
    "    float4 p = uLv[0] * s.x + uLv[1] * s.y + uLv[2] * s.z + uLv[3];\n"
    "    float3 lit = lights(nrm, uLight);\n"
    "    float4 col = float4(min(uLight[7].xyz * lit, float3(1.0f, 1.0f, 1.0f)), uLight[7].w);\n"
    "    vUv = aTex + uMisc.xy;\n";

/* One instance a particle, four corners each. uTable: 64 steps of its life, each the first edge and the side, the second edge,
 * and the colour; the edges in clip space. uList: gravity, time. uUv: the corners' texcoords. */
static const char nv_vs_particle[] =
    "void main(float4 aPos, float4 aMom, float4 aCorner,\n"
    "    uniform float4 uTable[192] : BUFFER[0],\n"
    "    uniform float4 uLv[4], uniform float4 uList, uniform float4 uUv[2], uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_particle_body[] =
    "    float t = uList.y - aPos.w;\n"
    "    float k = aMom.w * t;\n"
    "    float e = floor(clamp(k, 0.0f, 63.0f));\n"
    "    float f = k - e;\n"
    "    int i = int(e) * 3;\n"
    "    int j = int(min(e + 1.0f, 63.0f)) * 3;\n"
    "    float4 a = uTable[i] + (uTable[j] - uTable[i]) * f;\n"
    "    float4 b = uTable[i + 1] + (uTable[j + 1] - uTable[i + 1]) * f;\n"
    "    float3 s = aPos.xyz + aMom.xyz * t;\n"
    "    s.y += uList.x * t * t;\n"
    "    float4 p = uLv[0] * s.x + uLv[1] * s.y + uLv[2] * s.z + uLv[3];\n"
    "    p.xy += a.xy + (b.xy - a.xy) * aCorner.x + a.zw * aCorner.y;\n"
    "    if (t < 0.0f || k > 62.9f)\n"
    "        p = float4(2.0f, 2.0f, 2.0f, 1.0f);\n"
    "    float2 u0 = uUv[0].xy + (uUv[0].zw - uUv[0].xy) * aCorner.x;\n"
    "    float2 u1 = uUv[1].xy + (uUv[1].zw - uUv[1].xy) * aCorner.x;\n"
    "    vUv = u0 + (u1 - u0) * aCorner.y;\n"
    "    float4 col = uTable[i + 2];\n";

/* uWave: by a vertex's third texcoord, how far its texcoords and its height are off. uLight: the texcoords over the screen
 * (by, from), their most and the wave's share, the colour. */
static const char nv_vs_water[] =
    "void main(float4 aPos, float4 aTex,\n"
    "    uniform float4 uWave[32] : BUFFER[0],\n"
    "    uniform float4 uLv[4], uniform float4 uLight[3], uniform float4 uMisc, uniform float4 uScale,\n";
static const char nv_vs_water_body[] =
    "    float at = aTex.z - floor(aTex.z * (1.0f / 32.0f)) * 32.0f;\n"
    "    float4 w = uWave[int(at)];\n"
    "    float4 p = uLv[0] * aPos.x + uLv[1] * (aPos.y + w.w) + uLv[2] * aPos.z + uLv[3];\n"
    "    float2 uv = w.xy * uLight[1].z;\n"
    "    if (p.w > 0.01f) {\n"
    "        p = float4(p.xyz * (1.0f / p.w), 1.0f);\n"
    "        uv = min(uv + p.xy * uLight[0].xy + uLight[0].zw, uLight[1].xy);\n"
    "    }\n"
    "    vUv = uv;\n"
    "    float4 col = uLight[2];\n";

static const char nv_vs_colour[] = "    float4 col = aCol;\n";

static const char nv_vs_end[] =
    "    vPos = p;\n"
    "    vCol = half4(col * uScale);\n"
    "    vFog = float3((p.w - p.z) * uMisc.z, p.w * 0.25f, p.w);\n"
    "}\n";

static const char nv_fs[] =
    "half4 main(float2 vUv : TEXCOORD0, half4 vCol : TEXCOORD1\n"
    "#if FOG\n"
    "    , float3 vFog : TEXCOORD2, uniform sampler2D uFog\n"
    "#endif\n"
    "#if TEX\n"
    "    , uniform sampler2D uTex\n"
    "#endif\n"
    "#if TEST\n"
    "    , uniform half uRef\n"
    "#endif\n"
    "    )\n"
    "{\n"
    "    half4 c = vCol;\n"
    "#if TEX\n"
    "    c *= half4(tex2D(uTex, vUv));\n"
    "#endif\n"
    "#if TEST == 1\n"
    "    if (c.a < uRef) discard;\n"
    "#elif TEST == 2\n"
    "    if (c.a >= uRef) discard;\n"
    "#endif\n"
    "#if FOG\n"
    "    half4 f = half4(tex2Dproj(uFog, vFog));\n"
    "    c.rgb = min(c.rgb, half3(1.0h, 1.0h, 1.0h));\n"
    "#if COLOURED\n"
    "    half4 m = half4(tex2Dproj(uFog, float3(vFog.x, vFog.y * 3.0f, vFog.z)));\n"
    "    c.rgb *= m.rgb * (m.a * 2.0h - 1.0h);\n"
    "#else\n"
    "    c.rgb *= f.a;\n"
    "#endif\n"
    "#if FOG == 1\n"
    "    c.rgb += f.rgb;\n"
    "#endif\n"
    "#endif\n"
    "#if ASCOLOUR\n"
    "    c.rgb = c.aaa;\n"
    "#endif\n"
    "    return c;\n"
    "}\n";

/* nv_gpu_dark's. uSpot: its at; uLight: its light. */
static const char nv_fs_dark[] =
    "half4 main(float2 vUv : TEXCOORD0, half4 vCol : TEXCOORD1, float3 vFog : TEXCOORD2, float4 vAt : WPOS,\n"
    "    uniform sampler2D uFog, uniform float4 uSpot, uniform float4 uLight\n"
    "#if TEX\n"
    "    , uniform sampler2D uTex\n"
    "#endif\n"
    "#if TEST\n"
    "    , uniform half uRef\n"
    "#endif\n"
    "    )\n"
    "{\n"
    "    half4 c = vCol;\n"
    "#if TEX\n"
    "    c *= half4(tex2D(uTex, vUv));\n"
    "#endif\n"
    "#if TEST == 1\n"
    "    if (c.a < uRef) discard;\n"
    "#elif TEST == 2\n"
    "    if (c.a >= uRef) discard;\n"
    "#endif\n"
    "    half deep = half(tex2Dproj(uFog, vFog).a);\n"
    "    half r = half(min(length((vAt.xy - uSpot.xy) * uSpot.zw), 1.0f));\n"
    "    half k = min(deep * (half(uLight.x) + half(uLight.y) * r), 1.9921875h);\n"
    "    c.rgb = min(c.rgb, half3(1.0h, 1.0h, 1.0h)) * k;\n"
    "    return c;\n"
    "}\n";

static SceShaccCgSourceFile nv_source = { "main.cg", NULL, 0 };

static SceShaccCgSourceFile *nv_open(const char *name, const SceShaccCgSourceLocation *from,
                                     const SceShaccCgCompileOptions *options, const char **error)
{
    (void)name, (void)from, (void)options, (void)error;
    return &nv_source;
}

static bool nv_compiler(void)
{
    static int loaded;
    static const char *const paths[] = {
        "ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx", "ux0:data/crashwoc-nuworld/libshacccg.suprx",
    };
    for (size_t i = 0; !loaded && i < SDL_arraysize(paths); i++) {
        int id = sceKernelLoadStartModule(paths[i], 0, NULL, 0, NULL, NULL);
        nw_log_info(NW_LOG_GFX, "%s: 0x%08x", paths[i], (unsigned)id);
        if (id >= 0) {
            loaded = 1;
            sceShaccCgSetDefaultAllocator(malloc, free);
        }
    }
    return loaded;
}

static void *nv_compile(const char *text, SceShaccCgTargetProfile profile, size_t *size, char *error, int esize)
{
    SceShaccCgCompileOptions options = { 0 };
    SceShaccCgCallbackList callbacks = { 0 };
    nv_source.text = text;
    nv_source.size = (SceUInt32)strlen(text);
    sceShaccCgInitializeCompileOptions(&options);
    options.mainSourceFile = nv_source.fileName;
    options.targetProfile = profile;
    options.entryFunctionName = "main";
    options.macroDefinitions = NULL;
    options.useFx = 1;
    options.optimizationLevel = 3;
    options.useFastmath = 1;
    options.useFastprecision = 0;
    options.useFastint = 0;
    sceShaccCgInitializeCallbackList(&callbacks, SCE_SHACCCG_TRIVIAL);
    callbacks.openFile = nv_open;
    const SceShaccCgCompileOutput *out = sceShaccCgCompileProgram(&options, &callbacks, 0);
    void *program = NULL;
    SDL_strlcpy(error, "The shader compiler gave no answer.", (size_t)esize);
    if (out) {
        for (int i = 0; i < out->diagnosticCount; i++) {
            const SceShaccCgDiagnosticMessage *d = &out->diagnostics[i];
            nw_log_warn(NW_LOG_GFX, "shader line %d: %s", d->location ? (int)d->location->lineNumber : 0, d->message);
            if (d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR) {
                SDL_snprintf(error, (size_t)esize, "Shader line %d: %s",
                             d->location ? (int)d->location->lineNumber : 0, d->message);
            }
        }
        if (out->programData && out->programSize) {
            program = SDL_malloc(out->programSize);
            *size = out->programSize;
            if (program) {
                memcpy(program, out->programData, *size);
            }
        }
        sceShaccCgDestroyCompileOutput(out);
    }
    if (!program) {
        nw_log_error(NW_LOG_GFX, "shader not compiled: %s\n%s", error, text);
    }
    return program;
}

static uint64_t nv_hash(const char *text)
{
    uint64_t h = 0xCBF29CE484222325u;
    for (; *text; text++) {
        h = (h ^ (uint8_t)*text) * 0x100000001B3u;
    }
    return h;
}

/* Vertex programs first, then the fragment programs by NV_FS. */
static void nv_source_of(int index, char *text, size_t size)
{
    if (index < NV_VS_COUNT) {
        static const char *const heads[] = { nv_vs_mesh, nv_vs_clip, nv_vs_lit, nv_vs_skin, nv_vs_particle,
                                             nv_vs_water };
        static const char *const bodies[] = { nv_vs_mesh_body, nv_vs_clip_body, nv_vs_lit_body, nv_vs_skin_body,
                                              nv_vs_particle_body, nv_vs_water_body };
        bool lit = index == NV_VS_LIT || index == NV_VS_SKIN;
        SDL_snprintf(text, size, "%s%s%s%s%s%s", lit ? nv_vs_lights : "", heads[index], nv_vs_out, bodies[index],
                     index >= NV_VS_NEEDED ? "" : nv_vs_colour, nv_vs_end);
        return;
    }
    index -= NV_VS_COUNT;
    int fx = index % NV_FX_COUNT, test = index / NV_FX_COUNT % 3, tex = index / NV_FX_COUNT / 3;
    if (fx == NV_FX_DARK) {
        SDL_snprintf(text, size, "#define TEX %d\n#define TEST %d\n%s", tex, test, nv_fs_dark);
        return;
    }
    int fog = fx == NV_FX_MIX || fx == NV_FX_MIX_COLOURED ? 1 : fx == NV_FX_DIM || fx == NV_FX_DIM_COLOURED ? 2 : 0;
    SDL_snprintf(text, size,
                 "#define TEX %d\n#define TEST %d\n#define FOG %d\n#define COLOURED %d\n#define ASCOLOUR %d\n%s", tex, test,
                 fog, fx == NV_FX_MIX_COLOURED || fx == NV_FX_DIM_COLOURED, fx == NV_FX_ALPHA, nv_fs);
}

bool nv_shaders_load(NvShaders *out, const char *dir, void (*progress)(int done, int total), char *error, int size)
{
    const int total = NV_VS_COUNT + NV_FS_COUNT;
#ifdef NV_EMULATOR_SHADERS
    nv_emulator_shaders(out);
    return true;
#endif
    SDL_CreateDirectory(dir);
    for (int i = 0; i < total; i++) {
        static char text[4096];
        char path[256];
        size_t bytes = 0;
        nv_source_of(i, text, sizeof(text));
        SDL_snprintf(path, sizeof(path), "%s%016llx.gxp", dir, (unsigned long long)nv_hash(text));
        void *program = SDL_LoadFile(path, &bytes);
        if (program && sceGxmProgramCheck(program) < 0) {
            SDL_free(program);
            program = NULL;
        }
        if (!program) {
            progress(i, total);
            if (!nv_compiler()) {
                SDL_strlcpy(error, "libshacccg.suprx is missing. Install it (the ShaRKF00D app does it) so that it is in "
                                   "ur0:data/, and start this again.", (size_t)size);
                return false;
            }
            uint64_t start = SDL_GetTicks();
            program = nv_compile(text, i < NV_VS_COUNT ? SCE_SHACCCG_PROFILE_VP : SCE_SHACCCG_PROFILE_FP, &bytes, error,
                                 size);
            if (!program && ((i >= NV_VS_NEEDED && i < NV_VS_COUNT) ||
                             (i >= NV_VS_COUNT && (i - NV_VS_COUNT) % NV_FX_COUNT == NV_FX_DARK))) {
                nw_log_warn(NW_LOG_GFX, "program %d is left out: %s", i, error);
                continue;
            }
            if (!program) {
                return false;
            }
            nw_log_info(NW_LOG_GFX, "shader %d of %d compiled in %d ms, %d bytes", i + 1, total,
                        (int)(SDL_GetTicks() - start), (int)bytes);
            SDL_SaveFile(path, program, bytes);
        }
        if (i < NV_VS_COUNT) {
            out->vs[i] = program;
        } else {
            out->fs[i - NV_VS_COUNT] = program;
        }
    }
    return true;
}
