// The game's placement test for a whole object: which rules a spot breaks and the one its message names.
#include "sim/lot_simulation.hpp"

#include "scene/pool_water.hpp"
#include "sim/ground_click.hpp"
#include "sim/object_footprint.hpp"
#include "sim/placement_errors.hpp"
#include "sim/route_goals.hpp"
#include "sim/snap.hpp"
#include "sim/snow_depth.hpp"
#include "sim/tile_objects.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::size_t kHeightsField = 4, kFlagsField = 8, kWallFlagsField = 0x0D, kRoomPlacementField = 0x1E, kPlacementFlagsField = 0x2A,
                      kCategoryField = 0x3B, kFlags3Field = 0x52, kFloorStandInField = 0x62;
constexpr std::uint16_t kOnFenceTop = 0x2000;
constexpr int kDoorType = 8, kWindowType = 9;
constexpr std::int16_t kOutOfBounds = 2, kNotCentred = 4, kInTheWay = 0xC, kNotThisSpot = 0x19, kStage = 0x9A;
constexpr std::int16_t kOnTheFloor = 0x01;  // object data 4

// How close a footprint may come to an awning's post, in tiles.
constexpr float kAwningPostRadius = 0.02f;

// Walls are on the game's axes, so a facing there is the mirror of the object's.
std::int16_t mirroredFacing(std::int16_t direction) { return static_cast<std::int16_t>((2 - direction) & 7); }

} // namespace

// The footprint of `placed` at a spot on the game's axes, without the parts that cover nothing.
std::vector<GameRect> LotSimulation::placementFootprint(const SimObject& placed, const ObjectType& type, float x, float y,
                                                        std::int16_t direction) {
    const std::string name = modelOf(placed);
    const RouteModel* model = !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    std::vector<GameRect> out;
    for (const RouteRect& r : objectPlacementFootprintAt(placed, placed, type, model, x, y, direction)) {
        if (r.x0 < r.x1 && r.y0 < r.y1) {
            out.push_back({r.y0, r.x0, r.y1, r.x1});
        }
    }
    return out;
}

const SimObject* LotSimulation::objectOnPost(std::int32_t x, std::int32_t y, std::int32_t level,
                                             const std::function<bool(const SimObject&)>& leaveOut) const {
    constexpr std::size_t kContainerField = 2;
    constexpr std::int64_t kFixed = 65536;
    return world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        return !o.removed && o.level == level && o.x == x * kFixed && o.y == y * kFixed && o.data[kContainerField] <= 0 && !leaveOut(o);
    });
}

bool LotSimulation::onStage(float x, float y, std::int32_t level) const {
    const float tx = std::floor(y), ty = std::floor(x);
    const auto& region = world_.platformRegion();
    return region && region(level - 1, static_cast<int>(tx), static_cast<int>(ty), World::pointQuarter(y - tx, x - ty)) == kStagePlatformRegion;
}

float LotSimulation::standHeight(float x, float y, std::int32_t level) const {
    constexpr std::int32_t kLevelBelowGround = 0;
    if (world_.standsInPool(level - 1, y, x)) {
        return scene::poolwater::surfaceHeight(floorHeight(kLevelBelowGround, y, x));
    }
    return floorHeight(level, y, x) + world_.standingLift(level - 1, y, x);
}

bool LotSimulation::mayStandOnStage(const SimObject& o) {
    constexpr std::size_t kSubsortField = 0x4A, kGroupStageField = 0x3F;
    constexpr int kColumnType = 5, kStageDoor = 8;
    constexpr std::int16_t kMarked = 8;
    const ObjectType* type = code_.objectType(o.definition.guid());
    const ObjectType* found = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
    const objd::ObjectDefinition& master = found != nullptr ? found->definition : o.definition;
    const int own = o.definition.field(objd::field::kType);
    const bool stageDoor = master.field(kSubsortField) == kStageDoor;
    if (own == kWindowType || (own == kDoorType && !stageDoor)) {
        return true;
    }
    if (own == 10 || own == 11 || own == 12 || own == kColumnType || master.field(objd::field::kType) == kColumnType) {
        return true;
    }
    if (o.data[kCategoryField] == kMarked || o.data[kGroupStageField] == kMarked || (static_cast<std::uint16_t>(o.data[kPlacementFlagsField]) & 0x1000) != 0) {
        return true;
    }
    constexpr std::uint16_t kWallBits = 0x5F;
    if ((static_cast<std::uint16_t>(o.data[kWallFlagsField]) & kWallBits) != 0) {
        static constexpr std::array<std::int16_t, 7> kRefused{1, 4, 5, 6, 28, 70, 148};
        constexpr std::uint32_t kRefusedGuid = 0xB0860D98;
        if (std::ranges::find(kRefused, o.data[kCategoryField]) != kRefused.end() || o.definition.guid() == kRefusedGuid) {
            return false;
        }
        if (!stageDoor) {
            return true;
        }
    }
    // Come And See, Go Here, Swim Here and the like.
    static constexpr std::array<std::uint32_t, 6> kHelpers{0x4C859106, 0xACC53DFF, 0xEC85F0F3, 0x000007C4, 0xECFEDB37, 0x6CD4A8BC};
    return std::ranges::find(kHelpers, o.definition.guid()) != kHelpers.end();
}

float LotSimulation::standingRise(const SimObject& object, std::int32_t level, double x, double y) {
    constexpr std::uint16_t kFloats = 0x4000, kHangsHigher = 0x200;
    const auto placement = static_cast<std::uint16_t>(object.data[kPlacementFlagsField]);
    if ((placement & kFloats) != 0 && level == 1) {
        return 0;
    }
    const float hung = (static_cast<std::uint16_t>(object.data[kFlags3Field]) & kHangsHigher) != 0 ? object.hangHeight : 0.0f;
    if (world_.standsInPool(level - 1, x, y)) {
        return hung + scene::poolwater::surfaceHeight(0);
    }
    const bool stage = (placement & kOnFenceTop) != 0 ? world_.stageAtCorner(level - 1, x, y) : world_.standingLift(level - 1, x, y) > 0;
    return stage && !mayStandOnStage(object) ? hung + kStageLift : hung;
}

// An owner in no room makes no difference to any spot.
std::function<bool(int level, float x, float y)> LotSimulation::otherRoomThan(const SimObject& owner) const {
    const std::int32_t room = world_.rooms().roomAtPosition(owner.level - 1, static_cast<float>(owner.x) / 65536.0f, static_cast<float>(owner.y) / 65536.0f);
    return [this, room](int level, float x, float y) { return room != -1 && world_.rooms().roomAtPosition(level, x, y) != room; };
}

std::function<bool(int level, float x, float y)> LotSimulation::unevenFrom(const SimObject& owner) const {
    constexpr float kSameHeight = 0.01f;
    const float height = standHeight(static_cast<float>(owner.x) / 65536.0f, static_cast<float>(owner.y) / 65536.0f, owner.level);
    return [this, height](int level, float x, float y) {
        return std::fabs(standHeight(x, y, level + 1) - height) > kSameHeight || (placementGround_ && !placementGround_->flatAt(y, x, level));
    };
}

void LotSimulation::groundErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                                 std::span<const GameRect> footprint) {
    const auto& d = placed.data;
    const int objectType = type.definition.field(objd::field::kType);
    // The game's axes run the other way round from a position's.
    const float gx = y, gy = x;
    const float tx = std::floor(gx), ty = std::floor(gy);
    PlacedFlags flags{static_cast<std::uint16_t>(d[kFlagsField]), static_cast<std::uint16_t>(d[kPlacementFlagsField]),
                      static_cast<std::uint16_t>(d[kFlags3Field]), objectType};
    flags.guid = placed.definition.guid();
    static constexpr std::int16_t kPoolCategories[] = {0x4B, 0x4D};
    flags.needsPoolEdge = d[kWallFlagsField] != 0 || std::ranges::find(kPoolCategories, d[kCategoryField]) != std::end(kPoolCategories);
    if (postTrans_) {
        const std::string model = modelOf(placed);
        flags.postTrans = !model.empty() && postTrans_(model);
    }
    const auto standIn = [&](std::int32_t storey, std::int32_t gameX, std::int32_t gameY) {
        return world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
            return !o.removed && o.id != placed.id && o.tile && o.tile->level == storey + 1 && o.tile->x == gameY && o.tile->y == gameX &&
                   (o.data[kFloorStandInField] & 1) != 0;
        }) != nullptr;
    };
    GroundSpot spot{gx, gy, level - 1, world_.lotShape().beachSide};
    if (spansTiles(placed)) {
        spot.footprint = footprint;
        spot.poolWater = world_.inPoolWater(level - 1, gx, gy);
    }
    constexpr std::uint16_t kReadsSnow = 0x12;
    if ((flags.flags3 & kReadsSnow) != 0) {
        spot.snowDepth = snowDepth(world_, gx, gy);
    }
    if ((flags.placement & kOnFenceTop) != 0 && placementWalls_ && gx == tx && gy == ty) {
        spot.onFencePost = placementWalls_->post(static_cast<std::int32_t>(tx), static_cast<std::int32_t>(ty), level - 1).has_value();
    }
    for (const std::int16_t code : placementGround_->codes(flags, spot, standIn)) {
        errors.add({code, x, y, level});
    }
}

void LotSimulation::roofAndRoomErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y,
                                      std::int32_t level, std::int16_t direction, std::span<const GameRect> footprint) {
    constexpr std::int16_t kCeilingTooLow = 0x2F, kOutside = 0xA, kInside = 0xB;
    const auto add = [&](std::int16_t code) { errors.add({code, x, y, level}); };
    const auto& d = placed.data;
    const int objectType = type.definition.field(objd::field::kType);
    const bool doorOrWindow = objectType == kDoorType || objectType == kWindowType;
    const PlacedFlags flags{static_cast<std::uint16_t>(d[kFlagsField]), static_cast<std::uint16_t>(d[kPlacementFlagsField]),
                            static_cast<std::uint16_t>(d[kFlags3Field]), objectType};
    // Data 0x2A bit 0x8000 or data 0x52 bit 0x4 lets an object stand under a low roof.
    constexpr std::uint16_t kUnderRoof = 0x8000, kUnderRoof3 = 0x4;
    constexpr std::size_t kWallCutoutsField = 0x45;
    if (placementRoofs_ && !(flags.placement & kUnderRoof) && !(flags.flags3 & kUnderRoof3) &&
        (doorOrWindow ? placementRoofs_->wallPieceTooLow(static_cast<std::uint16_t>(d[kWallCutoutsField]), mirroredFacing(direction), y, x, level - 1)
                      : placementRoofs_->tooLow(y, x, level - 1))) {
        add(kCeilingTooLow);
    }
    if (const std::int16_t placement = d[kRoomPlacementField]; placement == 1 || placement == 2) {
        const RoomInfo* room = world_.rooms().room(world_.rooms().roomAtPosition(level - 1, x, y));
        const std::int32_t layer = room != nullptr ? room->layerRegion[placement == 1 ? 0 : 1] : -1;
        if (layer >= 0 && (placement == 1) != (layer == 0)) {
            add(placement == 1 ? kOutside : kInside);
        }
    }
    if (awningPostIn(footprint, level - 1)) {
        add(kInTheWay);
    }
    constexpr int kModularStairs = 10;
    constexpr std::int16_t kNotOnStage = 0x76;
    if (onStage(x, y, level) && (objectType == kModularStairs || d[kCategoryField] == kNotOnStage)) {
        add(kStage);
    }
}

// A Sim is tested by its square, and never against walls.
std::optional<std::int16_t> LotSimulation::snapTileCode(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction) {
    const ObjectType* type = code_.objectType(sim.definition.guid());
    if (type == nullptr || routeWorld() == nullptr || !placementGround_) {
        return std::nullopt;
    }
    std::vector<GameRect> square;
    for (const RouteRect& r : simFootprint(simSquare(sim, direction), x, y)) {
        square.push_back({r.y0, r.x0, r.y1, r.x1});
    }
    PlacementErrors errors;
    groundErrors(errors, sim, *type, x, y, level, square);
    roofAndRoomErrors(errors, sim, *type, x, y, level, direction, square);
    if ((sim.data[kHeightsField] & kOnTheFloor) == 0) {
        errors.add({kNotThisSpot, x, y, level});
    }
    const auto shown = errors.shown();
    return shown ? std::optional(shown->code) : std::nullopt;
}

void LotSimulation::oneTileErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y,
                                  std::int32_t level, std::int16_t direction, bool fencesAllowed) {
    constexpr std::int16_t kWall = 8;
    constexpr std::size_t kMasterBuildField = 0x45, kMasterSubsortField = 0x4A;
    if (routeWorld() == nullptr || !placementGround_) {
        return;
    }
    const std::size_t before = errors.count();
    const auto add = [&](std::int16_t code) { errors.add({code, x, y, level}); };
    const auto& d = placed.data;
    const int objectType = type.definition.field(objd::field::kType);
    const ObjectType* master = code_.multiTileMaster(type);
    const bool doorOrWindow = objectType == kDoorType || objectType == kWindowType;
    // The game's axes run the other way round from a position's.
    const float gx = y, gy = x;
    const float tx = std::floor(gx), ty = std::floor(gy);
    if (doorOrWindow) {
        constexpr float kSlack = 1.0f / 4096;
        constexpr int kStageDoor = 8;  // a door whose master's build subsort (OBJD 0x4A) is this may stand on a stage
        if (std::abs(gx - tx - 0.5f) > kSlack || std::abs(gy - ty - 0.5f) > kSlack) {
            add(kNotCentred);
        }
        if (onStage(x, y, level) && objectType == kDoorType && (master != nullptr ? *master : type).definition.field(kMasterSubsortField) != kStageDoor) {
            add(kStage);
        }
    }

    const std::vector<GameRect> footprint = placementFootprint(placed, type, x, y, direction);
    groundErrors(errors, placed, type, x, y, level, footprint);
    if (errors.enough()) {
        return;
    }
    roofAndRoomErrors(errors, placed, type, x, y, level, direction, footprint);

    if (placementWalls_) {
        const bool standsIn = master != nullptr && master->definition.field(kMasterBuildField) == 1 && master->definition.field(kMasterSubsortField) == 0x40;
        const std::int16_t mirrored = mirroredFacing(direction);
        // A gate stands on a fence or half wall taller than 0.35, a greenhouse one when its build type
        // (OBJD 0x45, a multi-tile object's master's) is the garden's, else any other.
        constexpr float kGateFenceHeight = 0.35f;
        constexpr int kGardenBuildType = 4;
        const bool garden = (master != nullptr ? *master : type).definition.field(kMasterBuildField) == kGardenBuildType;
        const auto standsOn = [&](std::uint32_t fence) {
            const auto kind = fenceKinds_ ? fenceKinds_(fence) : std::nullopt;
            return kind && kind->height > kGateFenceHeight && kind->greenhouse == garden;
        };
        if (const auto side = placementWalls_->sides(static_cast<std::uint16_t>(d[kWallFlagsField]), static_cast<std::int32_t>(tx),
                                                     static_cast<std::int32_t>(ty), level - 1, mirrored, standsIn, fencesAllowed, standsOn)) {
            errors.add({side->code, side->at[1], side->at[0], level});
        }
    }
    if (const auto wall = wallInTheWay(placed, type, x, y, level, direction, fencesAllowed)) {
        errors.add({kWall, (*wall)[1], (*wall)[0], level});
    }
    // The game shows no message when only an arch's end is in the way.
    if (placementWalls_ && !doorOrWindow && placementWalls_->archEndsIn(footprint, level - 1)) {
        add(0);
    }
    // An object that can't hang on a diagonal wall is told so, whatever the ground is like.
    constexpr std::int16_t kDiagonalWall = 0x3B;
    if (const auto diagonal = errors.find(kDiagonalWall)) {
        errors.replace(*diagonal);
    }
    if (errors.enough()) {
        return;
    }

    if (const auto inTheWay = objectInTheWay(placed, type, x, y, level, direction)) {
        add(*inTheWay);
    }
    if ((d[kHeightsField] & kOnTheFloor) == 0) {
        add(kNotThisSpot);
    }
    if (errors.count() == before) {
        return;
    }
    // The pieces of a driveway have a message of their own for every failure.
    constexpr std::int16_t kDrivewayExtension = 0x6B, kDriveway = 0x68;
    constexpr std::int16_t kBetweenDriveways = 0x94, kBesideDriveway = 0x95;
    constexpr std::size_t kDrivewayPieceField = 0x4C;
    constexpr int kAddedPiece = 2;
    if (d[kCategoryField] == kDrivewayExtension) {
        errors.replace({kBetweenDriveways, x, y, level});
    } else if (d[kCategoryField] == kDriveway && type.definition.field(kDrivewayPieceField) == kAddedPiece) {
        errors.replace({kBesideDriveway, x, y, level});
    }
}

// A door's model has this room as its masks for graphic 0 and 2.
std::vector<RouteRect> LotSimulation::doorRoom(const SimObject& door, int graphic) {
    return doorRoomAt(door, graphic, static_cast<float>(door.x) / 65536.0f, static_cast<float>(door.y) / 65536.0f, door.data[1]);
}

std::optional<std::vector<RouteRect>> LotSimulation::keptRoomAt(const SimObject& door, int type, float x, float y, std::int16_t direction) {
    constexpr std::int16_t kKeepsRoom = 0x50;
    if (type != kDoorType || (door.data[kWallFlagsField] & kKeepsRoom) == 0) {
        return std::nullopt;
    }
    std::vector<RouteRect> room = doorRoomAt(door, 0, x, y, direction);
    const std::vector<RouteRect> more = doorRoomAt(door, 2, x, y, direction);
    room.insert(room.end(), more.begin(), more.end());
    return room;
}

std::vector<RouteRect> LotSimulation::doorRoomAt(const SimObject& door, int graphic, float x, float y, std::int16_t direction) {
    const SimObject& lead = modelLead(door);
    const std::string name = modelOf(lead);
    const RouteModel* model = !name.empty() && routeSources_ && routeSources_->models ? routeSources_->models(name) : nullptr;
    const auto place = [](const SimObject& o) { return std::array{static_cast<float>(o.x) / 65536.0f, static_cast<float>(o.y) / 65536.0f}; };
    const auto [doorX, doorY] = place(door);
    const auto [leadX, leadY] = place(lead);
    int tileX = 0, tileY = 0;
    if (model == nullptr || !model->footprint || (&lead != &door && !footprintTileOf(leadX, leadY, lead.data[1], doorX, doorY, tileX, tileY))) {
        return {};
    }
    return placeFootprint(footprintTile(*model->footprint, graphic, tileX, tileY), x, y, direction);
}

std::vector<RouteRect> LotSimulation::clickFootprint(const SimObject& object) {
    return object.isPerson() ? simFootprint(simSquare(object, object.data[1]), static_cast<float>(object.x) / 65536.0f, static_cast<float>(object.y) / 65536.0f)
                             : standingFootprint(object);
}

// Doors that keep room to open (data 0x0D bits 0x50) count from two tiles away too. A footprint is left out
// for its object's data 8 bit 0x02, for either's data 8 bit 0x04 or 0x10 or person data 0x44 bit 0x08, and
// when either's "allow intersection" (OBJf entry 5) lets the other through.
std::array<float, 2> LotSimulation::clearSpot(const SimObject& sim, float x, float y, std::int32_t level) {
    constexpr float kClearance = 0.4f;
    constexpr std::size_t kSimFlagsPersonData = 0x44, kContainerField = 2;
    constexpr std::int16_t kMeetsNothing = 0x02, kPassesOthers = 0x08, kPassFlags = 0x14, kNoFootprint = 0x06, kKeepsRoom = 0x50;
    const auto passes = [](const SimObject& o) {
        return (o.data[kFlagsField] & kPassFlags) != 0 || (o.isPerson() && (o.personData[kSimFlagsPersonData] & kPassesOthers) != 0);
    };
    if ((sim.personData[kSimFlagsPersonData] & kMeetsNothing) != 0 || (sim.data[kFlagsField] & kNoFootprint) != 0) {
        return {x, y};
    }
    const int tileX = static_cast<int>(std::floor(x)), tileY = static_cast<int>(std::floor(y));
    constexpr int kFar = 2;
    std::vector<std::int16_t> around;  // by id, as "allow intersection" trees run on the way
    world_.nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.removed && o.x != kOffLot && o.data[kContainerField] <= 0 && o.tile && o.tile->level == level &&
            std::abs(o.tile->x - tileX) <= kFar && std::abs(o.tile->y - tileY) <= kFar) {
            around.push_back(o.id);
        }
        return false;
    });
    std::array<float, 2> at{y, x};  // the game's axes are a position's swapped
    const auto push = [&](const std::vector<RouteRect>& rects) {
        std::vector<GameRect> game;
        for (const RouteRect& r : rects) {
            game.push_back({r.y0, r.x0, r.y1, r.x1});
        }
        at = clearOfFootprints(game, at, kClearance);
    };
    const RouteIntersects mine = intersectionsFor(sim);
    const auto pushFrom = [&](const SimObject& o, bool beside) {
        const ObjectType* type = code_.objectType(o.definition.guid());
        const bool door = type != nullptr && type->definition.field(objd::field::kType) == kDoorType;
        if (door && (beside || (o.data[kWallFlagsField] & kKeepsRoom) != 0)) {
            push(doorRoom(o, 0));
            push(doorRoom(o, 2));
        }
        if (beside && !passes(o) && !passes(sim) && (o.data[kFlagsField] & kNoFootprint) == 0 && !mine(static_cast<std::uint32_t>(o.id)) &&
            !intersectionsFor(o)(static_cast<std::uint32_t>(sim.id))) {
            push(clickFootprint(o));
        }
    };
    for (const int reach : {1, kFar}) {
        for (int ty = tileY - reach; ty <= tileY + reach; ++ty) {
            for (int tx = tileX - reach; tx <= tileX + reach; ++tx) {
                const bool beside = std::abs(tx - tileX) <= 1 && std::abs(ty - tileY) <= 1;
                if (beside != (reach == 1)) {
                    continue;
                }
                for (const std::int16_t id : around) {
                    const SimObject* o = world_.find(id);
                    if (o != nullptr && !o->removed && o->tile && o->tile->x == tx && o->tile->y == ty) {
                        pushFrom(*o, beside);
                    }
                }
            }
        }
    }
    return {at[1], at[0]};
}

bool LotSimulation::awningPostIn(std::span<const GameRect> footprint, std::int32_t level) const {
    const auto posts = awningPosts_.find(level);
    return posts != awningPosts_.end() && std::any_of(posts->second.begin(), posts->second.end(), [&](const auto& post) {
        return std::any_of(footprint.begin(), footprint.end(), [&](const GameRect& r) {
            const float dx = post[0] - std::clamp(post[0], r.x0, r.x1), dy = post[1] - std::clamp(post[1], r.y0, r.y1);
            return dx * dx + dy * dy < kAwningPostRadius * kAwningPostRadius;
        });
    });
}

std::optional<LotSimulation::PlaceRefusal> LotSimulation::oneTileRefusal(const SimObject& placed, const ObjectType& type, float x, float y,
                                                                         std::int32_t level, std::int16_t direction) {
    PlacementErrors errors(true);
    oneTileErrors(errors, placed, type, x, y, level, direction, false);
    return errors.shown();
}

std::optional<LotSimulation::PlaceRefusal> LotSimulation::groupRefusal(const SimObject& placed, float x, float y, std::int32_t level,
                                                                       std::int16_t direction, bool fencesAllowed, bool firstOnly) {
    constexpr int kUncountedMasterType = 5;
    constexpr float kFixed = 65536.0f;
    PlacementErrors errors(firstOnly);
    const ObjectType* type = code_.objectType(placed.definition.guid());
    if (type == nullptr) {
        return std::nullopt;
    }
    if (type->definition.field(objd::field::kMultiTileMasterId) == 0) {
        oneTileErrors(errors, placed, *type, x, y, level, direction, fencesAllowed);
        return errors.shown();
    }
    std::vector<PlacedPart> spots{{&placed, x, y, level, direction}};
    const SnapTarget at{static_cast<std::int32_t>(std::lround(x * kFixed)), static_cast<std::int32_t>(std::lround(y * kFixed)), level, direction,
                        false, false};
    for (const PartSpot& spot : partSpots(world_, placed, at)) {
        const SimObject* part = world_.find(spot.id);
        if (part == nullptr) {
            continue;
        }
        if (spot.x == kOffLot || spot.y == kOffLot) {
            errors.add({kOutOfBounds, x, y, level});
            continue;
        }
        spots.push_back({part, static_cast<float>(spot.x) / kFixed, static_cast<float>(spot.y) / kFixed, spot.level, spot.facing});
    }
    const ObjectType* master = code_.multiTileMaster(*type);
    const bool masterCounts = master == nullptr || master->definition.field(objd::field::kType) != kUncountedMasterType;
    std::size_t partsOnStage = 0;
    for (const PlacedPart& spot : spots) {
        if (errors.enough()) {
            return errors.shown();
        }
        const ObjectType* own = code_.objectType(spot.part->definition.guid());
        if (own == nullptr) {
            return PlaceRefusal{0, spot.x, spot.y, spot.level};
        }
        oneTileErrors(errors, *spot.part, *own, spot.x, spot.y, spot.level, spot.facing, fencesAllowed);
        if (!masterCounts || own->definition.field(objd::field::kType) == kWindowType) {
            continue;
        }
        // The platform grid runs along an object's y and x, from level 0 for the ground.
        const bool onFence = (spot.part->data[kPlacementFlagsField] & kOnFenceTop) != 0;
        if (onFence ? world_.stageAtCorner(spot.level - 1, spot.y, spot.x) : onStage(spot.x, spot.y, spot.level)) {
            ++partsOnStage;
        }
    }
    if (partsOnStage != 0 && partsOnStage != spots.size()) {
        errors.add({kStage, x, y, level});
    }
    if (!errors.enough()) {
        gateErrors(errors, spots);
    }
    return errors.shown();
}

// A gate wider than one tile has fence posts between its tiles, which it takes down. Nothing may stand on
// them, and none may be an arch's.
void LotSimulation::gateErrors(PlacementErrors& errors, std::span<const PlacedPart> parts) {
    constexpr std::uint16_t kGate = 0x1000;
    constexpr std::int16_t kAcrossArch = 0x86;
    using Corner = std::array<std::int32_t, 3>;  // level, x and y on the game's axes
    std::set<std::array<Corner, 2>> edges;
    for (const PlacedPart& p : parts) {
        const ObjectType* own = code_.objectType(p.part->definition.guid());
        const int type = own != nullptr ? own->definition.field(objd::field::kType) : 0;
        const auto sides = static_cast<std::uint16_t>(p.part->data[kWallFlagsField]);
        if ((type != kDoorType && type != kWindowType) || (sides & kGate) == 0) {
            continue;
        }
        const auto mirrored = static_cast<std::int16_t>((2 - p.facing) & 7);
        for (const auto& e : PlacementWalls::neededEdges(sides, static_cast<std::int32_t>(std::floor(p.y)),
                                                         static_cast<std::int32_t>(std::floor(p.x)), mirrored)) {
            const Corner a{p.level, e[0], e[1]}, b{p.level, e[2], e[3]};
            edges.insert({std::min(a, b), std::max(a, b)});
        }
    }
    if (edges.size() < 2) {
        return;
    }
    const auto own = [&](const SimObject& o) { return std::any_of(parts.begin(), parts.end(), [&](const PlacedPart& p) { return p.part->id == o.id; }); };
    std::map<Corner, int> seen;
    for (const auto& edge : edges) {
        for (const Corner& c : edge) {
            if (++seen[c] != 2) {
                continue;
            }
            // BUGFIX: the original says "Can't place gate across arch" for an object on some of the
            // posts too, by which end of an edge the post is. Here it always says there is an object.
            const auto x = static_cast<float>(c[2]), y = static_cast<float>(c[1]);
            if (objectOnPost(c[2], c[1], c[0], own) != nullptr) {
                errors.add({kInTheWay, x, y, c[0]});
            } else if (placementWalls_ && placementWalls_->archAt(c[1], c[2], c[0] - 1)) {
                errors.add({kAcrossArch, x, y, c[0]});
            }
        }
    }
}

} // namespace ts2::sim
