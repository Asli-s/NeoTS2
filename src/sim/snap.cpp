#include "sim/snap.hpp"

#include "diag/log.hpp"
#include "sim/idle_spot.hpp"
#include "sim/route_goals.hpp"
#include "sim/turn.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>
#include <set>

namespace ts2::sim {

namespace {
constexpr float kFixedPoint = 65536.0f;
constexpr float kLotLimit = 256;  // tiles, a lot is never wider
constexpr std::uint32_t kBoneSlot = 0x20000;  // slot entry flag word: placed by a bone of the model
constexpr std::uint32_t kFaceSlot = 1u << 12;
constexpr std::uint32_t kSkipRoomCheck = 1u << 11;
constexpr std::uint32_t kSkipWallCheck = 1u << 19;

float tiles(std::int32_t fixed) {
    return static_cast<float>(fixed) / kFixedPoint;
}

bool onLot(float x, float y) {
    return x >= 0 && y >= 0 && x < kLotLimit && y < kLotLimit;
}

// The slot's first allowed facing, 0 when it allows none.
int slotFacing(const slot::Entry& slot) {
    for (int direction = 0; direction < 8; ++direction) {
        if (slot.allowsFacing(direction)) {
            return direction;
        }
    }
    return 0;
}
constexpr float kPi = 3.14159265358979f;

// A bone's turn as facing steps of 45 degrees, rounded to the nearest.
int boneSteps(float yaw) {
    return static_cast<int>(std::lround(std::remainder(yaw, 2 * kPi) / (kPi / 4)));
}
} // namespace

bool isBoneSlot(const slot::Entry& slot) {
    return (slot.objectFlags & kBoneSlot) != 0;
}

float routingRadius(const SimObject& object) {
    constexpr std::size_t kLifeStage = 0x3A, kSpecies = 0xBA;
    constexpr std::int16_t kLargeDog = 1, kCat = 3, kNewest = 1, kElder = 0x33;
    const std::int16_t species = object.isPerson() ? object.personData[kSpecies] : std::int16_t{0};
    const std::int16_t stage = object.isPerson() ? object.personData[kLifeStage] : std::int16_t{0};
    if (species < kLargeDog || species > kCat || stage > kElder) {
        return 0;
    }
    if (stage <= kNewest) {
        return 0.07089f;
    }
    return species == kLargeDog ? 0.38f : 0.184f;
}

float slotPush(const slot::Entry& slot, float radius) {
    constexpr std::uint32_t kInward = 1u << 28, kNoPush = 1u << 29;
    if ((slot.routingFlags & kNoPush) != 0) {
        return 0;
    }
    return (slot.routingFlags & kInward) != 0 ? -radius : radius;
}

std::optional<SnapTarget> routingSlotTarget(const SimObject& owner, const slot::Entry& slot, const std::optional<ModelBone>& bone, float radius) {
    const bool atBone = isBoneSlot(slot);
    if (atBone && (!bone || !std::isfinite(bone->yaw))) {
        return std::nullopt;
    }
    // The offset, (x, -y) or the bone's (x, y), turns with the owner's facing, 45 degrees a step,
    // facing 2 leaving it as it is. As in Wall in Front, that turn works on the world's axes, which are
    // the position's y and x.
    float offsetX = atBone ? bone->x : slot.x, offsetY = atBone ? bone->y : -slot.y;
    // Out is the way the bone's or the slot's own back faces.
    if (const float push = slotPush(slot, radius); push != 0) {
        const float turn = atBone ? bone->yaw : static_cast<float>(-slotFacing(slot)) * kPi / 4;
        offsetX += push * std::sin(turn);
        offsetY -= push * std::cos(turn);
    }
    const float angle = static_cast<float>(2 - owner.data[1]) * kPi / 4;
    const float c = std::cos(angle), s = std::sin(angle);
    const float worldX = offsetX * c - offsetY * s;
    const float worldY = offsetX * s + offsetY * c;
    const float x = tiles(owner.x) + worldY, y = tiles(owner.y) + worldX;
    // Far beyond any lot a position no longer fits the object's 16.16 numbers.
    constexpr float kFarLimit = 30000;
    if (!(std::abs(x) < kFarLimit && std::abs(y) < kFarLimit)) {
        return std::nullopt;
    }
    SnapTarget target;
    // Cut off, not rounded. A chair's side then lies just within the 0.02 tiles by which a route may
    // end in the margin of a deep desk.
    target.x = static_cast<std::int32_t>(x * kFixedPoint);
    target.y = static_cast<std::int32_t>(y * kFixedPoint);
    target.level = owner.level;
    if ((slot.routingFlags & kFaceSlot) != 0) {
        target.facing = atBone ? boneSlotFacing(owner, *bone) : static_cast<std::int16_t>((owner.data[1] + slotFacing(slot)) & 7);
    }
    target.checkRoom = (slot.routingFlags & kSkipRoomCheck) == 0;
    target.checkWalls = (slot.routingFlags & kSkipWallCheck) == 0;
    return target;
}

std::int16_t boneSlotFacing(const SimObject& owner, const ModelBone& bone) {
    return static_cast<std::int16_t>((owner.data[1] - boneSteps(bone.yaw)) & 7);
}

namespace {

// Whether (x, y) in tiles is on the lot, by the lot's own size where the room map knows it. The
// far edge itself counts as on the lot only with `withFarEdge`, as the placement test counts it.
// The room check tests the tile, so for it the far edge is off the lot.
bool inLot(const World& world, float x, float y, bool withFarEdge = false) {
    const auto& rooms = world.rooms();
    if (rooms.positionWidth() <= 0 || rooms.positionHeight() <= 0) {
        return onLot(x, y);
    }
    const float width = static_cast<float>(rooms.positionWidth()), height = static_cast<float>(rooms.positionHeight());
    if (withFarEdge) {
        return x >= 0 && y >= 0 && x <= width && y <= height;
    }
    return onLot(x, y) && x < width && y < height;
}

} // namespace

bool doorInPiece(const World& world, int x, int y, std::int32_t level, std::uint8_t side) {
    constexpr std::uint16_t kDoorType = 8;
    constexpr std::size_t kLeadField = 0x13;
    const int acrossX = side == WallTiles::kLowX ? x - 1 : side == WallTiles::kHighX ? x + 1 : x;
    const int acrossY = side == WallTiles::kLowY ? y - 1 : side == WallTiles::kHighY ? y + 1 : y;
    const auto at = [&](const SimObject& o, int tx, int ty) {
        return !o.removed && o.tile && o.tile->x == tx && o.tile->y == ty && o.tile->level == level;
    };
    const auto group = [](const SimObject& o) { return o.data[kLeadField] != 0 ? o.data[kLeadField] : o.id; };
    const SimObject* door = world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!at(o, x, y) || o.definition.field(objd::field::kType) != kDoorType || o.definition.field(objd::field::kMultiTileMasterId) == 0) {
            return false;
        }
        return world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& part) {
                   return part.id != o.id && at(part, acrossX, acrossY) && group(part) == group(o);
               }) != nullptr;
    });
    return door != nullptr;
}

namespace {

// Whether the point (x, y) in tiles on `level` (1 = ground) is within Snap's 0.3 tiles of a wall
// piece of its own tile (see snapRefusal).
bool nearWall(const World& world, float x, float y, std::int32_t level) {
    constexpr float kRadius = 0.3f, kRoot2 = 1.41421356f;
    if (!(std::fabs(x) < kLotLimit && std::fabs(y) < kLotLimit)) {
        return false;
    }
    const int tx = static_cast<int>(std::floor(x)), ty = static_cast<int>(std::floor(y));
    const std::uint8_t sides = world.nearWalls().at(level - 1, tx, ty);
    const float fx = x - static_cast<float>(tx), fy = y - static_cast<float>(ty);
    const auto close = [&](float ax, float ay) { return (fx - ax) * (fx - ax) + (fy - ay) * (fy - ay) < kRadius * kRadius; };
    struct Piece {
        std::uint8_t side;
        float distance;  // to the piece's line
        float x0, y0, x1, y1;  // its ends on the tile
    };
    const Piece pieces[] = {
        {WallTiles::kLowX, fx, 0, 0, 0, 1},
        {WallTiles::kLowY, fy, 0, 0, 1, 0},
        {WallTiles::kHighX, 1 - fx, 1, 0, 1, 1},
        {WallTiles::kHighY, 1 - fy, 0, 1, 1, 1},
        {WallTiles::kDiagonalFalling, std::fabs(fx - (1 - fy)) / kRoot2, 0, 1, 1, 0},
        {WallTiles::kDiagonalRising, std::fabs(fx - fy) / kRoot2, 0, 0, 1, 1},
    };
    for (const Piece& p : pieces) {
        if ((sides & p.side) == 0) {
            continue;
        }
        if (doorInPiece(world, tx, ty, level, p.side) ? close(p.x0, p.y0) || close(p.x1, p.y1) : p.distance < kRadius) {
            return true;
        }
    }
    return false;
}

} // namespace

SnapRefusal snapRefusal(const World& world, const SimObject& object, const SnapTarget& target) {
    const float fromX = tiles(object.x), fromY = tiles(object.y), toX = tiles(target.x), toY = tiles(target.y);
    constexpr std::size_t kSimFlagsPersonData = 0x44;
    constexpr std::int16_t kNoWallCheck = 0x04;
    if (object.isPerson() && (object.personData[kSimFlagsPersonData] & kNoWallCheck) == 0 && nearWall(world, toX, toY, target.level)) {
        return SnapRefusal::NearWall;
    }
    // Without the room check the placement test finds a spot off the lot (see placementCode).
    if (!inLot(world, toX, toY)) {
        return target.checkRoom ? SnapRefusal::OffLot : SnapRefusal::None;
    }
    if (target.checkRoom && (!onLot(fromX, fromY) || world.rooms().roomAtPosition(object.level - 1, fromX, fromY) !=
                                                         world.rooms().roomAtPosition(target.level - 1, toX, toY))) {
        return SnapRefusal::NotSameRoom;
    }
    // The game tests walls only for a move that changes both x and y, so a straight move along a
    // tile row passes. Only walls and fences with a covering count, so a stage's edges don't stop
    // a Sim stepping off its stairs. A piece with a door in it lets the move through. Of several
    // pieces crossed the game asks about one, and which is not known yet, so here all need a door.
    const bool slants = object.x != target.x && object.y != target.y;
    if (target.checkWalls && slants && object.level == target.level && onLot(fromX, fromY) &&
        wallCrosses(world.snapWalls(), object.level - 1, fromX, fromY, toX, toY,
                    [&](int x, int y, WallTiles::Side side) { return !doorInPiece(world, x, y, object.level, side); })) {
        return SnapRefusal::WallInTheWay;
    }
    return SnapRefusal::None;
}

void snapTo(World& world, SimObject& object, const SnapTarget& target) {
    object.x = target.x;
    object.y = target.y;
    object.level = target.level;
    object.takeDrawnOffset();
    if (onLot(tiles(target.x), tiles(target.y))) {
        world.putOnTile(object, Tile{static_cast<std::uint8_t>(target.x >> 16), static_cast<std::uint8_t>(target.y >> 16),
                                     static_cast<std::uint8_t>(target.level)});
        world.updateRoom(object);
    } else {
        object.tile.reset();
    }
    if (target.facing) {
        object.data[1] = *target.facing;
        object.heading.reset();
    }
    world.markFootprintChanged(object.id);
    moveContents(world, object);
    moveParts(world, object);
}

void leaveLot(World& world, SimObject& object) {
    constexpr std::size_t kRoomField = 0x1D;
    snapTo(world, object, SnapTarget{kOffLot, kOffLot, object.level, std::nullopt, false, false});
    const std::int16_t lead = object.data[kLeadTileField];
    const bool isPart = object.definition.field(objd::field::kMultiTileMasterId) != 0 && lead > 0;
    world.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](SimObject& o) {
        if (o.id == object.id || (isPart && o.data[kLeadTileField] == lead && o.definition.field(objd::field::kMultiTileMasterId) != 0)) {
            o.data[kRoomField] = -1;
            world.updateRoom(o);
        }
        return false;
    });
}

void moveContents(World& world, const SimObject& container, int depth) {
    constexpr int kDepthLimit = 8;  // slots inside slots, and a broken save can make a loop
    if (depth >= kDepthLimit) {
        return;
    }
    for (const std::int16_t id : container.slots) {
        SimObject* inside = id > 0 ? world.find(id) : nullptr;
        if (inside == nullptr || inside->data[2] != container.id) {
            continue;
        }
        inside->x = container.x;
        inside->y = container.y;
        inside->level = container.level;
        world.markFootprintChanged(inside->id);
        moveContents(world, *inside, depth + 1);
    }
}

void takeOutOfSlot(World& world, SimObject& object) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    if (object.data[kContainerField] > 0) {
        if (SimObject* old = world.findIncludingRemoved(object.data[kContainerField])) {
            const auto oldSlot = static_cast<std::size_t>(object.data[kSlotField]);
            if (oldSlot < old->slots.size() && old->slots[oldSlot] == object.id) {
                old->slots[oldSlot] = 0;
            }
        }
    }
    object.data[kContainerField] = 0;
    object.data[kSlotField] = -1;
}

std::int16_t slotHolder(const World& world, const SimObject& object) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    const SimObject* holder = world.findIncludingRemoved(object.data[kContainerField]);
    const auto slot = static_cast<std::size_t>(object.data[kSlotField]);
    return holder != nullptr && slot < holder->slots.size() && holder->slots[slot] == object.id ? holder->id : std::int16_t{0};
}

std::optional<std::int16_t> lockedTileRefusal(const World& world, const SimObject& object, const SnapTarget& target) {
    constexpr std::size_t kNeedsFlagsField = 0x28, kPlacementFlagsField = 0x2A;
    constexpr std::int16_t kNeedsLockedTile = 0x400, kAnywhere = 0x40;
    constexpr std::int16_t kLockedCode = 2, kNoMessage = 0;
    if ((object.data[kPlacementFlagsField] & kAnywhere) != 0 || !world.lockedTile()) {
        return std::nullopt;
    }
    // The grid counts tiles as scripts do, a position's y first, and storeys from 0.
    const auto refusal = [&](const SimObject& part, std::int32_t x, std::int32_t y, std::int32_t level) -> std::optional<std::int16_t> {
        const bool locked = world.lockedTile()(level - 1, static_cast<int>(std::floor(tiles(y))), static_cast<int>(std::floor(tiles(x)))).value_or(false);
        const bool needsLocked = (part.data[kNeedsFlagsField] & kNeedsLockedTile) != 0;
        if (locked == needsLocked) {
            return std::nullopt;
        }
        return locked ? kLockedCode : kNoMessage;
    };
    if (const auto code = refusal(object, target.x, target.y, target.level)) {
        return code;
    }
    for (const PartSpot& spot : partSpots(world, object, target)) {
        const SimObject* part = world.find(spot.id);
        if (part == nullptr || spot.x == kOffLot) {
            continue;
        }
        if (const auto code = refusal(*part, spot.x, spot.y, spot.level)) {
            return code;
        }
    }
    return std::nullopt;
}

std::int16_t containerSlotFacing(const World& world, CodeSource& code, const SimObject& container, std::int16_t slot) {
    constexpr std::size_t kDirectionField = 1;
    const std::int16_t own = container.data[kDirectionField];
    const ObjectType* type = code.objectType(container.definition.guid());
    if (type == nullptr || slot < 0 || static_cast<std::size_t>(slot) >= type->containerSlotEntries.size()) {
        return own;
    }
    const auto names = slotBoneNames(code, *type, type->containerSlotEntries[static_cast<std::size_t>(slot)].bone);
    const auto bone = names && world.modelBones() ? modelJoint(world, container, slotJointNames(*names).front()) : std::nullopt;
    return bone ? compassDirection(compassHeading(own & 7) + bone->yaw) : own;
}

void putInSlot(World& world, CodeSource& code, SimObject& object, SimObject& container, std::int16_t slot) {
    constexpr std::size_t kDirectionField = 1, kContainerField = 2, kSlotField = 3;
    takeOutOfSlot(world, object);
    container.slots[static_cast<std::size_t>(slot)] = object.id;
    object.data[kContainerField] = container.id;
    object.data[kSlotField] = slot;
    object.takeDrawnOffset();
    object.x = container.x;
    object.y = container.y;
    object.level = container.level;
    object.tile.reset();
    object.data[kDirectionField] = containerSlotFacing(world, code, container, slot);
    const ObjectType* type = code.objectType(container.definition.guid());
    object.anchor = {container.id, type != nullptr ? slotAnchorName(code, *type, slot) : 0};
    object.anchoredAtMs = world.clockMs();
    object.heading.reset();
    world.updateRoom(object);
    world.markFootprintChanged(object.id);
}

std::optional<std::int16_t> containerSlotRefusal(const World& world, const ObjectType* containerType, const SimObject& object,
                                                 const SimObject& container, std::int16_t slot) {
    constexpr std::size_t kHeightsField = 4, kContainerField = 2, kCapacityField = 0x1C, kSizeField = 0x1B;
    constexpr int kChainLimit = 16;  // a broken save can make a loop
    if (object.definition.field(objd::field::kMultiTileMasterId) != 0) {
        return std::int16_t{0x11};
    }
    if (slot < 0 || static_cast<std::size_t>(slot) >= container.slots.size()) {
        return std::int16_t{0x0E};
    }
    const std::int16_t held = container.slots[static_cast<std::size_t>(slot)];
    if (held != 0 && held != object.id) {
        return std::int16_t{0x0C};
    }
    if (container.data[kCapacityField] < object.data[kSizeField]) {
        return std::int16_t{0x0F};
    }
    // The object can't go into itself or into anything it holds.
    int depth = 0;
    for (const SimObject* c = &container; c != nullptr && depth < kChainLimit; ++depth) {
        if (c->id == object.id) {
            return std::int16_t{0x0C};
        }
        c = c->data[kContainerField] > 0 ? world.find(c->data[kContainerField]) : nullptr;
    }
    const std::int32_t kind = containerType != nullptr && static_cast<std::size_t>(slot) < containerType->containerSlotEntries.size()
                                  ? containerType->containerSlotEntries[static_cast<std::size_t>(slot)].containerKind
                                  : 0;
    if (kind == 0 || (slot::containerKindHeights(kind) & static_cast<std::uint16_t>(object.data[kHeightsField])) == 0) {
        return std::int16_t{0x25};
    }
    return std::nullopt;
}

void removeSlotContents(World& world, const std::function<void(SimObject&)>& resetSim) {
    constexpr std::uint16_t kNpcTemplateType = 0x10, kFamilyTreeType = 0x11;
    std::set<std::int16_t> done;
    // Each pass takes the objects removed since the last one. A pass that removes nothing ends it.
    while (true) {
        std::vector<std::int16_t> removed = world.removedIds();
        std::ranges::copy_if(world.newlyKept(), std::back_inserter(removed), [&](std::int16_t id) { return world.findIncludingRemoved(id) != nullptr && world.find(id) == nullptr; });
        std::erase_if(removed, [&](std::int16_t id) { return !done.insert(id).second; });
        if (removed.empty()) {
            return;
        }
        for (const std::int16_t id : removed) {
            const SimObject* container = world.findIncludingRemoved(id);
            const auto type = container->definition.field(objd::field::kType);
            const bool keepsSims = type == kNpcTemplateType || type == kFamilyTreeType;
            for (const std::int16_t held : std::vector<std::int16_t>(container->slots)) {
                SimObject* object = held > 0 ? world.find(held) : nullptr;
                if (object == nullptr) {
                    continue;
                }
                if (keepsSims && object->isPerson()) {
                    takeOutOfSlot(world, *object);
                    resetSim(*object);
                } else {
                    world.remove(*object);
                }
            }
        }
    }
}

std::array<int, 2> partOffset(const SimObject& moved, const SimObject& part, std::int16_t facing) {
    const auto subIndex = [](const SimObject& o) { return o.definition.field(objd::field::kMultiTileSubIndex); };
    const int a = (subIndex(part) >> 8) - (subIndex(moved) >> 8);
    const int b = (subIndex(part) & 0xFF) - (subIndex(moved) & 0xFF);
    switch (facing) {
    case 0: return {a, b};
    case 2: return {-b, a};
    case 4: return {-a, -b};
    default: return {b, -a};
    }
}

std::vector<PartSpot> partSpots(const World& world, const SimObject& moved, const SnapTarget& at) {
    constexpr std::size_t kPartLevelField = 0x38;  // OBJD
    const auto& own = moved.definition;
    if (own.field(objd::field::kMultiTileMasterId) == 0 || own.isMultiTileMaster() || moved.data[kLeadTileField] <= 0) {
        return {};
    }
    const std::int16_t facing = at.facing.value_or(moved.data[1]);
    if ((facing & 1) != 0) {
        diag::warnOnce("multi-tile objects: parts don't follow a part turned diagonally yet");
        return {};
    }
    const std::int16_t lead = moved.data[kLeadTileField];
    const auto parts = world.idsIncludingRemoved([&](const SimObject& o) {
        return o.id != moved.id && !o.removed && o.data[kLeadTileField] == lead && o.definition.field(objd::field::kMultiTileMasterId) != 0;
    });
    std::vector<PartSpot> spots;
    for (const std::int16_t id : parts) {
        const SimObject* part = world.find(id);
        if (part == nullptr) {
            continue;
        }
        const auto [dx, dy] = partOffset(moved, *part, facing);
        PartSpot spot{id, kOffLot, kOffLot, at.level + part->definition.field(kPartLevelField) - own.field(kPartLevelField), facing};
        const float x = tiles(at.x) + static_cast<float>(dx), y = tiles(at.y) + static_cast<float>(dy);
        if (at.x != kOffLot && at.y != kOffLot && onLot(x, y)) {
            spot.x = at.x + dx * 0x10000;
            spot.y = at.y + dy * 0x10000;
        }
        spots.push_back(spot);
    }
    return spots;
}

void moveParts(World& world, const SimObject& moved) {
    for (const PartSpot& spot : partSpots(world, moved, SnapTarget{moved.x, moved.y, moved.level, moved.data[1]})) {
        SimObject* part = world.find(spot.id);
        part->level = spot.level;
        part->data[1] = spot.facing;
        part->heading.reset();
        part->x = spot.x;
        part->y = spot.y;
        if (spot.x == kOffLot) {
            part->tile.reset();
        } else {
            world.putOnTile(*part, Tile{static_cast<std::uint8_t>(part->x >> 16), static_cast<std::uint8_t>(part->y >> 16),
                                        static_cast<std::uint8_t>(part->level)});
            world.updateRoom(*part);
        }
        world.markFootprintChanged(part->id);
        moveContents(world, *part);
    }
}

std::optional<std::int16_t> placementCode(const World& world, const SimObject& object, const SnapTarget& target, bool testSim,
                                          float border) {
    constexpr std::int16_t kOffLotCode = 2, kInTheWayCode = 0x0C;
    const auto& test = world.objectInTheWay();
    const auto codeAt = [&](const SimObject& placed, std::int32_t x, std::int32_t y, std::int32_t level,
                            std::int16_t facing) -> std::optional<std::int16_t> {
        if (x == kOffLot || y == kOffLot || !inLot(world, tiles(x), tiles(y), true)) {
            return kOffLotCode;
        }
        if (test && (testSim || !placed.isPerson()) && test(placed, tiles(x), tiles(y), level, facing, border)) {
            return kInTheWayCode;
        }
        return std::nullopt;
    };
    if (const auto code = codeAt(object, target.x, target.y, target.level, target.facing.value_or(object.data[1]))) {
        return code;
    }
    // A part landing off the lot is given as kOffLot by partSpots.
    for (const PartSpot& spot : partSpots(world, object, target)) {
        const SimObject* part = world.find(spot.id);
        if (part == nullptr) {
            continue;
        }
        if (const auto code = codeAt(*part, spot.x, spot.y, spot.level, spot.facing)) {
            return code;
        }
    }
    return std::nullopt;
}

bool passesPlacementTest(const World& world, const SimObject& object, const SnapTarget& target, float border) {
    constexpr float kFixed = 65536.0f;
    if (placementCode(world, object, target, true, border)) {
        return false;
    }
    const auto& fits = world.objectFits();
    return object.isPerson() || !fits ||
           fits(object, static_cast<float>(target.x) / kFixed, static_cast<float>(target.y) / kFixed, target.level,
                target.facing.value_or(object.data[1]));
}

} // namespace ts2::sim
