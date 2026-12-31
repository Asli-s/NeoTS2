// The controller in the game. Its stick moves the mouse pointer and its buttons send the events and
// key commands the mouse and keyboard would, so every window and tool works with it as it is.
#include "game.hpp"

#include "key_commands.hpp"
#include "pad_controls.hpp"

#include "platform/platform.hpp"

#include <algorithm>
#include <cmath>

namespace pf = ts2::platform;

namespace app {

namespace {

// A trigger pulled all the way zooms at half the speed of the puck's zoom buttons.
constexpr float kPadZoomSpeed = 0.5f;
// A longer frame (a load, a stall) doesn't throw the pointer across the screen.
constexpr float kLongestFrame = 0.1f;

} // namespace

// Whether an object, a lot or the wall tool's octagonal room takes the turn keys instead of the camera.
bool Game::turnsHeld() const {
    if (inLot_) {
        return (lotLife_ && buyHand_.carrying() && lotUi_.handMode()) || (wallToolOn() && wallTurnKeys_);
    }
    return inNeighborhood_ && (moveLot_.lot != 0 || placeLot_.carrying());
}

void Game::updateGamepad() {
    if (!options_.gamepad) {
        return;
    }
    const std::uint64_t now = pf::ticksNs();
    const float seconds = std::min(kLongestFrame, static_cast<float>(now - padTime_) / 1e9f);
    padTime_ = now;
    const pf::GamepadFrame pad = pf::takeGamepadFrame();
    for (const auto& press : pad.presses) {
        gamepadButton(press.button, press.down);
    }
    const bool focused = pf::firstWindowFocused();
    movePadPointer(focused ? padStick(pad.axis(pf::PadAxis::LeftX), pad.axis(pf::PadAxis::LeftY)) : std::array<float, 2>{}, seconds);
    orbit_.padScroll = focused ? padStick(pad.axis(pf::PadAxis::RightX), pad.axis(pf::PadAxis::RightY)) : std::array<float, 2>{};
    orbit_.padZoom = focused ? (padTrigger(pad.axis(pf::PadAxis::LeftTrigger)) - padTrigger(pad.axis(pf::PadAxis::RightTrigger))) * kPadZoomSpeed : 0;
    if (inNeighborhood_ && (orbit_.padScroll != std::array<float, 2>{} || orbit_.padZoom != 0)) {
        endHoodFlight();
        if (hoodDrift_) {
            hoodDrift_->interrupt();
        }
    }
}

// The pointer moves by whole pixels, so what is left of each move waits for the next one.
void Game::movePadPointer(const std::array<float, 2>& stick, float seconds) {
    if (stick == std::array<float, 2>{}) {
        padPointerRest_ = {0, 0};
        return;
    }
    std::array<float, 2> at{};
    pf::mousePosition(at[0], at[1]);
    const std::array<float, 2> start = at, size{static_cast<float>(width_), static_cast<float>(height_)};
    const auto move = padPointerMove(stick, seconds, size[1]);
    for (std::size_t k = 0; k < 2; ++k) {
        const float wanted = at[k] + padPointerRest_[k] + move[k];
        at[k] = std::clamp(std::round(wanted), 0.0f, std::max(size[k] - 1, 0.0f));
        padPointerRest_[k] = std::clamp(wanted - at[k], -0.5f, 0.5f);
    }
    if (at != start) {
        pf::warpMouseInFirstWindow(at[0], at[1]);
    }
}

void Game::gamepadButton(pf::PadButton button, bool down) {
    PadSituation now;
    now.inLot = inLot_;
    now.objectInHand = turnsHeld();
    if (inLot_) {
        using Mode = app::LotUi::Mode;
        const Mode mode = lotUi_.mode();
        now.mode = mode == Mode::Live ? 0 : mode == Mode::Buy ? 1 : mode == Mode::Build ? 2 : 4;
        now.wallMode = lotView_.wallMode();
    }
    if (lotLife_) {
        const auto speed = lotLife_->speed();
        now.speed = speed == ts2::sim::Speed::Ultra ? 2 : speed == ts2::sim::Speed::High ? 1 : 0;
        now.paused = lotLife_->paused();
    }
    const PadAction action = down ? padPressed(button, now) : padReleased(button);
    pf::Event e;
    switch (action.what) {
    case PadAction::What::Nothing: return;
    case PadAction::What::Click:
        e.type = down ? pf::Event::Type::MouseDown : pf::Event::Type::MouseUp;
        e.button = pf::MouseButton::Left;
        pf::mousePosition(e.x, e.y);
        padClicking_ = down;
        handleEvent(e);
        return;
    case PadAction::What::Back:
        e.type = down ? pf::Event::Type::KeyDown : pf::Event::Type::KeyUp;
        e.key = e.scancode = pf::Key::Escape;
        handleEvent(e);
        return;
    case PadAction::What::Command:
        // A key event with the command already found, so it passes whatever a key press would.
        e.type = down ? pf::Event::Type::KeyDown : pf::Event::Type::KeyUp;
        padCommand_ = action.command;
        handleEvent(e);
        padCommand_.reset();
        return;
    }
}

// The system doesn't know the controller holds the mouse button, so its moves don't say so.
void Game::addPadClick(pf::Event& e) const {
    if (padClicking_ && e.type == pf::Event::Type::MouseMotion) {
        e.buttons |= static_cast<std::uint8_t>(1u << static_cast<unsigned>(pf::MouseButton::Left));
    }
}

} // namespace app
