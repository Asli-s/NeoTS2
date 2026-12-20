#pragma once

#include <array>
#include <cmath>
#include <optional>

// The lot's objects that turn see-through as the camera comes near, so they don't stand in the view:
// trees, ceiling lamps, chimneys, roof trim (those with object data 0x28, flag field 2, flag 4).
// The camera files' objectFadeDistance and objectFadeFalloff say from where and how fast.
namespace ts2::scene::objectfade {

// The camera and its settings. All places are in the scene's coordinates.
struct View {
    std::array<float, 3> eye{};
    std::array<float, 3> ahead{};  // the way the camera looks, of length 1
    float distance = 0;            // objectFadeDistance, in tiles
    float falloff = 1;             // objectFadeFalloff
    bool everyObject = false;      // objectFadeAllObjects: objects without the flag fade too
};

// The alpha of an object standing at `origin`: the share of the fade distance it is in front of the
// camera, measured along the camera's view, to the power of the falloff. 1 from the fade distance on
// and for one level with the camera or behind it.
inline float alphaAt(const View& view, const std::array<float, 3>& origin) {
    float depth = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        depth += (origin[k] - view.eye[k]) * view.ahead[k];
    }
    if (!(depth > 0 && depth < view.distance)) {
        return 1;
    }
    const float alpha = std::pow(depth / view.distance, view.falloff);
    return alpha >= 0 && alpha <= 1 ? alpha : 1;
}

// An object's alpha byte `full` with the fade over it, rounded to the nearest as the game does.
inline float fadedByte(int full, float alpha) {
    return std::nearbyint(static_cast<float>(full) * alpha) / 255.0f;
}

} // namespace ts2::scene::objectfade
