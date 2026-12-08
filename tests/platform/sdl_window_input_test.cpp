#include <gfx_rhi/rhi.h>
#include <platform/sys_render_window.h>
#include <ui/keycodes.h>
#include <win32/win_main.h>

#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace
{
struct Input
{
    sysEventType_t type;
    int value, arg;
    bool operator==(const Input &) const = default;
};
std::vector<Input> events;
bool quit = false;
bool activatedDirectly = false;

void Check(bool valid, const char *message)
{
    if (!valid)
    {
        std::fprintf(stderr, "FAIL: %s (%s)\n", message, SDL_GetError());
        std::exit(1);
    }
}
}

void Sys_QueEvent(unsigned int, sysEventType_t type, int value, int arg, int, void *)
{
    events.push_back({type, value, arg});
}

void VID_AppActivate(unsigned int, int) { activatedDirectly = true; }
void Sys_SetWin32QuitEvent() { quit = true; }

static void CheckWindowSize(SDL_Window *window, int expectedWidth, int expectedHeight, const char *message)
{
    int width = 0, height = 0;
    Check(SDL_GetWindowSize(window, &width, &height) && width == expectedWidth && height == expectedHeight, message);
}

int main()
{
    const SysRenderWindowMode windowed{800, 600, 0, 0, false, false};
    Sys_PrepareRenderWindow("SDL input fixture", windowed);
    rhi::SurfaceDesc surface;
    surface.width = 800;
    surface.height = 600;
    // This provider selection creates a plain SDL window. The fixture needs no graphics device.
    Check(Sys_SelectRenderWindow(rhi::Backend::Metal, surface, nullptr), "create the test window");
    Sys_ShowRenderWindow();
    Sys_PumpRenderWindow();
    events.clear();
    auto *window = static_cast<SDL_Window *>(Sys_GetRenderWindow());
    const auto windowId = SDL_GetWindowID(window);
    Check((SDL_GetWindowFlags(window) & SDL_WINDOW_RESIZABLE) != 0, "create a resizable window");
    Check(SDL_SetWindowSize(window, 900, 500) && SDL_SyncWindow(window), "simulate a desktop resize");
    Sys_ResizeRenderWindow(windowed);
    CheckWindowSize(window, 900, 500, "keep desktop resize when applying unchanged settings");

    SysRenderWindowMode fullscreen = windowed;
    fullscreen.width = 1024;
    fullscreen.height = 768;
    fullscreen.fullscreen = true;
    Sys_ResizeRenderWindow(fullscreen);
    Check((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0 &&
          SDL_GetWindowFullscreenMode(window) == nullptr, "enter desktop fullscreen");
    Sys_ResizeRenderWindow(windowed);
    Check((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) == 0, "exit desktop fullscreen");
    CheckWindowSize(window, 900, 500, "restore the manually resized window after fullscreen");
    Sys_PumpRenderWindow();
    events.clear();

    SDL_Event key{};
    key.type = SDL_EVENT_KEY_DOWN;
    key.key.windowID = windowId + 1;
    key.key.key = SDLK_ESCAPE;
    key.key.down = true;
    Check(SDL_PushEvent(&key), "queue keyboard input for another window");
    key.key.windowID = windowId;
    key.key.key = SDLK_BACKSPACE;
    Check(SDL_PushEvent(&key), "queue backspace");
    key.type = SDL_EVENT_KEY_UP;
    key.key.down = false;
    Check(SDL_PushEvent(&key), "queue key release");

    SDL_Event text{};
    text.type = SDL_EVENT_TEXT_INPUT;
    text.text.windowID = windowId;
    text.text.text = "E\xc3\xa9";
    Check(SDL_PushEvent(&text), "queue UTF-8 text");
    SDL_Event button{};
    button.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    button.button.windowID = windowId;
    button.button.button = SDL_BUTTON_RIGHT;
    button.button.down = true;
    Check(SDL_PushEvent(&button), "queue a right click");
    SDL_Event wheel{};
    wheel.type = SDL_EVENT_MOUSE_WHEEL;
    wheel.wheel.windowID = windowId;
    wheel.wheel.y = 1;
    wheel.wheel.direction = SDL_MOUSEWHEEL_FLIPPED;
    Check(SDL_PushEvent(&wheel), "queue wheel with reversed direction");
    SDL_Event close{};
    close.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    close.window.windowID = windowId;
    Check(SDL_PushEvent(&close), "queue window close");
    Sys_PumpRenderWindow();
    const std::vector<Input> expected{
        {SE_KEY, K_BACKSPACE, 1}, {SE_CHAR, K_BS, 0}, {SE_KEY, K_BACKSPACE, 0},
        {SE_CHAR, 'E', 0}, {SE_CHAR, 233, 0}, {SE_KEY, K_MOUSE2, 1},
        {SE_KEY, K_MWHEELDOWN, 1}, {SE_KEY, K_MWHEELDOWN, 0},
    };
    Check(events == expected && quit, "translate inputs in queue order and honor the close request");

    Sys_SetRenderPictureAspect(16.0f / 9.0f);
    SDL_Event motion{};
    motion.type = SDL_EVENT_MOUSE_MOTION;
    motion.motion.windowID = windowId;
    motion.motion.x = 450;
    motion.motion.y = 0;
    motion.motion.xrel = 1.5f;
    motion.motion.yrel = -1.5f;
    Check(SDL_PushEvent(&motion) && SDL_PushEvent(&motion), "queue fractional motion on the letterbox boundary");
    Sys_PumpRenderWindow();
    SysRenderMouse mouse{};
    Check(Sys_ReadRenderMouse(mouse) && mouse.x == 400 && mouse.y == 0 && mouse.dx == 3 && mouse.dy == -3,
          "map mouse coordinates to the picture and accumulate motion");
    Check(!Sys_ReadRenderMouse(mouse) && !mouse.dx && !mouse.dy, "consume motion once");

    events.clear();
    activatedDirectly = false;
    SDL_Event activation{};
    activation.window.windowID = windowId;
    activation.type = SDL_EVENT_WINDOW_FOCUS_GAINED;
    Check(SDL_PushEvent(&activation), "queue focus gain");
    activation.type = SDL_EVENT_WINDOW_MINIMIZED;
    Check(SDL_PushEvent(&activation), "queue minimize");
    activation.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    Check(SDL_PushEvent(&activation), "queue focus loss");
    activation.type = SDL_EVENT_WINDOW_RESTORED;
    Check(SDL_PushEvent(&activation), "queue restore");
    Sys_PumpRenderWindow();
    const std::vector<Input> activationEvents{
        {SE_WINDOW_ACTIVATE, 1, 0}, {SE_WINDOW_ACTIVATE, 1, 1},
        {SE_WINDOW_ACTIVATE, 0, 1}, {SE_WINDOW_ACTIVATE, 0, 0},
    };
    Check(events == activationEvents && !activatedDirectly, "queue each activation transition in order for the main thread");
    Sys_DestroyRenderWindow();

    Sys_PrepareRenderWindow("SDL fullscreen startup fixture", fullscreen);
    surface.width = fullscreen.width;
    surface.height = fullscreen.height;
    Check(Sys_SelectRenderWindow(rhi::Backend::Metal, surface, nullptr), "create a window with fullscreen saved");
    Sys_ShowRenderWindow();
    window = static_cast<SDL_Window *>(Sys_GetRenderWindow());
    Check((SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0, "show the startup window in fullscreen");
    Sys_ResizeRenderWindow(windowed);
    CheckWindowSize(window, 800, 600, "apply the windowed size when leaving startup fullscreen");
    Sys_DestroyRenderWindow();
    SDL_Quit();
    std::puts("PASS: SDL fullscreen, live window resize, input order, text and mouse coordinate mapping");
}
