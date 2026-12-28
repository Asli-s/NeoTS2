#pragma once

#include "formats/effects.hpp"

#include <array>

namespace ts2::scene {

class EffectShake {
public:
    // `block` must outlive it.
    explicit EffectShake(const effects::CameraBlock& block) : block_(block) {}

    [[nodiscard]] static bool shakes(const effects::CameraBlock& block);

    void start();
    void stop() { running_ = false; }
    bool running() const { return running_; }
    void update(float seconds);

    // In screen pixels to the right and down.
    const std::array<float, 2>& shift() const { return shift_; }

private:
    const effects::CameraBlock& block_;
    float share_ = 0;
    float place_ = 0;
    std::array<float, 2> shift_{};
    bool running_ = false;
};

} // namespace ts2::scene
