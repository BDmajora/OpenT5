// Checks that translated shaders fit SDL GPU's 4 KiB uniform slots and its Vulkan 1.0 instance. Needs no GPU, and
// does not depend on a driver enforcing descriptor bounds (lavapipe does not, NVIDIA does).
#include <gfx_rhi/shader/dxso.h>
#include <gfx_rhi/shader/glsl_to_spirv.h>

#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>
#include <spirv-tools/libspirv.h>
#include <spirv/unified1/spirv.h>

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <string>

using namespace rhi;

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        std::exit(1);
    }
}

// vs_3_0: dcl_position v0; dcl_position o0; if b0; mov o0, v0; else; mov o0, c255; endif; rep i0; mov o0, v0; endrep
constexpr uint32_t vertexTokens[] = {
    0xFFFE0300, 0x0200001F, 0x80000000, 0x900F0000, 0x0200001F, 0x80000000, 0xE00F0000,
    0x01000028, 0xE0E40800, 0x02000001, 0xE00F0000, 0x90E40000, 0x0000002A,
    0x02000001, 0xE00F0000, 0xA0E400FF, 0x0000002B,
    0x01000026, 0xF0E40000, 0x02000001, 0xE00F0000, 0x90E40000, 0x00000027, 0x0000FFFF,
};
// ps_3_0: mov oC0, c0
constexpr uint32_t pixelTokens[] = {0xFFFF0300, 0x02000001, 0x800F0800, 0xA0E40000, 0x0000FFFF};
// ps_3_0: dcl_2d s3; texld oC0, c0, s3
constexpr uint32_t sampledTokens[] = {
    0xFFFF0300, 0x0200001F, 0x90000000, 0xA00F0803, 0x03000042, 0x800F0800, 0xA0E40000, 0xA0E40803, 0x0000FFFF,
};
// ps_3_0: declare sparse samplers in descending order and add a sample from each.
constexpr uint32_t sparsePixelTokens[] = {
    0xFFFF0300, 0x0200001F, 0xA0000000, 0xA00F080C, 0x0200001F, 0x90000000, 0xA00F0807,
    0x0200001F, 0x98000000, 0xA00F0803, 0x03000042, 0x800F0000, 0xA0E40000, 0xA0E40803,
    0x03000042, 0x800F0001, 0xA0E40000, 0xA0E40807, 0x03000042, 0x800F0002, 0xA0E40000, 0xA0E4080C,
    0x03000002, 0x800F0000, 0x80E40000, 0x80E40001, 0x03000002, 0x800F0800, 0x80E40000, 0x80E40002, 0x0000FFFF,
};
// vs_3_0: dcl_position o0; dcl_2d s3; texldl o0, c0, s3
constexpr uint32_t sampledVertexTokens[] = {
    0xFFFE0300, 0x0200001F, 0x80000000, 0xE00F0000, 0x0200001F, 0x90000000, 0xA00F0803,
    0x0300005F, 0xE00F0000, 0xA0E40000, 0xA0E40803, 0x0000FFFF,
};

template <size_t N> static std::string Translate(const uint32_t (&tokens)[N], ShaderLanguage language)
{
    std::string source, error;
    const bool ok = DxsoTranslate(tokens, N, language, &source, nullptr, &error);
    if (!ok)
        std::fprintf(stderr, "%s\n", error.c_str());
    Check(ok, "translate the synthetic shader");
    return source;
}

// Uniform block size by (set, binding), read from the module: struct member offsets plus the last member's array.
static std::map<std::pair<uint32_t, uint32_t>, uint32_t> BlockSizes(const std::vector<uint32_t> &words)
{
    std::map<uint32_t, uint32_t> set, binding, stride, pointee, constants, variables;
    std::map<uint32_t, std::pair<uint32_t, uint32_t>> arrays; // element count constant
    std::map<uint32_t, std::vector<uint32_t>> structs, offsets;
    for (size_t at = 5; at < words.size() && words[at] >> 16; at += words[at] >> 16)
    {
        const uint32_t *w = &words[at];
        switch (w[0] & 0xFFFF)
        {
        case 71: // OpDecorate
            if (w[2] == 34) set[w[1]] = w[3];
            if (w[2] == 33) binding[w[1]] = w[3];
            if (w[2] == 6) stride[w[1]] = w[3];
            break;
        case 72: // OpMemberDecorate
            if (w[3] == 35)
            {
                auto &list = offsets[w[1]];
                if (list.size() <= w[2])
                    list.resize(w[2] + 1);
                list[w[2]] = w[4];
            }
            break;
        case 28: arrays[w[1]] = {w[2], w[3]}; break;
        case 30: structs[w[1]].assign(w + 2, w + (w[0] >> 16)); break;
        case 32: if (w[2] == 2) pointee[w[1]] = w[3]; break; // Uniform storage class
        case 43: constants[w[2]] = w[3]; break;
        case 59: if (w[3] == 2) variables[w[2]] = w[1]; break;
        }
    }
    std::map<std::pair<uint32_t, uint32_t>, uint32_t> sizes;
    for (const auto &[id, pointer] : variables)
    {
        const uint32_t type = pointee.at(pointer), last = structs.at(type).back();
        sizes[{set.at(id), binding.at(id)}] = offsets.at(type).back() + stride.at(last) * constants.at(arrays.at(last).second);
    }
    return sizes;
}

using SamplerBindings = std::map<std::pair<uint32_t, uint32_t>, SpvDim>;

static SamplerBindings SampledBindings(const std::vector<uint32_t> &words)
{
    std::map<uint32_t, uint32_t> sets, bindings, variables, pointers, sampledImages;
    std::map<uint32_t, SpvDim> dimensions;
    for (size_t at = 5; at < words.size(); at += words[at] >> 16)
    {
        const auto *instruction = &words[at];
        switch (instruction[0] & 0xffff)
        {
        case SpvOpDecorate:
            if (instruction[2] == SpvDecorationDescriptorSet)
                sets[instruction[1]] = instruction[3];
            if (instruction[2] == SpvDecorationBinding)
                bindings[instruction[1]] = instruction[3];
            break;
        case SpvOpTypeImage:
            dimensions[instruction[1]] = static_cast<SpvDim>(instruction[3]);
            break;
        case SpvOpTypeSampledImage:
            sampledImages[instruction[1]] = instruction[2];
            break;
        case SpvOpTypePointer:
            if (instruction[2] == SpvStorageClassUniformConstant)
                pointers[instruction[1]] = instruction[3];
            break;
        case SpvOpVariable:
            if (instruction[3] == SpvStorageClassUniformConstant)
                variables[instruction[2]] = instruction[1];
            break;
        }
    }
    SamplerBindings result;
    for (const auto &[variable, pointer] : variables)
        result.emplace(std::pair{sets.at(variable), bindings.at(variable)},
                       dimensions.at(sampledImages.at(pointers.at(pointer))));
    Check(result.size() == variables.size(), "give each sampler a unique binding");
    return result;
}

static std::vector<uint32_t> Compile(ShaderStage stage, const std::string &source, SpirvTarget target)
{
    std::vector<uint32_t> words;
    Check(CompileGLSLToSPIRV(stage, source.c_str(), "sdlgpu_layout_test", &words, nullptr, target) && words.size() > 5,
          "compile the translated GLSL");
    const bool old = target == SpirvTarget::Vulkan10;
    Check(words[1] == (old ? 0x00010000u : 0x00010300u), "emit the SPIR-V version the target allows");
    const auto context = spvContextCreate(old ? SPV_ENV_VULKAN_1_0 : SPV_ENV_VULKAN_1_1);
    const bool valid = spvValidateBinary(context, words.data(), words.size(), nullptr) == SPV_SUCCESS;
    spvContextDestroy(context);
    Check(valid, "validate the module for its target environment");
    return words;
}

int main()
{
    using Sizes = std::map<std::pair<uint32_t, uint32_t>, uint32_t>;
    const auto vs = Compile(ShaderStage::Vertex, Translate(vertexTokens, ShaderLanguage::GLSL_SDLGPU), SpirvTarget::Vulkan10);
    const auto ps = Compile(ShaderStage::Pixel, Translate(pixelTokens, ShaderLanguage::GLSL_SDLGPU), SpirvTarget::Vulkan10);
    Check(BlockSizes(vs) == Sizes{{{1, 0}, RHI_SDLGPU_UNIFORM_BYTES},
                                  {{1, 1}, RHI_VS_CONSTANT_BYTES - RHI_SDLGPU_UNIFORM_BYTES}},
          "split the vertex constants across two SDL GPU slots");
    Check(BlockSizes(ps) == Sizes{{{3, 0}, RHI_PS_CONSTANT_BYTES}} && RHI_PS_CONSTANT_BYTES <= RHI_SDLGPU_UNIFORM_BYTES,
          "keep the pixel constants in one SDL GPU slot");

    const auto direct = Compile(ShaderStage::Vertex, Translate(vertexTokens, ShaderLanguage::GLSL_Vulkan), SpirvTarget::Vulkan11);
    Check(BlockSizes(direct) == Sizes{{{0, RHI_BINDING_VS_CONSTANTS}, RHI_VS_CONSTANT_BYTES}},
          "keep one vertex block on the direct Vulkan backend");

    const auto sparsePixel = Compile(ShaderStage::Pixel, Translate(sparsePixelTokens, ShaderLanguage::GLSL_SDLGPU),
                                    SpirvTarget::Vulkan10);
    Check(SampledBindings(sparsePixel) == SamplerBindings{{{2, 0}, SpvDimCube}, {{2, 1}, SpvDim2D}, {{2, 2}, SpvDim3D}},
          "pack sparse SDL fragment samplers by register while retaining their texture dimensions");
    const auto sparseDirect = Compile(ShaderStage::Pixel, Translate(sparsePixelTokens, ShaderLanguage::GLSL_Vulkan),
                                     SpirvTarget::Vulkan11);
    Check(SampledBindings(sparseDirect) == SamplerBindings{{{0, RHI_BINDING_PS_SAMPLER0 + 3}, SpvDimCube},
          {{0, RHI_BINDING_PS_SAMPLER0 + 7}, SpvDim2D}, {{0, RHI_BINDING_PS_SAMPLER0 + 12}, SpvDim3D}},
          "retain sparse native Vulkan fragment bindings");
    const auto sampledVertex = Compile(ShaderStage::Vertex, Translate(sampledVertexTokens, ShaderLanguage::GLSL_SDLGPU),
                                       SpirvTarget::Vulkan10);
    Check(SampledBindings(sampledVertex) == SamplerBindings{{{0, 0}, SpvDim2D}},
          "pack SDL vertex samplers in the vertex descriptor set");

    const auto msl = Translate(vertexTokens, ShaderLanguage::MSL_SDLGPU);
    Check(msl.find("constant VSExtra &vsx [[buffer(1)]]") != std::string::npos && msl.find("vsc.b[") == std::string::npos &&
              msl.find("vsc.i[") == std::string::npos && msl.find("vsc.rhi_vs") == std::string::npos,
          "bind the second MSL constant buffer");
    std::puts("PASS: SDL GPU shader layout");
}
