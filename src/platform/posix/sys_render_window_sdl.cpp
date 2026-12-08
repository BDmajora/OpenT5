#include <platform/sys_render_window.h>
#include <platform/posix/sdl_video.h>

#include <gfx_rhi/sdl/rhi_sdl.h>
#include <input/in_xinput_sdl.h>
#include <qcommon/threads.h>
#include <ui/keycodes.h>
#include <win32/win_main.h>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_keyboard.h>
#include <SDL3/SDL_mouse.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include <optional>

namespace
{
std::unique_ptr<rhi::SDLWindow> window;
SysRenderWindowMode windowMode{};
std::optional<SysRenderWindowMode> windowedMode;
bool videoStarted = false;
std::atomic<float> pictureAspect{0};
bool gamepadsStarted = false;
bool minimized = false;
bool focused = false;
std::atomic<bool> relativeMouse{false};
std::mutex mouseMutex;
struct MouseState
{
    float x, y, dx, dy;
    bool moved;
} mouse{};

bool StartVideo()
{
    // The Linux render thread owns the SDL video subsystem, window and GL context.
    if (!videoStarted)
    {
        videoStarted = Sys_StartSdlVideo();
        if (!videoStarted)
            rhi::Log(2, "SDL video: %s", SDL_GetError());
    }
    return videoStarted;
}

// The display the game uses (r_monitor): the main monitor (KDE's priority 1 on Plasma, see sdl_video.h) unless
// another display is chosen. vid_xpos/vid_ypos no longer pick the display: on Windows they are relative to the
// primary monitor at the desktop origin, while a Linux desktop's origin can be any monitor.
SDL_DisplayID TargetDisplay(const SysRenderWindowMode &mode)
{
    return Sys_SdlGameDisplay(mode.monitor);
}

// Where the window goes: its offset inside the target display when windowed, the display's corner otherwise.
SDL_Point WindowPosition(const SysRenderWindowMode &mode)
{
    SDL_Rect bounds{};
    SDL_GetDisplayBounds(TargetDisplay(mode), &bounds);
    if (mode.fullscreen || mode.borderless)
        return {bounds.x, bounds.y};
    return {bounds.x + std::max(0, mode.x), bounds.y + std::max(0, mode.y)};
}

// Full screen covers the display the game measured its desktop mode on (Sys_GetRenderDesktopMode, TargetDisplay). Desktop full screen (a null mode) goes to the window's current display, which
// SDL takes from the window position; Wayland ignores positions, so there the window would land on SDL's first
// output whatever the game asked for (with KDE that need not be the main monitor). When the window is not on the
// target display, the target's own desktop mode is requested instead: the same size and rate as the desktop, so
// nothing switches modes, but the compositor is told which output to use.
bool SetFullscreen(SDL_Window *sdlWindow, bool fullscreen)
{
    const SDL_DisplayID target = TargetDisplay(windowMode);
    const bool isFullscreen = (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_FULLSCREEN) != 0;
    const bool onTarget = SDL_GetDisplayForWindow(sdlWindow) == target;
    if (isFullscreen == fullscreen && (!fullscreen || onTarget))
        return true;
    if (fullscreen)
    {
        const SDL_DisplayMode *mode = onTarget ? nullptr : SDL_GetDesktopDisplayMode(target);
        if (!SDL_SetWindowFullscreenMode(sdlWindow, mode))
            rhi::Log(1, "SDL fullscreen display %u: %s", static_cast<unsigned>(target), SDL_GetError());
    }
    if (!SDL_SetWindowFullscreen(sdlWindow, fullscreen) || !SDL_SyncWindow(sdlWindow))
    {
        rhi::Log(1, "SDL fullscreen request: %s", SDL_GetError());
        return false;
    }
    if (((SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_FULLSCREEN) != 0) != fullscreen)
    {
        rhi::Log(1, "The window system did not apply the fullscreen request.");
        return false;
    }
    if (fullscreen)
    {
        const SDL_DisplayID shown = SDL_GetDisplayForWindow(sdlWindow);
        const char *name = SDL_GetDisplayName(shown);
        rhi::Log(shown == target ? 0 : 1, "SDL window switched to fullscreen mode on display %u '%s'%s.",
            static_cast<unsigned>(shown), name ? name : "?", shown == target ? "" : " (not the requested one)");
    }
    else
    {
        rhi::Log(0, "SDL window switched to windowed mode.");
    }
    return true;
}

int EngineKey(SDL_Keycode key)
{
    if (key >= SDLK_SPACE && key <= SDLK_Z + ('~' - 'z'))
        return static_cast<int>(key);
    if (key >= SDLK_F1 && key <= SDLK_F12)
        return K_F1 + static_cast<int>(key - SDLK_F1);
    switch (key)
    {
    case SDLK_ESCAPE: return K_ESCAPE;
    case SDLK_RETURN: case SDLK_KP_ENTER: return K_ENTER;
    case SDLK_BACKSPACE: return K_BACKSPACE;
    case SDLK_TAB: return K_TAB;
    case SDLK_UP: return K_UPARROW;
    case SDLK_DOWN: return K_DOWNARROW;
    case SDLK_LEFT: return K_LEFTARROW;
    case SDLK_RIGHT: return K_RIGHTARROW;
    case SDLK_LALT: case SDLK_RALT: return K_ALT;
    case SDLK_LCTRL: case SDLK_RCTRL: return K_CTRL;
    case SDLK_LSHIFT: case SDLK_RSHIFT: return K_SHIFT;
    case SDLK_INSERT: return K_INS;
    case SDLK_DELETE: return K_DEL;
    case SDLK_HOME: return K_HOME;
    case SDLK_END: return K_END;
    case SDLK_PAGEUP: return K_PGUP;
    case SDLK_PAGEDOWN: return K_PGDN;
    case SDLK_PAUSE: return K_PAUSE;
    default: return K_NONE;
    }
}
}

bool Sys_GetRenderDesktopMode(SysRenderWindowMode &mode, int &refreshRate)
{
    if (!StartVideo())
        return false;
    const auto display = TargetDisplay(mode);
    const auto *desktop = SDL_GetDesktopDisplayMode(display);
    SDL_Rect bounds{};
    if (!desktop || !SDL_GetDisplayBounds(display, &bounds))
        return false;
    // in pixels: a scaled desktop reports its logical size
    const float density = desktop->pixel_density > 0 ? desktop->pixel_density : 1;
    mode.width = static_cast<int>(std::lround(desktop->w * density));
    mode.height = static_cast<int>(std::lround(desktop->h * density));
    mode.x = bounds.x;
    mode.y = bounds.y;
    refreshRate = desktop->refresh_rate > 0 ? static_cast<int>(std::lround(desktop->refresh_rate)) : 60;
    return true;
}

void Sys_PrepareRenderWindow(const char *title, const SysRenderWindowMode &mode)
{
    windowMode = mode;
    windowedMode.reset();
    if (!mode.fullscreen && !mode.borderless)
        windowedMode = mode;
    window = std::make_unique<rhi::SDLWindow>(title, SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
}

bool Sys_SelectRenderWindow(rhi::Backend backend, rhi::SurfaceDesc &surface, void *)
{
    if (!StartVideo() || !window || !rhi::SDLWindow::Select(backend, surface, window.get()))
        return false;
    auto *sdlWindow = window->Get();
    const SDL_Point position = WindowPosition(windowMode);
    SDL_SetWindowPosition(sdlWindow, position.x, position.y);
    return true;
}

void *Sys_GetRenderWindow()
{
    return window ? window->Get() : nullptr;
}

void Sys_ShowRenderWindow()
{
    if (auto *sdlWindow = static_cast<SDL_Window *>(Sys_GetRenderWindow()))
    {
        gamepadsStarted = SDLXInput_Init();
        SDL_StartTextInput(sdlWindow);
        if (SDL_ShowWindow(sdlWindow))
            SetFullscreen(sdlWindow, windowMode.fullscreen || windowMode.borderless);
        else
            rhi::Log(1, "SDL show window: %s", SDL_GetError());
    }
}

void Sys_ResizeRenderWindow(const SysRenderWindowMode &mode)
{
    auto *sdlWindow = static_cast<SDL_Window *>(Sys_GetRenderWindow());
    if (!sdlWindow)
        return;
    windowMode = mode;
    const bool fullscreen = mode.fullscreen || mode.borderless;
    if (!SetFullscreen(sdlWindow, fullscreen) || fullscreen)
        return;

    // SDL restores the window's desktop bounds after leaving fullscreen. A renderer
    // restart only replaces those bounds when the user requested a different size.
    if (!windowedMode || mode.width != windowedMode->width || mode.height != windowedMode->height)
    {
        if (SDL_GetWindowFlags(sdlWindow) & SDL_WINDOW_MAXIMIZED)
        {
            if (!SDL_RestoreWindow(sdlWindow) || !SDL_SyncWindow(sdlWindow))
            {
                rhi::Log(1, "SDL restore window: %s", SDL_GetError());
                return;
            }
        }
        if (!SDL_SetWindowSize(sdlWindow, mode.width, mode.height) || !SDL_SyncWindow(sdlWindow))
        {
            rhi::Log(1, "SDL resize window: %s", SDL_GetError());
            return;
        }
    }
    if (windowedMode && (mode.x != windowedMode->x || mode.y != windowedMode->y || mode.monitor != windowedMode->monitor))
    {
        const SDL_Point position = WindowPosition(mode);
        SDL_SetWindowPosition(sdlWindow, position.x, position.y);
    }
    windowedMode = mode;
}

void Sys_SetRenderPictureAspect(float aspect)
{
    pictureAspect.store(aspect, std::memory_order_relaxed);
}

void Sys_DestroyRenderWindow()
{
    if (gamepadsStarted)
        SDLXInput_Shutdown();
    gamepadsStarted = false;
    window.reset();
    relativeMouse.store(false, std::memory_order_relaxed);
    std::lock_guard lock(mouseMutex);
    mouse = {};
    minimized = false;
    focused = false;
}

void Sys_PumpRenderWindow()
{
    auto *sdlWindow = static_cast<SDL_Window *>(Sys_GetRenderWindow());
    if (!sdlWindow)
        return;
    const bool relative = relativeMouse.load(std::memory_order_relaxed);
    if (SDL_GetWindowRelativeMouseMode(sdlWindow) != relative)
        SDL_SetWindowRelativeMouseMode(sdlWindow, relative);
    const SDL_WindowID id = SDL_GetWindowID(sdlWindow);
    SDL_Event event;
    while (SDL_PollEvent(&event))
    {
        if (event.type == SDL_EVENT_QUIT)
            Sys_SetWin32QuitEvent();
        if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED)
            SDLXInput_Refresh();
        if (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST && event.window.windowID == id)
        {
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
                Sys_SetWin32QuitEvent();
            if (event.type == SDL_EVENT_WINDOW_MINIMIZED || event.type == SDL_EVENT_WINDOW_RESTORED ||
                event.type == SDL_EVENT_WINDOW_FOCUS_GAINED || event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
            {
                if (event.type == SDL_EVENT_WINDOW_MINIMIZED || event.type == SDL_EVENT_WINDOW_RESTORED)
                    minimized = event.type == SDL_EVENT_WINDOW_MINIMIZED;
                else
                    focused = event.type == SDL_EVENT_WINDOW_FOCUS_GAINED;
                if (minimized || !focused)
                {
                    std::lock_guard lock(mouseMutex);
                    mouse.dx = mouse.dy = 0;
                    mouse.moved = false;
                }
                Sys_QueEvent(0, SE_WINDOW_ACTIVATE, focused, minimized, 0, nullptr);
            }
        }
        if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) && event.key.windowID == id)
        {
            if (const int key = EngineKey(event.key.key))
                Sys_QueEvent(0, SE_KEY, key, event.key.down, 0, nullptr);
            if (event.key.down && event.key.key == SDLK_BACKSPACE)
                Sys_QueEvent(0, SE_CHAR, K_BS, 0, 0, nullptr);
        }
        if (event.type == SDL_EVENT_TEXT_INPUT && event.text.windowID == id)
        {
            for (const char *text = event.text.text; *text;)
            {
                const auto codepoint = SDL_StepUTF8(&text, nullptr);
                if (codepoint <= 255)
                    Sys_QueEvent(0, SE_CHAR, codepoint, 0, 0, nullptr);
            }
        }
        if ((event.type == SDL_EVENT_MOUSE_BUTTON_DOWN || event.type == SDL_EVENT_MOUSE_BUTTON_UP) && event.button.windowID == id)
        {
            constexpr int keys[] = {K_NONE, K_MOUSE1, K_MOUSE3, K_MOUSE2, K_MOUSE4, K_MOUSE5};
            if (event.button.button > 0 && event.button.button < sizeof(keys) / sizeof(keys[0]))
                Sys_QueEvent(0, SE_KEY, keys[event.button.button], event.button.down, 0, nullptr);
        }
        if (event.type == SDL_EVENT_MOUSE_WHEEL && event.wheel.windowID == id && event.wheel.y != 0)
        {
            const bool up = (event.wheel.y > 0) != (event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED);
            const int key = up ? K_MWHEELUP : K_MWHEELDOWN;
            Sys_QueEvent(0, SE_KEY, key, 1, 0, nullptr);
            Sys_QueEvent(0, SE_KEY, key, 0, 0, nullptr);
        }
        if (event.type == SDL_EVENT_MOUSE_MOTION && event.motion.windowID == id)
        {
            // the cursor is reported in window coordinates; the game wants those of the picture scaled onto the window
            int width = 0, height = 0, pixelWidth = 0, pixelHeight = 0;
            if (!SDL_GetWindowSize(sdlWindow, &width, &height) || width <= 0 || height <= 0 ||
                !SDL_GetWindowSizeInPixels(sdlWindow, &pixelWidth, &pixelHeight) || pixelWidth <= 0 || pixelHeight <= 0)
                continue;
            const auto area = rhi::FitAspect(pixelWidth, pixelHeight,
                                             pictureAspect.load(std::memory_order_relaxed));
            const float x = event.motion.x * pixelWidth / width;
            const float y = event.motion.y * pixelHeight / height;
            std::lock_guard lock(mouseMutex);
            mouse.x = (x - area.x) * windowMode.width / area.width;
            mouse.y = (y - area.y) * windowMode.height / area.height;
            mouse.dx += event.motion.xrel;
            mouse.dy += event.motion.yrel;
            mouse.moved = true;
        }
    }
}

bool Sys_ReadRenderMouse(SysRenderMouse &out)
{
    std::lock_guard lock(mouseMutex);
    const int dx = static_cast<int>(mouse.dx), dy = static_cast<int>(mouse.dy);
    out = {static_cast<int>(mouse.x), static_cast<int>(mouse.y), dx, dy};
    mouse.dx -= dx;
    mouse.dy -= dy;
    const bool moved = mouse.moved;
    mouse.moved = false;
    return moved;
}

void Sys_SetRelativeRenderMouse(bool relative)
{
    relativeMouse.store(relative, std::memory_order_relaxed);
}
