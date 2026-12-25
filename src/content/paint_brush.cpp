#include "content/paint_brush.hpp"

#include "content/floor_edit.hpp"
#include "content/ini_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ts2::content {

namespace {

// Heights at the lot's ground corners, read between them.
template <class Corner>
float between(float x, float y, std::int32_t tileX, std::int32_t tileY, const Corner& corner) {
    const float fx = x - static_cast<float>(tileX), fy = y - static_cast<float>(tileY);
    const float low = corner(tileX, tileY) * (1 - fx) + corner(tileX + 1, tileY) * fx;
    const float high = corner(tileX, tileY + 1) * (1 - fx) + corner(tileX + 1, tileY + 1) * fx;
    return low * (1 - fy) + high * fy;
}

// Whether a paint point, counted from the lot's low corner, lies under a pond's water.
bool underWater(const Lot& lot, std::int32_t level, std::int32_t px, std::int32_t py) {
    const auto heights = lot.grids.find(kFloorHeightGridInstance);
    const auto water = lot.flatGrids.find(kWaterHeightGridInstance);
    const std::int32_t tileX = px / kPaintStepsPerTile, tileY = py / kPaintStepsPerTile;
    if (heights == lot.grids.end() || heights->second.elementSize != 4 || !heights->second.contains(level, tileX + 1, tileY + 1) ||
        water == lot.flatGrids.end() || !water->second.f32(tileX + 1, tileY + 1)) {
        return false;
    }
    const float x = static_cast<float>(px) / kPaintStepsPerTile, y = static_cast<float>(py) / kPaintStepsPerTile;
    const float ground = between(x, y, tileX, tileY, [&](std::int32_t cx, std::int32_t cy) { return heights->second.f32(level, cx, cy, 0); });
    return ground < between(x, y, tileX, tileY, [&](std::int32_t cx, std::int32_t cy) { return water->second.f32(cx, cy).value_or(0.0f); });
}

bool floorOver(const Lot& lot, std::int32_t level, std::int32_t tileX, std::int32_t tileY) {
    const auto floors = lot.grids.find(kFloorGridInstance);
    if (floors == lot.grids.end() || floors->second.elementSize != 8 || !floors->second.contains(level, tileX, tileY)) {
        return false;
    }
    for (std::size_t quarter = 0; quarter < 4; ++quarter) {
        if (floors->second.i16(level, tileX, tileY, quarter) == 0) {
            return false;
        }
    }
    return true;
}

} // namespace

PaintBrushRules readPaintBrushRules(std::string_view ini) {
    PaintBrushRules rules;
    const std::array<std::pair<std::string_view, float*>, 2> keys{
        {{"PaintBrushStrength", &rules.strength}, {"PaintBrushApplicationInterval", &rules.interval}}};
    readIniNumbers(ini, keys);
    constexpr float kLongestInterval = 10'000;
    rules.strength = std::clamp(rules.strength, 0.0f, 255.0f);
    rules.interval = std::clamp(rules.interval, 0.0f, kLongestInterval);
    return rules;
}

void PaintChanges::toggle(Lot& lot) {
    GroundPaints paints(lot, "");
    for (auto& [at, states] : points_) {
        paints.put(at.first, at.second, states.first);
        std::swap(states.first, states.second);
    }
}

void PaintChanges::note(std::int32_t x, std::int32_t y, const GroundPaints::Point& before, const GroundPaints::Point& after) {
    points_.try_emplace({x, y}, before, after).first->second.second = after;
}

PaintDabResult dabPaint(Lot& lot, const BrushImage& image, const PaintDab& dab, const std::function<bool()>& pay, PaintChanges& changes) {
    PaintDabResult result;
    GroundPaints paints(lot, dab.paint);
    const auto bounds = lot.worldBounds.value_or(WorldBounds{});
    const std::int64_t tilesX = std::int64_t{bounds.maxX} - bounds.minX + 1, tilesY = std::int64_t{bounds.maxY} - bounds.minY + 1;
    constexpr std::int64_t kMostTiles = 1024;  // for broken files
    if (tilesX < 1 || tilesY < 1 || tilesX > kMostTiles || tilesY > kMostTiles ||
        !paints.fits(static_cast<std::int32_t>(tilesX) + 1, static_cast<std::int32_t>(tilesY) + 1)) {
        return result;
    }
    const std::int32_t level = groundGridLevel(lot);
    const BrushWindow window{0, 0, static_cast<std::int32_t>(tilesX) * kPaintStepsPerTile, static_cast<std::int32_t>(tilesY) * kPaintStepsPerTile};
    stampBrush(image, dab.width, dab.x, dab.y, window, [&](std::int32_t x, std::int32_t y, std::uint8_t pixel) {
        if (!result.affordable || pixel == 0) {
            return;
        }
        const auto amount = static_cast<std::uint8_t>(std::clamp(static_cast<float>(pixel) * dab.strength, 0.0f, 255.0f));
        if (dab.paint.empty()) {
            if (!paints.painted(x, y)) {
                return;
            }
        } else {
            const std::int32_t tileX = x / kPaintStepsPerTile, tileY = y / kPaintStepsPerTile;
            if (tileX >= tilesX || tileY >= tilesY || underWater(lot, level, x, y) || floorOver(lot, level, tileX, tileY)) {
                if (!result.refused) {
                    result.refused = {tileX, tileY};
                }
                return;
            }
        }
        if (!pay()) {
            result.affordable = false;
            return;
        }
        const auto before = paints.at(x, y);
        if (dab.paint.empty()) {
            paints.weaken(x, y, amount);
        } else {
            paints.brush(x, y, amount);
        }
        changes.note(x, y, before, paints.at(x, y));
        result.changed = true;
    });
    return result;
}

} // namespace ts2::content
