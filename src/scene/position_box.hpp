#pragma once

#include <array>
#include <cstddef>
#include <span>

namespace ts2::scene {

// Grows the box `low`..`high` to hold every whole vertex of `positions` (x, y, z interleaved). A NaN
// leaves the box as it is, as std::min and std::max do. Four lanes let the compiler vectorize, and
// joining them gives the same box as one vertex at a time.
inline void growBox(std::span<const float> positions, std::array<float, 3>& low, std::array<float, 3>& high) {
    constexpr std::size_t kLanes = 4, kBlock = kLanes * 3;
    std::array<float, kBlock> lo, hi;
    for (std::size_t i = 0; i < kBlock; ++i) {
        lo[i] = low[i % 3];
        hi[i] = high[i % 3];
    }
    const std::size_t whole = positions.size() / 3 * 3;
    std::size_t i = 0;
    for (; i + kBlock <= whole; i += kBlock) {
        for (std::size_t k = 0; k < kBlock; ++k) {
            const float v = positions[i + k];
            lo[k] = v < lo[k] ? v : lo[k];
            hi[k] = hi[k] < v ? v : hi[k];
        }
    }
    for (std::size_t k = 0; k < kBlock; ++k) {
        low[k % 3] = lo[k] < low[k % 3] ? lo[k] : low[k % 3];
        high[k % 3] = high[k % 3] < hi[k] ? hi[k] : high[k % 3];
    }
    for (; i < whole; ++i) {
        const float v = positions[i];
        low[i % 3] = v < low[i % 3] ? v : low[i % 3];
        high[i % 3] = high[i % 3] < v ? v : high[i % 3];
    }
}

} // namespace ts2::scene
