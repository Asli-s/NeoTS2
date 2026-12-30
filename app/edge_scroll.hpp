#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace app {

class EdgeScroll {
public:
    // Scrolling starts 4 pixels from an edge and goes on within 16. `pixel` is the size of one of the game's
    // pixels.
    void look(float x, float y, float width, float height, float pixel) {
        const float border = (way_ != Way{} ? 16.0f : 4.0f) * pixel;
        const auto along = [&](float at, float size) { return at < border ? -1.0f : at >= size - border ? 1.0f : 0.0f; };
        const bool inside = x >= 0 && y >= 0 && x < width && y < height;
        way_ = inside ? Way{along(x, width), along(y, height)} : Way{};
    }
    void stop() { way_ = {}; }

    using Way = std::array<float, 2>;
    [[nodiscard]] const Way& way() const { return way_; }

    // True while the goal belongs `ahead` of the camera, and once more with 0 as the scrolling stops.
    bool step(float distance, float fov, Way& ahead) {
        ahead = {};
        if (way_ == Way{} && last_ == Way{}) {
            return false;
        }
        constexpr Way kSpeed{1.25f * 0.002f, -1.25f * 0.0032f};
        const float reach = std::sqrt(fov * 30) * distance;
        for (std::size_t k = 0; k < way_.size(); ++k) {
            if (way_[k] != 0) {
                ramp_ += 0.5f;
                ahead[k] = way_[k] * kSpeed[k] * reach * ramp_;
            } else if (last_[k] != 0) {
                ramp_ = 1;
            }
        }
        last_ = way_;
        return true;
    }

private:
    Way way_{}, last_{};
    float ramp_ = 1;
};

} // namespace app
