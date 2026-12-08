// mod (T4 maps): World at War technique sets -> engine technique sets.
//
// WaW's shaders are D3D9 shader model 3 bytecode like the engine's own, so they are used as they are; what differs is
// around them:
//   - technique slots: WaW has 59 (its MaterialTechniqueType), the engine 130. Slots are matched by technique type
//     name; an engine slot WaW has no technique for (dlight, glight, alpha, NV INTZ variants) takes the closest one.
//   - code constants and code samplers: both games number them differently. Each argument is renamed through the
//     shader's own constant table (CTAB: the HLSL name of the register it feeds, e.g. "worldMatrix",
//     "lightmapSamplerPrimary") and numbered as the engine numbers that name (s_defaultCodeConsts, s_codeConsts,
//     s_defaultCodeSamplers: the tables its material compiler uses).
//   - vertex stream destinations: WaW's blend weight is destination 13, the engine's 19.

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

#include "t4_convert_internal.h"

#include <database/db_registry.h>
#include <gfx_d3d/r_material.h>
#include <gfx_d3d/r_state.h>
#include <gfx_rhi/shader/dxso.h>
#include <gfx_d3d/r_material_load_obj.h>
#include <qcommon/common.h>
#include <win32/win_shared.h>

namespace t4conv
{
namespace
{
// engine MaterialTechniqueType names (rb_logfile.cpp order)
const char *const kBo1Techs[kBo1TechCount] = {
    "DEPTH_PREPASS", "BUILD_FLOAT_Z", "BUILD_SHADOWMAP_DEPTH", "BUILD_SHADOWMAP_COLOR", "UNLIT", "EMISSIVE",
    "EMISSIVE_SHADOW", "EMISSIVE_NV_INTZ", "EMISSIVE_SHADOW_NV_INTZ", "EMISSIVE_REFLECTED", "LIT", "LIT_SUN",
    "LIT_SUN_SHADOW", "LIT_SPOT", "LIT_SPOT_SHADOW", "LIT_OMNI", "LIT_OMNI_SHADOW", "LIT_DLIGHT", "LIT_SUN_DLIGHT",
    "LIT_SUN_SHADOW_DLIGHT", "LIT_SPOT_DLIGHT", "LIT_SPOT_SHADOW_DLIGHT", "LIT_OMNI_DLIGHT", "LIT_OMNI_SHADOW_DLIGHT",
    "LIT_GLIGHT", "LIT_SUN_GLIGHT", "LIT_SUN_SHADOW_GLIGHT", "LIT_SPOT_GLIGHT", "LIT_SPOT_SHADOW_GLIGHT",
    "LIT_OMNI_GLIGHT", "LIT_OMNI_SHADOW_GLIGHT", "LIT_DLIGHT_GLIGHT", "LIT_SUN_DLIGHT_GLIGHT",
    "LIT_SUN_SHADOW_DLIGHT_GLIGHT", "LIT_SPOT_DLIGHT_GLIGHT", "LIT_SPOT_SHADOW_DLIGHT_GLIGHT", "LIT_OMNI_DLIGHT_GLIGHT",
    "LIT_OMNI_SHADOW_DLIGHT_GLIGHT", "LIT_ALPHA", "LIT_SUN_ALPHA", "LIT_SUN_SHADOW_ALPHA", "LIT_SPOT_ALPHA",
    "LIT_SPOT_SHADOW_ALPHA", "LIT_OMNI_ALPHA", "LIT_OMNI_SHADOW_ALPHA", "LIT_REMAP", "LIT_SUN_REMAP",
    "LIT_SUN_SHADOW_REMAP", "LIT_SPOT_REMAP", "LIT_SPOT_SHADOW_REMAP", "LIT_OMNI_REMAP", "LIT_OMNI_SHADOW_REMAP",
    "LIT_FADE", "LIT_SUN_FADE", "LIT_SUN_SHADOW_FADE", "LIT_SPOT_FADE", "LIT_SPOT_SHADOW_FADE", "LIT_OMNI_FADE",
    "LIT_OMNI_SHADOW_FADE", "LIT_CHARRED", "LIT_FADE_CHARRED", "LIT_SUN_CHARRED", "LIT_SUN_FADE_CHARRED",
    "LIT_SUN_SHADOW_CHARRED", "LIT_SUN_SHADOW_FADE_CHARRED", "LIT_SPOT_CHARRED", "LIT_SPOT_FADE_CHARRED",
    "LIT_SPOT_SHADOW_CHARRED", "LIT_SPOT_SHADOW_FADE_CHARRED", "LIT_OMNI_CHARRED", "LIT_OMNI_FADE_CHARRED",
    "LIT_OMNI_SHADOW_CHARRED", "LIT_OMNI_SHADOW_FADE_CHARRED", "LIT_INSTANCED", "LIT_INSTANCED_SUN",
    "LIT_INSTANCED_SUN_SHADOW", "LIT_INSTANCED_SPOT", "LIT_INSTANCED_SPOT_SHADOW", "LIT_INSTANCED_OMNI",
    "LIT_INSTANCED_OMNI_SHADOW", "LIT_NV_INTZ", "LIT_SUN_NV_INTZ", "LIT_SUN_SHADOW_NV_INTZ", "LIT_SPOT_NV_INTZ",
    "LIT_SPOT_SHADOW_NV_INTZ", "LIT_OMNI_NV_INTZ", "LIT_OMNI_SHADOW_NV_INTZ", "LIT_DLIGHT_NV_INTZ",
    "LIT_SUN_DLIGHT_NV_INTZ", "LIT_SUN_SHADOW_DLIGHT_NV_INTZ", "LIT_SPOT_DLIGHT_NV_INTZ",
    "LIT_SPOT_SHADOW_DLIGHT_NV_INTZ", "LIT_OMNI_DLIGHT_NV_INTZ", "LIT_OMNI_SHADOW_DLIGHT_NV_INTZ",
    "LIT_GLIGHT_NV_INTZ", "LIT_SUN_GLIGHT_NV_INTZ", "LIT_SUN_SHADOW_GLIGHT_NV_INTZ", "LIT_SPOT_GLIGHT_NV_INTZ",
    "LIT_SPOT_SHADOW_GLIGHT_NV_INTZ", "LIT_OMNI_GLIGHT_NV_INTZ", "LIT_OMNI_SHADOW_GLIGHT_NV_INTZ",
    "LIT_DLIGHT_GLIGHT_NV_INTZ", "LIT_SUN_DLIGHT_GLIGHT_NV_INTZ", "LIT_SUN_SHADOW_DLIGHT_GLIGHT_NV_INTZ",
    "LIT_SPOT_DLIGHT_GLIGHT_NV_INTZ", "LIT_SPOT_SHADOW_DLIGHT_GLIGHT_NV_INTZ", "LIT_OMNI_DLIGHT_GLIGHT_NV_INTZ",
    "LIT_OMNI_SHADOW_DLIGHT_GLIGHT_NV_INTZ", "LIT_INSTANCED_NV_INTZ", "LIT_INSTANCED_SUN_NV_INTZ",
    "LIT_INSTANCED_SUN_SHADOW_NV_INTZ", "LIT_INSTANCED_SPOT_NV_INTZ", "LIT_INSTANCED_SPOT_SHADOW_NV_INTZ",
    "LIT_INSTANCED_OMNI_NV_INTZ", "LIT_INSTANCED_OMNI_SHADOW_NV_INTZ", "LIGHT_SPOT", "LIGHT_OMNI",
    "LIGHT_SPOT_SHADOW", "LIGHT_SPOT_CHARRED", "LIGHT_OMNI_CHARRED", "LIGHT_SPOT_SHADOW_CHARRED", "FAKELIGHT_NORMAL",
    "FAKELIGHT_VIEW", "SUNLIGHT_PREVIEW", "CASE_TEXTURE", "WIREFRAME_SOLID", "WIREFRAME_SHADED", "DEBUG_BUMPMAP",
    "DEBUG_BUMPMAP_INSTANCED", "IMPACT_MASK",
};

// World at War PC MaterialTechniqueType, read off its technique sets' technique names per slot
constexpr int kT4TechCount = 59;
const char *const kT4Techs[kT4TechCount] = {
    "DEPTH_PREPASS", "BUILD_FLOAT_Z", "BUILD_SHADOWMAP_DEPTH", "BUILD_SHADOWMAP_COLOR", "UNLIT", "EMISSIVE",
    "EMISSIVE_SHADOW", "EMISSIVE_REFLECTED", "LIT", "LIT_FADE", "LIT_SUN", "LIT_SUN_FADE", "LIT_SUN_SHADOW",
    "LIT_SUN_SHADOW_FADE", "LIT_SPOT", "LIT_SPOT_FADE", "LIT_SPOT_SHADOW", "LIT_SPOT_SHADOW_FADE", "LIT_OMNI",
    "LIT_OMNI_FADE", "LIT_OMNI_SHADOW", "LIT_OMNI_SHADOW_FADE", "LIT_CHARRED", "LIT_FADE_CHARRED", "LIT_SUN_CHARRED",
    "LIT_SUN_FADE_CHARRED", "LIT_SUN_SHADOW_CHARRED", "LIT_SUN_SHADOW_FADE_CHARRED", "LIT_SPOT_CHARRED",
    "LIT_SPOT_FADE_CHARRED", "LIT_SPOT_SHADOW_CHARRED", "LIT_SPOT_SHADOW_FADE_CHARRED", "LIT_OMNI_CHARRED",
    "LIT_OMNI_FADE_CHARRED", "LIT_OMNI_SHADOW_CHARRED", "LIT_OMNI_SHADOW_FADE_CHARRED", "LIT_INSTANCED",
    "LIT_INSTANCED_SUN", "LIT_INSTANCED_SUN_SHADOW", "LIT_INSTANCED_SPOT", "LIT_INSTANCED_SPOT_SHADOW",
    "LIT_INSTANCED_OMNI", "LIT_INSTANCED_OMNI_SHADOW", "LIGHT_SPOT", "LIGHT_OMNI", "LIGHT_SPOT_SHADOW",
    "LIGHT_SPOT_CHARRED", "LIGHT_OMNI_CHARRED", "LIGHT_SPOT_SHADOW_CHARRED", "FAKELIGHT_NORMAL", "FAKELIGHT_VIEW",
    "SUNLIGHT_PREVIEW", "CASE_TEXTURE", "WIREFRAME_SOLID", "WIREFRAME_SHADED", "SHADOWCOOKIE_CASTER",
    "SHADOWCOOKIE_RECEIVER", "DEBUG_BUMPMAP", "DEBUG_BUMPMAP_INSTANCED",
};

int T4TechByName(const std::string &name)
{
    for (int i = 0; i < kT4TechCount; ++i)
        if (name == kT4Techs[i])
            return i;
    return -1;
}

void RemoveToken(std::string &name, const char *token)
{
    const size_t at = name.find(token);
    if (at != std::string::npos)
        name.erase(at, strlen(token));
}

const TechsetMap &SlotMap()
{
    static TechsetMap map;
    static bool built;
    if (built)
        return map;
    built = true;
    for (int b = 0; b < kBo1TechCount; ++b)
    {
        std::string name = kBo1Techs[b];
        int w = T4TechByName(name);
        // variants WaW has no shader for take the base technique: dynamic/grid lights, alpha, remap, NV INTZ
        for (const char *token : {"_NV_INTZ", "_DLIGHT", "_GLIGHT", "_ALPHA", "_REMAP"})
        {
            if (w >= 0)
                break;
            RemoveToken(name, token);
            w = T4TechByName(name);
        }
        map.from[b] = w;
    }
    return map;
}

// The HLSL name of the constant (regset 2) or sampler (regset 3) that register `reg` of a shader belongs to;
// `typeClass` gets its D3DXPARAMETER_CLASS (2: a row-major matrix, 3: a column-major one).
const char *CtabName(const uint32_t *program, unsigned int words, int regset, int reg, int *firstReg, int *typeClass = nullptr)
{
    if (!program)
        return nullptr;
    for (unsigned int i = 1; i < words;)
    {
        const uint32_t token = program[i];
        if ((token & 0xFFFF) != 0xFFFE)
            break;
        const unsigned int len = (token >> 16) & 0x7FFF;
        if (i + 1 + len > words)
            break;
        if (len >= 8 && program[i + 1] == 0x42415443) // 'CTAB'
        {
            const uint8_t *base = (const uint8_t *)&program[i + 2];
            const size_t bytes = (len - 1) * 4;
            uint32_t count, info;
            memcpy(&count, base + 12, 4);
            memcpy(&info, base + 16, 4);
            for (uint32_t c = 0; c < count && info + 20 * (c + 1) <= bytes; ++c)
            {
                const uint8_t *ci = base + info + 20 * c;
                uint32_t nameOfs;
                uint16_t set, index, regs;
                memcpy(&nameOfs, ci, 4);
                memcpy(&set, ci + 4, 2);
                memcpy(&index, ci + 6, 2);
                memcpy(&regs, ci + 8, 2);
                if (set == regset && reg >= index && reg < index + regs && nameOfs < bytes)
                {
                    if (firstReg)
                        *firstReg = index;
                    if (typeClass)
                    {
                        uint32_t typeOfs;
                        memcpy(&typeOfs, ci + 12, 4);
                        uint16_t cls = 0;
                        if (typeOfs + 2 <= bytes)
                            memcpy(&cls, base + typeOfs, 2);
                        *typeClass = cls;
                    }
                    return (const char *)(base + nameOfs);
                }
            }
        }
        i += 1 + len;
    }
    return nullptr;
}

// An engine table name: a plain entry, or a subtable's entry under the parent's prefix ("sun" + "position" ->
// "sunPosition"), as the material compiler names them.
template <typename Source>
int FindInTable(const Source *table, const char *name, const char *prefix = "")
{
    for (const Source *s = table; s->name; ++s)
    {
        std::string full = prefix;
        full += s->name;
        if (*prefix && full.size() > strlen(prefix))
            full[strlen(prefix)] = (char)toupper((unsigned char)full[strlen(prefix)]);
        if (s->subtable)
        {
            const int sub = FindInTable(s->subtable, name, full.c_str());
            if (sub >= 0)
                return sub;
        }
        if (full == name)
            return (int)s->source;
    }
    return -1;
}

int CodeConstByName(const char *name)
{
    if (!strcmp(name, "fogConsts"))
        return CONST_SRC_CODE_T4_FOG;
    if (!strcmp(name, "fogColor"))
        return CONST_SRC_CODE_T4_FOG_COLOR;
    if (!strcmp(name, "lightSpotFactors"))
        return CONST_SRC_CODE_T4_LIGHT_SPOTFACTORS;
    int found = FindInTable(s_defaultCodeConsts, name);
    if (found < 0)
        found = FindInTable(s_codeConsts, name);
    if (found >= 0)
        return found;
    // WaW names the engine spells differently or lacks
    static const struct
    {
        const char *t4;
        const char *bo1;
    } kAliases[] = {
        {"grassForce0Ex", "grassForce0"},
        {"grassForce1Ex", "grassForce1"},
        {"modelWorldToObjectMatrix", "inverseWorldMatrix"},
    };
    for (const auto &a : kAliases)
        if (!strcmp(a.t4, name))
            return CodeConstByName(a.bo1);
    return -1;
}

int CodeSamplerByName(const char *name, unsigned int t4Index)
{
    // WaW's water adds the light accumulation texture to the sun contribution.
    // The native renderer blends lights directly into the scene.
    if (t4Index == 12 && !strcmp(name, "lightsSampler"))
        return TEXTURE_SRC_CODE_BLACK;
    int found = FindInTable(s_defaultCodeSamplers, name);
    if (found < 0)
    {
        // "<code texture>Sampler" (e.g. "skySampler", "outdoorMapSampler" is not one)
        std::string base = name;
        const size_t at = base.rfind("Sampler");
        if (at != std::string::npos && at + 7 == base.size())
        {
            base.erase(at);
            found = FindInTable(s_codeSamplers, base.c_str());
        }
    }
    if (found >= 0)
        return found;
    // WaW samplers the engine's compiler has no default name for, by WaW's code texture number
    switch (t4Index)
    {
    case 10: return TEXTURE_SRC_CODE_RESOLVED_POST_SUN; // colorMapSampler / refractSampler of distortion shaders
    case 19: return TEXTURE_SRC_CODE_OUTDOOR;           // outdoorMapSampler
    case 6: return TEXTURE_SRC_CODE_WHITE;              // shadowCookieSampler: no shadow cookies here
    default: return TEXTURE_SRC_CODE_WHITE;
    }
}
} // namespace

namespace
{
MaterialVertexDeclaration *ConvertDecl(Conv &c, t4::T4Ptr<t4::MaterialVertexDeclaration> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = c.Memo<MaterialVertexDeclaration>(ptr.v))
        return (MaterialVertexDeclaration *)done;
    t4::MaterialVertexDeclaration *src = c.Resolve(ptr);
    if (!src)
        return nullptr;
    auto *dst = c.Alloc<MaterialVertexDeclaration>();
    dst->streamCount = (unsigned char)src->streamCount;
    dst->hasOptionalSource = src->hasOptionalSource;
    for (int i = 0; i < 16; ++i)
    {
        dst->routing.data[i].source = (unsigned char)src->routing.data[i].source;
        unsigned char dest = (unsigned char)src->routing.data[i].dest;
        if (dest == 13) // WaW STREAM_DST_BLENDWEIGHT
            dest = 19;
        dst->routing.data[i].dest = dest;
    }
    Load_BuildVertexDecl(&dst);
    dst->isLoaded = true;
    return c.Remember<MaterialVertexDeclaration>(ptr.v, dst);
}

// test evidence: T4_DUMP_SHADER=<name> prints the translated GLSL of that WaW shader
void DumpShader(const char *name, const DWORD *program, unsigned int words)
{
    const char *want = getenv("T4_DUMP_SHADER");
    if (!want || !name || strcmp(want, name) || !program)
        return;
    std::string src, err;
    rhi::DxsoShaderInfo info;
    rhi::DxsoTranslate((const uint32_t *)program, words, rhi::ShaderLanguage::GLSL_Vulkan, &src, &info, &err, 0);
    Com_Printf(16, "T4SHADER %s (%s)\n%s\nT4SHADER_END\n", name, err.c_str(), src.c_str());
}

MaterialVertexShader *ConvertVS(Conv &c, t4::T4Ptr<t4::MaterialVertexShader> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = c.Memo<MaterialVertexShader>(ptr.v))
        return (MaterialVertexShader *)done;
    t4::MaterialVertexShader *src = c.Resolve(ptr);
    if (!src)
        return nullptr;
    auto *dst = c.Alloc<MaterialVertexShader>();
    dst->name = c.Str(src->name);
    dst->prog.loadDef.program = (DWORD *)c.ResolveRaw(src->prog.loadDef.program.v);
    dst->prog.loadDef.programSize = src->prog.loadDef.programSize;
    DumpShader(dst->name, dst->prog.loadDef.program, dst->prog.loadDef.programSize);
    Load_CreateMaterialVertexShader(&dst->prog.loadDef, dst);
    return c.Remember<MaterialVertexShader>(ptr.v, dst);
}

// WaW binds its custom samplers (MaterialPass::customSamplerFlags: reflection probe, primary and secondary lightmap)
// to fixed pixel shader registers s1, s2, s3; the engine to s15, s12, s13 (R_DrawTrianglesLit, R_SetReflectionProbe).
// A converted pixel shader's sampler registers are renumbered: the custom ones to the engine's slots, a material or
// code sampler that held one of those slots to a free register (its argument's dest follows, SamplerRemap).
struct SamplerRemap
{
    uint8_t to[16];
};
std::unordered_map<const uint32_t *, SamplerRemap> s_samplerRemaps; // by the WaW program (zone memory)

SamplerRemap BuildSamplerRemap(const uint32_t *program, unsigned int words)
{
    SamplerRemap m;
    for (int r = 0; r < 16; ++r)
        m.to[r] = (uint8_t)r;
    static const struct
    {
        const char *name;
        int engineSlot;
    } kCustom[] = {{"reflectionProbeSampler", 15}, {"lightmapSamplerPrimary", 12}, {"lightmapSamplerSecondary", 13}};
    bool used[16] = {};
    bool custom[16] = {};
    for (int r = 0; r < 16; ++r)
        used[r] = CtabName(program, words, 3, r, nullptr) != nullptr;
    for (int r = 0; r < 16; ++r)
    {
        const char *name = CtabName(program, words, 3, r, nullptr);
        for (const auto &k : kCustom)
            if (name && !strcmp(name, k.name))
            {
                m.to[r] = (uint8_t)k.engineSlot;
                custom[r] = true;
            }
    }
    // the slots the custom samplers now take
    bool taken[16] = {};
    for (int r = 0; r < 16; ++r)
        if (custom[r])
            taken[m.to[r]] = true;
    // other samplers in those slots move to a register nothing uses
    for (int r = 0; r < 16; ++r)
    {
        if (custom[r] || !used[r] || !taken[r])
            continue;
        for (int f = 0; f < 16; ++f)
        {
            bool busy = taken[f];
            for (int q = 0; q < 16 && !busy; ++q)
                busy = used[q] && !custom[q] && m.to[q] == f;
            if (!busy)
            {
                m.to[r] = (uint8_t)f;
                taken[f] = true;
                break;
            }
        }
    }
    return m;
}

// renumber the sampler registers (D3DSPR_SAMPLER, 10) of a shader model 2/3 program in place
void RemapSamplerRegisters(uint32_t *program, unsigned int words, const SamplerRemap &m)
{
    for (unsigned int i = 1; i < words;)
    {
        const uint32_t token = program[i];
        if (token == 0x0000FFFF) // end
            break;
        const uint32_t opcode = token & 0xFFFF;
        if (opcode == 0xFFFE) // comment
        {
            i += 1 + ((token >> 16) & 0x7FFF);
            continue;
        }
        const unsigned int length = (token >> 24) & 0xF;
        const bool literal = opcode == 0x51 || opcode == 0x30 || opcode == 0x2F; // def, defi, defb
        for (unsigned int k = 1; k <= length && i + k < words && !literal; ++k)
        {
            if (opcode == 0x1F && k == 1) // dcl: the usage token
                continue;
            uint32_t &param = program[i + k];
            const uint32_t type = ((param >> 28) & 7) | ((param >> 8) & 0x18);
            if (type == 10)
            {
                const uint32_t reg = param & 0x7FF;
                if (reg < 16)
                    param = (param & ~0x7FFu) | m.to[reg];
            }
        }
        i += 1 + length;
    }
}

MaterialPixelShader *ConvertPS(Conv &c, t4::T4Ptr<t4::MaterialPixelShader> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = c.Memo<MaterialPixelShader>(ptr.v))
        return (MaterialPixelShader *)done;
    t4::MaterialPixelShader *src = c.Resolve(ptr);
    if (!src)
        return nullptr;
    auto *dst = c.Alloc<MaterialPixelShader>();
    dst->name = c.Str(src->name);
    const uint32_t *original = (const uint32_t *)c.ResolveRaw(src->prog.loadDef.program.v);
    const unsigned int words = src->prog.loadDef.programSize;
    dst->prog.loadDef.programSize = words;
    if (original)
    {
        const SamplerRemap remap = BuildSamplerRemap(original, words);
        s_samplerRemaps[original] = remap;
        // + a comment after the version token marking it for the translator (DxsoShaderInfo::scaledOutput)
        uint32_t *copy = c.Alloc<uint32_t>(words + 2);
        copy[0] = original[0];
        copy[1] = 0xFFFE | (1u << 16);
        copy[2] = rhi::DXSO_COMMENT_SCALED_OUTPUT;
        memcpy(copy + 3, original + 1, sizeof(uint32_t) * (words - 1));
        RemapSamplerRegisters(copy, words + 2, remap);
        dst->prog.loadDef.program = (DWORD *)copy;
        dst->prog.loadDef.programSize = words + 2;
    }
    DumpShader(dst->name, dst->prog.loadDef.program, dst->prog.loadDef.programSize);
    Load_CreateMaterialPixelShader(&dst->prog.loadDef, dst);
    return c.Remember<MaterialPixelShader>(ptr.v, dst);
}

void ConvertArgs(Conv &c, const t4::MaterialPass &src, MaterialPass &dst, const char *techName)
{
    const int count = src.perPrimArgCount + src.perObjArgCount + src.stableArgCount;
    const t4::MaterialShaderArgument *args = c.Resolve(src.args);
    if (!count || !args)
        return;
    const t4::MaterialVertexShader *vs = c.Resolve(src.vertexShader);
    const t4::MaterialPixelShader *ps = c.Resolve(src.pixelShader);
    const uint32_t *vsProg = vs ? (const uint32_t *)c.ResolveRaw(vs->prog.loadDef.program.v) : nullptr;
    const uint32_t *psProg = ps ? (const uint32_t *)c.ResolveRaw(ps->prog.loadDef.program.v) : nullptr;
    const unsigned int vsWords = vs ? vs->prog.loadDef.programSize : 0;
    const unsigned int psWords = ps ? ps->prog.loadDef.programSize : 0;

    auto *out = c.Alloc<MaterialShaderArgument>(count);
    for (int i = 0; i < count; ++i)
    {
        const t4::MaterialShaderArgument &a = args[i];
        MaterialShaderArgument &o = out[i];
        o.type = a.type;
        o.dest = a.dest;
        if (getenv("T4_DUMP_ARGS") && techName && !strcmp(techName, "lm_r0c0_sm3"))
            Com_Printf(16, "T4RAW %s type %d dest %d u %08x\n", techName, a.type, a.dest, a.u.nameHash);
        switch (a.type)
        {
        case 1: // literal vertex const
        case 7: // literal pixel const
            o.u.literalConst = (const float *)c.ResolveRaw(a.u.literalConst.v);
            break;
        case 3: // code vertex const
        case 5: // code pixel const
        {
            const bool vertex = a.type == 3;
            int first = a.dest;
            int typeClass = 0;
            const char *name = CtabName(vertex ? vsProg : psProg, vertex ? vsWords : psWords, 2, a.dest, &first, &typeClass);
            int index = name ? CodeConstByName(name) : -1;
            if (index == CONST_SRC_CODE_T4_FOG && vertex && !strncmp(techName, "sky_", 4))
                index = CONST_SRC_CODE_T4_SKY_FOG;
            // The engine's shaders keep matrices row-major and it uploads each code matrix in that form; WaW's were
            // compiled column-major (the HLSL default: one dp4 per column register). Such a matrix takes the
            // engine's transposed variant (worldMatrix -> transposeWorldMatrix, inverseX -> inverseTransposeX).
            if (typeClass == 3 && index >= CONST_SRC_FIRST_CODE_MATRIX && index < CONST_SRC_TOTAL_COUNT)
            {
                // The transpose bit is relative to the matrix range. Use the
                // resolved index so aliased names get the same transformation.
                index = CONST_SRC_FIRST_CODE_MATRIX + (MATRIX_INDEX(index) ^ CONST_SRC_MATRIX_TRANSPOSE_BIT);
            }
            o.u.codeConst.firstRow = (unsigned char)a.u.codeConst.firstRow;
            o.u.codeConst.rowCount = (unsigned char)a.u.codeConst.rowCount;
            {
                static int dumped;
                if (getenv("T4_DUMP_ARGS") && dumped < 4000)
                {
                    ++dumped;
                    Com_Printf(16, "T4ARG %s %s c%d '%s' t4idx %d -> %d rows %d+%d (first %d)\n", techName, vertex ? "vs" : "ps", a.dest,
                               name ? name : "?", a.u.codeConst.index, index, a.u.codeConst.firstRow, a.u.codeConst.rowCount, first);
                }
            }
            if (index >= 0)
                o.u.codeConst.index = (unsigned short)index;
            else
            {
                c.Warn("technique '%s': %s code constant %d ('%s') has no engine equivalent", techName,
                    vertex ? "vertex" : "pixel", a.u.codeConst.index, name ? name : "?");
                o.u.codeConst.index = (unsigned short)CodeConstByName("materialColor");
            }
            break;
        }
        case 4: // code pixel sampler
        {
            const char *name = CtabName(psProg, psWords, 3, a.dest, nullptr);
            o.u.codeSampler = (unsigned int)CodeSamplerByName(name ? name : "", a.u.codeSampler);
            if (getenv("T4_DUMP_ARGS"))
                Com_Printf(16, "T4SAMP %s s%d '%s' t4 %u -> %u ps %s vs %s\n", techName, a.dest, name ? name : "?", a.u.codeSampler, o.u.codeSampler, ps ? c.Str(ps->name) : "?", vs ? c.Str(vs->name) : "?");
            break;
        }
        default: // material constants and samplers: by name hash, as in the engine
            o.u.nameHash = a.u.nameHash;
            break;
        }
        if ((a.type == 2 || a.type == 4) && psProg && a.dest < 16) // a pixel sampler: the renumbered register
        {
            auto it = s_samplerRemaps.find(psProg);
            if (it != s_samplerRemaps.end())
                o.dest = it->second.to[a.dest];
        }
    }
    dst.args = out;
}

MaterialTechnique *ConvertTechnique(Conv &c, t4::T4Ptr<t4::MaterialTechnique> ptr)
{
    if (!ptr.v)
        return nullptr;
    if (void *done = c.Memo<MaterialTechnique>(ptr.v))
        return (MaterialTechnique *)done;
    t4::MaterialTechnique *src = c.Resolve(ptr);
    if (!src)
        return nullptr;
    const int passes = src->passCount ? src->passCount : 1;
    auto *dst = (MaterialTechnique *)c.AllocRaw(sizeof(MaterialTechnique) + sizeof(MaterialPass) * (passes - 1));
    dst->name = c.Str(src->name);
    // keep WaW's resolve / z-prepass / optional-source bits; its others mean something else here
    dst->flags = (unsigned short)(src->flags & 0xF);
    dst->passCount = src->passCount;
    for (int p = 0; p < src->passCount; ++p)
    {
        const t4::MaterialPass &s = src->passArray[p];
        MaterialPass &d = dst->passArray[p];
        d.vertexDecl = ConvertDecl(c, s.vertexDecl);
        d.vertexShader = ConvertVS(c, s.vertexShader);
        d.pixelShader = ConvertPS(c, s.pixelShader);
        d.perPrimArgCount = (unsigned char)s.perPrimArgCount;
        d.perObjArgCount = (unsigned char)s.perObjArgCount;
        d.stableArgCount = (unsigned char)s.stableArgCount;
        d.customSamplerFlags = (unsigned char)s.customSamplerFlags;
        ConvertArgs(c, s, d, dst->name ? dst->name : "?");
        if (getenv("T4_DUMP_ARGS"))
        {
            // samplers the pixel shader declares that no argument feeds: the engine's fixed (custom) samplers
            const t4::MaterialPixelShader *ps = c.Resolve(s.pixelShader);
            const uint32_t *prog = ps ? (const uint32_t *)c.ResolveRaw(ps->prog.loadDef.program.v) : nullptr;
            unsigned int fed = 0;
            const int argCount = s.perPrimArgCount + s.perObjArgCount + s.stableArgCount;
            if (const t4::MaterialShaderArgument *args = c.Resolve(s.args))
                for (int k = 0; k < argCount; ++k)
                    if (args[k].type == 2 || args[k].type == 4)
                        fed |= 1u << args[k].dest;
            std::string unfed;
            for (int r = 0; r < 16 && prog; ++r)
                if (!(fed & (1u << r)) && CtabName(prog, ps->prog.loadDef.programSize, 3, r, nullptr))
                    unfed += std::string(" s") + std::to_string(r) + "=" + CtabName(prog, ps->prog.loadDef.programSize, 3, r, nullptr);
            Com_Printf(16, "T4CUST %s custom %x:%s\n", dst->name ? dst->name : "?", s.customSamplerFlags, unfed.c_str());
        }
        if (getenv("T4_DUMP_ARGS") && d.vertexDecl)
        {
            std::string r;
            for (int k = 0; k < d.vertexDecl->streamCount; ++k)
                r += " " + std::to_string(d.vertexDecl->routing.data[k].source) + ">" + std::to_string(d.vertexDecl->routing.data[k].dest);
            Com_Printf(16, "T4DECL %s vs %s ps %s flags %x(t4 %x) streams %d:%s\n", dst->name ? dst->name : "?", d.vertexShader && d.vertexShader->name ? d.vertexShader->name : "-", d.pixelShader && d.pixelShader->name ? d.pixelShader->name : "-", dst->flags, src->flags,
                       d.vertexDecl->streamCount, r.c_str());
        }
    }
    return c.Remember<MaterialTechnique>(ptr.v, dst);
}

// a placeholder technique set ("mc_l_sm_r0c0n0s0" from WaW's common zone): the WaW one an earlier zone loaded
// (registered as t4/<name>), else the engine's of that name, else a near name, else the default
MaterialTechniqueSet *FindTechniqueSet(Conv &c, const char *name)
{
    std::string wanted = std::string("t4/") + name;
    if (auto *ts = Conv::FindExisting(ASSET_TYPE_TECHNIQUE_SET, wanted.c_str()).techniqueSet)
        return ts;
    std::string n = name;
    // high-quality sun shadow variants are the plain shadow map ones in the engine
    for (int attempt = 0; attempt < 3; ++attempt)
    {
        if (auto *ts = Conv::FindExisting(ASSET_TYPE_TECHNIQUE_SET, ("t4/" + n).c_str()).techniqueSet)
            return ts;
        if (auto *ts = Conv::FindExisting(ASSET_TYPE_TECHNIQUE_SET, n.c_str()).techniqueSet)
            return ts;
        if (attempt == 0)
        {
            const size_t at = n.find("_hsm_");
            if (at == std::string::npos)
                continue;
            n.replace(at, 5, "_sm_");
        }
        else if (attempt == 1)
        {
            const size_t at = n.rfind('_');
            if (at == std::string::npos || at < 6)
                break;
            n.erase(at);
        }
    }
    c.Warn("technique set '%s' is not loaded (a World at War base asset): using the default", name);
    return Conv::FindOrDefault(ASSET_TYPE_TECHNIQUE_SET, name).techniqueSet;
}
} // namespace

MaterialTechniqueSet *Conv::TechniqueSet(t4::T4Ptr<t4::MaterialTechniqueSet> ptr, const TechsetMap **map)
{
    if (map)
        *map = &SlotMap();
    if (!ptr.v)
        return nullptr;
    if (void *done = Memo<MaterialTechniqueSet>(ptr.v))
        return (MaterialTechniqueSet *)done;
    t4::MaterialTechniqueSet *src = Resolve(ptr);
    if (!src)
        return nullptr;
    const char *name = Str(src->name);
    if (const char *real = Placeholder(name))
        return Remember<MaterialTechniqueSet>(ptr.v, FindTechniqueSet(*this, real));

    auto *dst = Alloc<MaterialTechniqueSet>();
    // linked as t4/<name>: never in place of an engine technique set of the same name (other zones' materials)
    std::string linkName = std::string("t4/") + (name ? name : "");
    dst->name = CopyString(linkName.c_str());
    dst->worldVertFormat = (unsigned char)src->worldVertFormat;
    const TechsetMap &slots = SlotMap();
    for (int b = 0; b < kBo1TechCount; ++b)
    {
        const int w = slots.from[b];
        if (w >= 0)
            dst->techniques[b] = ConvertTechnique(*this, src->techniques[w]);
    }
    ++techsets;
    return Remember<MaterialTechniqueSet>(ptr.v, Link(ASSET_TYPE_TECHNIQUE_SET, dst, dst->name).techniqueSet);
}
} // namespace t4conv
