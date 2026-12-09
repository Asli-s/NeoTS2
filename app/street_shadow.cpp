#include "street_shadow.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace app {

namespace {

// In tiles: real houses stand within the View Distance, and their shadows a little past it.
constexpr float kReach = 128;
constexpr float kTexelsPerTile = 4;
constexpr int kLargestSide = 1536;

} // namespace

StreetShadowArea streetShadowArea(float x0, float y0, float x1, float y1) {
    StreetShadowArea area;
    if (!(std::isfinite(x0) && std::isfinite(y0) && std::isfinite(x1) && std::isfinite(y1)) || !(x1 > x0) || !(y1 > y0) || x1 - x0 > 4096 || y1 - y0 > 4096) {
        return area;
    }
    const float across = x1 - x0 + 2 * kReach, along = y1 - y0 + 2 * kReach;
    area.texels = std::min(kTexelsPerTile, static_cast<float>(kLargestSide) / std::max(across, along));
    area.x0 = x0 - kReach;
    area.y0 = y0 - kReach;
    area.width = std::clamp(static_cast<int>(std::ceil(across * area.texels)), 1, kLargestSide);
    area.height = std::clamp(static_cast<int>(std::ceil(along * area.texels)), 1, kLargestSide);
    return area;
}

ts2::scene::Image emptyStreetShadow(const StreetShadowArea& area) {
    ts2::scene::Image picture;
    if (area.valid()) {
        picture.width = static_cast<std::uint32_t>(area.width);
        picture.height = static_cast<std::uint32_t>(area.height);
        picture.rgba.assign(static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height) * 4, 255);
    }
    return picture;
}

void stampStreetShadow(ts2::scene::Image& picture, const StreetShadowArea& area, const LotShadowBand& band, const ts2::scene::Transform& place) {
    const std::size_t texels = static_cast<std::size_t>(std::max(band.width, 0)) * static_cast<std::size_t>(std::max(band.height, 0));
    if (!area.valid() || band.width <= 0 || band.height <= 0 || band.sun.size() != texels || picture.width != static_cast<std::uint32_t>(area.width) ||
        picture.height != static_cast<std::uint32_t>(area.height) || picture.rgba.size() != static_cast<std::size_t>(area.width) * static_cast<std::size_t>(area.height) * 4) {
        return;
    }
    // The band's corners in the neighborhood give the texels it can reach.
    const float margin = static_cast<float>(band.margin);
    const float bandWidth = static_cast<float>(band.width) / LotShadowBand::kTexels, bandHeight = static_cast<float>(band.height) / LotShadowBand::kTexels;
    float low[2] = {1e30f, 1e30f}, high[2] = {-1e30f, -1e30f};
    for (const auto& corner : {std::array<float, 2>{0, 0}, {bandWidth, 0}, {0, bandHeight}, {bandWidth, bandHeight}}) {
        float p[3] = {corner[0] - margin, corner[1] - margin, 0};
        place.apply(p, true);
        if (!std::isfinite(p[0]) || !std::isfinite(p[1])) {
            return;
        }
        for (int c = 0; c < 2; ++c) {
            low[c] = std::min(low[c], p[c]);
            high[c] = std::max(high[c], p[c]);
        }
    }
    // The outermost texels stay unshaded, as the ground beyond the picture reads them.
    const auto first = [&](float v, float origin) { return static_cast<int>(std::clamp(std::floor((v - origin) * area.texels), 1.0f, 1.0e6f)); };
    const int i0 = first(low[0], area.x0), j0 = first(low[1], area.y0);
    const int i1 = std::min(first(high[0], area.x0) + 1, area.width - 1), j1 = std::min(first(high[1], area.y0) + 1, area.height - 1);
    const ts2::scene::Transform toLot = place.rigidInverse();
    for (int j = j0; j < j1; ++j) {
        for (int i = i0; i < i1; ++i) {
            float p[3] = {area.x0 + (static_cast<float>(i) + 0.5f) / area.texels, area.y0 + (static_cast<float>(j) + 0.5f) / area.texels, 0};
            toLot.apply(p, true);
            const int bx = static_cast<int>(std::floor((p[0] + margin) * LotShadowBand::kTexels));
            const int by = static_cast<int>(std::floor((p[1] + margin) * LotShadowBand::kTexels));
            if (bx < 0 || by < 0 || bx >= band.width || by >= band.height) {
                continue;
            }
            const std::uint8_t sun = band.sun[static_cast<std::size_t>(by) * static_cast<std::size_t>(band.width) + static_cast<std::size_t>(bx)];
            auto& alpha = picture.rgba[(static_cast<std::size_t>(j) * static_cast<std::size_t>(area.width) + static_cast<std::size_t>(i)) * 4 + 3];
            alpha = std::min(alpha, sun);
        }
    }
}

std::array<std::array<float, 4>, 2> streetShadowRows(const StreetShadowArea& area) {
    std::array<std::array<float, 4>, 2> rows{};
    if (area.valid()) {
        const float u = area.texels / static_cast<float>(area.width), v = area.texels / static_cast<float>(area.height);
        rows[0] = {u, 0, 0, -area.x0 * u};
        rows[1] = {0, v, 0, -area.y0 * v};
    }
    return rows;
}

} // namespace app
