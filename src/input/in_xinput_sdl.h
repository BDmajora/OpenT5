#pragma once

#include <cstdint>

// Call on the SDL event thread. Refresh after gamepad add/remove events, then use the XInput API to poll.
bool SDLXInput_Init();
void SDLXInput_Refresh();
void SDLXInput_Shutdown();

// Maps a connected XInput slot to its SDL joystick instance ID, or 0 if the slot is empty.
uint32_t SDLXInput_GamepadId(uint32_t user);
