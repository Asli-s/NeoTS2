// The game controllers, kept apart from the system that reports them so it can be tested without one.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

namespace ts2::platform {

// A controller's buttons by where they are: South is A on an Xbox controller and the cross on a
// PlayStation one.
enum class PadButton : std::uint8_t {
    South, East, West, North,
    Back, Start,
    LeftStick, RightStick,  // the sticks pressed down
    LeftShoulder, RightShoulder,
    Up, Down, Left, Right,
    Count,
};

// The sticks from -1 to 1 (right and down are positive), and the triggers from 0 to 1.
enum class PadAxis : std::uint8_t { LeftX, LeftY, RightX, RightY, LeftTrigger, RightTrigger, Count };

struct GamepadFrame {
    struct Press {
        PadButton button = PadButton::South;
        bool down = false;
    };
    std::vector<Press> presses;  // in the order they happened since the last frame
    std::array<float, static_cast<std::size_t>(PadAxis::Count)> axes{};

    [[nodiscard]] float axis(PadAxis a) const { return axes[static_cast<std::size_t>(a)]; }
};

// Turns what every controller does into one player's input. The controller touched last is in
// control. When another takes over, or the one in control is pulled out, its held buttons are
// let go, so nothing stays pressed.
class GamepadTracker {
public:
    void added(std::uint32_t pad);
    void removed(std::uint32_t pad);
    void button(std::uint32_t pad, PadButton button, bool down);
    void axis(std::uint32_t pad, PadAxis axis, float value);

    // What happened since the last call, and where the sticks and triggers are now.
    [[nodiscard]] GamepadFrame take();

private:
    using Axes = std::array<float, static_cast<std::size_t>(PadAxis::Count)>;

    void takeOver(std::uint32_t pad);
    void letGo();

    std::map<std::uint32_t, Axes> pads_;
    std::uint32_t active_ = 0;  // 0 for none
    std::array<bool, static_cast<std::size_t>(PadButton::Count)> held_{};
    std::vector<GamepadFrame::Press> presses_;
};

} // namespace ts2::platform
