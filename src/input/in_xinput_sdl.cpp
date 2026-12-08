#include "in_xinput_sdl.h"
#if defined(_WIN32)
#include <windows.h>
#include <xinput.h>
#else
#include "in_xinput_api.h"
#endif

#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <mutex>

namespace
{

constexpr DWORD invalidParameter = 87;
constexpr WORD rumbleSupported = 0x0001;
constexpr Uint32 rumbleDuration = 60000;
constexpr Uint32 rumbleRefresh = rumbleDuration / 2;

struct Pad
{
    SDL_Gamepad *handle = nullptr;
    SDL_JoystickID id = 0;
    XINPUT_STATE lastState{};
    XINPUT_VIBRATION vibration{};
    Uint64 nextRumble = 0;
    bool vibrationRequested = false;
};

std::array<Pad, XUSER_MAX_COUNT> pads;
std::mutex inputMutex;
bool initialized = false;
bool enabled = true;

struct Button
{
    SDL_GamepadButton sdl;
    WORD xinput;
};

constexpr Button buttons[] = {
    {SDL_GAMEPAD_BUTTON_DPAD_UP, XINPUT_GAMEPAD_DPAD_UP},
    {SDL_GAMEPAD_BUTTON_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_DOWN},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_LEFT},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, XINPUT_GAMEPAD_DPAD_RIGHT},
    {SDL_GAMEPAD_BUTTON_START, XINPUT_GAMEPAD_START},
    {SDL_GAMEPAD_BUTTON_BACK, XINPUT_GAMEPAD_BACK},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, XINPUT_GAMEPAD_LEFT_THUMB},
    {SDL_GAMEPAD_BUTTON_RIGHT_STICK, XINPUT_GAMEPAD_RIGHT_THUMB},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, XINPUT_GAMEPAD_LEFT_SHOULDER},
    {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER},
    {SDL_GAMEPAD_BUTTON_SOUTH, XINPUT_GAMEPAD_A},
    {SDL_GAMEPAD_BUTTON_EAST, XINPUT_GAMEPAD_B},
    {SDL_GAMEPAD_BUTTON_WEST, XINPUT_GAMEPAD_X},
    {SDL_GAMEPAD_BUTTON_NORTH, XINPUT_GAMEPAD_Y},
};

bool Connected(const Pad &pad)
{
    return pad.handle && SDL_GamepadConnected(pad.handle);
}

bool HasRumble(SDL_Gamepad *pad)
{
    return SDL_GetBooleanProperty(SDL_GetGamepadProperties(pad), SDL_PROP_GAMEPAD_CAP_RUMBLE_BOOLEAN, false);
}

void ApplyRumble(Pad &pad)
{
    const XINPUT_VIBRATION vibration = enabled ? pad.vibration : XINPUT_VIBRATION{};
    const bool active = vibration.wLeftMotorSpeed || vibration.wRightMotorSpeed;
    pad.nextRumble = 0;
    if (HasRumble(pad.handle) && SDL_RumbleGamepad(pad.handle, vibration.wLeftMotorSpeed, vibration.wRightMotorSpeed,
                                                  active ? rumbleDuration : 0) && active)
        pad.nextRumble = SDL_GetTicks() + rumbleRefresh;
}

void Close(Pad &pad)
{
    if (pad.handle)
    {
        if (pad.nextRumble && Connected(pad) && HasRumble(pad.handle))
            SDL_RumbleGamepad(pad.handle, 0, 0, 0);
        SDL_CloseGamepad(pad.handle);
    }
    pad = {};
}

void Refresh()
{
    for (auto &pad : pads)
        if (pad.handle && !Connected(pad))
            Close(pad);

    int count = 0;
    const std::unique_ptr<SDL_JoystickID, decltype(&SDL_free)> ids(SDL_GetGamepads(&count), SDL_free);
    if (!ids)
        return;
    for (int i = 0; i < count; ++i)
    {
        const SDL_JoystickID id = ids.get()[i];
        if (std::any_of(pads.begin(), pads.end(), [id](const Pad &pad) { return pad.id == id; }))
            continue;
        const auto slot = std::find_if(pads.begin(), pads.end(), [](const Pad &pad) { return !pad.handle; });
        if (slot == pads.end())
            break;
        if (auto *gamepad = SDL_OpenGamepad(id))
        {
            slot->handle = gamepad;
            slot->id = id;
            slot->lastState.dwPacketNumber = 1;
        }
    }
}

XINPUT_GAMEPAD ReadState(SDL_Gamepad *pad)
{
    XINPUT_GAMEPAD state{};
    for (const auto &button : buttons)
        if (SDL_GetGamepadButton(pad, button.sdl))
            state.wButtons |= button.xinput;
    const auto axis = [pad](SDL_GamepadAxis axis) { return SDL_GetGamepadAxis(pad, axis); };
    const auto vertical = [&](SDL_GamepadAxis input) { return static_cast<SHORT>(-std::max<int>(axis(input), -32767)); };
    const auto trigger = [&](SDL_GamepadAxis input) { return static_cast<BYTE>((axis(input) * 255 + 16383) / 32767); };
    state.sThumbLX = axis(SDL_GAMEPAD_AXIS_LEFTX);
    state.sThumbLY = vertical(SDL_GAMEPAD_AXIS_LEFTY);
    state.sThumbRX = axis(SDL_GAMEPAD_AXIS_RIGHTX);
    state.sThumbRY = vertical(SDL_GAMEPAD_AXIS_RIGHTY);
    state.bLeftTrigger = trigger(SDL_GAMEPAD_AXIS_LEFT_TRIGGER);
    state.bRightTrigger = trigger(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER);
    return state;
}

} // namespace

bool SDLXInput_Init()
{
    const std::lock_guard lock(inputMutex);
    if (!initialized)
        initialized = SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    if (initialized)
        Refresh();
    return initialized;
}

void SDLXInput_Refresh()
{
    const std::lock_guard lock(inputMutex);
    if (initialized)
        Refresh();
}

void SDLXInput_Shutdown()
{
    const std::lock_guard lock(inputMutex);
    if (!initialized)
        return;
    for (auto &pad : pads)
        Close(pad);
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    initialized = false;
    enabled = true;
}

uint32_t SDLXInput_GamepadId(uint32_t user)
{
    const std::lock_guard lock(inputMutex);
    return user < pads.size() && Connected(pads[user]) ? pads[user].id : 0;
}

#if !defined(_WIN32)
DWORD XInputGetState(DWORD user, XINPUT_STATE *state)
{
    if (user >= pads.size() || !state)
        return invalidParameter;
    const std::lock_guard lock(inputMutex);
    auto &pad = pads[user];
    if (!Connected(pad))
        return ERROR_DEVICE_NOT_CONNECTED;

    if (pad.nextRumble && SDL_GetTicks() >= pad.nextRumble)
        ApplyRumble(pad);
    const XINPUT_GAMEPAD current = enabled ? ReadState(pad.handle) : XINPUT_GAMEPAD{};
    static_assert(sizeof(XINPUT_GAMEPAD) == 12, "XINPUT_GAMEPAD unexpectedly contains padding");
    if (std::memcmp(&pad.lastState.Gamepad, &current, sizeof(current)) != 0)
    {
        pad.lastState.Gamepad = current;
        ++pad.lastState.dwPacketNumber;
    }
    *state = pad.lastState;
    return ERROR_SUCCESS;
}

DWORD XInputSetState(DWORD user, XINPUT_VIBRATION *vibration)
{
    if (user >= pads.size() || !vibration)
        return invalidParameter;
    const std::lock_guard lock(inputMutex);
    auto &pad = pads[user];
    if (!Connected(pad))
        return ERROR_DEVICE_NOT_CONNECTED;
    pad.vibration = *vibration;
    pad.vibrationRequested = true;
    if (enabled)
        ApplyRumble(pad);
    return ERROR_SUCCESS;
}

DWORD XInputGetCapabilities(DWORD user, DWORD flags, XINPUT_CAPABILITIES *capabilities)
{
    if (user >= pads.size() || (flags & ~XINPUT_FLAG_GAMEPAD) || !capabilities)
        return invalidParameter;
    const std::lock_guard lock(inputMutex);
    auto *pad = pads[user].handle;
    if (!Connected(pads[user]))
        return ERROR_DEVICE_NOT_CONNECTED;
    XINPUT_CAPABILITIES caps{};
    caps.Type = XINPUT_DEVTYPE_GAMEPAD;
    caps.SubType = XINPUT_DEVSUBTYPE_GAMEPAD;
    for (const auto &button : buttons)
        if (SDL_GamepadHasButton(pad, button.sdl))
            caps.Gamepad.wButtons |= button.xinput;
    const auto has = [pad](SDL_GamepadAxis axis) { return SDL_GamepadHasAxis(pad, axis); };
    caps.Gamepad.sThumbLX = has(SDL_GAMEPAD_AXIS_LEFTX) ? 32767 : 0;
    caps.Gamepad.sThumbLY = has(SDL_GAMEPAD_AXIS_LEFTY) ? 32767 : 0;
    caps.Gamepad.sThumbRX = has(SDL_GAMEPAD_AXIS_RIGHTX) ? 32767 : 0;
    caps.Gamepad.sThumbRY = has(SDL_GAMEPAD_AXIS_RIGHTY) ? 32767 : 0;
    caps.Gamepad.bLeftTrigger = has(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) ? 255 : 0;
    caps.Gamepad.bRightTrigger = has(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) ? 255 : 0;
    if (HasRumble(pad))
    {
        caps.Flags = rumbleSupported;
        caps.Vibration = {65535, 65535};
    }
    *capabilities = caps;
    return ERROR_SUCCESS;
}

void XInputEnable(BOOL enable)
{
    const std::lock_guard lock(inputMutex);
    if (enabled == (enable != 0))
        return;
    enabled = enable != 0;
    for (auto &pad : pads)
        if (pad.vibrationRequested && Connected(pad))
            ApplyRumble(pad);
}
#endif
