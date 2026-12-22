#include "seabed_paint.hpp"

#include "ground_paints.hpp"
#include "ini_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <utility>

namespace ts2::content {

namespace {

constexpr std::int32_t kMostBeachTiles = 8;  // a broken file can't make every tile search the whole lot

std::vector<float> depthsOf(const Lot& lot) {
    const auto water = lot.flatGrids.find(kWaterHeightGridInstance);
    const auto heights = lot.grids.find(kFloorHeightGridInstance);
    if (water == lot.flatGrids.end() || heights == lot.grids.end() || heights->second.elementSize != 4 || water->second.elementSize != 4 ||
        water->second.width != heights->second.width || water->second.height != heights->second.height) {
        return {};
    }
    const auto width = static_cast<std::int32_t>(water->second.width), height = static_cast<std::int32_t>(water->second.height);
    const std::int32_t ground = groundGridLevel(lot);
    if (!heights->second.contains(ground, width - 1, height - 1)) {
        return {};
    }
    std::vector<float> depths;
    depths.reserve(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::int32_t y = 0; y < height; ++y) {
        for (std::int32_t x = 0; x < width; ++x) {
            const float depth = water->second.f32(x, y).value_or(0.0f) - heights->second.f32(ground, x, y, 0);
            depths.push_back(std::isfinite(depth) ? depth : -std::numeric_limits<float>::max());
        }
    }
    return depths;
}

std::uint8_t strengthOf(double v) {
    return static_cast<std::uint8_t>(std::clamp(v, 0.0, 255.0));
}

std::uint8_t shallowAt(const SeabedRules& r, double depth) {
    if (depth <= r.shallowMin || depth >= r.shallowMax) {
        return 0;
    }
    return depth < r.deepMin ? strengthOf((depth - r.shallowMin) * 254 / (r.deepMin - r.shallowMin))
                             : static_cast<std::uint8_t>(255 - strengthOf((depth - r.deepMin) * 254 / (r.shallowMax - r.deepMin)));
}

std::uint8_t deepAt(const SeabedRules& r, double depth) {
    if (depth <= r.deepMin) {
        return 0;
    }
    return depth < r.deepMax ? strengthOf((depth - r.deepMin) * 254 / (r.deepMax - r.deepMin)) : std::uint8_t{255};
}

// `toWater` gives the distance to the nearest corner under water, in tiles.
template <class ToWater>
std::uint8_t beachAt(const SeabedRules& r, double depth, const ToWater& toWater) {
    if (depth <= r.beachStart || depth >= r.beachEnd) {
        return 0;
    }
    const double full = depth > r.beachPeak ? 255 - (depth - r.beachPeak) * 255 / (r.beachEnd - r.beachPeak)
                                            : (depth - r.beachStart) * 255 / (r.beachPeak - r.beachStart);
    if (depth >= 0) {
        return strengthOf(full);
    }
    const double distance = toWater();
    return distance < r.beachWidth ? strengthOf((1 - distance / r.beachWidth) * r.beachIntensity * full) : std::uint8_t{0};
}

// Puts the three water paints at a point to these strengths, in place of any they had.
void putWaterPaints(GroundPaints& paints, std::int32_t x, std::int32_t y, const std::array<std::uint8_t, 3>& strengths) {
    constexpr std::array<GroundPaint, 3> kWaterPaints{GroundPaint::ShallowSeabed, GroundPaint::DeepSeabed, GroundPaint::Beach};
    for (const GroundPaint paint : kWaterPaints) {
        paints.set(x, y, paint, 0);
    }
    for (std::size_t i = 0; i < strengths.size(); ++i) {
        if (strengths[i] != 0) {
            paints.add(x, y, kWaterPaints[i], strengths[i]);
        }
    }
    paints.evenOut(x, y);
}

} // namespace

SeabedRules readSeabedRules(std::string_view ini) {
    SeabedRules rules;
    const std::array<std::pair<std::string_view, float*>, 9> keys{{{"ShallowPaintDepthMin", &rules.shallowMin},
                                                                  {"DeepPaintDepthMin", &rules.deepMin},
                                                                  {"ShallowPaintDepthMax", &rules.shallowMax},
                                                                  {"DeepPaintDepthMax", &rules.deepMax},
                                                                  {"BeachPaintStartDepth", &rules.beachStart},
                                                                  {"BeachPaintPeakDepth", &rules.beachPeak},
                                                                  {"BeachPaintEndDepth", &rules.beachEnd},
                                                                  {"MaxBeachWidth", &rules.beachWidth},
                                                                  {"BeachIntensityFactor", &rules.beachIntensity}}};
    readIniNumbers(ini, keys);
    const SeabedRules standard;
    if (!(rules.shallowMin < rules.deepMin && rules.deepMin < rules.shallowMax && rules.deepMin < rules.deepMax)) {
        rules.shallowMin = standard.shallowMin, rules.deepMin = standard.deepMin;
        rules.shallowMax = standard.shallowMax, rules.deepMax = standard.deepMax;
    }
    if (!(rules.beachStart < rules.beachPeak && rules.beachPeak < rules.beachEnd)) {
        rules.beachStart = standard.beachStart, rules.beachPeak = standard.beachPeak, rules.beachEnd = standard.beachEnd;
    }
    if (!(rules.beachWidth > 0)) {
        rules.beachWidth = standard.beachWidth;
    }
    return rules;
}

void SeabedPaint::remember(const Lot& lot) {
    depths_ = depthsOf(lot);
}

std::vector<std::array<std::int32_t, 2>> SeabedPaint::follow(Lot& lot, const SeabedRules& rules) {
    constexpr float kSameDepth = 0.01f;
    std::vector<float> now = depthsOf(lot);
    if (now.empty() || now.size() != depths_.size()) {
        depths_ = std::move(now);
        return {};
    }
    const auto& water = lot.flatGrids.at(kWaterHeightGridInstance);
    const auto columns = static_cast<std::int32_t>(water.width), rows = static_cast<std::int32_t>(water.height);
    const auto at = [&](std::int32_t x, std::int32_t y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x); };
    const auto moved = [&](std::int32_t x, std::int32_t y) { return std::fabs(now[at(x, y)] - depths_[at(x, y)]) > kSameDepth; };
    std::vector<std::array<std::int32_t, 2>> tiles;
    for (std::int32_t x = 0; x + 1 < columns; ++x) {
        for (std::int32_t y = 0; y + 1 < rows; ++y) {
            if (moved(x, y) || moved(x + 1, y) || moved(x, y + 1) || moved(x + 1, y + 1)) {
                tiles.push_back({x, y});
            }
        }
    }
    if (tiles.empty()) {
        depths_ = std::move(now);
        return tiles;
    }
    GroundPaints paints(lot);
    const bool fits = paints.fits(columns, rows);
    const auto reach = std::min(static_cast<std::int32_t>(std::ceil(std::min(rules.beachWidth, static_cast<float>(kMostBeachTiles)))), kMostBeachTiles);
    for (const auto& [x, y] : tiles) {
        if (!fits) {
            break;
        }
        std::vector<std::array<std::int32_t, 2>> wet;
        for (std::int32_t cx = std::max(0, x - reach); cx <= std::min(columns - 1, x + 1 + reach); ++cx) {
            for (std::int32_t cy = std::max(0, y - reach); cy <= std::min(rows - 1, y + 1 + reach); ++cy) {
                if (now[at(cx, cy)] > 0) {
                    wet.push_back({cx, cy});
                }
            }
        }
        for (std::int32_t i = 0; i < kPaintStepsPerTile; ++i) {
            for (std::int32_t j = 0; j < kPaintStepsPerTile; ++j) {
                const double u = static_cast<double>(i) / kPaintStepsPerTile, v = static_cast<double>(j) / kPaintStepsPerTile;
                const double depth = ((1 - v) * now[at(x, y)] + v * now[at(x, y + 1)]) * (1 - u) + (v * now[at(x + 1, y + 1)] + (1 - v) * now[at(x + 1, y)]) * u;
                const auto toWater = [&] {
                    double nearest = std::numeric_limits<double>::max();
                    for (const auto& [cx, cy] : wet) {
                        nearest = std::min(nearest, std::hypot(x + u - cx, y + v - cy));
                    }
                    return nearest;
                };
                putWaterPaints(paints, x * kPaintStepsPerTile + i, y * kPaintStepsPerTile + j, {shallowAt(rules, depth), deepAt(rules, depth), beachAt(rules, depth, toWater)});
            }
        }
    }
    depths_ = std::move(now);
    return tiles;
}

} // namespace ts2::content
