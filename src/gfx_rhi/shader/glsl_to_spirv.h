// glsl_to_spirv.h - GLSL (Vulkan dialect) to SPIR-V, through glslang.
#pragma once
#include "../rhi.h"
#include <vector>

namespace rhi
{
// The instance version the shader will run on. SPIR-V newer than the instance allows is invalid there.
enum class SpirvTarget : uint8_t { Vulkan10, Vulkan11 };

bool CompileGLSLToSPIRV(ShaderStage stage, const char *source, const char *debugName, std::vector<uint32_t> *out,
                       const char *cacheDirectory = nullptr, SpirvTarget target = SpirvTarget::Vulkan11);
}
