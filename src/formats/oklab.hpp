#pragma once

#include <array>
#include <cmath>

// Equal distances look about equally different.
namespace ts2::oklab {

// Both 0 to 1.
inline float linearFromSrgb(float value) { return value > 0.04045f ? std::pow((value + 0.055f) / 1.055f, 2.4f) : value / 12.92f; }

// Lightness, then the green to red and the blue to yellow axis.
inline std::array<float, 3> fromLinear(float r, float g, float b) {
    const float l = std::cbrt(0.4122214708f * r + 0.5363325363f * g + 0.0514459929f * b);
    const float m = std::cbrt(0.2119034982f * r + 0.6806995451f * g + 0.1073969566f * b);
    const float s = std::cbrt(0.0883024619f * r + 0.2817188376f * g + 0.6299787005f * b);
    return {0.2104542553f * l + 0.7936177850f * m - 0.0040720468f * s, 1.9779984951f * l - 2.4285922050f * m + 0.4505937099f * s,
            0.0259040371f * l + 0.7827717662f * m - 0.8086757660f * s};
}

} // namespace ts2::oklab
