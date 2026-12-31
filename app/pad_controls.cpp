#include "pad_controls.hpp"

#include "key_commands.hpp"

#include <algorithm>
#include <cmath>

namespace app {

namespace {

using ts2::platform::PadButton;
using What = PadAction::What;

constexpr float kStickDeadZone = 0.2f, kTriggerDeadZone = 0.1f;
constexpr float kFullPush = 0.95f;
// Window heights a second with the stick pushed all the way.
constexpr float kPointerSpeed = 1.2f;

// How far `pushed` is from the dead zone's edge (0) to a full push (1).
float pastDeadZone(float pushed, float deadZone) {
    return std::clamp((pushed - deadZone) / (kFullPush - deadZone), 0.0f, 1.0f);
}

PadAction sends(std::uint32_t id, std::int32_t param = 0) {
    return {What::Command, {id, param}};
}

// The steps slower (-1) or faster (1). A faster step while paused only goes on.
PadAction speedStep(int step, const PadSituation& now) {
    if (now.paused) {
        return step > 0 ? sends(command::kPause) : PadAction{};
    }
    const int speed = std::clamp(now.speed + step, 0, 2);
    return speed != now.speed ? sends(command::kSpeed, speed) : PadAction{};
}

PadAction pressedInLot(PadButton button, const PadSituation& now) {
    const bool live = now.mode == 0, buyOrBuild = now.mode == 1 || now.mode == 2;
    switch (button) {
    case PadButton::West:
        return now.objectInHand ? sends(command::kDeleteObject) : live ? sends(command::kPause) : PadAction{};
    case PadButton::North:
        return buyOrBuild ? sends(command::kUndo) : live ? sends(command::kNextSim) : PadAction{};
    case PadButton::Up: return sends(command::kNextFloor, 1);
    case PadButton::Down: return sends(command::kNextFloor, -1);
    case PadButton::Left: return live ? speedStep(-1, now) : PadAction{};
    case PadButton::Right: return live ? speedStep(1, now) : PadAction{};
    case PadButton::LeftStick: return live ? sends(command::kCenterOnSim) : PadAction{};
    // One button for all four modes, so from walls down it goes back to the roofs.
    case PadButton::RightStick: return sends(command::kNextWallMode, now.wallMode > 0 ? -1 : 3);
    case PadButton::Back: return sends(command::kSetMode, buyOrBuild ? (now.mode + 1) % 3 : live ? 1 : 0);
    case PadButton::Start: return sends(command::kSetMode, 4);
    default: return {};
    }
}

} // namespace

std::array<float, 2> padStick(float x, float y) {
    const float pushed = std::hypot(x, y);
    const float length = pastDeadZone(pushed, kStickDeadZone);
    // Also catches a push that isn't a number.
    if (!(length > 0)) {
        return {0, 0};
    }
    return {x / pushed * length, y / pushed * length};
}

float padTrigger(float value) {
    const float pushed = pastDeadZone(value, kTriggerDeadZone);
    return pushed > 0 ? pushed : 0;
}

std::array<float, 2> padPointerMove(const std::array<float, 2>& stick, float seconds, float windowHeight) {
    const float reach = std::hypot(stick[0], stick[1]) * kPointerSpeed * windowHeight * seconds;
    return {stick[0] * reach, stick[1] * reach};
}

PadAction padPressed(PadButton button, const PadSituation& now) {
    switch (button) {
    case PadButton::South: return {What::Click, {}};
    case PadButton::East: return {What::Back, {}};
    // As the "," and "." keys, which turn the object in hand instead of the camera.
    case PadButton::LeftShoulder:
        return now.objectInHand ? sends(command::kRotateObject, 1) : sends(command::kStartRotateLeft);
    case PadButton::RightShoulder:
        return now.objectInHand ? sends(command::kRotateObject, -1) : sends(command::kStartRotateRight);
    default: return now.inLot ? pressedInLot(button, now) : PadAction{};
    }
}

PadAction padReleased(PadButton button) {
    switch (button) {
    case PadButton::South: return {What::Click, {}};
    case PadButton::East: return {What::Back, {}};
    case PadButton::LeftShoulder: return sends(command::kStopRotateLeft);
    case PadButton::RightShoulder: return sends(command::kStopRotateRight);
    default: return {};
    }
}

} // namespace app
