#include <input/in_xinput_api.h>
#include <input/in_xinput_sdl.h>
#include <SDL3/SDL.h>

#include <cstdio>
#include <cstdlib>

static void Check(bool ok, const char *what)
{
    if (!ok)
    {
        std::fprintf(stderr, "FAIL: %s (%s)\n", what, SDL_GetError());
        std::exit(1);
    }
}

int main()
{
    Check(SDL_Init(SDL_INIT_VIDEO) && SDLXInput_Init(), "start SDL input");
    XINPUT_VIBRATION last{};
    SDL_VirtualJoystickDesc desc;
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.userdata = &last;
    desc.Rumble = [](void *data, Uint16 left, Uint16 right) {
        *static_cast<XINPUT_VIBRATION *>(data) = {left, right};
        return true;
    };
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&desc);
    Check(id != 0, "attach a virtual gamepad");
    SDL_Joystick *joystick = SDL_OpenJoystick(id);
    Check(joystick != nullptr, "open virtual input controls");
    SDLXInput_Refresh();
    DWORD slot = 0;
    while (slot < XUSER_MAX_COUNT && SDLXInput_GamepadId(slot) != id)
        ++slot;
    Check(slot < XUSER_MAX_COUNT, "assign the virtual gamepad to a slot");
    XINPUT_STATE before{};
    Check(XInputGetState(slot, &before) == ERROR_SUCCESS, "read the attached gamepad");
    Check(XInputGetState(XUSER_MAX_COUNT, &before) == 87, "reject an invalid slot");
    Check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true) &&
          SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, -32768) &&
          SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767), "send controls");
    SDL_UpdateGamepads();
    XINPUT_STATE pressed{};
    Check(XInputGetState(slot, &pressed) == ERROR_SUCCESS && pressed.Gamepad.wButtons == XINPUT_GAMEPAD_A &&
          pressed.Gamepad.sThumbLY == 32767 && pressed.Gamepad.bLeftTrigger == 255 &&
          pressed.dwPacketNumber != before.dwPacketNumber, "map button, stick, trigger and packet change");
    Check(XInputGetState(slot, &before) == ERROR_SUCCESS && before.dwPacketNumber == pressed.dwPacketNumber,
          "unchanged input retains its packet number");
    XINPUT_CAPABILITIES caps{};
    Check(XInputGetCapabilities(slot, XINPUT_FLAG_GAMEPAD, &caps) == ERROR_SUCCESS &&
          (caps.Gamepad.wButtons & XINPUT_GAMEPAD_A) && caps.Vibration.wLeftMotorSpeed == 65535, "report capabilities");

    XINPUT_VIBRATION vibration{1000, 2000};
    Check(XInputSetState(slot, &vibration) == ERROR_SUCCESS && last.wLeftMotorSpeed == 1000 && last.wRightMotorSpeed == 2000,
          "forward vibration to SDL");
    XInputEnable(FALSE);
    Check(last.wLeftMotorSpeed == 0 && last.wRightMotorSpeed == 0 && XInputGetState(slot, &before) == ERROR_SUCCESS &&
          before.Gamepad.wButtons == 0 && before.Gamepad.sThumbLY == 0 && before.Gamepad.bLeftTrigger == 0,
          "disabled input reports neutral controls and stops vibration");
    vibration = {3000, 4000};
    Check(XInputSetState(slot, &vibration) == ERROR_SUCCESS && last.wLeftMotorSpeed == 0, "queue vibration while disabled");
    XInputEnable(TRUE);
    Check(last.wLeftMotorSpeed == 3000 && last.wRightMotorSpeed == 4000 && XInputGetState(slot, &before) == ERROR_SUCCESS &&
          before.Gamepad.wButtons == XINPUT_GAMEPAD_A, "restore controls and the most recent vibration request");

    XINPUT_VIBRATION secondVibration{};
    desc.userdata = &secondVibration;
    const SDL_JoystickID secondId = SDL_AttachVirtualJoystick(&desc);
    Check(secondId != 0 && secondId != id, "attach a second controller with its own ID");
    SDLXInput_Refresh();
    DWORD secondSlot = 0;
    while (secondSlot < XUSER_MAX_COUNT && SDLXInput_GamepadId(secondSlot) != secondId)
        ++secondSlot;
    Check(secondSlot < XUSER_MAX_COUNT && secondSlot != slot && SDLXInput_GamepadId(slot) == id,
          "adding a controller retains the first controller's slot");
    SDL_CloseJoystick(joystick);
    Check(SDL_DetachVirtualJoystick(id), "detach the gamepad");
    SDLXInput_Refresh();
    Check(SDLXInput_GamepadId(slot) != id && XInputGetState(slot, &before) == ERROR_DEVICE_NOT_CONNECTED,
          "report a disconnected gamepad");
    Check(SDLXInput_GamepadId(secondSlot) == secondId && XInputGetState(secondSlot, &before) == ERROR_SUCCESS,
          "keep a connected controller in place when another disconnects");
    const SDL_JoystickID replacement = SDL_AttachVirtualJoystick(&desc);
    SDLXInput_Refresh();
    Check(replacement != 0 && replacement != id && SDLXInput_GamepadId(slot) == replacement &&
          SDLXInput_GamepadId(secondSlot) == secondId, "give a reconnected controller a fresh ID and reuse the free slot");
    Check(SDL_DetachVirtualJoystick(replacement) && SDL_DetachVirtualJoystick(secondId), "remove both remaining controllers");
    SDLXInput_Shutdown();
    SDL_Quit();
    std::puts("PASS: SDL XInput connection, controls and rumble");
}
