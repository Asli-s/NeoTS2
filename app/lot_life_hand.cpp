// What Buy mode's hand asks of the lot: which objects it can lift, whether one fits a spot, and
// moving it there.
#include "lot_life.hpp"

#include "content/downloads.hpp"
#include "formats/objd.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "sim/come_and_see.hpp"
#include "sim/delete_rules.hpp"
#include "sim/elevator_shaft.hpp"
#include "sim/object_model.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/selection.hpp"
#include "sim/snap.hpp"
#include "sim/stair_railing.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <limits>
#include <set>

namespace app {

namespace {

using ts2::sim::slotContents;

constexpr std::size_t kDirectionField = 1, kContainerField = 2, kSlotField = 3;
constexpr std::uint16_t kUserDelete = 50;  // OBJf entry

// The model `o`'s object definition picks from its model names (STR# 0x85) by its fields 0x48 and
// 0x49. Empty for none.
std::string definitionModel(ts2::sim::CodeSource& code, const ts2::sim::SimObject& o) {
    constexpr std::uint16_t kModelNames = 0x85;
    constexpr std::size_t kModelIndexLow = 0x48, kModelIndexHigh = 0x49;
    const auto& d = o.definition;
    const std::uint32_t index = d.field(kModelIndexLow) | static_cast<std::uint32_t>(d.field(kModelIndexHigh)) << 16;
    return code.dataName(o.group, kModelNames, index).value_or(std::string());
}

std::string modelKey(const std::string& model) {
    std::string key = ts2::scene::lower(model);
    if (key.ends_with("_cres")) {
        key.resize(key.size() - 5);
    }
    return key;
}

LotLife::HandSpot standsAt(const ts2::sim::SimObject& object) {
    constexpr float kFixed = 65536.0f;
    return {static_cast<float>(object.x) / kFixed, static_cast<float>(object.y) / kFixed, object.level};
}

} // namespace

// The moveObjects cheat skips the move test and lets the hand take Sims. The apartment rules have no message
// and hold with the cheat on too, but not for Sims.
std::optional<LotLife::HandRefusal> LotLife::handRefusal(std::uint32_t object) {
    constexpr std::size_t kMoveFlagsField = 0x2B;
    constexpr std::int16_t kNotMovable = 0x20;
    constexpr int kCantMove = 0x26;
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    if (o == nullptr || o->removed || (o->isPerson() && !moveObjects_) || o->x == ts2::sim::kOffLot) {
        return HandRefusal{};
    }
    // What sits in another object's slot can be lifted from there. Whether one a Sim holds can is not
    // known yet, so it can't.
    if (o->data[kContainerField] > 0) {
        const auto* container = sim_->world().find(o->data[kContainerField]);
        if (container == nullptr || container->isPerson()) {
            return HandRefusal{};
        }
    }
    if (o->definition.isMultiTileMaster()) {
        return HandRefusal{};
    }
    if (!moveObjects_) {
        if (const int code = ts2::sim::moveRefusal(sim_->world(), *o, handGroup(lead), dormKeeps(*o)); code != 0) {
            return HandRefusal{code, lead};
        }
    }
    // Fireplaces carry the flag, yet they can be moved with their chimney.
    if ((o->data[kMoveFlagsField] & kNotMovable) != 0 && !handIsFireplace(lead)) {
        return HandRefusal{kCantMove, lead};
    }
    // Object data 0x71 is set on small things such as homework and the newspaper.
    constexpr std::size_t kLiftedAnywhere = 0x71;
    if (limits_.apartments() && !o->isPerson() &&
        (partOfBuilding(lead) || handIsFireplace(lead) || (o->data[kLiftedAnywhere] == 0 && !inOwnRooms(standsAt(*o))))) {
        return HandRefusal{};
    }
    return std::nullopt;
}

bool LotLife::dormKeeps(const ts2::sim::SimObject& object) {
    const auto* type = sim_->code().objectType(object.definition.guid());
    return type != nullptr && limits_.dormKeeps(object, sim_->code().catalogType(*type));
}

bool LotLife::partOfBuilding(std::uint32_t object) {
    const auto* lead = lotObject(handLead(object));
    return lead != nullptr && limits_.partOfBuilding(*lead);
}

bool LotLife::inOwnRooms(const HandSpot& spot) const {
    return !limits_.apartment || limits_.mayChange(sim_->world().rooms().roomAtPosition(spot.storey - 1, spot.x, spot.y));
}

bool LotLife::limitsRefuse(std::uint32_t object, const HandSpot& spot) {
    const auto* o = lotObject(object);
    return o != nullptr && !o->isPerson() && (partOfBuilding(object) || !inOwnRooms(spot));
}

bool LotLife::simInSlots(std::uint32_t object) { return ts2::sim::simInSlots(sim_->world(), handGroup(handLead(object))); }

std::uint32_t LotLife::handLead(std::uint32_t object) {
    const auto* o = lotObject(object);
    if (o == nullptr || o->definition.field(ts2::objd::field::kMultiTileMasterId) == 0 || o->definition.isMultiTileMaster()) {
        return object;
    }
    const auto* lead = sim_->world().find(o->data[ts2::sim::kLeadTileField]);
    return lead != nullptr && !lead->removed ? static_cast<std::uint32_t>(lead->id) : object;
}

std::vector<std::int16_t> LotLife::handGroup(std::uint32_t object) {
    const auto* o = lotObject(object);
    if (o == nullptr) {
        return {};
    }
    const std::int16_t lead = o->data[ts2::sim::kLeadTileField];
    if (o->definition.field(ts2::objd::field::kMultiTileMasterId) == 0 || o->definition.isMultiTileMaster() || lead <= 0) {
        return {o->id};
    }
    std::vector<std::int16_t> group{o->id};
    for (const std::int16_t id : sim_->world().idsIncludingRemoved([&](const ts2::sim::SimObject& p) {
             return p.id != o->id && p.data[ts2::sim::kLeadTileField] == lead && p.definition.field(ts2::objd::field::kMultiTileMasterId) != 0;
         })) {
        group.push_back(id);
    }
    return group;
}

std::optional<std::array<float, 3>> LotLife::handScenePoint(std::uint32_t object, const ts2::scene::Scene& scene) const {
    for (const auto& p : scene.placedObjects) {
        if (p.object == object && p.instance < scene.instances.size()) {
            // Where the object stands, not where its clip slides it.
            const auto base = clipBases_.find(p.instance);
            const auto& m = base != clipBases_.end() ? base->second.m : scene.instances[p.instance].transform.m;
            return std::array<float, 3>{m[3], m[7], m[11]};
        }
    }
    return std::nullopt;
}

void LotLife::setHandRefused(std::uint32_t object) {
    handRefusedParts_.clear();
    if (object != 0) {
        for (const std::int16_t id : handGroup(object)) {
            handRefusedParts_.insert(static_cast<std::uint32_t>(id));
        }
    }
}

void LotLife::setHandMarker(std::uint32_t object, bool good) {
    handMarkerGood_ = good;
    if (object == handMarked_) {
        return;
    }
    // A rug is drawn another way once it is in the hand, and again once it is put down.
    for (const std::uint32_t changed : {std::exchange(handMarked_, object), object}) {
        for (const std::int16_t id : handGroup(changed)) {
            if (static_cast<std::size_t>(id) < objectPlaces_.size()) {
                objectPlaces_[static_cast<std::size_t>(id)].again = true;
            }
        }
    }
    handHeldParts_.clear();
    for (const std::int16_t id : handGroup(object)) {
        handHeldParts_.insert(id);
    }
}

std::optional<LotLife::HandSpot> LotLife::handSpotOf(std::uint32_t object) {
    const auto* o = lotObject(object);
    if (o == nullptr || o->x == ts2::sim::kOffLot) {
        return std::nullopt;
    }
    HandSpot spot{static_cast<float>(o->x) / 65536.0f, static_cast<float>(o->y) / 65536.0f, o->level, o->data[kDirectionField]};
    if (o->data[kContainerField] > 0) {
        spot.container = o->data[kContainerField];
        spot.slot = o->data[kSlotField];
    }
    spot.elevation = o->elevation;
    return spot;
}

LotLife::HandSpot LotLife::handSpotAt(const std::array<float, 3>& scenePoint, int storey, std::int16_t facing, HandSnap snap) const {
    const auto [x, y] = routePoint(scenePoint);
    switch (snap) {
    case HandSnap::None: return {x, y, storey, facing};
    case HandSnap::Quarter: {
        // Truncated, not floored, so negative values round toward zero.
        const auto quarter = [](float v) { return std::trunc(v * 4.0f + 0.5f) * 0.25f; };
        return {quarter(x), quarter(y), storey, facing};
    }
    case HandSnap::Tile: break;
    }
    return {std::floor(x) + 0.5f, std::floor(y) + 0.5f, storey, facing};
}

bool LotLife::handQuarterTiles(std::uint32_t object) {
    constexpr std::size_t kNoQuarterTilesField = 0x22;
    static constexpr int kWholeTileTypes[] = {8, 9, 0x13};
    const auto* o = lotObject(object);
    if (o == nullptr) {
        return false;
    }
    constexpr std::size_t kCategoryField = 0x3B;
    constexpr std::int16_t kRugCategory = 0x6C;
    if (o->definition.field(ts2::objd::field::kType) == ts2::scene::kRugType && o->data[kCategoryField] == kRugCategory) {
        return true;
    }
    if (o->definition.field(kNoQuarterTilesField) == 1) {
        return false;
    }
    return std::ranges::find(kWholeTileTypes, static_cast<int>(o->definition.field(ts2::objd::field::kType))) == std::end(kWholeTileTypes);
}

std::optional<LotLife::HandSpot> LotLife::handFencePostSpot(std::uint32_t object, const HandSpot& at) {
    const auto* o = lotObject(object);
    const auto corner = o != nullptr ? sim_->fencePostSpot(*o, at.x, at.y, at.storey) : std::nullopt;
    if (!corner) {
        return std::nullopt;
    }
    return HandSpot{(*corner)[0], (*corner)[1], at.storey, at.facing};
}

bool LotLife::handStandsOnPosts(std::uint32_t object) {
    const auto* o = lotObject(object);
    return o != nullptr && ts2::sim::standsOnFencePost(*o);
}

std::optional<ts2::sim::LotSimulation::PlaceRefusal> LotLife::handPlaceRefusal(std::uint32_t object, const HandSpot& spot, bool fencesAllowed,
                                                                                  bool firstOnly) {
    const auto* o = lotObject(object);
    if (o == nullptr) {
        return ts2::sim::LotSimulation::PlaceRefusal{0, spot.x, spot.y, spot.storey};
    }
    constexpr float kFixed = 65536.0f;
    const ts2::sim::SnapTarget at{static_cast<std::int32_t>(std::lround(spot.x * kFixed)), static_cast<std::int32_t>(std::lround(spot.y * kFixed)),
                                  spot.storey, spot.facing};
    // The game keeps shafts in line even with the moveObjects cheat, and says nothing about it.
    const auto shaftRefusal = [&]() -> std::optional<ts2::sim::LotSimulation::PlaceRefusal> {
        return breaksShaft(*o, at) ? std::optional(ts2::sim::LotSimulation::PlaceRefusal{0, spot.x, spot.y, spot.storey}) : std::nullopt;
    };
    if (moveObjects_) {
        return shaftRefusal();
    }
    // The game's hand tests the lot's locked tiles before the placement test.
    if (const auto code = ts2::sim::lockedTileRefusal(sim_->world(), *o, at)) {
        return ts2::sim::LotSimulation::PlaceRefusal{*code, spot.x, spot.y, spot.storey};
    }
    const auto refusal = sim_->groupRefusal(*o, spot.x, spot.y, spot.storey, spot.facing, fencesAllowed, firstOnly);
    return refusal ? refusal : shaftRefusal();
}

bool LotLife::breaksShaft(const ts2::sim::SimObject& object, const ts2::sim::SnapTarget& spot) const {
    return ts2::sim::isElevator(object) && !ts2::sim::shaftLinesUp(sim_->world(), object, spot);
}

std::vector<ts2::content::WallSegment> LotLife::handShaftSides(std::uint32_t object, bool goingAway) {
    const auto* o = lotObject(object);
    if (o == nullptr || !ts2::sim::isElevator(*o)) {
        return {};
    }
    const auto parts = handGroup(object);
    return goingAway ? ts2::sim::ownShaftSides(sim_->world(), parts) : ts2::sim::shaftSides(sim_->world(), parts);
}

std::vector<std::uint32_t> LotLife::smashedWith(std::uint32_t object) {
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    if (o == nullptr || !ts2::sim::isElevator(*o)) {
        return {object};
    }
    const auto stack = ts2::sim::elevatorStack(sim_->world(), *o);
    return {stack.begin(), stack.end()};
}

std::uint32_t LotLife::handPutDownSound(std::uint32_t object) {
    constexpr std::uint32_t kPutDown = 0xFF600621, kPutDownMarked = 0xFFFF2F08, kDoorPutDown = 0xFFA0EFDE;  // sound ids, leakcheck: ok
    constexpr std::size_t kSoundFlagsField = 0x45;
    constexpr std::uint16_t kMarked = 0x04;
    const auto* o = lotObject(object);
    if (handHoldsDoorOrWindow(object)) {
        return kDoorPutDown;
    }
    const auto* type = o != nullptr ? sim_->code().objectType(o->definition.guid()) : nullptr;
    const auto* master = type != nullptr ? sim_->code().multiTileMaster(*type) : nullptr;
    return master != nullptr && (master->definition.field(kSoundFlagsField) & kMarked) != 0 ? kPutDownMarked : kPutDown;
}

std::array<std::uint16_t, 2> LotLife::handPlacementFlags(std::uint32_t object) {
    constexpr std::size_t kHeightsField = 4, kPlacementFlagsField = 0x2A;
    const auto* o = lotObject(object);
    return o != nullptr ? std::array<std::uint16_t, 2>{static_cast<std::uint16_t>(o->data[kHeightsField]),
                                                       static_cast<std::uint16_t>(o->data[kPlacementFlagsField])}
                        : std::array<std::uint16_t, 2>{};
}

std::array<float, 3> LotLife::scenePointAt(float x, float y, int storey, const ts2::scene::Scene& scene) const {
    // The lot's x and y are the position's y and x. Out of the lot's frame by its turn and move.
    const float lot[3] = {y, x, scene.floorHeight ? scene.floorHeight(storey, y, x) : 0.0f};
    const auto& m = lotFrame_.m;
    return {m[0] * lot[0] + m[1] * lot[1] + m[2] * lot[2] + m[3], m[4] * lot[0] + m[5] * lot[1] + m[6] * lot[2] + m[7],
            m[8] * lot[0] + m[9] * lot[1] + m[10] * lot[2] + m[11]};
}

void LotLife::handMove(std::uint32_t object, const HandSpot& spot) {
    auto* o = lotObject(object);
    if (o == nullptr) {
        return;
    }
    auto& world = sim_->world();
    // What its seats faced and the eating surface bit go as it moves off.
    const auto left = sim_->leavingSpot(handGroup(object));
    const auto settleLeft = [&] { sim_->cameToSpot({}, left); };
    const auto raise = [&](float elevation) {
        for (const std::int16_t part : handGroup(object)) {
            if (auto* p = world.find(part)) {
                p->elevation = elevation;
            }
        }
    };
    if (spot.container > 0) {
        raise(0);
        // A broken save can name a slot the container doesn't have.
        auto* container = world.find(spot.container);
        if (container != nullptr && spot.slot >= 0 && static_cast<std::size_t>(spot.slot) < container->slots.size()) {
            ts2::sim::putInSlot(world, sim_->code(), *o, *container, spot.slot);
        }
        settleLeft();
        return;
    }
    ts2::sim::takeOutOfSlot(world, *o);
    constexpr float kFixed = 65536.0f;
    ts2::sim::snapTo(world, *o,
                     ts2::sim::SnapTarget{static_cast<std::int32_t>(std::lround(spot.x * kFixed)), static_cast<std::int32_t>(std::lround(spot.y * kFixed)),
                                          spot.storey, spot.facing, false, false});
    // On a fence post it is the post's height, as the game saves it.
    const float post = sim_->fencePostLift(*o);
    raise(post > 0 ? post : spot.elevation);
    // A Sim's clips start again from its new spot, so none draws it back where it was.
    if (o->isPerson()) {
        if (const auto own = ownAnimations_.find(object); own != ownAnimations_.end()) {
            own->second.started.clear();
            own->second.settledAt.reset();
            own->second.tail.reset();
        }
    }
    settleLeft();
}

void LotLife::handRaise(std::uint32_t object, int way) {
    constexpr std::size_t kFlags3Field = 0x52;
    constexpr std::uint16_t kHangsHigher = 0x200;
    constexpr float kStep = 0.1f;
    auto* o = lotObject(object);
    if (o != nullptr && (static_cast<std::uint16_t>(o->data[kFlags3Field]) & kHangsHigher) != 0) {
        float height = way == 0 ? 0.0f : o->hangHeight + static_cast<float>(way) * kStep;
        if (const auto box = objectMaterials_.modelBox(ts2::sim::drawnModelName(sim_->modelOf(*o)))) {
            height = std::min(std::max(height, -box->first[2]), ts2::scene::kLevelHeight - box->second[2]);
        }
        o->rehung = o->rehung || height != o->hangHeight;
        o->hangHeight = height;
    }
}

void LotLife::handLeaveLot(std::uint32_t object) {
    if (auto* o = lotObject(object)) {
        const auto left = sim_->leavingSpot(handGroup(object));
        ts2::sim::leaveLot(sim_->world(), *o);
        sim_->cameToSpot({}, left);
    }
}

void LotLife::handUserPlacement(std::uint32_t object) {
    constexpr std::uint16_t kUserPlacement = 11;  // OBJf entry
    if (lotObject(object) != nullptr) {
        sim_->runObjectFunction(static_cast<std::int16_t>(handLead(object)), kUserPlacement);
    }
}

void LotLife::handPlacement(std::uint32_t object) {
    if (handGroup(object).size() == 1) {
        sim_->runPlacement(static_cast<std::int16_t>(object));
    }
}

void LotLife::handPickup(std::uint32_t object) {
    constexpr std::uint16_t kPickup = 10;  // OBJf entry
    if (handGroup(object).size() == 1) {
        sim_->runObjectFunction(static_cast<std::int16_t>(object), kPickup);
    }
}

// An object leaving a slot leaves it, and its container runs Placement after.
void LotLife::handLeave(std::uint32_t object, bool turned) {
    if (turned) {
        handPlacement(object);
    }
    handPickup(object);
    auto* o = lotObject(object);
    const std::int16_t container = o != nullptr ? o->data[kContainerField] : 0;
    if (container > 0) {
        ts2::sim::takeOutOfSlot(sim_->world(), *o);
        sim_->runPlacement(container);
    }
}

// Into a slot, the container runs Placement after the object.
void LotLife::handPut(std::uint32_t object, const HandSpot& spot) {
    handLeave(object, true);
    handMove(object, spot);
    const auto parts = handGroup(object);
    sim_->cameToSpot(parts, {});
    for (const std::int16_t part : parts) {
        sim_->runPlacement(part);
    }
    if (spot.container > 0) {
        sim_->runPlacement(spot.container);
    }
    if (handGroup(object).size() == 1) {
        handUserPlacement(object);
    }
}

bool LotLife::handHoldsDoorOrWindow(std::uint32_t object) {
    const auto* o = lotObject(object);
    return o != nullptr && isDoorOrWindow(o->definition.guid());
}

void LotLife::handNextSlot() {
    ++handSlotMemory_.skipped;
    if (handSlotMemory_.slot < std::numeric_limits<std::int16_t>::max()) {
        ++handSlotMemory_.slot;
    }
}

std::optional<LotLife::HandSpot> LotLife::handSlotAt(std::uint32_t object, const HandSpot& spot) {
    constexpr std::size_t kHeightsField = 4, kSlotFlagsField = 0x62;
    constexpr std::int16_t kSlotRedirection = 0x04;
    constexpr std::size_t kSlotPartField = 0x1F;  // OBJD field
    const auto* held = lotObject(object);
    const auto forget = [&] {
        handSlotMemory_ = {};
        return std::nullopt;
    };
    if (held == nullptr) {
        return forget();
    }
    auto& world = sim_->world();
    const auto group = handGroup(object);
    const ts2::sim::Tile tile{static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::floor(spot.x)), 0, 255)),
                              static_cast<std::uint8_t>(std::clamp(static_cast<int>(std::floor(spot.y)), 0, 255)),
                              static_cast<std::uint8_t>(std::clamp(spot.storey, 0, 255))};
    const auto mask = static_cast<std::uint16_t>(held->data[kHeightsField]);
    // The slot each search starts from. As in the game, a redirection moves it for the objects after too.
    std::int64_t start = handSlotMemory_.skipped;
    for (const std::int16_t id : world.idsIncludingRemoved([&](const ts2::sim::SimObject& o) {
             return !o.removed && !o.isPerson() && o.tile == tile && std::find(group.begin(), group.end(), o.id) == group.end();
         })) {
        const auto* on = world.find(id);
        if (on == nullptr) {
            continue;
        }
        if ((on->data[kSlotFlagsField] & kSlotRedirection) != 0) {
            if (const auto to = sim_->slotRedirection(on->id, held->id, handSlotMemory_.slot, handSlotMemory_.container)) {
                if (const auto* r = world.find(to->object)) {
                    on = r;
                    if (handSlotMemory_.container != -1 && handSlotMemory_.container != r->id) {
                        start = 0;
                    }
                }
                start = to->startFrom(start);
            }
        }
        // A multi-tile part may hand its slots to another part of its object.
        const ts2::sim::SimObject* container = on;
        if (const auto part = static_cast<std::int16_t>(on->definition.field(kSlotPartField)); part > 0) {
            for (const std::int16_t other : handGroup(static_cast<std::uint32_t>(on->id))) {
                const auto* p = world.find(other);
                if (p != nullptr && static_cast<std::int16_t>(p->definition.field(kSlotPartField)) == -part) {
                    container = p;
                    break;
                }
            }
        }
        const auto* type = sim_->code().objectType(container->definition.guid());
        const std::size_t count = type != nullptr ? std::min(container->slots.size(), type->containerSlotEntries.size()) : 0;
        if (count == 0) {
            continue;
        }
        const auto fits = [&](std::size_t i) {
            const std::int16_t in = container->slots[i];
            return (ts2::slot::containerKindHeights(type->containerSlotEntries[i].containerKind) & mask) != 0 && (in == 0 || in == held->id);
        };
        // The first fitting slot, then from there on past the start, as the game's search goes: past
        // the start nothing fitting after it finds none.
        std::size_t i = 0;
        while (i < count && !fits(i)) {
            ++i;
        }
        const std::size_t from = static_cast<std::uint32_t>(start) % count;
        std::size_t at = i;
        if (from > 0) {
            at = i % count + from;
            while (at < from + count && !fits(at % count)) {
                ++at;
            }
        }
        if (at >= from + count) {
            continue;
        }
        // The slot found is the one tested, and a refusal sends the hand to the floor.
        const auto slot = static_cast<std::int16_t>(at % count);
        if (!moveObjects_ && !sim_->takesInSlot(held->id, container->id, slot)) {
            return forget();
        }
        handSlotMemory_ = {slot, container->id, handSlotMemory_.container == container->id ? handSlotMemory_.skipped : 0u};
        return HandSpot{static_cast<float>(container->x) / 65536.0f, static_cast<float>(container->y) / 65536.0f, container->level,
                        container->data[kDirectionField], container->id, slot};
    }
    return forget();
}

void LotLife::handSettle(std::uint32_t object) {
    handPlacement(object);
    if (handGroup(object).size() == 1) {
        handUserPlacement(object);
    }
}

bool LotLife::handUserPlacementWhileCarried(std::uint32_t object) {
    constexpr std::size_t kFlags2Field = 0x28;
    constexpr std::int16_t kCarriedUserPlacement = 0x200;
    const auto* lead = lotObject(handLead(object));
    return lead != nullptr && (lead->data[kFlags2Field] & kCarriedUserPlacement) != 0;
}

void LotLife::handUserPickup(std::uint32_t object) {
    constexpr std::uint16_t kUserPickup = 12;  // OBJf entry
    for (const std::int16_t piece : handGroup(handLead(object))) {
        sim_->runObjectFunction(piece, kUserPickup);
    }
}

void LotLife::handUserDelete(std::uint32_t object) {
    for (const std::int16_t piece : handGroup(handLead(object))) {
        sim_->runObjectFunction(piece, kUserDelete);
    }
}

void LotLife::handComeAndSee(std::uint32_t object, const HandSpot& spot, bool sold) {
    constexpr float kFixed = 65536.0f;
    const ts2::sim::SnapTarget at{static_cast<std::int32_t>(std::lround(spot.x * kFixed)), static_cast<std::int32_t>(std::lround(spot.y * kFixed)),
                                  spot.storey, std::nullopt};
    const std::int16_t made = ts2::sim::placeComeAndSee(sim_->world(), sim_->vm(), sim_->code(), sold ? ts2::sim::kComeAndSeeDeletedGuid : ts2::sim::kComeAndSeeGuid,
                                                        static_cast<std::int16_t>(handLead(object)), at);
    if (made != 0) {
        sim_->runPlacement(made);
    }
}

// Rewards (OBJD field 0x28 bit 0x400 aspiration or 0x800 career) sell for nothing.
std::optional<LotLife::HandSale> LotLife::handSale(std::uint32_t object) {
    constexpr std::size_t kFunctionSortField = 0x28;
    constexpr std::uint16_t kRewardBits = 0x0C00;
    const auto* o = lotObject(object);
    if (o == nullptr) {
        return std::nullopt;
    }
    std::int32_t value = saleValue(object).value_or(0);
    if ((o->definition.field(kFunctionSortField) & kRewardBits) != 0) {
        value = 0;
    }
    // A multi-tile object's name and picture are its master's, the catalog item.
    const auto* type = sim_->code().objectType(o->definition.guid());
    const auto* master = type != nullptr && o->definition.field(ts2::objd::field::kMultiTileMasterId) != 0 ? sim_->code().multiTileMaster(*type) : nullptr;
    return HandSale{(master != nullptr ? master->definition : o->definition).guid(), value};
}

int LotLife::deleteRefusal(std::uint32_t object) {
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    if (o == nullptr) {
        return ts2::sim::kCantDelete;
    }
    if (moveObjects_) {
        return 0;
    }
    return ts2::sim::deleteRefusal(sim_->world(), *o, handGroup(lead), dormKeeps(*o),
                                   [this, id = o->id] { return sim_->checkObjectFunction(id, kUserDelete); });
}

int LotLife::handDeleteRefusal(std::uint32_t object) {
    constexpr std::size_t kValueFlagsField = 0x6A, kKeepField = 0x2B;
    const int refusal = deleteRefusal(object);
    const auto* o = lotObject(handLead(object));
    const bool kept = o == nullptr || ((o->data[kValueFlagsField] & 0x02) == 0 && (o->data[kKeepField] & 0x40) != 0);
    return kept ? ts2::sim::kCantDelete : refusal;
}

bool LotLife::smashedAnyway(std::uint32_t object) {
    constexpr std::size_t kCategoryField = 0x3B;
    constexpr std::int16_t kSmashedUnused = 0x70, kAlsoSmashedUnused = 0x71, kFirstPiece = 1, kLastPiece = 7;
    const std::uint32_t lead = handLead(object);
    auto* o = lotObject(lead);
    if (o == nullptr) {
        return false;
    }
    const std::int16_t category = o->data[kCategoryField];
    if (const std::int16_t piece = fireplacePiece(*o); piece >= kFirstPiece && piece <= kLastPiece) {
        return true;
    }
    return (category == kSmashedUnused || category == kAlsoSmashedUnused) && std::ranges::none_of(handGroup(lead), [&](std::int16_t id) {
               const auto* part = sim_->world().find(id);
               return part != nullptr && ts2::sim::isInUse(*part);
           });
}

bool LotLife::staysWhenSmashed(std::uint32_t object) {
    constexpr std::size_t kCategoryField = 0x3B;
    constexpr std::int16_t kStays = 0x7B;
    const auto* o = lotObject(object);
    return o != nullptr && o->data[kCategoryField] == kStays;
}

std::vector<std::vector<std::uint32_t>> LotLife::partContents(std::uint32_t object) {
    std::vector<std::vector<std::uint32_t>> out;
    for (const std::int16_t id : handGroup(object)) {
        const auto* part = sim_->world().find(id);
        if (part == nullptr) {
            continue;
        }
        auto& contents = out.emplace_back();
        for (const std::int16_t inside : ts2::sim::directContents(sim_->world(), *part)) {
            contents.push_back(static_cast<std::uint32_t>(inside));
        }
    }
    return out;
}

std::optional<LotLife::HandSpot> LotLife::handPartSpot(std::uint32_t object, std::uint32_t guid) {
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = sim_->world().find(id); part != nullptr && !part->removed && part->definition.guid() == guid) {
            return handSpotOf(static_cast<std::uint32_t>(id));
        }
    }
    return std::nullopt;
}

void LotLife::handShareWall(std::uint32_t object, bool share) {
    for (const std::int16_t id : handGroup(object)) {
        if (auto* part = sim_->world().find(id)) {
            part->sharesWall = share;
        }
    }
}

std::optional<LotLife::RailingTarget> LotLife::railingTarget(std::uint32_t object, const std::array<float, 2>& point) {
    constexpr int kTypeTen = 10, kStepType = 11, kLandingType = 12;
    const std::uint32_t lead = handLead(object);
    const auto* o = lotObject(lead);
    const int type = o != nullptr ? o->definition.field(ts2::objd::field::kType) : 0;
    if (type != kTypeTen && type != kStepType && type != kLandingType) {
        return std::nullopt;
    }
    RailingTarget target;
    target.typeTen = type == kTypeTen;
    target.side = ts2::sim::railingSide(point[0], point[1], static_cast<float>(o->x) / 65536.0f, static_cast<float>(o->y) / 65536.0f,
                                        o->data[kDirectionField], target.typeTen);
    if (o->staircase < 0) {
        target.pieces.push_back(lead);
    } else if (const auto listed = sim_->world().staircases.find(o->staircase); listed != sim_->world().staircases.end()) {
        for (const std::int16_t id : listed->second) {
            // A save's list can name objects that are gone, whose ids others now have.
            const auto* piece = sim_->world().find(id);
            const int kind = piece != nullptr ? piece->definition.field(ts2::objd::field::kType) : 0;
            if (piece != nullptr && !piece->removed && piece->staircase == o->staircase && (kind == kStepType || kind == kLandingType)) {
                target.pieces.push_back(static_cast<std::uint32_t>(id));
            }
        }
    }
    const bool inUse = std::ranges::any_of(target.pieces, [&](std::uint32_t piece) {
        return std::ranges::any_of(partContents(piece), [](const auto& contents) { return !contents.empty(); });
    });
    return target.pieces.empty() || inUse ? std::nullopt : std::optional(std::move(target));
}

std::optional<std::int32_t> LotLife::handSell(std::uint32_t object) {
    const auto sale = handSale(object);
    if (!sale) {
        return std::nullopt;
    }
    handKeep(object, sale->value);
    return sale->value;
}

// What sits in the object's slots goes too, but only the object's own value is paid for.
bool LotLife::handKeep(std::uint32_t object, std::int32_t fundsChange) {
    auto& world = sim_->world();
    auto* o = lotObject(object);
    if (o == nullptr) {
        return false;
    }
    std::vector<std::int16_t> kept;
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = world.find(id)) {
            kept.push_back(id);
            slotContents(world, *part, kept);
        }
    }
    for (const std::int16_t id : kept) {
        if (auto* k = world.find(id)) {
            world.keepSold(*k);
            handSold_.insert(id);
        }
    }
    handKeptWith_[o->id] = std::move(kept);
    changeFunds(fundsChange);
    // Buy mode pauses the ticks that move the selection on, but a sold Sim stops being selected at once.
    ts2::sim::keepSelection(world, sim_->code(), sim_->globals());
    return true;
}

void LotLife::followWater(const ts2::scene::Scene& scene, const std::vector<std::array<std::int32_t, 2>>& tiles) {
    constexpr std::size_t kPlacementField = 0x2A, kWallPlacementField = 0x0D;
    constexpr std::uint16_t kFloats = 0x4000;
    // Come And See, its deleted copy and one more stay wherever they are.
    static constexpr std::array<std::uint32_t, 3> kStays{0x4C859106, 0xACC53DFF, 0xEC85F0F3};
    constexpr float kFixed = 65536.0f;
    if (!scene.objectHeight) {
        return;
    }
    const std::set<std::array<std::int32_t, 2>> changed(tiles.begin(), tiles.end());
    std::vector<std::uint32_t> gone;
    sim_->world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const ts2::sim::SimObject& o) {
        const auto placement = static_cast<std::uint16_t>(o.data[kPlacementField]);
        if (o.removed || !o.tile || o.level != 1 || (placement & kFloats) == 0 || o.data[kContainerField] > 0 || !changed.contains({o.tile->y, o.tile->x})) {
            return false;
        }
        // The lot's x and y are the simulation's y and x.
        const float x = static_cast<float>(o.y) / kFixed, y = static_cast<float>(o.x) / kFixed;
        const auto height = [&](std::uint16_t flags) {
            return scene.objectHeight(o.level, x, y, o.data[kDirectionField], o.data[kWallPlacementField], static_cast<std::int16_t>(flags));
        };
        if (height(placement) > height(static_cast<std::uint16_t>(placement & ~kFloats))) {
            if (const auto id = static_cast<std::size_t>(o.id); o.id > 0 && id < objectPlaces_.size()) {
                objectPlaces_[id].again = true;
            }
        } else if (o.id > 0 && std::ranges::find(kStays, o.definition.guid()) == kStays.end()) {
            gone.push_back(static_cast<std::uint32_t>(o.id));
        }
        return false;
    });
    for (const std::uint32_t id : gone) {
        handKeep(id, 0);
    }
}

bool LotLife::handRestore(std::uint32_t object, std::int32_t fundsChange) {
    auto& world = sim_->world();
    const auto id = static_cast<std::int16_t>(object);
    const auto kept = handKeptWith_.find(id);
    if (world.findIncludingRemoved(id) == nullptr || kept == handKeptWith_.end()) {
        return false;
    }
    for (const std::int16_t k : kept->second) {
        if (auto* back = world.findIncludingRemoved(k); back != nullptr && handSold_.contains(k)) {
            world.restoreKept(*back);
            handSold_.erase(k);
        }
    }
    handKeptWith_.erase(kept);
    changeFunds(fundsChange);
    return true;
}

void LotLife::stretchPosts(ts2::scene::Scene& scene) {
    // A post waits until its object is drawn.
    std::vector<std::uint32_t> waiting;
    for (const std::uint32_t object : std::exchange(postsToStretch_, {})) {
        const auto* o = sim_->world().find(static_cast<std::int16_t>(object));
        const auto placed = std::find_if(scene.placedObjects.begin(), scene.placedObjects.end(), [&](const auto& p) { return p.object == object; });
        if (o == nullptr || o->removed || !o->tile) {
            continue;
        }
        if (placed == scene.placedObjects.end() || !scene.floorHeight) {
            waiting.push_back(object);
            continue;
        }
        const auto rig = placed->model.empty() ? nullptr : objectMaterials_.objectRig(placed->model, {});
        const int node = rig ? rig->find("post_trans") : -1;
        if (node < 0) {
            continue;
        }
        // The post's top goes to the storey above's floor at the object's spot, blended inside its
        // tile, and 0.15 lower for an object of category 8 (object data 0x3B). The simulation's x and
        // y are the lot frame's y and x.
        constexpr double kUnit = 65536;
        constexpr std::int16_t kCategoryLower = 8;
        constexpr float kLower = 0.15f;
        const auto lx = static_cast<float>(o->y / kUnit), ly = static_cast<float>(o->x / kUnit);
        const int storey = o->tile->level;
        const float top = scene.floorHeight(storey + 1, lx, ly) - scene.floorHeight(storey, lx, ly) - (o->data[0x3B] == kCategoryLower ? kLower : 0.0f);
        const auto& rest = rig->nodes[static_cast<std::size_t>(node)];
        placed->savedJoints = {{"post_trans", {rest.translation[0], rest.translation[1], top}, rest.rotation}};
        const int mesh = objectMaterials_.posedModel(placed->model, placed->overrides, placed->savedJoints, scene);
        if (placed->instance >= scene.instances.size()) {
            continue;
        }
        auto& instance = scene.instances[placed->instance];
        if (mesh >= 0 && instance.mesh != mesh) {
            instance.mesh = mesh;
            changedInstances_.push_back(placed->instance);
        }
    }
    postsToStretch_ = std::move(waiting);
}

std::optional<std::uint32_t> LotLife::handCreate(std::uint32_t guid) {
    const auto* type = sim_->code().objectType(guid);
    if (type == nullptr || (!type->definition.isMultiTileMaster() && type->definition.field(ts2::objd::field::kMultiTileMasterId) != 0)) {
        return std::nullopt;
    }
    try {
        auto* made = type->definition.isMultiTileMaster() ? sim_->vm().createMultiTile(guid) : sim_->vm().create(guid);
        if (made != nullptr) {
            return static_cast<std::uint32_t>(made->id);
        }
    } catch (const std::exception&) {
        // Out of object ids, or a start the simulator stopped: nothing to hold.
    }
    return std::nullopt;
}

void LotLife::giveModelColours(ts2::sim::SimObject& part) {
    constexpr std::uint16_t kMaterialNames = 0x88;
    using ts2::scene::lower;
    auto& code = sim_->code();
    const std::string model = definitionModel(code, part);
    if (model.empty()) {
        return;
    }
    const std::string key = modelKey(model);
    auto it = designSubsetsByModel_.find(key);
    if (it == designSubsetsByModel_.end()) {
        it = designSubsetsByModel_.emplace(key, assets_.designSubsets(key)).first;
    }
    const auto shown = [&](std::size_t row) {
        if (row + 1 < part.materialNames.size() && !part.materialNames[row + 1].empty()) {
            return part.materialNames[row + 1];
        }
        return code.dataName(part.group, kMaterialNames, row).value_or(std::string());
    };
    for (const auto& s : it->second) {
        const bool chosen = std::any_of(part.recolours.begin(), part.recolours.end(),
                                        [&](const ts2::sim::ChosenRecolour& r) { return lower(r.subset) == lower(s.subset); });
        if (s.material.empty() || chosen) {
            continue;
        }
        // As many rows as the recolour code reads, against a broken table.
        constexpr std::size_t kMostRows = 1024;
        std::vector<std::string> before;
        for (std::size_t row = 0; row < kMostRows && (row + 1 < part.materialNames.size() || code.dataName(part.group, kMaterialNames, row)); ++row) {
            before.push_back(shown(row));
        }
        if (!ts2::sim::applyRecolour(code, part, sim_->recolours(), s.mesh.empty() ? model : s.mesh, s.subset, s.material)) {
            continue;
        }
        // A material the object already shows moves to its row's new name.
        for (auto& change : part.materialChanges) {
            for (std::size_t row = 0; row < before.size(); ++row) {
                if (change.material == before[row] && shown(row) != before[row]) {
                    change.material = shown(row);
                    ++part.materialVersion;
                    break;
                }
            }
        }
    }
}

std::vector<ts2::sim::World::LinkedGroup> LotLife::followingGroups(std::span<const std::string> models, const std::string& subset, const std::string& material) {
    constexpr std::uint32_t kMaterial = 0x49596978;
    std::vector<ts2::sim::World::LinkedGroup> out;
    if (!material.starts_with("##")) {
        return out;
    }
    for (const std::string& model : models) {
        for (const auto& part : plainSubsetsOf(model)) {
            if (part.changes || part.subset == ts2::scene::lower(subset) ||
                std::ranges::find(out, part.subset, &ts2::sim::World::LinkedGroup::group) != out.end()) {
                continue;
            }
            const std::string name = ts2::sim::linkedMaterial(material, part.subset);
            const auto [known, isNew] = followingMaterials_.try_emplace(name, false);
            if (isNew) {
                known->second = !name.empty() && assets_.byName(kMaterial, name + "_txmt").has_value();
            }
            if (known->second) {
                out.push_back({part.subset, part.material});
            }
        }
    }
    return out;
}

std::vector<std::string> LotLife::modelsOf(const ts2::sim::SimObject& object) {
    constexpr std::uint16_t kModelNames = 0x85;
    constexpr std::size_t kMostModels = 8, kMostRows = 64;  // against a broken table
    std::vector<std::string> out;
    const auto add = [&](std::string model) {
        if (!model.empty() && std::ranges::none_of(out, [&](const auto& had) { return modelKey(had) == modelKey(model); })) {
            out.push_back(std::move(model));
        }
    };
    add(definitionModel(sim_->code(), object));
    for (std::size_t row = 0; row < kMostRows && out.size() < kMostModels; ++row) {
        auto name = sim_->code().dataName(object.group, kModelNames, row);
        if (!name) {
            break;
        }
        add(std::move(*name));
    }
    return out;
}

std::vector<ts2::sim::World::LinkedGroup> LotLife::linkedGroups(const ts2::sim::SimObject& object, const std::string& group) {
    std::vector<ts2::sim::World::LinkedGroup> out;
    const std::string model = definitionModel(sim_->code(), object);
    if (model.empty()) {
        return out;
    }
    const std::string key = modelKey(model);
    auto it = linkedSubsetsByModel_.find(key);
    if (it == linkedSubsetsByModel_.end()) {
        it = linkedSubsetsByModel_.emplace(key, assets_.linkedSubsets(key)).first;
    }
    if (const auto links = it->second.find(ts2::scene::lower(group)); links != it->second.end()) {
        for (const auto& l : links->second) {
            out.push_back({l.subset, l.material});
        }
    }
    std::vector<ts2::sim::World::LinkedGroup> following;
    for (const auto& had : object.recolours) {
        const bool own = ts2::scene::lower(had.subset) == ts2::scene::lower(group);
        for (auto& follows : followingGroups(modelsOf(object), had.subset, had.material)) {
            std::erase_if(following, [&](const auto& f) { return f.group == follows.group; });
            if (own) {
                following.push_back(std::move(follows));
            }
        }
    }
    for (auto& follows : following) {
        if (std::ranges::find(out, follows.group, &ts2::sim::World::LinkedGroup::group) == out.end()) {
            out.push_back(std::move(follows));
        }
    }
    return out;
}

std::optional<std::pair<ts2::sim::ChosenRecolour, std::uint32_t>> LotLife::handRecolourOf(std::uint32_t object) {
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = sim_->world().find(id); part != nullptr && !part->recolours.empty()) {
            return std::pair{part->recolours.front(), part->group};
        }
    }
    return std::nullopt;
}

void LotLife::handRecolour(std::uint32_t object, std::span<const ts2::content::RecolourChoice> choices) {
    constexpr std::uint16_t kModelNames = 0x85;
    constexpr std::size_t kModelIndexLow = 0x48, kModelIndexHigh = 0x49;
    const auto bare = [](std::string m) {
        std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (m.ends_with("_cres")) {
            m.resize(m.size() - 5);
        }
        return m;
    };
    auto& code = sim_->code();
    const auto sale = handSale(object);
    const std::uint32_t guid = sale ? sale->guid : 0;
    const auto& catalog = sim_->recolours();
    const auto whole = designSubsets(object);
    const auto opened = [&](const std::string& subset) {
        return std::any_of(whole.begin(), whole.end(), [&](const auto& s) { return !s.own.empty() && bare(s.subset) == bare(subset); });
    };
    for (const std::int16_t id : handGroup(object)) {
        auto* part = sim_->world().find(id);
        if (part == nullptr) {
            continue;
        }
        const auto& d = part->definition;
        const std::uint32_t index = d.field(kModelIndexLow) | static_cast<std::uint32_t>(d.field(kModelIndexHigh)) << 16;
        const auto model = code.dataName(part->group, kModelNames, index);
        // A subset's recolours may be filed under another model (its tsMaterialsMeshName), or, when
        // its node names none, be the materials made for the catalog item.
        const auto takes = [&](const ts2::content::RecolourChoice& choice) -> std::optional<std::string> {
            if (!model) {
                return std::nullopt;
            }
            if (bare(*model) == bare(choice.model)) {
                return choice.material;
            }
            const std::string one[] = {*model};
            const auto subsets = designSubsetsOf(one, guid);
            const auto d = std::find_if(subsets.begin(), subsets.end(), [&](const auto& s) { return bare(s.subset) == bare(choice.subset); });
            if (d == subsets.end() || (!d->own.empty() && !opened(choice.subset))) {
                return std::nullopt;
            }
            if (choice.own) {
                return d->own.empty() ? std::nullopt : std::optional(d->own);
            }
            const auto made = ts2::content::subsetMaterials(catalog, *d);
            const bool listed = std::any_of(made.begin(), made.end(), [&](const auto* m) {
                return bare(m->model) == bare(choice.model) && (!d->mesh.empty() || bare(m->name) == bare(choice.material));
            });
            return listed || choice.unsaved || (choice.unlisted && !d->own.empty()) ? std::optional(choice.material) : std::nullopt;
        };
        const auto models = modelsOf(*part);
        bool changed = false;
        for (const auto& choice : choices) {
            const auto* picked = choice.own ? nullptr : catalog.find(choice.model, choice.subset, choice.material);
            const auto sameSubset = [&](const ts2::sim::ChosenRecolour& had) { return bare(had.subset) == bare(choice.subset); };
            std::vector<ts2::sim::World::LinkedGroup> followed;
            for (const auto& had : part->recolours) {
                if (model && sameSubset(had)) {
                    followed = followingGroups(models, had.subset, had.material);
                }
            }
            const auto leave = [&] {
                for (const auto& group : followed) {
                    std::string shown = group.material;
                    for (const auto& had : part->recolours) {
                        const auto others = sameSubset(had) ? std::vector<ts2::sim::World::LinkedGroup>() : followingGroups(models, had.subset, had.material);
                        if (std::ranges::find(others, group.group, &ts2::sim::World::LinkedGroup::group) != others.end()) {
                            shown = ts2::sim::linkedMaterial(had.material, group.group);
                        }
                    }
                    ts2::sim::putMaterial(sim_->world(), *part, {group.group, std::move(shown)}, true);
                    changed = true;
                }
            };
            auto taken = takes(choice);
            // A tile without the subset still takes the colour of its groups that follow it.
            if (!taken && model && !choice.own && !followingGroups(models, choice.subset, choice.material).empty()) {
                taken = choice.material;
            }
            if (!taken && !followed.empty()) {
                std::erase_if(part->recolours, sameSubset);
                leave();
                continue;
            }
            if (!taken || (picked == nullptr && !choice.own && !choice.unlisted)) {
                continue;
            }
            if (opened(choice.subset)) {
                for (const auto& had : part->recolours) {
                    if (sameSubset(had)) {
                        ts2::sim::clearRecolour(code, *part, had.model, had.subset);
                    }
                }
                std::erase_if(part->recolours, sameSubset);
                if (!choice.own) {
                    (void)ts2::sim::applyRecolour(code, *part, catalog, choice.model, choice.subset, choice.material);
                    part->recolours.push_back({choice.model, choice.subset, choice.material});
                }
            } else if (ts2::sim::applyRecolour(code, *part, catalog, choice.model, choice.subset, choice.material)) {
                std::erase_if(part->recolours,
                              [&](const ts2::sim::ChosenRecolour& had) { return bare(had.model) == bare(choice.model) && had.subset == choice.subset; });
                part->recolours.push_back({choice.model, choice.subset, choice.material});
            } else {
                continue;
            }
            leave();
            ts2::sim::putMaterial(sim_->world(), *part, {choice.subset, *taken}, false);
            changed = true;
        }
        if (changed) {
            sim_->updateAfterRecolour(id);
        }
    }
}

std::vector<std::pair<std::string, std::uint32_t>> LotLife::designModels(std::uint32_t object) {
    constexpr std::uint16_t kModelNames = 0x85;
    constexpr std::size_t kModelIndexLow = 0x48, kModelIndexHigh = 0x49;
    std::vector<std::pair<std::string, std::uint32_t>> out;
    auto& code = sim_->code();
    for (const std::int16_t id : handGroup(object)) {
        const auto* part = sim_->world().find(id);
        if (part == nullptr) {
            continue;
        }
        const auto& d = part->definition;
        const std::uint32_t index = d.field(kModelIndexLow) | static_cast<std::uint32_t>(d.field(kModelIndexHigh)) << 16;
        if (auto model = code.dataName(part->group, kModelNames, index); model && !model->empty()) {
            out.emplace_back(std::move(*model), part->group);
        }
    }
    return out;
}

std::vector<ts2::content::DesignSubset> LotLife::designSubsetsOf(std::span<const std::string> models, std::uint32_t guid) {
    constexpr std::size_t kMostSubsets = 2;
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    std::vector<ts2::content::DesignSubset> out;
    const auto add = [&](ts2::content::DesignSubset d) {
        if (out.size() < kMostSubsets &&
            std::none_of(out.begin(), out.end(), [&](const auto& had) { return lower(had.subset) == lower(d.subset); })) {
            out.push_back(std::move(d));
        }
    };
    for (const auto& model : models) {
        const std::string key = modelKey(model);
        auto it = designSubsetsByModel_.find(key);
        if (it == designSubsetsByModel_.end()) {
            it = designSubsetsByModel_.emplace(key, assets_.designSubsets(key)).first;
        }
        for (const auto& d : it->second) {
            add({d.subset, d.mesh, model, guid});
        }
    }
    for (const auto& model : models) {
        if (out.size() == kMostSubsets) {
            break;
        }
        for (const auto& d : downloadedSubsets(model, guid)) {
            add(d);
        }
    }
    return out;
}

const std::vector<ts2::scene::Assets::PlainSubset>& LotLife::plainSubsetsOf(const std::string& model) {
    const std::string key = modelKey(model);
    auto it = plainSubsetsByModel_.find(key);
    if (it == plainSubsetsByModel_.end()) {
        it = plainSubsetsByModel_.emplace(key, assets_.plainSubsets(key)).first;
    }
    return it->second;
}

std::vector<ts2::content::DesignSubset> LotLife::plainSubsets(std::uint32_t object) {
    std::vector<ts2::content::DesignSubset> out;
    const auto sale = handSale(object);
    std::vector<std::string> models, others;
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = sim_->world().find(id)) {
            auto own = modelsOf(*part);
            if (!own.empty()) {
                models.push_back(own.front());
                others.insert(others.end(), own.begin() + 1, own.end());
            }
        }
    }
    models.insert(models.end(), others.begin(), others.end());
    for (const auto& model : models) {
        for (const auto& part : plainSubsetsOf(model)) {
            if (std::ranges::find(out, part.subset, &ts2::content::DesignSubset::subset) == out.end()) {
                out.push_back({part.subset, {}, model, sale ? sale->guid : 0, part.material, {}, part.changes});
            }
        }
    }
    return out;
}

bool LotLife::designAllowed(std::uint32_t object) {
    const auto* o = lotObject(object);
    return o != nullptr && !isSim(object) && (o->id == limits_.door || inOwnRooms(standsAt(*o)));
}

bool LotLife::recolourable(std::uint32_t object) { return designAllowed(object) && !plainSubsets(object).empty(); }

void LotLife::takeRecolour(const std::filesystem::path& package) {
    ts2::content::addWrittenDownload(package);
    assets_.takeRecolourPackage(package);
    followingMaterials_.clear();
    sim_->addCustomRecolours(package);
}

std::vector<LotLife::DrawnPart> LotLife::drawnParts(std::uint32_t object, const ts2::scene::Scene& scene) {
    std::vector<DrawnPart> out;
    for (const std::int16_t id : handGroup(object)) {
        for (const auto& p : scene.placedObjects) {
            if (p.object == static_cast<std::uint32_t>(id) && p.instance < scene.instances.size() && !p.model.empty() &&
                scene.instances[p.instance].mesh >= 0 && static_cast<std::size_t>(scene.instances[p.instance].mesh) < scene.meshes.size()) {
                out.push_back({p.object, p.instance, p.model, p.overrides});
            }
        }
    }
    return out;
}

std::vector<int> LotLife::shownMaterials(const DrawnPart& part, ts2::scene::Scene& scene) {
    const auto* o = lotObject(part.object);
    const auto& mesh = scene.meshes[static_cast<std::size_t>(scene.instances[part.instance].mesh)];
    // A laid rug has its colour in its own mesh.
    if (o == nullptr || mesh.name.ends_with(" rug")) {
        std::vector<int> out;
        for (const auto& p : mesh.primitives) {
            out.push_back(p.material);
        }
        return out;
    }
    return objectMaterials_.materialsOf(*o, mesh, part.overrides, scene);
}

int LotLife::shownMaterial(const DrawnPart& part, const std::string& group, ts2::scene::Scene& scene) {
    const auto shown = shownMaterials(part, scene);
    const auto& mesh = scene.meshes[static_cast<std::size_t>(scene.instances[part.instance].mesh)];
    const bool rug = mesh.name.ends_with(" rug");
    for (std::size_t i = 0; i < shown.size() && i < mesh.primitives.size(); ++i) {
        if (shown[i] >= 0 && (rug || mesh.primitives[i].group == group)) {
            return shown[i];
        }
    }
    return -1;
}

const std::vector<ts2::content::DesignSubset>& LotLife::downloadedSubsets(const std::string& model, std::uint32_t guid) {
    using ts2::scene::lower;
    const auto& catalog = sim_->recolours();
    if (std::exchange(recoloursSeen_, catalog.size()) != catalog.size()) {
        downloadedSubsets_.clear();
    }
    const auto [kept, isNew] = downloadedSubsets_.try_emplace({modelKey(model), guid});
    auto& out = kept->second;
    if (!isNew || guid == 0) {
        return out;
    }
    for (const auto& part : plainSubsetsOf(model)) {
        ts2::content::DesignSubset subset{part.subset, {}, model, guid, part.material, {}};
        for (const std::string& other : catalog.customModels(part.subset)) {
            const auto& parts = plainSubsetsOf(other);
            if (std::any_of(parts.begin(), parts.end(),
                            [&](const auto& p) { return p.subset == part.subset && lower(p.material) == lower(part.material); })) {
                subset.sources.push_back(other);
            }
        }
        const auto materials = ts2::content::subsetMaterials(catalog, subset);
        if (std::any_of(materials.begin(), materials.end(), [](const auto* m) { return !m->custom.empty(); })) {
            out.push_back(std::move(subset));
        }
    }
    return out;
}

std::vector<ts2::content::DesignSubset> LotLife::designSubsets(std::uint32_t object) {
    std::vector<std::string> models;
    for (auto& [model, group] : designModels(object)) {
        models.push_back(std::move(model));
    }
    const auto sale = handSale(object);
    const std::uint32_t guid = sale ? sale->guid : 0;
    auto out = designSubsetsOf(models, guid);
    const auto unsaved = unsavedOn(object);
    if (unsaved.empty()) {
        return out;
    }
    constexpr std::size_t kMostSubsets = 2;
    using ts2::scene::lower;
    for (const auto* m : unsaved) {
        auto subset = std::ranges::find_if(out, [&](const auto& s) { return lower(s.subset) == lower(m->subset); });
        for (const auto& model : models) {
            const auto& parts = plainSubsetsOf(model);
            const auto part = std::ranges::find(parts, lower(m->subset), &ts2::scene::Assets::PlainSubset::subset);
            if (subset == out.end() && part != parts.end() && out.size() < kMostSubsets) {
                out.push_back({part->subset, {}, model, guid, part->material, {}});
                subset = out.end() - 1;
            }
        }
        if (subset != out.end()) {
            subset->unsaved.push_back(m->name);
        }
    }
    return out;
}

std::optional<ts2::content::RecolourChoice> LotLife::offerUnsaved(std::uint32_t object, std::uint32_t instance) {
    std::optional<ts2::content::RecolourChoice> first;
    for (const auto* m : sim_->recolours().materialsOf(0)) {
        if (m->unsaved && m->instance >= instance) {
            auto& offered = offeredUnsaved_[object];
            if (std::ranges::find(offered, m->family) == offered.end()) {
                offered.push_back(m->family);
            }
            first = first ? first : std::optional(ts2::content::RecolourChoice{m->model, m->subset, m->name, m->family, m->custom, false, false, true});
        }
    }
    return first;
}

void LotLife::placeUnsaved(std::uint32_t object, const std::string& family, const std::string& from) {
    auto& offered = offeredUnsaved_[object];
    std::erase(offered, family);
    const auto at = std::ranges::find(offered, from);
    offered.insert(at != offered.end() ? at : offered.begin(), family);
}

void LotLife::orderUnsaved(std::uint32_t object, std::vector<ts2::content::RecolourChoice>& choices) const {
    const auto offered = offeredUnsaved_.find(object);
    if (offered == offeredUnsaved_.end()) {
        return;
    }
    const auto place = [&](const ts2::content::RecolourChoice& choice) {
        const auto at = std::ranges::find(offered->second, choice.family);
        return at != offered->second.end() ? at - offered->second.begin() : -1;
    };
    std::vector<ts2::content::RecolourChoice> unsaved;
    std::ranges::copy_if(choices, std::back_inserter(unsaved), &ts2::content::RecolourChoice::unsaved);
    std::ranges::stable_sort(unsaved, {}, place);
    for (auto next = unsaved.begin(); auto& choice : choices) {
        if (choice.unsaved) {
            choice = *next++;
        }
    }
}

void LotLife::leaveOutUnsaved(std::uint32_t object, const std::set<std::string>& families) {
    if (const auto offered = offeredUnsaved_.find(object); offered != offeredUnsaved_.end()) {
        std::erase_if(offered->second, [&](const auto& family) { return families.contains(family); });
    }
}

std::vector<const ts2::content::RecolourMaterial*> LotLife::unsavedOn(std::uint32_t object) {
    std::vector<const ts2::content::RecolourMaterial*> out;
    const auto& catalog = sim_->recolours();
    const auto addFamily = [&](const ts2::content::RecolourMaterial* m) {
        if (m == nullptr || !m->unsaved) {
            return;
        }
        for (const auto* look : catalog.family(m->model, m->family)) {
            if (std::ranges::find(out, look) == out.end()) {
                out.push_back(look);
            }
        }
    };
    if (const auto offered = offeredUnsaved_.find(object); offered != offeredUnsaved_.end()) {
        for (const auto* m : catalog.materialsOf(0)) {
            if (m->unsaved && std::ranges::find(offered->second, m->family) != offered->second.end()) {
                addFamily(m);
            }
        }
    }
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = sim_->world().find(id)) {
            for (const auto& had : part->recolours) {
                addFamily(catalog.find(had.model, had.subset, had.material));
            }
        }
    }
    return out;
}

std::vector<ts2::content::RecolourStrip> LotLife::designStrips(std::uint32_t object) {
    const auto lower = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    };
    constexpr std::uint32_t kMaterial = 0x49596978;
    const auto& catalog = sim_->recolours();
    auto strips = ts2::content::recolourStrips(catalog, designSubsets(object));
    // Each strip starts at the family of the object's recolour of its subset, else at the default.
    for (auto& strip : strips) {
        orderUnsaved(object, strip.choices);
        for (const std::int16_t id : handGroup(object)) {
            const auto* part = sim_->world().find(id);
            if (part == nullptr) {
                continue;
            }
            for (const auto& had : part->recolours) {
                if (lower(had.subset) != lower(strip.subset)) {
                    continue;
                }
                const bool hasOwn = !strip.choices.empty() && strip.choices.front().own;
                if (hasOwn && assets_.byName(kMaterial, had.material + "_txmt")) {
                    strip.chosen = strip.choices.size();
                    strip.unlisted = {had.model, had.subset, had.material, {}, {}, false, true};
                }
                const auto* material = catalog.find(had.model, had.subset, had.material);
                if (material == nullptr) {
                    continue;
                }
                if (material->unsaved) {
                    strip.chosen = strip.choices.size();
                    strip.unlisted = {had.model, had.subset, had.material, {}, {}, false, true, true};
                }
                for (std::size_t i = hasOwn ? 1 : 0; i < strip.choices.size(); ++i) {
                    if (lower(strip.choices[i].family) == lower(material->family)) {
                        strip.chosen = i;
                    }
                }
            }
        }
    }
    return strips;
}

void LotLife::designKeep(std::uint32_t object) {
    designKept_.clear();
    for (const std::int16_t id : handGroup(object)) {
        if (const auto* part = sim_->world().find(id)) {
            designKept_.push_back({id, part->materialChanges, part->recolours, part->materialNames, part->savedMaterialNames});
        }
    }
}

void LotLife::designRestore() {
    for (auto& kept : designKept_) {
        if (auto* part = sim_->world().find(kept.id)) {
            part->materialChanges = kept.changes;
            part->recolours = kept.recolours;
            part->materialNames = kept.names;
            part->savedMaterialNames = kept.savedNames;
            ++part->materialVersion;
        }
    }
}

// The game asks only whether the object has a subset to recolour, not whether it has recolours.
bool LotLife::designable(std::uint32_t object) { return designAllowed(object) && !designSubsets(object).empty(); }

bool LotLife::handTurnsToWalls(std::uint32_t object) {
    constexpr std::size_t kWallPlacementField = 0x0D, kCategoryField = 0x3B;
    constexpr std::int16_t kAgainstWalls = 0x5F, kNotTurned = 0x7D;
    const auto* o = lotObject(object);
    return o != nullptr && (o->data[kWallPlacementField] & kAgainstWalls) != 0 && o->data[kCategoryField] != kNotTurned;
}

// The eyedropper and the sledgehammer take every elevator. They take another object while bit 0x02 of its
// data 0x2B is set and bit 0x20 is clear (the sledgehammer takes category 0xA7 either way), and never one
// of category 0xB6. The eyedropper also needs it not a reward (OBJD 0x28 bits 0x0C00) and, unless its
// OBJD field 206 is 0 (diagonal doors and windows), in its catalog (OBJD 0x45 above 0, or 0x28 and 0x5E
// above 0, or 0x28 set, 0x5E clear and 0x64 above 0). Nor do they take what stands on a locked tile, such
// as the road's, unless it belongs there. Garden plots, mantles and hearths skip these tests, and with the
// moveObjects cheat every object does. In an apartment the sledgehammer stays in the family's rooms, and
// neither tool takes what belongs to an apartment building.
bool LotLife::toolTakes(std::uint32_t object, bool sledgehammer) {
    static constexpr int kOtherToolTypes[] = {11, 12};
    auto* o = lotObject(object);
    if (o == nullptr || o->removed || o->isPerson() || o->x == ts2::sim::kOffLot) {
        return false;
    }
    const int type = o->definition.field(ts2::objd::field::kType);
    if (ts2::sim::isElevator(*o)) {
        return !sledgehammer || !(partOfBuilding(object) || !inOwnRooms(standsAt(*o)));
    }
    if (std::find(std::begin(kOtherToolTypes), std::end(kOtherToolTypes), type) != std::end(kOtherToolTypes)) {
        return false;
    }
    if (partOfBuilding(object) || (sledgehammer && !inOwnRooms(standsAt(*o)))) {
        return false;
    }
    constexpr std::uint32_t kGardenPlotGuid = 0xD216BAAE;
    return moveObjects_ || o->definition.guid() == kGardenPlotGuid || toolTakesByData(*o, sledgehammer) || isMantleOrHearth(*o);
}

bool LotLife::toolTakesByData(const ts2::sim::SimObject& object, bool sledgehammer) {
    constexpr std::size_t kMoveFlagsField = 0x2B, kCategoryField = 0x3B;
    constexpr std::int16_t kMovable = 0x02, kNotMovable = 0x20;
    constexpr std::int16_t kAlwaysSmashed = 0xA7, kNeverTaken = 0xB6;
    constexpr std::size_t kBuildType = 0x45, kFunctionSort = 0x28, kSubsort = 0x5E, kOtherSort = 0x64;
    constexpr std::uint16_t kRewardBits = 0x0C00;
    const std::int16_t category = object.data[kCategoryField], move = object.data[kMoveFlagsField];
    const ts2::sim::SnapTarget here{object.x, object.y, object.level, object.data[kDirectionField]};
    if (category == kNeverTaken || ts2::sim::lockedTileRefusal(sim_->world(), object, here)) {
        return false;
    }
    if (!(sledgehammer && category == kAlwaysSmashed) && ((move & kMovable) == 0 || (move & kNotMovable) != 0)) {
        return false;
    }
    if (sledgehammer) {
        return true;
    }
    if ((object.definition.field(kFunctionSort) & kRewardBits) != 0) {
        return false;
    }
    const auto sale = handSale(static_cast<std::uint32_t>(object.id));
    const auto* item = sale ? sim_->code().objectType(sale->guid) : nullptr;
    if (item == nullptr) {
        return false;
    }
    constexpr std::size_t kCatalogTestField = 206;
    if (item->definition.scriptField(kCatalogTestField).value_or(0) == 0) {
        return true;
    }
    const auto field = [&](std::size_t i) { return static_cast<std::int16_t>(item->definition.field(i)); };
    return field(kBuildType) > 0 || (field(kFunctionSort) > 0 && field(kSubsort) > 0) ||
           (field(kFunctionSort) != 0 && field(kSubsort) == 0 && field(kOtherSort) > 0);
}

// The eyedropper's copy is the item named by OBJD field 207 when it has one (a diagonal door's straight
// version), else the object's own catalog item.
std::optional<std::uint32_t> LotLife::eyedropGuid(std::uint32_t object) {
    constexpr std::size_t kStraightVersionField = 207;
    const auto sale = handSale(object);
    if (!sale) {
        return std::nullopt;
    }
    const auto* item = sim_->code().objectType(sale->guid);
    const auto other = item != nullptr ? static_cast<std::uint32_t>(item->definition.scriptField(kStraightVersionField).value_or(0)) : 0;
    return other != 0 && sim_->code().objectType(other) != nullptr ? other : sale->guid;
}

// An item whose OBJD field 206 is 0 is a diagonal version and names its straight one in field 207.
// Others name their diagonal version, if any, in field 206.
std::optional<std::uint32_t> LotLife::otherVersion(std::uint32_t guid) {
    constexpr std::size_t kDiagonalVersionField = 206, kStraightVersionField = 207;
    const auto* item = sim_->code().objectType(guid);
    if (item == nullptr) {
        return std::nullopt;
    }
    const auto diagonal = static_cast<std::uint32_t>(item->definition.scriptField(kDiagonalVersionField).value_or(0));
    const auto other = diagonal == 0 ? static_cast<std::uint32_t>(item->definition.scriptField(kStraightVersionField).value_or(0)) : diagonal;
    if (other == 0 || other == guid || sim_->code().objectType(other) == nullptr) {
        return std::nullopt;
    }
    return other;
}

bool LotLife::isDoorOrWindow(std::uint32_t guid) {
    constexpr int kDoorType = 8, kWindowType = 9;
    const auto* item = sim_->code().objectType(guid);
    const int type = item != nullptr ? item->definition.field(ts2::objd::field::kType) : 0;
    return type == kDoorType || type == kWindowType;
}

std::vector<ts2::content::RecolourChoice> LotLife::eyedropColours(std::uint32_t object) {
    const auto catalog = ts2::content::recolourStrips(sim_->recolours(), designSubsets(object));
    const auto had = designStrips(object);
    std::vector<ts2::content::RecolourChoice> out;
    for (std::size_t k = 0; k < had.size() && k < catalog.size(); ++k) {
        if (had[k].chosen != catalog[k].chosen && had[k].chosen < had[k].choices.size()) {
            out.push_back(had[k].choices[had[k].chosen]);
        }
    }
    return out;
}

std::optional<std::uint32_t> LotLife::addStairPiece(const StairPiece& piece) {
    constexpr std::size_t kWallFlagsField = 0x0D, kValueField = 0x29;
    const auto id = handCreate(piece.guid);
    auto* object = id ? lotObject(*id) : nullptr;
    if (object == nullptr) {
        return std::nullopt;
    }
    // The game sets the flags before the piece's init script, which may add its own (a placeholder
    // adds 0x400), so they are added to what init left.
    if (piece.wallFlags) {
        object->data[kWallFlagsField] = static_cast<std::int16_t>(object->data[kWallFlagsField] | *piece.wallFlags);
    }
    object->data[kValueField] = piece.price;
    const HandSpot spot{piece.x, piece.y, piece.storey, piece.direction};
    // BUGFIX: the original lets a fence or porch railing refuse a stair piece, so no staircase goes
    // where a railing meets its run. Shipped lots have staircases in such spots, and they work. Here
    // only walls refuse.
    if (!handFits(*id, spot, true)) {
        handDrop(*id);
        return std::nullopt;
    }
    handMove(*id, spot);
    for (const std::int16_t part : handGroup(*id)) {
        if (auto* p = sim_->world().find(part)) {
            p->stairHeight = piece.height;
        }
    }
    return id;
}

bool LotLife::stairPieceBlocked(std::uint32_t guid, float x, float y, int storey, std::int16_t direction) {
    auto& kept = stairTesters_[guid];
    if (kept == 0 || lotObject(kept) == nullptr) {
        const auto id = handCreate(guid);
        if (!id) {
            return false;
        }
        kept = *id;
    }
    const auto& inTheWay = sim_->world().objectInTheWay();
    const auto* object = lotObject(kept);
    return inTheWay && object != nullptr && inTheWay(*object, x, y, storey, direction, 0.0f);
}

void LotLife::dropStairTesters() {
    for (const auto& [guid, id] : stairTesters_) {
        if (lotObject(id) != nullptr) {
            handDrop(id);
        }
    }
    stairTesters_.clear();
}

void LotLife::finishStaircase(std::span<const std::uint32_t> pieces, std::span<const std::uint32_t> steps) {
    // Each step knows the one above and below it (-1 at the ends) in object data and in attributes 0
    // and 1, which the walking scripts follow.
    constexpr std::size_t kNextDownField = 0x50, kNextUpField = 0x51, kUpAttribute = 0, kDownAttribute = 1;
    for (std::size_t i = 0; i < steps.size(); ++i) {
        const std::int16_t up = i > 0 ? static_cast<std::int16_t>(steps[i - 1]) : -1;
        const std::int16_t down = i + 1 < steps.size() ? static_cast<std::int16_t>(steps[i + 1]) : -1;
        for (const std::int16_t part : handGroup(steps[i])) {
            if (auto* p = sim_->world().find(part)) {
                p->data[kNextUpField] = up;
                p->data[kNextDownField] = down;
                if (p->attributes.size() <= kDownAttribute) {
                    p->attributes.resize(kDownAttribute + 1, 0);
                }
                p->attributes[kUpAttribute] = up;
                p->attributes[kDownAttribute] = down;
            }
        }
    }
    // The staircase takes the first number the lot's staircase list has no entry for, and its entry
    // lists the steps, then the other pieces in the order they were added.
    auto& staircases = sim_->world().staircases;
    std::int32_t number = 0;
    while (staircases.contains(number)) {
        ++number;
    }
    std::vector<std::int16_t> listed;
    for (const std::uint32_t s : steps) {
        listed.push_back(static_cast<std::int16_t>(s));
    }
    for (const std::uint32_t m : pieces) {
        if (std::find(steps.begin(), steps.end(), m) == steps.end()) {
            listed.push_back(static_cast<std::int16_t>(m));
        }
    }
    staircases[number] = std::move(listed);
    for (const std::uint32_t m : pieces) {
        for (const std::int16_t part : handGroup(m)) {
            if (auto* p = sim_->world().find(part)) {
                p->staircase = number;
            }
        }
    }
}

bool LotLife::handEmptyAndFree(std::uint32_t object) {
    const auto* o = lotObject(object);
    std::vector<std::int16_t> inside;
    if (o != nullptr) {
        slotContents(sim_->world(), *o, inside);
    }
    return o != nullptr && inside.empty() && !ts2::sim::isInUse(*o);
}

void LotLife::handDrop(std::uint32_t object) {
    for (const std::int16_t id : handGroup(object)) {
        if (auto* o = sim_->world().find(id)) {
            sim_->world().remove(*o);
        }
    }
}

std::int32_t LotLife::handPrice(std::uint32_t object) {
    const auto* o = lotObject(object);
    if (o == nullptr) {
        return 0;
    }
    const auto* type = sim_->code().objectType(o->definition.guid());
    const bool part = o->definition.field(ts2::objd::field::kMultiTileMasterId) != 0;
    const auto* master = type != nullptr && part ? sim_->code().multiTileMaster(*type) : nullptr;
    return (master != nullptr ? master->definition : o->definition).field(ts2::objd::field::kPrice);
}

std::int16_t LotLife::handFacing(std::uint32_t object) {
    const auto* o = lotObject(object);
    return o != nullptr ? o->data[kDirectionField] : 0;
}

std::optional<ts2::sim::World::PendingObject> LotLife::inventoryObject(std::uint32_t object) {
    auto& code = sim_->code();
    const auto* lead = lotObject(handLead(object));
    if (lead == nullptr) {
        return std::nullopt;
    }
    const auto* type = code.objectType(lead->definition.guid());
    const auto* master = type != nullptr ? code.multiTileMaster(*type) : nullptr;
    if (master == nullptr) {
        return ts2::sim::World::PendingObject{lead->definition.guid(), {lead->id}};
    }
    // The parts in the order the game makes them, which is how its archive lists them.
    ts2::sim::World::PendingObject out{master->definition.guid(), {}};
    const auto group = handGroup(static_cast<std::uint32_t>(lead->id));
    for (const auto* partType : code.multiTileParts(*master)) {
        for (const std::int16_t id : group) {
            const auto* part = sim_->world().find(id);
            if (part != nullptr && part->definition.guid() == partType->definition.guid() &&
                std::find(out.parts.begin(), out.parts.end(), id) == out.parts.end()) {
                out.parts.push_back(id);
                break;
            }
        }
    }
    if (out.parts.size() != group.size() || out.parts.empty() || out.parts.front() != lead->id) {
        return std::nullopt;
    }
    return out;
}

// The game runs the trees on the object put away (a multi-tile object's lead) and on what each of
// its parts' slots hold. What sits in a slot is archived alone, so a multi-tile object there is
// refused.
std::optional<std::vector<ts2::sim::World::PendingObject>> LotLife::inventoryObjects(std::int16_t sim, std::uint32_t object) {
    auto& world = sim_->world();
    auto& code = sim_->code();
    const std::int16_t neighbor = neighborId(sim);
    const auto put = inventoryObject(object);
    if (neighbor == 0 || !put) {
        return std::nullopt;
    }
    std::vector<ts2::sim::World::PendingObject> out{*put};
    std::vector<std::int16_t> checked{put->parts.front()};
    for (const std::int16_t id : put->parts) {
        std::vector<std::int16_t> contents;
        if (const auto* part = world.find(id)) {
            slotContents(world, *part, contents);
        }
        for (const std::int16_t c : contents) {
            const auto* inside = world.find(c);
            if (inside == nullptr || handGroup(static_cast<std::uint32_t>(c)).size() != 1) {
                return std::nullopt;
            }
            out.push_back({inside->definition.guid(), {c}});
            checked.push_back(c);
        }
    }
    // An object with the tree in none of its own, semi-global or global groups doesn't refuse.
    const auto refuses = [&](ts2::sim::SimObject& part, const char* name) {
        for (const std::uint32_t group : {part.group, code.semiGlobalGroup(part.group), ts2::sim::kGlobalGroup}) {
            const auto tree = group != 0 ? code.behaviorByName(group, name) : std::nullopt;
            if (tree) {
                const std::array<std::int16_t, 4> args{neighbor, 0, 0, 0};
                return sim_->vm().runOnObjectNow(part, part.group, *tree, part.id, args).outcome != ts2::sim::Outcome::True;
            }
        }
        return false;
    };
    for (const char* tree : {"CT - Can Be Put In Personal Inventory", "CT - Can Be Put In Personal Inventory Global Check"}) {
        for (const std::int16_t id : checked) {
            auto* part = world.find(id);
            if (part == nullptr || part->isPerson() || refuses(*part, tree)) {
                return std::nullopt;
            }
        }
    }
    return out;
}

bool LotLife::inventoryAccepts(std::int16_t sim, std::uint32_t object) {
    return inventoryObjects(sim, object).has_value();
}

bool LotLife::inventoryPutIn(std::int16_t sim, std::uint32_t object) {
    constexpr std::uint16_t kShown = 0x1, kDeleted = 0x4;
    auto& world = sim_->world();
    const std::int16_t neighbor = neighborId(sim);
    auto* inventory = neighbor ? world.inventory(ts2::sim::InventoryKind::Neighbor, neighbor) : nullptr;
    const std::uint32_t lead = handLead(object);
    if (inventory == nullptr || lotObject(lead) == nullptr) {
        return false;
    }
    for (const auto& made : madeFromTokens_) {
        if (made.object == lead) {
            if (const auto token = made.token.lock()) {
                token->flags = static_cast<std::uint16_t>((token->flags & ~kDeleted) | kShown);
                return true;
            }
        }
    }
    auto objects = inventoryObjects(sim, lead);
    if (!objects) {
        return false;
    }
    ts2::sim::World::PendingArchive archive{world.nextArchiveId(neighbor), neighbor, std::move(*objects)};
    auto token = std::make_shared<ts2::sim::InventoryToken>();
    token->guid = archive.objects.front().guid;
    token->flags = kShown;
    token->value2 = archive.id;
    inventory->singular.push_back(token);
    putIntoInventory_.push_back({token, neighbor, lead});
    for (const auto& kept : archive.objects) {
        for (const std::int16_t id : kept.parts) {
            if (auto* o = world.find(id)) {
                world.keepSold(*o);
            }
        }
    }
    world.addPendingArchive(std::move(archive));
    return true;
}

// The game moves and copies a fireplace with a tool of its own, picked when the object's
// "CT - Get Link Data" returns true with Temp 2, the piece's type, at 1 or 4 (a mantle or a hearth).
bool LotLife::handIsFireplace(std::uint32_t object) {
    return std::ranges::any_of(handGroup(object), [&](std::int16_t id) {
        auto* part = sim_->world().find(id);
        return part != nullptr && isMantleOrHearth(*part);
    });
}

bool LotLife::isMantleOrHearth(ts2::sim::SimObject& part) {
    constexpr std::int16_t kMantle = 1, kHearth = 4;
    const std::int16_t piece = fireplacePiece(part);
    return piece == kMantle || piece == kHearth;
}

std::int16_t LotLife::fireplacePiece(ts2::sim::SimObject& part) {
    constexpr const char* kLinkData = "CT - Get Link Data";
    constexpr std::size_t kPieceTemp = 2;
    auto& code = sim_->code();
    for (const std::uint32_t group : {part.group, code.semiGlobalGroup(part.group), ts2::sim::kGlobalGroup}) {
        const auto tree = group != 0 ? code.behaviorByName(group, kLinkData) : std::nullopt;
        if (tree) {
            const auto r = sim_->vm().runOnObjectNow(part, part.group, *tree, 0, {});
            return r.outcome == ts2::sim::Outcome::True ? part.thread.temps[kPieceTemp] : std::int16_t{0};
        }
    }
    return 0;
}

// An item with OBJD field 0x60 set gives another copy, and so does any item when `always` is set.
// Never a fireplace, whose tool never gives one, one with OBJD 0x28 bits 0x0C00, or one whose lead part
// has OBJD field 0x2E set, as all ready-made stairs do.
bool LotLife::handRepeats(std::uint32_t object, std::uint32_t guid, bool always) {
    constexpr std::size_t kRepeatField = 0x60, kFunctionSortField = 0x28, kNoRepeatField = 0x2E;
    constexpr std::uint16_t kNoRepeatBits = 0x0C00;
    const auto* type = sim_->code().objectType(guid);
    const auto* lead = lotObject(handLead(object));
    if (type == nullptr || lead == nullptr ||
        (type->definition.field(kFunctionSortField) & kNoRepeatBits) != 0 || lead->definition.field(kNoRepeatField) != 0 ||
        handIsFireplace(object)) {
        return false;
    }
    return always || type->definition.field(kRepeatField) != 0;
}

void LotLife::handFinishSales(std::span<const std::uint32_t> held) {
    auto& world = sim_->world();
    std::map<std::int16_t, std::vector<std::int16_t>> waiting;
    std::set<std::int16_t> stay;
    for (const std::uint32_t object : held) {
        if (auto kept = handKeptWith_.extract(static_cast<std::int16_t>(object))) {
            stay.insert(kept.mapped().begin(), kept.mapped().end());
            waiting.insert(std::move(kept));
        }
    }
    for (const std::int16_t id : handSold_) {
        if (auto* o = stay.contains(id) ? nullptr : world.findIncludingRemoved(id)) {
            world.remove(*o);
        }
    }
    handSold_ = std::move(stay);
    handKeptWith_ = std::move(waiting);
}

namespace {

float determinant(const ts2::scene::Transform& t) {
    const auto& m = t.m;
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
}

} // namespace

// The platform tool's preview is a box in the game's material DeckFoundationPreviewPlaceable or
// DeckFoundationPreviewNotPlaceable on its layer 9991: unlit, half see-through yellow-green or red,
// writing depth, then the edges of its triangles in black. Each is a cube one unit across, stretched
// to the box, made as the game makes it, so the same diagonal shows on its top.
void LotLife::placeToolBox(ts2::scene::Scene& scene) {
    if (!toolBoxesMade_) {
        toolBoxesMade_ = true;
        constexpr int kPreviewLayer = 9991;
        constexpr std::array<std::array<float, 4>, 2> kColours{{{0.5f, 0.5f, 0.0f, 0.5f}, {1.0f, 0.0f, 0.0f, 0.5f}}};
        constexpr std::array<const char*, 2> kNames{"DeckFoundationPreviewPlaceable", "DeckFoundationPreviewNotPlaceable"};
        // Corner bit 1 is the far x, bit 2 the far y and bit 4 the top, in the lot's object axes. Each
        // face's corners go counter-clockwise seen from outside, and a face is cut from its first
        // corner to its third.
        constexpr std::uint32_t kFaces[6][4] = {{1, 3, 7, 5}, {2, 0, 4, 6}, {3, 2, 6, 7}, {0, 1, 5, 4}, {4, 5, 7, 6}, {2, 3, 1, 0}};
        // The object axes' x and y are the lot frame's y and x, which turns the box inside out unless
        // the lot frame does too.
        const bool keep = determinant(lotFrame_) < 0;
        ts2::scene::Primitive cube;
        for (const auto& face : kFaces) {
            const auto first = static_cast<std::uint32_t>(cube.positions.size() / 3);
            const auto corner = [](std::uint32_t c) {
                return std::array<float, 3>{static_cast<float>(c & 1), static_cast<float>((c >> 1) & 1), static_cast<float>((c >> 2) & 1)};
            };
            const auto a = corner(face[0]), b = corner(face[1]), d = corner(face[3]);
            const std::array<float, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v{d[0] - a[0], d[1] - a[1], d[2] - a[2]};
            const std::array<float, 3> normal{u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            for (const std::uint32_t c : face) {
                const auto p = corner(c);
                // Stored in the lot frame's order, the object axes' y first.
                cube.positions.insert(cube.positions.end(), {p[1], p[0], p[2]});
                cube.normals.insert(cube.normals.end(), {normal[1], normal[0], normal[2]});
                cube.uvs.insert(cube.uvs.end(), {0.0f, 0.0f});
            }
            if (keep) {
                cube.indices.insert(cube.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
            } else {
                cube.indices.insert(cube.indices.end(), {first, first + 2, first + 1, first, first + 3, first + 2});
            }
        }
        // In the game the lines on the box's sides lose the depth test to the sides themselves, so
        // only their outer edges show, while the top's lines show whole and the bottom's not at all.
        // Here the top's lines lie just in front of it and the others just behind their faces.
        const auto edgesMaterial = [&](bool behind) {
            ts2::scene::Material edges;
            edges.name = behind ? "DeckFoundationPreviewHiddenEdges" : "DeckFoundationPreviewTopEdges";
            edges.color = {0.0f, 0.0f, 0.0f, 1.0f};
            edges.alpha = ts2::scene::AlphaMode::Blend;
            edges.unlit = true;
            edges.wireframe = true;
            edges.wireframeBehind = behind;
            edges.layer = kPreviewLayer;
            scene.materials.push_back(std::move(edges));
            return static_cast<int>(scene.materials.size()) - 1;
        };
        // Six indices a face, the top fifth.
        constexpr std::ptrdiff_t kTopFirst = 4 * 6, kTopEnd = 5 * 6;
        ts2::scene::Primitive top = cube, others = cube;
        top.indices.assign(cube.indices.begin() + kTopFirst, cube.indices.begin() + kTopEnd);
        top.material = edgesMaterial(false);
        top.alphaSort = 1;
        others.indices.assign(cube.indices.begin(), cube.indices.begin() + kTopFirst);
        others.indices.insert(others.indices.end(), cube.indices.begin() + kTopEnd, cube.indices.end());
        others.material = edgesMaterial(true);
        others.alphaSort = 1;
        for (std::size_t i = 0; i < 2; ++i) {
            ts2::scene::Material material;
            material.name = kNames[i];
            material.color = kColours[i];
            material.alpha = ts2::scene::AlphaMode::Blend;
            material.unlit = true;
            material.blendWritesDepth = true;
            material.layer = kPreviewLayer;
            scene.materials.push_back(std::move(material));
            ts2::scene::Mesh mesh;
            mesh.name = kNames[i];
            // The box first, then its edges over it.
            auto& fill = mesh.primitives.emplace_back(cube);
            fill.material = static_cast<int>(scene.materials.size()) - 1;
            fill.alphaSort = 0;
            mesh.primitives.push_back(top);
            mesh.primitives.push_back(others);
            // The mouse goes through it.
            mesh.pickRead = true;
            scene.meshes.push_back(std::move(mesh));
            ts2::scene::Instance instance;
            instance.mesh = static_cast<int>(scene.meshes.size()) - 1;
            instance.name = kNames[i];
            instance.part = ts2::scene::Part::Object;
            instance.transform.m.fill(0.0f);
            toolBoxInstances_[i] = scene.instances.size();
            scene.instances.push_back(std::move(instance));
            // The renderer learns of a new instance only through the changed list, even while it is hidden,
            // or every instance made after it is lost.
            changedInstances_.push_back(toolBoxInstances_[i]);
        }
    }
    for (std::size_t i = 0; i < 2; ++i) {
        ts2::scene::Transform place;
        place.m.fill(0.0f);
        if (toolBox_ && toolBox_->placeable == (i == 0)) {
            // The mesh is in the lot frame's order already, the object axes' y first. Its corner bits 1
            // and 2 run along the base's two sides.
            const auto& b = *toolBox_;
            ts2::scene::Transform box;
            box.m = {b.by, b.ay, 0, b.y0, b.bx, b.ax, 0, b.x0, 0, 0, b.z1 - b.z0, b.z0};
            place = lotFrame_ * box;
        }
        auto& instance = scene.instances[toolBoxInstances_[i]];
        if (instance.transform.m != place.m) {
            instance.transform = place;
            instance.level = scene.groundLevel + (toolBox_ ? toolBox_->storey : 1) - 1;
            changedInstances_.push_back(toolBoxInstances_[i]);
        }
    }
}

// The tiles the platform tool lights, in the game's SolidColorMaterial: unlit green or red, over the
// ground or floor they lie on. A tile with a floor is shaped as a floor tile is drawn, and one of bare
// ground as the ground is drawn there, each a little above the floor's height so it shows over both.
void LotLife::placeToolTiles(ts2::scene::Scene& scene) {
    constexpr std::array<std::array<float, 4>, 2> kColours{{{0.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 0.0f, 1.0f}}};
    constexpr std::array<const char*, 2> kNames{"tileShaderMayLevel_0", "tileShaderMayNotLevel_0"};
    if (toolTileMeshes_[0] < 0) {
        for (std::size_t k = 0; k < 2; ++k) {
            ts2::scene::Material material;
            material.name = kNames[k];
            material.color = kColours[k];
            material.alpha = ts2::scene::AlphaMode::Blend;
            material.unlit = true;
            material.overSurface = true;
            scene.materials.push_back(std::move(material));
            ts2::scene::Primitive triangle;
            triangle.material = static_cast<int>(scene.materials.size()) - 1;
            triangle.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
            triangle.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
            triangle.uvs = {0, 0, 0, 0, 0, 0};
            triangle.indices = {0, 1, 2};
            ts2::scene::Mesh mesh;
            mesh.name = kNames[k];
            mesh.primitives.push_back(std::move(triangle));
            mesh.pickRead = true;
            scene.meshes.push_back(std::move(mesh));
            toolTileMeshes_[k] = static_cast<int>(scene.meshes.size()) - 1;
            ts2::scene::Instance instance;
            instance.mesh = toolTileMeshes_[k];
            instance.name = kNames[k];
            instance.part = ts2::scene::Part::Object;
            instance.transform.m.fill(0.0f);
            toolTileInstances_[k] = scene.instances.size();
            scene.instances.push_back(std::move(instance));
            changedInstances_.push_back(toolTileInstances_[k]);
        }
    }
    if (!toolTilesChanged_) {
        return;
    }
    toolTilesChanged_ = false;
    // The ground as drawn: its points, `steps` to a tile, in the lot frame.
    const std::vector<float>* ground = nullptr;
    std::uint32_t steps = 0, columns = 0, rows = 0;
    if (const auto& g = scene.lotGround; g && !g->meshes.empty() && g->meshes.front() >= 0 &&
                                         static_cast<std::size_t>(g->meshes.front()) < scene.meshes.size() && g->steps > 0) {
        const auto& primitives = scene.meshes[static_cast<std::size_t>(g->meshes.front())].primitives;
        if (!primitives.empty() && primitives.front().positions.size() >= static_cast<std::size_t>(g->columns) * g->rows * 3) {
            ground = &primitives.front().positions;
            steps = g->steps;
            columns = g->columns;
            rows = g->rows;
        }
    }
    // The lot frame turned inside out turns the triangles' faces too.
    const bool mirrored = determinant(lotFrame_) < 0;
    // Green and red.
    std::array<ts2::scene::Primitive, 2> lit;
    ts2::scene::Primitive* into = &lit[0];
    const auto triangle = [&](std::array<float, 3> a, std::array<float, 3> b, std::array<float, 3> c) {
        auto& tiles = *into;
        // Its face is the one seen from above.
        const bool upward = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0;
        if (upward == mirrored) {
            std::swap(b, c);
        }
        const auto first = static_cast<std::uint32_t>(tiles.positions.size() / 3);
        for (const auto& p : {a, b, c}) {
            tiles.positions.insert(tiles.positions.end(), p.begin(), p.end());
            tiles.normals.insert(tiles.normals.end(), {0.0f, 0.0f, 1.0f});
            tiles.uvs.insert(tiles.uvs.end(), {0.0f, 0.0f});
        }
        tiles.indices.insert(tiles.indices.end(), {first, first + 1, first + 2});
    };
    // A floor tile: four triangles, each from one edge to the tile's centre, which stands at its
    // corners' average height. The corners round its edge, by ToolTile's corner order, which takes the
    // quarters in their order.
    constexpr std::array<int, 4> kRound{0, 1, 3, 2};
    // The quarter of a tile a point (u, v) inside it lies in, by the floor grid's order.
    const auto quarterAt = [](float u, float v) {
        if (u < v) {
            return u + v < 1 ? 0 : 1;
        }
        return u + v > 1 ? 2 : 3;
    };
    for (const auto& tile : toolTiles_) {
        into = &lit[toolTilesPlaceable_ && !tile.refused ? 0 : 1];
        // The lot frame's x and y are the object axes' y and x.
        const float lx = tile.y, ly = tile.x;
        const auto i0 = static_cast<std::int64_t>(lx) * steps, j0 = static_cast<std::int64_t>(ly) * steps;
        if (tile.bareGround && ground && lx >= 0 && ly >= 0 && i0 + steps < columns && j0 + steps < rows) {
            const auto point = [&](std::int64_t i, std::int64_t j) {
                const auto at = (static_cast<std::size_t>(i) * rows + static_cast<std::size_t>(j)) * 3;
                return std::array<float, 3>{(*ground)[at], (*ground)[at + 1], (*ground)[at + 2] + ts2::scene::kFloorLift};
            };
            // Each cell as the ground's: two triangles meeting on its rising diagonal. Lighting only some
            // quarters, a cell is cut into four from the middle of that diagonal, which keeps every piece
            // on the ground, and each piece goes with the quarter its middle lies in.
            const bool whole = tile.quarters == 0x0F;
            for (std::int64_t i = i0; i < i0 + steps; ++i) {
                for (std::int64_t j = j0; j < j0 + steps; ++j) {
                    if (whole) {
                        triangle(point(i, j), point(i + 1, j), point(i + 1, j + 1));
                        triangle(point(i, j), point(i + 1, j + 1), point(i, j + 1));
                        continue;
                    }
                    const auto a = point(i, j), b = point(i + 1, j), c = point(i + 1, j + 1), d = point(i, j + 1);
                    const std::array<float, 3> mid{(a[0] + c[0]) / 2, (a[1] + c[1]) / 2, (a[2] + c[2]) / 2};
                    const float cu = (static_cast<float>(i - i0) + 0.5f) / static_cast<float>(steps);
                    const float cv = (static_cast<float>(j - j0) + 0.5f) / static_cast<float>(steps);
                    const float edge = 1.0f / (3.0f * static_cast<float>(steps));
                    // Each piece's middle: the cell's middle moved a third of the way to its edge.
                    const std::array<std::array<float, 2>, 4> towards{{{0, -1}, {1, 0}, {0, 1}, {-1, 0}}};
                    const std::array<std::array<std::array<float, 3>, 2>, 4> sides{{{a, b}, {b, c}, {c, d}, {d, a}}};
                    for (std::size_t k = 0; k < 4; ++k) {
                        const int q = quarterAt(cu + towards[k][0] * edge, cv + towards[k][1] * edge);
                        if ((tile.quarters >> q & 1) != 0) {
                            triangle(sides[k][0], sides[k][1], mid);
                        }
                    }
                }
            }
            continue;
        }
        const auto corner = [&](int at) {
            return std::array<float, 3>{lx + static_cast<float>(at >> 1), ly + static_cast<float>(at & 1),
                                        tile.heights[static_cast<std::size_t>(at)] + ts2::scene::kFloorLift};
        };
        const float centre = (tile.heights[0] + tile.heights[1] + tile.heights[2] + tile.heights[3]) / 4 + ts2::scene::kFloorLift;
        for (std::size_t q = 0; q < kRound.size(); ++q) {
            if ((tile.quarters >> q & 1) != 0) {
                triangle(corner(kRound[q]), corner(kRound[(q + 1) % kRound.size()]), {lx + 0.5f, ly + 0.5f, centre});
            }
        }
    }
    for (std::size_t k = 0; k < 2; ++k) {
        const auto& tiles = lit[k];
        const bool shown = !tiles.indices.empty();
        auto& instance = scene.instances[toolTileInstances_[k]];
        if (shown) {
            auto& primitive = scene.meshes[static_cast<std::size_t>(toolTileMeshes_[k])].primitives.front();
            const int material = primitive.material;
            primitive = tiles;
            primitive.material = material;
            changedMeshes_.push_back(static_cast<std::size_t>(toolTileMeshes_[k]));
        }
        ts2::scene::Transform place;
        place.m.fill(0.0f);
        if (shown) {
            place = lotFrame_;
        }
        instance.transform = place;
        instance.level = scene.groundLevel + toolTilesStorey_ - 1;
        changedInstances_.push_back(toolTileInstances_[k]);
    }
}

void LotLife::showElevatorMarkers(std::uint32_t held, bool buying) {
    const auto* o = held != 0 ? lotObject(held) : nullptr;
    const bool shown = o != nullptr && ts2::sim::isElevator(*o);
    const bool stale = std::exchange(elevatorMarkersStale_, false);
    if (shown == elevatorMarkersShown_ && !(shown && stale)) {
        return;
    }
    elevatorMarkersShown_ = shown;
    elevatorMarkers_.clear();
    if (!shown) {
        return;
    }
    const auto unbought = buying ? handGroup(held) : std::vector<std::int16_t>{};
    constexpr float kFixed = 65536.0f, kOverElevator = 3.1f;
    constexpr std::size_t kFacing = 1;
    for (const auto& [tile, opens] : ts2::sim::elevatorTiles(sim_->world())) {
        if (std::find(unbought.begin(), unbought.end(), tile->id) != unbought.end()) {
            continue;
        }
        elevatorMarkers_.push_back({.model = opens ? "elevatorPlacementMarkerDoors" : "elevatorPlacementMarker",
                                .x = static_cast<float>(tile->x) / kFixed,
                                .y = static_cast<float>(tile->y) / kFixed,
                                .storey = tile->tile->level,
                                .lift = kOverElevator,
                                .direction = tile->data[kFacing],
                                .alwaysShown = true,
                                .fullWhite = true});
    }
}

void LotLife::placeToolMarkers(ts2::scene::Scene& scene) {
    std::map<std::string, std::size_t> used;
    std::vector<ToolMarker> markers = toolMarkers_;
    markers.insert(markers.end(), elevatorMarkers_.begin(), elevatorMarkers_.end());
    for (const auto& marker : markers) {
        auto& pool = toolMarkerInstances_[marker.model];
        const std::size_t n = used[marker.model]++;
        if (n >= pool.size()) {
            ts2::scene::Instance instance;
            instance.mesh = objectMaterials_.model(marker.model, {}, scene);
            instance.name = marker.model;
            instance.part = ts2::scene::Part::Object;
            instance.transform.m.fill(0.0f);
            pool.push_back(scene.instances.size());
            scene.instances.push_back(std::move(instance));
        }
        // The lot's x and y are the position's y and x.
        const float z = (scene.floorHeight ? scene.floorHeight(marker.storey, marker.y, marker.x) : 0.0f) + marker.lift;
        const auto place = lotFrame_ * ts2::scene::Transform::at(marker.y, marker.x, z, ts2::sim::compassHeading(marker.direction));
        auto& instance = scene.instances[pool[n]];
        if (instance.transform.m != place.m) {
            instance.transform = place;
            instance.level = marker.alwaysShown ? 0 : scene.groundLevel + marker.storey - 1;
            instance.refusedLook = marker.fullWhite;
            changedInstances_.push_back(pool[n]);
        }
    }
    // Markers no longer asked for are put out of sight.
    for (auto& [model, pool] : toolMarkerInstances_) {
        for (std::size_t n = used[model]; n < pool.size(); ++n) {
            auto& instance = scene.instances[pool[n]];
            if (std::any_of(instance.transform.m.begin(), instance.transform.m.end(), [](float v) { return v != 0.0f; })) {
                instance.transform.m.fill(0.0f);
                changedInstances_.push_back(pool[n]);
            }
        }
    }
}

// A marker stands where each part of the held object does, turned as it is, and markers are drawn
// only while the hand holds something. A clip sliding the object doesn't move them. Often one part
// draws the whole object, so a part without a model of its own gets its marker at its tile's offset
// from the drawn part, at the drawn part's height.
void LotLife::placeHandMarker(ts2::scene::Scene& scene) {
    static constexpr const char* kModels[2] = {"objectPlacementIconGood", "objectPlacementIconBad"};
    struct Held {
        ts2::scene::Transform transform;
        int level = 0;
        int lightSet = -1;
    };
    std::vector<Held> held;
    const auto drawn = [&](std::int16_t part) -> std::optional<Held> {
        for (const auto& p : scene.placedObjects) {
            if (p.object == static_cast<std::uint32_t>(part) && p.instance < scene.instances.size()) {
                const auto& i = scene.instances[p.instance];
                // Where the part stands, not where its clip slides it (a pushed in chair).
                const auto base = clipBases_.find(p.instance);
                return Held{base != clipBases_.end() ? base->second : i.transform, i.level, i.lightSet};
            }
        }
        return std::nullopt;
    };
    const auto group = handMarked_ != 0 ? handGroup(handMarked_) : std::vector<std::int16_t>{};
    const ts2::sim::SimObject* reference = nullptr;
    std::optional<Held> referenceDrawn;
    for (const std::int16_t part : group) {
        if ((referenceDrawn = drawn(part))) {
            reference = sim_->world().find(part);
            break;
        }
    }
    for (const std::int16_t part : group) {
        const auto* o = sim_->world().find(part);
        if (reference == nullptr || o == nullptr || o->x == ts2::sim::kOffLot) {
            continue;
        }
        if (auto own = drawn(part)) {
            held.push_back(*own);
            continue;
        }
        Held at = *referenceDrawn;
        const auto d = sceneDirection(static_cast<float>(o->x - reference->x) / 65536.0f, static_cast<float>(o->y - reference->y) / 65536.0f);
        at.transform.m[3] += d[0];
        at.transform.m[7] += d[1];
        at.transform.m[11] += d[2];
        held.push_back(at);
    }
    for (std::size_t k = 0; k < 2; ++k) {
        const std::size_t shown = (k == 0) == handMarkerGood_ ? held.size() : 0;
        while (handMarkers_[k].size() < shown) {
            ts2::scene::Instance marker;
            marker.mesh = objectMaterials_.model(kModels[k], {}, scene);
            marker.name = kModels[k];
            marker.part = ts2::scene::Part::Object;
            marker.transform.m.fill(0.0f);
            handMarkers_[k].push_back(scene.instances.size());
            scene.instances.push_back(std::move(marker));
        }
        for (std::size_t n = 0; n < handMarkers_[k].size(); ++n) {
            auto& instance = scene.instances[handMarkers_[k][n]];
            ts2::scene::Transform place;
            place.m.fill(0.0f);
            if (n < shown) {
                place = held[n].transform;
            }
            if (instance.transform.m != place.m) {
                instance.transform = place;
                if (n < shown) {
                    instance.level = held[n].level;
                    instance.lightSet = held[n].lightSet;
                }
                changedInstances_.push_back(handMarkers_[k][n]);
            }
        }
    }
}

} // namespace app
