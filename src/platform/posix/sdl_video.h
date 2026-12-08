#pragma once

#include <SDL3/SDL_video.h>

#include <string>
#include <vector>

// Starts SDL's video subsystem once for the whole process (the render window and the Win32 desktop bridge share it).
// On Wayland SDL cannot know which monitor the desktop calls its main one, so on KDE Plasma the output priorities
// from kwinoutputconfig.json are handed to SDL (SDL_HINT_VIDEO_DISPLAY_PRIORITY): SDL_GetPrimaryDisplay() is then the
// monitor KDE's display settings name as primary, and SDL_GetDisplays() lists the monitors in KDE's priority order.
// A user-set SDL_VIDEO_DISPLAY_PRIORITY environment variable is left alone.
bool Sys_StartSdlVideo();

// The display the game uses: 0 = the main monitor, n = the n-th display in SDL's order (KDE's priority order on
// Plasma), the main monitor when there is no such display.
SDL_DisplayID Sys_SdlGameDisplay(int monitor);

namespace sdl_video_detail
{
struct KdeOutput
{
    std::string connector; // "DP-1"
    int x = 0, y = 0;      // logical desktop position
    int priority = 0;      // 1 = main monitor
};

// The enabled outputs of the KDE setup whose output positions are exactly `positions` (the displays connected now),
// sorted by priority; empty when the file names no such setup or cannot be read. Exposed for tests.
std::vector<KdeOutput> KdeOutputsFor(const std::string &kwinOutputConfigJson, const std::vector<SDL_Point> &positions);

// "DP-1,HDMI-A-1,DP-2" for SDL_HINT_VIDEO_DISPLAY_PRIORITY.
std::string PriorityHint(const std::vector<KdeOutput> &outputs);
}
