// win32_desktop.cpp - the Win32 desktop services the engine still calls (windows, monitors, the cursor, the clipboard,
// message boxes, the shell and the message queue), implemented on SDL3 for the Win32 compatibility layer.
//
// There are no Win32 windows off Windows: the render window belongs to the SDL window layer (sys_render_window_sdl.cpp)
// and an HWND is simply that layer's SDL_Window pointer. Functions that query or adjust an existing window (rectangles,
// style bits, position, focus, title) work on SDL windows. Functions that would create or register a native window
// class (CreateWindowEx, RegisterClass, DefWindowProc) fail with ERROR_CALL_NOT_IMPLEMENTED, since the SDL layer owns
// window creation; the engine's Windows-only paths that call them are not taken on this platform.
// The message queue is real: PostMessage/PostQuitMessage append to one process-wide queue that PeekMessage/GetMessage
// drain, which is what the render and main threads use to wake each other.
#include "win32_internal.h"
#include "sdl_video.h"

#include <SDL3/SDL.h>

#include <spawn.h>
#include <sys/wait.h>
#include <algorithm>
#include <deque>
#include <thread>
#include <vector>

extern char **environ;

using namespace w32;

namespace
{
char g_desktopWindow;          // GetDesktopWindow()
char g_deviceContext;          // every HDC
std::mutex g_cursorLock;
int g_cursorCount = 0;         // ShowCursor's display counter: visible while >= 0

bool EnsureVideo() { return Sys_StartSdlVideo(); }

SDL_Window *AsWindow(HWND hwnd)
{
    if (!hwnd || hwnd == (HWND)&g_desktopWindow || SDL_WasInit(SDL_INIT_VIDEO) == 0)
        return nullptr;
    SDL_Window *found = nullptr;
    int count = 0;
    if (SDL_Window **windows = SDL_GetWindows(&count))
    {
        for (int i = 0; i < count && !found; ++i)
            if (windows[i] == (SDL_Window *)hwnd)
                found = windows[i];
        SDL_free(windows);
    }
    return found;
}

HWND FromWindow(SDL_Window *w) { return (HWND)w; }

SDL_DisplayID PrimaryDisplay() { return EnsureVideo() ? SDL_GetPrimaryDisplay() : 0; }

HMONITOR FromDisplay(SDL_DisplayID id) { return (HMONITOR)(uintptr_t)id; }
SDL_DisplayID ToDisplay(HMONITOR m) { return (SDL_DisplayID)(uintptr_t)m; }

RECT ToRect(const SDL_Rect &r) { return RECT{r.x, r.y, r.x + r.w, r.y + r.h}; }
} // namespace

// ---- the message queue --------------------------------------------------------------------------------------------
namespace
{
std::mutex g_queueLock;
Immortal<std::condition_variable> g_queueCvStorage; // never destroyed: see Immortal
std::condition_variable &g_queueCv = g_queueCvStorage.get();
Immortal<std::deque<MSG>> g_queueStorage;
std::deque<MSG> &g_queue = g_queueStorage.get();

bool Matches(const MSG &m, HWND hwnd, UINT lo, UINT hi)
{
    if (hwnd && m.hwnd != hwnd && m.message != WM_QUIT)
        return false;
    return (lo == 0 && hi == 0) || (m.message >= lo && m.message <= hi);
}

bool TakeMessage(LPMSG msg, HWND hwnd, UINT lo, UINT hi, bool remove)
{
    for (auto it = g_queue.begin(); it != g_queue.end(); ++it)
        if (Matches(*it, hwnd, lo, hi))
        {
            *msg = *it;
            if (remove)
                g_queue.erase(it);
            return true;
        }
    return false;
}
} // namespace

BOOL PostMessageA(HWND wnd, UINT message, WPARAM w, LPARAM l)
{
    MSG m{};
    m.hwnd = wnd;
    m.message = message;
    m.wParam = w;
    m.lParam = l;
    m.time = GetTickCount();
    GetCursorPos(&m.pt);
    {
        std::lock_guard<std::mutex> lock(g_queueLock);
        g_queue.push_back(m);
    }
    g_queueCv.notify_all();
    return TRUE;
}

void PostQuitMessage(int code) { PostMessageA(nullptr, WM_QUIT, (WPARAM)code, 0); }

BOOL PeekMessageA(LPMSG msg, HWND wnd, UINT lo, UINT hi, UINT remove)
{
    std::lock_guard<std::mutex> lock(g_queueLock);
    return TakeMessage(msg, wnd, lo, hi, (remove & PM_REMOVE) != 0);
}

BOOL GetMessageA(LPMSG msg, HWND wnd, UINT lo, UINT hi)
{
    std::unique_lock<std::mutex> lock(g_queueLock);
    while (!TakeMessage(msg, wnd, lo, hi, true))
        g_queueCv.wait(lock);
    return msg->message != WM_QUIT; // 0 once WM_QUIT arrives, like the real GetMessage
}

BOOL TranslateMessage(const MSG *) { return FALSE; } // key messages are not generated here: nothing to translate

LRESULT DispatchMessageA(const MSG *) { return 0; }    // no window procedures are registered (see the file comment)

LRESULT SendMessageA(HWND wnd, UINT message, WPARAM w, LPARAM l)
{
    PostMessageA(wnd, message, w, l); // there is no window procedure to call synchronously: queue it for the pump
    return 0;
}

LRESULT DefWindowProcA(HWND, UINT, WPARAM, LPARAM) { return 0; }

ATOM RegisterClassA(const WNDCLASSA *)
{
    SetError(kErrorCallNotImplemented);
    return 0;
}

BOOL UnregisterClassA(LPCSTR, HINSTANCE)
{
    SetError(kErrorCallNotImplemented);
    return FALSE;
}

HWND CreateWindowExA(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID)
{
    SetError(kErrorCallNotImplemented); // windows are created by the SDL window layer, not through Win32 classes
    return nullptr;
}

// ---- windows ------------------------------------------------------------------------------------------------------
HWND GetDesktopWindow() { return (HWND)&g_desktopWindow; }

HWND GetActiveWindow() { return SDL_WasInit(SDL_INIT_VIDEO) ? FromWindow(SDL_GetKeyboardFocus()) : nullptr; }
HWND GetForegroundWindow() { return GetActiveWindow(); }
HWND GetFocus() { return GetActiveWindow(); }

HWND SetFocus(HWND wnd)
{
    HWND previous = GetFocus();
    if (SDL_Window *w = AsWindow(wnd))
        SDL_RaiseWindow(w);
    return previous;
}

BOOL SetForegroundWindow(HWND wnd)
{
    SDL_Window *w = AsWindow(wnd);
    return w && SDL_RaiseWindow(w);
}

BOOL IsWindow(HWND wnd) { return wnd == (HWND)&g_desktopWindow || AsWindow(wnd) != nullptr; }

BOOL IsWindowVisible(HWND wnd)
{
    if (wnd == (HWND)&g_desktopWindow)
        return TRUE;
    SDL_Window *w = AsWindow(wnd);
    return w && !(SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN);
}

BOOL IsIconic(HWND wnd)
{
    SDL_Window *w = AsWindow(wnd);
    return w && (SDL_GetWindowFlags(w) & SDL_WINDOW_MINIMIZED);
}

BOOL DestroyWindow(HWND wnd)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400); // ERROR_INVALID_WINDOW_HANDLE
        return FALSE;
    }
    SDL_DestroyWindow(w);
    return TRUE;
}

BOOL ShowWindow(HWND wnd, int cmd)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400);
        return FALSE;
    }
    const bool wasVisible = !(SDL_GetWindowFlags(w) & SDL_WINDOW_HIDDEN);
    switch (cmd)
    {
    case SW_HIDE: SDL_HideWindow(w); break;
    case SW_SHOWMINIMIZED: case SW_MINIMIZE: SDL_MinimizeWindow(w); break;
    case SW_SHOWMAXIMIZED: SDL_MaximizeWindow(w); break;
    case SW_RESTORE: SDL_RestoreWindow(w); break;
    default: SDL_ShowWindow(w); break;
    }
    return wasVisible;
}

BOOL UpdateWindow(HWND wnd) { return AsWindow(wnd) != nullptr; } // painting is the renderer's; nothing is invalidated

BOOL EnumWindows(WNDENUMPROC fn, LPARAM param)
{
    if (!SDL_WasInit(SDL_INIT_VIDEO))
        return TRUE;
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    for (int i = 0; windows && i < count; ++i)
        if (!fn(FromWindow(windows[i]), param))
            break;
    SDL_free(windows);
    return TRUE;
}

BOOL EnumThreadWindows(DWORD thread, WNDENUMPROC fn, LPARAM param)
{
    // SDL windows belong to the thread that runs the video subsystem; report them for that thread only.
    if (thread != CurrentThreadId())
        return TRUE;
    return EnumWindows(fn, param);
}

HWND FindWindowA(LPCSTR, LPCSTR name)
{
    if (!name || !SDL_WasInit(SDL_INIT_VIDEO))
        return nullptr;
    HWND found = nullptr;
    int count = 0;
    SDL_Window **windows = SDL_GetWindows(&count);
    for (int i = 0; windows && i < count && !found; ++i)
        if (strcmp(SDL_GetWindowTitle(windows[i]), name) == 0)
            found = FromWindow(windows[i]);
    SDL_free(windows);
    return found;
}

BOOL GetWindowRect(HWND wnd, LPRECT rect)
{
    if (wnd == (HWND)&g_desktopWindow)
    {
        SDL_Rect bounds;
        if (!SDL_GetDisplayBounds(PrimaryDisplay(), &bounds))
        {
            SetError(kErrorGenFailure);
            return FALSE;
        }
        *rect = ToRect(bounds);
        return TRUE;
    }
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400);
        return FALSE;
    }
    int x = 0, y = 0, cx = 0, cy = 0;
    SDL_GetWindowPosition(w, &x, &y);
    SDL_GetWindowSize(w, &cx, &cy);
    *rect = RECT{x, y, x + cx, y + cy};
    return TRUE;
}

BOOL GetClientRect(HWND wnd, LPRECT rect)
{
    RECT r;
    if (!GetWindowRect(wnd, &r))
        return FALSE;
    *rect = RECT{0, 0, r.right - r.left, r.bottom - r.top}; // SDL window sizes are the client area
    return TRUE;
}

// SDL window sizes are the client area and the compositor draws the frame, so a client rectangle is already the window
// rectangle: there is nothing to add for borders and caption.
BOOL AdjustWindowRectEx(LPRECT rect, DWORD, BOOL, DWORD) { return rect != nullptr; }
BOOL AdjustWindowRect(LPRECT rect, DWORD, BOOL) { return rect != nullptr; }

BOOL ClientToScreen(HWND wnd, LPPOINT p)
{
    RECT r;
    if (!GetWindowRect(wnd, &r))
        return FALSE;
    p->x += r.left;
    p->y += r.top;
    return TRUE;
}

BOOL ScreenToClient(HWND wnd, LPPOINT p)
{
    RECT r;
    if (!GetWindowRect(wnd, &r))
        return FALSE;
    p->x -= r.left;
    p->y -= r.top;
    return TRUE;
}

static LONG StyleOf(SDL_Window *w)
{
    const SDL_WindowFlags flags = SDL_GetWindowFlags(w);
    LONG style = 0;
    style |= (flags & SDL_WINDOW_BORDERLESS) ? (LONG)WS_POPUP : (LONG)(WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX);
    if (flags & SDL_WINDOW_RESIZABLE)
        style |= WS_THICKFRAME | WS_MAXIMIZEBOX;
    if (!(flags & SDL_WINDOW_HIDDEN))
        style |= WS_VISIBLE;
    if (flags & SDL_WINDOW_MINIMIZED)
        style |= WS_MINIMIZE;
    if (flags & SDL_WINDOW_MAXIMIZED)
        style |= WS_MAXIMIZE;
    return style;
}

LONG GetWindowLongA(HWND wnd, int index)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400);
        return 0;
    }
    if (index == GWL_STYLE)
        return StyleOf(w);
    if (index == GWL_EXSTYLE)
        return (SDL_GetWindowFlags(w) & SDL_WINDOW_ALWAYS_ON_TOP) ? (LONG)WS_EX_TOPMOST : 0;
    SetError(kErrorInvalidParameter);
    return 0;
}

LONG SetWindowLongA(HWND wnd, int index, LONG value)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400);
        return 0;
    }
    const LONG previous = GetWindowLongA(wnd, index);
    const DWORD v = (DWORD)value;
    if (index == GWL_STYLE)
    {
        SDL_SetWindowBordered(w, !(v & WS_POPUP) && (v & WS_CAPTION) == WS_CAPTION);
        SDL_SetWindowResizable(w, (v & WS_THICKFRAME) != 0);
    }
    else if (index == GWL_EXSTYLE)
        SDL_SetWindowAlwaysOnTop(w, (v & WS_EX_TOPMOST) != 0);
    else
        SetError(kErrorInvalidParameter);
    return previous;
}

LONG_PTR GetWindowLongPtrA(HWND wnd, int index) { return GetWindowLongA(wnd, index); }
LONG_PTR SetWindowLongPtrA(HWND wnd, int index, LONG_PTR value) { return SetWindowLongA(wnd, index, (LONG)value); }

BOOL SetWindowPos(HWND wnd, HWND after, int x, int y, int cx, int cy, UINT flags)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w)
    {
        SetError(1400);
        return FALSE;
    }
    if (after == HWND_TOPMOST)
        SDL_SetWindowAlwaysOnTop(w, true);
    else if (after == HWND_NOTOPMOST)
        SDL_SetWindowAlwaysOnTop(w, false);
    if (!(flags & SWP_NOSIZE))
        SDL_SetWindowSize(w, cx, cy);
    if (!(flags & SWP_NOMOVE))
        SDL_SetWindowPosition(w, x, y);
    if (flags & SWP_SHOWWINDOW)
        SDL_ShowWindow(w);
    if (!(flags & SWP_NOACTIVATE) && (flags & SWP_SHOWWINDOW))
        SDL_RaiseWindow(w);
    return TRUE;
}

int GetWindowTextA(HWND wnd, LPSTR buf, int max)
{
    SDL_Window *w = AsWindow(wnd);
    if (!w || !buf || max <= 0)
        return 0;
    const char *title = SDL_GetWindowTitle(w);
    snprintf(buf, (size_t)max, "%s", title ? title : "");
    return (int)strlen(buf);
}

BOOL SetWindowTextA(HWND wnd, LPCSTR text)
{
    SDL_Window *w = AsWindow(wnd);
    return w && SDL_SetWindowTitle(w, text ? text : "");
}

HDC GetDC(HWND wnd)
{
    if (wnd != (HWND)&g_desktopWindow && !AsWindow(wnd))
    {
        SetError(1400);
        return nullptr;
    }
    return (HDC)&g_deviceContext;
}

int ReleaseDC(HWND, HDC) { return 1; }

// SDL3 has no display gamma control (colour correction is the renderer's job), so the ramp cannot be applied.
BOOL SetDeviceGammaRamp(HDC, LPVOID)
{
    SetError(kErrorCallNotImplemented);
    return FALSE;
}

BOOL GetDeviceGammaRamp(HDC, LPVOID)
{
    SetError(kErrorCallNotImplemented);
    return FALSE;
}

HICON LoadIconA(HINSTANCE, LPCSTR) { return nullptr; }     // window icons come from the SDL window layer
HCURSOR LoadCursorA(HINSTANCE, LPCSTR) { return nullptr; } // the default system cursor
HCURSOR SetCursor(HCURSOR) { return nullptr; }
BOOL ClipCursor(const RECT *) { SetError(kErrorCallNotImplemented); return FALSE; } // confinement is SDL_SetWindowMouseGrab
HWND SetCapture(HWND) { return nullptr; }
BOOL ReleaseCapture() { return TRUE; }

// ---- cursor and keyboard ------------------------------------------------------------------------------------------
int ShowCursor(BOOL show)
{
    std::lock_guard<std::mutex> lock(g_cursorLock);
    const bool wasVisible = g_cursorCount >= 0;
    g_cursorCount += show ? 1 : -1;
    const bool visible = g_cursorCount >= 0;
    if (visible != wasVisible && EnsureVideo())
        visible ? SDL_ShowCursor() : SDL_HideCursor();
    return g_cursorCount;
}

BOOL GetCursorPos(LPPOINT p)
{
    float x = 0, y = 0;
    if (!EnsureVideo())
        return FALSE;
    SDL_GetGlobalMouseState(&x, &y);
    p->x = (LONG)x;
    p->y = (LONG)y;
    return TRUE;
}

BOOL SetCursorPos(int x, int y)
{
    if (!EnsureVideo() || !SDL_WarpMouseGlobal((float)x, (float)y))
    {
        SetError(kErrorNotSupported); // Wayland compositors do not let a client move the pointer outside a grab
        return FALSE;
    }
    return TRUE;
}

SHORT GetKeyState(int vkey)
{
    if (!EnsureVideo())
        return 0;
    const SDL_Keymod mods = SDL_GetModState();
    switch (vkey)
    {
    case VK_SHIFT: return (mods & SDL_KMOD_SHIFT) ? (SHORT)0x8000 : 0;
    case VK_CONTROL: return (mods & SDL_KMOD_CTRL) ? (SHORT)0x8000 : 0;
    case VK_MENU: return (mods & SDL_KMOD_ALT) ? (SHORT)0x8000 : 0;
    case VK_CAPITAL: return (mods & SDL_KMOD_CAPS) ? 1 : 0;
    case VK_NUMLOCK: return (mods & SDL_KMOD_NUM) ? 1 : 0;
    case VK_SCROLL: return (mods & SDL_KMOD_SCROLL) ? 1 : 0;
    case VK_LBUTTON: return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_LMASK) ? (SHORT)0x8000 : 0;
    case VK_RBUTTON: return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_RMASK) ? (SHORT)0x8000 : 0;
    case VK_MBUTTON: return (SDL_GetMouseState(nullptr, nullptr) & SDL_BUTTON_MMASK) ? (SHORT)0x8000 : 0;
    default: return 0;
    }
}

SHORT GetAsyncKeyState(int vkey) { return GetKeyState(vkey); }

// ---- monitors and display modes -----------------------------------------------------------------------------------
int GetSystemMetrics(int index)
{
    if (!EnsureVideo())
        return 0;
    SDL_Rect r{};
    switch (index)
    {
    case SM_CXSCREEN: case SM_CYSCREEN:
        SDL_GetDisplayBounds(SDL_GetPrimaryDisplay(), &r);
        return index == SM_CXSCREEN ? r.w : r.h;
    case SM_CMONITORS:
    {
        int count = 0;
        SDL_free(SDL_GetDisplays(&count));
        return count;
    }
    case SM_XVIRTUALSCREEN: case SM_YVIRTUALSCREEN: case SM_CXVIRTUALSCREEN: case SM_CYVIRTUALSCREEN:
    {
        int count = 0, minX = 0, minY = 0, maxX = 0, maxY = 0;
        SDL_DisplayID *ids = SDL_GetDisplays(&count);
        for (int i = 0; ids && i < count; ++i)
        {
            SDL_GetDisplayBounds(ids[i], &r);
            minX = i ? std::min(minX, r.x) : r.x;
            minY = i ? std::min(minY, r.y) : r.y;
            maxX = i ? std::max(maxX, r.x + r.w) : r.x + r.w;
            maxY = i ? std::max(maxY, r.y + r.h) : r.y + r.h;
        }
        SDL_free(ids);
        switch (index)
        {
        case SM_XVIRTUALSCREEN: return minX;
        case SM_YVIRTUALSCREEN: return minY;
        case SM_CXVIRTUALSCREEN: return maxX - minX;
        default: return maxY - minY;
        }
    }
    default:
        return 0;
    }
}

BOOL IsProcessDPIAware() { return TRUE; }  // SDL3 applications are always per-monitor DPI aware (pixel density is queried)
BOOL SetProcessDPIAware() { return TRUE; }

// The only system parameter the engine sets is SPI_SETFOREGROUNDLOCKTIMEOUT (0x2001), a Windows focus-stealing policy
// with no counterpart here (focus is the compositor's decision); accepting it changes nothing. Others are rejected.
BOOL SystemParametersInfoA(UINT action, UINT, PVOID, UINT)
{
    if (action == 0x2001u)
        return TRUE;
    SetError(kErrorInvalidParameter);
    return FALSE;
}

HMONITOR MonitorFromWindow(HWND wnd, DWORD flags)
{
    if (SDL_Window *w = AsWindow(wnd))
        if (const SDL_DisplayID id = SDL_GetDisplayForWindow(w))
            return FromDisplay(id);
    return flags == MONITOR_DEFAULTTONULL ? nullptr : FromDisplay(PrimaryDisplay());
}

HMONITOR MonitorFromPoint(POINT pt, DWORD flags)
{
    if (EnsureVideo())
    {
        const SDL_Point p{pt.x, pt.y};
        if (const SDL_DisplayID id = SDL_GetDisplayForPoint(&p))
            return FromDisplay(id);
    }
    return flags == MONITOR_DEFAULTTONULL ? nullptr : FromDisplay(PrimaryDisplay());
}

HMONITOR MonitorFromRect(LPCRECT rect, DWORD flags)
{
    if (EnsureVideo() && rect)
    {
        const SDL_Rect r{rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top};
        if (const SDL_DisplayID id = SDL_GetDisplayForRect(&r))
            return FromDisplay(id);
    }
    return flags == MONITOR_DEFAULTTONULL ? nullptr : FromDisplay(PrimaryDisplay());
}

BOOL GetMonitorInfoA(HMONITOR mon, LPMONITORINFO info)
{
    const SDL_DisplayID id = ToDisplay(mon);
    SDL_Rect bounds, usable;
    if (!id || !info || info->cbSize < sizeof(MONITORINFO) || !EnsureVideo() || !SDL_GetDisplayBounds(id, &bounds))
    {
        SetError(kErrorInvalidParameter);
        return FALSE;
    }
    if (!SDL_GetDisplayUsableBounds(id, &usable))
        usable = bounds;
    info->rcMonitor = ToRect(bounds);
    info->rcWork = ToRect(usable);
    info->dwFlags = id == SDL_GetPrimaryDisplay() ? 1u /*MONITORINFOF_PRIMARY*/ : 0u;
    if (info->cbSize >= sizeof(MONITORINFOEXA))
        snprintf(reinterpret_cast<LPMONITORINFOEXA>(info)->szDevice, 32, "%s", SDL_GetDisplayName(id) ? SDL_GetDisplayName(id) : "");
    return TRUE;
}

BOOL EnumDisplayMonitors(HDC, LPCRECT clip, MONITORENUMPROC fn, LPARAM data)
{
    if (!EnsureVideo())
        return FALSE;
    int count = 0;
    SDL_DisplayID *ids = SDL_GetDisplays(&count);
    for (int i = 0; ids && i < count; ++i)
    {
        SDL_Rect bounds;
        if (!SDL_GetDisplayBounds(ids[i], &bounds))
            continue;
        RECT r = ToRect(bounds);
        if (clip && (r.right <= clip->left || r.left >= clip->right || r.bottom <= clip->top || r.top >= clip->bottom))
            continue;
        if (!fn(FromDisplay(ids[i]), nullptr, &r, data))
            break;
    }
    SDL_free(ids);
    return TRUE;
}

static void FillDevMode(DEVMODEA *dm, const SDL_DisplayMode &mode)
{
    memset(dm, 0, sizeof(*dm));
    dm->dmSize = sizeof(*dm);
    dm->dmPelsWidth = (DWORD)mode.w;
    dm->dmPelsHeight = (DWORD)mode.h;
    const SDL_PixelFormatDetails *details = SDL_GetPixelFormatDetails(mode.format);
    dm->dmBitsPerPel = details ? details->bits_per_pixel : 32;
    dm->dmDisplayFrequency = (DWORD)(mode.refresh_rate + 0.5f);
    dm->dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL | DM_DISPLAYFREQUENCY;
}

BOOL EnumDisplaySettingsA(LPCSTR, DWORD modeIndex, DEVMODEA *dm)
{
    if (!dm || !EnsureVideo())
        return FALSE;
    const SDL_DisplayID display = SDL_GetPrimaryDisplay();
    if (modeIndex == ENUM_CURRENT_SETTINGS || modeIndex == ENUM_REGISTRY_SETTINGS)
    {
        const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(display);
        if (!mode)
            return FALSE;
        FillDevMode(dm, *mode);
        return TRUE;
    }
    int count = 0;
    SDL_DisplayMode **modes = SDL_GetFullscreenDisplayModes(display, &count);
    const bool ok = modes && (int)modeIndex < count;
    if (ok)
        FillDevMode(dm, *modes[modeIndex]);
    SDL_free(modes);
    return ok;
}

// The desktop mode is changed by putting a window into exclusive fullscreen through the SDL window layer, never
// system-wide. Restoring the desktop mode (a null request) is therefore always satisfied, and a request to set one fails.
LONG ChangeDisplaySettingsA(DEVMODEA *dm, DWORD)
{
    return dm ? -1 /*DISP_CHANGE_FAILED*/ : DISP_CHANGE_SUCCESSFUL;
}

// ---- clipboard ----------------------------------------------------------------------------------------------------
namespace
{
std::mutex g_clipboardLock;
bool g_clipboardOpen = false;
HGLOBAL g_clipboardView = nullptr; // the block GetClipboardData handed out; owned by the "clipboard" until it closes
} // namespace

BOOL OpenClipboard(HWND)
{
    std::lock_guard<std::mutex> lock(g_clipboardLock);
    if (g_clipboardOpen || !EnsureVideo())
    {
        SetError(5);
        return FALSE;
    }
    g_clipboardOpen = true;
    return TRUE;
}

BOOL CloseClipboard()
{
    std::lock_guard<std::mutex> lock(g_clipboardLock);
    if (!g_clipboardOpen)
    {
        SetError(1418); // ERROR_CLIPBOARD_NOT_OPEN
        return FALSE;
    }
    if (g_clipboardView)
    {
        GlobalFree(g_clipboardView);
        g_clipboardView = nullptr;
    }
    g_clipboardOpen = false;
    return TRUE;
}

BOOL EmptyClipboard()
{
    std::lock_guard<std::mutex> lock(g_clipboardLock);
    if (!g_clipboardOpen)
    {
        SetError(1418);
        return FALSE;
    }
    return SDL_ClearClipboardData();
}

HANDLE GetClipboardData(UINT format)
{
    std::lock_guard<std::mutex> lock(g_clipboardLock);
    if (!g_clipboardOpen || format != CF_TEXT)
    {
        SetError(g_clipboardOpen ? kErrorInvalidParameter : 1418);
        return nullptr;
    }
    char *text = SDL_GetClipboardText();
    if (!text || !*text)
    {
        SDL_free(text);
        return nullptr;
    }
    const size_t n = strlen(text);
    if (g_clipboardView)
        GlobalFree(g_clipboardView);
    g_clipboardView = GlobalAlloc(0, n + 1);
    if (g_clipboardView)
        memcpy(g_clipboardView, text, n + 1);
    SDL_free(text);
    return g_clipboardView;
}

// The caller hands the block to the clipboard, which owns it afterwards: the text is copied out and the block freed.
HANDLE SetClipboardData(UINT format, HANDLE mem)
{
    std::lock_guard<std::mutex> lock(g_clipboardLock);
    if (!g_clipboardOpen || format != CF_TEXT || !mem)
    {
        SetError(g_clipboardOpen ? kErrorInvalidParameter : 1418);
        return nullptr;
    }
    const char *text = static_cast<const char *>(GlobalLock(mem));
    if (!text)
        return nullptr;
    const bool ok = SDL_SetClipboardText(text);
    GlobalFree(mem);
    return ok ? mem : nullptr;
}

// ---- message box and shell ----------------------------------------------------------------------------------------
int MessageBoxA(HWND wnd, LPCSTR text, LPCSTR caption, UINT type)
{
    struct Choice { int id; const char *label; };
    std::vector<Choice> choices;
    switch (type & 0xF)
    {
    case MB_OKCANCEL: choices = {{IDOK, "OK"}, {IDCANCEL, "Cancel"}}; break;
    case MB_ABORTRETRYIGNORE: choices = {{IDABORT, "Abort"}, {IDRETRY, "Retry"}, {IDIGNORE, "Ignore"}}; break;
    case MB_YESNOCANCEL: choices = {{IDYES, "Yes"}, {IDNO, "No"}, {IDCANCEL, "Cancel"}}; break;
    case MB_YESNO: choices = {{IDYES, "Yes"}, {IDNO, "No"}}; break;
    case MB_RETRYCANCEL: choices = {{IDRETRY, "Retry"}, {IDCANCEL, "Cancel"}}; break;
    default: choices = {{IDOK, "OK"}}; break;
    }
    int answer = choices.back().id; // what a dismissed or unavailable dialog means: the last (negative) choice
    if (choices.size() == 1)
        answer = IDOK;
    SDL_MessageBoxFlags flags = SDL_MESSAGEBOX_INFORMATION;
    switch (type & 0xF0)
    {
    case MB_ICONERROR: flags = SDL_MESSAGEBOX_ERROR; break;
    case MB_ICONWARNING: case MB_ICONQUESTION: flags = SDL_MESSAGEBOX_WARNING; break;
    default: break;
    }
    std::vector<SDL_MessageBoxButtonData> buttons;
    for (size_t i = 0; i < choices.size(); ++i)
    {
        SDL_MessageBoxButtonData b{};
        b.buttonID = choices[i].id;
        b.text = choices[i].label;
        if (i == 0)
            b.flags |= SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT;
        if (i + 1 == choices.size())
            b.flags |= SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT;
        buttons.push_back(b);
    }
    SDL_MessageBoxData data{};
    data.flags = flags;
    data.window = AsWindow(wnd);
    data.title = caption ? caption : "";
    data.message = text ? text : "";
    data.numbuttons = (int)buttons.size();
    data.buttons = buttons.data();
    int pressed = 0;
    if (SDL_ShowMessageBox(&data, &pressed) && pressed != -1)
        return pressed;
    // No dialog could be shown (no display, or a dedicated server): the text goes to stderr instead.
    fprintf(stderr, "%s: %s\n", caption ? caption : "", text ? text : "");
    return answer;
}

int MessageBoxW(HWND wnd, LPCWSTR text, LPCWSTR caption, UINT type)
{
    char utf8Text[4096], utf8Caption[512];
    if (!WideCharToMultiByte(CP_UTF8, 0, text ? text : L"", -1, utf8Text, sizeof(utf8Text), nullptr, nullptr))
        utf8Text[0] = 0;
    if (!WideCharToMultiByte(CP_UTF8, 0, caption ? caption : L"", -1, utf8Caption, sizeof(utf8Caption), nullptr, nullptr))
        utf8Caption[0] = 0;
    return MessageBoxA(wnd, utf8Text, utf8Caption, type);
}

HINSTANCE ShellExecuteA(HWND, LPCSTR op, LPCSTR file, LPCSTR params, LPCSTR, INT)
{
    // "open" on a URL or a document goes to the desktop's handler (xdg-open); an executable path is run directly.
    if (!file || !*file || (op && strcmp(op, "open") != 0 && strcmp(op, "explore") != 0))
        return (HINSTANCE)(intptr_t)2; // SE_ERR_FNF
    const bool isUrl = strstr(file, "://") != nullptr;
    const bool executable = !isUrl && access(file, X_OK) == 0 && !(params == nullptr && access(file, R_OK) != 0);
    std::vector<std::string> args;
    if (isUrl || !executable)
    {
        args = {"xdg-open", file};
    }
    else
    {
        args.push_back(file);
        if (params && *params)
            args.push_back(params);
    }
    std::vector<char *> argv;
    for (auto &a : args)
        argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    if (posix_spawnp(&pid, argv[0], nullptr, nullptr, argv.data(), environ) != 0)
        return (HINSTANCE)(intptr_t)31; // SE_ERR_NOASSOC
    // Reap the child when it exits without blocking the caller.
    std::thread([pid] { int status; waitpid(pid, &status, 0); }).detach();
    return (HINSTANCE)(intptr_t)42; // any value above 32 is success
}
