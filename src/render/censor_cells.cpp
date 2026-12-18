#include "render/censor_cells.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace ts2::render {

namespace {

// A point this close to the camera's own plane, or behind it, has no place in the picture.
constexpr float kNearest = 1e-5f;
// Far outside any picture, and small enough to turn into a whole number.
constexpr float kFarthest = 1e6f;

} // namespace

std::optional<CensorArea> censorArea(const Mat4& viewProjection, const std::array<float, 3>& low, const std::array<float, 3>& high, unsigned width,
                                     unsigned height) {
    const auto& m = viewProjection.m;
    std::array<std::array<float, 4>, 8> corners{};
    for (std::size_t c = 0; c < 8; ++c) {
        const float x = c & 1 ? high[0] : low[0], y = c & 2 ? high[1] : low[1], z = c & 4 ? high[2] : low[2];
        for (std::size_t r = 0; r < 4; ++r) {
            corners[c][r] = m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
        }
    }
    float left = kFarthest, right = -kFarthest, bottom = kFarthest, top = -kFarthest, nearest = 0;
    const auto take = [&](float x, float y, float z, float w) {
        left = std::min(left, x / w);
        right = std::max(right, x / w);
        bottom = std::min(bottom, y / w);
        top = std::max(top, y / w);
        nearest = std::max(nearest, z / w);
    };
    for (std::size_t c = 0; c < 8; ++c) {
        const auto& a = corners[c];
        if (a[3] > kNearest) {
            take(a[0], a[1], a[2], a[3]);
        }
        // An edge that crosses the camera's plane is cut there.
        for (const std::size_t axis : {1u, 2u, 4u}) {
            const auto& b = corners[c | axis];
            if ((c & axis) == 0 && (a[3] > kNearest) != (b[3] > kNearest)) {
                const float at = (kNearest - a[3]) / (b[3] - a[3]);
                take(a[0] + (b[0] - a[0]) * at, a[1] + (b[1] - a[1]) * at, a[2] + (b[2] - a[2]) * at, kNearest);
            }
        }
    }
    if (!(left <= right && bottom <= top) || width == 0 || height == 0) {
        return std::nullopt;
    }
    // Clip space y runs up, the picture's rows down.
    const auto pixel = [](float at, unsigned size) { return std::clamp((at + 1) / 2 * static_cast<float>(size), 0.0f, static_cast<float>(size)); };
    CensorArea area;
    area.x0 = static_cast<int>(std::floor(pixel(left, width)));
    area.x1 = static_cast<int>(std::ceil(pixel(right, width)));
    area.y0 = static_cast<int>(std::floor(pixel(-top, height)));
    area.y1 = static_cast<int>(std::ceil(pixel(-bottom, height)));
    area.depth = std::clamp(nearest, 0.0f, 1.0f);
    if (area.x0 >= area.x1 || area.y0 >= area.y1) {
        return std::nullopt;
    }
    return area;
}

void appendCensorCells(const CensorArea& area, const CensorArea& within, unsigned width, unsigned height, bool rowsUp, std::vector<scene::ParticleVertex>& out) {
    if (width == 0 || height == 0 || within.x0 >= within.x1 || within.y0 >= within.y1) {
        return;
    }
    const float across = static_cast<float>(area.x1 - area.x0) / kCensorBlocks, down = static_cast<float>(area.y1 - area.y0) / kCensorBlocks;
    const float wide = static_cast<float>(width), tall = static_cast<float>(height);
    // The pixel read for a block, as a texture coordinate. The game draws the blocks from a copy of the
    // view a tenth of its size (rounded down), so a block takes the colour of the copy's pixel its
    // middle falls in, which is the view's pixel in the middle of that pixel's patch.
    const auto read = [](float middle, int from, int to, float size) {
        const float small = std::max(1.0f, std::floor(size * kCensorCopyScale));
        const float patch = std::clamp(std::floor(middle / size * small), 0.0f, small - 1);
        const int pixel = static_cast<int>(std::floor((patch + 0.5f) * size / small));
        return (static_cast<float>(std::clamp(pixel, from, to - 1)) + 0.5f) / size;
    };
    for (int row = 0; row < kCensorBlocks; ++row) {
        const float y0 = static_cast<float>(area.y0) + static_cast<float>(row) * down, y1 = y0 + down;
        const float v = read((y0 + y1) / 2, within.y0, within.y1, tall);
        for (int column = 0; column < kCensorBlocks; ++column) {
            const float x0 = static_cast<float>(area.x0) + static_cast<float>(column) * across, x1 = x0 + across;
            const float u = read((x0 + x1) / 2, within.x0, within.x1, wide);
            const auto corner = [&](float x, float y) {
                out.push_back({{x / wide * 2 - 1, 1 - y / tall * 2, area.depth}, {u, rowsUp ? 1 - v : v}, {255, 255, 255, 255}});
            };
            corner(x0, y0);
            corner(x1, y0);
            corner(x1, y1);
            corner(x0, y0);
            corner(x1, y1);
            corner(x0, y1);
        }
    }
}

void collectCensorCells(const std::vector<scene::CensorBox>& boxes, const std::vector<std::uint8_t>& visible, const Mat4& viewProjection,
                        unsigned width, unsigned height, const CensorArea& within, bool rowsUp, std::vector<scene::ParticleVertex>& out) {
    for (const scene::CensorBox& box : boxes) {
        if (box.instance < visible.size() && !visible[box.instance]) {
            continue;
        }
        if (const auto area = censorArea(viewProjection, box.low, box.high, width, height)) {
            appendCensorCells(*area, within, width, height, rowsUp, out);
        }
    }
}

} // namespace ts2::render
