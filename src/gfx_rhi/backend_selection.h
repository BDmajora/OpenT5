#pragma once

#include "rhi.h"

#include <optional>
#include <string_view>

namespace rhi
{

struct BackendSelection
{
    Backend preferred = Backend::Vulkan;
    bool allowFallback = true;
};

// Accepts "auto" or a BackendName, with an optional LF or CRLF line ending.
// A recognized explicit backend stays explicit even when this build cannot create it.
bool ParseBackendSelection(std::string_view key, BackendSelection &selection);

struct GraphicsBackendOption
{
    const char *label;
    std::optional<Backend> backend;

    const char *Key() const { return backend ? BackendName(*backend) : "auto"; }
    bool Available() const { return !backend || IsBackendCompiled(*backend); }
};

inline constexpr GraphicsBackendOption graphicsBackendOptions[] = {
    {"Automatic", std::nullopt},
    {"Vulkan", Backend::Vulkan},
    {"OpenGL", Backend::OpenGL},
    {"Metal", Backend::Metal},
};

} // namespace rhi
