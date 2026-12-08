// dxso.cpp - Direct3D 9 shader bytecode to GLSL (Vulkan / GL 3.3) and MSL. See dxso.h.
//
// The bytecode is decoded into instructions with fully decoded operands, then printed once per language. Registers
// are vec4 variables (globals in GLSL so subroutines can share them, locals in MSL, which has no mutable
// globals and therefore no subroutines here). Every source operand becomes a 4-component expression after its
// swizzle and modifier; the destination write mask selects what is stored.
#include "dxso.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <map>
#include <set>

namespace rhi
{

// ---- bytecode constants (d3d9types.h) -----------------------------------------------------------------------------
enum DxsoOp : uint16_t
{
    OP_NOP = 0, OP_MOV, OP_ADD, OP_SUB, OP_MAD, OP_MUL, OP_RCP, OP_RSQ, OP_DP3, OP_DP4, OP_MIN, OP_MAX, OP_SLT, OP_SGE,
    OP_EXP, OP_LOG, OP_LIT, OP_DST, OP_LRP, OP_FRC, OP_M4x4, OP_M4x3, OP_M3x4, OP_M3x3, OP_M3x2, OP_CALL, OP_CALLNZ,
    OP_LOOP, OP_RET, OP_ENDLOOP, OP_LABEL, OP_DCL, OP_POW, OP_CRS, OP_SGN, OP_ABS, OP_NRM, OP_SINCOS, OP_REP, OP_ENDREP,
    OP_IF, OP_IFC, OP_ELSE, OP_ENDIF, OP_BREAK, OP_BREAKC, OP_MOVA, OP_DEFB, OP_DEFI,
    OP_TEXCOORD = 64, OP_TEXKILL, OP_TEX, OP_TEXBEM, OP_TEXBEML, OP_TEXREG2AR, OP_TEXREG2GB, OP_TEXM3x2PAD,
    OP_TEXM3x2TEX, OP_TEXM3x3PAD, OP_TEXM3x3TEX, OP_RESERVED0, OP_TEXM3x3SPEC, OP_TEXM3x3VSPEC, OP_EXPP, OP_LOGP, OP_CND,
    OP_DEF, OP_TEXREG2RGB, OP_TEXDP3TEX, OP_TEXM3x2DEPTH, OP_TEXDP3, OP_TEXM3x3, OP_TEXDEPTH, OP_CMP, OP_BEM, OP_DP2ADD,
    OP_DSX, OP_DSY, OP_TEXLDD, OP_SETP, OP_TEXLDL, OP_BREAKP,
    OP_PHASE = 0xFFFD, OP_COMMENT = 0xFFFE, OP_END = 0xFFFF
};

enum DxsoReg : uint8_t
{
    REG_TEMP = 0, REG_INPUT = 1, REG_CONST = 2, REG_ADDR = 3 /* VS a0, PS t# */, REG_RASTOUT = 4, REG_ATTROUT = 5,
    REG_OUTPUT = 6 /* VS3 o#, VS2 oT# */, REG_CONSTINT = 7, REG_COLOROUT = 8, REG_DEPTHOUT = 9, REG_SAMPLER = 10,
    REG_CONST2 = 11, REG_CONST3 = 12, REG_CONST4 = 13, REG_CONSTBOOL = 14, REG_LOOP = 15, REG_TEMPFLOAT16 = 16,
    REG_MISCTYPE = 17, REG_LABEL = 18, REG_PREDICATE = 19
};

enum DxsoSrcMod : uint8_t
{
    MOD_NONE = 0, MOD_NEG, MOD_BIAS, MOD_BIASNEG, MOD_SIGN, MOD_SIGNNEG, MOD_COMP, MOD_X2, MOD_X2NEG, MOD_DZ, MOD_DW,
    MOD_ABS, MOD_ABSNEG, MOD_NOT
};

struct Operand
{
    uint8_t type = 0;
    uint16_t num = 0;
    uint8_t swizzle = 0xE4; // xyzw
    uint8_t mask = 0xF;
    uint8_t mod = 0;        // source modifier / destination result modifier bits
    bool relative = false;
    uint8_t relType = REG_ADDR;
    uint16_t relNum = 0;
    uint8_t relComp = 0;    // component of the address register
};

struct Instr
{
    uint16_t op = 0;
    uint8_t control = 0;    // comparison / texld variant
    bool predicated = false;
    bool hasDst = false;
    Operand dst;
    Operand pred;
    Operand src[4];
    uint8_t srcCount = 0;
    // dcl
    uint8_t usage = 0, usageIndex = 0, samplerType = 0;
    bool centroid = false;
    // def / defi / defb
    uint32_t literal[4] = {};
};

const char *DxsoUsageName(DxsoUsage usage)
{
    static const char *n[] = { "POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD", "TANGENT",
                               "BINORMAL", "TESSFACTOR", "POSITIONT", "COLOR", "FOG", "DEPTH", "SAMPLE" };
    return (int)usage < 14 ? n[(int)usage] : "UNKNOWN";
}

uint32_t DxsoVaryingLocation(DxsoUsage usage, uint32_t index)
{
    switch (usage)
    {
    case DxsoUsage::TexCoord: return index < 10 ? index : 9;
    case DxsoUsage::Color: return 10 + (index & 1);
    case DxsoUsage::Fog: return 12;
    case DxsoUsage::Normal: return 13 + (index & 1);
    case DxsoUsage::Tangent: return 15 + (index & 1);
    case DxsoUsage::Binormal: return 17 + (index & 1);
    case DxsoUsage::Position: return 19 + (index & 1);
    case DxsoUsage::BlendWeight: return 21;
    case DxsoUsage::BlendIndices: return 22;
    case DxsoUsage::PSize: return 23;
    case DxsoUsage::Depth: return 24;
    case DxsoUsage::Sample: return 25;
    case DxsoUsage::TessFactor: return 26;
    case DxsoUsage::PositionT: return 27;
    }
    return 28;
}

// ---- decoding -----------------------------------------------------------------------------------------------------
struct Parser
{
    bool scaledOutput = false;
    const uint32_t *tok;
    size_t count;
    size_t pos = 1;
    ShaderStage stage;
    uint8_t major, minor;
    std::string error;

    bool Fail(const char *fmt, ...)
    {
        char buf[256];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (error.empty())
            error = buf;
        return false;
    }

    static uint8_t RegType(uint32_t t) { return (uint8_t)(((t >> 28) & 7) | ((t >> 8) & 0x18)); }

    bool Next(uint32_t *t)
    {
        if (pos >= count)
            return Fail("truncated bytecode");
        *t = tok[pos++];
        return true;
    }

    bool ReadRelative(Operand &o)
    {
        // SM 2.0+ vertex shaders and SM3: a relative-address token follows
        if (major < 2)
        {
            o.relType = REG_ADDR;
            o.relNum = 0;
            o.relComp = 0;
            return true;
        }
        uint32_t t;
        if (!Next(&t))
            return false;
        o.relType = RegType(t);
        o.relNum = (uint16_t)(t & 0x7FF);
        o.relComp = (uint8_t)((t >> 16) & 3);
        return true;
    }

    bool ReadDst(Operand &o)
    {
        uint32_t t;
        if (!Next(&t))
            return false;
        o.type = RegType(t);
        o.num = (uint16_t)(t & 0x7FF);
        o.mask = (uint8_t)((t >> 16) & 0xF);
        o.mod = (uint8_t)((t >> 20) & 0xF);
        o.relative = (t >> 13) & 1;
        if (o.relative && !ReadRelative(o))
            return false;
        return true;
    }

    bool ReadSrc(Operand &o)
    {
        uint32_t t;
        if (!Next(&t))
            return false;
        o.type = RegType(t);
        o.num = (uint16_t)(t & 0x7FF);
        o.swizzle = (uint8_t)((t >> 16) & 0xFF);
        o.mod = (uint8_t)((t >> 24) & 0xF);
        o.relative = (t >> 13) & 1;
        if (o.relative && !ReadRelative(o))
            return false;
        return true;
    }

    static int SrcCount(uint16_t op)
    {
        switch (op)
        {
        case OP_NOP: case OP_RET: case OP_ENDLOOP: case OP_ENDREP: case OP_ELSE: case OP_ENDIF: case OP_BREAK: case OP_PHASE:
            return 0;
        case OP_MOV: case OP_RCP: case OP_RSQ: case OP_EXP: case OP_LOG: case OP_LIT: case OP_FRC: case OP_ABS: case OP_NRM:
        case OP_MOVA: case OP_EXPP: case OP_LOGP: case OP_DSX: case OP_DSY: case OP_TEXKILL: case OP_CALL: case OP_LABEL:
        case OP_REP: case OP_IF: case OP_BREAKP: case OP_TEXCOORD:
            return 1;
        case OP_ADD: case OP_SUB: case OP_MUL: case OP_DP3: case OP_DP4: case OP_MIN: case OP_MAX: case OP_SLT: case OP_SGE:
        case OP_DST: case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2: case OP_POW: case OP_CRS:
        case OP_CALLNZ: case OP_LOOP: case OP_IFC: case OP_BREAKC: case OP_SETP: case OP_TEXLDL: case OP_TEX:
        case OP_BEM:
            return 2;
        case OP_MAD: case OP_LRP: case OP_CMP: case OP_CND: case OP_DP2ADD:
            return 3;
        case OP_TEXLDD:
            return 4;
        case OP_SGN:
            return 3; // sgn dst, src, tmp1, tmp2 in vs_2_0; SM3 has only one real source
        case OP_SINCOS:
            return -1; // 1 (SM3) or 3 (SM2: two constant helpers)
        }
        return -2;
    }

    static bool HasDst(uint16_t op)
    {
        switch (op)
        {
        case OP_NOP: case OP_RET: case OP_ENDLOOP: case OP_ENDREP: case OP_ELSE: case OP_ENDIF: case OP_BREAK:
        case OP_CALL: case OP_CALLNZ: case OP_LOOP: case OP_REP: case OP_IF: case OP_IFC: case OP_BREAKC: case OP_BREAKP:
        case OP_LABEL: case OP_TEXKILL: case OP_PHASE:
            return false;
        default:
            return true;
        }
    }

    bool Parse(std::vector<Instr> *out)
    {
        while (pos < count)
        {
            const uint32_t t = tok[pos++];
            const uint16_t op = (uint16_t)(t & 0xFFFF);
            if (op == OP_END)
                return true;
            if (op == OP_COMMENT)
            {
                if (((t >> 16) & 0x7FFF) >= 1 && pos < count && tok[pos] == DXSO_COMMENT_SCALED_OUTPUT)
                    scaledOutput = true;
                pos += (t >> 16) & 0x7FFF;
                continue;
            }
            const size_t start = pos;
            const uint32_t length = (t >> 24) & 0xF; // instruction length in tokens after this one (SM2+)
            Instr in;
            in.op = op;
            in.control = (uint8_t)((t >> 16) & 0xFF);
            in.predicated = (t >> 28) & 1;
            if (op == OP_DCL)
            {
                uint32_t u;
                if (!Next(&u))
                    return false;
                in.usage = (uint8_t)(u & 0x1F);
                in.usageIndex = (uint8_t)((u >> 16) & 0xF);
                in.samplerType = (uint8_t)((u >> 27) & 0xF);
                in.hasDst = true;
                if (!ReadDst(in.dst))
                    return false;
                in.centroid = (in.dst.mod & 4) != 0;
            }
            else if (op == OP_DEF || op == OP_DEFI)
            {
                in.hasDst = true;
                if (!ReadDst(in.dst))
                    return false;
                for (int i = 0; i < 4; ++i)
                    if (!Next(&in.literal[i]))
                        return false;
            }
            else if (op == OP_DEFB)
            {
                in.hasDst = true;
                if (!ReadDst(in.dst) || !Next(&in.literal[0]))
                    return false;
            }
            else
            {
                int n = SrcCount(op);
                if (n == -2)
                    return Fail("unsupported opcode %u (shader model %u.%u)", op, major, minor);
                if (op == OP_SINCOS)
                    n = major >= 3 ? 1 : 3;
                if (op == OP_SGN)
                    n = major >= 3 ? 1 : 3;
                if (op == OP_TEX && stage == ShaderStage::Pixel && major < 2)
                    return Fail("ps_1_x is not supported");
                in.hasDst = HasDst(op);
                if (in.hasDst && !ReadDst(in.dst))
                    return false;
                if (in.predicated && !ReadSrc(in.pred))
                    return false;
                for (int i = 0; i < n; ++i)
                    if (!ReadSrc(in.src[i]))
                        return false;
                in.srcCount = (uint8_t)n;
            }
            if (major >= 2 && pos - start != length)
                return Fail("opcode %u: length %u, decoded %u", op, length, (unsigned)(pos - start));
            out->push_back(in);
        }
        return Fail("no end token");
    }
};

// ---- emission -----------------------------------------------------------------------------------------------------
enum class Lang { GLSL_VK, GLSL_GL, MSL };

struct Emitter
{
    Lang lang;
    ShaderStage stage;
    uint8_t major;
    const std::vector<Instr> &code;
    DxsoShaderInfo &info;
    std::string out;
    std::string error;
    int indent = 1;
    std::map<uint32_t, const Instr *> defs;    // local float constants
    std::map<uint32_t, const Instr *> defis;   // local int constants
    std::map<uint32_t, const Instr *> defbs;   // local bool constants
    std::set<uint32_t> temps, addrs, preds, loops, labels;
    uint32_t maxInput = 0, maxOutput = 0, maxTexture = 0;
    bool usesVPos = false, usesVFace = false, usesLoopReg = false;
    bool inSubroutine = false;
    bool sdlGpu = false;
    uint16_t depthCompare = 0; // sampler registers read with a depth comparison (see DxsoTranslate)
    int loopDepth = 0;

    Emitter(Lang l, ShaderStage s, uint8_t maj, const std::vector<Instr> &c, DxsoShaderInfo &i) : lang(l), stage(s), major(maj), code(c), info(i) {}

    bool packedFormats() const { return sdlGpu; }
    bool Compares(int s) const { return s >= 0 && s < 16 && (depthCompare >> s & 1) && info.samplers[s] == DxsoSamplerType::Tex2D; }
    bool glsl() const { return lang == Lang::GLSL_VK || lang == Lang::GLSL_GL; }
    const char *vec4() const { return glsl() ? "vec4" : "float4"; }
    const char *vec3() const { return glsl() ? "vec3" : "float3"; }
    const char *vec2() const { return glsl() ? "vec2" : "float2"; }
    const char *ivec4() const { return glsl() ? "ivec4" : "int4"; }
    const char *bvec4() const { return glsl() ? "bvec4" : "bool4"; }
    const char *consts() const { return stage == ShaderStage::Vertex ? "vsc." : "psc."; }
    // SDL GPU splits the vertex constants at RHI_SDLGPU_UNIFORM_BYTES: the members after c[] get their own block name.
    bool splitConstants() const { return sdlGpu && stage == ShaderStage::Vertex; }
    const char *tail() const { return splitConstants() ? "vsx." : consts(); }

    void Line(const char *fmt, ...)
    {
        char buf[4096];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        for (int i = 0; i < indent; ++i)
            out += "    ";
        out += buf;
        out += "\n";
    }

    bool Fail(const char *fmt, ...)
    {
        char buf[256];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        if (error.empty())
            error = buf;
        return false;
    }

    std::string Float(uint32_t bits) const
    {
        float f;
        memcpy(&f, &bits, 4);
        char buf[64];
        if (!isfinite(f))
        {
            snprintf(buf, sizeof(buf), glsl() ? "uintBitsToFloat(0x%08Xu)" : "as_type<float>(0x%08Xu)", bits);
            return buf;
        }
        snprintf(buf, sizeof(buf), "%.9g", f);
        std::string s = buf;
        if (s.find_first_of(".eE") == std::string::npos)
            s += ".0";
        return s;
    }

    // name of a register as a vec4 lvalue / rvalue (no swizzle)
    std::string Reg(const Operand &o, bool isDst)
    {
        char buf[96];
        switch (o.type)
        {
        case REG_TEMP:
        case REG_TEMPFLOAT16:
            snprintf(buf, sizeof(buf), "r%u", o.num);
            return buf;
        case REG_INPUT:
            snprintf(buf, sizeof(buf), "v%u", o.num);
            return buf;
        case REG_CONST:
        case REG_CONST2:
        case REG_CONST3:
        case REG_CONST4:
        {
            const uint32_t idx = o.num + (o.type == REG_CONST2 ? 2048 : o.type == REG_CONST3 ? 4096 : o.type == REG_CONST4 ? 6144 : 0);
            if (o.relative)
            {
                info.usesRelativeConstants = true;
                snprintf(buf, sizeof(buf), "rhi_crel(%s.%c + %u)", RelName(o).c_str(), "xyzw"[o.relComp], idx);
                return buf;
            }
            if (idx + 1 > info.maxConstant)
                info.maxConstant = idx + 1;
            if (defs.count(idx))
                snprintf(buf, sizeof(buf), "cdef%u", idx);
            else
                snprintf(buf, sizeof(buf), "%sc[%u]", consts(), idx);
            return buf;
        }
        case REG_ADDR:
            if (stage == ShaderStage::Vertex)
            {
                if (isDst)
                    snprintf(buf, sizeof(buf), "a%u", o.num);
                else
                    snprintf(buf, sizeof(buf), "%s(a%u)", vec4(), o.num);
                return buf;
            }
            snprintf(buf, sizeof(buf), "t%u", o.num); // ps_2_0 texture coordinate input
            return buf;
        case REG_RASTOUT:
            static const char *rast[] = { "oPos", "oFog", "oPts" };
            return o.num < 3 ? rast[o.num] : "oPos";
        case REG_ATTROUT:
            snprintf(buf, sizeof(buf), "oD%u", o.num);
            return buf;
        case REG_OUTPUT:
            snprintf(buf, sizeof(buf), major >= 3 ? "o%u" : "oT%u", o.num);
            return buf;
        case REG_CONSTINT:
            if (defis.count(o.num))
                snprintf(buf, sizeof(buf), "%s(idef%u)", vec4(), o.num);
            else
                snprintf(buf, sizeof(buf), "%s(%si[%u])", vec4(), tail(), o.num);
            return buf;
        case REG_COLOROUT:
            snprintf(buf, sizeof(buf), "oC%u", o.num);
            return buf;
        case REG_DEPTHOUT:
            return "oDepth";
        case REG_LOOP:
            usesLoopReg = true;
            return isDst ? "aL" : std::string(vec4()) + "(float(aL))";
        case REG_MISCTYPE:
            if (o.num == 0)
            {
                usesVPos = true;
                return "vPos";
            }
            usesVFace = true;
            return "vFace";
        case REG_PREDICATE:
            return "p0";
        }
        Fail("register type %u not supported", o.type);
        return "r0";
    }

    std::string RelName(const Operand &o)
    {
        if (o.relType == REG_LOOP)
        {
            usesLoopReg = true;
            return glsl() ? "ivec4(aL)" : "int4(aL, aL, aL, aL)";
        }
        char buf[16];
        snprintf(buf, sizeof(buf), "a%u", o.relNum);
        return buf;
    }

    static std::string Swizzle(uint8_t sw)
    {
        std::string s = ".";
        for (int i = 0; i < 4; ++i)
            s += "xyzw"[(sw >> (2 * i)) & 3];
        return s;
    }

    static std::string Mask(uint8_t mask)
    {
        std::string s = ".";
        for (int i = 0; i < 4; ++i)
            if (mask & (1 << i))
                s += "xyzw"[i];
        return s;
    }

    std::string Splat(const std::string &scalar) const
    {
        // GLSL and MSL splat with a one-argument constructor
        return std::string(vec4()) + "(" + scalar + ")";
    }

    // 4-component source expression (swizzled, modified)
    std::string Src(const Operand &o)
    {
        if (o.type == REG_PREDICATE)
            return "";
        std::string r = Reg(o, false);
        std::string e;
        if (o.type == REG_LOOP)
            e = r;
        else
            e = o.swizzle == 0xE4 ? r : r + Swizzle(o.swizzle);
        switch (o.mod)
        {
        case MOD_NONE: return e;
        case MOD_NEG: return "(-" + e + ")";
        case MOD_BIAS: return "(" + e + " - " + Splat("0.5") + ")";
        case MOD_BIASNEG: return "(" + Splat("0.5") + " - " + e + ")";
        case MOD_SIGN: return "(" + e + " * 2.0 - " + Splat("1.0") + ")";
        case MOD_SIGNNEG: return "(" + Splat("1.0") + " - " + e + " * 2.0)";
        case MOD_COMP: return "(" + Splat("1.0") + " - " + e + ")";
        case MOD_X2: return "(" + e + " * 2.0)";
        case MOD_X2NEG: return "(" + e + " * -2.0)";
        case MOD_DZ: return "(" + e + " / " + e + ".z)";
        case MOD_DW: return "(" + e + " / " + e + ".w)";
        case MOD_ABS: return "abs(" + e + ")";
        case MOD_ABSNEG: return "(-abs(" + e + "))";
        }
        Fail("source modifier %u not supported", o.mod);
        return e;
    }

    std::string SrcX(const Operand &o) { return "(" + Src(o) + ").x"; }

    std::string Sat(const std::string &e, const Operand &dst) const
    {
        if (dst.mod & 1)
            return "clamp(" + e + ", 0.0, 1.0)";
        return e;
    }

    // dst = expr (vec4), honouring write mask, saturate and predication
    void Store(const Instr &in, const std::string &expr)
    {
        const Operand &d = in.dst;
        if (d.type == REG_ADDR && stage == ShaderStage::Vertex)
        {
            // mova: round to nearest in SM 2.0+, truncate (floor) in vs_1_1
            std::string v = major >= 2 ? "floor(" + expr + " + " + Splat("0.5") + ")" : "floor(" + expr + ")";
            const std::string iv = std::string(glsl() ? "ivec4(" : "int4(") + v + ")";
            Line("a%u%s = (%s)%s;", d.num, d.mask == 0xF ? "" : Mask(d.mask).c_str(), iv.c_str(), d.mask == 0xF ? "" : Mask(d.mask).c_str());
            return;
        }
        if (d.type == REG_PREDICATE)
            return; // handled by setp
        std::string target = Reg(d, true);
        if (d.relative)
        {
            char buf[64];
            snprintf(buf, sizeof(buf), "%s%u", d.type == REG_OUTPUT ? "o" : "r", d.num);
            return (void)Fail("relative destination addressing (%s) not supported", buf);
        }
        std::string value = Sat(expr, d);
        if (d.type == REG_DEPTHOUT)
        {
            Line("oDepth = (%s).x;", value.c_str());
            return;
        }
        if (d.type == REG_RASTOUT && (d.num == 1 || d.num == 2))
        {
            Line("%s = (%s).x;", target.c_str(), value.c_str()); // oFog / oPts are scalars
            return;
        }
        const std::string m = d.mask == 0xF ? "" : Mask(d.mask);
        if (in.predicated)
        {
            // per component: keep the old value where the predicate is false
            std::string p = "p0" + (in.pred.swizzle == 0xE4 ? std::string() : Swizzle(in.pred.swizzle));
            if (in.pred.mod == MOD_NOT)
                p = std::string(glsl() ? "not(" : "!(") + p + ")";
            if (glsl())
                Line("%s%s = mix(%s, %s, %s)%s;", target.c_str(), m.c_str(), target.c_str(), value.c_str(), p.c_str(), m.c_str());
            else
                Line("%s%s = select(%s, %s, %s)%s;", target.c_str(), m.c_str(), target.c_str(), value.c_str(), p.c_str(), m.c_str());
            return;
        }
        Line("%s%s = (%s)%s;", target.c_str(), m.c_str(), value.c_str(), m.c_str());
    }

    std::string Cmp(uint8_t control, const std::string &a, const std::string &b) const
    {
        static const char *ops[] = { "?", ">", "==", ">=", "<", "!=", "<=" };
        return "(" + a + " " + (control >= 1 && control <= 6 ? ops[control] : "!=") + " " + b + ")";
    }

    std::string CmpVec(uint8_t control, const std::string &a, const std::string &b) const
    {
        if (!glsl())
            return Cmp(control, a, b); // MSL compares componentwise with operators
        static const char *fn[] = { "notEqual", "greaterThan", "equal", "greaterThanEqual", "lessThan", "notEqual", "lessThanEqual" };
        return std::string(fn[control <= 6 ? control : 0]) + "(" + a + ", " + b + ")";
    }

    std::string Select(const std::string &cond, const std::string &a, const std::string &b) const
    {
        // componentwise cond ? a : b
        if (glsl())
            return "mix(" + b + ", " + a + ", " + cond + ")";
        return "select(" + b + ", " + a + ", " + cond + ")";
    }

    std::string Fn(const char *glslName) const
    {
        if (glsl())
            return glslName;
        static const struct { const char *g, *m; } map[] = {
            { "inversesqrt", "rsqrt" }, { "dFdx", "dfdx" }, { "dFdy", "dfdy" },
        };
        for (auto &m : map)
            if (!strcmp(m.g, glslName))
                return m.m;
        return glslName;
    }

    std::string Sample(const Instr &in, const std::string &coord, int sampler, const char *variant, const std::string &extra, const std::string &extra2 = "")
    {
        const DxsoSamplerType t = sampler < 16 ? info.samplers[sampler] : DxsoSamplerType::Tex2D;
        const bool vs = stage == ShaderStage::Vertex;
        const std::string c = t == DxsoSamplerType::Tex2D || t == DxsoSamplerType::Unknown ? "(" + coord + ").xy" : "(" + coord + ").xyz";
        char name[32];
        snprintf(name, sizeof(name), vs ? "vs_s%d" : "s%d", sampler);
        if (Compares(sampler))
            return CompareSample(sampler, coord, variant, extra, extra2);
        std::string s;
        if (glsl())
        {
            if (!strcmp(variant, "bias"))
                s = std::string("texture(") + name + ", " + c + ", " + extra + ")";
            else if (!strcmp(variant, "lod"))
                s = std::string("textureLod(") + name + ", " + c + ", " + extra + ")";
            else if (!strcmp(variant, "grad"))
                s = std::string("textureGrad(") + name + ", " + c + ", " + extra + ", " + extra2 + ")";
            else
                s = std::string(vs ? "textureLod(" : "texture(") + name + ", " + c + (vs ? ", 0.0)" : ")");
        }
        else
        {
            char tn[32];
            snprintf(tn, sizeof(tn), vs ? "vs_t%d" : "t%d", sampler);
            const char *gradType = t == DxsoSamplerType::Cube ? "gradientcube" : t == DxsoSamplerType::Volume ? "gradient3d" : "gradient2d";
            if (!strcmp(variant, "bias"))
                s = std::string(tn) + ".sample(" + name + ", " + c + ", bias(" + extra + "))";
            else if (!strcmp(variant, "lod"))
                s = std::string(tn) + ".sample(" + name + ", " + c + ", level(" + extra + "))";
            else if (!strcmp(variant, "grad"))
                s = std::string(tn) + ".sample(" + name + ", " + c + ", " + gradType + "(" + extra + ", " + extra2 + "))";
            else
                s = std::string(tn) + ".sample(" + name + ", " + c + (vs ? ", level(0.0))" : ")");
        }
        (void)in;
        if (packedFormats())
            s = "rhi_unpack_sample(" + s + ", " + PackedFormat(3, sampler) + ")";
        return s;
    }

    // A hardware shadow lookup: coord.xy addresses the map, coord.z is the reference; the result fills all components.
    std::string CompareSample(int sampler, const std::string &coord, const char *variant, const std::string &extra, const std::string &extra2) const
    {
        const bool vs = stage == ShaderStage::Vertex;
        char name[32], texture[32];
        snprintf(name, sizeof(name), vs ? "vs_s%d" : "s%d", sampler);
        snprintf(texture, sizeof(texture), vs ? "vs_t%d" : "t%d", sampler);
        if (lang == Lang::MSL)
            return std::string("float4(") + texture + ".sample_compare(" + name + ", (" + coord + ").xy, (" + coord + ").z, level(0.0)))";
        const std::string c = "(" + coord + ").xyz";
        if (!strcmp(variant, "bias"))
            return std::string("vec4(texture(") + name + ", " + c + ", " + extra + "))";
        if (!strcmp(variant, "lod"))
            return std::string("vec4(textureLod(") + name + ", " + c + ", " + extra + "))";
        if (!strcmp(variant, "grad"))
            return std::string("vec4(textureGrad(") + name + ", " + c + ", " + extra + ", " + extra2 + "))";
        return std::string("vec4(") + (vs ? "textureLod(" : "texture(") + name + ", " + c + (vs ? ", 0.0))" : "))");
    }

    std::string PackedFormat(unsigned row, unsigned slot) const
    {
        const bool vs = stage == ShaderStage::Vertex;
        const std::string params = std::string(tail()) + (vs ? "rhi_vs" : "rhi_ps");
        return "((uint(" + params + "[" + std::to_string(row) + "][" + std::to_string(slot / 4) +
               "]) >> " + std::to_string((slot % 4) * 4) + "u) & 15u)";
    }

    void FormatHelpers()
    {
        if (!packedFormats())
            return;
        const std::string v = vec4();
        out += v + " rhi_unpack_sample(" + v + " s, uint f) {\n"
               "    if (f == 1u) return " + v + "(s.rrr, 1.0);\n"
               "    if (f == 2u) return " + v + "(0.0, 0.0, 0.0, s.r);\n"
               "    if (f == 3u) return " + v + "(s.rrr, s.g);\n"
               "    if (f == 4u) return " + v + "(s.rgb, 1.0);\n"
               "    return s;\n}\n";
        if (stage != ShaderStage::Vertex)
            return;
        out += "float rhi_signed16(float f) { int x = int(round(f * 65535.0)); return float((x ^ 32768) - 32768); }\n"
               "float rhi_snorm10(uint x) { return max(-1.0, float(int(x ^ 512u) - 512) / 511.0); }\n";
        out += v + " rhi_unpack_vertex(" + v + " a, uint f) {\n"
               "    if (f == 1u) return a.zyxw;\n"
               "    if (f == 2u) return round(a * 255.0);\n"
               "    if (f == 3u) return " + v + "(rhi_signed16(a.x), rhi_signed16(a.y), 0.0, 1.0);\n"
               "    if (f == 4u) return " + v + "(rhi_signed16(a.x), rhi_signed16(a.y), rhi_signed16(a.z), rhi_signed16(a.w));\n"
               "    if (f == 5u || f == 6u) {\n"
               "        uint b = uint(round(a.x * 255.0)) | (uint(round(a.y * 255.0)) << 8u) |\n"
               "                 (uint(round(a.z * 255.0)) << 16u) | (uint(round(a.w * 255.0)) << 24u);\n"
               "        uint x = b & 1023u, y = (b >> 10u) & 1023u, z = (b >> 20u) & 1023u;\n"
               "        if (f == 5u) return " + v + "(float(x), float(y), float(z), 1.0);\n"
               "        return " + v + "(rhi_snorm10(x), rhi_snorm10(y), rhi_snorm10(z), 1.0);\n"
               "    }\n"
               "    return a;\n}\n";
    }

    std::string GradCoord(const Operand &o, int sampler)
    {
        const DxsoSamplerType t = sampler < 16 ? info.samplers[sampler] : DxsoSamplerType::Tex2D;
        return "(" + Src(o) + (t == DxsoSamplerType::Tex2D || t == DxsoSamplerType::Unknown ? ").xy" : ").xyz");
    }

    bool EmitInstr(const Instr &in)
    {
        const std::string v4 = vec4();
        auto S = [&](int i) { return Src(in.src[i]); };
        switch (in.op)
        {
        case OP_NOP: case OP_DCL: case OP_DEF: case OP_DEFI: case OP_DEFB: case OP_PHASE:
            return true;
        case OP_MOV: Store(in, S(0)); return true;
        case OP_MOVA: Store(in, S(0)); return true;
        case OP_ADD: Store(in, S(0) + " + " + S(1)); return true;
        case OP_SUB: Store(in, S(0) + " - " + S(1)); return true;
        case OP_MUL: Store(in, S(0) + " * " + S(1)); return true;
        case OP_MAD: Store(in, S(0) + " * " + S(1) + " + " + S(2)); return true;
        case OP_RCP: Store(in, Splat("1.0 / " + SrcX(in.src[0]))); return true;
        case OP_RSQ: Store(in, Splat(Fn("inversesqrt") + "(abs(" + SrcX(in.src[0]) + "))")); return true;
        case OP_DP3: Store(in, Splat("dot((" + S(0) + ").xyz, (" + S(1) + ").xyz)")); return true;
        case OP_DP4: Store(in, Splat("dot(" + S(0) + ", " + S(1) + ")")); return true;
        case OP_MIN: Store(in, "min(" + S(0) + ", " + S(1) + ")"); return true;
        case OP_MAX: Store(in, "max(" + S(0) + ", " + S(1) + ")"); return true;
        case OP_SLT: Store(in, Select(CmpVec(4, S(0), S(1)), Splat("1.0"), Splat("0.0"))); return true;
        case OP_SGE: Store(in, Select(CmpVec(3, S(0), S(1)), Splat("1.0"), Splat("0.0"))); return true;
        case OP_EXP: case OP_EXPP: Store(in, Splat("exp2(" + SrcX(in.src[0]) + ")")); return true;
        case OP_LOG: case OP_LOGP:
            Store(in, Splat("log2(abs(" + SrcX(in.src[0]) + "))"));
            return true;
        case OP_POW: Store(in, Splat("pow(abs(" + SrcX(in.src[0]) + "), " + SrcX(in.src[1]) + ")")); return true;
        case OP_FRC: Store(in, Fn("fract") + "(" + S(0) + ")"); return true;
        case OP_ABS: Store(in, "abs(" + S(0) + ")"); return true;
        case OP_SGN: Store(in, "sign(" + S(0) + ")"); return true;
        case OP_LRP: Store(in, Fn("mix") + "(" + S(2) + ", " + S(1) + ", " + S(0) + ")"); return true;
        case OP_CRS:
            Store(in, v4 + "(cross((" + S(0) + ").xyz, (" + S(1) + ").xyz), 0.0)");
            return true;
        case OP_NRM:
            Store(in, "rhi_nrm(" + S(0) + ")");
            return true;
        case OP_DP2ADD:
            Store(in, Splat("dot((" + S(0) + ").xy, (" + S(1) + ").xy) + " + SrcX(in.src[2])));
            return true;
        case OP_CMP: Store(in, Select(CmpVec(3, S(0), Splat("0.0")), S(1), S(2))); return true;
        case OP_CND: Store(in, Select(CmpVec(1, S(0), Splat("0.5")), S(1), S(2))); return true;
        case OP_SINCOS:
        {
            const std::string x = SrcX(in.src[0]);
            Store(in, v4 + "(cos(" + x + "), sin(" + x + "), 0.0, 0.0)");
            return true;
        }
        case OP_LIT:
            Store(in, "rhi_lit(" + S(0) + ")");
            return true;
        case OP_DST:
            Store(in, v4 + "(1.0, (" + S(0) + ").y * (" + S(1) + ").y, (" + S(0) + ").z, (" + S(1) + ").w)");
            return true;
        case OP_M4x4: case OP_M4x3: case OP_M3x4: case OP_M3x3: case OP_M3x2:
        {
            const bool three = in.op == OP_M3x4 || in.op == OP_M3x3 || in.op == OP_M3x2;
            const int rows = in.op == OP_M4x4 || in.op == OP_M3x4 ? 4 : in.op == OP_M3x2 ? 2 : 3;
            std::string comps[4];
            for (int r = 0; r < 4; ++r)
            {
                if (r >= rows)
                {
                    comps[r] = "0.0";
                    continue;
                }
                Operand row = in.src[1];
                row.num = (uint16_t)(row.num + r);
                comps[r] = three ? "dot((" + S(0) + ").xyz, (" + Src(row) + ").xyz)" : "dot(" + S(0) + ", " + Src(row) + ")";
            }
            Instr masked = in;
            masked.dst.mask &= (uint8_t)((1 << rows) - 1);
            Store(masked, v4 + "(" + comps[0] + ", " + comps[1] + ", " + comps[2] + ", " + comps[3] + ")");
            return true;
        }
        case OP_DSX: Store(in, Fn("dFdx") + "(" + S(0) + ")"); return true;
        case OP_DSY: Store(in, Fn("dFdy") + "(" + S(0) + ")"); return true;
        case OP_TEX:
        {
            const int s = in.src[1].num;
            if (in.control == 1) // texldp
            {
                const std::string c = S(0);
                Store(in, Sample(in, "(" + c + " / (" + c + ").w)", s, "", ""));
            }
            else if (in.control == 2) // texldb
            {
                Store(in, Sample(in, S(0), s, "bias", "(" + S(0) + ").w"));
            }
            else
            {
                Store(in, Sample(in, S(0), s, "", ""));
            }
            return true;
        }
        case OP_TEXLDL:
            Store(in, Sample(in, S(0), in.src[1].num, "lod", "(" + S(0) + ").w"));
            return true;
        case OP_TEXLDD:
            Store(in, Sample(in, S(0), in.src[1].num, "grad", GradCoord(in.src[2], in.src[1].num), GradCoord(in.src[3], in.src[1].num)));
            return true;
        case OP_TEXKILL:
        {
            // SM2+: any of the four components below zero
            const std::string r = Reg(in.src[0], false);
            const std::string test = glsl() ? "any(lessThan(" + r + ", " + Splat("0.0") + "))" : "any(" + r + " < " + Splat("0.0") + ")";
            Line(lang == Lang::MSL ? "if (%s) discard_fragment();" : "if (%s) discard;", test.c_str());
            return true;
        }
        case OP_SETP:
        {
            const std::string m = in.dst.mask == 0xF ? "" : Mask(in.dst.mask);
            Line("p0%s = (%s)%s;", m.c_str(), CmpVec(in.control, S(0), S(1)).c_str(), m.c_str());
            return true;
        }
        case OP_IF:
            Line("if (%s) {", BoolSrc(in.src[0]).c_str());
            ++indent;
            return true;
        case OP_IFC:
            Line("if %s {", Cmp(in.control, SrcX(in.src[0]), SrcX(in.src[1])).c_str());
            ++indent;
            return true;
        case OP_ELSE:
            --indent;
            Line("} else {");
            ++indent;
            return true;
        case OP_ENDIF:
            --indent;
            Line("}");
            return true;
        case OP_REP:
        {
            const std::string n = IntSrc(in.src[0]) + ".x";
            Line("for (int rep%d = 0; rep%d < %s; ++rep%d) {", loopDepth, loopDepth, n.c_str(), loopDepth);
            ++loopDepth;
            ++indent;
            return true;
        }
        case OP_ENDREP:
            --indent;
            --loopDepth;
            Line("}");
            return true;
        case OP_ENDLOOP:
            --indent;
            --loopDepth;
            Line("}");
            Line("aL = aLsave%d;", loopDepth);
            --indent;
            Line("}");
            return true;
        case OP_LOOP:
        {
            // loop aL, i#: count = i.x, start = i.y, step = i.z; aL is restored after the loop (nested loops)
            usesLoopReg = true;
            const std::string i = IntSrc(in.src[1]);
            Line("{");
            ++indent;
            Line("int aLsave%d = aL;", loopDepth);
            Line("aL = %s.y;", i.c_str());
            Line("for (int loop%d = 0; loop%d < %s.x; ++loop%d, aL += %s.z) {", loopDepth, loopDepth, i.c_str(), loopDepth, i.c_str());
            ++loopDepth;
            ++indent;
            return true;
        }
        case OP_BREAK:
            Line("break;");
            return true;
        case OP_BREAKC:
            Line("if %s break;", Cmp(in.control, SrcX(in.src[0]), SrcX(in.src[1])).c_str());
            return true;
        case OP_BREAKP:
        {
            std::string p = "p0" + Swizzle(in.src[0].swizzle);
            Line("if (%s%s.x) break;", in.src[0].mod == MOD_NOT ? "!" : "", p.c_str());
            return true;
        }
        case OP_CALL:
            if (lang == Lang::MSL)
                return Fail("subroutines are not supported for Metal");
            Line("L%u();", in.src[0].num);
            return true;
        case OP_CALLNZ:
            if (lang == Lang::MSL)
                return Fail("subroutines are not supported for Metal");
            Line("if (%s) L%u();", BoolSrc(in.src[1]).c_str(), in.src[0].num);
            return true;
        case OP_RET:
            if (inSubroutine)
            {
                --indent;
                Line("}");
                inSubroutine = false;
            }
            else
            {
                // main's ret: the end of the shader; the epilogue follows
            }
            return true;
        case OP_LABEL:
            return true; // handled when splitting subroutines
        }
        return Fail("opcode %u not translated", in.op);
    }

    std::string BoolSrc(const Operand &o)
    {
        char buf[64];
        if (o.type == REG_PREDICATE)
        {
            std::string p = "p0" + Swizzle(o.swizzle);
            return std::string(o.mod == MOD_NOT ? "!" : "") + p + ".x";
        }
        if (defbs.count(o.num))
            snprintf(buf, sizeof(buf), "bdef%u", o.num);
        else
            snprintf(buf, sizeof(buf), "(%sb[%u][%u] != 0u)", tail(), o.num / 4, o.num % 4);
        return buf;
    }

    std::string IntSrc(const Operand &o)
    {
        char buf[64];
        if (defis.count(o.num))
            snprintf(buf, sizeof(buf), "idef%u", o.num);
        else
            snprintf(buf, sizeof(buf), "%si[%u]", tail(), o.num);
        return buf;
    }

    void Collect()
    {
        for (const Instr &in : code)
        {
            if (in.op == OP_DEF)
                defs[in.dst.num + (in.dst.type == REG_CONST2 ? 2048 : 0)] = &in;
            else if (in.op == OP_DEFI)
                defis[in.dst.num] = &in;
            else if (in.op == OP_DEFB)
                defbs[in.dst.num] = &in;
            else if (in.op == OP_LABEL)
                labels.insert(in.src[0].num);
            auto note = [&](const Operand &o) {
                if (o.type == REG_TEMP || o.type == REG_TEMPFLOAT16)
                    temps.insert(o.num);
                else if (o.type == REG_ADDR && stage == ShaderStage::Vertex)
                    addrs.insert(o.num);
                else if (o.type == REG_ADDR && stage == ShaderStage::Pixel && o.num + 1 > maxTexture)
                    maxTexture = o.num + 1;
                else if (o.type == REG_INPUT && o.num + 1 > maxInput)
                    maxInput = o.num + 1;
                else if ((o.type == REG_OUTPUT) && o.num + 1 > maxOutput)
                    maxOutput = o.num + 1;
                if (o.relative && (o.type == REG_CONST || o.type == REG_CONST2 || o.type == REG_CONST3 || o.type == REG_CONST4))
                    info.usesRelativeConstants = true; // known before code generation: the helper precedes its users
                if (o.relative && o.relType == REG_ADDR)
                    addrs.insert(o.relNum);
                if (o.relative && o.relType == REG_LOOP)
                    usesLoopReg = true;
            };
            if (in.hasDst)
                note(in.dst);
            for (int i = 0; i < in.srcCount; ++i)
                note(in.src[i]);
            if (in.op == OP_DCL)
            {
                const Operand &d = in.dst;
                if (d.type == REG_SAMPLER && d.num < 16)
                    info.samplers[d.num] = in.samplerType == 3 ? DxsoSamplerType::Cube : in.samplerType == 4 ? DxsoSamplerType::Volume : DxsoSamplerType::Tex2D;
                DxsoSemantic sem;
                sem.reg = (uint8_t)d.num;
                sem.usage = (DxsoUsage)in.usage;
                sem.index = in.usageIndex;
                sem.mask = d.mask;
                sem.centroid = in.centroid;
                if (d.type == REG_INPUT)
                {
                    if (stage == ShaderStage::Pixel && major < 3)
                    {
                        sem.usage = DxsoUsage::Color;
                        sem.index = (uint8_t)d.num;
                    }
                    info.inputs.push_back(sem);
                }
                else if (d.type == REG_ADDR && stage == ShaderStage::Pixel) // ps_2_0 t#
                {
                    sem.usage = DxsoUsage::TexCoord;
                    sem.index = (uint8_t)d.num;
                    sem.reg = (uint8_t)(100 + d.num);
                    info.inputs.push_back(sem);
                }
                else if (d.type == REG_OUTPUT && major >= 3)
                {
                    info.outputs.push_back(sem);
                }
                else if (d.type == REG_MISCTYPE)
                {
                    if (d.num == 0)
                        usesVPos = true;
                    else
                        usesVFace = true;
                }
            }
            if (in.hasDst && in.dst.type == REG_COLOROUT)
                info.colorOutputs |= (uint8_t)(1 << in.dst.num);
            if (in.hasDst && in.dst.type == REG_DEPTHOUT)
                info.writesDepth = true;
        }
        if (stage == ShaderStage::Vertex && major < 3)
        {
            // vs_2_0 outputs are the fixed registers
            DxsoSemantic pos = { 0, DxsoUsage::Position, 0, 0xF, false };
            info.outputs.push_back(pos);
            for (uint8_t i = 0; i < 2; ++i)
                info.outputs.push_back({ (uint8_t)(200 + i), DxsoUsage::Color, i, 0xF, false });
            for (uint8_t i = 0; i < 8; ++i)
                info.outputs.push_back({ (uint8_t)(100 + i), DxsoUsage::TexCoord, i, 0xF, false });
            info.outputs.push_back({ 250, DxsoUsage::Fog, 0, 1, false });
        }
        if (stage == ShaderStage::Pixel && !info.colorOutputs && !info.writesDepth)
            info.colorOutputs = 1;
    }

    // ---- language preludes ------------------------------------------------------------------------------------
    void Prelude()
    {
        const bool vs = stage == ShaderStage::Vertex;
        const char *v4 = vec4();
        if (lang == Lang::GLSL_VK)
        {
            out += "#version 450\n";
            out += "layout(set = " + std::to_string(sdlGpu ? (vs ? 1 : 3) : 0) + ", binding = " +
                   std::to_string(!sdlGpu && !vs ? 1 : 0) + ", std140) ";
            if (splitConstants())
                out += "uniform VS { vec4 c[256]; } vsc;\n"
                       "layout(set = 1, binding = 1, std140) uniform VSExtra { ivec4 i[16]; uvec4 b[4]; vec4 rhi_vs[4]; } vsx;\n";
            else
                out += vs ? "uniform VS { vec4 c[256]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_vs[4]; } vsc;\n"
                          : "uniform PS { vec4 c[224]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_ps[4]; } psc;\n";
        }
        else if (lang == Lang::GLSL_GL)
        {
            out += "#version 330 core\n";
            out += vs ? "layout(std140) uniform VS { vec4 c[256]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_vs[4]; } vsc;\n"
                      : "layout(std140) uniform PS { vec4 c[224]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_ps[4]; } psc;\n";
        }
        else
        {
            out += "#include <metal_stdlib>\nusing namespace metal;\n";
            if (splitConstants())
                out += "struct VSConst { float4 c[256]; };\n"
                       "struct VSExtra { int4 i[16]; uint4 b[4]; float4 rhi_vs[4]; };\n";
            else
                out += vs ? "struct VSConst { float4 c[256]; int4 i[16]; uint4 b[4]; float4 rhi_vs[4]; };\n"
                      : "struct PSConst { float4 c[224]; int4 i[16]; uint4 b[4]; float4 rhi_ps[4]; };\n";
        }
        FormatHelpers();
        // samplers
        int packedSlot = 0;
        for (int s = 0; s < 16; ++s)
        {
            if (info.samplers[s] == DxsoSamplerType::Unknown)
                continue;
            const DxsoSamplerType t = info.samplers[s];
            const int binding = vs ? RHI_BINDING_VS_SAMPLER0 + s : RHI_BINDING_PS_SAMPLER0 + s;
            const char *gtype = t == DxsoSamplerType::Cube ? "samplerCube" : t == DxsoSamplerType::Volume ? "sampler3D"
                                : Compares(s) ? "sampler2DShadow" : "sampler2D";
            char buf[160];
            if (lang == Lang::GLSL_VK)
                snprintf(buf, sizeof(buf), "layout(set = %d, binding = %d) uniform %s %s%d;\n", sdlGpu && !vs ? 2 : 0,
                         sdlGpu ? packedSlot : binding, gtype, vs ? "vs_s" : "s", s);
            else if (lang == Lang::GLSL_GL)
                snprintf(buf, sizeof(buf), "uniform %s %s%d;\n", gtype, vs ? "vs_s" : "s", s);
            else
                buf[0] = 0; // MSL: entry-point parameters
            out += buf;
            ++packedSlot;
        }
        // helpers
        if (glsl())
        {
            out += "vec4 rhi_nrm(vec4 v) { float l = dot(v.xyz, v.xyz); return l > 0.0 ? v * inversesqrt(l) : vec4(0.0); }\n";
            out += "vec4 rhi_lit(vec4 s) { float d = max(s.x, 0.0); float p = clamp(s.w, -127.9961, 127.9961);"
                   " return vec4(1.0, d, (s.x > 0.0 && s.y > 0.0) ? pow(s.y, p) : 0.0, 1.0); }\n";
        }
        else
        {
            out += "static float4 rhi_nrm(float4 v) { float l = dot(v.xyz, v.xyz); return l > 0.0 ? v * rsqrt(l) : float4(0.0); }\n";
            out += "static float4 rhi_lit(float4 s) { float d = max(s.x, 0.0); float p = clamp(s.w, -127.9961, 127.9961);"
                   " return float4(1.0, d, (s.x > 0.0 && s.y > 0.0) ? pow(s.y, p) : 0.0, 1.0); }\n";
        }
        (void)v4;
    }

    void DeclareRegisters(const char *prefix)
    {
        const char *v4 = vec4();
        auto decl = [&](const char *type, const std::string &name, const std::string &init) { out += prefix + std::string(type) + " " + name + " = " + init + ";\n"; };
        const std::string zero = Splat("0.0");
        for (uint32_t t : temps)
            decl(v4, "r" + std::to_string(t), zero);
        for (uint32_t a : addrs)
            decl(ivec4(), "a" + std::to_string(a), std::string(ivec4()) + "(0)");
        if (usesLoopReg)
            decl("int", "aL", "0");
        bool usesPred = false;
        for (const Instr &in : code)
            if (in.predicated || in.op == OP_SETP || (in.op == OP_BREAKP) || (in.op == OP_IF && in.src[0].type == REG_PREDICATE))
                usesPred = true;
        if (usesPred)
            decl(bvec4(), "p0", std::string(bvec4()) + "(false)");
        const bool vs = stage == ShaderStage::Vertex;
        for (const DxsoSemantic &s : info.inputs)
            decl(v4, s.reg >= 100 ? "t" + std::to_string(s.reg - 100) : "v" + std::to_string(s.reg), zero);
        // ps_2_0 reads t# / v# that may not have a dcl
        if (!vs)
        {
            for (uint32_t i = 0; i < maxInput; ++i)
            {
                bool declared = false;
                for (const DxsoSemantic &s : info.inputs)
                    declared |= s.reg == i;
                if (!declared)
                    decl(v4, "v" + std::to_string(i), zero);
            }
            for (uint32_t i = 0; i < maxTexture; ++i)
            {
                bool declared = false;
                for (const DxsoSemantic &s : info.inputs)
                    declared |= s.reg == 100 + i;
                if (!declared)
                    decl(v4, "t" + std::to_string(i), zero);
            }
        }
        if (vs)
        {
            if (major >= 3)
            {
                for (uint32_t o = 0; o < std::max<uint32_t>(maxOutput, 12); ++o)
                    decl(v4, "o" + std::to_string(o), zero);
            }
            else
            {
                decl(v4, "oPos", zero);
                decl("float", "oFog", "0.0");
                decl("float", "oPts", "1.0");
                for (int i = 0; i < 2; ++i)
                    decl(v4, "oD" + std::to_string(i), zero);
                for (int i = 0; i < 8; ++i)
                    decl(v4, "oT" + std::to_string(i), zero);
            }
        }
        else
        {
            for (int i = 0; i < 4; ++i)
                if (info.colorOutputs & (1 << i))
                    decl(v4, "oC" + std::to_string(i), zero);
            if (info.writesDepth)
                decl("float", "oDepth", "0.0");
            if (usesVPos)
                decl(v4, "vPos", zero);
            if (usesVFace)
                decl(v4, "vFace", zero);
        }
    }

    void DeclareConstants(const char *prefix)
    {
        const char *staticKw = lang == Lang::MSL ? "constant " : "const ";
        for (auto &kv : defs)
        {
            const Instr *d = kv.second;
            out += std::string(prefix) + staticKw + vec4() + " cdef" + std::to_string(kv.first) + " = " + vec4() + "(" + Float(d->literal[0]) + ", " +
                   Float(d->literal[1]) + ", " + Float(d->literal[2]) + ", " + Float(d->literal[3]) + ");\n";
        }
        for (auto &kv : defis)
        {
            const Instr *d = kv.second;
            out += std::string(prefix) + staticKw + ivec4() + " idef" + std::to_string(kv.first) + " = " + ivec4() + "(" + std::to_string((int32_t)d->literal[0]) + ", " +
                   std::to_string((int32_t)d->literal[1]) + ", " + std::to_string((int32_t)d->literal[2]) + ", " + std::to_string((int32_t)d->literal[3]) + ");\n";
        }
        for (auto &kv : defbs)
            out += std::string(prefix) + staticKw + "bool bdef" + std::to_string(kv.first) + " = " + (kv.second->literal[0] ? "true" : "false") + ";\n";
    }

    void RelativeHelper()
    {
        if (!info.usesRelativeConstants)
            return;
        const uint32_t n = stage == ShaderStage::Vertex ? 256 : 224;
        char buf[256];
        if (glsl())
            snprintf(buf, sizeof(buf), "vec4 rhi_crel(int i) { return (i >= 0 && i < %u) ? %sc[i] : vec4(0.0); }\n", n, consts());
        else
            buf[0] = 0; // MSL: a lambda-free macro in the entry point (constants are a parameter there)
        out += buf;
    }

    std::string Body()
    {
        // main code first (until the first label), then subroutines
        std::string saved;
        saved.swap(out);
        indent = 1;
        size_t i = 0;
        for (; i < code.size(); ++i)
        {
            if (code[i].op == OP_LABEL)
                break;
            if (!EmitInstr(code[i]))
                break;
        }
        std::string mainBody;
        mainBody.swap(out);
        std::string subs;
        for (; i < code.size() && error.empty(); ++i)
        {
            const Instr &in = code[i];
            if (in.op == OP_LABEL)
            {
                if (inSubroutine)
                {
                    --indent;
                    Line("}");
                }
                indent = 0;
                Line("void L%u() {", in.src[0].num);
                indent = 1;
                inSubroutine = true;
                continue;
            }
            EmitInstr(in);
        }
        if (inSubroutine)
        {
            indent = 0;
            Line("}");
        }
        subs.swap(out);
        out.swap(saved);
        // subroutines must precede main in every language: forward-declare and print them before main
        std::string fwd;
        for (uint32_t l : labels)
            fwd += "void L" + std::to_string(l) + "();\n";
        out += fwd + subs;
        return mainBody;
    }

    // ---- per-language entry points --------------------------------------------------------------------------------
    bool EmitGLSL()
    {
        const bool vs = stage == ShaderStage::Vertex;
        const bool vk = lang == Lang::GLSL_VK;
        Prelude();
        DeclareConstants("");
        RelativeHelper();
        // stage interface
        if (vs)
        {
            for (const DxsoSemantic &s : info.inputs)
                out += "layout(location = " + std::to_string(s.reg) + ") in vec4 in_v" + std::to_string(s.reg) + ";\n";
            for (const DxsoSemantic &s : info.outputs)
            {
                if (s.usage == DxsoUsage::Position && s.index == 0)
                    continue;
                if (s.usage == DxsoUsage::PSize)
                    continue;
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                if (vk)
                    out += "layout(location = " + std::to_string(loc) + ") out vec4 vary" + std::to_string(loc) + ";\n";
                else
                    out += "out vec4 vary" + std::to_string(loc) + ";\n";
            }
        }
        else
        {
            for (const DxsoSemantic &s : info.inputs)
            {
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                std::string q = s.centroid ? "centroid " : "";
                if (vk)
                    out += "layout(location = " + std::to_string(loc) + ") " + q + "in vec4 vary" + std::to_string(loc) + ";\n";
                else
                    out += q + "in vec4 vary" + std::to_string(loc) + ";\n";
            }
            for (int i = 0; i < 4; ++i)
                if (info.colorOutputs & (1 << i))
                    out += (vk || true ? "layout(location = " + std::to_string(i) + ") " : std::string()) + "out vec4 out_color" + std::to_string(i) + ";\n";
            out += "bool rhi_alpha_test(float a) { int f = int(psc.rhi_ps[0].x); float r = psc.rhi_ps[0].y;\n"
                   "    return f == 0 || f == 8 || (f == 2 && a < r) || (f == 3 && a == r) || (f == 4 && a <= r) || (f == 5 && a > r) ||"
                   " (f == 6 && a != r) || (f == 7 && a >= r); }\n";
        }
        DeclareRegisters("");
        std::string body = Body();
        if (!error.empty())
            return false;
        out += "void main() {\n";
        if (vs)
        {
            for (const DxsoSemantic &s : info.inputs)
            {
                const auto reg = "v" + std::to_string(s.reg);
                const auto value = "in_" + reg;
                out += "    " + reg + " = " + (packedFormats() ? "rhi_unpack_vertex(" + value + ", " + PackedFormat(2, s.reg) + ")" : value) + ";\n";
            }
        }
        else
        {
            for (const DxsoSemantic &s : info.inputs)
            {
                const std::string reg = s.reg >= 100 ? "t" + std::to_string(s.reg - 100) : "v" + std::to_string(s.reg);
                out += "    " + reg + " = vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + ";\n";
            }
            if (usesVPos)
                out += "    vPos = vec4(gl_FragCoord.xy - 0.5, 0.0, 0.0);\n";
            if (usesVFace)
                out += "    vFace = vec4(gl_FrontFacing ? 1.0 : -1.0);\n";
        }
        out += body;
        // epilogue
        if (vs)
        {
            std::string pos = "oPos";
            for (const DxsoSemantic &s : info.outputs)
            {
                std::string reg = major >= 3 ? "o" + std::to_string(s.reg)
                                  : s.reg >= 250 ? "vec4(oFog)" : s.reg >= 200 ? "oD" + std::to_string(s.reg - 200) : s.reg >= 100 ? "oT" + std::to_string(s.reg - 100) : "oPos";
                if (s.usage == DxsoUsage::Position && s.index == 0)
                {
                    pos = reg;
                    continue;
                }
                if (s.usage == DxsoUsage::PSize)
                {
                    out += "    gl_PointSize = (" + reg + ").x;\n";
                    continue;
                }
                out += "    vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + " = " + reg + ";\n";
            }
            // Vulkan requires a point size from any vertex shader drawn as points; Direct3D's default is one pixel
            if (std::none_of(info.outputs.begin(), info.outputs.end(),
                             [](const DxsoSemantic &s) { return s.usage == DxsoUsage::PSize; }))
                out += "    gl_PointSize = 1.0;\n";
            out += "    gl_Position = " + pos + ";\n";
            out += "    gl_Position.xy += " + std::string(tail()) + "rhi_vs[0].xy * gl_Position.w;\n"; // D3D9 half-pixel offset
            if (!vk)
                out += "    gl_Position.y = -gl_Position.y;\n#ifdef RHI_GL_DEPTH_REMAP\n    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;\n#endif\n";
        }
        else
        {
            if (info.colorOutputs & 1)
                out += "    if (!rhi_alpha_test(oC0.a)) discard;\n";
            if (info.scaledOutput && (info.colorOutputs & 1))
                out += "    oC0.rgb *= " + std::string(tail()) + "rhi_ps[2].x;\n";
            for (int i = 0; i < 4; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "    out_color" + std::to_string(i) + " = oC" + std::to_string(i) + ";\n";
            if (info.writesDepth)
                out += "    gl_FragDepth = oDepth;\n";
        }
        out += "}\n";
        return true;
    }

    bool EmitMSL()
    {
        const bool vs = stage == ShaderStage::Vertex;
        if (!labels.empty())
            return Fail("subroutines are not supported for Metal");
        Prelude();
        DeclareConstants("");
        std::string registers;
        {
            // Save the declarations so they can be emitted inside the entry point.
            std::string saved;
            saved.swap(out);
            DeclareRegisters("    ");
            registers.swap(out);
            out.swap(saved);
        }
        const std::string body = Body();
        if (!error.empty())
            return false;
        // MSL: the constants are a reference parameter, spelled vsc / psc already; relative reads inline
        if (info.usesRelativeConstants)
        {
            const uint32_t n = vs ? 256 : 224;
            std::string helper = std::string("#define rhi_crel(i) (((i) >= 0 && (i) < ") + std::to_string(n) + ") ? " + consts() + "c[(i)] : float4(0.0))\n";
            out += helper;
        }
        std::string textures;
        int packedSlot = 0;
        for (int s = 0; s < 16; ++s)
        {
            if (info.samplers[s] == DxsoSamplerType::Unknown)
                continue;
            const DxsoSamplerType t = info.samplers[s];
            const char *mt = t == DxsoSamplerType::Cube ? "texturecube<float>" : t == DxsoSamplerType::Volume ? "texture3d<float>"
                             : Compares(s) ? "depth2d<float>" : "texture2d<float>";
            const int reg = sdlGpu ? packedSlot++ : s;
            char buf[160];
            snprintf(buf, sizeof(buf), ", %s %s%d [[texture(%d)]], sampler %s%d [[sampler(%d)]]", mt, vs ? "vs_t" : "t", s, reg, vs ? "vs_s" : "s", s, reg);
            textures += buf;
        }
        if (vs)
        {
            out += "struct VSIn {\n";
            for (const DxsoSemantic &s : info.inputs)
                out += "    float4 v" + std::to_string(s.reg) + " [[attribute(" + std::to_string(s.reg) + ")]];\n";
            out += "};\nstruct VSOut {\n    float4 pos [[position]];\n";
            bool hasPSize = false;
            for (const DxsoSemantic &s : info.outputs)
            {
                if (s.usage == DxsoUsage::Position && s.index == 0)
                    continue;
                if (s.usage == DxsoUsage::PSize)
                {
                    hasPSize = true;
                    continue;
                }
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                out += "    float4 vary" + std::to_string(loc) + " [[user(loc" + std::to_string(loc) + ")]];\n";
            }
            if (hasPSize)
                out += "    float psize [[point_size]];\n";
            out += "};\nvertex VSOut rhi_main(VSIn rhi_in [[stage_in]], constant VSConst &vsc [[buffer(";
            out += (sdlGpu ? "0)]], constant VSExtra &vsx [[buffer(1" : "16") + std::string(")]]") + textures + ") {\n";
            std::string copyIn;
            for (const DxsoSemantic &s : info.inputs)
            {
                const auto reg = "v" + std::to_string(s.reg);
                const auto value = "rhi_in." + reg;
                copyIn += "    " + reg + " = " + (packedFormats() ? "rhi_unpack_vertex(" + value + ", " + PackedFormat(2, s.reg) + ")" : value) + ";\n";
            }
            out += registers + copyIn + body;
            out += "    VSOut rhi_out;\n";
            std::string pos = "oPos";
            for (const DxsoSemantic &s : info.outputs)
            {
                std::string reg = major >= 3 ? "o" + std::to_string(s.reg)
                                  : s.reg >= 250 ? "float4(oFog)" : s.reg >= 200 ? "oD" + std::to_string(s.reg - 200) : s.reg >= 100 ? "oT" + std::to_string(s.reg - 100) : "oPos";
                if (s.usage == DxsoUsage::Position && s.index == 0)
                {
                    pos = reg;
                    continue;
                }
                if (s.usage == DxsoUsage::PSize)
                {
                    out += "    rhi_out.psize = (" + reg + ").x;\n";
                    continue;
                }
                out += "    rhi_out.vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + " = " + reg + ";\n";
            }
            out += "    rhi_out.pos = " + pos + ";\n    rhi_out.pos.xy += " + tail() + "rhi_vs[0].xy * rhi_out.pos.w;\n    return rhi_out;\n}\n";
        }
        else
        {
            out += "struct PSIn {\n    float4 pos [[position]];\n";
            for (const DxsoSemantic &s : info.inputs)
            {
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                out += "    float4 vary" + std::to_string(loc) + " [[user(loc" + std::to_string(loc) + ")" + (s.centroid ? ", centroid_perspective" : "") + "]];\n";
            }
            out += "};\nstruct PSOut {\n";
            for (int i = 0; i < 4; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "    float4 color" + std::to_string(i) + " [[color(" + std::to_string(i) + ")]];\n";
            if (info.writesDepth)
                out += "    float depth [[depth(any)]];\n";
            out += "};\n";
            out += "static bool rhi_alpha_test(float a, constant PSConst &psc) { int f = int(psc.rhi_ps[0].x); float r = psc.rhi_ps[0].y;\n"
                   "    return f == 0 || f == 8 || (f == 2 && a < r) || (f == 3 && a == r) || (f == 4 && a <= r) || (f == 5 && a > r) ||"
                   " (f == 6 && a != r) || (f == 7 && a >= r); }\n";
            out += "fragment PSOut rhi_main(PSIn rhi_in [[stage_in]], constant PSConst &psc [[buffer(";
            out += (sdlGpu ? "0" : "16") + std::string(")]], bool rhi_front [[front_facing]]") + textures + ") {\n";
            std::string copyIn;
            for (const DxsoSemantic &s : info.inputs)
            {
                const std::string reg = s.reg >= 100 ? "t" + std::to_string(s.reg - 100) : "v" + std::to_string(s.reg);
                copyIn += "    " + reg + " = rhi_in.vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + ";\n";
            }
            if (usesVPos)
                copyIn += "    vPos = float4(rhi_in.pos.xy - 0.5, 0.0, 0.0);\n";
            if (usesVFace)
                copyIn += "    vFace = float4(rhi_front ? 1.0 : -1.0);\n";
            out += registers + copyIn + body;
            out += "    PSOut rhi_out;\n";
            if (info.colorOutputs & 1)
                out += "    if (!rhi_alpha_test(oC0.a, psc)) discard_fragment();\n";
            if (info.scaledOutput && (info.colorOutputs & 1))
                out += "    oC0.rgb *= psc.rhi_ps[2].x;\n";
            for (int i = 0; i < 4; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "    rhi_out.color" + std::to_string(i) + " = oC" + std::to_string(i) + ";\n";
            if (info.writesDepth)
                out += "    rhi_out.depth = oDepth;\n";
            out += "    return rhi_out;\n}\n";
        }
        return true;
    }
};

static bool Decode(const uint32_t *tokens, size_t count, std::vector<Instr> *code, DxsoShaderInfo *info, std::string *error)
{
    if (!tokens || count < 2)
    {
        *error = "empty bytecode";
        return false;
    }
    const uint32_t v = tokens[0];
    const uint32_t kind = v >> 16;
    if (kind != 0xFFFE && kind != 0xFFFF)
    {
        *error = "not a D3D9 shader (version token)";
        return false;
    }
    Parser p;
    p.tok = tokens;
    p.count = count;
    p.stage = kind == 0xFFFE ? ShaderStage::Vertex : ShaderStage::Pixel;
    p.major = (uint8_t)((v >> 8) & 0xFF);
    p.minor = (uint8_t)(v & 0xFF);
    if (p.major < 2)
    {
        *error = "shader model 1.x is not supported";
        return false;
    }
    info->stage = p.stage;
    info->major = p.major;
    info->minor = p.minor;
    if (!p.Parse(code))
    {
        *error = p.error;
        return false;
    }
    info->scaledOutput = p.scaledOutput;
    return true;
}

bool DxsoReflect(const uint32_t *tokens, size_t tokenCount, DxsoShaderInfo *info, std::string *error)
{
    std::vector<Instr> code;
    std::string err;
    DxsoShaderInfo local;
    if (!Decode(tokens, tokenCount, &code, &local, &err))
    {
        if (error)
            *error = err;
        return false;
    }
    Emitter e(Lang::GLSL_VK, local.stage, local.major, code, local);
    e.Collect();
    if (info)
        *info = local;
    return true;
}

bool DxsoTranslate(const uint32_t *tokens, size_t tokenCount, ShaderLanguage language, std::string *source, DxsoShaderInfo *info,
                   std::string *error, uint16_t depthCompare)
{
    std::vector<Instr> code;
    std::string err;
    DxsoShaderInfo local;
    if (!Decode(tokens, tokenCount, &code, &local, &err))
    {
        if (error)
            *error = err;
        return false;
    }
    Lang l;
    switch (language)
    {
    case ShaderLanguage::GLSL_SDLGPU:
    case ShaderLanguage::GLSL_Vulkan: l = Lang::GLSL_VK; break;
    case ShaderLanguage::GLSL_GL330: l = Lang::GLSL_GL; break;
    case ShaderLanguage::MSL_SDLGPU:
    case ShaderLanguage::MSL: l = Lang::MSL; break;
    default:
        if (error)
            *error = "the translator does not emit this language";
        return false;
    }
    Emitter e(l, local.stage, local.major, code, local);
    e.sdlGpu = language == ShaderLanguage::GLSL_SDLGPU || language == ShaderLanguage::MSL_SDLGPU;
    e.depthCompare = depthCompare;
    e.Collect();
    const bool ok = l == Lang::MSL ? e.EmitMSL() : e.EmitGLSL();
    if (!ok || !e.error.empty())
    {
        if (error)
            *error = e.error.empty() ? "translation failed" : e.error;
        return false;
    }
    *source = e.out;
    if (info)
        *info = local;
    return true;
}

Shader CreateDxsoShader(Device &device, const uint32_t *tokens, size_t tokenCount,
                        DxsoShaderInfo &info, const char *debugName, std::string &error, uint16_t depthCompare)
{
    const auto language = device.Caps().shaderLanguage;
    std::string source;
    error.clear();
    if (!DxsoTranslate(tokens, tokenCount, language, &source, &info, &error, depthCompare))
        return {};

    const bool metal = language == ShaderLanguage::MSL || language == ShaderLanguage::MSL_SDLGPU;
    ShaderDesc desc{info.stage, language, source.c_str(), source.size() + 1, metal ? "rhi_main" : "main"};
    desc.debugName = debugName;
    desc.uniformBlocks = 1;
    desc.usesDxsoConstants = true;
    for (uint32_t slot = 0; slot < 16; ++slot)
    {
        const auto mask = static_cast<uint16_t>(1u << slot);
        const auto type = info.samplers[slot];
        if (type != DxsoSamplerType::Unknown)
            desc.samplerMask |= mask;
        if (type == DxsoSamplerType::Cube)
            desc.samplerCubeMask |= mask;
        if (type == DxsoSamplerType::Volume)
            desc.samplerVolumeMask |= mask;
    }
    return device.CreateShader(desc);
}

size_t DxsoByteLength(const uint32_t *tokens, size_t maxTokens)
{
    if (!maxTokens || ((tokens[0] >> 16) != 0xFFFE && (tokens[0] >> 16) != 0xFFFF))
        return 0;
    for (size_t i = 1; i < maxTokens;)
    {
        const uint32_t t = tokens[i];
        if (t == 0x0000FFFF)
            return (i + 1) * 4;
        if ((t & 0xFFFF) == OP_COMMENT)
            i += 1 + ((t >> 16) & 0x7FFF);
        else
            i += 1 + ((t >> 24) & 0xF);
    }
    return 0;
}

} // namespace rhi
