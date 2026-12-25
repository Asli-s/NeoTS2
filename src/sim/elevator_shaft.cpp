#include "sim/elevator_shaft.hpp"

#include "sim/placement_walls.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace ts2::sim {

namespace {

constexpr std::size_t kShaftSidesField = 0x67;
constexpr std::uint16_t kShaftSideBits = 0x0F;
constexpr int kShaftTiles = 4;
constexpr std::size_t kFacingField = 1;

std::uint16_t sidesOf(const SimObject& o) {
    return static_cast<std::uint16_t>(o.data[kShaftSidesField]) & kShaftSideBits;
}

// The tile of a shaft that stands there, none of `ignored`'s elevator. x and y are an
// object's, and the ground storey is level 1.
const SimObject* shaftTileAt(const World& world, std::int32_t x, std::int32_t y, std::int32_t level, const SimObject* ignored) {
    return world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        const bool own = ignored != nullptr && (o.id == ignored->id || (o.data[kLeadTileField] > 0 && o.data[kLeadTileField] == ignored->data[kLeadTileField]));
        return !own && sidesOf(o) != 0 && isElevator(o) && o.tile && o.tile->x == x && o.tile->y == y && o.tile->level == level;
    });
}

bool shaftAt(const World& world, std::int32_t x, std::int32_t y, std::int32_t level, const SimObject* ignored) {
    return shaftTileAt(world, x, y, level, ignored) != nullptr;
}

constexpr std::size_t kAboveField = 0x50, kBelowField = 0x51, kBelowAttribute = 0, kAboveAttribute = 1;

std::int16_t leadOf(const SimObject& o) {
    return o.data[kLeadTileField] > 0 ? o.data[kLeadTileField] : o.id;
}

void link(SimObject& lead, std::int16_t above, std::int16_t below) {
    if (lead.data[kAboveField] == above && lead.data[kBelowField] == below) {
        return;
    }
    lead.data[kAboveField] = above;
    lead.data[kBelowField] = below;
    if (lead.attributes.size() <= kAboveAttribute) {
        lead.attributes.resize(kAboveAttribute + 1, 0);
    }
    lead.attributes[kBelowAttribute] = below;
    lead.attributes[kAboveAttribute] = above;
}

} // namespace

bool isElevator(const SimObject& object) {
    constexpr std::size_t kCategoryField = 0x3B;
    constexpr std::int16_t kElevator = 118;
    return object.data[kCategoryField] == kElevator;
}

std::vector<content::WallSegment> shaftSides(const World& world, std::span<const std::int16_t> parts) {
    std::vector<content::WallSegment> sides;
    for (const std::int16_t id : parts) {
        const SimObject* o = world.find(id);
        if (o == nullptr || o->removed || !o->tile || !isElevator(*o)) {
            continue;
        }
        // The walls' x is an object's y.
        const auto facing = static_cast<std::int16_t>((2 - o->data[kFacingField]) & 7);
        for (const auto& e : PlacementWalls::neededEdges(sidesOf(*o), o->tile->y, o->tile->x, facing)) {
            sides.push_back({static_cast<float>(e[0]), static_cast<float>(e[1]), static_cast<float>(e[2]), static_cast<float>(e[3]), o->tile->level - 1});
        }
    }
    return sides;
}

std::vector<content::WallSegment> ownShaftSides(const World& world, std::span<const std::int16_t> parts) {
    auto sides = shaftSides(world, parts);
    std::erase_if(sides, [&](const content::WallSegment& s) {
        const auto left = content::leftQuarter(s), right = content::leftQuarter(s.reversed());
        return shaftAt(world, left.y, left.x, left.level + 1, nullptr) && shaftAt(world, right.y, right.x, right.level + 1, nullptr);
    });
    return sides;
}

bool shaftLinesUp(const World& world, const SimObject& placed, const SnapTarget& at) {
    constexpr std::size_t kElevatorKindField = 0x4C;  // OBJD, 1 for a car and 2 for an extension
    constexpr std::uint16_t kExtension = 2;
    constexpr float kFixed = 65536.0f;
    auto spots = partSpots(world, placed, at);
    spots.push_back({placed.id, at.x, at.y, at.level, at.facing.value_or(placed.data[kFacingField])});
    int above = 0, below = 0;
    for (const PartSpot& spot : spots) {
        const SimObject* part = world.find(spot.id);
        if (part == nullptr || sidesOf(*part) == 0 || spot.x == kOffLot || spot.y == kOffLot) {
            continue;
        }
        const auto x = static_cast<std::int32_t>(std::floor(static_cast<float>(spot.x) / kFixed));
        const auto y = static_cast<std::int32_t>(std::floor(static_cast<float>(spot.y) / kFixed));
        above += shaftAt(world, x, y, spot.level + 1, &placed) ? 1 : 0;
        below += shaftAt(world, x, y, spot.level - 1, &placed) ? 1 : 0;
    }
    const bool extension = placed.definition.field(kElevatorKindField) == kExtension;
    return (above == 0 || above == kShaftTiles) && (below == kShaftTiles || (below == 0 && !extension));
}

void linkElevators(World& world, std::int16_t held) {
    const SimObject* carried = held != 0 ? world.find(held) : nullptr;
    // One shaft tile stands for each elevator, as all of them line up.
    std::map<std::int16_t, const SimObject*> shafts;
    const auto shaft = [&](const SimObject& o) {
        return !o.removed && o.tile && sidesOf(o) != 0 && isElevator(o) && (carried == nullptr || leadOf(o) != leadOf(*carried));
    };
    for (const SimObject* o = world.nextAfter(std::numeric_limits<std::int16_t>::min(), shaft); o != nullptr; o = world.nextAfter(o->id, shaft)) {
        shafts.try_emplace(leadOf(*o), o);
    }
    for (const auto& [id, tile] : shafts) {
        const auto next = [&](int levels) -> std::int16_t {
            const SimObject* there = shaftTileAt(world, tile->tile->x, tile->tile->y, tile->tile->level + levels, carried);
            return there != nullptr ? leadOf(*there) : std::int16_t{-1};
        };
        if (SimObject* lead = world.find(id)) {
            link(*lead, next(1), next(-1));
        }
    }
}

std::vector<std::int16_t> elevatorStack(const World& world, const SimObject& lead) {
    std::vector<std::int16_t> stack;
    for (const std::size_t field : {kAboveField, kBelowField}) {
        std::int16_t next = lead.data[field];
        while (const SimObject* o = next > 0 ? world.find(next) : nullptr) {
            // The links come from the saved lot, so a broken one may lead in a circle or elsewhere.
            if (!isElevator(*o) || o->removed || o->id == lead.id || std::find(stack.begin(), stack.end(), o->id) != stack.end()) {
                break;
            }
            stack.push_back(o->id);
            next = o->data[field];
        }
    }
    stack.push_back(lead.id);
    return stack;
}

std::vector<ElevatorTile> elevatorTiles(const World& world) {
    constexpr std::size_t kWallCutoutsField = 0x45;
    constexpr std::uint16_t kWallCutoutBits = 0xFF;
    const auto stands = [](const SimObject& o) { return !o.removed && o.tile && isElevator(o); };
    std::vector<ElevatorTile> tiles;
    for (const SimObject* o = world.nextAfter(std::numeric_limits<std::int16_t>::min(), stands); o != nullptr; o = world.nextAfter(o->id, stands)) {
        tiles.push_back({o, (static_cast<std::uint16_t>(o->data[kWallCutoutsField]) & kWallCutoutBits) != 0});
    }
    return tiles;
}

} // namespace ts2::sim
