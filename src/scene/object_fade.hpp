#pragma once

#include "scene/prop_fade.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cmath>
#include <optional>

// The lot's objects that turn see-through as the camera comes near, so they don't stand in the view:
// trees, ceiling lamps, chimneys, roof trim (those with object data 0x28, flag field 2, flag 4).
// The camera files' objectFadeDistance and objectFadeFalloff say from where and how fast.
// A cutscene's camera has a rule of its own: everything between it and the scene's actors fades.
namespace ts2::scene {

struct ScenePose;

} // namespace ts2::scene

namespace ts2::scene::objectfade {

// What a cutscene's camera looks at.
struct Subject {
    propfade::Box box;
    float depth = 0;  // how far in front of the camera its middle is
    float size = 0;   // how much of the view it fills, up to 1
};

// The camera and its settings. All places are in the scene's coordinates.
struct View {
    std::array<float, 3> eye{};
    std::array<float, 3> ahead{};  // the way the camera looks, of length 1
    float distance = 0;            // objectFadeDistance, in tiles
    float falloff = 1;             // objectFadeFalloff
    bool everyObject = false;      // objectFadeAllObjects: objects without the flag fade too
    std::optional<Subject> subject;  // objectFadeCineCam: the cutscene's rule (alphaBefore) in place of the distance
};

// The box around a cutscene's actors, without their feet and the tops of their heads.
class SubjectBox {
public:
    // Adds an actor as drawn. A small one that isn't a Sim doesn't count.
    void add(const propfade::Box& drawn, bool isSim);
    // `fov` is the camera's across the view, in radians.
    Subject seenFrom(const View& view, float fov) const;

private:
    std::optional<propfade::Box> box_;
};

// Whether an object standing at `origin` is near enough to the camera for a cutscene to fade it.
bool mayFade(const View& view, const Subject& subject, const std::array<float, 3>& origin);

// The alpha a cutscene gives an object standing at `origin` and filling `box`: lower the nearer its
// box comes to the line from the camera to the subject. 1 for one far from that line, level with the
// subject or behind it.
float alphaBefore(const View& view, const Subject& subject, const std::array<float, 3>& origin, const propfade::Box& box);

// The box around an instance, or around all of a Sim, as last posed. None while hidden.
std::optional<propfade::Box> drawnBox(const Scene& scene, const ScenePose& pose, std::size_t instance);
std::optional<propfade::Box> drawnBox(const Scene& scene, const ScenePose& pose, const Actor& sim);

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
