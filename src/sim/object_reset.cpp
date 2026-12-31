#include "sim/object_reset.hpp"

#include "sim/find_location.hpp"
#include "sim/route_destinations.hpp"
#include "sim/snap.hpp"
#include "sim/vm_execution.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <optional>

namespace ts2::sim {

namespace {

// The game's objects have this many data fields. The engine keeps a few more, which a reset leaves.
constexpr std::size_t kGameDataCount = 0x72;
static_assert(kGameDataCount <= kObjectDataCount);

// Object data a reset keeps.
constexpr std::array<std::size_t, 19> kKept = {
    0x01,  // direction
    0x02,  // container
    0x03,  // slot in the container
    0x13,  // multi-tile lead
    0x15, 0x18,
    0x1D,  // room
    0x29, 0x2D, 0x2E, 0x2F, 0x37, 0x43, 0x4F, 0x50, 0x51, 0x69, 0x6A, 0x6B,
};

// Object data a reset sets to a fixed value.
struct Fixed {
    std::size_t field;
    std::int16_t value;
};
constexpr std::array<Fixed, 7> kFixed = {{
    {0x17, 2}, {0x39, 0xFF}, {0x47, 0}, {0x48, 0xFF}, {0x49, 0xFF}, {0x4A, 0xFF}, {0x4B, 0xFF},
}};

// Object data a reset takes from the object's OBJD: {data field, OBJD field}.
struct FromDefinition {
    std::size_t field;
    std::size_t definitionField;
};
constexpr std::array<FromDefinition, 2> kFromDefinition = {{{0x3A, 0x31}, {0x4E, 0x0D}}};
constexpr std::size_t kNicenessField = 0x07, kNicenessDefinitionField = 0x2D;
// ... and, when OBJD field 0x0C is set, these too.
constexpr std::array<FromDefinition, 4> kFromDefinitionIf0C = {{{0x04, 0x06}, {0x05, 0x03}, {0x0D, 0x05}, {0x2A, 0x04}}};

constexpr std::uint16_t kMainFunction = 1;  // OBJf entry
constexpr std::size_t kMainArgs = 4;        // Main starts with four zero arguments

std::int16_t definitionField(const ObjectType& type, std::size_t field) {
    return static_cast<std::int16_t>(type.definition.field(field));
}

// A frame running tree `tree` from the top, or none when the tree can't be found.
std::optional<Frame> startFrame(CodeSource& code, const ObjectType& type, std::uint16_t tree, std::int16_t objectId) {
    const std::uint32_t group = tree < 0x1000   ? kGlobalGroup
                                : tree < 0x2000 ? type.group
                                                : code.semiGlobalGroup(type.group);
    auto behavior = code.behavior(group, tree);
    if (!behavior) {
        return std::nullopt;
    }
    Frame f;
    f.group = group;
    f.codeOwner = type.group;
    f.instance = tree;
    f.params.assign(std::max<std::size_t>(kMainArgs, behavior->argCount), 0);
    f.locals.assign(behavior->localCount, 0);
    f.runningOnId = objectId;
    f.code = std::move(behavior);
    return f;
}

} // namespace

void restartMain(SimObject& object, const ObjectType& type, CodeSource& code) {
    object.thread.frames.clear();
    object.runDepths.clear();
    object.thread.pendingResult.reset();
    object.thread.sleepTicks = 0;
    object.thread.stackObjectId = 0;
    const auto* functions = code.objectFunctions(type);
    if (functions != nullptr && kMainFunction < functions->size() && (*functions)[kMainFunction].action != 0) {
        if (auto frame = startFrame(code, type, (*functions)[kMainFunction].action, object.id)) {
            object.thread.frames.push_back(std::move(*frame));
        }
    }
}

void resetObject(SimObject& object, const ObjectType& type, CodeSource& code) {
    const auto saved = object.data;
    std::fill_n(object.data.begin(), kGameDataCount, std::int16_t{0});
    for (const std::size_t field : kKept) {
        object.data[field] = saved[field];
    }
    object.data[kObjectIdField] = object.id;
    for (const auto& f : kFixed) {
        object.data[f.field] = f.value;
    }
    for (const auto& f : kFromDefinition) {
        object.data[f.field] = definitionField(type, f.definitionField);
    }
    // A multi-tile object's parts take their niceness from the object's master type.
    const ObjectType* master = isMultiTilePart(type) ? code.multiTileMaster(type) : nullptr;
    object.data[kNicenessField] = definitionField(master ? *master : type, kNicenessDefinitionField);
    if (type.definition.field(0x0C) != 0) {
        for (const auto& f : kFromDefinitionIf0C) {
            object.data[f.field] = definitionField(type, f.definitionField);
        }
    }
    // The temps and the token reference go, the token itself stays.
    object.thread.temps.fill(0);
    object.tokenSource = {};

    restartMain(object, type, code);
    notePausedRun(object);
}

void changeSavedEffects(SimObject& object, const EffectCommand& command) {
    constexpr int kEveryKind = 0;
    using Do = EffectCommand::Do;
    if (command.what == Do::StopAll) {
        std::erase_if(object.savedEffects, [&](const SimObject::SavedEffect& e) {
            return e.keep == 0 && (command.kind == kEveryKind || e.kind == command.kind);
        });
        return;
    }
    // One with a picture is a balloon, which a script shows again once the lot runs.
    if (command.what == Do::StartOnce || command.what == Do::SetState || command.queued || !command.picture.empty() || command.pictureNumber || command.pictureWant) {
        return;
    }
    std::erase_if(object.savedEffects, [&](const SimObject::SavedEffect& e) {
        return e.name == command.name && e.bone == command.bone && e.number == command.number;
    });
    if (command.what == Do::Start) {
        object.savedEffects.push_back({command.name, command.bone, command.number, static_cast<std::uint8_t>(command.kind), std::uint8_t{command.keep}});
    }
}

void notePausedRun(SimObject& object) {
    constexpr std::size_t kRunsWhilePausedField = 0x3C;
    object.runsWhilePaused = object.data[kRunsWhilePausedField] != 0;
}

bool onLotTile(const World& world, const SimObject& sim) {
    const std::int32_t x = sim.x >> 16, y = sim.y >> 16;
    const RoomMap& rooms = world.rooms();
    const bool sized = rooms.positionWidth() > 0 && rooms.positionHeight() > 0;
    return x >= 0 && y >= 0 && (!sized || (x < rooms.positionWidth() && y < rooms.positionHeight()));
}

namespace {

constexpr std::size_t kSittingPersonData = 0x00;

// A Sim that must face the slot's way (data 0x2A bit 0x8) stays only when it does.
bool fitsSlot(const World& world, const SimObject& sim, SimObject& container, std::int16_t slot, CodeSource& code, const SlotRefuser& refuses) {
    constexpr std::size_t kDirectionField = 1, kPlacementFlagsField = 0x2A;
    constexpr std::int16_t kFacesSlotWay = 8;
    if (containerSlotRefusal(world, code.objectType(container.definition.guid()), sim, container, slot) ||
        (refuses && refuses(container, sim, slot))) {
        return false;
    }
    return (sim.data[kPlacementFlagsField] & kFacesSlotWay) == 0 ||
           sim.data[kDirectionField] == (containerSlotFacing(world, code, container, slot) & 7);
}

SnapTarget lotMiddle(const World& world, const SimObject& sim) {
    constexpr std::int32_t kTile = 0x10000;
    const RoomMap& rooms = world.rooms();
    return {rooms.positionWidth() / 2 * kTile + kTile / 2, rooms.positionHeight() / 2 * kTile + kTile / 2, sim.level, std::nullopt};
}

} // namespace

void placeAfterReset(World& world, SimObject& sim, CodeSource& code, SimRandom& rng, const SlotRefuser& refuses) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3, kDirectionField = 1;
    if (sim.removed) {
        return;
    }
    const bool stands = sim.personData[kSittingPersonData] == 0 && sim.personData[kSwimmingPersonData] == 0;
    SimObject* container = sim.data[kContainerField] > 0 ? world.find(sim.data[kContainerField]) : nullptr;
    if (stands && container != nullptr && fitsSlot(world, sim, *container, sim.data[kSlotField], code, refuses)) {
        return;
    }
    const bool onLot = onLotTile(world, sim);
    if (!onLot && (world.rooms().positionWidth() <= 0 || world.rooms().positionHeight() <= 0)) {
        return;  // the lot's size isn't known, so neither is its middle
    }
    takeOutOfSlot(world, sim);
    if (stands && onLot && container == nullptr &&
        !placementCode(world, sim, SnapTarget{sim.x, sim.y, sim.level, sim.data[kDirectionField]}, true)) {
        return;
    }
    const SnapTarget here = onLot ? SnapTarget{sim.x, sim.y, sim.level, std::nullopt} : lotMiddle(world, sim);
    LocationSearch search;
    search.startX = here.x;
    search.startY = here.y;
    search.level = sim.level;
    search.preferEmpty = false;
    std::optional<FoundLocation> found = findLocation(world, sim, search, rng);
    if (!found) {
        search.sameRoom = false;
        found = findLocation(world, sim, search, rng);
    }
    snapTo(world, sim, found ? SnapTarget{found->x, found->y, sim.level, std::nullopt} : here);
}

namespace {

// Takes off the walk sets a reset ends. It goes by the container the Sim was in as the reset began.
void resetWalkSets(SimObject& sim) {
    constexpr std::size_t kContainerField = 2;
    const bool inContainer = sim.data[kContainerField] > 0;
    std::erase_if(sim.walkSets, [&](const PushedWalkSet& set) { return !inContainer || !set.staysInContainer; });
    sim.forgetRemovedWalkEntry();
}

} // namespace

void resetSim(World& world, SimObject& sim, const ObjectType& type, CodeSource& code, SimRandom& rng, const SlotRefuser& refuses) {
    constexpr std::size_t kResetClearedField = 0x22;
    constexpr std::size_t kSocialMenuObjectPersonData = 0x3B;
    constexpr std::size_t kCurrentOutfitPersonData = 0x08;
    constexpr std::size_t kSquarePersonData = 0x49;  // how far the Sim's square grows
    resetWalkSets(sim);
    placeAfterReset(world, sim, code, rng, refuses);
    ++sim.simResets;
    sim.queue.clear();
    sim.actionString.clear();
    sim.actionIconGuid = 0;
    sim.actionIconIndex = 0;
    sim.actionIconObject = 0;
    sim.leaveInteraction();
    sim.running.reset();
    sim.runningSub.reset();
    sim.animation.reset();
    sim.resumedClip.reset();
    sim.ending.reset();
    sim.overlays.clear();
    // A primitive may still be working on the route, which then goes once it returns.
    if (sim.thread.routeEnd == ThreadState::RouteEnd::None) {
        sim.turning.reset();
        dropEyeAttractors(world, sim);
        sim.walking.reset();
        sim.personData[vm_detail::kOnRoutePersonData] = 0;
        sim.postRoute.reset();
    }
    sim.walkTail.reset();
    sim.reaching.reset();
    sim.leftReaches.clear();
    sim.data[kResetClearedField] = 0;
    for (const std::size_t index : {kSittingPersonData, kSocialMenuObjectPersonData}) {
        if (index < sim.personData.size()) {
            sim.personData[index] = 0;
        }
    }
    // The clothes stay on. A dresser's script can have set the next outfit before changing them.
    sim.personData[kCurrentOutfitPersonData] = sim.wornOutfit.value_or(0);
    // The reset makes an empty interaction current, so the current object (person data 0x50) is 0, and
    // with nothing running or queued the sub-queue's person data (0x66, 0x67 and the rest) are 0 too.
    // Kept, they would name an object that is gone, and later one that takes its id. Its number is -1
    // and its priority 0, so the next order starts whatever the priority of the one the reset ended.
    sim.personData[vm_detail::kCurrentObjectPersonData] = 0;
    sim.personData[vm_detail::kCurrentIndexPersonData] = -1;
    vm_detail::notePriority(sim, nullptr);
    for (const std::size_t index : {vm_detail::kCurrentJoinablePersonData, vm_detail::kHoldInterruptsPersonData,
                                    vm_detail::kLinkedDeletedPersonData, kSquarePersonData}) {
        sim.personData[index] = 0;
    }
    vm_detail::noteSubQueue(sim);
    restartMain(sim, type, code);
    notePausedRun(sim);
}

bool isMultiTilePart(const ObjectType& type) {
    return type.definition.field(objd::field::kMultiTileMasterId) != 0;
}

void finishSingleTileReset(SimObject& object, const ObjectType& type) {
    // Two placement fields come from the OBJD when it sets either.
    if (type.definition.field(0x6A) != 0 || type.definition.field(0x6B) != 0) {
        object.data[0x2A] = definitionField(type, 0x6A);
        object.data[0x52] = definitionField(type, 0x6B);
    }
    notePausedRun(object);
}

void SimObject::loseClip(std::optional<PlayingAnimation>& clip) {
    constexpr std::size_t kMostGoneClips = 4;
    if (clip && !isPerson()) {
        std::erase_if(goneClips, [&](const PlayingAnimation& c) { return c.name == clip->name && c.flipped == clip->flipped; });
        if (goneClips.size() >= kMostGoneClips) {
            goneClips.erase(goneClips.begin());
        }
        goneClips.push_back(std::move(*clip));
    }
    clip.reset();
}

} // namespace ts2::sim
