#pragma once

#include "scene/texel_colour.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace ts2::scene {

using Point = std::array<float, 3>;

inline Point pointOf(const Lab& c) {
    constexpr float kLight = 0.55f, kHue = 1.6f;
    return {c.l * kLight, c.a * kHue, c.b * kHue};
}

inline float squared(const Point& a, const Point& b) {
    return (a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]);
}

[[nodiscard]] std::size_t nearestOf(std::span<const Point> colours, const Point& p);

struct Shade {
    float light = 1, hue = 1;
};

inline Point unshaded(const Point& p, const Shade& shade) { return {p[0] / shade.light, p[1] / shade.hue, p[2] / shade.hue}; }

class PartShading {
public:
    PartShading(std::uint32_t width, std::uint32_t height, std::span<const std::uint32_t> places, std::span<const Point> points);

    struct Fit {
        std::vector<Shade> shades;
        std::vector<Point> middles;
        std::vector<double> portion;
        double misfit = 0;
    };
    // `known`: the colours are the part's own, so dark or bright places count as shading sooner.
    [[nodiscard]] Fit fit(std::span<const Point> colours, bool known = false) const;

    [[nodiscard]] Shade at(const Fit& fit, std::uint32_t place) const;

private:
    static constexpr std::uint32_t kNoCell = 0xFFFFFFFF;
    struct Sample {
        std::uint32_t cell;
        Point point;
    };
    std::uint32_t width_, side_, across_, down_;
    std::vector<std::uint32_t> cellAt_;
    std::vector<std::array<std::uint32_t, 9>> around_;
    std::vector<Sample> samples_;
};

} // namespace ts2::scene
