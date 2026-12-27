/* NWGL: GLSL 3.30 core to SPIR-V for Vulkan through glslang's relaxed Vulkan rules
 * (GL_EXT_vulkan_glsl_relaxed): loose uniforms go into one default block at binding 0
 * of set 0, samplers get bindings of their own, and the reflection tells the GL API
 * where each uniform lives. */
#include "nwgl_glsl.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <regex>
#include <string>
#include <vector>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <glslang/SPIRV/GlslangToSpv.h>

namespace {

/* GL type enums, for the ones the reflection reports. */
enum : unsigned {
    T_SAMPLER_2D = 0x8B5E,
    T_INT_SAMPLER_2D = 0x8DCA,
    T_UNSIGNED_INT_SAMPLER_2D = 0x8DD2,
    T_SAMPLER_BUFFER = 0x8DC2,
    T_INT_SAMPLER_BUFFER = 0x8DD0,
    T_UNSIGNED_INT_SAMPLER_BUFFER = 0x8DD8,
};

bool g_initialized;

void init_once()
{
    if (!g_initialized) {
        glslang::InitializeProcess();
        g_initialized = true;
    }
}

void set_log(char *log, size_t size, const std::string &text)
{
    if (log && size) {
        snprintf(log, size, "%s", text.c_str());
    }
}

void setup(glslang::TShader &shader, const char *const *src, EShLanguage stage)
{
    shader.setStrings(src, 1);
    shader.setEnvInput(glslang::EShSourceGlsl, stage, glslang::EShClientVulkan, 100);
    shader.setEnvClient(glslang::EShClientVulkan, glslang::EShTargetVulkan_1_1);
    shader.setEnvTarget(glslang::EShTargetSpv, glslang::EShTargetSpv_1_3);
    shader.setEnvInputVulkanRulesRelaxed();
    shader.setGlobalUniformBlockName("nwgl_Default");
    shader.setGlobalUniformSet(0);
    shader.setGlobalUniformBinding(0);
    shader.setAutoMapBindings(true);
    shader.setAutoMapLocations(true);
    /* Opaque uniforms start after the default block's binding, each stage in a range of its own:
     * glslang maps each stage alone, and one set holds both. */
    unsigned shift = stage == EShLangFragment ? 32 : 1;
    shader.setShiftBinding(glslang::EResTexture, shift);
    shader.setShiftBinding(glslang::EResSampler, shift);
}

const EShMessages kMessages = (EShMessages)(EShMsgSpvRules | EShMsgVulkanRules);

NwglSamplerKind sampler_kind(unsigned type)
{
    switch (type) {
    case T_SAMPLER_2D:
    case T_INT_SAMPLER_2D:
    case T_UNSIGNED_INT_SAMPLER_2D:
        return NWGL_SAMPLER_2D;
    case T_SAMPLER_BUFFER:
    case T_INT_SAMPLER_BUFFER:
    case T_UNSIGNED_INT_SAMPLER_BUFFER:
        return NWGL_SAMPLER_BUFFER;
    default:
        return NWGL_SAMPLER_NONE;
    }
}

uint32_t *copy_words(const std::vector<unsigned> &v, size_t *n)
{
    *n = v.size();
    uint32_t *w = (uint32_t *)malloc(v.size() * sizeof(uint32_t));
    if (w) {
        memcpy(w, v.data(), v.size() * sizeof(uint32_t));
    }
    return w;
}

/* glslang's automatic bindings skip a sampler it does not trace as live (one handed to a function as an
 * argument, say) and leave it at binding 0, on top of the default block, while the reflection still lists
 * it. So each sampler gets its binding written in: the source is preprocessed (its macros may name the
 * type) and every opaque uniform without a layout gets the next binding of its stage. */
std::string bind_samplers(const char *source, EShLanguage stage)
{
    glslang::TShader pre(stage);
    setup(pre, &source, stage);
    std::string out;
    glslang::TShader::ForbidIncluder includer;
    if (!pre.preprocess(GetDefaultResources(), 100, ENoProfile, false, false, kMessages, &out, includer)) {
        return source;
    }
    static const std::regex decl(
        R"((^|[;{}\n])(\s*)uniform\s+((?:(?:lowp|mediump|highp)\s+)?[iu]?sampler\w+)\s+(\w+)\s*(\[\s*(\d+)\s*\])?\s*;)");
    unsigned next = 0; /* setup()'s shift moves it into the stage's range */
    std::string result;
    auto begin = std::sregex_iterator(out.begin(), out.end(), decl);
    size_t last = 0;
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        const std::smatch &m = *it;
        result.append(out, last, (size_t)m.position(0) - last);
        result += m[1].str() + m[2].str() + "layout(binding = " + std::to_string(next) + ") uniform " + m[3].str() +
                  " " + m[4].str() + m[5].str() + ";";
        next += m[6].matched ? (unsigned)std::stoul(m[6].str()) : 1u;
        last = (size_t)(m.position(0) + m.length(0));
    }
    result.append(out, last, std::string::npos);
    if (next == 0) {
        return result;
    }
    /* GLSL 3.30 takes a binding layout with 420pack */
    size_t version = result.find("#version");
    size_t eol = version == std::string::npos ? std::string::npos : result.find('\n', version);
    const char *ext = "#extension GL_ARB_shading_language_420pack : enable\n";
    if (eol == std::string::npos) {
        return std::string(ext) + result;
    }
    return result.insert(eol + 1, ext);
}

} // namespace

extern "C" int nwgl_glsl_check(int fragment, const char *source, char *log, size_t log_size)
{
    init_once();
    EShLanguage stage = fragment ? EShLangFragment : EShLangVertex;
    glslang::TShader shader(stage);
    setup(shader, &source, stage);
    if (!shader.parse(GetDefaultResources(), 100, false, kMessages)) {
        set_log(log, log_size, shader.getInfoLog());
        return 0;
    }
    set_log(log, log_size, "");
    return 1;
}

extern "C" int nwgl_glsl_link(const char *vs, const char *fs, NwglProgramInfo *out, char *log, size_t log_size)
{
    init_once();
    memset(out, 0, sizeof(*out));
    glslang::TShader vsh(EShLangVertex), fsh(EShLangFragment);
    const std::string vs_bound = bind_samplers(vs, EShLangVertex), fs_bound = bind_samplers(fs, EShLangFragment);
    const char *vs_src = vs_bound.c_str(), *fs_src = fs_bound.c_str();
    setup(vsh, &vs_src, EShLangVertex);
    setup(fsh, &fs_src, EShLangFragment);
    if (!vsh.parse(GetDefaultResources(), 100, false, kMessages)) {
        set_log(log, log_size, std::string("vertex: ") + vsh.getInfoLog());
        return 0;
    }
    if (!fsh.parse(GetDefaultResources(), 100, false, kMessages)) {
        set_log(log, log_size, std::string("fragment: ") + fsh.getInfoLog());
        return 0;
    }
    glslang::TProgram program;
    program.addShader(&vsh);
    program.addShader(&fsh);
    if (!program.link(kMessages) || !program.mapIO()) {
        set_log(log, log_size, program.getInfoLog());
        return 0;
    }
    if (!program.buildReflection(EShReflectionDefault | EShReflectionSeparateBuffers)) {
        set_log(log, log_size, "reflection failed");
        return 0;
    }

    /* The default block's size. */
    for (int i = 0; i < program.getNumUniformBlocks(); i++) {
        const glslang::TObjectReflection &b = program.getUniformBlock(i);
        if (b.name == "nwgl_Default" || b.getBinding() == 0) {
            out->block_size = b.size;
        }
    }

    int n = program.getNumUniformVariables();
    out->uniforms = (NwglUniformInfo *)calloc(n ? n : 1, sizeof(NwglUniformInfo));
    out->max_binding = 0;
    for (int i = 0; i < n; i++) {
        const glslang::TObjectReflection &u = program.getUniform(i);
        NwglUniformInfo *d = &out->uniforms[out->nuniforms];
        std::string name = u.name;
        /* "u_x[0]" reflects as an array named "u_x". */
        size_t br = name.find('[');
        if (br != std::string::npos) {
            name = name.substr(0, br);
        }
        snprintf(d->name, sizeof(d->name), "%s", name.c_str());
        d->type = (unsigned)u.glDefineType;
        d->count = u.size > 0 ? u.size : 1;
        d->sampler = sampler_kind(d->type);
        if (d->sampler != NWGL_SAMPLER_NONE) {
            d->offset = -1;
            d->binding = u.getBinding();
            if (d->binding > out->max_binding) {
                out->max_binding = d->binding;
            }
        } else {
            if (u.index < 0) {
                continue; /* not in the default block */
            }
            d->offset = u.offset;
            d->binding = -1;
            d->array_stride = u.arrayStride;
        }
        out->nuniforms++;
    }

    for (int i = 0; i < program.getNumPipeInputs(); i++) {
        const glslang::TObjectReflection &a = program.getPipeInput(i);
        unsigned loc = a.layoutLocation();
        if (loc < 32) {
            if (out->nattribs < 16) {
                snprintf(out->attrib_names[out->nattribs], sizeof(out->attrib_names[0]), "%s", a.name.c_str());
                out->attrib_locations[out->nattribs++] = (int)loc;
            }
            out->attrib_mask |= 1u << loc;
            switch ((unsigned)a.glDefineType) {
            case 0x1404: case 0x1405: case 0x8B53: case 0x8B54: case 0x8B55: case 0x8DC6: case 0x8DC7: case 0x8DC8:
                out->attrib_int_mask |= 1u << loc;
                break;
            default:
                break;
            }
        }
    }

    std::vector<unsigned> spv;
    spv::SpvBuildLogger logger;
    glslang::SpvOptions opts;
    opts.disableOptimizer = true;
    opts.validate = false;
    glslang::GlslangToSpv(*program.getIntermediate(EShLangVertex), spv, &logger, &opts);
    out->vs = copy_words(spv, &out->vs_words);
    spv.clear();
    glslang::GlslangToSpv(*program.getIntermediate(EShLangFragment), spv, &logger, &opts);
    out->fs = copy_words(spv, &out->fs_words);
    set_log(log, log_size, logger.getAllMessages());
    return out->vs && out->fs;
}

extern "C" void nwgl_glsl_free(NwglProgramInfo *info)
{
    free(info->vs);
    free(info->fs);
    free(info->uniforms);
    memset(info, 0, sizeof(*info));
}
