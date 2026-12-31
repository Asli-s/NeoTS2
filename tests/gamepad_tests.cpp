// The controller: who is in control, the sticks' dead zones, and what the buttons do.
#include "test_support.hpp"

#include "../app/key_commands.hpp"
#include "../app/pad_controls.hpp"
#include "platform/gamepad.hpp"

#include <cmath>
#include <limits>

namespace {

using app::PadAction;
using app::PadSituation;
using ts2::platform::GamepadTracker;
using ts2::platform::PadAxis;
using ts2::platform::PadButton;
namespace cmd = app::command;

bool near(float a, float b) { return std::abs(a - b) < 0.001f; }

bool does(const PadAction& action, std::uint32_t command, std::int32_t param = 0) {
    return action.what == PadAction::What::Command && action.command.command == command && action.command.param == param;
}

void pressesComeInOrder() {
    GamepadTracker pads;
    pads.button(1, PadButton::South, true);
    CHECK(pads.take().presses.empty());  // not plugged in
    pads.added(1);
    pads.button(1, PadButton::South, true);
    pads.button(1, PadButton::South, true);
    pads.button(1, PadButton::South, false);
    const auto frame = pads.take();
    CHECK(frame.presses.size() == 2 && frame.presses[0].down && !frame.presses[1].down);
    CHECK(pads.take().presses.empty());
}

void pullingOutLetsGo() {
    GamepadTracker pads;
    pads.added(1);
    pads.button(1, PadButton::South, true);
    pads.axis(1, PadAxis::LeftX, 1);
    CHECK(pads.take().axis(PadAxis::LeftX) == 1);
    pads.removed(1);
    const auto frame = pads.take();
    CHECK(frame.presses.size() == 1 && frame.presses[0].button == PadButton::South && !frame.presses[0].down);
    CHECK(frame.axis(PadAxis::LeftX) == 0);
    // Pulling it out twice, or one never seen, does nothing.
    pads.removed(1);
    pads.removed(7);
    CHECK(pads.take().presses.empty());
}

void lastTouchedIsInControl() {
    GamepadTracker pads;
    pads.added(1);
    pads.added(2);
    pads.button(1, PadButton::South, true);
    (void)pads.take();
    // A stick at rest a little off its middle doesn't take control.
    pads.axis(2, PadAxis::LeftX, 0.1f);
    CHECK(pads.take().axis(PadAxis::LeftX) == 0);
    pads.button(2, PadButton::East, true);
    const auto frame = pads.take();
    CHECK(frame.presses.size() == 2 && frame.presses[0].button == PadButton::South && !frame.presses[0].down);
    CHECK(frame.presses.size() == 2 && frame.presses[1].button == PadButton::East && frame.presses[1].down);
    // Letting go on the first one is no longer news, and pushing its stick takes control back.
    pads.button(1, PadButton::South, false);
    CHECK(pads.take().presses.empty());
    pads.axis(1, PadAxis::RightY, -0.8f);
    CHECK(near(pads.take().axis(PadAxis::RightY), -0.8f));
    // Pulling out the one not in control changes nothing.
    pads.removed(2);
    CHECK(near(pads.take().axis(PadAxis::RightY), -0.8f));
}

void brokenAxesCountAsRest() {
    GamepadTracker pads;
    pads.added(1);
    pads.axis(1, PadAxis::LeftX, 1);
    pads.axis(1, PadAxis::LeftX, std::numeric_limits<float>::quiet_NaN());
    CHECK(pads.take().axis(PadAxis::LeftX) == 0);
    pads.axis(1, PadAxis::LeftX, -5);
    CHECK(pads.take().axis(PadAxis::LeftX) == -1);
    const auto stick = app::padStick(std::numeric_limits<float>::quiet_NaN(), 0);
    CHECK(stick[0] == 0 && stick[1] == 0);
    CHECK(app::padTrigger(std::numeric_limits<float>::quiet_NaN()) == 0);
}

void sticksHaveDeadZones() {
    const auto rest = app::padStick(0.12f, -0.12f);
    CHECK(rest[0] == 0 && rest[1] == 0);
    const auto full = app::padStick(0, 1);
    CHECK(full[0] == 0 && near(full[1], 1));
    // A corner is no faster than a straight push, and keeps its direction.
    const auto corner = app::padStick(-1, 1);
    CHECK(near(std::hypot(corner[0], corner[1]), 1) && near(corner[0], -corner[1]));
    const auto light = app::padStick(0.25f, 0);
    CHECK(light[0] > 0 && light[0] < 0.1f);
    CHECK(app::padTrigger(0.05f) == 0 && near(app::padTrigger(1), 1));
}

void pointerAimsFinely() {
    const auto full = app::padPointerMove({1, 0}, 0.5f, 1000), half = app::padPointerMove({0.5f, 0}, 0.5f, 1000);
    CHECK(full[0] > 0 && full[1] == 0 && near(half[0], full[0] / 4));
    const auto up = app::padPointerMove({0, -1}, 0.5f, 1000);
    CHECK(up[0] == 0 && near(up[1], -full[0]));
}

void buttonsInLiveMode() {
    PadSituation live;
    live.inLot = true;
    CHECK(app::padPressed(PadButton::South, live).what == PadAction::What::Click);
    CHECK(app::padPressed(PadButton::East, live).what == PadAction::What::Back);
    CHECK(does(app::padPressed(PadButton::West, live), cmd::kPause));
    CHECK(does(app::padPressed(PadButton::North, live), cmd::kNextSim));
    CHECK(does(app::padPressed(PadButton::LeftStick, live), cmd::kCenterOnSim));
    CHECK(does(app::padPressed(PadButton::RightStick, live), cmd::kNextWallMode, -1));
    live.wallMode = 0;
    CHECK(does(app::padPressed(PadButton::RightStick, live), cmd::kNextWallMode, 3));
    CHECK(does(app::padPressed(PadButton::Up, live), cmd::kNextFloor, 1));
    CHECK(does(app::padPressed(PadButton::Down, live), cmd::kNextFloor, -1));
    CHECK(does(app::padPressed(PadButton::Start, live), cmd::kSetMode, 4));
    // The speed stops at both ends, and a paused game only goes on.
    CHECK(app::padPressed(PadButton::Left, live).what == PadAction::What::Nothing);
    CHECK(does(app::padPressed(PadButton::Right, live), cmd::kSpeed, 1));
    live.speed = 2;
    CHECK(app::padPressed(PadButton::Right, live).what == PadAction::What::Nothing);
    CHECK(does(app::padPressed(PadButton::Left, live), cmd::kSpeed, 1));
    live.paused = true;
    CHECK(does(app::padPressed(PadButton::Right, live), cmd::kPause));
    CHECK(app::padPressed(PadButton::Left, live).what == PadAction::What::Nothing);
}

void buttonsInBuyAndBuildMode() {
    PadSituation buy;
    buy.inLot = true;
    buy.mode = 1;
    CHECK(does(app::padPressed(PadButton::North, buy), cmd::kUndo));
    CHECK(app::padPressed(PadButton::West, buy).what == PadAction::What::Nothing);
    CHECK(does(app::padPressed(PadButton::LeftShoulder, buy), cmd::kStartRotateLeft));
    buy.objectInHand = true;
    CHECK(does(app::padPressed(PadButton::West, buy), cmd::kDeleteObject));
    CHECK(does(app::padPressed(PadButton::LeftShoulder, buy), cmd::kRotateObject, 1));
    CHECK(does(app::padPressed(PadButton::RightShoulder, buy), cmd::kRotateObject, -1));
    CHECK(does(app::padReleased(PadButton::RightShoulder), cmd::kStopRotateRight));
}

// Live, Buy, Build and round again. Options goes back to Live.
void viewButtonChangesMode() {
    PadSituation now;
    now.inLot = true;
    for (const auto& [from, to] : {std::pair{0, 1}, std::pair{1, 2}, std::pair{2, 0}, std::pair{4, 0}}) {
        now.mode = from;
        CHECK(does(app::padPressed(PadButton::Back, now), cmd::kSetMode, to));
    }
}

void neighborhoodHasTheCameraAndClicks() {
    const PadSituation hood;
    CHECK(app::padPressed(PadButton::South, hood).what == PadAction::What::Click);
    CHECK(does(app::padPressed(PadButton::RightShoulder, hood), cmd::kStartRotateRight));
    for (const PadButton lotOnly : {PadButton::West, PadButton::North, PadButton::Back, PadButton::Start, PadButton::Up}) {
        CHECK(app::padPressed(lotOnly, hood).what == PadAction::What::Nothing);
    }
}

} // namespace

std::vector<Test> gamepadTests() {
    return {
        {"controller presses come in order", pressesComeInOrder},
        {"pulling a controller out lets go", pullingOutLetsGo},
        {"the last touched controller is in control", lastTouchedIsInControl},
        {"broken controller axes count as rest", brokenAxesCountAsRest},
        {"sticks have dead zones", sticksHaveDeadZones},
        {"the controller's pointer aims finely", pointerAimsFinely},
        {"controller buttons in Live mode", buttonsInLiveMode},
        {"controller buttons in Buy and Build mode", buttonsInBuyAndBuildMode},
        {"the View button changes mode", viewButtonChangesMode},
        {"controller buttons in the neighborhood", neighborhoodHasTheCameraAndClicks},
    };
}
