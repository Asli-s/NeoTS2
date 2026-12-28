// What the files of the lot save share: lot_save.cpp fills a lot's package from the running lot,
// and the lot_save_*.cpp files build its records by topic.
#pragma once

#include "formats/cobject_record.hpp"
#include "formats/dbpf.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/guid_table.hpp"
#include "formats/objm.hpp"
#include "formats/objt.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/resource_types.hpp"
#include "formats/xobj.hpp"
#include "sim/lot_save.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <exception>
#include <functional>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace ts2::sim::lot_save_detail {

// A resource's bytes as the records read them.
inline std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

// Which kind of record a resource type holds, for the types that hold a saved object.
inline std::optional<xobj::RecordKind> resourceKind(std::uint32_t type) {
    switch (type) {
    case types::kSavedObject: return xobj::RecordKind::Object;
    case types::kSavedObjectWithMaterial: return xobj::RecordKind::ObjectWithMaterial;
    case types::kSavedPerson: return xobj::RecordKind::Person;
    default: return std::nullopt;
    }
}

// Which resource type holds an object type's saved state, as a lot's loader looks for it.
inline std::uint32_t wantedType(const objt::Entry& entry) {
    return entry.kind == objt::kPersonKind ? types::kSavedPerson
           : (entry.flag & 1)              ? types::kSavedObjectWithMaterial
                                           : types::kSavedObject;
}

// Whether the key is the lot's object map. Instance 2 of the same type holds the object groups.
inline bool isObjectMap(const dbpf::ResourceKey& key) {
    return key.type == types::kObjectMap && key.instance == 1;
}

// An object's entry in the lot's object type table, found by the definition it runs.
inline std::optional<std::int32_t> typeIndexOf(const objt::ObjectTypeTable& types, const SimObject& object) {
    for (const objt::Entry& entry : types.entries) {
        if (entry.guid == object.definition.guid()) {
            return static_cast<std::int32_t>(entry.index);
        }
    }
    return std::nullopt;
}

// The lot's object map as it was loaded, which says which type each object's record holds.
inline std::optional<objm::MapRecord> mapOf(const dbpf::PackageImage& package) {
    for (const dbpf::StoredResource& resource : package.resources) {
        if (isObjectMap(resource.key)) {
            return objm::readMapRecord(bodyOf(resource));
        }
    }
    return std::nullopt;
}

// The lot's object type table, which the object map names its objects through. A lot copied from a
// template names its Sims' types by their template GUIDs. Each GUID is taken through the lot's GUID
// table, as a load reads the types, so the save writes the copies' GUIDs as the game's save does. A
// GUID table that can't be read leaves the GUIDs as they are, as a load does.
inline std::optional<objt::ObjectTypeTable> typesOf(const dbpf::PackageImage& package) {
    std::optional<objt::ObjectTypeTable> table;
    guid_table::Pairs guids;
    for (const dbpf::StoredResource& resource : package.resources) {
        if (resource.key.type == types::kObjectTypeTable && !table) {
            table = objt::parse(bodyOf(resource));
        } else if (resource.key.type == types::kGuidTable && resource.key.instance == 1) {
            try {
                guids = guid_table::parse(bodyOf(resource));
            } catch (const std::exception&) {
                guids.clear();
            }
        }
    }
    if (table) {
        for (objt::Entry& entry : table->entries) {
            entry.guid = guid_table::map(guids, entry.guid);
        }
    }
    return table;
}

// The ids `map` lists as Sims. A lot may keep stale records of objects it no longer has.
inline std::unordered_set<std::uint32_t> listedSims(const objm::MapRecord& map, const objt::ObjectTypeTable& types) {
    std::unordered_set<std::uint32_t> sims;
    for (const auto& [id, typeIndex] : map.objects) {
        if (const objt::Entry* entry = types.find(static_cast<std::uint16_t>(typeIndex));
            entry != nullptr && entry->kind == objt::kPersonKind) {
            sims.insert(static_cast<std::uint32_t>(id));
        }
    }
    return sims;
}

// The handles a save gives its Sims' clips, which the game finds a clip by. An overlay's is
// 0x60000000 and a Sim clip's 0x40000000 with an 8-bit serial from bit 21, both with bit 0 for a
// mirrored clip. The serials come from a counter each Sim's scene record saves as its first setting,
// which a load takes back. `last` is the last serial given out, and `saved` what the records save:
// past every serial this save gives out. `second` is the counter a record saves as its second
// setting, which no clip this save starts gives out from, so it stays the highest the lot saved.
// Every cAnimatable and cPerson record of a save holds the same two counters, as each one a load
// reads sets them again.
// `savedTick` is the clock the lot's clips were saved at, for an entry built from an empty one.
struct ClipHandles {
    std::uint32_t last = 0;
    std::uint32_t saved = 0;
    std::uint32_t second = 0;
    std::int32_t savedTick = 0;
};

// What the steps of one save share as they fill the package.
struct SaveState {
    dbpf::PackageImage& package;
    const World& world;
    const TypeOwners& owners;
    // The lot's object type table with the types added since it loaded on its end. Empty when the
    // lot holds none, and then no object or scene records, map or table are written.
    std::optional<objt::ObjectTypeTable> types;
    // Whether the lot is being moved from the shipped version, and the version its records read at.
    bool upgrading = false;
    std::uint32_t version = xobj::kWrittenVersion;
    // The type table entry the loaded object map gives each object, by id.
    std::unordered_map<std::int32_t, std::int32_t> typeByObject;
    // Where a record of each type the lot was saved with lies, by type table entry.
    std::unordered_map<std::uint16_t, std::size_t> templates;
    // Objects given a record by this save, which the object map lists.
    std::unordered_set<std::int32_t> done;
    // Types with an object whose stack or record stays as it was loaded (see typeTableRecord).
    std::unordered_set<std::uint32_t> stale;
    // Objects whose stack stays as it was loaded, by id.
    std::unordered_set<std::int32_t> keptStacks;
    SaveCounters counters;
    // An animation of one of the lot's Sims, for an object whose record holds none to build from.
    const cobject::Animation* anyAnimation = nullptr;
    std::optional<LotValueParts> lotValue;
    std::optional<simi::Budget> householdBudget;
    std::int64_t lotTicks = 0;
    ClipHandles clipHandles;
    LotSaveCounts counts;
};

// An object the loaded object map lists, as the running lot has it now.
struct ListedObject {
    const SimObject* object = nullptr;  // null when the object at that id is gone or a new one
    const objt::Entry* entry = nullptr;  // the type table entry the map gives it
};

// The object on the running lot that continues the one the loaded object map lists at `id` (see
// continuingObject). Empty for an id the map does not list or a lot with no type table.
inline ListedObject listedObject(const SaveState& save, std::int32_t id) {
    const auto listed = save.typeByObject.find(id);
    if (listed == save.typeByObject.end() || !save.types) {
        return {};
    }
    return {continuingObject(save.world, *save.types, listed->first, listed->second),
            save.types->find(static_cast<std::uint16_t>(listed->second))};
}

// `record` without what belongs to the object it was written for, for a record being started from
// another object's. Everything else it holds is what the game writes for objects of that type.
xobj::SavedObject asTemplate(const xobj::SavedObject& record);

// Reads an object's record at the lot's version. A record of the shipped version is moved to the
// version the game writes, which the object map it is listed in is written at. Throws for a record
// that does not read or cannot be moved.
xobj::SavedObject readSaved(const dbpf::StoredResource& resource, std::uint32_t version, xobj::RecordKind kind);

// The frames an object's scripts are suspended in, as the record keeps them. Empty when a frame's
// code has no entry in the lot's object type table, which is how a frame names its owner. In an
// object archive (`archived`) every frame names owner 0, as a lot's table means nothing there.
std::optional<std::vector<xobj::StackFrame>> stackOf(const xobj::SavedObject& loaded, const SimObject& object,
                                                     const TypeOwners& owners, bool archived = false);

// Gives each object made since the lot loaded a record of its own, started from a record of its
// type, or for an ordinary object with none, from the record the game writes for an object just
// made. An object whose type the lot's table does not hold is left out, as the object map has no
// way to name it either. Needs `save.types`.
void addNewObjects(SaveState& save);

// Gives each Animate Sim that waits for its clip that clip's saved handle. The game would wait without end
// for a handle no clip has, so the others get 0.
void nameAwaitedClips(SaveState& save);

// Writes each Sim's routing aggregate with its route in progress and pause as they are now, and the
// other values as loaded. A Sim whose stack stays as loaded keeps its aggregate as loaded.
void writeRoutingAggregates(SaveState& save);

// Builds the archive of each set of objects put away in an inventory and kept aside since the lot
// loaded (World::pendingArchives), into save.counts.archives: each object's saved state and scene
// record as this save would write them, kept or started from a record of its type as for an object
// on the lot.
void buildPendingArchives(SaveState& save);

// A Sim's interactions as it has them now. Each keeps the saved interaction it was loaded from,
// found by its id, with that one's number. One made since starts as madeInteraction gives it and
// takes the next number of the counter the game numbers interactions by, `counters.lastNumber`. One with
// nothing running gets the blank interaction, and one with no sub-queue interaction running gets
// none, as the game writes them. Nested ones waiting go to the sub-queue, the others to the queue.
// Without an interrupted interaction a blank goes in its place. A blank keeps the id the Sim gave it, and
// one the save makes takes the next of `counters.lastLinkId`.
void saveQueue(xobj::PersonState& state, const SimObject& sim, SaveCounters& counters, const AutonomyTunings& tunings);

// The blank interaction the game saves for a Sim with nothing in that place: no number, actor,
// target, line or tree, no picture, flags 16, and an id of its own that is also its link.
xobj::SavedInteraction blankInteraction(std::uint16_t id);

// The scene record of an object the lot was loaded with, as the save writes it from `loaded`, the
// record it was loaded with: its model as a script last set it, a Sim's place and drawn pose, an
// object's drawn joints and morphs, and where an object moved since stands now.
cobject::Record currentScene(SaveState& save, cobject::Record loaded, const SimObject& object, const cobject::Animation* anyAnimation);

cobject::Animation savedLook(const cobject::Animation& was, const LookController& look, double nowMs);

// The game names a look by the target's type and id with the bone it aims at in brackets, "bbox" for the
// point three quarters up the box, or nothing for a slot that isn't at a bone.
std::optional<SavedLookTarget> savedLookTarget(const World& world, CodeSource& code, const LookTarget& target,
                                               const std::function<std::optional<std::array<float, 3>>(std::int16_t)>& boxPoint);

// The object's scene record as the game saves it from a running lot: the clips and overlays it is
// playing, each carrying how far into it the object has got. An animation it has stopped playing is
// left empty, as the game leaves one it does not keep. A Sim's new look is written only with `owners`.
// An object whose record holds no animation to build one from takes `otherwise`, an animation of
// another object of the lot, and without one it keeps what it was loaded with.
// With `handles`, each clip gets its handle from them and a record with an animatable part saves
// their two counters.
cobject::Record sceneRecord(const cobject::Record& loaded, const SimObject& object, const World& world, double nowMs,
                            const cobject::Animation* otherwise, ClipHandles* handles = nullptr, const TypeOwners* owners = nullptr);

// A new Sim's scene record, started from `another` Sim's: its place where it stands (or at the origin
// while it is in a slot), its animations as sceneRecord gives them, and the settings `another` holds,
// but for the clip handle counters, which `handles` give. Its joints are its skeleton's own root
// ("<name>_objt") at its place, then the skeleton's joints as drawnJoints gives them. A load only
// matches the pose, materials and blends by name to the Sim's body, so they stay empty rather than
// take `another`'s. Its pair of places is as simPlacePair gives it. Its locomotion keeps `another`'s
// value with no sets.
cobject::Record newSimSceneRecord(const cobject::Record& another, const SimObject& sim, const World& world, double nowMs,
                                  const cobject::Animation* otherwise, float floorHeight, const TypeOwners& owners,
                                  ClipHandles* handles = nullptr);
// A new Sim's scene record for `sim`. Empty when no Sim of this or another lot has one to start from.
std::optional<cobject::Record> freshSimScene(SaveState& save, const SimObject& sim);

// The class of scene record the game makes for an object of its type, by its OBJD's type (field
// 0x09) and, for a plain object, field 0x63: a Sim's is cPerson, a plain object's cObject or
// cAnimatable. Nullopt for a type that gets none, or a cLocomotable one, which isn't written yet.
std::optional<cobject::Chain> sceneChainOf(const SimObject& object);

// The settings of a cAnimatable part as the game makes one: no phase sync tick (0x7FFFFF00, never,
// twice), then 0.5, then two words a clip start sets, both 0. The clip handle counters, the first
// two, are 0 here and come from ClipHandles when the record is saved.
std::array<cobject::Word, 7> newAnimatableSettings();

// Puts the weights an object's morphs are drawn at (TypeOwners::drawnMorphs) into its record: into
// the list it was loaded with by name, else as the drawn list. Nothing changes without them.
void putDrawnMorphs(cobject::ObjectPart& part, std::int16_t id, const TypeOwners& owners);

// A scene record for an object made since the lot loaded, as the game's save writes one: its model,
// one material node for the model with the materials its scripts set, and its place (the origin
// while it is in a slot). A cAnimatable record also gets a scale of 1, the pair of places as
// simPlacePair gives it, its place where it is drawn, the settings `another` record holds, and its
// animations as sceneRecord gives them. Its joints are its own root ("<name>_objt") at its place,
// as every record the game writes starts with, then the model's joints as drawnJoints gives them.
// Without those a load leaves the model in its rest pose.
cobject::Record newObjectSceneRecord(cobject::Chain chain, const std::string& model, const cobject::AnimatablePart& another,
                                     const SimObject& object, const World& world, double nowMs, const cobject::Animation* otherwise,
                                     const TypeOwners& owners, ClipHandles* handles = nullptr);

cobject::Place objectScenePlace(const SimObject& object, const TypeOwners& owners);

// A Sim's pair of places, the record's place `place` and then where it is in the world: a standing
// Sim's place twice, and for one in a slot where the slot's bone holds it (owners.drawnPlace). None
// for one in a slot without a drawn place.
std::optional<std::array<cobject::Word, 14>> simPlacePair(const SimObject& sim, const cobject::Place& place, const TypeOwners& owners);

// Checks that every object the map will list has a record of the kind its type asks for, which
// reads at the version the map is written at. The game reads that record as the object's, so a
// missing or unreadable one breaks its load. Objects the lot was loaded with keep the record they
// had unless the lot is being upgraded, so only those new to the map are checked otherwise.
// Throws, before anything is written, when one fails.
void checkListedRecords(const dbpf::PackageImage& package, const objm::MapRecord& map, const objt::ObjectTypeTable& types,
                        const std::unordered_map<std::int32_t, std::int32_t>& loadedTypes, bool upgrading);

// The lot's object type table as a save writes it: each entry keeps its place, and an installed
// type gets the values it has now in place of those it had when the lot was last saved, as the game
// writes them. Otherwise the next load finds the type changed and resets every object of it. A type
// in `stale` keeps the values it was loaded with: one of its objects keeps the stack it was loaded
// with, whose places in its trees only hold for the trees as they were, so the game resets it. The
// fifth value, the semi-global attribute count, is not compared, so it stays.
objt::ObjectTypeTable typeTableRecord(const objt::ObjectTypeTable& loaded, const TypeOwners& owners,
                                      const std::unordered_set<std::uint32_t>& stale);

// A business outfit's age data as the game writes it: its properties in the game's order, then its
// part lists.
std::vector<propset::Property> outfitProperties(const content::LotOutfit& outfit);

// Writes the business outfits made since the lot loaded, each with its catalog entry, and drops the
// records of those deleted. The game draws an outfit without a picture itself.
void writeLotOutfits(SaveState& save);
void writeLotPictures(SaveState& save);

} // namespace ts2::sim::lot_save_detail
