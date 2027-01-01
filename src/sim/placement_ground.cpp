#include "sim/placement_ground.hpp"

#include "sim/come_and_see.hpp"
#include "sim/ground_click.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace ts2::sim {

namespace {

constexpr int kQuarters = 4;
// Platform regions 3 and 5 are pools (see World::platformRegion).
constexpr std::int32_t kPool = 3, kOtherPool = 5;
// Object data 8 bit 0x4000 lets the object stand on a floor without a surface, data 0x2A bit 0x200 on none.
constexpr std::uint16_t kNoSurfaceFlag = 0x4000, kNeedsNoFloor = 0x200;

template <typename Map>
std::optional<array3d::Array3D> grid(const Map& grids, std::uint32_t instance, std::size_t elementSize) {
    const auto g = grids.find(instance);
    if (g == grids.end() || g->second.elementSize != elementSize) {
        return std::nullopt;
    }
    return g->second;
}

// Come And See, its deleted copy and one more, Go Here, Swim Here, Fish Here and the grave marker.
bool standsUnderAnyCeiling(std::uint32_t guid) {
    static constexpr std::array<std::uint32_t, 7> kHelpers{kComeAndSeeGuid, kComeAndSeeDeletedGuid, 0xEC85F0F3, destination::kGoHere,
                                                           destination::kSwimHere, destination::kFishHere, 0x6CD4A8BC};
    return std::ranges::find(kHelpers, guid) != kHelpers.end();
}

} // namespace

PlacementGround::PlacementGround(const content::Lot& lot) : bounds_(lot.worldBounds) {
    firstLevel_ = lot.roomGraph ? lot.roomGraph->firstLevel : 0;
    floors_ = grid(lot.grids, content::kFloorGridInstance, 8);
    surfaces_ = grid(lot.grids, content::kSurfaceGridInstance, 4);
    heights_ = grid(lot.grids, content::kFloorHeightGridInstance, 4);
    regions_ = grid(lot.grids, content::kPlatformRegionGridInstance, 16);
    if (const auto w = lot.flatGrids.find(content::kWaterHeightGridInstance); w != lot.flatGrids.end()) {
        water_ = w->second;
    }
    roundCorners_ = lot.curvedPools;
}

bool PlacementGround::validTile(const Tile& t) const {
    return bounds_ && t.x >= bounds_->minX && t.x <= bounds_->maxX && t.y >= bounds_->minY && t.y <= bounds_->maxY &&
           t.level >= bounds_->minLevel && t.level <= bounds_->maxLevel;
}

// A corner may lie on the lot's far edges.
bool PlacementGround::validCorner(std::int32_t x, std::int32_t y, std::int32_t level) const {
    return bounds_ && x >= bounds_->minX && x <= bounds_->maxX + 1 && y >= bounds_->minY && y <= bounds_->maxY + 1 &&
           level >= bounds_->minLevel && level <= bounds_->maxLevel;
}

bool PlacementGround::floorTest(const Tile& t, bool all, bool surface, unsigned quarters) const {
    const std::int32_t g = t.level - firstLevel_;
    if (!floors_ || !floors_->contains(g, t.x, t.y)) {
        return false;
    }
    for (int k = 0; k < kQuarters; ++k) {
        if ((quarters >> k & 1) == 0) {
            continue;
        }
        const bool floored = floors_->i16(g, t.x, t.y, static_cast<std::size_t>(k)) != 0;
        if (all && !floored) {
            return false;
        }
        if (!all && floored) {
            return true;
        }
    }
    if (!surface || !all) {
        return all;
    }
    if (!surfaces_ || !surfaces_->contains(g, t.x, t.y)) {
        return false;
    }
    const auto cell = surfaces_->at(g, t.x, t.y);
    if (cell.size() < static_cast<std::size_t>(kQuarters)) {
        return false;
    }
    for (int k = 0; k < kQuarters; ++k) {
        if ((quarters >> k & 1) != 0 && cell[static_cast<std::size_t>(k)] == 0) {
            return false;
        }
    }
    return true;
}

bool PlacementGround::surfaceAt(std::int32_t level, std::int32_t x, std::int32_t y, int quarter) const {
    const std::int32_t g = level - firstLevel_;
    if (quarter < 0 || quarter >= 4 || !surfaces_ || !surfaces_->contains(g, x, y)) {
        return false;
    }
    const auto cell = surfaces_->at(g, x, y);
    const auto i = static_cast<std::size_t>(quarter);
    return i < cell.size() && cell[i] != 0 && (level == 0 || flat({x, y, level}));
}

bool PlacementGround::solidFloor(const Tile& t, bool all, bool surface, unsigned quarters) const {
    return t.level == 0 || floorTest(t, all, surface, quarters);
}

std::int32_t PlacementGround::wholeRegion(const Tile& t) const {
    const std::int32_t g = t.level - firstLevel_;
    if (!validTile(t) || !regions_ || !regions_->contains(g, t.x, t.y)) {
        return -1;
    }
    const auto first = static_cast<std::int32_t>(regions_->u32(g, t.x, t.y, 0));
    for (int k = 1; k < kQuarters; ++k) {
        if (static_cast<std::int32_t>(regions_->u32(g, t.x, t.y, static_cast<std::size_t>(k))) != first) {
            return -1;
        }
    }
    return first;
}

bool PlacementGround::anyQuarterRegion(const Tile& t, std::int32_t a, std::int32_t b, unsigned quarters) const {
    const std::int32_t g = t.level - firstLevel_;
    if (!validTile(t) || !regions_ || !regions_->contains(g, t.x, t.y)) {
        return false;
    }
    for (int k = 0; k < kQuarters; ++k) {
        const auto r = static_cast<std::int32_t>(regions_->u32(g, t.x, t.y, static_cast<std::size_t>(k)));
        if ((quarters >> k & 1) != 0 && (r == a || r == b)) {
            return true;
        }
    }
    return false;
}

// Only the ground storey has water: a corner is under it when the ground lies below the water's height.
bool PlacementGround::cornerUnderWater(std::int32_t x, std::int32_t y, std::int32_t level) const {
    if (level != 0 || !validCorner(x, y, level) || !water_ || !heights_) {
        return false;
    }
    const std::int32_t g = -firstLevel_;
    const auto water = water_->f32(x, y);
    if (!water || !heights_->contains(g, x, y)) {
        return false;
    }
    return heights_->f32(g, x, y, 0) < *water;
}

// The game compares the four corner heights exactly.
bool PlacementGround::flat(const Tile& t) const {
    const std::int32_t g = t.level - firstLevel_;
    if (!heights_ || !heights_->contains(g, t.x + 1, t.y + 1) || t.x < 0 || t.y < 0) {
        return false;
    }
    const float z = heights_->f32(g, t.x, t.y, 0);
    return heights_->f32(g, t.x, t.y + 1, 0) == z && heights_->f32(g, t.x + 1, t.y + 1, 0) == z && heights_->f32(g, t.x + 1, t.y, 0) == z;
}

// The storey above, when it exists (and with every quarter floored when `needFloorAbove`), lies
// less than a storey (3.0) above this one at one of the tile's corners.
bool PlacementGround::lowCeiling(const Tile& t, bool needFloorAbove) const {
    constexpr float kStorey = 3.0f, kSlack = 0.001f;
    const Tile above{t.x, t.y, t.level + 1};
    if (!validTile(above) || (needFloorAbove && !floorTest(above, true, true)) || !heights_) {
        return false;
    }
    const std::int32_t g = t.level - firstLevel_;
    for (const auto [dx, dy] : {std::pair{0, 0}, {0, 1}, {1, 1}, {1, 0}}) {
        const std::int32_t cx = t.x + dx, cy = t.y + dy;
        if (!validCorner(cx, cy, t.level) || !validCorner(cx, cy, above.level) || !heights_->contains(g, cx, cy) ||
            !heights_->contains(g + 1, cx, cy)) {
            continue;
        }
        if (heights_->f32(g + 1, cx, cy, 0) - heights_->f32(g, cx, cy, 0) + kSlack < kStorey) {
            return true;
        }
    }
    return false;
}

bool PlacementGround::beach(std::optional<std::uint8_t> side, float x, float y, std::int32_t level, int mask) const {
    return level == 0 && bounds_ && content::isBeachLocation(*bounds_, side, x, y, mask);
}

bool PlacementGround::anyCornerUnderWater(const Tile& t) const {
    return cornerUnderWater(t.x, t.y, t.level) || cornerUnderWater(t.x, t.y + 1, t.level) || cornerUnderWater(t.x + 1, t.y, t.level) ||
           cornerUnderWater(t.x + 1, t.y + 1, t.level);
}

bool PlacementGround::besidePond(const Tile& t) const {
    if (anyCornerUnderWater(t)) {
        return false;
    }
    for (const auto [dx, dy] : {std::pair{-1, 0}, {0, -1}, {0, 1}, {1, 0}}) {
        const Tile beside{t.x + dx, t.y + dy, t.level};
        if (validTile(beside) && anyCornerUnderWater(beside)) {
            return true;
        }
    }
    return false;
}

// The far edges count as on the lot.
bool PlacementGround::onLot(float x, float y) const {
    return bounds_ && x >= static_cast<float>(bounds_->minX) && x <= static_cast<float>(bounds_->maxX + 1) &&
           y >= static_cast<float>(bounds_->minY) && y <= static_cast<float>(bounds_->maxY + 1);
}

PlacementGround::Tile PlacementGround::tileAt(float x, float y, std::int32_t level) {
    return {static_cast<std::int32_t>(std::floor(x)), static_cast<std::int32_t>(std::floor(y)), level};
}

bool PlacementGround::standable(const Tile& t, bool surface, const FloorStandIn& standIn, unsigned quarters) const {
    if (!solidFloor(t, true, surface, quarters) && !(standIn && standIn(t.level, t.x, t.y))) {
        return false;
    }
    // Nothing stands over a pool on the storey below.
    return !anyQuarterRegion(Tile{t.x, t.y, t.level - 1}, kPool, kOtherPool, quarters);
}

std::optional<std::int16_t> PlacementGround::footprintCode(const PlacedFlags& object, const GroundSpot& spot,
                                                           const FloorStandIn& standIn) const {
    constexpr std::int16_t kOutOfBounds = 2, kNothingUnder = 0x13;
    bool held = true;
    for (const GameRect& r : spot.footprint) {
        if (!onLot(r.x0, r.y0) || !onLot(r.x0, r.y1) || !onLot(r.x1, r.y0) || !onLot(r.x1, r.y1)) {
            return kOutOfBounds;
        }
        const Tile corner = tileAt(r.x0, r.y0, spot.level);
        const int quarter = World::pointQuarter(r.x0 - static_cast<float>(corner.x), r.y0 - static_cast<float>(corner.y));
        held = held && standable(corner, !(object.flags & kNoSurfaceFlag), standIn, 1u << quarter);
    }
    return held || (object.placement & kNeedsNoFloor) ? std::nullopt : std::optional(kNothingUnder);
}

bool PlacementGround::footprintFlat(const GroundSpot& spot) const {
    return std::all_of(spot.footprint.begin(), spot.footprint.end(), [&](const GameRect& r) {
        return flat(tileAt(r.x0, r.y0, spot.level)) && flat(tileAt(r.x0, r.y1, spot.level)) && flat(tileAt(r.x1, r.y0, spot.level)) &&
               flat(tileAt(r.x1, r.y1, spot.level));
    });
}

std::vector<std::int16_t> PlacementGround::codes(const PlacedFlags& object, const GroundSpot& spot, const FloorStandIn& standIn) const {
    constexpr std::uint16_t kOnFloor = 0x1, kOnGround = 0x2, kInWater = 0x4, kOnSlope = 0x100, kInPool = 0x800, kOnFenceTop = 0x2000,
                            kFloats = 0x4000;
    constexpr std::uint16_t kNeedsSnow = 0x2, kNeedsNoFloor3 = 0x4, kBesidePond = 0x8, kNoDeepSnow = 0x10, kBeachFar = 0x40,
                            kBeachMiddle = 0x80, kBeachNear = 0x100;
    constexpr int kFarBand = 4, kMiddleBand = 2, kNearBand = 1, kDeepSnow = 2;
    const std::uint16_t p = object.placement, f3 = object.flags3;
    const std::int32_t level = spot.level;
    if (!onLot(spot.x, spot.y)) {
        return {2};
    }
    const bool spans = !spot.footprint.empty();
    if (spans) {
        if (const auto code = footprintCode(object, spot, standIn)) {
            return {*code};
        }
    }
    if (level < bounds_->minLevel || level > bounds_->maxLevel) {
        return {3};
    }
    std::vector<std::int16_t> codes;
    const Tile tile = tileAt(spot.x, spot.y, level);
    const bool needsFloor = !(p & kNeedsNoFloor) && (spans ? !spot.poolWater : !(f3 & kNeedsNoFloor3));
    const bool surface = !(object.flags & kNoSurfaceFlag);
    // The middle of an object that spans tiles needs only its own quarter, with or without a pool below.
    const unsigned middle = 1u << World::pointQuarter(spot.x - static_cast<float>(tile.x), spot.y - static_cast<float>(tile.y));
    const bool stands = spans ? solidFloor(tile, true, surface, middle) || (standIn && standIn(level, tile.x, tile.y))
                              : standable(tile, surface, standIn);
    if (needsFloor && !stands) {
        codes.push_back(0x8F);
    }
    const std::int32_t region = wholeRegion(tile);
    const bool pool = region == kPool || region == kOtherPool;
    const bool onPost = (p & kOnFenceTop) && spot.onFencePost;
    // What is under a fence doesn't matter to an object on its post, but the ground must still be level.
    if (!onPost) {
        if (!(p & kInWater) && !(p & kFloats) && anyCornerUnderWater(tile)) {
            codes.push_back(0x91);
        }
        if (!(p & kInPool) && pool) {
            codes.push_back(0x90);
        }
    }
    const auto inRoundCorner = [&](const content::CurvedPoolCorner& c) {
        return std::fabs(spot.x - static_cast<float>(c.x)) <= 1 && std::fabs(spot.y - static_cast<float>(c.y)) <= 1;
    };
    if (pool && (p & kInPool) && object.needsPoolEdge && std::ranges::any_of(roundCorners_, inRoundCorner)) {
        codes.push_back(0x90);
    }
    if (!(p & kOnSlope) && (!flat(tile) || !footprintFlat(spot))) {
        codes.push_back(0x12);
    }
    if (!onPost) {
        const bool allWater = cornerUnderWater(tile.x, tile.y, level) && cornerUnderWater(tile.x, tile.y + 1, level) &&
                              cornerUnderWater(tile.x + 1, tile.y, level) && cornerUnderWater(tile.x + 1, tile.y + 1, level);
        const bool farBand = beach(spot.beachSide, spot.x, spot.y, level, kFarBand);
        const std::int32_t below = wholeRegion(Tile{tile.x, tile.y, level - 1});
        const bool open = !allWater && !pool && below != kPool && below != kOtherPool && !farBand;
        const bool needsBeach = (f3 & kBeachFar) && !(p & kOnGround);
        if (!(p & kOnFloor) && open && floorTest(tile, false, true)) {
            codes.push_back(needsBeach ? 0xA6 : 0x8D);
        }
        if (!(p & kOnGround) && open && solidFloor(tile, true, true) && !floorTest(tile, true, true)) {
            codes.push_back(needsBeach ? 0xA6 : 0x8E);
        }
        if (!(f3 & kBeachFar) && farBand) {
            codes.push_back(0x9F);
        }
        if (!(f3 & kBeachMiddle) && beach(spot.beachSide, spot.x, spot.y, level, kMiddleBand)) {
            codes.push_back(0xA0);
        }
        if (!(f3 & kBeachNear) && beach(spot.beachSide, spot.x, spot.y, level, kNearBand)) {
            codes.push_back(0xA1);
        }
    }
    if ((p & kOnFenceTop) && !onPost) {
        codes.push_back(0x7A);
    }
    // Data 0x52 bit 0x20 lets an object stand under a low ceiling, and so does a model with a node named
    // "post_trans", which a deck's support column has. Objects of type 5 and 10 don't need the storey
    // above to be floored.
    constexpr std::uint16_t kUnderLowCeiling = 0x20;
    constexpr int kType5 = 5, kType10 = 10;
    if (!(f3 & kUnderLowCeiling) && !object.postTrans && !standsUnderAnyCeiling(object.guid) && lowCeiling(tile, object.type != kType5 && object.type != kType10)) {
        codes.push_back(0x2F);
    }
    if ((f3 & kNeedsSnow) && spot.snowDepth != kDeepSnow) {
        codes.push_back(0x3C);
    }
    if ((f3 & kNoDeepSnow) && spot.snowDepth == kDeepSnow) {
        codes.push_back(0x3F);
    }
    if ((f3 & kBesidePond) && !besidePond(tile)) {
        codes.push_back(0x3E);
    }
    return codes;
}

} // namespace ts2::sim
