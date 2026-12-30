#include "sim/placement_roofs.hpp"

#include "scene/roof_plan.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace ts2::sim {

struct PlacementRoofs::Roof {
    std::int32_t level = 0;  // the level the roof is saved on
    std::uint32_t type = 0;
    std::optional<scene::LotRoof> shape;
};

PlacementRoofs::~PlacementRoofs() = default;
PlacementRoofs::PlacementRoofs(PlacementRoofs&&) noexcept = default;
PlacementRoofs& PlacementRoofs::operator=(PlacementRoofs&&) noexcept = default;

PlacementRoofs::PlacementRoofs(const content::Lot& lot) {
    firstLevel_ = lot.roomGraph ? lot.roomGraph->firstLevel : 0;
    if (const auto h = lot.grids.find(content::kFloorHeightGridInstance); h != lot.grids.end() && h->second.elementSize == 4) {
        heights_ = std::make_shared<const array3d::Array3D>(h->second);
    }
    // The eaves stand on the roof's storey, as the scene builds them.
    const scene::Heights heights(lot);
    for (const auto& r : lot.roofs) {
        roofs_.push_back({r.level0, r.type, scene::LotRoof::of(r, lot, heights, nullptr)});
    }
}

// The floor at the corner the game rounds the spot to (half a tile down, to the nearest, ties to even).
float PlacementRoofs::floorHeight(float x, float y, std::int32_t level) const {
    if (!heights_) {
        return 0;
    }
    const auto cx = static_cast<std::int32_t>(std::nearbyint(x - 0.5f)), cy = static_cast<std::int32_t>(std::nearbyint(y - 0.5f));
    const std::int32_t g = level - firstLevel_;
    return heights_->contains(g, cx, cy) ? heights_->f32(g, cx, cy, 0) : 0.0f;
}

bool PlacementRoofs::covers(float x, float y, std::int32_t topLevel) const {
    return std::ranges::any_of(roofs_, [&](const Roof& r) { return r.level >= 0 && r.level <= topLevel && r.shape && r.shape->inGrid(x, y); });
}

bool PlacementRoofs::wallPieceTooLow(std::uint16_t cutouts, std::int16_t direction, float x, float y, std::int32_t level) const {
    using Ends = std::array<std::array<float, 2>, 2>;
    // The ends of the piece each bit stands for, from the tile's centre before turning.
    static constexpr Ends kLowX{{{-0.5f, -0.5f}, {-0.5f, 0.5f}}}, kHighY{{{-0.5f, 0.5f}, {0.5f, 0.5f}}}, kHighX{{{0.5f, 0.5f}, {0.5f, -0.5f}}},
        kFalling{{{-0.5f, 0.5f}, {0.5f, -0.5f}}}, kRising{{{-0.5f, -0.5f}, {0.5f, 0.5f}}};
    static constexpr std::array<Ends, 8> kPieces{kLowX, kHighY, kHighX, kLowX, kFalling, kFalling, kRising, kRising};
    const auto turned = [&](const std::array<float, 2>& at) -> std::array<float, 2> {
        switch (direction) {
        case 0: return {at[1], -at[0]};
        case 4: return {-at[1], at[0]};
        case 6: return {-at[0], -at[1]};
        default: return at;
        }
    };
    const float middleX = std::floor(x) + 0.5f, middleY = std::floor(y) + 0.5f;
    for (std::size_t bit = 0; bit < kPieces.size(); ++bit) {
        if ((cutouts >> bit & 1) == 0) {
            continue;
        }
        for (const auto& end : kPieces[bit]) {
            const auto at = turned(end);
            if (tooLow(middleX + at[0], middleY + at[1], level)) {
                return true;
            }
        }
    }
    return false;
}

bool PlacementRoofs::tooLow(float x, float y, std::int32_t level) const {
    constexpr float kClearance = 0.1f, kStorey = 3.0f, kType15Height = 0.2f, kOverhangRise = 0.001f;
    constexpr std::uint32_t kType15 = 15;
    if (level < 0) {
        return false;
    }
    // Only roofs saved on the spot's storey or the one below can cover it, so a roof storeys higher
    // up doesn't make the rooms under it count as under a roof.
    const bool covered = std::ranges::any_of(roofs_, [&](const Roof& r) {
        return (r.level == level || r.level == level - 1) && r.shape && r.shape->inGrid(x, y);
    });
    if (!covered) {
        return false;
    }
    const float floor = floorHeight(x, y, level);
    float highest = 0;
    for (const Roof& r : roofs_) {
        if (r.level < std::max(level - 1, 0) || r.level > level + 2) {
            continue;
        }
        float h = 0;
        if (r.type == kType15) {
            h = floor + kType15Height;
        } else if (r.shape) {
            h = r.shape->heightFrom(x, y, level);
            // Under the overhang of a roof one storey up there is a full storey's room.
            if (r.level == level + 1 && h == std::numeric_limits<float>::lowest() && r.shape->inGrid(x, y)) {
                h = floorHeight(x, y, r.level) + kOverhangRise;
            }
        } else {
            continue;
        }
        highest = std::max(highest, h);
    }
    return floor + kClearance < highest && highest < floor + kStorey;
}

std::vector<std::array<float, 2>> PlacementRoofs::lowQuarters(std::int32_t level, int width, int height,
                                                              const std::function<bool(int x, int y)>& floored) const {
    std::vector<std::array<float, 2>> low;
    if (level < 0 || width <= 0 || height <= 0) {
        return low;
    }
    std::vector<bool> asked(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const auto ask = [&](const Roof& roof, int x, int y) {
        const auto at = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
        if (asked[at] || (roof.level < level && !floored(x, y))) {
            return;
        }
        asked[at] = true;
        for (const float dx : {0.25f, 0.75f}) {
            for (const float dy : {0.25f, 0.75f}) {
                const std::array<float, 2> middle{static_cast<float>(x) + dx, static_cast<float>(y) + dy};
                if (tooLow(middle[0], middle[1], level)) {
                    low.push_back(middle);
                }
            }
        }
    };
    for (const Roof& r : roofs_) {
        if (!r.shape || r.level < level - 1 || r.level > level + 1) {
            continue;
        }
        if (r.shape->diagonal) {
            for (const auto& [x, y] : r.shape->diagonal->tiles) {
                if (x >= 0 && y >= 0 && x < width && y < height) {
                    ask(r, x, y);
                }
            }
            continue;
        }
        const auto& grid = r.shape->grid;
        const auto& round = r.shape->round;
        if (!grid && !round) {
            continue;
        }
        // The tiles under the roof with its overhang, held to the lot.
        const auto first = [](float edge, int size) { return static_cast<int>(std::clamp(edge, 0.0f, static_cast<float>(size))); };
        const auto last = [](float edge, int size) { return static_cast<int>(std::ceil(std::clamp(edge, 0.0f, static_cast<float>(size)))); };
        const int x1 = last(grid ? grid->maxX() : round->maxX, width), y1 = last(grid ? grid->maxY() : round->maxY, height);
        for (int x = first(grid ? grid->minX : round->minX, width); x < x1; ++x) {
            for (int y = first(grid ? grid->minY : round->minY, height); y < y1; ++y) {
                ask(r, x, y);
            }
        }
    }
    return low;
}

} // namespace ts2::sim
