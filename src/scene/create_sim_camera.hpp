#pragma once

#include "formats/camera_config.hpp"
#include "formats/effects.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace ts2::scene {

// The CASCamera.txt camera a visual effect moves, empty for none.
std::string effectCameraName(const effects::File& file, std::string_view effect);

// A view looks along its bone's y axis, z up. The camera eases to the next view, or cuts when either
// view's speed is 0.
class CreateSimCamera {
public:
    struct View {
        std::array<float, 3> eye{};
        std::array<float, 4> turn{0, 0, 0, 1};
        float fov = 0;  // degrees, across the screen
        float nearClip = 0, farClip = 0;

        std::array<float, 3> forward() const;
        std::array<float, 3> up() const;
    };

    // `rotation` is the bone's 3x3 matrix by rows. False, with the view kept, when a value isn't usable.
    bool go(const camera::Config& config, const std::array<float, 3>& eye, const std::array<float, 9>& rotation);
    void step(float milliseconds);
    // In (1), out (-1) or stop (0).
    void zoom(int way) { zooming_ = way; }
    // A wheel turn of `notches` (positive away from the player, which zooms in). Each notch moves the
    // zoom's goal by the camera file's mousewheelsensitivity or an eighth of the zoom range, whichever
    // is more, within the range, and the view glides there.
    void wheel(float notches);

    std::optional<View> view() const;
    bool moving() const { return to_ && blend_ < 1; }

private:
    // A view before its zoom. `heading` and `elevation` are radians.
    struct Place {
        View view;
        float zoom = 0, heading = 0, elevation = 0;
    };
    Place at(float blend) const;

    std::string name_;
    std::optional<Place> to_;
    Place from_;
    float minZoom_ = 0, maxZoom_ = 0, zoomSpeed_ = 0, wheelSensitivity_ = 1;
    float zoomGoal_ = 0;
    int zooming_ = 0;
    float speedTo_ = 0, speedFrom_ = 0;
    float startSpeed_ = 0;
    float length_ = 1;
    float blend_ = 1;  // 0 at the last view, 1 at the goal
};

} // namespace ts2::scene
