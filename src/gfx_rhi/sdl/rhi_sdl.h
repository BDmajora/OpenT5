#pragma once

#include "../rhi.h"

#include <SDL3/SDL_video.h>
#include <memory>
#include <string>

namespace rhi
{

// Surface provider for device constructors. The window owner must outlive the resulting device.
class SDLWindow
{
  public:
    SDLWindow(const char *title, SDL_WindowFlags flags);
    static bool Select(Backend backend, SurfaceDesc &surface, void *context);
    SDL_Window *Get() const { return m_window.get(); }

  private:
    std::string m_title;
    SDL_WindowFlags m_flags;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> m_window{nullptr, SDL_DestroyWindow};
};

// Owns the SDL window and its rendering device. SDL video must be initialized on the calling thread.
class SDLDevice
{
  public:
    static std::unique_ptr<SDLDevice> Create(DeviceDesc desc, const char *title, SDL_WindowFlags flags, bool allowFallback);

    SDL_Window *Window() const { return m_window.Get(); }
    Device *Rhi() const { return m_device.get(); }

  private:
    SDLDevice(const char *title, SDL_WindowFlags flags) : m_window(title, flags) {}

    SDLWindow m_window;
    std::unique_ptr<Device, decltype(&DestroyDevice)> m_device{nullptr, DestroyDevice};
};

} // namespace rhi
