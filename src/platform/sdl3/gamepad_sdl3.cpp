// The controllers as SDL 3 reports them.
#include "platform/sdl3/gamepad_sdl3.hpp"

#include "diag/log.hpp"
#include "platform/gamepad.hpp"
#include "platform/platform.hpp"

#include <SDL3/SDL.h>

#include <map>
#include <optional>
#include <string>

namespace ts2::platform {

namespace {

struct Pads {
    std::map<SDL_JoystickID, SDL_Gamepad*> open;
    GamepadTracker tracker;
};

Pads& pads() {
    static Pads all;
    return all;
}

std::optional<PadButton> buttonOf(Uint8 button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return PadButton::South;
    case SDL_GAMEPAD_BUTTON_EAST: return PadButton::East;
    case SDL_GAMEPAD_BUTTON_WEST: return PadButton::West;
    case SDL_GAMEPAD_BUTTON_NORTH: return PadButton::North;
    case SDL_GAMEPAD_BUTTON_BACK: return PadButton::Back;
    case SDL_GAMEPAD_BUTTON_START: return PadButton::Start;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return PadButton::LeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return PadButton::RightStick;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return PadButton::LeftShoulder;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return PadButton::RightShoulder;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return PadButton::Up;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return PadButton::Down;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return PadButton::Left;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return PadButton::Right;
    default: return std::nullopt;
    }
}

std::optional<PadAxis> axisOf(Uint8 axis) {
    switch (axis) {
    case SDL_GAMEPAD_AXIS_LEFTX: return PadAxis::LeftX;
    case SDL_GAMEPAD_AXIS_LEFTY: return PadAxis::LeftY;
    case SDL_GAMEPAD_AXIS_RIGHTX: return PadAxis::RightX;
    case SDL_GAMEPAD_AXIS_RIGHTY: return PadAxis::RightY;
    case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return PadAxis::LeftTrigger;
    case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return PadAxis::RightTrigger;
    default: return std::nullopt;
    }
}

void plugIn(SDL_JoystickID id) {
    if (pads().open.contains(id)) {
        return;
    }
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (pad == nullptr) {
        diag::warning(std::string("controller: it could not be opened: ") + SDL_GetError());
        return;
    }
    pads().open[id] = pad;
    pads().tracker.added(id);
    const char* name = SDL_GetGamepadName(pad);
    diag::info(std::string("controller: plugged in: ") + (name != nullptr ? name : "unnamed"));
}

void pullOut(SDL_JoystickID id) {
    const auto found = pads().open.find(id);
    if (found == pads().open.end()) {
        return;
    }
    SDL_CloseGamepad(found->second);
    pads().open.erase(found);
    pads().tracker.removed(id);
    diag::info("controller: pulled out");
}

} // namespace

void gamepadEvent(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_GAMEPAD_ADDED: plugIn(event.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_REMOVED: pullOut(event.gdevice.which); break;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        if (const auto button = buttonOf(event.gbutton.button)) {
            pads().tracker.button(event.gbutton.which, *button, event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN);
        }
        break;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        if (const auto axis = axisOf(event.gaxis.axis)) {
            pads().tracker.axis(event.gaxis.which, *axis, static_cast<float>(event.gaxis.value) / SDL_JOYSTICK_AXIS_MAX);
        }
        break;
    default: break;
    }
}

// SDL reports the controllers already plugged in as added ones.
void useGamepads() {
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        diag::warning(std::string("controller: support could not be started: ") + SDL_GetError());
    }
}

GamepadFrame takeGamepadFrame() {
    return pads().tracker.take();
}

} // namespace ts2::platform
