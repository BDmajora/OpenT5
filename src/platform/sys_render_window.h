#pragma once

namespace rhi
{
enum class Backend : unsigned char;
struct SurfaceDesc;
}

struct SysRenderWindowMode
{
    int width, height;
    int x, y;
    bool fullscreen, borderless; // either one covers the screen; width and height stay the size the game draws at
    int monitor = 0;             // r_monitor: 0 the main monitor, n the n-th display; a window's x, y are relative to it
};

struct SysRenderMouse
{
    int x, y, dx, dy;
};

bool Sys_GetRenderDesktopMode(SysRenderWindowMode &mode, int &refreshRate);
void Sys_PrepareRenderWindow(const char *title, const SysRenderWindowMode &mode);
bool Sys_SelectRenderWindow(rhi::Backend backend, rhi::SurfaceDesc &surface, void *context);
void *Sys_GetRenderWindow();
void Sys_ShowRenderWindow();
// The picture's width/height ratio on screen, which places it (and so the mouse cursor) in a window of another shape.
void Sys_SetRenderPictureAspect(float aspect);
void Sys_ResizeRenderWindow(const SysRenderWindowMode &mode);
void Sys_DestroyRenderWindow();
void Sys_PumpRenderWindow();
bool Sys_ReadRenderMouse(SysRenderMouse &mouse);
void Sys_SetRelativeRenderMouse(bool relative);
