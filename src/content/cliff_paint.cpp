#include "cliff_paint.hpp"

#include "ground_paints.hpp"
#include "ini_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <utility>

namespace ts2::content {

namespace {

constexpr int kQuarters = 4;

using Vec = std::array<float, 3>;

// A lot's ground as the game draws it: four quarters per tile that meet in its middle, which lies at
// the mean height of the corners. Quarter 0 is on the low x side, 1 high y, 2 high x and 3 low y.
struct Ground {
    std::int32_t columns = 0, rows = 0;  // corners
    std::vector<float> heights, water;   // `water` is empty on a lot without its grid

    explicit Ground(const Lot& lot) {
        const auto found = lot.grids.find(kFloorHeightGridInstance);
        const std::int32_t level = groundGridLevel(lot);
        if (found == lot.grids.end() || found->second.elementSize != 4 || found->second.width < 2 || found->second.height < 2) {
            return;
        }
        const auto width = static_cast<std::int32_t>(found->second.width), height = static_cast<std::int32_t>(found->second.height);
        if (!found->second.contains(level, width - 1, height - 1)) {
            return;
        }
        columns = width;
        rows = height;
        const auto sea = lot.flatGrids.find(kWaterHeightGridInstance);
        const bool wet = sea != lot.flatGrids.end() && sea->second.elementSize == 4 && sea->second.width == found->second.width &&
                         sea->second.height == found->second.height;
        const std::size_t corners = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
        heights.reserve(corners);
        water.reserve(wet ? corners : 0);
        constexpr float kMostHeight = 1e6f;  // for broken files
        const auto finite = [](float v) { return std::abs(v) <= kMostHeight ? v : 0.0f; };
        for (std::int32_t y = 0; y < height; ++y) {
            for (std::int32_t x = 0; x < width; ++x) {
                heights.push_back(finite(found->second.f32(level, x, y, 0)));
                if (wet) {
                    water.push_back(finite(sea->second.f32(x, y).value_or(0.0f)));
                }
            }
        }
    }

    std::size_t corner(std::int32_t x, std::int32_t y) const { return static_cast<std::size_t>(y) * static_cast<std::size_t>(columns) + static_cast<std::size_t>(x); }
    std::size_t quarter(std::int32_t x, std::int32_t y, int q) const { return corner(x, y) * kQuarters + static_cast<std::size_t>(q); }

    // The corners of a tile in the order of its quarters: quarter q lies between corners q and q + 1.
    std::array<std::size_t, 4> cornersOf(std::int32_t x, std::int32_t y) const {
        return {corner(x, y), corner(x, y + 1), corner(x + 1, y + 1), corner(x + 1, y)};
    }

    static float middle(const std::vector<float>& of, const std::array<std::size_t, 4>& at) {
        return (of[at[0]] + of[at[1]] + of[at[2]] + of[at[3]]) * 0.25f;
    }

    bool underWater(std::int32_t x, std::int32_t y, int q) const {
        if (water.empty()) {
            return false;
        }
        const auto at = cornersOf(x, y);
        const std::size_t from = at[static_cast<std::size_t>(q)], to = at[static_cast<std::size_t>(q + 1) % 4];
        return heights[from] < water[from] || heights[to] < water[to] || middle(heights, at) < middle(water, at);
    }

    Vec normal(std::int32_t x, std::int32_t y, int q) const {
        const auto at = cornersOf(x, y);
        const float from = heights[at[static_cast<std::size_t>(q)]], to = heights[at[static_cast<std::size_t>(q + 1) % 4]];
        const float along = to - from, across = 2 * middle(heights, at) - from - to;
        Vec n{};
        switch (q) {
        case 0: n = {-across, -along, 1}; break;
        case 1: n = {-along, across, 1}; break;
        case 2: n = {across, along, 1}; break;
        default: n = {along, -across, 1}; break;
        }
        const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + 1);
        return {n[0] / length, n[1] / length, 1 / length};
    }

    // How upright the ground's normal is at a corner, 1 on level ground.
    float uprightAtCorner(std::int32_t x, std::int32_t y) const {
        Vec sum{};
        const auto take = [&](std::int32_t tx, std::int32_t ty, int other) {
            if (tx < 0 || ty < 0 || tx + 1 >= columns || ty + 1 >= rows) {
                return;
            }
            for (const int q : {0, other}) {
                const Vec n = normal(tx, ty, q);
                for (std::size_t i = 0; i < sum.size(); ++i) {
                    sum[i] += n[i];
                }
            }
        };
        // The game takes quarter 0 of all four tiles, also of those where another one touches the corner.
        take(x, y - 1, 1);
        take(x, y, 3);
        take(x - 1, y - 1, 1);
        take(x - 1, y, 3);
        return upright(sum);
    }

    float uprightInMiddle(std::int32_t x, std::int32_t y) const {
        Vec sum{};
        for (int q = 0; q < kQuarters; ++q) {
            const Vec n = normal(x, y, q);
            for (std::size_t i = 0; i < sum.size(); ++i) {
                sum[i] += n[i];
            }
        }
        return upright(sum);
    }

private:
    static float upright(const Vec& n) { return n[2] / std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]); }
};

float strengthOf(float upright, const CliffRules& rules) {
    const auto cosine = [](float degrees) { return std::cos(degrees * std::numbers::pi_v<float> / 180); };
    const float none = cosine(rules.angleMin), full = cosine(rules.angleMax);
    return upright >= none ? 0.0f : upright < full ? 255.0f : (none - upright) * 255 / (none - full);
}

// A quarter's cliff strengths at its two corners and the tile's middle.
struct Cliff {
    float from = 0, to = 0, middle = 0;
};

std::optional<Cliff> cliffAt(const Ground& ground, std::int32_t x, std::int32_t y, int q, const CliffRules& rules) {
    constexpr std::array<std::array<std::int32_t, 2>, 4> kCorners{{{0, 0}, {0, 1}, {1, 1}, {1, 0}}};
    const auto& a = kCorners[static_cast<std::size_t>(q)];
    const auto& b = kCorners[static_cast<std::size_t>(q + 1) % 4];
    const Cliff cliff{strengthOf(ground.uprightAtCorner(x + a[0], y + a[1]), rules), strengthOf(ground.uprightAtCorner(x + b[0], y + b[1]), rules),
                      strengthOf(ground.uprightInMiddle(x, y), rules)};
    if ((cliff.from <= 0 && cliff.to <= 0 && cliff.middle <= 0) || ground.underWater(x, y, q)) {
        return std::nullopt;
    }
    return cliff;
}

// Calls `use(x, y, inward, along)` for the paint points in a quarter and on its edges: x and y within
// the tile, how far the point is from the tile's side to its middle, and how far along the side, from 0 to 1.
template <class Use>
void eachPoint(int q, const Use& use) {
    constexpr std::int32_t kSteps = kPaintStepsPerTile;
    for (std::int32_t depth = 0; depth <= kSteps / 2; ++depth) {
        for (std::int32_t side = depth; side <= kSteps - depth; ++side) {
            const float inward = static_cast<float>(depth) * 2 / kSteps, along = static_cast<float>(side) / kSteps;
            switch (q) {
            case 0: use(depth, side, inward, along); break;
            case 1: use(side, kSteps - depth, inward, along); break;
            case 2: use(kSteps - depth, kSteps - side, inward, along); break;
            default: use(kSteps - side, depth, inward, along); break;
            }
        }
    }
}

} // namespace

CliffRules readCliffRules(std::string_view ini) {
    CliffRules rules;
    const std::array<std::pair<std::string_view, float*>, 2> keys{{{"CliffAngleMin", &rules.angleMin}, {"CliffAngleMax", &rules.angleMax}}};
    readIniNumbers(ini, keys);
    return rules.angleMin >= 0 && rules.angleMin < rules.angleMax && rules.angleMax <= 90 ? rules : CliffRules{};
}

void CliffPaint::remember(const Lot& lot, const CliffRules& rules) {
    Ground ground(lot);
    cliffs_.assign(ground.heights.size() * kQuarters, 0);
    for (std::int32_t y = 0; y + 1 < ground.rows; ++y) {
        for (std::int32_t x = 0; x + 1 < ground.columns; ++x) {
            for (int q = 0; q < kQuarters; ++q) {
                cliffs_[ground.quarter(x, y, q)] = cliffAt(ground, x, y, q, rules) ? 1 : 0;
            }
        }
    }
    heights_ = std::move(ground.heights);
}

bool CliffPaint::follow(Lot& lot, const CliffRules& rules) {
    Ground ground(lot);
    if (ground.heights.size() != heights_.size()) {
        remember(lot, rules);
        return false;
    }
    if (ground.heights == heights_) {
        return false;
    }
    std::optional<GroundPaints> paints;  // opening them adds their names to the lot
    std::vector<std::array<std::int32_t, 2>> touched;
    for (std::int32_t y = 0; y + 1 < ground.rows; ++y) {
        for (std::int32_t x = 0; x + 1 < ground.columns; ++x) {
            if (std::ranges::none_of(ground.cornersOf(x, y), [&](std::size_t c) { return ground.heights[c] != heights_[c]; })) {
                continue;
            }
            for (int q = 0; q < kQuarters; ++q) {
                auto& was = cliffs_[ground.quarter(x, y, q)];
                const auto cliff = cliffAt(ground, x, y, q, rules);
                if (!cliff && was == 0) {
                    continue;
                }
                was = cliff ? 1 : 0;
                if (!paints) {
                    paints.emplace(lot);
                }
                if (!paints->fits(ground.columns, ground.rows)) {
                    continue;
                }
                eachPoint(q, [&](std::int32_t px, std::int32_t py, float inward, float along) {
                    std::uint8_t strength = 0;
                    if (cliff) {
                        const float side = inward < 1 ? (along - inward / 2) / (1 - inward) : 0.5f;
                        const float v = cliff->middle * inward + (cliff->from * (1 - side) + cliff->to * side) * (1 - inward);
                        strength = static_cast<std::uint8_t>(std::clamp(v, 0.0f, 255.0f));
                    }
                    const std::int32_t atX = x * kPaintStepsPerTile + px, atY = y * kPaintStepsPerTile + py;
                    paints->set(atX, atY, GroundPaint::Cliff, strength);
                    touched.push_back({atX, atY});
                });
            }
        }
    }
    for (const auto& [x, y] : touched) {
        paints->evenOut(x, y);
    }
    heights_ = std::move(ground.heights);
    return !touched.empty();
}

} // namespace ts2::content
