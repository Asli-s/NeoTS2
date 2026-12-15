// What the controller's sticks and buttons do. Not in the original game, which has no controller
// support. Nothing here needs a controller or the game, so it can be tested alone.
#pragma once

#include "platform/gamepad.hpp"
#include "ui/accelerators.hpp"

#include <array>

namespace app {

// A stick's place with its dead zone taken out: 0 near the middle, then growing evenly to a length
// of 1 just before the rim, which a worn stick may not reach.
std::array<float, 2> padStick(float x, float y);
// A trigger from 0 to 1, its dead zone taken out the same way.
float padTrigger(float value);

// How far the pointer goes in `seconds` with the stick at `stick` (from padStick), in a window
// `windowHeight` high. It grows with the square of the push, so a light one aims finely.
std::array<float, 2> padPointerMove(const std::array<float, 2>& stick, float seconds, float windowHeight);

// Where the game is, as far as the buttons care.
struct PadSituation {
    bool inLot = false;
    int mode = 0;  // the lot's mode by the key tables' number: 0 Live, 1 Buy, 2 Build, 4 Options
    bool objectInHand = false;
    bool paused = false;
    int speed = 0;  // by the key tables' number: 0 Medium, 1 Fast, 2 Ultra
};

struct PadAction {
    enum class What {
        Nothing,
        Click,    // the left mouse button, held as long as the button is
        Back,     // the Escape key
        Command,  // one of the key tables' commands
    };
    What what = What::Nothing;
    ts2::ui::Accelerators::Binding command;
};

// What pressing a button does, and what letting go of it does.
PadAction padPressed(ts2::platform::PadButton button, const PadSituation& now);
PadAction padReleased(ts2::platform::PadButton button);

} // namespace app
