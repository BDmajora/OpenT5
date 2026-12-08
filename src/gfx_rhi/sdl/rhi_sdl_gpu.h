#pragma once

#include "../rhi.h"

namespace rhi
{

// Selects the SDL Metal driver (or Vulkan, for the RHI_TEST_SDLGPU_VULKAN test route) matching desc.backend.
Device *CreateSDLGPUDevice(const DeviceDesc &desc);

} // namespace rhi
