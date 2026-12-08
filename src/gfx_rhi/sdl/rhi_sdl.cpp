#include "rhi_sdl.h"

#include <SDL3/SDL_error.h>
#include <limits>

namespace rhi
{

SDLWindow::SDLWindow(const char *title, SDL_WindowFlags flags)
    : m_title(title ? title : ""), m_flags(flags & ~(SDL_WINDOW_VULKAN | SDL_WINDOW_OPENGL | SDL_WINDOW_METAL))
{
}

bool SDLWindow::Select(Backend backend, SurfaceDesc &surface, void *context)
{
    auto &owner = *static_cast<SDLWindow *>(context);
    constexpr auto maxDimension = static_cast<uint32_t>(std::numeric_limits<int>::max());
    if (surface.width > maxDimension || surface.height > maxDimension)
        return false;
    SDL_WindowFlags api;
    switch (backend)
    {
#if defined(RHI_TEST_SDLGPU_VULKAN)
    case Backend::Vulkan:
#endif
    case Backend::Metal: api = 0; break; // SDL GPU claims the window
#if !defined(RHI_TEST_SDLGPU_VULKAN)
    case Backend::Vulkan: api = SDL_WINDOW_VULKAN; break;
#endif
    case Backend::OpenGL: api = SDL_WINDOW_OPENGL; break;
    default: return false;
    }
    owner.m_window.reset();
    surface.width = surface.width ? surface.width : 1280;
    surface.height = surface.height ? surface.height : 720;
    owner.m_window.reset(SDL_CreateWindow(owner.m_title.c_str(), static_cast<int>(surface.width),
                                          static_cast<int>(surface.height), owner.m_flags | api));
    if (!owner.m_window)
    {
        Log(1, "SDL window for '%s': %s", BackendName(backend), SDL_GetError());
        return false;
    }
    surface.window = owner.Get();
    return true;
}

std::unique_ptr<SDLDevice> SDLDevice::Create(DeviceDesc desc, const char *title, SDL_WindowFlags flags, bool allowFallback)
{
    if (desc.backend == Backend::Null)
        return nullptr;
    auto session = std::unique_ptr<SDLDevice>(new SDLDevice(title, flags));

    desc.surface.headless = false;
    desc.surface.window = nullptr;
    desc.surface.display = nullptr;
    desc.surface.windowContext = &session->m_window;
    desc.surface.selectWindow = SDLWindow::Select;

    session->m_device.reset(allowFallback ? CreateDefaultDevice(desc) : CreateDevice(desc));
    if (!session->m_device)
        return nullptr;
    return session;
}

} // namespace rhi
