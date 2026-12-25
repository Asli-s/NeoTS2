#pragma once

#include <cstdint>
#include <optional>

namespace ts2::sim {

// What a script asks of the player's view with Camera Control (primitive 0x23).
struct CameraCommand {
    enum class What {
        Show,  // the picture-in-picture window shows the object
        Go,    // the main view goes to the object
        Hide,  // the picture-in-picture window goes away
    };
    enum class Zoom { Far, Middle, Near };
    What what = What::Hide;
    std::int16_t object = 0;
    std::optional<Zoom> zoom;  // the main view's zoom, kept as it is without one
};

} // namespace ts2::sim
