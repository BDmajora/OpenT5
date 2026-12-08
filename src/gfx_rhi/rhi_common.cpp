// rhi_common.cpp - backend-independent parts of the RHI: format table, logging, backend selection.
#include "rhi.h"
#include "backend_selection.h"
#include "pipeline_store.h"
#if defined(RHI_WITH_SDLGPU)
#include "sdl/rhi_sdl_gpu.h"
#endif

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <limits>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace rhi
{

#define F(bw, bh, bytes, depth, stencil, srgb, comp) { bw, bh, bytes, depth, stencil, srgb, comp }
static const FormatInfo s_formats[(int)Format::Count] = {
    F(1, 1, 0, 0, 0, 0, 0), // Unknown
    F(1, 1, 1, 0, 0, 0, 0), F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 1, 0), // R8 RG8 RGBA8 RGBA8s
    F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 1, 0), F(1, 1, 4, 0, 0, 0, 0),                         // BGRA8 BGRA8s BGRX8
    F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 8, 0, 0, 0, 0),                         // R16 RG16 RGBA16
    F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0),
    F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0),                         // snorm
    F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), F(1, 1, 8, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0), // R16F RG16F RGBA16F R32F
    F(1, 1, 8, 0, 0, 0, 0), F(1, 1, 16, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0),                        // RG32F RGBA32F R11G11B10
    F(1, 1, 1, 0, 0, 0, 0), F(1, 1, 2, 0, 0, 0, 0), F(1, 1, 4, 0, 0, 0, 0),                         // uint
    F(4, 4, 8, 0, 0, 0, 1), F(4, 4, 8, 0, 0, 1, 1), F(4, 4, 16, 0, 0, 0, 1), F(4, 4, 16, 0, 0, 1, 1),
    F(4, 4, 16, 0, 0, 0, 1), F(4, 4, 16, 0, 0, 1, 1), F(4, 4, 8, 0, 0, 0, 1), F(4, 4, 16, 0, 0, 0, 1), // BC3 BC3s BC4 BC5
    F(1, 1, 2, 1, 0, 0, 0), F(1, 1, 4, 1, 1, 0, 0), F(1, 1, 4, 1, 0, 0, 0), F(1, 1, 8, 1, 1, 0, 0),
    F(1, 1, 1, 0, 0, 0, 0), F(1, 1, 1, 0, 0, 0, 0), F(1, 1, 2, 0, 0, 0, 0),                         // L8 A8 L8A8
};
#undef F
static_assert(sizeof(s_formats) / sizeof(s_formats[0]) == (size_t)Format::Count, "format table out of date");

const FormatInfo &GetFormatInfo(Format f)
{
    return s_formats[(int)f < (int)Format::Count ? (int)f : 0];
}

uint32_t FormatRowPitch(Format f, uint32_t width)
{
    const FormatInfo &fi = GetFormatInfo(f);
    const uint64_t blocks = (static_cast<uint64_t>(width) + fi.blockWidth - 1) / fi.blockWidth;
    const uint64_t bytes = blocks * fi.blockBytes;
    return bytes <= std::numeric_limits<uint32_t>::max() ? static_cast<uint32_t>(bytes) : 0;
}

uint32_t FormatSliceSize(Format f, uint32_t width, uint32_t height)
{
    const FormatInfo &fi = GetFormatInfo(f);
    const uint64_t rows = (static_cast<uint64_t>(height) + fi.blockHeight - 1) / fi.blockHeight;
    const uint64_t bytes = FormatRowPitch(f, width) * rows;
    return bytes <= std::numeric_limits<uint32_t>::max() ? static_cast<uint32_t>(bytes) : 0;
}

bool SamplerDesc::operator==(const SamplerDesc &o) const
{
    return minFilter == o.minFilter && magFilter == o.magFilter && mipFilter == o.mipFilter &&
           addressU == o.addressU && addressV == o.addressV && addressW == o.addressW &&
           maxAnisotropy == o.maxAnisotropy && mipLodBias == o.mipLodBias && minLod == o.minLod &&
           borderColor[0] == o.borderColor[0] && borderColor[1] == o.borderColor[1] &&
           borderColor[2] == o.borderColor[2] && borderColor[3] == o.borderColor[3] && compare == o.compare;
}

const char *BackendName(Backend b)
{
    switch (b)
    {
    case Backend::Null: return "null";
    case Backend::Vulkan: return "vulkan";
    case Backend::OpenGL: return "opengl";
    case Backend::Metal: return "metal";
    default: return "?";
    }
}

bool ParseBackendSelection(std::string_view key, BackendSelection &selection)
{
    if (key.ends_with("\r\n"))
        key.remove_suffix(2);
    else if (key.ends_with('\n'))
        key.remove_suffix(1);
    if (key == "auto")
    {
        selection = {};
        return true;
    }
    for (unsigned i = 0; i < static_cast<unsigned>(Backend::Count); ++i)
    {
        const auto backend = static_cast<Backend>(i);
        if (key == BackendName(backend))
        {
            selection = {backend, false};
            return true;
        }
    }
    return false;
}

static LogFn s_log;
static thread_local int s_deferDepth;
static std::mutex s_deferredMutex;
static std::vector<std::pair<int, std::string>> s_deferred;

void SetLogCallback(LogFn fn)
{
    s_log = fn;
}

static void Emit(int level, const char *msg)
{
    if (s_log)
        s_log(level, msg);
    else
        fprintf(stderr, "rhi%s: %s\n", level == 2 ? " error" : level == 1 ? " warning" : "", msg);
}

void Log(int level, const char *fmt, ...)
{
    char msg[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    if (s_deferDepth)
    {
        std::lock_guard<std::mutex> lock(s_deferredMutex);
        if (s_deferred.size() < 4096) // a runaway worker cannot grow this without bound
            s_deferred.emplace_back(level, msg);
        return;
    }
    Emit(level, msg);
}

ScopedDeferredLog::ScopedDeferredLog() { ++s_deferDepth; }
ScopedDeferredLog::~ScopedDeferredLog() { --s_deferDepth; }

void FlushDeferredLogs()
{
    std::vector<std::pair<int, std::string>> messages;
    {
        std::lock_guard<std::mutex> lock(s_deferredMutex);
        messages.swap(s_deferred);
    }
    for (const auto &message : messages)
        Emit(message.first, message.second.c_str());
}

// Each backend compiled in (RHI_WITH_VULKAN etc., set by the build) defines its factory; the null one always is.
Device *CreateNullDevice(const DeviceDesc &desc);
#if defined(RHI_WITH_VULKAN)
Device *CreateVulkanDevice(const DeviceDesc &desc);
#endif
#if defined(RHI_WITH_GL)
Device *CreateGLDevice(const DeviceDesc &desc);
#endif

bool IsBackendCompiled(Backend b)
{
    switch (b)
    {
    case Backend::Null: return true;
#if defined(RHI_WITH_VULKAN)
    case Backend::Vulkan: return true;
#endif
#if defined(RHI_WITH_GL)
    case Backend::OpenGL: return true;
#endif
#if defined(RHI_WITH_SDLGPU) && defined(__APPLE__)
    case Backend::Metal: return true;
#endif
    default: return false;
    }
}

Device *CreateDevice(const DeviceDesc &desc)
{
    if (!IsBackendCompiled(desc.backend))
    {
        Log(2, "backend '%s' is not compiled into this build", BackendName(desc.backend));
        return nullptr;
    }
    DeviceDesc resolved = desc;
    if (!resolved.surface.headless && desc.backend != Backend::Null && resolved.surface.selectWindow)
    {
        if (!resolved.surface.selectWindow(desc.backend, resolved.surface, resolved.surface.windowContext))
            return nullptr;
        if (!resolved.surface.window)
        {
            Log(2, "no window was supplied for backend '%s'", BackendName(desc.backend));
            return nullptr;
        }
    }

    switch (resolved.backend)
    {
    case Backend::Null: return CreateNullDevice(resolved);
#if defined(RHI_WITH_VULKAN)
#if defined(RHI_TEST_SDLGPU_VULKAN)
    case Backend::Vulkan: return CreateSDLGPUDevice(resolved);
#else
    case Backend::Vulkan: return CreateVulkanDevice(resolved);
#endif
#endif
#if defined(RHI_WITH_GL)
    case Backend::OpenGL: return CreateGLDevice(resolved);
#endif
#if defined(RHI_WITH_SDLGPU) && defined(__APPLE__)
    case Backend::Metal: return CreateSDLGPUDevice(resolved);
#endif
    default:
        return nullptr;
    }
}

Device *CreateDefaultDevice(const DeviceDesc &desc)
{
    const Backend order[] = {
        desc.backend,
        Backend::Vulkan,
#if defined(__APPLE__)
        Backend::Metal,
#endif
        Backend::OpenGL,
    };
    for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); ++i)
    {
        const Backend b = order[i];
        if ((i != 0 && b == desc.backend) || !IsBackendCompiled(b))
            continue;
        DeviceDesc d = desc;
        d.backend = b;
        if (Device *dev = CreateDevice(d))
            return dev;
        Log(1, "backend '%s' unavailable, trying the next one", BackendName(b));
    }
    Log(2, "no graphics backend could be created");
    return nullptr;
}

void DestroyDevice(Device *device)
{
    delete device;
}

} // namespace rhi
