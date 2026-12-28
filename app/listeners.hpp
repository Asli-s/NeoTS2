#pragma once

// The first listener stands over the place the camera looks at, the higher the further it is zoomed out.
// The second stands with the selected Sim while it is on screen.

#include "audio/track.hpp"
#include "orbit.hpp"

#include <optional>

namespace app {

class Listeners {
public:
    void follow(const ts2::audio::Tuning& tuning, const Vec3& place, const std::optional<Vec3>& sim, float ms) {
        if (!placed_) {
            first_ = place;
            second_ = sim.value_or(place);
            placed_ = true;
            return;
        }
        // Without a Sim the second goes where the first stood before this step.
        const Vec3 secondPlace = sim.value_or(first_);
        easeToward(first_, place, ms, tuning.listenerEase.steps, tuning.listenerEase.least);
        easeToward(second_, secondPlace, ms, tuning.secondListenerEase.steps, tuning.secondListenerEase.least);
    }
    void reset() { placed_ = false; }

    const Vec3& first() const { return first_; }
    const Vec3& second() const { return second_; }

private:
    Vec3 first_{}, second_{};
    bool placed_ = false;
};

} // namespace app
