#include "diag/log.hpp"
#include "content/turn_ons.hpp"
#include "sim/food_contest.hpp"
#include "sim/lifetime_benefits.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/lot_value.hpp"
#include "sim/lot_world.hpp"
#include "sim/own_texts.hpp"
#include "sim/recolour_rows.hpp"
#include "sim/shop_prices.hpp"
#include "sim/sim_kinds.hpp"
#include "sim/simulator_ids.hpp"
#include "sim/social_bias.hpp"
#include "sim/sound_words.hpp"
#include "sim/synth_songs.hpp"
#include "sim/tile_objects.hpp"
#include "sim/vm_execution.hpp"

#include <array>
#include <bit>
#include <format>
#include <ranges>
#include <utility>

namespace ts2::sim::vm_detail {

std::int32_t Execution::sleepTicks(const bhav::Instruction& in, Frame& f) {
    const auto param = static_cast<std::uint16_t>(in.operands[0] | in.operands[1] << 8);
    return slotAt(f.params, param, "param");
}

void Execution::noteAwake(Frame& f) {
    if (!f.code || f.pc >= f.code->instructions.size() || f.code->instructions[f.pc].opcode != kSleepOpcode) {
        return;
    }
    const auto& o = f.code->instructions[f.pc].operands;
    const auto param = static_cast<std::size_t>(o[0] | o[1] << 8);
    if (param < f.params.size()) {
        f.params[param] = 0;
    }
}

// Operands:
//   bytes 0-1  who (0 = me, 1 = stack object, 2 = nobody)
//   byte 2     bit 0 return immediately, bit 1 clear = clean up all (see takeAway)
// A few object types can't be removed. Others leave the lot at once (see takeAway) and are deleted at
// the end of the tick, a multi-tile part taking its whole object. One already going, or held by
// something that is, goes as it was going to. Removing me without "return immediately" ends my run.
bool Execution::removeObject(const bhav::Instruction& in) {
    const auto& o = in.operands;
    const auto who = static_cast<std::int16_t>(o[0] | o[1] << 8);
    if (who < 0 || who > 2) {
        throw Stop{Outcome::Error, "illegal owner field in data reference", std::to_string(who)};
    }
    const std::int16_t id = who == 0 ? me().id : who == 1 ? stackObject() : 0;
    SimObject* object = world().findIncludingRemoved(id);
    if (object == nullptr) {
        return false;
    }
    const std::uint32_t guid = object->definition.guid();
    if (std::find(std::begin(kProtectedGuids), std::end(kProtectedGuids), guid) !=
        std::end(kProtectedGuids)) {
        return false;
    }
    const bool meWasRemoved = me_->removed;
    if (!object->removed && !object->removing && !leavesWithContainer(*object)) {
        takeAway(*object, (o[2] & kRemoveSparesOthers) == 0);
    }
    // Only this way of deleting a Sim keeps what it gained.
    if (const SimObject* gone = world().findIncludingRemoved(id); gone != nullptr && gone->isPerson()) {
        giveToNeighbor(world(), *gone);
    }
    // Another part of my multi-tile object removes me with it.
    const bool removesMe = object == me_ || (!meWasRemoved && me_->removed);
    if (removesMe && (o[2] & kRemoveReturnImmediately) == 0) {
        throw Stop{Outcome::MeRemoved, "", ""};
    }
    return true;
}

// Whether something that is being deleted holds the object, however deep. It is then deleted with it
// (see removeSlotContents). Never for a Sim.
bool Execution::leavesWithContainer(const SimObject& object) const {
    constexpr std::size_t kContainerField = 2;
    constexpr int kChainLimit = 16;  // a broken save can make a loop
    if (object.isPerson()) {
        return false;
    }
    const SimObject* holder = &object;
    for (int depth = 0; depth < kChainLimit && holder->data[kContainerField] > 0; ++depth) {
        holder = world_->findIncludingRemoved(holder->data[kContainerField]);
        if (holder == nullptr) {
            return false;
        }
        // One kept until the lot unloads, as in an inventory, doesn't take its contents with it.
        if (holder->removing || (holder->removed && !holder->keptUntilUnload)) {
            return true;
        }
    }
    return false;
}

// Before a Sim is deleted, what it holds runs its Cleanup (OBJf entry 3), then what it is in or on,
// unless that is a vehicle.
void Execution::cleanUpAroundSim(SimObject& sim) {
    constexpr std::uint16_t kCleanup = 3, kVehicleType = 0x0D, kOtherVehicleType = 0x12;
    constexpr std::size_t kContainerField = 2;
    const std::vector<std::int16_t> held(sim.slots);
    for (const std::int16_t id : held) {
        if (SimObject* object = world().find(id)) {
            runObjectFunction(*object, kCleanup);
        }
    }
    SimObject* container = world().find(sim.data[kContainerField]);
    if (container == nullptr || container->removing) {
        return;
    }
    const std::uint16_t type = container->definition.field(objd::field::kType);
    if (type != kVehicleType && type != kOtherVehicleType) {
        runObjectFunction(*container, kCleanup);
    }
}

// Takes an object out of its container's slot and off the lot at once, so a Sim can take the next
// thing into the hand it emptied, and marks it for deletion. It runs Placement and Pickup as it goes
// (see leaveSpot). A multi-tile object goes whole: every part runs Pickup, then all of them leave.
// Sims in the middle of using it are reset, and with `cleanUpAll` so is all else they are using.
void Execution::takeAway(SimObject& object, bool cleanUpAll) {
    constexpr std::uint16_t kPickup = 10;  // OBJf entry
    SimObject* whole = &object;
    const bool isPart = object.definition.field(objd::field::kMultiTileMasterId) != 0;
    if (isPart && object.data[kLeadTileField] > 0) {
        if (SimObject* lead = world().find(object.data[kLeadTileField])) {
            whole = lead;
        }
    }
    if (whole->removing) {
        return;
    }
    struct Removing {
        SimObject& object;
        explicit Removing(SimObject& o) : object(o) { object.removing = true; }
        ~Removing() { object.removing = false; }
    } removing(*whole);
    if (whole->isPerson()) {
        cleanUpAroundSim(*whole);
    }
    if (isPart) {
        const std::vector<std::int16_t> parts = objectAndParts(world(), *whole);
        for (const std::int16_t id : parts) {
            if (SimObject* part = world().find(id)) {
                runObjectFunction(*part, kPickup);
            }
        }
        for (const std::int16_t id : parts) {
            if (SimObject* part = world().find(id)) {
                takeOutOfWorld(*part);
            }
        }
    } else {
        leaveSpot(*whole, true);
        takeOutOfWorld(*whole);
    }
    whole->sparesOthersInUse = !cleanUpAll;
    world().remove(*whole);
}

// Operands:
//   byte 1     flags: 0x01 fade time from Temp 1, 0x02 intensity from Temp 0
//   bytes 2-4  the object (owner, data)
//   bytes 5-6  fade time in ticks (0..300, else 10)
//   byte 7     intensity in percent (0..100, else 50)
//   byte 8     the light: 0xFF all, else an entry of the stack object's light name table
// Sets the strength of all the object's lights. The game ignores the light named and the fade time.
bool Execution::changeLight(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::int16_t id = read(o[2], static_cast<std::uint16_t>(o[3] | o[4] << 8), f);
    // An object being deleted is still there until the tick ends.
    SimObject* target = world().findIncludingRemoved(id);
    if (target == nullptr) {
        throw Stop{Outcome::Error, "object not found for Change Light", std::to_string(id)};
    }
    int percent = (o[1] & 0x02) ? thread_.temps[0] : o[7];
    if (percent > 100 || percent < 0) {
        percent = 50;
    }
    if (o[8] != 0xFF) {
        // The light names come from the stack object's table, so a Sim lighting a cake's candles
        // reads the cake's.
        const SimObject* named = world().findIncludingRemoved(stackObject());
        if (named == nullptr) {
            throw Stop{Outcome::Error, "Change Light needs a stack object to name its light", std::to_string(stackObject())};
        }
        const auto name = code_.dataName(named->group, kLightNameTable, o[8]);
        if (!name || name->empty()) {
            throw Stop{Outcome::Error, "Missing Light Name", std::to_string(o[8])};
        }
    }
    target->lightStrength = static_cast<float>(percent * 0.01);
    return true;
}

// Operands:
//   bytes 0-1   material: entry of string table 0x88 (or my temp 0, flag 0x10)
//   byte 2      flags (kMeshGroupFromSource ... kMeshGroupSemiGlobal)
//   bytes 3-4   mesh group: entry of string table 0x87 (or my temp 1, flag 0x20, -1 = whole model)
//   byte 5, 6-7 the object to change
//   byte 8, 9-10 the source object whose tables flags 0x01 and 0x08 read, else the tree owner's (an
//               own material is looked up in the recolor first, see materialNames)
//   byte 13     0x01 a TV channel: the object is tuned to the station the material names (see
//               TvLinks). Without it the object leaves its station.
//               0x02 a picture the player takes, its material a copy of the first entry of the source
//               object's string table 0x88. The viewfinder's frame is that of temp 2 (1 tall, 2
//               square, 3 wide, else tall). Then temp 2 is 1 and temps 4 and 5 hold the low and high
//               half of the picture's number, or temp 2 is 0 and nothing changes when the player
//               gives up.
//               0x08 the picture whose number temps 4 and 5 hold.
//               0x04 the portrait of the neighbor in temp 0, or of the GUID in temps 0 and 1 when temp
//               1 isn't 0 (an object's gives its catalog picture). With temp 2 of 1 the Sim is drawn
//               anew in a hate letter's pose. Temps 2, 4 and 5 are set as with 0x02. Without a picture
//               nothing changes.
//               0x10 a photo booth's four pictures in one, of the Sims in temps 2 and 3 in the mood of
//               temp 0 (0 normal, 1 romantic, 2 goofy, else no picture). Temps 2, 4 and 5 are set as
//               with 0x02. Temp 1, 0 in the game's scripts, changes nothing in the picture.
//               0x20 a picture the player takes as with 0x02, kept as a photo file of the household.
//               Temp 2 is 1 or 0 then and no material changes.
//               Temp 3's camera effects with 0x02 and 0x20 are not done yet.
// A missing or empty mesh group name means the whole model. Always true.
std::optional<bool> Execution::changeMaterial(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto picture = static_cast<std::uint8_t>(o[13] & ~kMaterialIsTvChannel);
    if (picture != 0 && picture != kMaterialSnapshot && picture != kMaterialPortrait && picture != kMaterialPainting &&
        picture != kMaterialBooth && picture != kMaterialFile) {
        throw Stop{Outcome::Unsupported, "Change Material mode " + hex(o[13], 2) + " not implemented", ""};
    }
    const std::uint8_t flags = o[2];
    SimObject* target = world().findIncludingRemoved(read(o[5], static_cast<std::uint16_t>(o[6] | o[7] << 8), f));
    if (target == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", "Change Material"};
    }
    if (picture == kMaterialFile) {
        return takeSnapshot({}, f) ? std::optional<bool>(true) : std::nullopt;
    }
    auto sourceGroup = [&](bool fromSource) {
        if (!fromSource) {
            return ownTexts(f);
        }
        const SimObject* source = world().findIncludingRemoved(read(o[8], static_cast<std::uint16_t>(o[9] | o[10] << 8), f));
        if (source == nullptr) {
            throw Stop{Outcome::Error, "could not find object reference", "Change Material source"};
        }
        return code_.ownCodeGroup(source->group);
    };
    // Global, semi-global (none when the object has no semi-global code) or the object's own table.
    auto name = [&](std::uint32_t group, bool global, bool semiGlobal, std::uint16_t table, std::size_t index) {
        if (global) {
            group = kGlobalGroup;
        } else if (semiGlobal) {
            const std::uint32_t semi = code_.semiGlobalGroup(group);
            if (semi == group) {
                return std::string();
            }
            group = semi;
        }
        return code_.dataName(group, table, index).value_or(std::string());
    };

    const std::size_t materialIndex = (flags & kMaterialIndexInTemp0) ? static_cast<std::uint16_t>(thread_.temps[0])
                                                                      : static_cast<std::size_t>(o[0] | o[1] << 8);
    std::string material;
    const auto pictureNumber = [&] { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[5])) << 16 | static_cast<std::uint16_t>(thread_.temps[4]); };
    const bool made = picture == kMaterialSnapshot || picture == kMaterialPortrait || picture == kMaterialBooth;
    const std::string base = made ? name(sourceGroup(true), false, false, kMaterialNameTable, 0) : std::string();
    if (picture == kMaterialSnapshot) {
        if (base.empty()) {
            throw Stop{Outcome::Error, "Missing Material / Mesh Group Name", "0"};
        }
        const auto taken = takeSnapshot(base, f);
        if (!taken || !*taken) {
            return taken ? std::optional<bool>(true) : std::nullopt;
        }
    } else if (picture == kMaterialPortrait) {
        const std::uint32_t of = f.dialogOpen ? 0 : portraitWanted();
        const auto taken = f.dialogOpen || of != 0 ? takePicture({.asker = me().id, .material = base, .portraitOf = of, .hateLetter = thread_.temps[2] == 1}, f)
                                   : std::optional<bool>(false);
        if (!taken || !*taken) {
            return taken ? std::optional<bool>(true) : std::nullopt;
        }
    } else if (picture == kMaterialBooth) {
        const auto& temps = thread_.temps;
        const bool known = temps[0] >= 0 && temps[0] <= 2;
        const auto taken = f.dialogOpen || known ? takePicture({.asker = me().id, .material = base,
                                                                .booth = World::SnapshotRequest::Booth{temps[0], {temps[2], temps[3]}}}, f)
                                                 : std::optional<bool>(false);
        if (!taken || !*taken) {
            return taken ? std::optional<bool>(true) : std::nullopt;
        }
    }
    if (picture != 0) {
        material = content::lotPictureMaterial(content::paintingName(pictureNumber()));
    } else if (!(flags & (kMaterialGlobal | kMaterialSemiGlobal))) {
        const SimObject* recolored = (flags & kMaterialFromSource)
                                         ? world().findIncludingRemoved(read(o[8], static_cast<std::uint16_t>(o[9] | o[10] << 8), f))
                                         : target;
        if (recolored != nullptr && materialIndex + 1 < recolored->materialNames.size()) {
            material = recolored->materialNames[materialIndex + 1];
        }
    }
    if (material.empty()) {
        material = name(sourceGroup(flags & kMaterialFromSource), flags & kMaterialGlobal, flags & kMaterialSemiGlobal,
                        kMaterialNameTable, materialIndex);
    }
    if (material.empty()) {
        throw Stop{Outcome::Error, "Missing Material / Mesh Group Name", std::to_string(materialIndex)};
    }
    const std::uint32_t meshGroupOwner = sourceGroup(flags & kMeshGroupFromSource);
    const int meshGroupIndex = (flags & kMeshGroupIndexInTemp1) ? thread_.temps[1] : (o[3] | o[4] << 8);
    const std::string meshGroup = meshGroupIndex < 0 ? std::string()
                                                     : name(meshGroupOwner, flags & kMeshGroupGlobal, flags & kMeshGroupSemiGlobal,
                                                            kMeshGroupNameTable, static_cast<std::size_t>(meshGroupIndex));
    if (o[13] & kMaterialIsTvChannel) {
        world().tvLinks().tune(*target, material);
    } else {
        world().tvLinks().leave(*target);
    }
    setMaterial(*target, {meshGroup, material});
    return true;
}

// Whether the player took the picture, once the viewfinder has closed. Without a base material the
// picture is kept as a file.
std::optional<bool> Execution::takeSnapshot(const std::string& base, Frame& f) {
    using Frames = World::SnapshotRequest::Frame;
    auto& temps = thread_.temps;
    constexpr std::int16_t kSketch = 0x10;
    const auto taken = takePicture({me().id, temps[2] == 2 ? Frames::Square : temps[2] == 3 ? Frames::Wide : Frames::Tall, base, base.empty(),
                                    (temps[3] & kSketch) != 0}, f);
    if (taken && !*taken) {
        temps[2] = 0;
    }
    return taken;
}

// The GUID whose portrait a Change Material shows: the neighbor's in temp 0, or the one temps 0 and
// 1 hold when temp 1 isn't 0. Nothing (0) for one that isn't known here. Another object's has to be
// on the lot.
std::uint32_t Execution::portraitWanted() {
    const auto& temps = thread_.temps;
    const std::uint32_t guid = temps[1] == 0 ? world().neighborGuid(temps[0]).value_or(0)
                                             : static_cast<std::uint32_t>(static_cast<std::uint16_t>(temps[1])) << 16 | static_cast<std::uint16_t>(temps[0]);
    const bool neighbor = guid != 0 && world().neighborIdWithGuid(guid) != 0;
    return neighbor || (guid != 0 && world().firstWithGuid(guid, false) != 0) ? guid : 0;
}

// Asks for the picture and waits. Its number goes in temps 4 and 5, and temp 2 becomes 1. False without one.
std::optional<bool> Execution::takePicture(World::SnapshotRequest request, Frame& f) {
    auto& temps = thread_.temps;
    if (!f.dialogOpen) {
        if (!world().asksSnapshot()) {
            return false;
        }
        world().askSnapshot(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    auto answer = world().takeSnapshotAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    temps[2] = 1;
    if ((*answer)->picture.name.empty()) {
        return true;
    }
    temps[4] = static_cast<std::int16_t>((*answer)->number & 0xFFFF);
    temps[5] = static_cast<std::int16_t>((*answer)->number >> 16);
    world().addLotPicture(std::move((*answer)->picture));
    return true;
}

// Operands:
//   bytes 0-1   sound: entry of string table 0x4132, of my tree's own code (0-9999), the global
//               code (10000-19999) or the semi-global code (20000 and up). Negative: the table is
//               that of -id, the entry the variable in bytes 6, 7-8. An FWAV with the entry's number
//               names the sound when the table has no such entry
//   byte 4      flags: 0x02 the stack object is the source (unless the byte is 0xFF), 0x40 stop
// Muted objects make no sound (see soundMuted). Always true.
bool Execution::soundEvent(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto id = static_cast<std::int16_t>(o[0] | o[1] << 8);
    const int base = std::abs(static_cast<int>(id));
    const std::uint32_t group = base >= 20000 ? code_.semiGlobalGroup(f.codeOwner) : base >= 10000 ? kGlobalGroup : ownTexts(f);
    const int index = id < 0 ? read(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), f)
                             : base - (base >= 20000 ? 20000 : base >= 10000 ? 10000 : 0);
    const auto& events = world().soundEvents();
    if (!events || index < 0) {
        return true;
    }
    auto name = code_.dataName(group, kSoundNameTable, static_cast<std::size_t>(index));
    if (!name) {
        name = code_.soundFile(group, static_cast<std::uint16_t>(index));
    }
    if (!name || name->empty()) {
        return true;
    }
    std::int16_t source = (o[4] & kSoundFromStackObject) && o[4] != 0xFF ? stackObject() : me().id;
    if (source == 0) {
        source = me().id;
    }
    if (const SimObject* object = world().find(source)) {
        if (soundMuted(*object, *name)) {
            return true;
        }
    }
    events({*name, source, (o[4] & kSoundStop) != 0});
    return true;
}

// Effect Stop/Start: starts or stops visual effects on an object. True unless an error. Operands:
//   byte 0       mode: 0 start, 1 start hard, 2 stop, 3 stop hard, 4 stop all of the primitive's, 5 forget kind 7,
//                6 play once, 7 list, 8 forget the primitive's, 9 forget all, 10-13 set state 0-3, 14 stop all,
//                15 start, kept from stops of all
//   byte 1, 2-3  the object (owner, data)
//   bytes 4-5    the effect's entry of string table 0x8F, -1 for none
//   byte 6       slot
//   byte 9       which slots: 0 target, 1 routing, 2 container, others none. A slot's bone places the effect
//   bytes 10-11  flags: 0x1 global names, 0x2 semi-global names, 0x8 the entry is temp 0, 0x40 temp 1 is its number.
//                With a start, 0x80 waits its turn in the object's queue: temp 2 its priority, temp 3 how many ticks
//                it may wait.
//                After a start, one picture, the first of these that is set:
//                0x1000 the score in temp 6 as text.
//                0x4 an object's thumbnail: the object in bytes 12-14, or with 0x400 the GUID in temps 4 and 5, or
//                with 0x100 the GUID of my token. A Sim's type shows its portrait. 0x200 shows a memory's own
//                picture. 0x800 takes the thumbnail's image from temp 6, not the type's model number.
//                0x20 a texture (byte 15) and an atlas frame (bytes 12-14).
//                0x10 the portrait of the neighbor in bytes 12-14.
//                0x2000 a want of the Sim in bytes 12-14: its fears when temp 4 isn't 0, temp 5 which.
//   byte 12, 13-14  the atlas frame, object or neighbor (owner, data)
//   byte 15      the texture's entry of string table 0x95: the object's own, its semi-global's or the global one
// A multi-tile part plays on the lead object's node, with its own slots' bones. Modes 10 to 13 switch all
// of the object's effects to state 0 to 3 of their state lists. Mode 7 is not done yet.
bool Execution::effectStopStart(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint16_t kEffectNames = 0x8F, kEffectTextures = 0x95;
    constexpr std::uint16_t kFlagObjectPicture = 0x4, kFlagNeighborPicture = 0x10, kFlagTextureAndFrame = 0x20, kFlagToken = 0x100, kFlagMemoryPicture = 0x200,
                            kFlagGuidInTemps = 0x400, kFlagImageInTemp = 0x800, kFlagText = 0x1000, kFlagWant = 0x2000;
    constexpr std::size_t kModelNumberLow = 0x48, kModelNumberHigh = 0x49;
    constexpr std::uint16_t kAnotherPersonType = 0x11;
    constexpr std::uint16_t kFlagGlobal = 0x1, kFlagSemiGlobal = 0x2, kFlagIndexInTemp = 0x8, kFlagNumberInTemp = 0x40, kFlagQueue = 0x80;
    constexpr std::size_t kLeadField = 0x0A;  // OBJD: which part of a bigger object this type is
    constexpr std::uint32_t kSlotNamesBone = 0x20000;
    constexpr int kStart = 0, kStartHard = 1, kStop = 2, kStopHard = 3, kStopPrimitive = 4, kForgetOther = 5, kOnce = 6, kList = 7, kForgetPrimitive = 8, kForgetAll = 9,
                  kStateFirst = 10, kStateLast = 13, kStopEvery = 14, kStartKept = 15;
    const auto& o = in.operands;
    const int mode = o[0];
    const std::int16_t objectId = read(o[1], static_cast<std::uint16_t>(o[2] | o[3] << 8), f);
    const SimObject* object = world().findIncludingRemoved(objectId);
    if (object == nullptr) {
        throw Stop{Outcome::Error, "effect's object does not exist", std::to_string(objectId)};
    }
    const std::uint16_t flags = static_cast<std::uint16_t>(o[10] | o[11] << 8);
    int index = (flags & kFlagIndexInTemp) ? thread_.temps[0] : static_cast<std::int16_t>(o[4] | o[5] << 8);
    const bool setsState = mode >= kStateFirst && mode <= kStateLast;
    std::string name;
    if (index != -1 && !setsState) {
        const std::uint32_t group = (flags & kFlagGlobal) ? kGlobalGroup : (flags & kFlagSemiGlobal) ? code_.semiGlobalGroup(f.codeOwner) : ownTexts(f);
        name = group != 0 && index >= 0 ? code_.dataName(group, kEffectNames, static_cast<std::size_t>(index)).value_or(std::string()) : std::string();
        if (name.empty()) {
            throw Stop{Outcome::Error, "effect name is missing", std::to_string(index)};
        }
    }
    std::int16_t nodeOwner = objectId;
    if (object->definition.field(kLeadField) != 0) {
        const auto lead = static_cast<std::int16_t>(object->data[kLeadTileField]);
        if (world().find(lead) != nullptr) {
            nodeOwner = lead;
        }
    }
    std::string bone;
    if (mode == kStart || mode == kStartHard || mode == kStop || mode == kStopHard || mode == kOnce || mode == kList || mode == kStartKept) {
        const std::uint8_t slotKind = o[9];
        if (slotKind <= 2) {
            const ObjectType* type = code_.objectType(object->definition.guid());
            const std::vector<slot::Entry>* slots = nullptr;
            if (type != nullptr) {
                slots = slotKind == 0 ? &type->targetSlots : slotKind == 1 ? &type->routingSlots : &type->containerSlotEntries;
            }
            if (slots == nullptr || o[6] >= slots->size()) {
                throw Stop{Outcome::Error, "effect's slot does not exist", std::to_string(o[6])};
            }
            const slot::Entry& entry = (*slots)[o[6]];
            if ((entry.objectFlags & kSlotNamesBone) && entry.bone >= 0) {
                bone = slotBoneNames(code_, *type, entry.bone).value_or(std::string());
            }
        }
    }
    // A Sim's balloons come out of this slot. With showHeadlines off they are left out.
    constexpr std::uint8_t kContainer = 2, kBalloonSlot = 4;
    if (!world().showsHeadlines() && object->definition.field(objd::field::kType) == kPersonType && o[9] == kContainer && o[6] == kBalloonSlot) {
        return true;
    }
    // Off the lot only mode 15 starts an effect.
    if ((mode == kStart || mode == kStartHard || mode == kOnce) && index != -1 && !onLotForAutonomy(world(), *object)) {
        return true;
    }
    const bool stopsAll = mode == kStopPrimitive || mode == kForgetOther || mode == kForgetPrimitive || mode == kForgetAll || mode == kStopEvery;
    if (index == -1 && !stopsAll && mode <= kStartKept && !setsState) {
        throw Stop{Outcome::Error, "effect name is missing", "-1"};
    }
    const auto& commands = world().effectCommands();
    if (!commands || mode > kStartKept) {
        return true;
    }
    const int number = (flags & kFlagNumberInTemp) ? thread_.temps[1] : 0;
    EffectCommand c;
    c.object = nodeOwner;
    c.name = name;
    c.bone = bone;
    c.number = number;
    const auto showPictureOf = [&](std::uint32_t guid, std::int16_t neighbor, std::uint32_t image) {
        c.picture = std::format("BalloonEffectThumbnail_0x{:08x}", guid);
        c.pictureGuid = guid;
        c.pictureNeighbor = neighbor;
        c.pictureIndex = image;
    };
    if ((mode == kStart || mode == kStartHard) && (flags & kFlagText)) {
        c.pictureNumber = thread_.temps[6];
    } else if (mode == kStart || mode == kStartHard) {
        const auto value =[&] { return read(o[12], static_cast<std::uint16_t>(o[13] | o[14] << 8), f); };
        if (flags & kFlagObjectPicture) {
            const objd::ObjectDefinition* target = nullptr;
            if (flags & kFlagToken) {
                const ObjectType* type = code_.objectType(me().token.guid);
                target = type != nullptr ? &type->definition : nullptr;
            } else if (flags & kFlagGuidInTemps) {
                const auto low = static_cast<std::uint16_t>(thread_.temps[4]), high = static_cast<std::uint16_t>(thread_.temps[5]);
                const ObjectType* type = code_.objectType(static_cast<std::uint32_t>(high) << 16 | low);
                target = type != nullptr ? &type->definition : nullptr;
            } else {
                const std::int16_t id = value();
                const SimObject* shown = world().findIncludingRemoved(id);
                if (shown == nullptr) {
                    throw Stop{Outcome::Error, "effect picture's object does not exist", std::to_string(id)};
                }
                // A part of a bigger object shows the whole object's picture.
                target = &shown->definition;
                if (shown->definition.field(objd::field::kMultiTileMasterId) != 0) {
                    const ObjectType* type = code_.objectType(shown->definition.guid());
                    const ObjectType* master = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
                    target = master != nullptr ? &master->definition : nullptr;
                }
            }
            if (target != nullptr) {
                const std::uint16_t kind = target->field(objd::field::kType);
                const std::int16_t neighbor = kind == kPersonType || kind == kAnotherPersonType ? world().neighborIdWithGuid(target->guid()) : std::int16_t{0};
                const auto image = (flags & kFlagImageInTemp) ? static_cast<std::uint32_t>(thread_.temps[6])
                                                               : static_cast<std::uint32_t>(target->field(kModelNumberLow)) | static_cast<std::uint32_t>(target->field(kModelNumberHigh)) << 16;
                showPictureOf(target->guid(), neighbor, image);
                c.pictureIsMemory = (flags & kFlagMemoryPicture) != 0;
            }
        } else if (flags & kFlagTextureAndFrame) {
            c.firstFrame = value();
            for (const std::uint32_t group : {f.codeOwner, code_.semiGlobalGroup(f.codeOwner), kGlobalGroup}) {
                if (group != 0) {
                    c.picture = code_.dataName(group, kEffectTextures, o[15]).value_or(std::string());
                }
                if (!c.picture.empty()) {
                    break;
                }
            }
        } else if (flags & kFlagNeighborPicture) {
            const std::int16_t id = value();
            if (const SavedNeighbor* n = world().neighbor(id)) {
                showPictureOf(n->guid, id, 0);
            }
        } else if (flags & kFlagWant) {
            const std::int16_t id = value();
            const SimObject* shown = world().findIncludingRemoved(id);
            if (shown == nullptr || !shown->isPerson()) {
                throw Stop{Outcome::Error, "effect picture's object is not a Sim", std::to_string(id)};
            }
            const std::int16_t neighbor = world().neighborIdOf(*shown);
            const auto& list = thread_.temps[4] == 0 ? world().neighborWants(neighbor) : world().neighborFears(neighbor);
            const auto at = static_cast<std::uint16_t>(thread_.temps[5]);
            if (at >= list.size()) {
                throw Stop{Outcome::Error, "effect picture's want does not exist", std::to_string(thread_.temps[5])};
            }
            if (list[at].guid != 0) {
                c.pictureWant = list[at];
            }
        }
    }
    using Do = EffectCommand::Do;
    switch (mode) {
    case kStart:
    case kStartHard:
    case kStartKept:
        c.what = Do::Start;
        c.hard = mode == kStartHard;
        c.keep = mode == kStartKept;
        if (flags & kFlagQueue) {
            c.queued = true;
            c.queuePriority = thread_.temps[2];
            c.queueWait = thread_.temps[3];
        }
        break;
    case kStop:
        c.what = Do::Stop;
        c.number = 0;
        break;
    case kStopHard:
        c.what = Do::Stop;
        c.hard = true;
        c.number = 0;
        break;
    case kOnce:
        c.what = Do::StartOnce;
        break;
    case kStopPrimitive:
        c.what = Do::StopAll;
        commands(c);
        c.kind = 5;
        break;
    case kForgetOther:
        c.what = Do::StopAll;
        c.kind = 7;
        c.hard = true;
        break;
    case kForgetPrimitive:
        c.what = Do::StopAll;
        c.hard = true;
        c.clearsQueue = true;
        break;
    case kForgetAll:
        c.what = Do::StopAll;
        c.kind = 0;
        c.hard = true;
        break;
    case kStopEvery:
        c.what = Do::StopAll;
        c.kind = 0;
        break;
    default:
        if (!setsState) {
            return true;  // a list
        }
        c.what = Do::SetState;
        c.state = mode - kStateFirst;
        break;
    }
    commands(c);
    return true;
}

// Cinematic: loads a cutscene with the actors in object array 0 of an object (usually a "Temp Array").
// True once it is loaded. It starts with the first Animate Sim of one of its actors, and never waits.
// Operands:
//   bytes 0-1   the scene: entry of string table 0x97, or with byte 5 bit 0x10 the variable in
//               bytes 6, 7-8
//   byte 5      flags: 0x01 every animation flipped sideways, 0x02 flipped when temp 0 isn't 0 instead,
//               0x04 start at once, 0x08 show the house whole, 0x20 the global names, 0x40 the
//               semi-global ones (else the tree's own), 0x80 leave what is in front of the camera solid
//   byte 9      the variable holding the actors' object, data in bytes 10-11
// A missing object or one without object arrays is an error, and so is a missing scene, camera
// animation or required actor. It is false with the Special Event Cameras option off and while another
// cutscene is loaded.
bool Execution::cinematic(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint16_t kSceneNames = 0x97;
    constexpr std::uint8_t kStartNow = 0x04, kGlobalNames = 0x20, kSemiGlobalNames = 0x40;
    const auto& o = in.operands;
    const std::int16_t actorsId = read(o[9], static_cast<std::uint16_t>(o[10] | o[11] << 8), f);
    const SimObject* actors = world().find(actorsId);
    if (actors == nullptr) {
        throw Stop{Outcome::Error, "could not find object reference", std::to_string(actorsId)};
    }
    if (actors->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "0"};
    }
    const std::int16_t entry = (o[5] & kCinematicIndexInVariable) ? read(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), f)
                                                                  : static_cast<std::int16_t>(o[0] | o[1] << 8);
    const std::uint32_t group = (o[5] & kGlobalNames)       ? kGlobalGroup
                                : (o[5] & kSemiGlobalNames) ? code_.semiGlobalGroup(f.codeOwner)
                                                            : ownTexts(f);
    const auto name = entry >= 0 ? code_.dataName(group, kSceneNames, static_cast<std::size_t>(entry)) : std::nullopt;
    const std::vector<std::int16_t> ids = actors->arrays[0];
    if (!loadCutscene(name.value_or(""), ids, o[5])) {
        return false;
    }
    if (o[5] & kStartNow) {
        startCutscene(world().clockMs());
    }
    return true;
}

bool Execution::loadCutscene(const std::string& name, std::span<const std::int16_t> ids, std::uint8_t flags) {
    constexpr std::uint8_t kFlipped = 0x01, kFlippedByTemp0 = 0x02, kWholeHouse = 0x08, kSolidObjects = 0x80;
    const auto& scenes = world().cutsceneScenes();
    if (!scenes || globals_[global::kEventCameras] == 0 || world().cutscene()) {
        return false;
    }
    constexpr std::string_view kSuffix = "_cine";
    Cutscene cutscene;
    cutscene.scene = name.empty() ? nullptr : scenes(name.ends_with(kSuffix) ? name : name + std::string(kSuffix));
    if (!cutscene.scene) {
        throw Stop{Outcome::Error, "cinematic scene not found", name};
    }
    const cinematic::Scene& scene = *cutscene.scene;
    if (scene.cameraClips == 0) {
        throw Stop{Outcome::Error, "cinematic has no camera animation", scene.name};
    }
    for (std::uint32_t i = 0; i < scene.cameraClips; ++i) {
        const std::string clip = scene.cameraClip(i);
        if (!world().animationLengths() || !world().animationLengths()(clip)) {
            throw Stop{Outcome::Error, "cinematic camera animation not found", clip};
        }
        cutscene.camera.push_back({clip});
    }
    try {
        for (std::size_t i = 0; i < scene.actors.size(); ++i) {
            cutscene.actors.push_back(cutsceneActor(scene.actors[i], i < ids.size() ? ids[i] : std::int16_t{0}));
        }
        if (cutscene.originObject() == 0) {
            throw Stop{Outcome::Error, "cinematic origin actor is not valid", scene.name};
        }
    } catch (...) {
        // Props made for a scene that can't play are deleted again.
        for (const auto& actor : cutscene.actors) {
            if (SimObject* prop = actor.created ? world().find(actor.object) : nullptr) {
                world().remove(*prop);
            }
        }
        throw;
    }
    constexpr std::size_t kContainerField = 2;
    for (const std::int16_t id : world().listOrder()) {
        const SimObject* object = world().find(id);
        if (object != nullptr && object->data[kContainerField] > 0 && cutscene.has(object->data[kContainerField])) {
            cutscene.carried.push_back(id);
        }
    }
    cutscene.flipped = (flags & kFlippedByTemp0) ? thread_.temps[0] != 0 : (flags & kFlipped) != 0;
    // A family moving in always sees its house whole.
    const bool movingIn = scene.name == "movein_cine" || scene.name == "moveIn_cine";
    cutscene.wholeHouse = (flags & kWholeHouse) != 0 || movingIn;
    cutscene.solidObjects = (flags & kSolidObjects) != 0 || movingIn;
    cutscene.number = world().nextCutsceneNumber();
    world().cutscene() = std::move(cutscene);
    return true;
}

Cutscene::Actor Execution::cutsceneActor(const cinematic::Actor& wanted, std::int16_t id) {
    Cutscene::Actor actor;
    if (wanted.created) {
        if (id > 0) {
            throw Stop{Outcome::Error, "cinematic makes this actor itself", wanted.name};
        }
        const ObjectType* type = code_.objectType(kCutsceneProp);
        if (type == nullptr) {
            throw Stop{Outcome::Error, "cinematic actor is not valid", wanted.name};
        }
        SimObject& made = world().create(type->group, type->definition, containerSlotsOf(code_, *type));
        stampBirth(made);
        if (startCreated) {
            startCreated(made, *type);
        }
        actor.object = made.id;
        actor.created = true;
        return actor;
    }
    if (id < 1) {
        if (wanted.required) {
            throw Stop{Outcome::Error, "cinematic is missing a required actor", wanted.name};
        }
        return actor;
    }
    const SimObject* object = world().find(id);
    if (object == nullptr) {
        if (wanted.required) {
            throw Stop{Outcome::Error, "cinematic actor is not valid", wanted.name};
        }
        return actor;
    }
    const SimObject* lead = world().find(object->data[kLeadTileField]);
    actor.object = lead != nullptr ? lead->id : object->id;
    return actor;
}

void Execution::startCutscene(double nowMs) {
    Cutscene& cutscene = *world().cutscene();
    cutscene.playing = true;
    double at = nowMs;
    for (auto& clip : cutscene.camera) {
        clip.startMs = at;
        at += world().animationLengths()(clip.name).value_or(0.0f);
        clip.endMs = at;
    }
    const SimObject* origin = world().find(cutscene.originObject());
    for (std::size_t i = 0; i < cutscene.actors.size(); ++i) {
        auto& actor = cutscene.actors[i];
        const cinematic::Actor& wanted = cutscene.scene->actors[i];
        actor.nextClipMs = nowMs;
        SimObject* object = world().find(actor.object);
        if (object == nullptr) {
            continue;
        }
        if (actor.created && !wanted.model.empty()) {
            object->model = wanted.model;
            world().modelChanged();
        }
        // A newborn still off the lot is put there as well as the props.
        if (wanted.atOrigin && object != origin && origin != nullptr && origin->x != kOffLot && origin->y != kOffLot) {
            putAtSpot(*object, SnapTarget{origin->x, origin->y, origin->level, origin->data[kDirectionField]});
        }
    }
    stepCutscene(world(), nowMs);
}

// Dialog. Byte 5 is the type, byte 7 bit 0 shows it and goes on, bits 4-6 name the temp holding a
// notification's id (or a yes-no-cancel answer). A text notification puts a new id there and goes on
// (see textNotification). Stop is true when it was shown (and removes it). Tutorial popups
// and hints go on. Every type but the notifications waits while a cutscene is loaded. Dialogs the world asks the player
// about wait for the answer. Others wait a tick and answer their first button (true), except the Game
// Tips question when the world declines them (false). Pickers need the stack object, when there is
// one, to have object arrays.
std::optional<bool> Execution::dialog(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t type = o[5];
    std::int16_t& id = thread_.temps[(o[7] >> 4) & 0x07];
    switch (type) {
    case kTextNotification:
    case kModifyNotification:
    case kAppendNotification: return textNotification(in, f, id);
    case kStopNotification:   return world().hideNotification(id);
    default: break;
    }
    if (world().cutscene()) {
        return std::nullopt;
    }
    switch (type) {
    case kHint:
    case kTutorialNext:
    case kTutorialNextModal:  return true;
    default: break;
    }
    if (o[7] & 0x01) {
        return true;
    }
    if (type == kSetBabyName && world().asksNames()) {
        return babyNameDialog(f);
    }
    if (type == kPhoneInvite && world().asksPhoneBook()) {
        return phoneBookDialog(in, f);
    }
    const bool dealsInLots = type == kCommunityLotShop || type == kVacationHomeShop || type == kOwnLotPicker || type == kLotTransfer;
    const bool picksLot = type == kDestinationPicker || type == kGraveDestinationPicker || type == kLodgingPicker || type == kAnyLotPicker;
    if ((picksLot || dealsInLots) && world().asksDestination()) {
        return destinationDialog(in, f);
    }
    if (type == kObjectTypePicker && world().asksTypePicker()) {
        return typePickerDialog(in, f);
    }
    if ((type == kTripPlanner || type == kHoneymoonPlanner) && world().asksTripPlan()) {
        return tripPlanDialog(in, f);
    }
    if (type == kVacationBenefits && world().asksVacationBenefits()) {
        return vacationBenefitsDialog(f);
    }
    if ((type == kChooseAspiration || type == kChooseTurnOns) && world().asksAspiration()) {
        return aspirationDialog(f, type == kChooseTurnOns);
    }
    if ((type == kSetPrice || type == kSetWage) && world().asksPrice()) {
        return priceDialog(f, type == kSetWage);
    }
    const bool buysAmount = type == kBuyGroceries || type == kBuyShopFood || type == kPayReaper || type == kPayMatchmaker;
    if (buysAmount && world().asksPurchase()) {
        return purchaseDialog(in, f);
    }
    if (type == kChangeMajor && world().asksMajor()) {
        return majorDialog(f);
    }
    if (type == kRestaurantMenu && world().asksSimPicker()) {
        return restaurantMenuDialog(in, f);
    }
    if ((type == kLeftovers || type == kFoodContest) && world().asksLeftovers()) {
        return leftoversDialog(f, type == kFoodContest);
    }
    const bool rack = type == kMagazineRack || type == kVideoGameRack || type == kShopMagazineRack || type == kShopVideoGameRack;
    if (rack && world().asksRack()) {
        return rackDialog(in, f);
    }
    if ((type == kNaming || type == kProductNaming) && world().asksNaming()) {
        return namingDialog(in, f);
    }
    if ((type == kCustomPainting || type == kCustomDraft) && world().asksCustomPicture()) {
        return customPictureDialog(f, type == kCustomDraft);
    }
    if (type == kNovel && world().asksNovel()) {
        return novelDialog(f);
    }
    if (type == kBugBox && world().asksBugBox()) {
        return bugBoxDialog(f);
    }
    if (type == kSong && world().asksSong()) {
        return songDialog(f);
    }
    if (type == kSpellbook && world().asksSpellbook()) {
        return spellbookDialog(f);
    }
    if (type == kBusinessInfo && world().asksBusinessInfo()) {
        return businessInfoDialog(in, f);
    }
    const bool stocks = type == kStockFridge || type == kStockJuicer;
    if (stocks && world().asksStock()) {
        return stockDialog(in, f);
    }
    if (type == kGiveGift && world().asksGift()) {
        return giftDialog(f);
    }
    if ((type == kHireSims || type == kJobOffer) && world().asksHire()) {
        return type == kHireSims ? hireDialog(f) : jobOfferDialog(f);
    }
    if (type == kSitterPicker && world().asksTypePicker()) {
        return sitterDialog(in, f);
    }
    if ((type == kSimPicker || type == kSimList) && world().asksSimPicker()) {
        return simPickerDialog(in, f);
    }
    if (type == kGiveUpPet && world().asksSimPicker()) {
        return giveUpPetsDialog(f);
    }
    if (type == kAdoptPet && world().asksAdoption()) {
        return adoptPetDialog(f);
    }
    if ((type == kGroups || type == kPickGroup) && world().asksGroups()) {
        return groupsDialog(in, f);
    }
    if (type == kFindRoommate && world().asksRoommate()) {
        return roommateDialog(f);
    }
    if (type == kRegisterBreed && world().asksBreed()) {
        return registerBreedDialog(f);
    }
    if (type == kPetLook && world().asksPetLook()) {
        return petLookDialog(f);
    }
    if (type == kCagePet && world().asksCagePet()) {
        return cagePetDialog(f);
    }
    if (type == kPhotoOrganizer && world().asksPhotoOrder()) {
        return photoOrganizerDialog(f);
    }
    if (type == kPhotoAlbum && world().asksPhotoAlbum()) {
        return photoAlbumDialog(f);
    }
    if (type == kChangeAppearance && world().asksChangeAppearance()) {
        return changeAppearanceDialog(f);
    }
    if (type == kPlanOutfit && world().asksPlanOutfit()) {
        return planOutfitDialog(f);
    }
    if (type == kSuggestOutfit && world().asksSuggestOutfit()) {
        return suggestOutfitDialog(in, f);
    }
    const bool buysClothes = type == kBuyClothes || type == kShopForClothes || type == kBuyJewelry || type == kShopForJewelry || type == kBuyCollar;
    if (buysClothes && world().asksBuyClothes()) {
        return buyClothesDialog(in, f);
    }
    if (type == kSewClothes && world().asksBuyClothes()) {
        return sewClothesDialog(f);
    }
    if (type == kTryOn && world().asksBuyClothes()) {
        return tryOnDialog(f);
    }
    if (type == kSewCustom && world().asksCustomClothing()) {
        return customClothingDialog(f);
    }
    if (type == kBusinessOutfit && world().asksBusinessOutfit()) {
        return businessOutfitDialog(f);
    }
    const bool message = type == kMessage || type == kYesNo || type == kYesNoCancel || type == kMessageNoTimeout;
    const bool declined = world().declinesGameTips() && f.group == kGameTipsGroup;
    if (message && world().asksMessages() && !declined && (o[7] & kCloseBox) == 0) {
        return messageDialog(in, f, id);
    }
    if (f.dialogOpen) {
        f.dialogOpen = false;
        // Without a player to answer, these change nothing, so they are false.
        const bool vacation = type == kTripPlanner || type == kLodgingPicker || type == kHoneymoonPlanner;
        const bool picksPet = type == kGiveUpPet || type == kAdoptPet || type == kMakeShopPet || type == kChangeBreed;
        return !declined && !vacation && !picksPet && type != kPhotoOrganizer && type != kPickGroup && type != kFindRoommate && type != kRegisterBreed && type != kPetLook && type != kSewClothes && type != kSewCustom && type != kTryOn && type != kGraveDestinationPicker && type != kSuggestOutfit && !buysClothes && !dealsInLots && type != kSetPrice && type != kSetWage &&
               type != kChangeMajor && type != kRestaurantMenu && type != kLeftovers && type != kGiveGift && type != kHireSims && type != kJobOffer && !stocks && !buysAmount;
    }
    if (type == kTutorialTasks) {
        return true;
    }
    if (std::find(std::begin(kPickerDialogs), std::end(kPickerDialogs), type) != std::end(kPickerDialogs)) {
        const SimObject* stack = world().findIncludingRemoved(stackObject());
        if (stack != nullptr && stack->arrays.empty()) {
            throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
        }
    }
    f.dialogOpen = true;
    return std::nullopt;
}

// "Set Baby Name" asks to name the neighbors in temps 0-3 and waits for the answer: true for OK,
// false for Cancel. A temp that names no neighbor counts as 0. It waits its turn while another
// naming is shown (see World::askNames). With none to name it is true at once.
std::optional<bool> Execution::babyNameDialog(Frame& f) {
    if (f.dialogOpen) {
        const std::optional<bool> answer = world().takeNamesAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    std::vector<std::int16_t> neighbors;
    for (std::size_t i = 0; i < 4; ++i) {
        const std::int16_t id = thread_.temps[i];
        neighbors.push_back(id != 0 && world().neighbor(id) != nullptr ? id : std::int16_t{0});
    }
    if (std::ranges::all_of(neighbors, [](std::int16_t id) { return id == 0; })) {
        return true;
    }
    world().askNames(me().id, std::move(neighbors));
    f.dialogOpen = true;
    return std::nullopt;
}

// "Where would you like to go?" lists the neighborhoods and lots to visit (see World::placesToVisit)
// and waits for the pick. For a trip temp 0 is the neighborhood type wanted, 0 for any, and temp 1
// the traveller's neighbor id. OK puts the neighborhood in temp 0 and the lot in temp 1 and is true.
// Cancel is false. A booked vacation's lodging (type 0x47) is asked the same way, with lot 0 to
// choose it on arrival. Bytes 13-14 number the line over the lists, in the string table the phone
// book's texts come from. "Where would you like to move the grave?" (type 0x1D) is the same box with
// another title. So are the windows for buying and selling lots, which list what the running Sim may
// buy or owns (see World::lotsToDeal).
std::optional<bool> Execution::destinationDialog(const bhav::Instruction& in, Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takeDestinationAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        thread_.temps[0] = static_cast<std::int16_t>((*answer)->neighborhood);
        thread_.temps[1] = static_cast<std::int16_t>((*answer)->lot);
        return true;
    }
    const auto& o = in.operands;
    const std::uint32_t owner = f.codeOwner;
    const std::uint32_t textGroup = (o[8] & 0x01) ? code_.semiGlobalGroup(owner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
    constexpr std::size_t kCurrentFamily = 0x09;
    World::DestinationQuery query;
    query.grave = o[5] == kGraveDestinationPicker;
    query.family = static_cast<std::uint32_t>(static_cast<std::int32_t>(globals_[kCurrentFamily]));
    using Kind = World::DestinationRequest::Kind;
    const auto lotKind = [&]() -> std::optional<Kind> {
        switch (o[5]) {
        case kAnyLotPicker:     return Kind::Anywhere;
        case kCommunityLotShop: return Kind::BuyCommunityLot;
        case kVacationHomeShop: return Kind::BuyVacationHome;
        case kOwnLotPicker:     return Kind::OwnLot;
        case kLotTransfer:      return Kind::TransferLot;
        default:                return std::nullopt;
        }
    }();
    if (lotKind) {
        World::DestinationRequest request{me().id, world().lotsToDeal(*lotKind, world().neighborIdOf(me())), textGroup,
                                          static_cast<std::uint16_t>(o[13] | o[14] << 8), *lotKind};
        world().askDestination(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    if (o[5] == kLodgingPicker) {
        const auto open = world().openNeighborhood();
        World::DestinationRequest request{me().id, world().lodgingToBook(query.family), textGroup};
        request.kind = Kind::Lodging;
        request.onVacation = open && world().isVacationPlace(*open);
        world().askDestination(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    if (!query.grave) {
        const std::int16_t traveller = thread_.temps[1];
        query.type = thread_.temps[0];
        const auto asks = [&](const char* name) {
            const auto tree = traveller != 0 ? code_.behaviorByName(kGlobalGroup, name) : std::nullopt;
            return tree && runOnMe(kGlobalGroup, *tree, 0, std::array<std::int16_t, 2>{traveller, 0}).outcome == Outcome::True;
        };
        query.hobbyMember = asks("CT - Has Secret Hobby Membership?");
        query.secretLotMap = asks("Vacation - Is Secret Lot Map in Sim's Inventory?");
        query.hobbies = world().hobbyLotMemberships(traveller);
    }
    world().askDestination({me().id, world().placesToVisit(query), textGroup, static_cast<std::uint16_t>(o[13] | o[14] << 8),
                            query.grave ? Kind::Grave : Kind::Trip});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Phone Invite" (the Personal Phonebook) lists the neighbors in the stack object's object array 0
// and waits for the pick: true for OK, false for Cancel. OK leaves only the picked neighbor in
// array 0, which the script then reads at index 0. Byte 6 numbers the caption and bytes 13-14 the
// title, from 1, in string table 0x12D of the code's owner, its semi-global group with byte 8 bit 0,
// or the globals with bit 6.
std::optional<bool> Execution::phoneBookDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        const std::optional<std::int16_t> answer = world().takePhoneBookAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer == 0) {
            return false;
        }
        if (stack != nullptr && !stack->arrays.empty()) {
            stack->arrays[0] = {*answer};
        }
        return true;
    }
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    const auto& o = in.operands;
    const std::uint32_t owner = f.codeOwner;
    const std::uint32_t textGroup = (o[8] & 0x01) ? code_.semiGlobalGroup(owner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
    world().askPhoneBook({me().id, stack->arrays[0], textGroup, static_cast<std::uint16_t>(o[13] | o[14] << 8), o[6]});
    f.dialogOpen = true;
    return std::nullopt;
}

std::string Execution::dialogText(const bhav::Instruction& in, Frame& f, std::uint32_t number) {
    const std::uint8_t flags = in.operands[8];
    const std::uint32_t group = (flags & 0x01) ? code_.semiGlobalGroup(f.codeOwner) : (flags & 0x40) ? kGlobalGroup : ownTexts(f);
    auto found = number != 0 ? code_.string(group, 0x12D, number - 1) : std::nullopt;
    TokenPicture picture;
    return found ? expandTokens(std::move(*found), f, picture) : std::string();
}

// The Sim picker (types 0x07 and 0x46, the same window) lists the neighbors in object array 0: a party's
// guests, a household's movers or a trip's Sims. OK puts the picked ones there in order and is true,
// Cancel is false. Temp 5 is the most that can be picked. Bytes 4, 6, 13-14 and 3 number the title, the
// two lists' headings and the line under the picked list.
std::optional<bool> Execution::simPickerDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        auto answer = world().takeSimPickerAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        if (stack != nullptr && !stack->arrays.empty()) {
            stack->arrays[0] = std::move(**answer);
        }
        return true;
    }
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    const auto& o = in.operands;
    World::SimPickerRequest request;
    request.asker = me().id;
    request.neighbors = stack->arrays[0];
    request.title = dialogText(in, f, o[4]);
    request.available = dialogText(in, f, o[6]);
    request.picked = dialogText(in, f, static_cast<std::uint32_t>(o[13] | o[14] << 8));
    request.most = dialogText(in, f, o[3]);
    request.limit = thread_.temps[5];
    world().askSimPicker(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// "Choose a Babysitter..." (type 0x05) lists the objects in the stack object's array 0, the household's
// Sims and a nanny, for the one who stays home. OK leaves only the picked one there and is true, Cancel
// is false. Byte 6 numbers the title and bytes 13-14 the line with the picked one's name.
std::optional<bool> Execution::sitterDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        const std::optional<std::uint32_t> answer = world().takeTypePickerAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer != 0 && stack != nullptr && !stack->arrays.empty()) {
            stack->arrays[0] = {static_cast<std::int16_t>(*answer)};
        }
        return *answer != 0;
    }
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    const auto& o = in.operands;
    World::TypePickerRequest request;
    request.asker = me().id;
    auto& sitters = request.sitters.emplace();
    sitters.title = dialogText(in, f, o[6]);
    sitters.caption = dialogText(in, f, static_cast<std::uint32_t>(o[13] | o[14] << 8));
    for (const std::int16_t id : stack->arrays[0]) {
        if (const SimObject* sitter = world().find(id)) {
            const TokenPicture picture = pictureOf(*sitter);
            sitters.choices.push_back({id, objectName(*sitter), picture.neighbor, picture.objectType});
        }
    }
    world().askTypePicker(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// "Gather Sims Together in Groups!" (type 0x20) changes the asker's groups. Byte 3 is the line of text
// table 0x12D that tells the most Sims a group can have, and temp 5 is that number. "Group Phone Book"
// (type 0x21) picks a group: OK leaves its members in the stack object's array 0 and its number in
// temp 0. OK is true and Cancel false.
std::optional<bool> Execution::groupsDialog(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint16_t kDialogTexts = 0x12D;
    const auto& o = in.operands;
    const bool picks = o[5] == kPickGroup;
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        auto answer = world().takeGroupsAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer && picks) {
            if (stack != nullptr && !stack->arrays.empty()) {
                stack->arrays[0] = std::move((*answer)->members);
            }
            thread_.temps[0] = (*answer)->number;
        }
        return answer->has_value();
    }
    if (picks && (stack == nullptr || stack->arrays.empty())) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    World::GroupRequest request;
    request.asker = me().id;
    request.picks = picks;
    request.limit = thread_.temps[5];
    if (!picks && o[3] != 0) {
        const std::uint32_t textGroup = (o[8] & 0x01) ? code_.semiGlobalGroup(f.codeOwner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
        request.most = code_.string(textGroup, kDialogTexts, o[3] - 1u).value_or(std::string{});
    }
    world().askGroups(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// "Change Your Pet's Appearance" (type 0x3B): temp 0 is the pet's neighbor id. True for OK.
std::optional<bool> Execution::petLookDialog(Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takePetLookAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    world().askPetLook({me().id, thread_.temps[0]});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Register a Breed" (type 0x3D): temp 0 is the pet's neighbor id and temp 1 the price. True once the
// breed is registered.
std::optional<bool> Execution::registerBreedDialog(Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takeBreedAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    world().askBreed({me().id, thread_.temps[0], thread_.temps[1]});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Choose a Pet" (type 0x3E): the stack object is the pet just bought for a cage. OK gives it the picked
// look and its name, and is true.
std::optional<bool> Execution::cagePetDialog(Frame& f) {
    SimObject* pet = world().find(stackObject());
    if (!f.dialogOpen) {
        if (pet == nullptr) {
            return false;
        }
        world().askCagePet({me().id, pet->id});
        f.dialogOpen = true;
        return std::nullopt;
    }
    auto answer = world().takeCagePetAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (*answer && !(*answer)->empty() && pet != nullptr) {
        setOwnName(*pet, std::move(**answer));
    }
    return answer->has_value();
}

// "Roommate postings for the day" (type 0x56) lists the neighbors in the stack object's array 0. OK is
// true with the one picked in temp 0. Cancel is false, and so is OK with nobody to pick.
std::optional<bool> Execution::roommateDialog(Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takeRoommateAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer) {
            thread_.temps[0] = **answer;
        }
        return answer->has_value();
    }
    const SimObject* stack = world().find(stackObject());
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    world().askRoommate({me().id, stack->arrays[0]});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Who Do You Want to Give Up for Adoption?" (type 0x37) lists the pets in the stack object's array 0.
// OK is true and leaves those picked there, the lowest neighbor id first. Cancel is false.
std::optional<bool> Execution::giveUpPetsDialog(Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        auto answer = world().takeSimPickerAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer && stack != nullptr && !stack->arrays.empty()) {
            std::ranges::sort(**answer, {}, [](std::int16_t id) { return static_cast<std::uint16_t>(id); });
            stack->arrays[0] = std::move(**answer);
        }
        return answer->has_value();
    }
    World::SimPickerRequest request;
    request.asker = me().id;
    request.givesUpPets = true;
    if (stack != nullptr && !stack->arrays.empty()) {
        request.neighbors = stack->arrays[0];
    }
    world().askSimPicker(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// "Adopt a Pet" (type 0x38) shows the pets in the stack object's array 0, each at the fee the global
// tree 0x0581 gives in temp 0 for its neighbor id. OK gives the pet its new name and puts its neighbor
// id in temp 0. Cancel is false.
std::optional<bool> Execution::adoptPetDialog(Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takeAdoptionAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        const auto& [neighbor, name] = **answer;
        if (!name.empty()) {
            world().renameFirstName(neighbor, name);
        }
        thread_.temps[0] = neighbor;
        return true;
    }
    constexpr std::uint16_t kPetValue = 0x0581;
    // Far more than a neighborhood has waiting. A broken script could list the same pet without end.
    constexpr std::size_t kMostPets = 1024;
    World::AdoptionRequest request;
    request.asker = me().id;
    const SimObject* stack = world().find(stackObject());
    const std::vector<std::int16_t> waiting = stack != nullptr && !stack->arrays.empty() ? stack->arrays[0] : std::vector<std::int16_t>{};
    const auto temps = thread_.temps;
    for (const std::int16_t neighbor : waiting | std::views::take(kMostPets)) {
        const std::int16_t species = world().neighborPersonValue(neighbor, kSpeciesPersonData);
        if (species < 1 || species > 3) {
            continue;
        }
        const std::array<std::int16_t, 1> args{neighbor};
        const RunResult run = runOnMe(kGlobalGroup, kPetValue, neighbor, args);
        request.pets.push_back({neighbor, run.outcome == Outcome::True ? thread_.temps[0] : std::int16_t{0}});
    }
    thread_.temps = temps;
    world().askAdoption(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// The photo organizer (type 0x48), with the new photo as the stack object. True for an order: an album
// leaves 0 in temp 0 and the low and high half of its number in temps 1 and 2. A photo leaves 1 in temp
// 0 and its picture's number in temps 4 and 5. False when it is closed without an order.
std::optional<bool> Execution::photoOrganizerDialog(Frame& f) {
    const auto low = [](std::uint32_t number) { return static_cast<std::int16_t>(number & 0xFFFF); };
    const auto high = [](std::uint32_t number) { return static_cast<std::int16_t>(number >> 16); };
    if (f.dialogOpen) {
        auto answer = world().takePhotoOrderAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        World::PhotoOrder& order = **answer;
        auto& temps = thread_.temps;
        temps[0] = order.print ? 1 : 0;
        const std::size_t number = order.print ? 4 : 1;
        temps[number] = low(order.number);
        temps[number + 1] = high(order.number);
        if (order.print) {
            world().addLotPicture(std::move(*order.print));
        }
        return true;
    }
    constexpr std::uint32_t kAlbum = 0xB2DDEF6B, kPhoto = 0xB34F535F;
    const auto price = [this](std::uint32_t guid) -> std::int32_t {
        const ObjectType* type = code_.objectType(guid);
        return type != nullptr ? type->definition.field(objd::field::kPrice) : 0;
    };
    World::PhotoOrderRequest request{.asker = me().id, .albumPrice = price(kAlbum), .printPrice = price(kPhoto), .material = {}};
    if (const SimObject* photo = world().find(stackObject())) {
        request.material = code_.dataName(code_.ownCodeGroup(photo->group), kMaterialNameTable, 0).value_or(std::string());
    }
    world().askPhotoOrder(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// A photo album (type 0x49), its number's low half in temp 0 and its high half in temp 1. Always true.
std::optional<bool> Execution::photoAlbumDialog(Frame& f) {
    if (f.dialogOpen) {
        if (!world().takePhotoAlbumAnswer(me().id)) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        return true;
    }
    const auto half = [this](std::size_t temp) { return std::uint32_t{static_cast<std::uint16_t>(thread_.temps[temp])}; };
    world().askPhotoAlbum({me().id, half(1) << 16 | half(0)});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Trip Planning" (type 0x45) lists the friends in object array 0. OK is true and leaves those
// invited there, the weekday to leave in temp 0, the days in temp 1 and the airfare in temps 2 and 3
// as its remainder and quotient by 10000. The newlyweds' box (type 0x4C) gives only the days, in
// temp 0. Cancel is false.
std::optional<bool> Execution::tripPlanDialog(const bhav::Instruction& in, Frame& f) {
    constexpr std::int32_t kPriceSplit = 10000;
    const bool honeymoon = in.operands[5] == kHoneymoonPlanner;
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        auto answer = world().takeTripPlanAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        World::TripPlan& plan = **answer;
        if (honeymoon) {
            thread_.temps[0] = plan.days;
            return true;
        }
        thread_.temps[0] = plan.startDay;
        thread_.temps[1] = plan.days;
        thread_.temps[2] = static_cast<std::int16_t>(plan.airfare % kPriceSplit);
        thread_.temps[3] = static_cast<std::int16_t>(plan.airfare / kPriceSplit);
        if (stack != nullptr && !stack->arrays.empty()) {
            stack->arrays[0] = std::move(plan.guests);
        }
        return true;
    }
    if (!honeymoon && (stack == nullptr || stack->arrays.empty())) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    world().askTripPlan({me().id, honeymoon ? std::vector<std::int16_t>{} : stack->arrays[0], globals_[global::kDayOfWeek], honeymoon});
    f.dialogOpen = true;
    return std::nullopt;
}

// "Choose Vacation Benefits" (type 0x4A) lists the party of the vacation the stack object's Sim is home
// from. The Sim holds a token (GUID 0x334F2151) with type 9, the vacation's result, the number of Sims
// and their neighbor ids. The points come from the controller's tuning 0x1011, one constant past the
// result. Accept runs "CT - Give" with each Sim's neighbor id and each benefit chosen, numbered from 0,
// and is true. There is no Cancel.
std::optional<bool> Execution::vacationBenefitsDialog(Frame& f) {
    constexpr std::uint32_t kVacationToken = 0x334F2151;
    constexpr std::int16_t kResultType = 9;
    constexpr std::uint16_t kPointsTuning = 0x1011;
    const std::uint32_t code = f.codeOwner;
    const auto run = [&](const char* name, std::int16_t neighbor, std::int16_t benefit) {
        const auto tree = code_.behaviorByName(code, name);
        return tree && runOnMe(code, *tree, 0, std::array<std::int16_t, 2>{neighbor, benefit}).outcome == Outcome::True;
    };
    if (f.dialogOpen) {
        const auto answer = world().takeVacationBenefitsAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        for (const auto& sim : *answer) {
            for (std::size_t i = 0; i < sim.chosen.size(); ++i) {
                if (sim.chosen[i]) {
                    run("CT - Give", sim.neighbor, static_cast<std::int16_t>(i));
                }
            }
        }
        return true;
    }
    const SimObject* stack = world().find(stackObject());
    const std::int16_t sim = stack != nullptr ? world().neighborIdOf(*stack) : std::int16_t{0};
    const Inventory* held = sim != 0 ? world().inventory(InventoryKind::Neighbor, sim) : nullptr;
    World::VacationBenefitsRequest request{me().id, 0, code, {}};
    for (const auto& token : held != nullptr ? held->singular : decltype(held->singular){}) {
        const auto& values = token->properties;
        if (token->guid != kVacationToken || values.size() < 4 || values[0] != kResultType) {
            continue;
        }
        const auto* points = code_.constants(code, kPointsTuning);
        const int entry = values[1] + 1;
        if (points != nullptr && entry >= 0 && static_cast<std::size_t>(entry) < points->size()) {
            request.points = (*points)[static_cast<std::size_t>(entry)];
        }
        const std::size_t count = std::min<std::size_t>(static_cast<std::size_t>(std::max<std::int16_t>(values[2], 0)), values.size() - 3);
        for (std::size_t i = 0; i < count; ++i) {
            if (const std::int16_t id = values[3 + i]; world().neighbor(id) != nullptr) {
                request.travellers.push_back({id, run("CT - Am I Child?", id, 0), run("CT - Am I Bigfoot?", id, 0)});
            }
        }
        break;
    }
    if (request.travellers.empty()) {
        return true;
    }
    world().askVacationBenefits(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// Asks how much to buy. From the local byte 11 names: the amount there already, the price of a step,
// what delivery costs and the most there can be, then for a shop its stock, the most stock and the
// price's ten thousands, or for the Grim Reaper the neighbor to resurrect and for the Gypsy Matchmaker
// her own neighbor id. OK puts the amount in temp 0.
std::optional<bool> Execution::purchaseDialog(const bhav::Instruction& in, Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takePurchaseAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer) {
            thread_.temps[0] = static_cast<std::int16_t>(**answer);
        }
        return answer->has_value();
    }
    constexpr std::int32_t kFoodStep = 50;
    using Request = World::PurchaseRequest;
    const auto& o = in.operands;
    const std::size_t first = o[11];
    const bool paysPerson = o[5] == kPayReaper || o[5] == kPayMatchmaker;
    const std::size_t needed = o[5] == kBuyGroceries ? 4 : paysPerson ? 5 : 6;
    if (f.locals.size() < first + needed) {
        throw Stop{Outcome::Error, "bad local", "Dialog purchase"};
    }
    const auto local = [&](std::size_t i) { return std::int32_t{f.locals[first + i]}; };
    Request request;
    request.asker = me().id;
    request.amount = {local(0), local(3), local(1), 1, local(2), -1};
    if (paysPerson) {
        request.kind = o[5] == kPayReaper ? Request::Kind::Resurrection : Request::Kind::Matchmaking;
        request.neighbor = static_cast<std::int16_t>(local(4));
    } else {
        request.amount.step = kFoodStep;
    }
    if (o[5] == kBuyShopFood) {
        request.kind = Request::Kind::ShopFood;
        request.amount.stock = std::max(local(4), 0);
        request.stockMost = local(5);
        request.amount.price = local(1) % 10000 + (f.locals.size() > first + 6 ? local(6) * 10000 : 0);
    }
    world().askPurchase(request);
    f.dialogOpen = true;
    return std::nullopt;
}

// Asks which dishes a restaurant serves. Temp 0 is the object that lists them and temp 1 the object
// array they are in. With temp 2 the next array says which are on the menu, and with temp 3 the one after
// holds the skill each needs. OK leaves the dishes on the menu in the first array.
std::optional<bool> Execution::restaurantMenuDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* holder = world().find(thread_.temps[0]);
    const std::int32_t first = thread_.temps[1];
    const auto array = [&](std::int32_t i) {
        return holder != nullptr && i >= 0 && static_cast<std::size_t>(i) < holder->arrays.size() ? &holder->arrays[static_cast<std::size_t>(i)] : nullptr;
    };
    if (f.dialogOpen) {
        auto answer = world().takeSimPickerAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (auto* listed = array(first); listed != nullptr && *answer) {
            *listed = std::move(**answer);
        }
        return answer->has_value();
    }
    const auto& o = in.operands;
    const auto text = [&](std::uint32_t number) { return dialogText(in, f, number); };
    const bool showsMenu = thread_.temps[2] != 0, showsSkills = thread_.temps[3] != 0;
    World::SimPickerRequest request;
    request.asker = me().id;
    auto& menu = request.menu.emplace();
    menu = {text(o[6]), text(static_cast<std::uint32_t>(o[13] | o[14] << 8)), text(o[3]), showsSkills ? text(o[4]) : std::string(), {}};
    const auto* listed = array(first);
    const auto* on = showsMenu ? array(first + 1) : nullptr;
    const auto* skills = showsSkills ? array(showsMenu ? first + 2 : 1) : nullptr;
    const auto covers = [&](bool wanted, const std::vector<std::int16_t>* a) { return !wanted || (a != nullptr && a->size() >= listed->size()); };
    if (listed != nullptr && covers(showsMenu, on) && covers(showsSkills, skills)) {
        for (std::size_t i = 0; i < listed->size(); ++i) {
            const SimObject* dish = world().find((*listed)[i]);
            const std::uint32_t guid = dish != nullptr ? dish->definition.guid() : 0;
            if (dish != nullptr && std::ranges::none_of(menu.dishes, [&](const auto& d) { return d.guid == guid; })) {
                menu.dishes.push_back({dish->id, guid, catalogName(guid), skills != nullptr ? (*skills)[i] : std::int16_t{0}, on != nullptr && (*on)[i] != 0});
            }
        }
    }
    world().askSimPicker(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// Asks which leftovers to take from the fridge, which are the lot inventory's tokens of category 1 that
// show and are no memories, or for a `contest` which of my dishes to enter. OK puts the chosen one's
// number in the inventory in temp 0, counted from 1, or 0 when none is chosen.
std::optional<bool> Execution::leftoversDialog(Frame& f, bool contest) {
    if (f.dialogOpen) {
        const auto answer = world().takeLeftoversAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer) {
            thread_.temps[0] = **answer;
        }
        return answer->has_value();
    }
    constexpr std::uint16_t kFridge = 1, kShows = 0x01, kShowingFlags = 0x07;
    constexpr std::size_t kMostNumbers = 0x7FFF;
    World::LeftoversRequest request{me().id, {}};
    const auto lot = world().lotNumber();
    if (contest) {
        request.contestant = world().neighborIdOf(me());
        request.owner = request.contestant;
        const Inventory* mine = request.contestant > 0 ? world().inventory(InventoryKind::Neighbor, request.contestant) : nullptr;
        for (const std::size_t i : mine != nullptr ? contestDishes(world(), code_, *mine, request.contestant) : std::vector<std::size_t>{}) {
            if (i < kMostNumbers) {
                request.dishes.push_back({mine->singular[i]->guid, static_cast<std::int16_t>(i + 1), mine->singular[i]->value2});
            }
        }
    } else if (const Inventory* inventory = lot ? world().inventory(InventoryKind::Lot, *lot) : nullptr) {
        request.owner = world().archiveOwner(InventoryKind::Lot, *lot);
        const auto& tokens = inventory->singular;
        for (std::size_t i = 0; i < std::min(tokens.size(), kMostNumbers); ++i) {
            const InventoryToken& token = *tokens[i];
            if (token.category == kFridge && (token.flags & kShowingFlags) == kShows && code_.objectType(token.guid) != nullptr) {
                request.dishes.push_back({token.guid, static_cast<std::int16_t>(i + 1), token.value2});
            }
        }
    }
    world().askLeftovers(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// Names what the stack object is, a novel or sewn clothes just finished. The title is byte 6's entry of
// string table 0x12D. The entry of bytes 13-14 (" by" and the maker's name) goes behind the name that
// was typed. Accept keeps the texts on the object and is true. Cancel is false. A product made to sell
// (type 0x23) uses neither text.
std::optional<bool> Execution::namingDialog(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const bool product = o[5] == kProductNaming;
    const auto text = [&](std::uint32_t number) {
        constexpr std::uint16_t kDialogTexts = 0x12D;
        const std::uint32_t group = (o[8] & 0x01) ? code_.semiGlobalGroup(f.codeOwner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
        auto found = number != 0 && !product ? code_.string(group, kDialogTexts, number - 1) : std::nullopt;
        TokenPicture picture;
        return found ? expandTokens(std::move(*found), f, picture) : std::string();
    };
    SimObject* named = world().find(stackObject());
    if (!f.dialogOpen) {
        if (named == nullptr) {
            return false;
        }
        std::string description = ownDescription(*named);
        if (description.empty()) {
            description = catalogDescription(named->definition.guid());
        }
        world().askNaming({me().id, named->id, text(o[6]), objectName(*named), std::move(description), product});
        f.dialogOpen = true;
        return std::nullopt;
    }
    auto answer = world().takeNamingAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    if (named != nullptr) {
        setOwnTexts(*named, (*answer)->name + text(static_cast<std::uint32_t>(o[13] | o[14] << 8)), std::move((*answer)->description));
    }
    return true;
}

// Temp 0 is the mesh group's entry in the stack object's own table (temp 1 is 0), its semi-global code's (1)
// or the global code's (2). False for Cancel.
std::optional<bool> Execution::customPictureDialog(Frame& f, bool draft) {
    const SimObject* asked = world().find(stackObject());
    const std::uint32_t group = asked != nullptr ? code_.ownCodeGroup(asked->group) : 0;
    if (!f.dialogOpen) {
        if (asked == nullptr) {
            return false;
        }
        world().askCustomPicture({me().id, code_.dataName(group, kMaterialNameTable, 0).value_or(std::string()), draft});
        f.dialogOpen = true;
        return std::nullopt;
    }
    auto answer = world().takeCustomPictureAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    SimObject* canvas = world().find(stackObject());
    if (canvas != nullptr && !(*answer)->name.empty()) {
        const auto& temps = thread_.temps;
        const std::uint32_t table = temps[1] == 2 ? kGlobalGroup : temps[1] == 1 ? code_.semiGlobalGroup(group) : group;
        const std::string mesh = temps[0] < 0 ? std::string() : code_.dataName(table, kMeshGroupNameTable, static_cast<std::size_t>(temps[0])).value_or(std::string());
        const std::string material = content::lotPictureMaterial((*answer)->name);
        world().addLotPicture(std::move(**answer));
        setMaterial(*canvas, {mesh, material});
    }
    return true;
}

// "Novel Writing": Accept puts the five plot pictures in temps 0 to 4 and the cover in temp 5, and is
// true. Cancel is false.
std::optional<bool> Execution::novelDialog(Frame& f) {
    constexpr std::size_t kPlotLength = 5;
    if (!f.dialogOpen) {
        world().askNovel({me().id});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeNovelAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    const auto& plot = (*answer)->plot;
    for (std::size_t i = 0; i < kPlotLength; ++i) {
        thread_.temps[i] = i < plot.size() ? plot[i] : std::int16_t{0};
    }
    thread_.temps[kPlotLength] = (*answer)->cover;
    return true;
}

// The bug collection of the neighbor in temp 0.
std::optional<bool> Execution::bugBoxDialog(Frame& f) {
    if (!f.dialogOpen) {
        world().askBugBox({me().id, thread_.temps[0]});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeBugBoxAnswer(me().id);
    if (answer) {
        f.dialogOpen = false;
    }
    return answer;
}

// Names and keeps the song this Sim composed: its tracks are in temps 1 to 3 and its style in temp 11.
// Accept is true even when they have no room for another song. Cancel is false.
std::optional<bool> Execution::songDialog(Frame& f) {
    if (!f.dialogOpen) {
        world().askSong({me().id});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeSongAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    if (const std::int16_t neighbor = world().neighborIdOf(me()); neighbor != 0) {
        const auto& temps = thread_.temps;
        synth_songs::save(world(), neighbor, {**answer, {temps[1], temps[2], temps[3]}, temps[11]});
    }
    return true;
}

// The business on the lot whose number is in the local that byte 11 names.
std::optional<bool> Execution::businessInfoDialog(const bhav::Instruction& in, Frame& f) {
    if (!f.dialogOpen) {
        const std::size_t local = in.operands[11];
        world().askBusinessInfo({me().id, local < f.locals.size() ? f.locals[local] : 0});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeBusinessInfoAnswer(me().id);
    if (answer) {
        f.dialogOpen = false;
    }
    return answer;
}

// The spell book of the neighbor in temp 0.
std::optional<bool> Execution::spellbookDialog(Frame& f) {
    if (!f.dialogOpen) {
        world().askSpellbook({me().id, thread_.temps[0]});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeSpellbookAnswer(me().id);
    if (answer) {
        f.dialogOpen = false;
    }
    return answer;
}

// What an object costs in a player's shop: with object data 0x6A set, the price its owner gave it (data
// table 1, value 1) or else its catalog price. Without it, what the object sells for.
static std::int32_t shopPrice(const SimObject& object, const ObjectType* type) {
    constexpr std::uint32_t kPriceTable = 1;
    if (object.data[shop::kFlagsField] == 0) {
        return saleValue(object);
    }
    if ((object.data[shop::kFlagsField] & shop::kForSale) != 0) {
        if (const auto table = object.dataTables.find(kPriceTable); table != object.dataTables.end()) {
            if (const auto price = table->second.values.find(DataValue::ofInt(1)); price != table->second.values.end()) {
                return wholeNumber(price->second);
            }
        }
    }
    return type != nullptr ? type->definition.field(objd::field::kPrice) : 0;
}

// Lists what the stack object's object array 0 holds, for a rack's customer to pick from. Temp 0 of 1
// shows the prices and temp 1 of 1 allows several picks. A shop has its stock in temp 2 and the most
// it holds in temp 3. OK leaves the picks in the array and puts -1 in place of the rest.
std::optional<bool> Execution::rackDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        const auto answer = world().takeRackAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        if (stack != nullptr && !stack->arrays.empty()) {
            for (std::int16_t& object : stack->arrays[0]) {
                if (std::find((*answer)->begin(), (*answer)->end(), object) == (*answer)->end()) {
                    object = -1;
                }
            }
        }
        return true;
    }
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    World::RackRequest request;
    request.asker = me().id;
    request.showsPrices = thread_.temps[0] == 1;
    request.several = thread_.temps[1] == 1;
    request.shop = in.operands[5] == kShopMagazineRack || in.operands[5] == kShopVideoGameRack;
    request.stock = thread_.temps[2];
    request.mostStock = thread_.temps[3];
    for (const std::int16_t id : stack->arrays[0]) {
        if (const SimObject* object = world().find(id)) {
            const ObjectType* type = code_.objectType(object->definition.guid());
            const std::int32_t price = request.shop ? shopPrice(*object, type) : type != nullptr ? type->definition.field(objd::field::kPrice) : 0;
            request.items.push_back({id, object->definition.guid(), price});
        }
    }
    world().askRack(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// The neighbor in the stack object picks a college major, a global object whose GUID goes to person
// data 0xAA (low half) and 0xAB.
std::optional<bool> Execution::majorDialog(Frame& f) {
    constexpr std::size_t kMajorLow = 0xAA, kMajorHigh = 0xAB;
    const std::int16_t neighbor = stackObject();
    if (!f.dialogOpen) {
        if (neighbor == 0 || world().neighborPersonData(neighbor) == nullptr) {
            return false;
        }
        world().askMajor({me().id, neighbor});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeMajorAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    const auto set = [&](auto& data) {
        if (data.size() > kMajorHigh) {
            data[kMajorLow] = static_cast<std::int16_t>(**answer & 0xFFFF);
            data[kMajorHigh] = static_cast<std::int16_t>(**answer >> 16);
        }
    };
    if (auto* data = world().neighborPersonData(neighbor)) {
        set(*data);
    }
    world().nextAfter(0, [&](const SimObject& o) {
        if (o.isPerson() && world().neighborIdOf(o) == neighbor) {
            set(world().find(o.id)->personData);
            return true;
        }
        return false;
    });
    return true;
}

// The price of the stack object, kept in its data table 1 as the price (key 1) and the price without
// a markup (key 2), or an employee's wage. On opening, temp 0 is 1 for a window that also takes a typed
// price, and temp 1 is 1 when OK puts the price in the table and in temps 0 (ten thousands) and 1.
// Otherwise OK puts the picked level's markup in temp 0. A wage opens with its level, from 0, in temp 0
// and the fair wage in temp 1, and OK puts the new level in temp 0.
std::optional<bool> Execution::priceDialog(Frame& f, bool wage) {
    constexpr std::uint32_t kPriceTable = 1;
    constexpr std::uint16_t kMarkups = 0x0158, kWageLevels = 0x015F;
    constexpr int kAverage = 4;
    using Request = World::PriceRequest;
    SimObject* stack = world().find(stackObject());
    const std::vector<std::int16_t>* levels = code_.constants(kGlobalGroup, wage ? kWageLevels : kMarkups);
    DataValue* price = nullptr;
    std::int32_t base = 0;
    if (stack != nullptr && !wage) {
        if (const auto table = stack->dataTables.find(kPriceTable); table != stack->dataTables.end()) {
            auto& values = table->second.values;
            const auto kept = values.find(DataValue::ofInt(1)), full = values.find(DataValue::ofInt(2));
            price = kept != values.end() ? &kept->second : nullptr;
            base = full != values.end() ? wholeNumber(full->second) : 0;
        }
    }
    if (f.dialogOpen) {
        const auto answer = world().takePriceAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        const int level = (*answer)->level;
        if (wage) {
            thread_.temps[0] = static_cast<std::int16_t>(level - 1);
        } else if (f.keepsPrice) {
            const std::int32_t value = (*answer)->price;
            if (price != nullptr) {
                switch (price->kind) {
                case DataValue::Kind::Float: *price = DataValue::ofFloat(static_cast<float>(value)); break;
                case DataValue::Kind::Unsigned: price->u = static_cast<std::uint32_t>(value); break;
                default: *price = DataValue::ofInt(value); break;
                }
                stack->dataTablesChanged = true;
            }
            thread_.temps[0] = static_cast<std::int16_t>(value / 10000);
            thread_.temps[1] = static_cast<std::int16_t>(value % 10000);
        } else if (levels != nullptr && level >= 1 && static_cast<std::size_t>(level) <= levels->size()) {
            thread_.temps[0] = (*levels)[static_cast<std::size_t>(level - 1)];
        }
        return true;
    }
    if (stack == nullptr) {
        return false;
    }
    Request request;
    request.asker = me().id;
    request.object = stack->id;
    for (std::size_t i = 0; i < request.factors.size(); ++i) {
        const float percent = levels != nullptr && i < levels->size() ? static_cast<float>((*levels)[i]) * 0.01f : 0.0f;
        request.factors[i] = wage ? percent : percent + 1.0f;
    }
    if (wage) {
        request.kind = Request::Kind::Wage;
        request.base = thread_.temps[1];
        request.level = std::clamp<int>(thread_.temps[0] + 1, 1, content::kPriceLevels);
        request.price = content::priceAt(request.base, request.factors[static_cast<std::size_t>(request.level - 1)]);
    } else {
        const bool typed = thread_.temps[0] == 1;
        f.keepsPrice = thread_.temps[1] == 1;
        request.kind = typed ? Request::Kind::Price : Request::Kind::Markup;
        request.base = base;
        request.price = price != nullptr ? wholeNumber(*price) : 0;
        request.level = content::priceLevel(base, request.price, request.factors);
        if (!typed && request.level == content::kCustomPrice) {
            request.level = kAverage;
            request.price = content::priceAt(base, request.factors[kAverage - 1]);
        }
    }
    world().askPrice(request);
    f.dialogOpen = true;
    return std::nullopt;
}

// The neighbor in the stack object picks an aspiration, two turn-ons and a turn-off. There is no
// Cancel. Once they are picked they become the Sim's. It is true at once for a Sim who isn't on the lot.
std::optional<bool> Execution::aspirationDialog(Frame& f, bool turnOnsOnly) {
    const std::int16_t neighbor = stackObject();
    SimObject* person = nullptr;
    world().nextAfter(0, [&](const SimObject& o) {
        if (o.isPerson() && world().neighborIdOf(o) == neighbor) {
            person = world().find(o.id);
            return true;
        }
        return false;
    });
    if (f.dialogOpen) {
        const auto answer = world().takeAspirationAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer && person != nullptr) {
            lifetime_benefits::setPrimary(world(), *person, neighbor, (*answer)->aspiration);
            const auto on = content::turnOnBits(std::span((*answer)->turnOns).first(2));
            const auto off = content::turnOnBits(std::span((*answer)->turnOns).last(1));
            for (std::size_t i = 0; i < content::kTurnOnGroups.size(); ++i) {
                const auto& group = content::kTurnOnGroups[i];
                if (std::max(group.turnOns, group.turnOffs) < person->personData.size()) {
                    person->personData[group.turnOns] = on[i];
                    person->personData[group.turnOffs] = off[i];
                }
            }
        }
        return true;
    }
    if (person == nullptr || neighbor == 0) {
        return true;
    }
    world().askAspiration({me().id, neighbor, turnOnsOnly});
    f.dialogOpen = true;
    return std::nullopt;
}

// The object type picker (type 0x34) lists the object types whose GUIDs the stack object's object
// array 0 holds, each as its low then its high half, and waits for the pick: false for Cancel. OK
// empties the array and puts the picked GUID there, low half then high, and is true. Byte 6 numbers
// its title and bytes 13-14 its caption, in the string table the phone book's texts come from.
std::optional<bool> Execution::typePickerDialog(const bhav::Instruction& in, Frame& f) {
    SimObject* stack = world().find(stackObject());
    if (f.dialogOpen) {
        const std::optional<std::uint32_t> answer = world().takeTypePickerAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (*answer == 0) {
            return false;
        }
        if (stack != nullptr && !stack->arrays.empty()) {
            stack->arrays[0] = {static_cast<std::int16_t>(*answer & 0xFFFF), static_cast<std::int16_t>(*answer >> 16)};
        }
        return true;
    }
    if (stack == nullptr || stack->arrays.empty()) {
        throw Stop{Outcome::Error, "bad object array", "Dialog picker"};
    }
    const auto& list = stack->arrays[0];
    std::vector<std::uint32_t> types;
    for (std::size_t i = 0; i + 1 < list.size(); i += 2) {
        types.push_back(static_cast<std::uint16_t>(list[i]) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(list[i + 1])) << 16);
    }
    const auto& o = in.operands;
    const std::uint32_t owner = f.codeOwner;
    const std::uint32_t textGroup = (o[8] & 0x01) ? code_.semiGlobalGroup(owner) : (o[8] & 0x40) ? kGlobalGroup : ownTexts(f);
    world().askTypePicker({me().id, std::move(types), textGroup, o[6], static_cast<std::uint16_t>(o[13] | o[14] << 8)});
    f.dialogOpen = true;
    return std::nullopt;
}

// Change Appearance (type 0x15) opens the appearance editor on me and waits: true for OK, false
// for Cancel. The mirror's script registers the new look only on true. Temp 0 of 1 opens it as
// Perform Plastic Surgery.
std::optional<bool> Execution::changeAppearanceDialog(Frame& f) {
    if (f.dialogOpen) {
        const std::optional<bool> answer = world().takeChangeAppearanceAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    world().askChangeAppearance({me().id, thread_.temps[0] == 1});
    f.dialogOpen = true;
    return std::nullopt;
}

// Plan Outfit (type 0x11) opens the outfit planner on me for the category temp 0 numbers and waits:
// true for OK, false for Cancel or an OK that changed nothing.
std::optional<bool> Execution::planOutfitDialog(Frame& f) {
    if (f.dialogOpen) {
        const std::optional<bool> answer = world().takePlanOutfitAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    constexpr std::int16_t kSameAsEveryday = 6;
    const std::int16_t number = thread_.temps[0] == kSameAsEveryday ? 0 : thread_.temps[0];
    world().askPlanOutfit({me().id, SimObject::OutfitChange{number, std::nullopt}.categoryFlag()});
    f.dialogOpen = true;
    return std::nullopt;
}

namespace {

// Where the ten thousands of the price and value are in a rack's locals.
constexpr std::size_t kSuggestTenThousands = 3, kShopTenThousands = 5;

// Outfit number 6 is everyday, as 0 is.
std::int16_t outfitNumber(std::int32_t number) {
    constexpr std::int32_t kSameAsEveryday = 6;
    return number == kSameAsEveryday ? std::int16_t{0} : static_cast<std::int16_t>(number);
}

// The local `i` places after the one a rack's Dialog names in byte 11, 0 when the tree has fewer.
std::int32_t rackLocal(const bhav::Instruction& in, const Frame& f, std::size_t i) {
    const std::size_t at = in.operands[11] + i;
    return at < f.locals.size() ? f.locals[at] : 0;
}

} // namespace

// Suggest an Outfit (type 0x31) opens on me, a shopper, and waits: true for OK, false for Cancel.
// Five locals from the one byte 11 numbers give the outfit's number (6 counts as 0), then the last
// four digits of a piece's price and of its value to the shop, then their ten thousands. OK keeps the
// pieces on a shopping token in the lot's inventory and puts how many were added in temp 0.
std::optional<bool> Execution::suggestOutfitDialog(const bhav::Instruction& in, Frame& f) {
    if (f.dialogOpen) {
        const auto answer = world().takeSuggestOutfitAnswer(me().id);
        if (!answer) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (!*answer) {
            return false;
        }
        const auto choice = rackChoice(in, f, kSuggestTenThousands);
        const auto lot = world().lotNumber();
        Inventory* inventory = lot && choice.buyer != 0 ? world().inventory(InventoryKind::Lot, *lot) : nullptr;
        if (inventory != nullptr) {
            thread_.temps[0] = static_cast<std::int16_t>(storeSuggestedClothes(*inventory, choice, **answer));
        }
        return true;
    }
    thread_.temps[0] = 0;
    world().askSuggestOutfit({me().id, rackChoice(in, f, kSuggestTenThousands)});
    f.dialogOpen = true;
    return std::nullopt;
}

// What a rack's locals say, from the one byte 11 numbers: the outfit's number, then the last four
// digits of a piece's price and of its value. `tenThousands` places further are the ten thousands of both.
ClothingChoice Execution::rackChoice(const bhav::Instruction& in, const Frame& f, std::size_t tenThousands) {
    constexpr std::int32_t kTenThousand = 10000;
    const auto local = [&](std::size_t i) { return rackLocal(in, f, i); };
    ClothingChoice choice;
    choice.buyer = world().neighborIdOf(me());
    choice.outfit = outfitNumber(local(0));
    choice.category = SimObject::OutfitChange{choice.outfit, std::nullopt}.categoryFlag();
    choice.price = local(1) % kTenThousand + local(tenThousands) * kTenThousand;
    choice.value = local(2) % kTenThousand + local(tenThousands + 1) * kTenThousand;
    return choice;
}

// Whether a Dialog is for a rack in a player's shop, where pieces are paid for at the register. Buy
// Collar has one type for both, and its first local says so.
bool Execution::inPlayersShop(const bhav::Instruction& in, const Frame& f) {
    const std::uint8_t type = in.operands[5];
    return type == kShopForClothes || type == kShopForJewelry || (type == kBuyCollar && rackLocal(in, f, 0) != 0);
}

namespace {

// The outfit category the sewing machine's window shows for a script's number: 1 everyday, 2 swimwear,
// 3 athletic, 4 formal, 5 sleepwear and 6 underwear, or the same from 11 up. Others are everyday too.
std::uint16_t sewnCategory(std::int16_t number) {
    constexpr std::array<std::uint16_t, 6> kFlags{0x01, 0x08, 0x200, 0x20, 0x10, 0x40};
    constexpr std::int16_t kSecondSet = 10;
    const int at = (number > kSecondSet ? number - kSecondSet : number) - 1;
    return at >= 0 && at < static_cast<int>(kFlags.size()) ? kFlags[static_cast<std::size_t>(at)] : kFlags[0];
}

} // namespace

// "Sew Clothing" (type 0x4D): temp 0 is the category's number. True for OK, with the picked outfit's
// resource key in temps 2 to 7, from its instance to its type.
std::optional<bool> Execution::sewClothesDialog(Frame& f) {
    auto& temps = thread_.temps;
    if (!f.dialogOpen) {
        World::BuyClothesRequest request;
        request.asker = me().id;
        request.sewing = true;
        request.choice.category = sewnCategory(temps[0]);
        world().askBuyClothes(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeBuyClothesAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer || (*answer)->empty()) {
        return false;
    }
    putOutfitInTemps((*answer)->front());
    return true;
}

// "Try On" (type 0x14) at a clothing rack: temp 0 is the outfit category to pick for, with the try-on
// outfit itself (6) counting as everyday. True for OK, once the app has put the pieces in the Sim's
// try-on outfit, which the script then changes the Sim into.
std::optional<bool> Execution::tryOnDialog(Frame& f) {
    constexpr std::int16_t kTryOnOutfit = 6;
    if (!f.dialogOpen) {
        World::BuyClothesRequest request;
        request.asker = me().id;
        request.tryOn = true;
        request.choice.outfit = thread_.temps[0] == kTryOnOutfit ? std::int16_t{0} : thread_.temps[0];
        request.choice.category = SimObject::OutfitChange{request.choice.outfit, std::nullopt}.categoryFlag();
        world().askBuyClothes(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeBuyClothesAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    return answer->has_value();
}

// "Custom Clothing" (type 0x4E): temps 4 and 5 are the age and gender flags to sew for. True for OK, with
// the new outfit's resource key in temps 2 to 7, as in "Sew Clothing".
std::optional<bool> Execution::customClothingDialog(Frame& f) {
    if (!f.dialogOpen) {
        const auto flags = [&](std::size_t temp) { return static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[temp])); };
        world().askCustomClothing({me().id, flags(4), flags(5)});
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeCustomClothingAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (*answer) {
        putOutfitInTemps(**answer);
    }
    return answer->has_value();
}

// Buy Clothing (types 0x10 and 0x2E), Buy Jewelry (0x0C and 0x2C) or Buy Collar (0x36) opens on me and
// waits: true for OK, false for Cancel. On community lots no player owns, the outfit's number and a
// piece's price come from temps 0 and 1, and OK pays for the cart, which joins the household's
// wardrobe. In a player's shop the settings are seven locals from the one byte 11 numbers. OK keeps the
// cart on a shopping token and puts how many pieces were added in temp 0, below 0 when some were put
// back. Buy Collar takes a piece's price from its locals and sets temp 0 in both kinds of shop.
std::optional<bool> Execution::buyClothesDialog(const bhav::Instruction& in, Frame& f) {
    const bool shop = inPlayersShop(in, f);
    const bool collars = in.operands[5] == kBuyCollar;
    if (!f.dialogOpen) {
        auto request = buyClothesRequest(in, f);
        if (shop && !collars) {
            thread_.temps[0] = 0;
        }
        world().askBuyClothes(std::move(request));
        f.dialogOpen = true;
        return std::nullopt;
    }
    const auto answer = world().takeBuyClothesAnswer(me().id);
    if (!answer) {
        return std::nullopt;
    }
    f.dialogOpen = false;
    if (!*answer) {
        return false;
    }
    const std::vector<scenegraph::Link>& cart = **answer;
    const ClothingChoice choice = buyClothesRequest(in, f).choice;
    if (shop) {
        const auto lot = world().lotNumber();
        if (Inventory* inventory = lot && choice.buyer != 0 ? world().inventory(InventoryKind::Lot, *lot) : nullptr) {
            thread_.temps[0] = static_cast<std::int16_t>(storeClothesCart(*inventory, choice, cart));
        }
        return true;
    }
    if (collars) {
        thread_.temps[0] = static_cast<std::int16_t>(cart.size());
    }
    if (cart.empty()) {
        return true;
    }
    constexpr std::size_t kFamily = 0x3D;
    constexpr std::int32_t kOtherExpenses = 6;
    const auto family = static_cast<std::uint32_t>(static_cast<std::uint16_t>(me().personData[kFamily]));
    for (const auto& piece : cart) {
        world().addToFamilyWardrobe(family, piece);
    }
    spendFunds(world_, globals_, kOtherExpenses, std::int64_t{choice.price} * static_cast<std::int64_t>(cart.size()));
    return true;
}

World::BuyClothesRequest Execution::buyClothesRequest(const bhav::Instruction& in, const Frame& f) {
    World::BuyClothesRequest request;
    request.asker = me().id;
    request.shop = inPlayersShop(in, f);
    request.jewelry = in.operands[5] == kBuyJewelry || in.operands[5] == kShopForJewelry;
    request.collars = in.operands[5] == kBuyCollar;
    if (request.collars) {
        request.choice = rackChoice(in, f, kShopTenThousands);
        request.choice.outfit = 0;
        request.choice.category = 1;
        request.choice.collar = true;
        if (!request.shop) {
            return request;
        }
    } else if (!request.shop) {
        request.choice.buyer = world().neighborIdOf(me());
        request.choice.outfit = outfitNumber(thread_.temps[0]);
        request.choice.category = SimObject::OutfitChange{request.choice.outfit, std::nullopt}.categoryFlag();
        request.choice.price = thread_.temps[1];
        return request;
    }
    constexpr std::size_t kStock = 3, kMostStock = 4;
    if (!request.collars) {
        request.choice = rackChoice(in, f, kShopTenThousands);
    }
    request.stock = rackLocal(in, f, kStock);
    request.mostStock = rackLocal(in, f, kMostStock);
    const auto lot = world().lotNumber();
    if (const Inventory* inventory = lot ? world().inventory(InventoryKind::Lot, *lot) : nullptr) {
        request.cart = clothesCart(*inventory, request.choice);
    }
    return request;
}

// Plan Business Outfit (type 0x29) opens on me and waits: true for OK, false for Cancel. OK puts the
// number of the outfit in my person data 0x69 first.
std::optional<bool> Execution::businessOutfitDialog(Frame& f) {
    if (f.dialogOpen) {
        const std::optional<bool> answer = world().takeBusinessOutfitAnswer(me().id);
        if (answer) {
            f.dialogOpen = false;
        }
        return answer;
    }
    world().askBusinessOutfit({me().id});
    f.dialogOpen = true;
    return std::nullopt;
}

// The message box (types 0, 1, 2 and 4) shows a title over a text with OK, Yes and No, or Yes, No
// and Cancel, and waits for a button. Its texts are entries of string table 0x12D, from 1: the text
// bytes 13-14, the title byte 6 (none for 0), the buttons bytes 3, 4 and 0 (with byte 2 as the high
// byte). They come from the code owner's own group, even when the tree is semi-global, from its
// semi-global group with byte 8 bit 0, or from the globals with bit 6. So a career's chance card,
// run by the careers' semi-global code, shows the career object's own texts. Byte 8 bits 1-5 take
// the text, the buttons and the title from temps 0-4 instead. A text that is missing leaves the
// button its usual caption. Tokens are filled in every text. Byte 7 bits 1-3 pick the picture: 0
// what the text's tokens name, else the stack object (a Sim's portrait, a multi-tile object's
// lead), 2 the portrait of the neighbor whose id the stack object id holds, others none. The first
// button is true and the others false. For type 2 the second puts 0 and the third 1 in the temp
// byte 7 names.
std::optional<bool> Execution::messageDialog(const bhav::Instruction& in, Frame& f, std::int16_t& answerTemp) {
    const auto& o = in.operands;
    const std::uint8_t type = o[5];
    if (f.dialogOpen) {
        const std::optional<std::uint8_t> button = world().takeMessageAnswer(me().id);
        if (!button) {
            return std::nullopt;
        }
        f.dialogOpen = false;
        if (type == kYesNoCancel && *button > 0) {
            answerTemp = *button == 1 ? 0 : 1;
        }
        return *button == 0;
    }
    const std::uint8_t flags = o[8];
    const std::uint32_t textGroup = (flags & 0x01) ? code_.semiGlobalGroup(f.codeOwner) : (flags & 0x40) ? kGlobalGroup : ownTexts(f);
    auto number = [&](int fromTemp, std::uint16_t operand) {
        return (flags & fromTemp) ? static_cast<std::uint16_t>(thread_.temps[static_cast<std::size_t>(std::countr_zero(static_cast<unsigned>(fromTemp)) - 1)])
                                  : operand;
    };
    TokenPicture picture;
    auto text = [&](std::uint16_t n) {
        constexpr std::uint16_t kDialogTexts = 0x12D;
        auto found = n != 0 ? code_.string(textGroup, kDialogTexts, n - 1u) : std::nullopt;
        picture = {};
        return found ? expandTokens(std::move(*found), f, picture) : std::string{};
    };
    World::MessageRequest request;
    request.asker = me().id;
    request.type = type;
    const std::size_t buttons = type == kYesNoCancel ? 3 : type == kYesNo ? 2 : 1;
    const std::array<std::uint16_t, 3> buttonNumbers{number(0x04, o[3]), number(0x08, o[4]), number(0x20, static_cast<std::uint16_t>(o[0] | o[2] << 8))};
    for (std::size_t i = 0; i < buttons; ++i) {
        request.buttons.push_back(text(buttonNumbers[i]));
    }
    request.title = text(number(0x10, o[6]));
    request.message = text(number(0x02, static_cast<std::uint16_t>(o[13] | o[14] << 8)));
    constexpr std::uint8_t kPictureMode = 0x0E, kNeighborPicture = 0x04;
    if ((o[7] & kPictureMode) == kNeighborPicture) {
        if (world().neighbor(stackObject()) != nullptr) {
            request.pictureNeighbor = stackObject();
        }
    } else if ((o[7] & kPictureMode) == 0) {
        if (picture.neighbor == 0 && picture.objectType == 0) {
            if (const SimObject* stack = world().find(stackObject())) {
                picture = pictureOf(*stack);
            }
        }
        request.pictureNeighbor = picture.neighbor;
        request.pictureType = picture.objectType;
    }
    world().askMessage(std::move(request));
    f.dialogOpen = true;
    return std::nullopt;
}

// Camera Control: true at once while Camera Busy counts down. Otherwise Camera Busy becomes bytes 0-1
// (temp 0 with flag 0x20) and it waits a tick. Then the speed goes to normal, unless flag 0x40 is
// set, and by the flags in byte 4 the view goes to the stack object (0x08), the picture-in-picture
// window shows it (0x01) or that window closes (neither). A tick later it is true. Byte 3 is the zoom
// the view takes, which the window alone doesn't change. With the stack object off the lot the window
// closes and it is true at once.
std::optional<bool> Execution::cameraControl(const bhav::Instruction& in, Frame& f) {
    constexpr std::uint8_t kShow = 0x01, kGo = 0x08, kBusyFromTemp = 0x20, kKeepSpeed = 0x40;
    const auto& o = in.operands;
    const std::uint8_t flags = o[4];
    if (f.cameraStep == 0) {
        if (globals_[global::kCameraBusy] != 0) {
            return true;
        }
        globals_[global::kCameraBusy] = (flags & kBusyFromTemp) ? thread_.temps[0] : static_cast<std::int16_t>(o[0] | o[1] << 8);
        globals_[global::kCameraStarted] = 1;
        f.cameraStep = 1;
        return std::nullopt;
    }
    if (f.cameraStep == 1) {
        const SimObject* stack = world().findIncludingRemoved(stackObject());
        if (stack == nullptr) {
            f.cameraStep = 0;
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(stackObject())};
        }
        if (!(flags & kKeepSpeed)) {
            setSpeed(globals_, static_cast<std::int16_t>(Speed::Normal));
        }
        CameraCommand command{CameraCommand::What::Hide, stack->id, std::nullopt};
        if (stack->x != kOffLot && stack->y != kOffLot) {
            using Zoom = CameraCommand::Zoom;
            command.what = (flags & kGo) ? CameraCommand::What::Go : (flags & kShow) ? CameraCommand::What::Show : CameraCommand::What::Hide;
            if (command.what != CameraCommand::What::Show) {
                command.zoom = o[3] == 1 ? Zoom::Far : o[3] == 2 ? Zoom::Middle : Zoom::Near;
            }
            f.cameraStep = 2;
            world().askCamera(command);
            return std::nullopt;
        }
        world().askCamera(command);
    }
    f.cameraStep = 0;
    return true;
}

void Execution::setMaterial(SimObject& object, MaterialChange change) {
    if (!object.materialChanges.empty() && object.materialChanges.back() == change) {
        return;  // some objects set the same material every few ticks
    }
    putMaterial(world(), object, std::move(change), true);
}

// The centre of the tile next to `sim` the way (its direction + `turn`) points, on its level, as
// Create Object placement 9 puts things: the game turns a step of (0, -1) by even directions only, so
// an odd one is `sim`'s own tile. Nothing off the lot or with a wall or fence between the two tiles.
std::optional<Execution::CreateSpot> Execution::tileBeside(const SimObject& sim, std::int16_t turn) {
    if (sim.x == kOffLot || sim.y == kOffLot) {
        return std::nullopt;
    }
    const int way = (sim.data[kDirectionField] + turn) & 7;
    constexpr int kStepX[] = {0, 0, 1, 0, 0, 0, -1, 0}, kStepY[] = {-1, 0, 0, 0, 1, 0, 0, 0};
    const int x = static_cast<int>(std::floor(sim.x / 65536.0)) + kStepX[way];
    const int y = static_cast<int>(std::floor(sim.y / 65536.0)) + kStepY[way];
    if (!onLotTile(sim.level, x, y)) {
        return std::nullopt;
    }
    // BUGFIX: the game never looks at the new tile's side towards lower x, so a Sim facing higher x puts
    // things (and falls, when it passes out) on the far side of a wall. All four sides are looked at.
    constexpr std::array<std::uint8_t, 4> kSideFacingSim{WallTiles::kHighY, WallTiles::kLowX, WallTiles::kLowY, WallTiles::kHighX};
    if (way % 2 == 0 && (world().snapWalls().at(sim.level - 1, x, y) & kSideFacingSim[static_cast<std::size_t>(way / 2)]) != 0) {
        return std::nullopt;
    }
    return CreateSpot{x << 16 | 0x8000, y << 16 | 0x8000, sim.level,
                      Tile{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(sim.level)}};
}

bool Execution::onLotTile(std::int32_t level, int x, int y) {
    constexpr int kMaxTile = 255;
    if (x < 0 || y < 0 || x > kMaxTile || y > kMaxTile) {
        return false;
    }
    const RoomMap& rooms = world().rooms();
    return rooms.width() == 0 || rooms.roomAtPosition(level - 1, static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f) != RoomMap::kNoRoom;
}

// Create Object's tile tests on the spot's tile (flags byte 5): 0x08 refuses a tile with any object
// on it, 0x01 one with an object of the same type.
bool Execution::tileRefuses(const CreateSpot& spot, std::uint8_t flags, std::uint32_t guid) {
    if ((flags & (kCreateDoNotDuplicate | kCreateFailIfTileOccupied)) == 0) {
        return false;
    }
    const Tile tile = spot.tile.value_or(Tile{static_cast<std::uint8_t>(spot.x >> 16), static_cast<std::uint8_t>(spot.y >> 16),
                                              static_cast<std::uint8_t>(spot.level)});
    bool occupied = false, duplicate = false;
    world().nextAfter(std::numeric_limits<std::int16_t>::min(), [&](const SimObject& o) {
        if (!o.removed && standsOnTile(o, tile)) {
            occupied = true;
            duplicate |= o.definition.guid() == guid;
        }
        return false;
    });
    return ((flags & kCreateFailIfTileOccupied) && occupied) || ((flags & kCreateDoNotDuplicate) && duplicate);
}

// The point one whole tile in front of `ref` (along its facing: 0 towards lower y, 2 towards higher
// x), on its level, as the game measures it from `ref`'s exact place, not its tile's centre. None
// when that point's tile is off the lot or, with `sameRoom`, the point is in a room other than
// `ref`'s.
std::optional<Execution::CreateSpot> Execution::tileInFront(const SimObject* ref, bool sameRoom) {
    constexpr std::size_t kRoomField = 0x1D;
    constexpr std::int32_t kTile = 65536, kMaxTile = 255;
    static constexpr std::array<std::pair<int, int>, 8> kSteps{{{0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}}};
    if (ref == nullptr || ref->x == kOffLot || ref->y == kOffLot) {
        return std::nullopt;
    }
    const auto [dx, dy] = kSteps[static_cast<std::size_t>(ref->data[kDirectionField] & 7)];
    const std::int64_t px = static_cast<std::int64_t>(ref->x) + dx * kTile, py = static_cast<std::int64_t>(ref->y) + dy * kTile;
    const std::int64_t x = px >> 16, y = py >> 16;
    if (x < 0 || y < 0 || x > kMaxTile || y > kMaxTile) {
        return std::nullopt;
    }
    const RoomMap& rooms = world().rooms();
    if (sameRoom && rooms.width() > 0) {
        const std::int32_t room = rooms.roomAtPosition(ref->level - 1, static_cast<float>(px) / kTile, static_cast<float>(py) / kTile);
        if (room == RoomMap::kNoRoom || room != ref->data[kRoomField]) {
            return std::nullopt;
        }
    }
    return CreateSpot{static_cast<std::int32_t>(px), static_cast<std::int32_t>(py), ref->level,
                      Tile{static_cast<std::uint8_t>(x), static_cast<std::uint8_t>(y), static_cast<std::uint8_t>(ref->level)}};
}

// Food reads the birth date to tell how old it is, and the object reset keeps it.
void stampBirth(SimObject& created, std::span<const std::int16_t> globals) {
    created.data[0x2D] = globals[global::kYear];
    created.data[0x2E] = globals[global::kMonth];
    created.data[0x2F] = globals[global::kDayOfMonth];
    created.data[0x18] = globals[global::kHour];
    created.data[0x15] = globals[global::kMinute];
}

void giveValue(SimObject& created) {
    constexpr std::size_t kCurrentValueField = 0x29;
    created.data[kCurrentValueField] = static_cast<std::int16_t>(created.definition.field(objd::field::kPrice));
}

std::vector<SimObject*> makeParts(World& world, CodeSource& code, const ObjectType& master, std::span<const std::int16_t> globals) {
    constexpr std::size_t kCurrentValueField = 0x29;
    const std::vector<const ObjectType*> types = code.multiTileParts(master);
    std::vector<SimObject*> parts;
    parts.reserve(types.size());
    for (const ObjectType* type : types) {
        parts.push_back(&world.create(type->group, type->definition, containerSlotsOf(code, *type)));
        parts.back()->data[kTargetSlotCountField] = targetSlotCount(*type);
        parts.back()->data[kSemiAttributeCountField] = semiAttributeCount(code, *type);
        stampBirth(*parts.back(), globals);
        parts.back()->data[kRoomDataField] = -1;
    }
    if (!parts.empty()) {
        for (SimObject* part : parts) {
            part->data[kLeadTileField] = parts.front()->id;
        }
        parts.front()->data[kCurrentValueField] = static_cast<std::int16_t>(master.definition.field(objd::field::kPrice));
    }
    return parts;
}

void Execution::stampBirth(SimObject& created) const {
    vm_detail::stampBirth(created, globals_);
}

// The outfit check before a neighbor's Sim of GUID `guid` is made. Pets (person data 0xBA, the
// species) and servos are left out.
void Execution::checkNeighborOutfits(std::uint32_t guid) {
    const auto& check = world().neighborOutfitCheck();
    const std::int16_t neighbor = world().neighborIdWithGuid(guid);
    const SavedNeighbor* saved = neighbor != 0 ? world().neighbor(neighbor) : nullptr;
    if (!check || saved == nullptr || (saved->personData.size() > kSpeciesPersonData && saved->personData[kSpeciesPersonData] != 0)) {
        return;
    }
    if (const ObjectType* type = code_.objectType(guid); type != nullptr && isServo(*type, globals_)) {
        return;
    }
    check(neighbor);
}

// Create New Object Instance. Bytes 0-3 GUID, byte 4 where, byte 5 flags, byte 6 local, byte 9 slot,
// byte 10 more flags. With flag 0x04 it is the Sim of the neighbor id in the stack object (GUID and
// flags 0x40 and 0x80 unused). Flag 0x40 takes the type from my Temporary Token, and flag 0x80 from
// temps 0 and 1. Flag 0x20 turns it to face as the stack object does, before it is put anywhere. The
// new object becomes the stack object. Placements (byte 4):
// - 1 "on top of me" and 2 "in my hand": both into my slot 0.
// - 4 and 0xA: into slot byte 9 of the stack object or the object in temp 0 (false without one).
// - 0: in front of me. 3: in front of the stack object, in its room (see tileInFront).
// - 9: next to me (see tileBeside, turn in local byte 10).
// - 5 "underneath me": my exact place and level, false while I am off the lot.
// - "below object in local" or "in param 0": that object's exact place, false without one.
// - "out of world".
// The spot's tile, or the container's, must pass the tile tests (see tileRefuses). An object that
// doesn't fit the slot (see slotRefusal) or the spot is made, started and deleted, and the primitive
// is false.
bool Execution::createObject(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t flags = o[5];
    if ((flags & kCreateFromNeighbor) && !world().neighbors()) {
        throw Stop{Outcome::Unsupported, "Create Object from a neighbor needs the neighborhood", ""};
    }
    if ((flags & kCreatePassObjectIds) && (flags & kCreatePassTemp0)) {
        throw Stop{Outcome::Error, "more than one passing value specified", ""};
    }

    std::uint32_t guid = readGuid(o);
    if (flags & kCreateFromNeighbor) {
        // The neighbor whose id is the stack object: its Sim's type. No such neighbor is false.
        const auto neighborGuid = world().neighborGuid(stackObject());
        if (!neighborGuid) {
            return false;
        }
        guid = *neighborGuid;
        checkNeighborOutfits(guid);
    } else if (flags & kCreateFromInventoryToken) {
        // The type of my Temporary Token, or of its multi-tile master when it names a part.
        guid = me().token.guid;
    } else if (flags & kCreateGuidFromTemps) {
        guid = static_cast<std::uint16_t>(thread_.temps[0]) |
               static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[1])) << 16;
    }
    const ObjectType* type = code_.objectType(guid);
    if (type != nullptr && !(flags & kCreateFromNeighbor) && (flags & kCreateFromInventoryToken)) {
        if (const ObjectType* master = code_.multiTileMaster(*type)) {
            type = master;
        }
    }
    if (type == nullptr) {
        return false;
    }
    const std::uint16_t objectKind = type->definition.field(objd::field::kType);
    if (objectKind == kTemplateObjectType) {
        throw Stop{Outcome::Error, "trying to create instance of template object", hex(guid, 8)};
    }
    if (objectKind == kNotCreatableObjectType) {
        return false;
    }
    std::optional<CreateSpot> spot;
    SimObject* container = nullptr;
    std::size_t slot = 0;
    if (o[4] == kPlaceOnTopOfMe || o[4] == kPlaceInMyHand) {
        container = &me();
    } else if (o[4] == kPlaceInStackObjectSlot || o[4] == kPlaceInSlotOfObjectInTemp0) {
        container = world().findIncludingRemoved(o[4] == kPlaceInStackObjectSlot ? stackObject() : thread_.temps[0]);
        if (container == nullptr) {
            return false;
        }
        slot = o[9];
    }
    if (container != nullptr) {
        if (container->x == kOffLot || container->y == kOffLot) {
            return false;
        }
        spot = CreateSpot{container->x, container->y, container->level,
                          Tile{static_cast<std::uint8_t>(container->x >> 16), static_cast<std::uint8_t>(container->y >> 16),
                               static_cast<std::uint8_t>(container->level)}};
    } else if (o[4] == kPlaceInFrontOfStackObject) {
        spot = tileInFront(world().findIncludingRemoved(stackObject()), true);
        if (!spot) {
            return false;
        }
    } else if (o[4] == kPlaceInFrontOfMe) {
        spot = tileInFront(&me(), false);
        if (!spot) {
            return false;
        }
    } else if (o[4] == kPlaceBesideMe) {
        spot = tileBeside(me(), slotAt(f.locals, o[10], "local"));
        if (!spot) {
            return false;
        }
    } else if (o[4] == kPlaceBelowObjectInLocal || o[4] == kPlaceBelowObjectInParam0) {
        if (o[4] == kPlaceBelowObjectInParam0 && (f.code == nullptr || f.code->argCount == 0)) {
            throw Stop{Outcome::Error, "param out of range", "0"};  // the tree takes no params
        }
        const std::int16_t id = o[4] == kPlaceBelowObjectInParam0 ? slotAt(f.params, 0, "param")
                                                                   : slotAt(f.locals, static_cast<std::int8_t>(o[6]), "local");
        const SimObject* below = id != 0 ? world().findIncludingRemoved(id) : nullptr;
        if (below == nullptr || below->x == kOffLot || below->y == kOffLot) {
            return false;
        }
        spot = CreateSpot{below->x, below->y, below->level, below->tile};
    } else if (o[4] == kPlaceUnderneathMe) {
        const SimObject& self = me();
        if (self.x == kOffLot || self.y == kOffLot) {
            return false;
        }
        spot = CreateSpot{self.x, self.y, self.level,
                          Tile{static_cast<std::uint8_t>(self.x >> 16), static_cast<std::uint8_t>(self.y >> 16),
                               static_cast<std::uint8_t>(self.level)}};
    } else if (o[4] != kPlaceOutOfWorld) {
        // Any other number is the lot's first corner on my level.
        const std::int32_t level = me().level;
        spot = CreateSpot{0, 0, level, Tile{0, 0, static_cast<std::uint8_t>(level)}};
    }
    if (spot && tileRefuses(*spot, flags, type->definition.guid())) {
        return false;
    }
    if (type->definition.isMultiTileMaster()) {
        // No slot takes a multi-tile object.
        if (container != nullptr) {
            return false;
        }
        if (!createParts(*type, spot, flags)) {
            return false;
        }
        if (o[10] & kCreateCopyMaterials) {
            copyMaterials(*world().findIncludingRemoved(stackObject()));  // its own scripts may have removed it
        }
        return true;
    }

    SimObject& created = world().create(type->group, type->definition, containerSlotsOf(code_, *type));
    created.data[kTargetSlotCountField] = targetSlotCount(*type);
    created.data[kSemiAttributeCountField] = semiAttributeCount(code_, *type);
    stampBirth(created);
    // An object made out of the world is in no room, so its room (object data 0x1D) is -1. Scripts
    // such as a Sim's motive checks skip their work while it is.
    if (o[4] == kPlaceOutOfWorld) {
        created.data[kRoomDataField] = -1;
    }
    // The new object runs Init and the first run of its Main, and is then put where it goes, with the
    // Placement and Pickup that runs (see putIntoSlot and putAtSpot).
    if (startCreated) {
        startCreated(created, *type);
    }
    faceLikeStackObject(created, flags);
    if (container != nullptr) {
        if (slotRefusal(created, *container, static_cast<std::int16_t>(slot), true)) {
            world().remove(created);
            return false;
        }
        putIntoSlot(created, *container, static_cast<std::int16_t>(slot));  // a byte, checked against the slots
    } else if (spot) {
        // The spot gets the object placement test first. An object that doesn't fit there is deleted
        // and Create Object is false, as the Pet Cars emitter a car makes under itself is.
        const auto& placementTest = world().objectFits();
        constexpr float kFixed = 65536.0f;
        if (placementTest && !placementTest(created, static_cast<float>(spot->x) / kFixed,
                                            static_cast<float>(spot->y) / kFixed, spot->level,
                                            created.data[kDirectionField])) {
            world().remove(created);
            return false;
        }
        putAtSpot(created, SnapTarget{spot->x, spot->y, spot->level, std::nullopt});
    }
    giveValue(created);
    passToMain(created, flags);
    if (o[10] & kCreateCopyMaterials) {
        copyMaterials(created);
    }
    stackObject() = created.id;
    return true;
}

// Create Object's Copy Materials (byte 10 bit 1): the new object gets the recolours of the object in my temp
// 5.
void Execution::copyMaterials(SimObject& created) {
    const SimObject* from = world().findIncludingRemoved(thread_.temps[5]);
    if (from == nullptr) {
        throw Stop{Outcome::Error, "copy-materials source in temp 5 does not exist", std::to_string(thread_.temps[5])};
    }
    for (const ChosenRecolour& recolour : std::vector(from->recolours)) {
        if (world().giveRecolour() && world().giveRecolour()(created, recolour)) {
            created.recolours.push_back(recolour);
        }
    }
}

// A multi-tile master's type makes its parts, each an object of its own, lead first (see
// CodeSource::multiTileParts). Each part's data 0x13 names the lead, and the lead's current value
// (data 0x29) is the master's price. The lead becomes the stack object. With a spot, the whole object
// must pass the placement test with its lead there, else every part is deleted. False when the master
// has no parts.
bool Execution::createParts(const ObjectType& master, const std::optional<CreateSpot>& spot, std::uint8_t flags) {
    if (code_.multiTileParts(master).empty()) {
        return false;
    }
    const std::vector<SimObject*> parts = makeParts(world(), code_, master, globals_);
    SimObject& lead = *parts.front();
    if (startCreatedParts) {
        startCreatedParts(parts);
    }
    faceLikeStackObject(lead, flags);
    if (spot) {
        const auto& placementTest = world().objectFits();
        constexpr float kFixed = 65536.0f;
        if (placementTest && !placementTest(lead, static_cast<float>(spot->x) / kFixed, static_cast<float>(spot->y) / kFixed, spot->level,
                                            lead.data[kDirectionField])) {
            world().remove(lead);
            return false;
        }
        putAtSpot(lead, SnapTarget{spot->x, spot->y, spot->level, std::nullopt});
    }
    passToMain(lead, flags);
    stackObject() = lead.id;
    return true;
}

// Create Object's flag 0x20. Without a stack object the new object keeps its facing.
void Execution::faceLikeStackObject(SimObject& created, std::uint8_t flags) {
    const SimObject* like = (flags & kCreateFaceLikeStackObject) ? world().findIncludingRemoved(stackObject()) : nullptr;
    if (like != nullptr && like->data[kDirectionField] != created.data[kDirectionField]) {
        turnTo(created, like->data[kDirectionField]);
    }
}

// Flag 0x10 gives the new object's Main my temp 0 as its first parameter. Flag 0x02 gives it my id
// and my stack object. Main has run up to its first wait by now, and a Main without parameters
// gets no value.
void Execution::passToMain(SimObject& created, std::uint8_t flags) {
    if (!(flags & (kCreatePassObjectIds | kCreatePassTemp0)) || created.thread.frames.empty()) {
        return;
    }
    Frame& main = created.thread.frames.front();
    const std::int16_t value = (flags & kCreatePassTemp0) ? thread_.temps[0] : me().id;
    if (main.code && main.code->argCount > 0 && !main.params.empty()) {
        main.params[0] = value;
    }
    if (flags & kCreatePassObjectIds) {
        main.stackObjectId = stackObject();
    }
}

// The condition is read first: owner 0xFFFF is the game's own stop, error 0x5B "Hit Break Point
// Primitive.", even with byte 4 bit 0 ("ignore in release") set, as the global tree "CT - Object Error"
// uses it. Otherwise, unless that bit is set, a non-zero condition is error 0x3E "Tree break encountered."
bool Execution::breakPoint(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto data = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const auto conditionOwner = static_cast<std::uint16_t>(o[2] | o[3] << 8);
    if (conditionOwner == 0xFFFF) {
        throw Stop{Outcome::Error, "Hit Break Point Primitive.", ""};
    }
    if (o[4] & 1) {
        return true;
    }
    if (conditionOwner > 0xFF) {
        throw Stop{Outcome::Error, "illegal owner field in data reference", hex(conditionOwner, 4)};
    }
    if (read(static_cast<std::uint8_t>(conditionOwner), data, f) != 0) {
        throw Stop{Outcome::Error, "Tree break encountered.", ""};
    }
    return true;
}

// The value is the high half of a 32-bit random number times the range. Range 0 writes 0, except
// into a motive, which it leaves as it is.
bool Execution::randomNumber(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const auto destData = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const auto rangeData = static_cast<std::uint16_t>(o[4] | o[5] << 8);
    const std::int16_t range = read(o[6], rangeData, f);
    if (range == 0) {
        const bool motive = o[2] == owner::kMyMotives || o[2] == owner::kStackObjectMotives ||
                            o[2] == owner::kStackObjectMotiveByTemp;
        if (!motive) {
            write(o[2], destData, f, 0);
        }
        return true;
    }
    const auto scaled = static_cast<std::uint64_t>(static_cast<std::uint32_t>(rng_())) *
                        static_cast<std::uint32_t>(static_cast<std::int32_t>(range));
    write(o[2], destData, f, static_cast<std::int16_t>(scaled >> 32));
    return true;
}

// Operands: bytes 0-1 whose (0 mine, 1 the stack object's), bytes 2-3 what (0 graphic, 1 lighting,
// 2 room score). The game only checks them: it updates all three itself when objects change.
bool Execution::refresh(const bhav::Instruction& in) {
    const auto& o = in.operands;
    const auto whose = static_cast<std::int16_t>(o[0] | o[1] << 8);
    const auto what = static_cast<std::int16_t>(o[2] | o[3] << 8);
    if (whose != 0 && whose != 1) {
        throw Stop{Outcome::Error, "bad parameter to the refresh primitive", std::to_string(whose)};
    }
    if (whose == 1 && world().findIncludingRemoved(stackObject()) == nullptr) {
        throw Stop{Outcome::Error, "no stack object present when required", std::to_string(stackObject())};
    }
    if (what < 0 || what > 2) {
        throw Stop{Outcome::Error, "bad parameter to the refresh primitive", std::to_string(what)};
    }
    return true;
}

// Runs a Lua script, returning its result. Entry bytes 2-3 (from 1) of the string table in bytes 0-1
// (0x130) names it, in the code owner's group with byte 4 bit 1, its semi-global group with bit 2,
// else global. Bit 0: the script of that name, else the entry's description is the Lua source (kept
// as "<name>_0x<group>"). Bit 3: three parameters (owner, data) from bytes 6-8, 9-11 and 12-14.
bool Execution::luaScript(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    LuaRuntime* scripts = world().scripts();
    if (scripts == nullptr) {
        throw Stop{Outcome::Unsupported, "Lua scripts are not loaded", ""};
    }
    const std::uint8_t flags = o[4];
    const auto index = static_cast<std::uint16_t>(o[2] | o[3] << 8);
    const std::uint32_t group = (flags & 0x02) ? ownTexts(f) : (flags & 0x04) ? code_.semiGlobalGroup(f.codeOwner) : kGlobalGroup;
    const auto name = index == 0 ? std::nullopt : code_.dataName(group, static_cast<std::uint16_t>(o[0] | o[1] << 8), index - 1u);
    if (!name || name->empty()) {
        throw Stop{Outcome::Error, "Lua script name not found", std::to_string(index)};
    }
    ScriptCall call;
    call.hasParams = (flags & 0x08) != 0;
    if (call.hasParams) {
        for (std::size_t i = 0; i < 3; ++i) {
            call.params[i] = read(o[6 + 3 * i], static_cast<std::uint16_t>(o[7 + 3 * i] | o[8 + 3 * i] << 8), f);
        }
    }
    call.temps = &thread_.temps;
    call.locals = &f.locals;
    call.treeParams = &f.params;
    call.stackObject = stackObject();
    call.runningObject = me_ != nullptr ? me_->id : 0;
    call.runningOnObject = f.runningOnId;
    call.world = &world();
    call.code = &code_;
    call.codeOwner = f.codeOwner;
    call.globals = globals_.data();
    call.globalCount = globals_.size();
    call.testedLine = testedLine;
    if (offered != nullptr) {
        call.offerAction = [this](const std::string& text, const std::array<std::int16_t, 4>& params) { offerAction(text, params); };
    }
    // What a tree run from the script can't run yet stops the caller as itself, not as a script error.
    std::optional<Stop> treeStop;
    call.runTree = [this, &treeStop](const std::string& tree, std::int16_t stack, std::span<const std::int16_t> args, std::uint32_t codeGuid) {
        try {
            return scriptRunTree(tree, stack, args, codeGuid);
        } catch (const Stop& stop) {
            treeStop = stop;
            return -1;
        }
    };
    call.sendMessage = [this, &treeStop](std::uint32_t message, const std::array<std::int16_t, 4>& values) {
        try {
            if (sendMessage) {
                sendMessage(message, values);
            }
        } catch (const Stop& stop) {
            treeStop = stop;
        }
    };
    call.restoreArchive = [this, &treeStop](std::uint32_t archive, std::span<const std::int16_t> params) -> std::int16_t {
        try {
            return restoreArchive(archive, params);
        } catch (const Stop& stop) {
            treeStop = stop;
            return 0;
        }
    };
    call.createObject = [this, &treeStop](std::uint32_t guid) -> std::int16_t {
        try {
            return createOutOfWorld(guid);
        } catch (const Stop& stop) {
            treeStop = stop;
            return 0;
        }
    };
    call.putAndTurn = [this, &treeStop](std::int16_t id, const SnapTarget& target, std::int16_t facing) {
        SimObject* object = world().find(id);
        if (object == nullptr) {
            return;
        }
        try {
            putAtSpot(*object, target);
            turnTo(*object, facing);
        } catch (const Stop& stop) {
            treeStop = stop;
        }
    };
    call.placeNear = [this, &treeStop](std::int16_t id, std::int16_t nearId) {
        SimObject* object = world().find(id);
        const SimObject* near = world().find(nearId);
        if (object == nullptr || near == nullptr) {
            return false;
        }
        try {
            return placeNear(*object, *near);
        } catch (const Stop& stop) {
            treeStop = stop;
            return false;
        }
    };
    call.lotWorth = [this](std::int32_t lot) { return lotWorth(lot, world().lotNumber() == lot); };
    call.copyToArchive = [this](std::int16_t id, int kind, std::int16_t owner) -> std::optional<std::uint32_t> {
        const SimObject* object = world().find(id);
        return object != nullptr ? archiveObject(*object, kind, owner, false, true) : std::nullopt;
    };
    call.showText = [this, &f](ScriptCall::Text text) { scriptNotification(std::move(text), f); };
    call.treeTableChanged = [this](std::int16_t id) {
        if (SimObject* object = world().find(id)) {
            treeTableChanged(*object);
        }
    };
    call.cancelInteraction = [this](std::int16_t id, std::uint32_t interaction) {
        SimObject* sim = world().find(id);
        return sim != nullptr && cancelInteraction(*sim, interaction);
    };
    call.accessibleRooms = [this, &treeStop](std::int16_t id) -> std::set<std::int16_t> {
        SimObject* sim = world().find(id);
        if (sim == nullptr) {
            return {};
        }
        try {
            return accessibleRooms(*sim);
        } catch (const Stop& stop) {
            treeStop = stop;
            return {};
        }
    };
    const auto table = static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const bool ran = (flags & 0x01) != 0
                         ? scripts->run(*name, call)
                         : scripts->runSource(std::format("{}_0x{:08x}", *name, group),
                                              code_.stringDescription(group, table, index - 1u).value_or(""), call);
    if (treeStop) {
        throw *treeStop;
    }
    if (ran) {
        return call.returnValue;
    }
    if (!call.unsupported.empty()) {
        throw Stop{Outcome::Unsupported, "script function not implemented: " + call.unsupported, *name};
    }
    // The game logs a script that raised an object error and the tree goes on, the primitive false.
    if (call.errorCode != 0) {
        ++scripts->scriptErrors;
        scripts->lastScriptError = *name + " " + hex(static_cast<std::uint16_t>(call.errorCode), 2) + " " + call.errorText;
        return false;
    }
    // Most other script errors come from parts of the game's script API the engine lacks:
    // name the missing global when Lua does.
    const auto quote = call.luaError.find("global `");
    if (quote != std::string::npos) {
        const auto end = call.luaError.find('\'', quote);
        throw Stop{Outcome::Unsupported, "script function not implemented: " + call.luaError.substr(quote + 8, end - quote - 8), *name};
    }
    throw Stop{Outcome::Unsupported, "script error: " + call.luaError, *name};
}

int Execution::scriptRunTree(const std::string& name, std::int16_t stackObject, std::span<const std::int16_t> args, std::uint32_t codeGuid) {
    SimObject& self = me();
    const ObjectType* type = code_.objectType(codeGuid != 0 ? codeGuid : self.definition.guid());
    if (type == nullptr) {
        return 0;
    }
    std::optional<std::uint16_t> tree;
    for (const std::uint32_t group : {type->group, code_.semiGlobalGroup(type->group), kGlobalGroup}) {
        if ((tree = code_.behaviorByName(group, name))) {
            break;
        }
    }
    if (!tree) {
        return 0;
    }
    const RunResult r = runOnMe(type->group, *tree, stackObject, args);
    switch (r.outcome) {
    case Outcome::True:
        return 1;
    case Outcome::False:
        return 0;
    case Outcome::Unsupported:
    case Outcome::MissingCode:
        throw Stop{r.outcome, "RunTree " + name + ": " + r.reason, r.detail};
    default:
        self.failedRun = FailedRun{(r.outcome == Outcome::Sleeping ? kCheckTreeBlocked : r.reason + " " + r.detail) + " in " +
                                   hex(r.group, 8) + " " + hex(r.instance, 4) + " at " + std::to_string(r.pc)};
        return 0;
    }
}

// Message: runs objects' message handlers (OBJf entry 0x24) at once on my stack, with the receiver as
// stack object and six values as args. Their results don't count. Operands:
//   byte 15, 1-2  message value 0 (owner, data), value 1 is my stack object, 2 is byte 8,
//                 3 and 4 are (byte 9, 10-11) and (byte 12, 13-14), 5 is my temp 0
//   byte 4        flags: bit 1 one receiver, the object (byte 5, 6-7), true. Bit 0 the room
//                 filter takes (byte 5, 6-7) instead of my room
//   byte 3        who receives otherwise: 0 Sims with person data 0x20 = 0, 2 and 4 with 0x20 = 2,
//                 1, 3 and 5 every Sim, 6 every object that is not a Sim, 7 every object, else nobody
//   byte 0        of those, 0 the ones in my room, 1 on my level, 3 the ones indoors (and off the
//                 lot), 4 the ones outdoors, anything else all of them
// A broadcast is true when anyone received it (a receiver without a handler counts).
bool Execution::message(const bhav::Instruction& in, Frame& f) {
    constexpr std::size_t kMessageHandlerEntry = 0x24;
    constexpr std::size_t kSimKindPersonData = 0x20;
    const auto& o = in.operands;
    const auto data = [&](std::size_t at) { return static_cast<std::uint16_t>(o[at] | o[at + 1] << 8); };
    const std::array<std::int16_t, 6> words{read(o[15], data(1), f), stackObject(), static_cast<std::int16_t>(o[8]),
                                            read(o[9], data(10), f), read(o[12], data(13), f), thread_.temps[0]};
    const auto send = [&](SimObject& receiver) {
        const ObjectType* type = code_.objectType(receiver.definition.guid());
        const auto* functions = type ? code_.objectFunctions(*type) : nullptr;
        if (functions == nullptr || kMessageHandlerEntry >= functions->size() || (*functions)[kMessageHandlerEntry].action == 0 ||
            !hasTree(type->group, (*functions)[kMessageHandlerEntry].action)) {
            return;
        }
        const RunResult r = runOnMe(type->group, (*functions)[kMessageHandlerEntry].action, receiver.id, words);
        switch (r.outcome) {
        case Outcome::True:
        case Outcome::False:
            return;
        case Outcome::Unsupported:
        case Outcome::MissingCode:
            throw Stop{r.outcome, r.reason, r.detail};
        default:
            // As for any tree run at once: a handler that waits or fails is an error on my stack.
            me().failedRun = FailedRun{(r.outcome == Outcome::Sleeping ? "a message handler waited" : r.reason + " " + r.detail) + " in " +
                                       hex(r.group, 8) + " " + hex(r.instance, 4) + " at " + std::to_string(r.pc)};
            return;
        }
    };
    const std::uint8_t flags = o[4];
    if (flags & 0x02) {
        const std::int16_t id = read(o[5], data(6), f);
        SimObject* receiver = world().findIncludingRemoved(id);
        if (receiver == nullptr) {
            throw Stop{Outcome::Error, "message receiver does not exist", std::to_string(id)};
        }
        send(*receiver);
        return true;
    }
    const std::uint8_t who = o[3];
    const std::uint8_t where = o[0];
    constexpr std::uint8_t kInMyRoom = 0, kOnMyLevel = 1, kIndoors = 3, kOutdoors = 4;
    const auto outdoors = [&](const SimObject& s) {
        return s.tile && world().rooms().roomAtPosition(s.tile->level - 1, static_cast<float>(s.tile->x) + 0.5f,
                                                        static_cast<float>(s.tile->y) + 0.5f) == 0;
    };
    const std::int16_t room = flags & 0x01 ? read(o[5], data(6), f) : me().data[kRoomDataField];
    const std::int32_t level = me().level;
    // The receivers are chosen before any handler runs, which may add or remove objects.
    // Sims hear it in the order they were added, objects in the order of the object list.
    std::vector<std::int16_t> receivers;
    const auto consider = [&](const SimObject& s) {
        const bool person = s.isPerson();
        const std::int16_t kind = person ? s.personData[kSimKindPersonData] : 0;
        const bool chosen = who == 7 ? true
                          : who == 6 ? !person
                          : !person  ? false
                          : who == 0 ? kind == 0
                          : who == 2 || who == 4 ? kind == 2
                                                 : who <= 5;
        const bool near = where == kInMyRoom    ? s.data[kRoomDataField] == room
                          : where == kOnMyLevel ? s.level == level
                          : where == kIndoors   ? !outdoors(s)
                          : where == kOutdoors  ? outdoors(s)
                                                : true;
        if (chosen && near) {
            receivers.push_back(s.id);
        }
        return false;
    };
    if (who == 6 || who == 7) {
        world().nextInList(0, consider);
    } else {
        for (const std::int16_t id : world().personList()) {
            if (const SimObject* sim = world().find(id)) {
                consider(*sim);
            }
        }
    }
    bool sent = false;
    for (const std::int16_t id : receivers) {
        if (SimObject* receiver = world().find(id); receiver != nullptr && !receiver->removed) {
            send(*receiver);
            sent = true;
        }
    }
    return sent;
}

// On Timer: sets, changes or removes a timer on the stack object (see object_timer.hpp). Always
// true. Operands:
//   bytes 0-1    ticks until it runs out (or my temp 1 with flag bit 3)
//   bytes 3-4    the tree it runs
//   byte 5       flags: bit 0 the timer gets this tree's params instead of the three values,
//                bit 1 it repeats, bit 2 (change) its countdown starts over, bit 3 see above
//   byte 6, 7-8 / 9, 10-11 / 12, 13-14  the three values (owner, data)
//   byte 15      0 set (the new timer's id goes to my temp 0), 1 change, else remove the
//                timer whose id is in my temp 0
bool Execution::onTimer(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t flags = o[5];
    SimObject& target = stackData();
    const std::int32_t time = flags & 0x08 ? thread_.temps[1] : static_cast<std::uint16_t>(o[0] | o[1] << 8);
    const auto tree = static_cast<std::uint16_t>(o[3] | o[4] << 8);
    auto& timers = target.timers;
    const auto byId = [&] {
        const auto id = static_cast<std::uint16_t>(thread_.temps[0]);
        return std::find_if(timers.begin(), timers.end(), [id](const ObjectTimer& t) { return t.id == id; });
    };
    if (o[15] == 1) {
        if (const auto timer = byId(); timer != timers.end()) {
            timer->tree = tree;
            timer->interval = time;
            timer->flags = (flags & 0x02 ? ObjectTimer::kRepeats : 0) | (flags & 0x04 ? ObjectTimer::kStartedOver : 0);
            if (flags & 0x04) {
                timer->countdown = time;
            }
        }
        return true;
    }
    if (o[15] != 0) {
        if (const auto timer = byId(); timer != timers.end()) {
            timers.erase(timer);
        }
        return true;
    }
    if (timers.size() >= kMaxObjectTimers) {
        throw Stop{Outcome::Error, "too many timers on one object", std::to_string(target.id)};
    }
    ObjectTimer timer;
    timer.countdown = time;
    timer.interval = time;
    timer.tree = tree;
    timer.flags = flags & 0x02 ? ObjectTimer::kRepeats : 0;
    timer.setter = me().id;
    if (flags & 0x01) {
        std::copy_n(f.params.begin(), std::min(f.params.size(), timer.args.size()), timer.args.begin());
    } else {
        timer.args[0] = read(o[6], static_cast<std::uint16_t>(o[7] | o[8] << 8), f);
        timer.args[1] = read(o[9], static_cast<std::uint16_t>(o[10] | o[11] << 8), f);
        timer.args[2] = read(o[12], static_cast<std::uint16_t>(o[13] | o[14] << 8), f);
    }
    timer.id = nextSimulatorId(globals_);
    timers.push_back(timer);
    thread_.temps[0] = static_cast<std::int16_t>(timer.id);
    return true;
}

// Notify the Stack Object out of Idle: when the stack object's script waits at a Sleep or an Idle
// for Input, its param 0 (the ticks left, as those trees use them) becomes 0, so a wait counted
// there ends, and a Sleep is over whichever param it counts. Anything else is left alone. Always true.
bool Execution::notifyOutOfIdle() {
    SimObject& target = stackData();
    if (target.thread.frames.empty()) {
        return true;
    }
    Frame& waiting = target.thread.frames.back();
    if (!waiting.code || waiting.pc >= waiting.code->instructions.size()) {
        return true;
    }
    const auto& at = waiting.code->instructions[waiting.pc];
    if (at.opcode != kSleepOpcode && at.opcode != kIdleForInputOpcode) {
        return true;
    }
    if (!waiting.params.empty()) {
        waiting.params[0] = 0;
    }
    if (at.opcode == kSleepOpcode) {
        target.thread.sleepTicks = 0;
    }
    return true;
}

// Test Object Type. Operands:
//   bytes 0-3  GUID, or 0x4C7CAB2B for the type of my Temporary Token
//   bytes 4-5  object id (data), byte 6 its owner
//   byte 7     flags: 0x04 "does this GUID exist", 0x02 neighbor id, 0x01 compare the GUID the
//              object's type was cloned from (OBJD fields 0x46-0x47) instead of its own
// A multi-tile part is also true when its master's GUID matches (any seat of the sunken hot tub).
// A missing object or neighbor is false, not an error.
bool Execution::testObjectType(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    std::uint32_t guid = readGuid(o);
    const std::uint8_t flags = o[7];
    if (guid == kTestTokenGuid) {
        // BUGFIX: the game reads the GUID of my Temporary Token two bytes too far, so it never matches.
        const auto& token = me().tokenSource;
        guid = static_cast<std::uint16_t>(token.guidLow) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(token.guidHigh)) << 16;
    }
    if (flags & kTestGuidExists) {
        if (code_.objectType(guid) == nullptr) {
            return false;
        }
        thread_.temps[0] = static_cast<std::int16_t>(guid & 0xFFFF);
        thread_.temps[1] = static_cast<std::int16_t>(guid >> 16);
        return true;
    }
    const std::int16_t id = read(o[6], static_cast<std::uint16_t>(o[4] | o[5] << 8), f);
    const SimObject* object = nullptr;
    const ObjectType* type = nullptr;
    if (flags & kTestNeighborId) {
        const SavedNeighbor* neighbor = world().neighbor(id);
        type = neighbor != nullptr ? code_.objectType(neighbor->guid) : nullptr;
    } else if (object = world().findIncludingRemoved(id); object != nullptr) {
        type = code_.objectType(object->definition.guid());
    }
    if (object == nullptr && type == nullptr) {
        return false;
    }
    const objd::ObjectDefinition& definition = object != nullptr ? object->definition : type->definition;
    if (flags & kTestOriginalGuid) {
        const std::uint32_t original = definition.field(kOriginalGuidLow) |
                                       static_cast<std::uint32_t>(definition.field(kOriginalGuidHigh)) << 16;
        if (original == guid && code_.objectType(original) != nullptr) {
            return true;
        }
    } else if (definition.guid() == guid) {
        return true;
    }
    const ObjectType* master = type != nullptr ? code_.multiTileMaster(*type) : nullptr;
    return master != nullptr && master->definition.guid() == guid;
}

} // namespace ts2::sim::vm_detail
