// dxso.h - Direct3D 9 shader bytecode (SM 2.0 / 2.x / 3.0, "DXSO") to the RHI's shading languages.
//
// The zones store every material's vertex and pixel shaders as D3D9 bytecode only, so every backend needs this:
// GLSL for Vulkan (then SPIR-V through glslang) and for OpenGL 3.3, MSL for Metal.
// All outputs follow the resource layout fixed in rhi.h (constant blocks at bindings 0/1, samplers from 2) and
// D3D9 semantics, so a translated shader behaves like the original on the original hardware:
//   - local `def` constants take precedence over uploaded ones (relative addressing reads the uploaded array);
//   - rsq / log / pow / nrm follow D3D9's input handling (absolute values, rsq(0) = +inf, nrm(0) = 0);
//   - vPos has integer pixel centres; the vertex epilogue applies D3D9's half-pixel offset (rhi_vs[0].xy);
//   - fixed-function alpha test runs in the pixel epilogue (rhi_ps[0] = function, reference).
#pragma once

#include "../rhi.h"

#include <stdint.h>
#include <string>
#include <vector>

namespace rhi
{

enum class DxsoUsage : uint8_t
{
    Position = 0, BlendWeight, BlendIndices, Normal, PSize, TexCoord, Tangent, Binormal, TessFactor, PositionT,
    Color, Fog, Depth, Sample
};

struct DxsoSemantic
{
    uint8_t reg;      // v# (vertex input / pixel input) or o# (vertex output)
    DxsoUsage usage;
    uint8_t index;    // usage index (TEXCOORD3 -> 3)
    uint8_t mask;     // components declared
    bool centroid;
};

enum class DxsoSamplerType : uint8_t { Unknown, Tex2D, Cube, Volume };

struct DxsoShaderInfo
{
    ShaderStage stage = ShaderStage::Vertex;
    uint8_t major = 0, minor = 0;
    std::vector<DxsoSemantic> inputs;    // VS: vertex attributes (location = v#); PS: interpolated inputs
    std::vector<DxsoSemantic> outputs;   // VS only
    DxsoSamplerType samplers[16] = {};   // by sampler register
    bool writesDepth = false;
    uint8_t colorOutputs = 0;            // PS: oC# bit mask
    bool usesRelativeConstants = false;
    uint32_t maxConstant = 0;            // highest c# read + 1
    // PS: the bytecode carries the DXSO_COMMENT_SCALED_OUTPUT comment (World at War pixel shaders, which write
    // display-range colour where the engine's write its pre-exposed HDR scene value): oC0.rgb is multiplied by
    // rhi_ps[2].x (Gfx_SetScaledOutputFactor)
    bool scaledOutput = false;
};

// The first token of a comment block that asks for DxsoShaderInfo::scaledOutput ('T4OS').
constexpr uint32_t DXSO_COMMENT_SCALED_OUTPUT = 0x534F3454;

// Location of an interpolated value between stages, from its semantic (both stages compute it the same way).
uint32_t DxsoVaryingLocation(DxsoUsage usage, uint32_t index);
const char *DxsoUsageName(DxsoUsage usage);

// Parses and translates. On failure returns false and sets *error. `info` may be null.
// depthCompare: sampler registers bound to a depth texture that Direct3D 9 samples with a comparison (hardware shadow
// maps: D24S8, D16, ...). Those are declared as shadow samplers and return the filtered result of coord.z <= depth.
bool DxsoTranslate(const uint32_t *tokens, size_t tokenCount, ShaderLanguage language, std::string *source,
                   DxsoShaderInfo *info, std::string *error, uint16_t depthCompare = 0);

// Just the declarations (for the D3D9 front end's vertex-declaration matching), without generating code.
bool DxsoReflect(const uint32_t *tokens, size_t tokenCount, DxsoShaderInfo *info, std::string *error);

Shader CreateDxsoShader(Device &device, const uint32_t *tokens, size_t tokenCount,
                        DxsoShaderInfo &info, const char *debugName, std::string &error, uint16_t depthCompare = 0);

// Byte length of a bytecode stream from its version token to its end token (0 when it is not one).
size_t DxsoByteLength(const uint32_t *tokens, size_t maxTokens);

} // namespace rhi
