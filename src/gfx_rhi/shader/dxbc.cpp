// dxbc.cpp - Direct3D 10 shader model 4.0 bytecode to GLSL (Vulkan / GL 3.3). See dxbc.h.
//
// Token format (d3d10tokenizedprogramformat.hpp): an opcode token (bits 0-10 opcode, 24-30 length in dwords, 31
// extended), then operands. An operand token: bits 0-1 component count (0, 1, 4, N), 2-3 selection mode (mask, swizzle,
// select-1) with its bits at 4-11, 12-19 operand type, 20-21 index dimension, 22-30 index representations (3 bits
// each: immediate32, immediate64, relative, immediate32 + relative), 31 extended (modifier token: neg / abs).
#include "dxbc.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

namespace rhi
{
namespace
{
enum Op : uint32_t
{
    OP_ADD = 0, OP_AND = 1, OP_BREAK = 2, OP_BREAKC = 3, OP_CASE = 6, OP_CONTINUE = 7, OP_CONTINUEC_ = 8, OP_DEFAULT = 10,
    OP_DERIV_RTX = 11, OP_DERIV_RTY = 12, OP_DISCARD = 13, OP_DIV = 14, OP_DP2 = 15, OP_DP3 = 16, OP_DP4 = 17,
    OP_ELSE = 18, OP_ENDIF = 21, OP_ENDLOOP = 22, OP_ENDSWITCH = 23, OP_EQ = 24, OP_EXP = 25, OP_FRC = 26,
    OP_FTOI = 27, OP_FTOU = 28, OP_GE = 29, OP_IADD = 30, OP_IF = 31, OP_IEQ = 32, OP_IGE = 33, OP_ILT = 34,
    OP_IMAD = 35, OP_IMAX = 36, OP_IMIN = 37, OP_IMUL = 38, OP_INE = 39, OP_INEG = 40, OP_ISHL = 41, OP_ISHR = 42,
    OP_ITOF = 43, OP_LD = 45, OP_LD_MS = 46, OP_LOG = 47, OP_LOOP = 48, OP_LT = 49, OP_MAD = 50, OP_MIN = 51, OP_MAX = 52, OP_CUSTOMDATA = 53,
    OP_MOV = 54, OP_MOVC = 55, OP_MUL = 56, OP_NE = 57, OP_NOP = 58, OP_NOT = 59, OP_OR = 60, OP_RET = 62,
    OP_ROUND_NE = 64, OP_ROUND_NI = 65, OP_ROUND_PI = 66, OP_ROUND_Z = 67, OP_RSQ = 68, OP_SAMPLE = 69,
    OP_SAMPLE_C = 70, OP_SAMPLE_C_LZ = 71, OP_SAMPLE_L = 72, OP_SAMPLE_D = 73, OP_SAMPLE_B = 74, OP_SQRT = 75,
    OP_SWITCH = 76, OP_SINCOS = 77, OP_UDIV = 78, OP_ULT = 79, OP_UGE = 80, OP_UMUL = 81, OP_UMAX = 83, OP_UMIN = 84,
    OP_USHR = 85, OP_UTOF = 86, OP_XOR = 87,
    OP_DCL_RESOURCE = 88, OP_DCL_CONSTANT_BUFFER = 89, OP_DCL_SAMPLER = 90, OP_DCL_INDEX_RANGE = 91,
    OP_DCL_INPUT = 95, OP_DCL_INPUT_SGV = 96, OP_DCL_INPUT_SIV = 97, OP_DCL_INPUT_PS = 98, OP_DCL_INPUT_PS_SGV = 99,
    OP_DCL_INPUT_PS_SIV = 100, OP_DCL_OUTPUT = 101, OP_DCL_OUTPUT_SGV = 102, OP_DCL_OUTPUT_SIV = 103,
    OP_DCL_TEMPS = 104, OP_DCL_INDEXABLE_TEMP = 105, OP_DCL_GLOBAL_FLAGS = 106,
};

enum OperandType : uint32_t
{
    OT_TEMP = 0, OT_INPUT = 1, OT_OUTPUT = 2, OT_INDEXABLE_TEMP = 3, OT_IMMEDIATE32 = 4, OT_IMMEDIATE64 = 5,
    OT_SAMPLER = 6, OT_RESOURCE = 7, OT_CONSTANT_BUFFER = 8, OT_IMMEDIATE_CONSTANT_BUFFER = 9, OT_LABEL = 10,
    OT_PRIMITIVEID = 11, OT_OUTPUT_DEPTH = 12, OT_NULL = 13,
};

struct Index
{
    uint32_t imm = 0;
    int rel = -1; // operand index into Instr::rels when relative
};

struct Operand
{
    uint32_t type = OT_NULL;
    uint32_t comps = 0;   // 0, 1, 4
    uint32_t mode = 0;    // 0 mask, 1 swizzle, 2 select1
    uint32_t mask = 0xF;  // dest mask
    uint8_t swz[4] = { 0, 1, 2, 3 };
    uint32_t dims = 0;
    Index idx[3];
    uint32_t imm[4] = {};
    bool neg = false, abs = false;
};

struct Instr
{
    uint32_t op = 0;
    uint32_t controls = 0; // opcode bits 11-23
    bool saturate = false;
    bool testNonZero = false;
    std::vector<Operand> ops;
    std::vector<Operand> rels; // relative index operands
};

struct Signature
{
    std::string name;
    uint32_t index, sysValue, compType, reg;
    uint8_t mask;
};

inline uint32_t Rd(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

const char *kComp = "xyzw";

struct Translator
{
    const uint8_t *data;
    size_t size;
    ShaderLanguage lang;
    DxbcShaderInfo &info;
    std::string error;
    std::vector<Signature> isgn, osgn;
    std::vector<Instr> code;
    std::vector<uint32_t> icb;
    uint32_t tempCount = 0;
    std::map<uint32_t, uint32_t> indexableTemps; // x# -> size
    std::map<uint32_t, uint32_t> resourceDim;    // t# -> D3D10_SB_RESOURCE_DIMENSION
    std::set<uint32_t> samplers, compareSamplers;
    std::map<uint32_t, uint32_t> inputInterp;    // v# -> interpolation mode
    std::map<uint32_t, uint32_t> inputSiv, outputSiv;
    std::set<uint32_t> inputs, outputs;
    bool usesDepthOut = false;
    uint16_t dclSize[4] = {};
    std::string out;
    int indent = 1;
    bool vs = true;

    bool Fail(const std::string &e)
    {
        if (error.empty())
            error = e;
        return false;
    }

    // ---- container -------------------------------------------------------------------------------------------------
    bool ParseSignature(const uint8_t *chunk, uint32_t chunkSize, std::vector<Signature> &sig)
    {
        if (chunkSize < 8)
            return Fail("short signature");
        const uint32_t count = Rd(chunk);
        if (8 + (uint64_t)count * 24 > chunkSize)
            return Fail("signature overruns its chunk");
        for (uint32_t i = 0; i < count; ++i)
        {
            const uint8_t *e = chunk + 8 + 24 * i;
            Signature s;
            const uint32_t nameOff = Rd(e);
            if (nameOff >= chunkSize)
                return Fail("signature name out of range");
            s.name.assign(reinterpret_cast<const char *>(chunk + nameOff), strnlen(reinterpret_cast<const char *>(chunk + nameOff), chunkSize - nameOff));
            s.index = Rd(e + 4);
            s.sysValue = Rd(e + 8);
            s.compType = Rd(e + 12);
            s.reg = Rd(e + 16);
            s.mask = e[20];
            sig.push_back(s);
        }
        return true;
    }

    bool ParseRdef(const uint8_t *c, uint32_t n)
    {
        if (n < 28)
            return Fail("short RDEF");
        const uint32_t cbCount = Rd(c), cbOff = Rd(c + 4), resCount = Rd(c + 8), resOff = Rd(c + 12);
        auto str = [&](uint32_t off) {
            return off < n ? std::string(reinterpret_cast<const char *>(c + off), strnlen(reinterpret_cast<const char *>(c + off), n - off)) : std::string();
        };
        std::vector<std::pair<std::string, uint32_t>> cbNames; // name -> bind point
        for (uint32_t i = 0; i < resCount; ++i)
        {
            if (resOff + 32 * (i + 1) > n)
                return Fail("RDEF resource out of range");
            const uint8_t *r = c + resOff + 32 * i;
            DxbcResource res{ str(Rd(r)), (uint8_t)Rd(r + 4), (uint8_t)Rd(r + 20), (uint8_t)Rd(r + 12) };
            if (res.type == 0)
                cbNames.emplace_back(res.name, res.slot);
            info.resources.push_back(res);
        }
        for (uint32_t i = 0; i < cbCount; ++i)
        {
            if (cbOff + 24 * (i + 1) > n)
                return Fail("RDEF buffer out of range");
            const uint8_t *b = c + cbOff + 24 * i;
            const std::string name = str(Rd(b));
            const uint32_t varCount = Rd(b + 4), varOff = Rd(b + 8), bytes = Rd(b + 12);
            uint32_t slot = i;
            for (auto &kv : cbNames)
                if (kv.first == name)
                    slot = kv.second;
            if (slot >= 4)
                return Fail("constant buffer slot " + std::to_string(slot) + " (only 0-3 are supported)");
            info.cbSize[slot] = (uint16_t)std::max<uint32_t>(info.cbSize[slot], (bytes + 15) / 16);
            for (uint32_t v = 0; v < varCount; ++v)
            {
                if (varOff + 24 * (v + 1) > n)
                    return Fail("RDEF variable out of range");
                const uint8_t *var = c + varOff + 24 * v;
                info.variables.push_back({ str(Rd(var)), (uint8_t)slot, (uint16_t)Rd(var + 4), (uint16_t)Rd(var + 8) });
            }
        }
        return true;
    }

    bool ParseOperand(const uint32_t *t, size_t len, size_t &pos, Operand &o, Instr &in)
    {
        if (pos >= len)
            return Fail("operand past the instruction");
        const uint32_t tok = t[pos++];
        const uint32_t nc = tok & 3;
        o.comps = nc == 0 ? 0 : nc == 1 ? 1 : nc == 2 ? 4 : 0;
        if (nc == 3)
            return Fail("N-component operand");
        if (o.comps == 4)
        {
            o.mode = (tok >> 2) & 3;
            if (o.mode == 0)
                o.mask = (tok >> 4) & 0xF;
            else if (o.mode == 1)
                for (int i = 0; i < 4; ++i)
                    o.swz[i] = (tok >> (4 + 2 * i)) & 3;
            else
            {
                const uint8_t c = (tok >> 4) & 3;
                for (int i = 0; i < 4; ++i)
                    o.swz[i] = c;
            }
        }
        else if (o.comps == 1)
        {
            o.mask = 1;
            for (int i = 0; i < 4; ++i)
                o.swz[i] = 0;
        }
        o.type = (tok >> 12) & 0xFF;
        o.dims = (tok >> 20) & 3;
        const uint32_t rep[3] = { (tok >> 22) & 7, (tok >> 25) & 7, (tok >> 28) & 7 };
        if (tok & 0x80000000u)
        {
            if (pos >= len)
                return Fail("missing extended operand");
            const uint32_t ext = t[pos++];
            if ((ext & 0x3F) == 1)
            {
                const uint32_t mod = (ext >> 6) & 0xFF;
                o.neg = mod == 1 || mod == 3;
                o.abs = mod == 2 || mod == 3;
            }
        }
        if (o.type == OT_IMMEDIATE32)
        {
            const uint32_t n = o.comps == 4 ? 4 : 1;
            if (pos + n > len)
                return Fail("immediate past the instruction");
            for (uint32_t i = 0; i < n; ++i)
                o.imm[i] = t[pos++];
            if (n == 1)
                for (int i = 1; i < 4; ++i)
                    o.imm[i] = o.imm[0];
            return true;
        }
        if (o.type == OT_IMMEDIATE64)
            return Fail("64-bit immediate");
        for (uint32_t d = 0; d < o.dims; ++d)
        {
            switch (rep[d])
            {
            case 0:
                if (pos >= len)
                    return Fail("index past the instruction");
                o.idx[d].imm = t[pos++];
                break;
            case 2:
            case 3:
            {
                if (rep[d] == 3)
                {
                    if (pos >= len)
                        return Fail("index past the instruction");
                    o.idx[d].imm = t[pos++];
                }
                Operand rel;
                if (!ParseOperand(t, len, pos, rel, in))
                    return false;
                in.rels.push_back(rel);
                o.idx[d].rel = (int)in.rels.size() - 1;
                break;
            }
            default:
                return Fail("64-bit index");
            }
        }
        return true;
    }

    bool ParseCode(const uint32_t *t, size_t words)
    {
        if (words < 2)
            return Fail("short program");
        const uint32_t ver = t[0];
        const uint32_t type = ver >> 16;
        info.major = (ver >> 4) & 0xF;
        info.minor = ver & 0xF;
        if (type != 0 && type != 1)
            return Fail("only vertex and pixel shaders are supported");
        vs = type == 1;
        info.stage = vs ? ShaderStage::Vertex : ShaderStage::Pixel;
        if (info.major != 4)
            return Fail("shader model " + std::to_string(info.major) + "." + std::to_string(info.minor) + " (4.0 expected)");
        const size_t len = std::min<size_t>(t[1], words);
        size_t pos = 2;
        while (pos < len)
        {
            const uint32_t tok = t[pos];
            const uint32_t op = tok & 0x7FF;
            uint32_t n = (tok >> 24) & 0x7F;
            if (op == OP_CUSTOMDATA)
            {
                if (pos + 1 >= len)
                    return Fail("short customdata");
                n = t[pos + 1];
                if (n < 2 || pos + n > len)
                    return Fail("customdata overruns the program");
                if ((tok >> 11) == 3) // immediate constant buffer
                    icb.assign(t + pos + 2, t + pos + n);
                pos += n;
                continue;
            }
            if (!n || pos + n > len)
                return Fail("instruction length out of range");
            Instr in;
            in.op = op;
            in.controls = (tok >> 11) & 0x1FFF;
            in.saturate = (tok >> 13) & 1;
            in.testNonZero = (tok >> 18) & 1;
            size_t p = pos + 1;
            const size_t end = pos + n;
            bool extended = tok & 0x80000000u;
            while (extended && p < end)
                extended = t[p++] & 0x80000000u; // sample offsets etc.: not used by the corpus' samples
            switch (op)
            {
            case OP_DCL_TEMPS:
                tempCount = t[p];
                break;
            case OP_DCL_INDEXABLE_TEMP:
                indexableTemps[t[p]] = t[p + 1];
                break;
            case OP_DCL_GLOBAL_FLAGS:
            case OP_DCL_INDEX_RANGE:
                break;
            case OP_DCL_CONSTANT_BUFFER:
            {
                Operand o;
                if (!ParseOperand(t, end, p, o, in))
                    return false;
                if (o.idx[0].imm < 4)
                    dclSize[o.idx[0].imm] = (uint16_t)o.idx[1].imm; // the registers the program reads
                break;
            }
            case OP_DCL_RESOURCE:
            {
                Operand o;
                if (!ParseOperand(t, end, p, o, in))
                    return false;
                resourceDim[o.idx[0].imm] = (tok >> 11) & 0x1F;
                break;
            }
            case OP_DCL_SAMPLER:
            {
                Operand o;
                if (!ParseOperand(t, end, p, o, in))
                    return false;
                samplers.insert(o.idx[0].imm);
                if (((tok >> 11) & 0xF) == 1)
                    compareSamplers.insert(o.idx[0].imm);
                break;
            }
            case OP_DCL_INPUT:
            case OP_DCL_INPUT_SGV:
            case OP_DCL_INPUT_SIV:
            case OP_DCL_INPUT_PS:
            case OP_DCL_INPUT_PS_SGV:
            case OP_DCL_INPUT_PS_SIV:
            {
                Operand o;
                if (!ParseOperand(t, end, p, o, in))
                    return false;
                if (o.type == OT_INPUT)
                {
                    inputs.insert(o.idx[0].imm);
                    inputInterp[o.idx[0].imm] = (tok >> 11) & 0xF;
                    if (op == OP_DCL_INPUT_SIV || op == OP_DCL_INPUT_PS_SIV || op == OP_DCL_INPUT_SGV || op == OP_DCL_INPUT_PS_SGV)
                        inputSiv[o.idx[0].imm] = p < end ? t[p] : 0;
                }
                break;
            }
            case OP_DCL_OUTPUT:
            case OP_DCL_OUTPUT_SGV:
            case OP_DCL_OUTPUT_SIV:
            {
                Operand o;
                if (!ParseOperand(t, end, p, o, in))
                    return false;
                if (o.type == OT_OUTPUT)
                {
                    outputs.insert(o.idx[0].imm);
                    if (op != OP_DCL_OUTPUT)
                        outputSiv[o.idx[0].imm] = p < end ? t[p] : 0;
                }
                else if (o.type == OT_OUTPUT_DEPTH)
                    usesDepthOut = true;
                break;
            }
            default:
                if (op >= OP_DCL_RESOURCE && op <= OP_DCL_GLOBAL_FLAGS)
                    return Fail("declaration " + std::to_string(op) + " is not supported");
                while (p < end)
                {
                    Operand o;
                    if (!ParseOperand(t, end, p, o, in))
                        return false;
                    in.ops.push_back(o);
                }
                code.push_back(std::move(in));
                ++info.instructionCount;
                break;
            }
            pos = end;
        }
        return true;
    }

    bool Parse()
    {
        if (size < 32 || memcmp(data, "DXBC", 4))
            return Fail("not a DXBC container");
        const uint32_t chunks = Rd(data + 28);
        if (32 + (uint64_t)chunks * 4 > size)
            return Fail("chunk table overruns the container");
        const uint8_t *shdr = nullptr;
        uint32_t shdrSize = 0;
        for (uint32_t i = 0; i < chunks; ++i)
        {
            const uint32_t off = Rd(data + 32 + 4 * i);
            if (off + 8 > size)
                return Fail("chunk out of range");
            const uint8_t *c = data + off;
            const uint32_t n = Rd(c + 4);
            if (off + 8 + (uint64_t)n > size)
                return Fail("chunk overruns the container");
            if (!memcmp(c, "ISGN", 4) && !ParseSignature(c + 8, n, isgn))
                return false;
            if (!memcmp(c, "OSGN", 4) && !ParseSignature(c + 8, n, osgn))
                return false;
            if (!memcmp(c, "RDEF", 4) && !ParseRdef(c + 8, n))
                return false;
            if (!memcmp(c, "SHDR", 4) || !memcmp(c, "SHEX", 4))
            {
                shdr = c + 8;
                shdrSize = n;
            }
        }
        if (!shdr)
            return Fail("no SHDR chunk");
        std::vector<uint32_t> words(shdrSize / 4);
        memcpy(words.data(), shdr, words.size() * 4);
        if (!ParseCode(words.data(), words.size()))
            return false;
        for (int k = 0; k < 4; ++k)
            if (dclSize[k])
                info.cbSize[k] = dclSize[k];
        // the stage interface the renderer matches against
        auto usage = [&](const Signature &s, DxsoUsage &u) {
            std::string n = s.name;
            for (char &ch : n)
                ch = (char)toupper((unsigned char)ch);
            if (n == "POSITION" || n == "SV_POSITION" || n == "POSITIONT")
                u = DxsoUsage::Position;
            else if (n == "NORMAL")
                u = DxsoUsage::Normal;
            else if (n == "TEXCOORD")
                u = DxsoUsage::TexCoord;
            else if (n == "COLOR")
                u = DxsoUsage::Color;
            else if (n == "TANGENT")
                u = DxsoUsage::Tangent;
            else if (n == "BINORMAL")
                u = DxsoUsage::Binormal;
            else if (n == "BLENDWEIGHT")
                u = DxsoUsage::BlendWeight;
            else if (n == "BLENDINDICES")
                u = DxsoUsage::BlendIndices;
            else if (n == "PSIZE")
                u = DxsoUsage::PSize;
            else if (n == "FOG")
                u = DxsoUsage::Fog;
            else
                return Fail("semantic " + s.name + " is not supported");
            return true;
        };
        for (const Signature &s : isgn)
        {
            if (s.sysValue != 0 && !(s.sysValue == 1 && !vs)) // SV_Position in a pixel shader is gl_FragCoord
                continue;
            DxsoUsage u;
            if (!usage(s, u))
                return false;
            if (!vs && s.sysValue == 1)
                continue;
            info.inputs.push_back({ (uint8_t)s.reg, u, (uint8_t)s.index, s.mask, inputInterp[s.reg] == 3 });
        }
        for (const Signature &s : osgn)
        {
            if (vs)
            {
                DxsoUsage u;
                if (s.sysValue == 1)
                    u = DxsoUsage::Position;
                else if (!usage(s, u))
                    return false;
                info.outputs.push_back({ (uint8_t)s.reg, u, (uint8_t)(s.sysValue == 1 ? 0 : s.index), s.mask, false });
            }
            else
            {
                std::string n = s.name;
                for (char &ch : n)
                    ch = (char)toupper((unsigned char)ch);
                if (n == "SV_TARGET")
                    info.colorOutputs |= (uint8_t)(1u << s.reg);
                else if (n == "SV_DEPTH")
                    info.writesDepth = true;
            }
        }
        for (const auto &kv : resourceDim)
            if (kv.first < 16)
                info.samplers[kv.first] = kv.second == 6 ? DxsoSamplerType::Cube : kv.second == 5 ? DxsoSamplerType::Volume
                                                                                                  : DxsoSamplerType::Tex2D;
        return true;
    }

    // ---- expressions -----------------------------------------------------------------------------------------------
    static std::string Hex(uint32_t v)
    {
        char b[16];
        snprintf(b, sizeof(b), "0x%08Xu", v);
        return b;
    }

    std::string FloatLit(uint32_t bits) const
    {
        float f;
        memcpy(&f, &bits, 4);
        char b[48];
        if (std::isfinite(f))
        {
            snprintf(b, sizeof(b), "%.9g", f);
            float back;
            sscanf(b, "%f", &back);
            if (memcmp(&back, &f, 4) == 0)
            {
                std::string s = b;
                if (s.find_first_of(".eEn") == std::string::npos)
                    s += ".0";
                return s;
            }
        }
        return "uintBitsToFloat(" + Hex(bits) + ")";
    }

    // index expression for a register file access
    std::string IndexExpr(const Instr &in, const Index &ix)
    {
        if (ix.rel < 0)
            return std::to_string(ix.imm);
        const Operand &r = in.rels[ix.rel];
        std::string e = "floatBitsToInt(" + Reg(in, r) + ")." + std::string(1, kComp[r.swz[0]]);
        return ix.imm ? "(" + std::to_string(ix.imm) + " + " + e + ")" : e;
    }

    std::string Consts() const { return vs ? "vsc." : "psc."; }

    // the register (vec4, no swizzle)
    std::string Reg(const Instr &in, const Operand &o)
    {
        switch (o.type)
        {
        case OT_TEMP:
            return "r" + std::to_string(o.idx[0].imm);
        case OT_INPUT:
            if (!vs && inputSiv.count(o.idx[0].imm) && inputSiv[o.idx[0].imm] == 1)
                return "gl_FragCoord";
            return "v" + std::to_string(o.idx[0].imm);
        case OT_OUTPUT:
            return "o" + std::to_string(o.idx[0].imm);
        case OT_OUTPUT_DEPTH:
            return "oDepthV";
        case OT_INDEXABLE_TEMP:
            return "x" + std::to_string(o.idx[0].imm) + "[" + IndexExpr(in, o.idx[1]) + "]";
        case OT_CONSTANT_BUFFER:
        {
            const uint32_t slot = o.idx[0].imm;
            const uint32_t base = slot < 4 ? info.cbBase[slot] : 0;
            std::string ix = IndexExpr(in, o.idx[1]);
            if (o.idx[1].rel >= 0)
                return Consts() + "c[" + std::to_string(base) + " + " + ix + "]";
            return Consts() + "c[" + std::to_string(base + o.idx[1].imm) + "]";
        }
        case OT_IMMEDIATE_CONSTANT_BUFFER:
            return "icb[" + IndexExpr(in, o.idx[0]) + "]";
        default:
            Fail("operand type " + std::to_string(o.type) + " is not supported here");
            return "vec4(0.0)";
        }
    }

    static int MaskCount(uint32_t m) { return __builtin_popcount(m & 0xF); }

    static std::string VecType(int n, char kind)
    {
        if (n == 1)
            return kind == 'f' ? "float" : kind == 'i' ? "int" : kind == 'u' ? "uint" : "bool";
        return std::string(kind == 'f' ? "vec" : kind == 'i' ? "ivec" : kind == 'u' ? "uvec" : "bvec") + std::to_string(n);
    }

    // source with its swizzle reduced to the components `mask` selects; kind f/i/u reinterprets the bits
    std::string Src(const Instr &in, const Operand &o, uint32_t mask, char kind = 'f')
    {
        const int n = MaskCount(mask);
        std::string e;
        if (o.type == OT_IMMEDIATE32)
        {
            std::vector<std::string> parts;
            for (int c = 0; c < 4; ++c)
                if (mask & (1u << c))
                {
                    const uint32_t bits = o.imm[o.comps == 4 ? c : 0];
                    parts.push_back(kind == 'f' ? FloatLit(bits) : kind == 'i' ? std::to_string((int32_t)bits) : Hex(bits));
                }
            if (n == 1)
                e = parts[0];
            else
            {
                e = VecType(n, kind) + "(";
                for (int i = 0; i < n; ++i)
                    e += (i ? ", " : "") + parts[i];
                e += ")";
            }
        }
        else
        {
            std::string sw;
            for (int c = 0; c < 4; ++c)
                if (mask & (1u << c))
                    sw += kComp[o.swz[c]];
            e = Reg(in, o) + "." + sw;
            if (kind == 'i')
                e = "floatBitsToInt(" + e + ")";
            else if (kind == 'u')
                e = "floatBitsToUint(" + e + ")";
        }
        if (o.abs)
            e = "abs(" + e + ")";
        if (o.neg)
            e = "(-" + e + ")";
        return e;
    }

    // first n swizzle components (dot products, sample coordinates)
    std::string SrcN(const Instr &in, const Operand &o, int n, char kind = 'f')
    {
        uint32_t mask = (1u << n) - 1;
        if (o.type == OT_IMMEDIATE32)
            return Src(in, o, mask, kind);
        std::string sw;
        for (int c = 0; c < n; ++c)
            sw += kComp[o.swz[c]];
        std::string e = Reg(in, o) + "." + sw;
        if (kind == 'i')
            e = "floatBitsToInt(" + e + ")";
        if (o.abs)
            e = "abs(" + e + ")";
        if (o.neg)
            e = "(-" + e + ")";
        return e;
    }

    void Line(const std::string &s) { out += std::string(4 * indent, ' ') + s + "\n"; }

    // dest = value (value already of the dest mask's width, kind = what it holds)
    void Assign(const Instr &in, const Operand &d, std::string value, char kind = 'f')
    {
        if (d.type == OT_NULL)
            return;
        const int n = MaskCount(d.mask);
        if (in.saturate && kind == 'f')
            value = "clamp(" + value + ", 0.0, 1.0)";
        if (kind == 'i')
            value = "intBitsToFloat(" + value + ")";
        else if (kind == 'u')
            value = "uintBitsToFloat(" + value + ")";
        std::string sw;
        for (int c = 0; c < 4; ++c)
            if (d.mask & (1u << c))
                sw += kComp[c];
        (void)n;
        Line(Reg(in, d) + "." + sw + " = " + value + ";");
    }

    // a scalar replicated to the dest mask
    std::string Splat(const std::string &scalar, int n, char kind = 'f') { return n == 1 ? scalar : VecType(n, kind) + "(" + scalar + ")"; }

    std::string Sampler(uint32_t t, bool compare) const { return std::string(vs ? "vs_s" : "s") + std::to_string(t) + (compare ? "_cmp" : ""); }

    int CoordSize(uint32_t t) const
    {
        auto it = resourceDim.find(t);
        const uint32_t d = it == resourceDim.end() ? 3 : it->second;
        return d == 6 || d == 5 ? 3 : 2;
    }

    // a sample result (vec4) with the resource swizzle, reduced to the dest mask
    std::string SampleResult(const std::string &v4, const Operand &res, uint32_t mask)
    {
        std::string sw;
        for (int c = 0; c < 4; ++c)
            if (mask & (1u << c))
                sw += kComp[res.swz[c]];
        return "(" + v4 + ")." + sw;
    }

    bool Emit(const Instr &in)
    {
        auto d = [&]() -> const Operand & { return in.ops[0]; };
        auto need = [&](size_t n) {
            if (in.ops.size() < n)
                return Fail("opcode " + std::to_string(in.op) + " has too few operands");
            return true;
        };
        const uint32_t m = in.ops.empty() ? 0xF : in.ops[0].mask;
        const int n = MaskCount(m);
        auto bin = [&](const char *opr, char kind = 'f') {
            if (!need(3))
                return false;
            Assign(in, d(), "(" + Src(in, in.ops[1], m, kind) + " " + opr + " " + Src(in, in.ops[2], m, kind) + ")", kind);
            return true;
        };
        auto fn1 = [&](const char *f) {
            if (!need(2))
                return false;
            Assign(in, d(), std::string(f) + "(" + Src(in, in.ops[1], m) + ")");
            return true;
        };
        auto fn2 = [&](const char *f, char kind = 'f') {
            if (!need(3))
                return false;
            Assign(in, d(), std::string(f) + "(" + Src(in, in.ops[1], m, kind) + ", " + Src(in, in.ops[2], m, kind) + ")", kind);
            return true;
        };
        auto cmp = [&](const char *f, char kind) {
            if (!need(3))
                return false;
            const std::string a = Src(in, in.ops[1], m, kind), b = Src(in, in.ops[2], m, kind);
            std::string v = n == 1 ? std::string("((") + a + ") " + f + " (" + b + ") ? 0xFFFFFFFFu : 0u)"
                                   : "(" + VecType(n, 'u') + "(" + (std::string(f) == "<" ? "lessThan" : std::string(f) == ">=" ? "greaterThanEqual" : std::string(f) == "==" ? "equal" : "notEqual") +
                                         "(" + a + ", " + b + ")) * 0xFFFFFFFFu)";
            Assign(in, d(), v, 'u');
            return true;
        };
        switch (in.op)
        {
        case OP_ADD: return bin("+");
        case OP_MUL: return bin("*");
        case OP_DIV: return bin("/");
        case OP_MAD:
            if (!need(4))
                return false;
            Assign(in, d(), "(" + Src(in, in.ops[1], m) + " * " + Src(in, in.ops[2], m) + " + " + Src(in, in.ops[3], m) + ")");
            return true;
        case OP_MIN: return fn2("min");
        case OP_MAX: return fn2("max");
        case OP_MOV:
            if (!need(2))
                return false;
            Assign(in, d(), Src(in, in.ops[1], m));
            return true;
        case OP_MOVC:
        {
            if (!need(4))
                return false;
            const std::string c = Src(in, in.ops[1], m, 'u');
            const std::string a = Src(in, in.ops[2], m), b = Src(in, in.ops[3], m);
            if (n == 1)
                Assign(in, d(), "((" + c + ") != 0u ? " + a + " : " + b + ")");
            else
                Assign(in, d(), "mix(" + b + ", " + a + ", notEqual(" + c + ", " + VecType(n, 'u') + "(0u)))");
            return true;
        }
        case OP_DP2:
        case OP_DP3:
        case OP_DP4:
        {
            if (!need(3))
                return false;
            const int k = in.op == OP_DP2 ? 2 : in.op == OP_DP3 ? 3 : 4;
            Assign(in, d(), Splat("dot(" + SrcN(in, in.ops[1], k) + ", " + SrcN(in, in.ops[2], k) + ")", n));
            return true;
        }
        case OP_EXP: return fn1("exp2");
        case OP_LOG: return fn1("log2");
        case OP_RSQ: return fn1("inversesqrt");
        case OP_SQRT: return fn1("sqrt");
        case OP_FRC: return fn1("fract");
        case OP_ROUND_NI: return fn1("floor");
        case OP_ROUND_PI: return fn1("ceil");
        case OP_ROUND_Z: return fn1("trunc");
        case OP_ROUND_NE: return fn1("roundEven");
        case OP_DERIV_RTX: return fn1("dFdx");
        case OP_DERIV_RTY: return fn1("dFdy");
        case OP_SINCOS:
        {
            if (!need(3))
                return false;
            if (in.ops[0].type != OT_NULL)
                Assign(in, in.ops[0], "sin(" + Src(in, in.ops[2], in.ops[0].mask) + ")");
            if (in.ops[1].type != OT_NULL)
                Assign(in, in.ops[1], "cos(" + Src(in, in.ops[2], in.ops[1].mask) + ")");
            return true;
        }
        case OP_LT: return cmp("<", 'f');
        case OP_GE: return cmp(">=", 'f');
        case OP_EQ: return cmp("==", 'f');
        case OP_NE: return cmp("!=", 'f');
        case OP_ILT: return cmp("<", 'i');
        case OP_IGE: return cmp(">=", 'i');
        case OP_IEQ: return cmp("==", 'i');
        case OP_INE: return cmp("!=", 'i');
        case OP_ULT: return cmp("<", 'u');
        case OP_UGE: return cmp(">=", 'u');
        case OP_AND: return bin("&", 'u');
        case OP_OR: return bin("|", 'u');
        case OP_XOR: return bin("^", 'u');
        case OP_IADD: return bin("+", 'i');
        case OP_IMUL:
            if (!need(4))
                return false;
            if (in.ops[1].type != OT_NULL)
                Assign(in, in.ops[1], "(" + Src(in, in.ops[2], in.ops[1].mask, 'i') + " * " + Src(in, in.ops[3], in.ops[1].mask, 'i') + ")", 'i');
            return true;
        case OP_ISHL: return bin("<<", 'i');
        case OP_ISHR: return bin(">>", 'i');
        case OP_USHR: return bin(">>", 'u');
        case OP_IMIN: return fn2("min", 'i');
        case OP_IMAX: return fn2("max", 'i');
        case OP_UMIN: return fn2("min", 'u');
        case OP_UMAX: return fn2("max", 'u');
        case OP_INEG:
            if (!need(2))
                return false;
            Assign(in, d(), "(-" + Src(in, in.ops[1], m, 'i') + ")", 'i');
            return true;
        case OP_NOT:
            if (!need(2))
                return false;
            Assign(in, d(), "(~" + Src(in, in.ops[1], m, 'u') + ")", 'u');
            return true;
        case OP_IMAD:
            if (!need(4))
                return false;
            Assign(in, d(), "(" + Src(in, in.ops[1], m, 'i') + " * " + Src(in, in.ops[2], m, 'i') + " + " + Src(in, in.ops[3], m, 'i') + ")", 'i');
            return true;
        case OP_FTOI:
            if (!need(2))
                return false;
            Assign(in, d(), VecType(n, 'i') + "(" + Src(in, in.ops[1], m) + ")", 'i');
            return true;
        case OP_FTOU:
            if (!need(2))
                return false;
            Assign(in, d(), VecType(n, 'u') + "(" + Src(in, in.ops[1], m) + ")", 'u');
            return true;
        case OP_ITOF:
            if (!need(2))
                return false;
            Assign(in, d(), VecType(n, 'f') + "(" + Src(in, in.ops[1], m, 'i') + ")");
            return true;
        case OP_UTOF:
            if (!need(2))
                return false;
            Assign(in, d(), VecType(n, 'f') + "(" + Src(in, in.ops[1], m, 'u') + ")");
            return true;
        case OP_IF:
            if (!need(1))
                return false;
            Line(std::string("if (") + Src(in, in.ops[0], 1, 'u') + (in.testNonZero ? " != 0u) {" : " == 0u) {"));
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
        case OP_DISCARD:
            if (!need(1))
                return false;
            Line(std::string("if (") + Src(in, in.ops[0], 1, 'u') + (in.testNonZero ? " != 0u" : " == 0u") + ") discard;");
            return true;
        case OP_RET:
            Line("return;");
            return true;
        case OP_LOOP:
            Line("for (;;) {");
            ++indent;
            return true;
        case OP_ENDLOOP:
            --indent;
            Line("}");
            return true;
        case OP_BREAK:
            Line("break;");
            return true;
        case OP_CONTINUE:
            Line("continue;");
            return true;
        case OP_BREAKC:
        case OP_CONTINUEC_:
            if (!need(1))
                return false;
            Line(std::string("if (") + Src(in, in.ops[0], 1, 'u') + (in.testNonZero ? " != 0u) " : " == 0u) ") +
                 (in.op == OP_BREAKC ? "break;" : "continue;"));
            return true;
        case OP_LD:
        case OP_LD_MS:
        {
            if (!need(in.op == OP_LD_MS ? 4 : 3))
                return false;
            const Operand &addr = in.ops[1], &res = in.ops[2];
            const uint32_t t = res.idx[0].imm;
            const int cs = CoordSize(t);
            const std::string c = SrcN(in, addr, cs, 'i');
            std::string v;
            if (in.op == OP_LD_MS)
                v = "texelFetch(" + Sampler(t, false) + ", " + c + ", " + Src(in, in.ops[3], 1, 'i') + ")";
            else
            {
                const std::string lod = "floatBitsToInt(" + Reg(in, addr) + ")." + std::string(1, kComp[addr.swz[3]]);
                v = "texelFetch(" + Sampler(t, false) + ", " + c + ", " + (addr.type == OT_IMMEDIATE32 ? std::to_string((int32_t)addr.imm[3]) : lod) + ")";
            }
            Assign(in, d(), SampleResult(v, res, m));
            return true;
        }
        case OP_NOP:
            return true;
        case OP_SAMPLE:
        case OP_SAMPLE_L:
        case OP_SAMPLE_B:
        case OP_SAMPLE_D:
        case OP_SAMPLE_C:
        case OP_SAMPLE_C_LZ:
        {
            if (!need(4))
                return false;
            const Operand &coord = in.ops[1], &res = in.ops[2], &smp = in.ops[3];
            const uint32_t t = res.idx[0].imm;
            const int cs = CoordSize(t);
            const std::string c = SrcN(in, coord, cs);
            const bool compare = in.op == OP_SAMPLE_C || in.op == OP_SAMPLE_C_LZ;
            if (compare)
            {
                if (!need(5))
                    return false;
                if (t < 16)
                    info.compareMask |= (uint16_t)(1u << t);
                const std::string ref = Src(in, in.ops[4], 1);
                std::string v = in.op == OP_SAMPLE_C_LZ && false ? "" : "";
                // shadow samplers: texture(sampler2DShadow, vec3(coord, ref)); _lz reads level 0
                if (in.op == OP_SAMPLE_C_LZ)
                    v = "textureLod(" + Sampler(t, true) + ", vec3(" + c + ", " + ref + "), 0.0)";
                else if (vs)
                    v = "textureLod(" + Sampler(t, true) + ", vec3(" + c + ", " + ref + "), 0.0)";
                else
                    v = "texture(" + Sampler(t, true) + ", vec3(" + c + ", " + ref + "))";
                Assign(in, d(), Splat(v, n));
                (void)smp;
                return true;
            }
            std::string v;
            if (in.op == OP_SAMPLE)
                v = vs ? "textureLod(" + Sampler(t, false) + ", " + c + ", 0.0)" : "texture(" + Sampler(t, false) + ", " + c + ")";
            else if (in.op == OP_SAMPLE_L)
            {
                if (!need(5))
                    return false;
                v = "textureLod(" + Sampler(t, false) + ", " + c + ", " + Src(in, in.ops[4], 1) + ")";
            }
            else if (in.op == OP_SAMPLE_B)
            {
                if (!need(5))
                    return false;
                v = vs ? "textureLod(" + Sampler(t, false) + ", " + c + ", " + Src(in, in.ops[4], 1) + ")"
                       : "texture(" + Sampler(t, false) + ", " + c + ", " + Src(in, in.ops[4], 1) + ")";
            }
            else
            {
                if (!need(6))
                    return false;
                v = "textureGrad(" + Sampler(t, false) + ", " + c + ", " + SrcN(in, in.ops[4], cs) + ", " + SrcN(in, in.ops[5], cs) + ")";
            }
            Assign(in, d(), SampleResult(v, res, m));
            (void)smp;
            return true;
        }
        default:
            return Fail("opcode " + std::to_string(in.op) + " is not supported");
        }
    }

    bool EmitGLSL()
    {
        const bool vk = lang == ShaderLanguage::GLSL_Vulkan;
        // constant buffers into the stage's register block
        const uint32_t limit = vs ? 256 : 224;
        uint32_t next = 0;
        for (int k = 0; k < 4; ++k)
        {
            if (!info.cbSize[k])
                continue;
            if (!fixedBase)
                info.cbBase[k] = (uint16_t)next;
            next = std::max<uint32_t>(next, info.cbBase[k] + info.cbSize[k]);
        }
        if (next > limit)
            return Fail("constant buffers need " + std::to_string(next) + " registers (the stage has " + std::to_string(limit) + ")");
        info.maxConstant = next;
        out += vk ? "#version 450\n" : "#version 330 core\n";
        if (vk)
            out += std::string("layout(set = 0, binding = ") + (vs ? "0" : "1") + ", std140) ";
        else
            out += "layout(std140) ";
        out += vs ? "uniform VS { vec4 c[256]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_vs[4]; } vsc;\n"
                  : "uniform PS { vec4 c[224]; ivec4 i[16]; uvec4 b[4]; vec4 rhi_ps[4]; } psc;\n";
        // samplers: each texture once, plus a shadow sampler for the textures read with a comparison
        std::set<uint32_t> plain, shadow;
        for (const Instr &in : code)
            if (((in.op >= OP_SAMPLE && in.op <= OP_SAMPLE_B) || in.op == OP_LD || in.op == OP_LD_MS) && in.ops.size() > 2)
                ((in.op == OP_SAMPLE_C || in.op == OP_SAMPLE_C_LZ) ? shadow : plain).insert(in.ops[2].idx[0].imm);
        auto declSampler = [&](uint32_t t, bool cmp) {
            if (t >= 16)
                return Fail("texture slot " + std::to_string(t));
            const uint32_t dim = resourceDim.count(t) ? resourceDim[t] : 3;
            const char *type = cmp ? (dim == 6 ? "samplerCubeShadow" : "sampler2DShadow")
                                   : dim == 6 ? "samplerCube" : dim == 5 ? "sampler3D" : dim == 4 ? "sampler2DMS" : "sampler2D";
            const uint32_t binding = (vs ? RHI_BINDING_VS_SAMPLER0 : RHI_BINDING_PS_SAMPLER0) + t;
            if (vk)
                out += "layout(set = 0, binding = " + std::to_string(binding) + ") ";
            out += std::string("uniform ") + type + " " + Sampler(t, cmp) + ";\n";
            return true;
        };
        for (uint32_t t : plain)
            if (!declSampler(t, false))
                return false;
        for (uint32_t t : shadow)
        {
            if (plain.count(t))
                return Fail("texture t" + std::to_string(t) + " is read both with and without a comparison");
            if (!declSampler(t, true))
                return false;
        }
        if (!icb.empty())
        {
            out += "const vec4 icb[" + std::to_string(icb.size() / 4) + "] = vec4[](";
            for (size_t i = 0; i + 3 < icb.size(); i += 4)
            {
                out += i ? ", " : "";
                out += "vec4(";
                for (int c = 0; c < 4; ++c)
                    out += (c ? ", " : "") + FloatLit(icb[i + c]);
                out += ")";
            }
            out += ");\n";
        }
        // stage interface
        if (vs)
        {
            for (const DxsoSemantic &s : info.inputs)
                out += "layout(location = " + std::to_string(s.reg) + ") in vec4 in_v" + std::to_string(s.reg) + ";\n";
            for (const DxsoSemantic &s : info.outputs)
            {
                if (s.usage == DxsoUsage::Position && s.index == 0)
                    continue;
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                out += (vk ? "layout(location = " + std::to_string(loc) + ") " : std::string()) + "out vec4 vary" + std::to_string(loc) + ";\n";
            }
        }
        else
        {
            for (const DxsoSemantic &s : info.inputs)
            {
                const uint32_t loc = DxsoVaryingLocation(s.usage, s.index);
                const uint32_t interp = inputInterp[s.reg];
                std::string q = interp == 1 ? "flat " : interp == 3 ? "centroid " : interp == 4 ? "noperspective " : "";
                out += (vk ? "layout(location = " + std::to_string(loc) + ") " : std::string()) + q + "in vec4 vary" + std::to_string(loc) + ";\n";
            }
            for (int i = 0; i < 8; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "layout(location = " + std::to_string(i) + ") out vec4 out_color" + std::to_string(i) + ";\n";
            out += "bool rhi_alpha_test(float a) { int f = int(psc.rhi_ps[0].x); float r = psc.rhi_ps[0].y;\n"
                   "    return f == 0 || f == 8 || (f == 2 && a < r) || (f == 3 && a == r) || (f == 4 && a <= r) || (f == 5 && a > r) ||"
                   " (f == 6 && a != r) || (f == 7 && a >= r); }\n";
        }
        // registers live at module scope so the program body (a function: `ret` returns from it) and main share them
        for (uint32_t r = 0; r < tempCount; ++r)
            out += "vec4 r" + std::to_string(r) + " = vec4(0.0);\n";
        for (const auto &kv : indexableTemps)
            out += "vec4 x" + std::to_string(kv.first) + "[" + std::to_string(kv.second) + "];\n";
        std::string mainInit;
        std::swap(out, mainInit); // collect main's register setup separately, then put it back in order below
        for (uint32_t v : inputs)
        {
            if (!vs && inputSiv.count(v) && inputSiv[v] == 1)
                continue;
            const DxsoSemantic *sem = nullptr;
            for (const DxsoSemantic &s : info.inputs)
                if (s.reg == v)
                    sem = &s;
            const Signature *sig = nullptr;
            for (const Signature &s : isgn)
                if (s.reg == v)
                    sig = &s;
            std::string value;
            if (!vs && sem)
            {
                out += "    vec4 v" + std::to_string(v) + " = vec4(0.0);\n";
                for (const DxsoSemantic &s : info.inputs)
                    if (s.reg == v)
                    {
                        std::string sw;
                        for (int c = 0; c < 4; ++c)
                            if (s.mask & (1u << c))
                                sw += kComp[c];
                        if (sw.empty())
                            sw = "xyzw";
                        out += "    v" + std::to_string(v) + "." + sw + " = vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + "." + sw + ";\n";
                    }
                continue;
            }
            if (!sem)
                value = "vec4(0.0)";
            else if (vs)
                value = sig && sig->compType == 1 ? "uintBitsToFloat(uvec4(in_v" + std::to_string(v) + "))"
                        : sig && sig->compType == 2 ? "intBitsToFloat(ivec4(in_v" + std::to_string(v) + "))"
                                                    : "in_v" + std::to_string(v);
            else
                value = "vary" + std::to_string(DxsoVaryingLocation(sem->usage, sem->index));
            out += "    vec4 v" + std::to_string(v) + " = " + value + ";\n";
        }
        if (vs)
        {
            std::set<uint32_t> declared;
            for (const DxsoSemantic &s : info.outputs)
                if (declared.insert(s.reg).second)
                    out += "    vec4 o" + std::to_string(s.reg) + " = vec4(0.0);\n";
        }
        else
        {
            for (int i = 0; i < 8; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "    vec4 o" + std::to_string(i) + " = vec4(0.0);\n";
            if (info.writesDepth || usesDepthOut)
                out += "    vec4 oDepthV = vec4(gl_FragCoord.z);\n";
        }
        // `out` holds the input / output register setup; declare those registers at module scope
        std::string setup;
        std::swap(out, setup);
        out = mainInit;
        std::string globals, assigns;
        for (size_t pos = 0; pos < setup.size();)
        {
            size_t e = setup.find('\n', pos);
            std::string line = setup.substr(pos, e - pos);
            pos = e + 1;
            if (line.rfind("    vec4 ", 0) == 0)
            {
                const size_t eq = line.find(" = ");
                globals += line.substr(4, eq - 4) + ";\n";
                assigns += "    " + line.substr(9) + "\n";
            }
            else
                assigns += line + "\n";
        }
        out += globals;
        out += "void rhi_body() {\n";
        indent = 1;
        for (const Instr &in : code)
            if (!Emit(in))
                return false;
        if (!error.empty())
            return false;
        out += "}\n";
        out += "void main() {\n" + assigns + "    rhi_body();\n";
        if (vs)
        {
            std::string pos = "vec4(0.0)";
            for (const DxsoSemantic &s : info.outputs)
            {
                const std::string reg = "o" + std::to_string(s.reg);
                if (s.usage == DxsoUsage::Position && s.index == 0)
                {
                    pos = reg;
                    continue;
                }
                out += "    vary" + std::to_string(DxsoVaryingLocation(s.usage, s.index)) + " = " + reg + ";\n";
            }
            out += "    gl_PointSize = 1.0;\n";
            out += "    gl_Position = " + pos + ";\n";
            if (!vk)
                out += "    gl_Position.y = -gl_Position.y;\n#ifdef RHI_GL_DEPTH_REMAP\n    gl_Position.z = 2.0 * gl_Position.z - gl_Position.w;\n#endif\n";
        }
        else
        {
            if (info.colorOutputs & 1)
                out += "    if (!rhi_alpha_test(o0.a)) discard;\n";
            for (int i = 0; i < 8; ++i)
                if (info.colorOutputs & (1 << i))
                    out += "    out_color" + std::to_string(i) + " = o" + std::to_string(i) + ";\n";
            if (info.writesDepth || usesDepthOut)
                out += "    gl_FragDepth = oDepthV.x;\n";
        }
        out += "}\n";
        return true;
    }

    bool fixedBase = false;
};
} // namespace

Shader CreateDxbcShader(Device &device, const void *data, size_t size, const char *debugName, std::string &error,
                        DxbcShaderInfo *infoOut)
{
    const auto language = device.Caps().shaderLanguage;
    std::string source;
    DxbcShaderInfo info;
    error.clear();
    if (!DxbcTranslate(data, size, language, &source, &info, &error))
        return {};
    ShaderDesc desc{info.stage, language, source.c_str(), source.size() + 1, "main"};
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
    if (infoOut)
        *infoOut = info;
    return device.CreateShader(desc);
}

bool IsDxbc(const void *data, size_t size)
{
    return data && size >= 4 && !memcmp(data, "DXBC", 4);
}

bool DxbcReflect(const void *data, size_t size, DxbcShaderInfo *info, std::string *error)
{
    DxbcShaderInfo local;
    Translator t{ static_cast<const uint8_t *>(data), size, ShaderLanguage::GLSL_Vulkan, local };
    const bool ok = t.Parse();
    if (!ok && error)
        *error = t.error;
    if (ok && info)
        *info = local;
    return ok;
}

bool DxbcTranslate(const void *data, size_t size, ShaderLanguage language, std::string *source, DxbcShaderInfo *info,
                   std::string *error, const uint16_t *cbBase)
{
    if (language != ShaderLanguage::GLSL_Vulkan && language != ShaderLanguage::GLSL_GL330)
    {
        if (error)
            *error = "the DXBC translator emits GLSL only";
        return false;
    }
    DxbcShaderInfo local;
    Translator t{ static_cast<const uint8_t *>(data), size, language, local };
    if (cbBase)
    {
        memcpy(local.cbBase, cbBase, sizeof(local.cbBase));
        t.fixedBase = true;
    }
    const bool ok = t.Parse() && t.EmitGLSL();
    if (!ok)
    {
        if (error)
            *error = t.error.empty() ? "translation failed" : t.error;
        return false;
    }
    if (source)
        *source = t.out;
    if (info)
        *info = local;
    return true;
}

} // namespace rhi
