#include "sim/outside_grid.hpp"

#include "content/awnings.hpp"
#include "diag/log.hpp"
#include "scene/curved_pool.hpp"
#include "scene/lot_parts.hpp"
#include "scene/terrain_water.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

namespace ts2::sim {

namespace {

constexpr float kStoreyHeight = 3.0f;
constexpr float kAbove = 0.001f;      // a top this little above a floor still counts as level with it
constexpr float kPoolDrop = 0.25f;    // the ground over a pool lies this far below its floor height
constexpr std::int32_t kSameHeightUlps = 32;
constexpr std::uint32_t kPoolGridInstance = 0x14;
constexpr std::int32_t kPoolKinds[] = {3, 5};
constexpr std::int32_t kMaxSide = 256, kMaxLevels = 16;

// Each quarter's bit and where the game samples it, from the tile's centre.
struct Quarter {
    std::uint8_t bit;
    float dx, dy;
};
constexpr std::array<Quarter, 4> kQuarters{{{1, -1.0f / 3, 0}, {2, 0, 1.0f / 3}, {4, 1.0f / 3, 0}, {8, 0, -1.0f / 3}}};

// The quarter of a tile holding a point, by its place in the tile: the four triangles between its diagonals.
std::size_t quarterOf(float fx, float fy) {
    if (fx <= fy) {
        return fx + fy < 1 ? 0 : 1;
    }
    return fx + fy < 1 ? 3 : 2;
}

bool sameHeight(float a, float b) {
    const auto order = [](float f) {
        const auto i = std::bit_cast<std::int32_t>(f);
        return i < 0 ? std::numeric_limits<std::int32_t>::min() - i : i;
    };
    return std::abs(static_cast<std::int64_t>(order(a)) - order(b)) <= kSameHeightUlps;
}

const array3d::Array3D* gridOf(const content::Lot& lot, std::uint32_t instance, std::size_t elementSize) {
    const auto it = lot.grids.find(instance);
    return it != lot.grids.end() && it->second.elementSize == elementSize ? &it->second : nullptr;
}

std::int32_t i32(const array3d::Array3D& g, std::int32_t level, std::int32_t x, std::int32_t y, std::size_t index) {
    return static_cast<std::int32_t>(g.u32(level, x, y, index));
}

class Builder {
public:
    explicit Builder(const content::Lot& lot)
        : lot_(lot), ground_(content::gridIndex(lot, 0)), heights_(gridOf(lot, content::kFloorHeightGridInstance, 4)),
          floors_(gridOf(lot, content::kFloorGridInstance, 8)), surface_(gridOf(lot, content::kSurfaceGridInstance, 4)),
          pools_(gridOf(lot, kPoolGridInstance, 16)), blocked_(gridOf(lot, content::kAwningGridInstance, 8)) {
        if (const auto water = lot.flatGrids.find(content::kWaterHeightGridInstance); water != lot.flatGrids.end()) {
            water_ = &water->second;
        }
        if (heights_ != nullptr) {
            top_ = static_cast<std::int32_t>(heights_->levels) - 1 - ground_;
        }
    }

    std::int32_t levels() const { return top_ + 1; }
    std::int32_t belowGround() const { return ground_; }
    const array3d::Array3D* pools() const { return pools_; }

    // The floor's height on a storey at a point, between the heights at the tile's corners.
    float floorHeight(std::int32_t level, float x, float y) const {
        if (heights_ == nullptr || heights_->width < 2 || heights_->height < 2 || top_ < -ground_) {
            return static_cast<float>(level) * kStoreyHeight;
        }
        if (level > top_) {
            return floorHeight(top_, x, y) + static_cast<float>(level - top_) * kStoreyHeight;
        }
        if (level < -ground_) {
            return floorHeight(-ground_, x, y) - static_cast<float>(-ground_ - level) * kStoreyHeight;
        }
        const float maxX = static_cast<float>(heights_->width - 2), maxY = static_cast<float>(heights_->height - 2);
        const float cx = std::clamp(x, 0.0f, maxX + 1), cy = std::clamp(y, 0.0f, maxY + 1);
        const auto ix = static_cast<std::int32_t>(std::min(std::floor(cx), maxX));
        const auto iy = static_cast<std::int32_t>(std::min(std::floor(cy), maxY));
        const float fx = cx - static_cast<float>(ix), fy = cy - static_cast<float>(iy);
        const std::int32_t l = level + ground_;
        auto at = [&](std::int32_t dx, std::int32_t dy) { return std::bit_cast<float>(i32(*heights_, l, ix + dx, iy + dy, 0)); };
        const float low = at(0, 0) + (at(1, 0) - at(0, 0)) * fx, high = at(0, 1) + (at(1, 1) - at(0, 1)) * fx;
        return low + (high - low) * fy;
    }

    // Whether a storey has a floor to stand on in a quarter (the ground always has).
    bool solid(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t q) const {
        if (level == 0) {
            return true;
        }
        const std::int32_t l = level + ground_;
        const auto open = surface_ != nullptr ? surface_->at(l, x, y) : std::span<const std::uint8_t>{};
        return floors_ != nullptr && open.size() == 4 && floors_->i16(l, x, y, q) != 0 && open[q] != 0;
    }

    bool poolBelow(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t q) const {
        const std::int32_t l = level - 1 + ground_;
        if (pools_ == nullptr || l < 0 || !pools_->contains(l, x, y)) {
            return false;
        }
        const std::int32_t kind = i32(*pools_, l, x, y, q);
        return std::find(std::begin(kPoolKinds), std::end(kPoolKinds), kind) != std::end(kPoolKinds);
    }

    bool blocked(std::int32_t level, std::int32_t x, std::int32_t y) const {
        const std::int32_t l = level + ground_;
        return blocked_ != nullptr && blocked_->contains(l, x, y) && i32(*blocked_, l, x, y, 0) != -1;
    }

    // The highest roof covering a point.
    std::optional<float> roofHeight(float px, float py) const {
        std::optional<float> roof;
        for (const auto& [area, grid] : roofs()) {
            if (area[0] <= px && px <= area[2] && area[1] <= py && py <= area[3]) {
                const float h = grid ? grid->surface(px, py) : std::numeric_limits<float>::infinity();
                roof = std::max(roof.value_or(-std::numeric_limits<float>::infinity()), h);
            }
        }
        return roof;
    }

    // What lies over a point: the highest roof covering it, else the highest storey with a floor
    // there, else the ground or the pond on it.
    float topHeight(float px, float py, std::int32_t x, std::int32_t y, std::size_t q) const { return top(px, py, x, y, q).at[2]; }
    LandingSpots::Top top(float px, float py, std::int32_t x, std::int32_t y, std::size_t q) const {
        if (const auto roof = roofHeight(px, py)) {
            return {{px, py, *roof}, 0, true};
        }
        for (std::int32_t level = top_; level >= 1; --level) {
            if (solid(level, x, y, q)) {
                return {{px, py, floorHeight(level, px, py)}, level, false};
            }
        }
        return {{px, py, poolBelow(0, x, y, q) ? floorHeight(0, px, py) - kPoolDrop : floorOrPond(0, px, py, x, y)}, 0, false};
    }

    float floorOrPond(std::int32_t level, float px, float py, std::int32_t x, std::int32_t y) const {
        const float floor = floorHeight(level, px, py);
        return std::max(floor, pondHeight(px, py, x, y).value_or(floor));
    }

    // The water over the ground of a tile with a corner under it.
    std::optional<float> pondHeight(float px, float py, std::int32_t x, std::int32_t y) const {
        if (water_ == nullptr) {
            return std::nullopt;
        }
        for (const auto& [dx, dy] : {std::pair{0, 0}, std::pair{1, 0}, std::pair{0, 1}, std::pair{1, 1}}) {
            const auto level = scene::terrainwater::cornerHeight(*water_, x + dx, y + dy);
            if (level && floorHeight(0, static_cast<float>(x + dx), static_cast<float>(y + dy)) < *level) {
                return scene::terrainwater::heightAt(*water_, px, py);
            }
        }
        return std::nullopt;
    }

private:
    using Roofs = std::vector<std::pair<std::array<float, 4>, std::optional<scene::RoofGrid>>>;

    // Shaped the first time one is asked for, as that costs far more than the rest.
    const Roofs& roofs() const {
        if (!roofs_) {
            roofs_.emplace();
            for (const auto& roof : lot_.roofs) {
                if (!scene::sensibleRoof(roof)) {
                    continue;
                }
                const float eave = floorHeight(content::gridIndex(lot_, roof.level0) - ground_, roof.x0, roof.y0);
                // A roof covers its rectangle, not its overhang. Those not shaped yet cover it at any height.
                const std::array<float, 4> area{std::min(roof.x0, roof.x1), std::min(roof.y0, roof.y1), std::max(roof.x0, roof.x1),
                                                std::max(roof.y0, roof.y1)};
                roofs_->push_back({area, scene::RoofGrid::of(roof, eave)});
            }
        }
        return *roofs_;
    }

    const content::Lot& lot_;
    std::int32_t ground_ = 0, top_ = -1;
    const array3d::Array3D *heights_, *floors_, *surface_, *pools_, *blocked_;
    const terrain::Array2D* water_ = nullptr;
    mutable std::optional<Roofs> roofs_;
};

class Chance {
public:
    explicit Chance(std::uint32_t seed) : state_(seed == 0 ? 1 : seed) {}
    std::uint32_t bits() {
        state_ ^= state_ << 13;
        state_ ^= state_ >> 17;
        state_ ^= state_ << 5;
        return state_;
    }
    float share() { return static_cast<float>(bits() >> 8) / 16777216.0f; }

private:
    std::uint32_t state_;
};

// Whether a rounded corner cuts the pool away at a point.
bool cutByCorner(const content::Lot& lot, float x, float y) {
    return std::ranges::any_of(lot.curvedPools, [&](const content::CurvedPoolCorner& corner) {
        const auto cx = static_cast<float>(corner.x), cy = static_cast<float>(corner.y);
        if (!(std::abs(x - cx) < 1 && std::abs(y - cy) < 1)) {
            return false;
        }
        constexpr float kRadius = 1.85f;  // a little inside the wall
        const auto middle = scene::curvedpool::centre(corner);
        return std::hypot(x - middle[0], y - middle[1]) >= kRadius;
    });
}

struct PoolQuarter {
    std::int32_t x = 0, y = 0;
    std::size_t q = 0;
};

// The water's quarters of each pool. A pool's tiles hang together by their sides.
std::vector<std::vector<PoolQuarter>> poolsOf(const Builder& b, std::int32_t width, std::int32_t height) {
    std::vector<std::vector<PoolQuarter>> pools;
    std::vector<bool> seen(static_cast<std::size_t>(width) * height);
    const auto waterAt = [&](std::int32_t x, std::int32_t y) {
        for (std::size_t q = 0; q < kQuarters.size(); ++q) {
            if (b.poolBelow(0, x, y, q)) {
                return true;
            }
        }
        return false;
    };
    for (std::int32_t x = 0; x < width; ++x) {
        for (std::int32_t y = 0; y < height; ++y) {
            std::vector<std::pair<std::int32_t, std::int32_t>> next;
            const auto visit = [&](std::int32_t tx, std::int32_t ty) {
                if (tx < 0 || ty < 0 || tx >= width || ty >= height || seen[static_cast<std::size_t>(tx) * height + ty] || !waterAt(tx, ty)) {
                    return;
                }
                seen[static_cast<std::size_t>(tx) * height + ty] = true;
                next.emplace_back(tx, ty);
            };
            visit(x, y);
            if (next.empty()) {
                continue;
            }
            auto& pool = pools.emplace_back();
            while (!next.empty()) {
                const auto [tx, ty] = next.back();
                next.pop_back();
                for (std::size_t q = 0; q < kQuarters.size(); ++q) {
                    if (b.poolBelow(0, tx, ty, q)) {
                        pool.push_back({tx, ty, q});
                    }
                }
                visit(tx - 1, ty);
                visit(tx + 1, ty);
                visit(tx, ty - 1);
                visit(tx, ty + 1);
            }
        }
    }
    return pools;
}

// The top storey is left out, as in the game.
void openRoomsWithoutCeiling(const Builder& b, const RoomMap& regions, OutsideGrid::Size size, std::vector<std::uint8_t>& bytes) {
    for (std::int32_t level = 0; level < size.levels && level + 1 < b.levels(); ++level) {
        for (std::int32_t x = 0; x < size.width; ++x) {
            for (std::int32_t y = 0; y < size.height; ++y) {
                for (std::size_t q = 0; q < kQuarters.size(); ++q) {
                    const float px = static_cast<float>(x) + 0.5f + kQuarters[q].dx;
                    const float py = static_cast<float>(y) + 0.5f + kQuarters[q].dy;
                    if (regions.roomAt(level, px, py) <= 0) {
                        continue;
                    }
                    const float floor = b.floorOrPond(level, px, py, x, y);
                    if (sameHeight(floor, b.topHeight(px, py, x, y, q))) {
                        bytes[(static_cast<std::size_t>(level) * size.width + x) * size.height + y] |= kQuarters[q].bit;
                    }
                }
            }
        }
    }
}

constexpr float kFarDown = 10000.0f;  // moves a place where nothing is to be seen out of sight

} // namespace

OutsideGrid::OutsideGrid(const content::Lot& lot, const RoomMap& regions) {
    const Builder b(lot);
    const auto* surface = gridOf(lot, content::kSurfaceGridInstance, 4);
    if (surface == nullptr || b.levels() <= 0) {
        return;
    }
    width_ = std::min(static_cast<std::int32_t>(surface->width), kMaxSide);
    height_ = std::min(static_cast<std::int32_t>(surface->height), kMaxSide);
    levels_ = std::min(b.levels(), kMaxLevels);
    if (static_cast<std::int32_t>(surface->width) > kMaxSide || static_cast<std::int32_t>(surface->height) > kMaxSide ||
        b.levels() > kMaxLevels) {
        diag::warnOnce("outside grid: tiles past 256 and levels past 16 are left out");
    }
    bytes_.assign(static_cast<std::size_t>(width_) * height_ * levels_, 0);
    // This comes first, as a covered quarter outside the rooms closes its whole tile below.
    openRoomsWithoutCeiling(b, regions, {width_, height_, levels_}, bytes_);
    for (std::int32_t level = 0; level < levels_; ++level) {
        for (std::int32_t x = 0; x < width_; ++x) {
            for (std::int32_t y = 0; y < height_; ++y) {
                const std::size_t at = (static_cast<std::size_t>(level) * width_ + x) * height_ + y;
                auto& byte = bytes_[at];
                for (std::size_t q = 0; q < kQuarters.size(); ++q) {
                    const float px = static_cast<float>(x) + 0.5f + kQuarters[q].dx;
                    const float py = static_cast<float>(y) + 0.5f + kQuarters[q].dy;
                    if (regions.roomAt(level, px, py) > 0) {
                        continue;
                    }
                    if (b.blocked(level, x, y)) {
                        byte = 0x10;
                        continue;
                    }
                    const float floor = b.floorOrPond(level, px, py, x, y);
                    const float top = b.topHeight(px, py, x, y, q);
                    const bool ok = !b.solid(level, x, y, q) || sameHeight(floor, top);
                    const bool open = ((level == 0 || top <= floor + kAbove) && ok) || b.poolBelow(level, x, y, q);
                    // A covered quarter marks the whole tile covered, dropping the quarters before it.
                    byte = open ? static_cast<std::uint8_t>(byte | kQuarters[q].bit) : std::uint8_t{0x10};
                }
            }
        }
    }
}

std::uint8_t OutsideGrid::tile(std::int32_t level, std::int32_t x, std::int32_t y) const {
    if (level < 0 || x < 0 || y < 0 || level >= levels_ || x >= width_ || y >= height_) {
        return 0;
    }
    return bytes_[(static_cast<std::size_t>(level) * width_ + x) * height_ + y];
}


std::optional<bool> OutsideGrid::open(std::int32_t level, float x, float y) const {
    if (!(x >= 0 && y >= 0 && x < static_cast<float>(width_) && y < static_cast<float>(height_)) || level < 0 || level >= levels_) {
        return std::nullopt;
    }
    const auto tx = static_cast<std::int32_t>(x), ty = static_cast<std::int32_t>(y);
    const std::size_t q = quarterOf(x - static_cast<float>(tx), y - static_cast<float>(ty));
    return (tile(level, tx, ty) & kQuarters[q].bit) != 0;
}

std::array<float, 3> LandingSpots::top(int viewLevel, bool roofsShown) {
    if (tops.empty()) {
        return {0, 0, -kFarDown};
    }
    nextTop = nextTop < tops.size() ? nextTop : 0;
    const Top& spot = tops[nextTop++];
    std::array<float, 3> at = spot.at;
    if (spot.level > viewLevel || (spot.roof && !roofsShown)) {
        at[2] -= kFarDown;
    }
    return at;
}

std::array<float, 3> LandingSpots::pool() {
    if (pools.empty()) {
        return {0, 0, -kFarDown};
    }
    nextPool = nextPool < pools.size() ? nextPool : 0;
    return pools[nextPool++];
}

LandingSpots landingSpots(const content::Lot& lot, const std::function<float(float x, float y)>& around, std::uint32_t seed) {
    constexpr std::size_t kTops = 20000, kPools = 1000;
    constexpr float kPastTheLot = 25.0f;  // tiles
    LandingSpots out;
    const auto* surface = gridOf(lot, content::kSurfaceGridInstance, 4);
    if (surface == nullptr || surface->width > static_cast<std::uint32_t>(kMaxSide) || surface->height > static_cast<std::uint32_t>(kMaxSide)) {
        return out;
    }
    const Builder b(lot);
    const auto width = static_cast<std::int32_t>(surface->width), height = static_cast<std::int32_t>(surface->height);
    Chance chance(seed);
    const auto alongSide = [&](std::int32_t side) { return -kPastTheLot + chance.share() * (static_cast<float>(side) + 2 * kPastTheLot); };
    out.tops.reserve(kTops);
    for (std::size_t i = 0; i < kTops; ++i) {
        const float x = alongSide(width), y = alongSide(height);
        LandingSpots::Top spot{{x, y, 0}, 0, false};
        if (x >= 0 && y >= 0 && x < static_cast<float>(width) && y < static_cast<float>(height)) {
            const auto tx = static_cast<std::int32_t>(x), ty = static_cast<std::int32_t>(y);
            const std::size_t q = quarterOf(x - static_cast<float>(tx), y - static_cast<float>(ty));
            spot = b.top(x, y, tx, ty, q);
        } else {
            spot.at[2] = around ? around(x, y) : -kFarDown;
        }
        // A roof without a known shape covers its place at any height.
        if (!std::isfinite(spot.at[2])) {
            spot.at[2] = -kFarDown;
        }
        out.tops.push_back(spot);
    }

    const auto pools = poolsOf(b, width, height);
    for (std::size_t i = 0; !pools.empty() && i < kPools; ++i) {
        // Up to a tile further along both sides from the middle of a quarter of the water, which a place past
        // the pool's edge doesn't use.
        const auto& pool = pools[chance.bits() % pools.size()];
        const PoolQuarter& quarter = pool[chance.bits() % pool.size()];
        std::array<float, 3> at{static_cast<float>(quarter.x) + 0.5f + kQuarters[quarter.q].dx, static_cast<float>(quarter.y) + 0.5f + kQuarters[quarter.q].dy, 0};
        at[2] = b.floorHeight(0, at[0], at[1]) - kPoolDrop;
        at[0] += chance.share();
        at[1] += chance.share();
        const auto tx = static_cast<std::int32_t>(at[0]), ty = static_cast<std::int32_t>(at[1]);
        const std::size_t q = quarterOf(at[0] - static_cast<float>(tx), at[1] - static_cast<float>(ty));
        if (tx >= width || ty >= height || !b.poolBelow(0, tx, ty, q) || cutByCorner(lot, at[0], at[1])) {
            at[2] -= kFarDown;
        }
        out.pools.push_back(at);
    }
    return out;
}

bool cameraOutside(const content::Lot& lot, const OutsideGrid& outside, const std::array<float, 3>& eye) {
    if (outside.width() <= 0 || outside.height() <= 0 || outside.levels() <= 0) {
        return true;
    }
    constexpr float kOnFloor = 0.01f;
    const Builder b(lot);
    const float ex = std::isfinite(eye[0]) ? eye[0] : 0, ey = std::isfinite(eye[1]) ? eye[1] : 0;
    std::int32_t level = b.levels() - 1;
    while (level > -b.belowGround() && b.floorHeight(level, ex, ey) >= eye[2] + kOnFloor) {
        --level;
    }
    const float x = std::clamp(ex, 0.0f, static_cast<float>(outside.width() - 1)), y = std::clamp(ey, 0.0f, static_cast<float>(outside.height() - 1));
    if (outside.open(level, x, y).value_or(false)) {
        return true;
    }
    const auto tx = static_cast<std::int32_t>(x), ty = static_cast<std::int32_t>(y);
    if (level <= 0 || b.solid(level, tx, ty, quarterOf(x - static_cast<float>(tx), y - static_cast<float>(ty)))) {
        return false;
    }
    return b.roofHeight(x, y).value_or(0.0f) < eye[2];
}

} // namespace ts2::sim
