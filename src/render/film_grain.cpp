#include "render/film_grain.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

namespace ts2::render {

namespace {

constexpr std::size_t kTable = 256;

struct Random {
    std::uint32_t state = 1234;
    double next() {
        state *= 0x278DDE6DU;
        return static_cast<double>(static_cast<std::int32_t>(state)) / 4294967296.0 + 0.5;
    }
};

float ease(float t) {
    return (3 - 2 * t) * t * t;
}

} // namespace

std::vector<std::uint8_t> filmGrainNoise() {
    Random random;
    std::array<std::array<float, 2>, kTable> gradients{};
    std::array<std::size_t, kTable> order{};
    for (std::size_t i = 0; i < kTable; ++i) {
        const double angle = random.next() * 2 * std::numbers::pi;
        gradients[i] = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
        order[i] = i;
    }
    for (std::size_t i = 0; i < kTable; ++i) {
        std::swap(order[i], order[static_cast<std::size_t>(random.next() * kTable) % kTable]);
    }
    const auto noise = [&](float x, float y) {
        const auto column = static_cast<std::size_t>(x), row = static_cast<std::size_t>(y);
        const float fx = x - static_cast<float>(column), fy = y - static_cast<float>(row);
        const std::size_t left = order[column % kTable] + row, right = order[(column + 1) % kTable] + row;
        const auto corner = [&](std::size_t at, float dx, float dy) {
            const auto& g = gradients[at % kTable];
            return g[0] * dx + g[1] * dy;
        };
        const float above = std::lerp(corner(left, fx, fy), corner(right, fx - 1, fy), ease(fx));
        const float below = std::lerp(corner(left + 1, fx, fy - 1), corner(right + 1, fx - 1, fy - 1), ease(fx));
        return std::lerp(above, below, ease(fy));
    };
    constexpr float kCellWidth = 20, kCellHeight = 10;
    std::vector<std::uint8_t> pixels;
    pixels.reserve(std::size_t{kFilmGrainSide} * kFilmGrainSide);
    for (unsigned y = kFilmGrainSide; y-- > 0;) {
        for (unsigned x = 0; x < kFilmGrainSide; ++x) {
            const float value = noise(static_cast<float>(x) / kCellWidth, static_cast<float>(y) / kCellHeight) * 0.5f + 0.5f;
            pixels.push_back(static_cast<std::uint8_t>(std::lround(std::fmin(std::fmax(value, 0.0f), 1.0f) * 255)));
        }
    }
    return pixels;
}

} // namespace ts2::render
