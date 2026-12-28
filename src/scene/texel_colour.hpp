#pragma once

#include "formats/oklab.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ts2::scene {

using Rgb = std::array<std::uint8_t, 3>;

// OKLab: lightness 0 to 1, then green to red and blue to yellow.
struct Lab {
    float l = 0, a = 0, b = 0;
};

using Linear = std::array<float, 3>;

inline float linearOf(std::uint8_t value) {
    static const std::array<float, 256> table = [] {
        std::array<float, 256> t{};
        for (std::size_t i = 0; i < t.size(); ++i) {
            t[i] = oklab::linearFromSrgb(static_cast<float>(i) / 255);
        }
        return t;
    }();
    return table[value];
}

inline Lab labOf(const std::uint8_t* rgb) {
    const auto [l, a, b] = oklab::fromLinear(linearOf(rgb[0]), linearOf(rgb[1]), linearOf(rgb[2]));
    return {std::clamp(l, 0.0f, 1.0f), a, b};
}

inline constexpr std::size_t kByteSteps = 32768;

inline const std::array<std::uint8_t, kByteSteps>& byteTable() {
    static const std::array<std::uint8_t, kByteSteps> table = [] {
        std::array<std::uint8_t, kByteSteps> t{};
        for (std::size_t i = 0; i < t.size(); ++i) {
            const float c = static_cast<float>(i) / static_cast<float>(kByteSteps - 1);
            const float s = c > 0.0031308f ? 1.055f * std::pow(c, 1 / 2.4f) - 0.055f : 12.92f * c;
            t[i] = static_cast<std::uint8_t>(s * 255 + 0.5f);
        }
        return t;
    }();
    return table;
}

inline std::int32_t byteStep(float linear) {
    return static_cast<std::int32_t>(std::min(std::max(linear, 0.0f), 1.0f) * static_cast<float>(kByteSteps - 1) + 0.5f);
}

inline std::uint8_t byteOf(float linear) {
    return byteTable()[static_cast<std::size_t>(byteStep(linear))];
}

// Linear sRGB from OKLab: the cone responses' roots, then their cubes mixed.
inline constexpr std::array<std::array<float, 2>, 3> kLabRoots{{{0.3963377774f, 0.2158037573f},
                                                      {-0.1055613458f, -0.0638541728f},
                                                      {-0.0894841775f, -1.2914855480f}}};
inline constexpr std::array<std::array<float, 3>, 3> kLabMix{{{4.0767416621f, -3.3077115913f, 0.2309699292f},
                                                    {-1.2684380046f, 2.6097574011f, -0.3413193965f},
                                                    {-0.0041960863f, -0.7034186147f, 1.7076147010f}}};

inline Linear linearOf(const Lab& c) {
    std::array<float, 3> cubes{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float root = c.l + kLabRoots[i][0] * c.a + kLabRoots[i][1] * c.b;
        cubes[i] = root * root * root;
    }
    Linear out{};
    for (std::size_t i = 0; i < 3; ++i) {
        out[i] = kLabMix[i][0] * cubes[0] + kLabMix[i][1] * cubes[1] + kLabMix[i][2] * cubes[2];
    }
    return out;
}

// 0 for a grey to 1 for a colour. `ratio` is strength by lightness.
inline float colouredness(float ratio) {
    constexpr float kGreyBelow = 0.03f, kColouredFrom = 0.1f;
    return std::clamp((ratio - kGreyBelow) / (kColouredFrom - kGreyBelow), 0.0f, 1.0f);
}

} // namespace ts2::scene
