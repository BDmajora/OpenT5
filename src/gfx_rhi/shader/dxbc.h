// dxbc.h - Direct3D 10/11 shader bytecode ("DXBC", shader model 4.0) to the RHI's shading languages.
//
// Black Ops II zones carry their materials' shaders as DXBC vs_4_0 / ps_4_0 programs. This translates them into the
// same resource layout the Direct3D 9 translator (dxso.h) uses, so the renderer draws them through the same path:
//   - constant buffers are flattened into the stage's constant block: buffer slot k register r -> c[cbBase[k] + r]
//     (cbBase is chosen from the shader's own reflection unless the caller fixes it);
//   - texture t# and sampler s# pair up as the combined sampler s# at the D3D9 sampler binding; comparison samplers
//     (sample_c*) are declared as shadow samplers and reported in compareMask;
//   - vertex inputs and the varyings between stages are located by semantic (DxsoVaryingLocation), as for DXSO;
//   - registers are typeless 32-bit values (vec4 holding the bits); integer instructions reinterpret them.
// Direct3D 10 conventions are kept: no half-pixel offset, pixel centres at .5 (gl_FragCoord as it is).
#pragma once

#include "dxso.h"

#include <stdint.h>
#include <string>
#include <vector>

namespace rhi
{

struct DxbcVariable
{
    std::string name; // HLSL name from the reflection data (RDEF), e.g. "viewProjectionMatrix"
    uint8_t buffer;   // constant buffer slot (cb#)
    uint16_t offset;  // bytes into the buffer
    uint16_t size;    // bytes
};

struct DxbcResource
{
    std::string name; // e.g. "colorMapSampler"
    uint8_t type;     // 0 constant buffer, 2 texture, 3 sampler
    uint8_t slot;     // bind point
    uint8_t dimension;
};

struct DxbcShaderInfo : DxsoShaderInfo
{
    uint16_t cbSize[4] = {};    // registers (16 bytes) each constant buffer slot declares
    uint16_t cbBase[4] = {};    // where the translation placed each buffer in c[]
    std::vector<DxbcVariable> variables;
    std::vector<DxbcResource> resources;
    uint16_t compareMask = 0;   // samplers used with sample_c / sample_c_lz
    uint32_t instructionCount = 0;
};

// Reflection only (signatures, RDEF, declarations).
bool DxbcReflect(const void *data, size_t size, DxbcShaderInfo *info, std::string *error);

// Translates. cbBase: fixed constant-buffer placement (null: packed in slot order from the reflected sizes).
bool DxbcTranslate(const void *data, size_t size, ShaderLanguage language, std::string *source, DxbcShaderInfo *info,
                   std::string *error, const uint16_t *cbBase = nullptr);

// Translates for the device's shading language and creates the backend shader (as CreateDxsoShader does).
Shader CreateDxbcShader(Device &device, const void *data, size_t size, const char *debugName, std::string &error,
                        DxbcShaderInfo *info = nullptr);

// True when the program starts with the DXBC container tag.
bool IsDxbc(const void *data, size_t size);

} // namespace rhi
