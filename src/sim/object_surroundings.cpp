#include "sim/object_surroundings.hpp"

#include "sim/code_source.hpp"
#include "sim/idle_spot.hpp"
#include "sim/tile_objects.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint16_t kWallAdjacencyChanged = 6, kEatingSurface = 0x19, kSit = 0x1A;  // OBJf entries
constexpr std::size_t kFacing = 1, kContainer = 2, kWalls = 5, kFlags = 8;             // object data
constexpr std::int16_t kSeatFacesTile = 0x100;

bool hasFunction(CodeSource& code, const SimObject& object, std::uint16_t entry) {
    const ObjectType* type = code.objectType(object.definition.guid());
    const auto* functions = type != nullptr ? code.objectFunctions(*type) : nullptr;
    return functions != nullptr && entry < functions->size() && (*functions)[entry].action != 0;
}

std::optional<TileSpot> standingOn(const SimObject& object) {
    if (!object.tile || object.removed) {
        return std::nullopt;
    }
    return TileSpot{object.tile->x, object.tile->y, object.tile->level};
}

// The tile beside `spot` in direction 0, 2, 4 or 6.
TileSpot beside(const TileSpot& spot, int direction) {
    static constexpr std::array<std::pair<int, int>, 4> kSteps{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
    const auto [dx, dy] = kSteps[static_cast<std::size_t>(direction / 2 & 3)];
    return {spot.x + dx, spot.y + dy, spot.level};
}

std::optional<Tile> tileAt(const TileSpot& spot) {
    const auto fits = [](int v) { return v >= 0 && v <= std::numeric_limits<std::uint8_t>::max(); };
    if (!fits(spot.x) || !fits(spot.y) || !fits(spot.level)) {
        return std::nullopt;
    }
    return Tile{static_cast<std::uint8_t>(spot.x), static_cast<std::uint8_t>(spot.y), static_cast<std::uint8_t>(spot.level)};
}

} // namespace

std::int16_t wallAdjacency(const World& world, const SimObject& object) {
    if (!object.tile) {
        return object.data[kWalls];
    }
    // The four sides turn with the object a quarter at a time, and an odd quarter swaps the diagonals.
    const int quarters = -(object.data[kFacing] / 2) & 3;
    const auto wallsOn = [&](int level) {
        const unsigned sides = world.snapWalls().at(level, object.tile->x, object.tile->y);
        unsigned seen = 0;
        seen |= (sides & WallTiles::kLowX) != 0 ? 1u : 0u;
        seen |= (sides & WallTiles::kLowY) != 0 ? 2u : 0u;
        seen |= (sides & WallTiles::kHighX) != 0 ? 4u : 0u;
        seen |= (sides & WallTiles::kHighY) != 0 ? 8u : 0u;
        seen = (seen << quarters | seen >> (4 - quarters)) & 0xFu;
        const bool odd = quarters % 2 != 0;
        seen |= (sides & (odd ? WallTiles::kDiagonalRising : WallTiles::kDiagonalFalling)) != 0 ? 0x10u : 0u;
        seen |= (sides & (odd ? WallTiles::kDiagonalFalling : WallTiles::kDiagonalRising)) != 0 ? 0x20u : 0u;
        return seen;
    };
    const auto bit = [](unsigned seen, unsigned from, unsigned to) { return (seen & from) != 0 ? to : 0u; };
    const int level = object.level - 1;
    const unsigned here = wallsOn(level);
    unsigned out = static_cast<std::uint16_t>(object.data[kWalls]) & 0xFF00u;
    out |= bit(here, 1, 0x01) | bit(here, 2, 0x04) | bit(here, 4, 0x02) | bit(here, 8, 0x08) | bit(here, 0x10, 0x40) | bit(here, 0x20, 0x80);
    if (object.level < 1) {
        const unsigned above = wallsOn(level + 1);
        out |= bit(above, 1, 0x10) | bit(above, 4, 0x20);
    }
    return static_cast<std::int16_t>(static_cast<std::uint16_t>(out));
}

void updateWallAdjacency(World& world, CodeSource& code, std::int16_t id, const FunctionRunner& run, bool always) {
    SimObject* object = world.find(id);
    if (object == nullptr || !object->tile || (!always && !hasFunction(code, *object, kWallAdjacencyChanged))) {
        return;
    }
    const std::int16_t walls = wallAdjacency(world, *object);
    if (walls != object->data[kWalls]) {
        object->data[kWalls] = walls;
        run.function(id, kWallAdjacencyChanged);
    }
}

std::optional<TileSpot> tileSatAt(CodeSource& code, const SimObject& object) {
    const auto spot = standingOn(object);
    if (!spot || object.data[kFacing] % 2 != 0 || object.data[kContainer] > 0 || !hasFunction(code, object, kSit)) {
        return std::nullopt;
    }
    return beside(*spot, object.data[kFacing] & 7);
}

void updateSeatFacing(World& world, CodeSource& code, const TileSpot& spot, const FunctionRunner& run) {
    constexpr std::int16_t kWalkedOver = 0x06;  // object data 8, such as a rug under the seat
    const auto tile = tileAt(spot);
    if (!tile) {
        return;
    }
    bool faced = false;
    for (int direction = 0; direction < 8 && !faced; direction += 2) {
        const auto side = tileAt(beside(spot, direction));
        const SimObject* last = side ? lastOnTile(world, *side, [](const SimObject& o) { return (o.data[kFlags] & kWalkedOver) == 0; }) : nullptr;
        faced = last != nullptr && tileSatAt(code, *last) == spot;
    }
    std::vector<std::int16_t> again;
    for (const SimObject* standing : tileWalk(world, *tile)) {
        SimObject& o = *world.find(standing->id);
        const auto flags = static_cast<std::int16_t>(faced ? o.data[kFlags] | kSeatFacesTile : o.data[kFlags] & ~kSeatFacesTile);
        if (flags != o.data[kFlags]) {
            o.data[kFlags] = flags;
            if (hasFunction(code, o, kEatingSurface)) {
                again.push_back(o.id);
            }
        }
    }
    for (const std::int16_t id : again) {
        if (const SimObject* o = world.find(id); o != nullptr && scriptTile(world, *o)) {
            run.placement(id);
        }
    }
}

std::vector<std::int16_t> objectAndParts(const World& world, const SimObject& object) {
    const std::int16_t lead = object.data[kLeadTileField];
    if (lead <= 0 || object.definition.field(objd::field::kMultiTileMasterId) == 0) {
        return {object.id};
    }
    std::vector<std::int16_t> ids;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (o.data[kLeadTileField] == lead && o.definition.field(objd::field::kMultiTileMasterId) != 0) {
            ids.push_back(o.id);
        }
        return false;
    });
    return ids;
}

std::vector<TileSpot> leaveSeatTiles(World& world, CodeSource& code, const std::vector<std::int16_t>& ids) {
    std::vector<TileSpot> left;
    for (const std::int16_t id : ids) {
        if (SimObject* o = world.find(id); o != nullptr && !o->isPerson()) {
            if (const auto spot = tileSatAt(code, *o)) {
                left.push_back(*spot);
            }
            o->data[kFlags] &= static_cast<std::int16_t>(~kSeatFacesTile);
        }
    }
    return left;
}

void settleSurroundings(World& world, CodeSource& code, const std::vector<std::int16_t>& ids, const std::vector<TileSpot>& left,
                        const FunctionRunner& run) {
    for (const TileSpot& spot : left) {
        updateSeatFacing(world, code, spot, run);
    }
    for (const std::int16_t id : ids) {
        const SimObject* o = world.find(id);
        if (o == nullptr || o->isPerson() || o->data[kContainer] > 0) {
            continue;
        }
        const auto spot = standingOn(*o);
        const auto faced = tileSatAt(code, *o);
        if (spot) {
            updateSeatFacing(world, code, *spot, run);
        }
        if (faced) {
            updateSeatFacing(world, code, *faced, run);
        }
    }
    for (const std::int16_t id : ids) {
        if (const SimObject* o = world.find(id); o != nullptr && !o->isPerson()) {
            updateWallAdjacency(world, code, id, run);
        }
    }
}

} // namespace ts2::sim
