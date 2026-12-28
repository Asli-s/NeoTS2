#pragma once

#include "formats/effects.hpp"
#include "scene/particle_emitter.hpp"

#include <array>
#include <optional>

namespace ts2::scene {

struct EffectView {
    std::optional<std::array<float, 3>> eye;
    std::optional<std::array<float, 3>> forward, up;  // unit directions, set together
    std::optional<float> fov;                         // radians across the screen
    std::optional<float> nearPlane, farPlane;

    bool operator==(const EffectView&) const = default;
};

struct EffectViews {
    EffectView now;
    std::optional<EffectView> held;
};

class EffectCamera {
public:
    // `block` and `views` must outlive it.
    EffectCamera(const effects::CameraBlock& block, EffectViews& views) : block_(block), views_(views) {}

    [[nodiscard]] static bool playable(const effects::CameraBlock& block);

    void start();
    void stop();
    bool running() const { return running_; }
    void place(const EmitterPlace& world, const std::array<float, 9>& parentTurn);
    void update(float seconds);

private:
    void setView();
    void turnView();

    const effects::CameraBlock& block_;
    EffectViews& views_;
    EmitterPlace world_;
    std::array<float, 9> parentTurn_{1, 0, 0, 0, 1, 0, 0, 0, 1};
    float share_ = 0;
    bool running_ = false;
};

} // namespace ts2::scene
