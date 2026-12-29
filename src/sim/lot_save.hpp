#pragma once

#include "formats/camera_config.hpp"
#include "formats/cobject_record.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_records.hpp"
#include "formats/objm.hpp"
#include "formats/objt.hpp"
#include "formats/saved_camera.hpp"
#include "formats/simi.hpp"
#include "formats/xobj.hpp"
#include "sim/data_tables.hpp"
#include "sim/find_best_interaction.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_set>
#include <unordered_map>
#include <vector>

namespace ts2::sim {

class LotSimulation;
class World;

// The lot's simulator record (SIMI) as the game saves it from a running lot: the simulator's 60
// globals, its ticks and random state, the lot's value parts and the household's budget.
// The rest of the record (values whose meaning is not known yet and the random state used outside the
// ticks) is kept from `loaded`, and so are the parts without `value` and the budget without `budget`.
simi::Record simulatorRecord(const simi::Record& loaded, std::span<const std::int16_t> globals, std::uint32_t tickRandomState,
                             std::int64_t ticks, const std::optional<LotValueParts>& value = std::nullopt,
                             const std::optional<simi::Budget>& budget = std::nullopt);
simi::Record simulatorRecord(const simi::Record& loaded, LotSimulation& simulation);

// The lot's object map (ObjM instance 1) as the game saves it from a running lot: every object with
// its entry in the lot's object type table, and the ticks each one's script still sleeps. Objects
// keep the place the loaded record gave them, also one that became its type's fallback. New objects go in
// front, the newest first. An object whose type the table doesn't hold is left out with what sits in its
// slots, and so is a new one not in `recorded`, when given. The scripts waiting for a message are kept from
// `loaded`, or written anew when it was read at the shipped version, which saves none.
objm::MapRecord objectMapRecord(const objm::MapRecord& loaded, const objt::ObjectTypeTable& types, const World& world,
                                const std::unordered_set<std::int32_t>* recorded = nullptr);
objm::MapRecord objectMapRecord(const objm::MapRecord& loaded, const objt::ObjectTypeTable& types, LotSimulation& simulation);

struct LookTarget;
struct SimObject;

// `place` is in the target's model, for a point that isn't a bone.
struct SavedLookTarget {
    std::string name;
    std::array<float, 3> place{};
};

// Which entry of the lot's object type table holds each object group's code, and which group each
// entry holds, for the stack frames that name the object whose code they run by its entry. Several
// entries can hold one group, so a frame keeps the entry it was saved with when that entry still
// holds its group.
struct TypeOwners {
    std::unordered_map<std::uint32_t, std::int16_t> indexByGroup;
    std::unordered_map<std::int16_t, std::uint32_t> groupByIndex;
    std::unordered_map<std::uint32_t, std::uint32_t> guidByGroup;
    // The values the type table saves of each installed type the table names, by GUID, as
    // savedTypeValues gives them. A load resets every object of a type whose saved values differ.
    std::unordered_map<std::uint32_t, std::array<std::uint32_t, 4>> savedValues;
    // Entries for types of objects made since the lot loaded that its table does not hold, which a
    // save adds to the end of the table (see addNewTypes).
    std::vector<objt::Entry> newTypes;
    // Types of objects put away in Sims' inventories since the lot loaded that the table doesn't hold.
    // Only their archives use them, so the table never gets them, and their index is past any it can hold.
    std::vector<objt::Entry> archivedTypes;
    // Objects the lot made as it loaded rather than in play (see LotSimulation::madeAsLoaded).
    std::unordered_set<std::int16_t> madeAsLoaded;
    // The game's autonomy tunings, for the attenuation it saves with a new interaction.
    AutonomyTunings tunings;
    // Neighbors made since the neighborhood loaded whose character files this save writes. Only
    // those can be saved on the lot, as the game loads a Sim through its file.
    std::set<std::int16_t> writtenNewSims;
    // The neighborhood's other lot packages, for a Sim's record to start from when the lot holds none.
    std::vector<std::filesystem::path> otherLots;
    // The height a Sim stands at (x, y) in the scene's tiles on a storey (1 = ground), higher on a
    // stage than on the floor. Without it a Sim stands at height 0.
    std::function<float(std::int32_t, float, float)> floorHeight;
    // The height of an object that isn't a Sim. Without it `floorHeight` gives it.
    std::function<float(const SimObject&)> objectHeight;
    // Where a Sim or an object is drawn on the lot (its position, then its rotation as a quaternion),
    // by object id, which for one in a slot is where the slot's bone holds it. Without it, or with
    // nothing for a Sim, such a Sim keeps the pair of places it was loaded with.
    std::function<std::optional<cobject::Place>(std::int16_t)> drawnPlace;
    // The name of the model an object made since the lot loaded shows, for its new scene record.
    // Without it such an object gets no record of its own.
    std::function<std::string(const SimObject&)> modelName;
    // A Sim's skeleton joints or an animated object's model joints as drawn now, by object id: each
    // named joint below the skeleton's own root in the skeleton's order, with its place relative to
    // its parent joint. Without it, or with nothing for a Sim, the Sim's joints keep the pose they
    // were loaded with.
    std::function<std::optional<std::vector<cobject::PosedJoint>>(std::int16_t)> drawnJoints;
    // A model's joints at rest, by model name, in the same form. An archived object that isn't drawn
    // lists these.
    std::function<std::optional<std::vector<cobject::PosedJoint>>(const std::string&)> modelJoints;
    // An object's model morphs and the weights they are drawn at now, by object id, in the order the
    // game's record lists them (an eaten cake slice). Without it, or with nothing for an object, its
    // record keeps the weights it was loaded with.
    std::function<std::optional<std::vector<cobject::NamedWeight>>(std::int16_t)> drawnMorphs;
    // The effects an object is playing now, by object id, as its record saves them. Without it the
    // record keeps the effects it was loaded with.
    std::function<std::vector<xobj::Effect>(std::int16_t)> runningEffects;
    // The objects an object's record lists relationships towards (see savedRelationships). Without
    // it the record lists the object's whole relationship table.
    std::function<std::vector<std::uint32_t>(const SimObject&)> relationshipList;
    // Without it a look begun since the lot loaded isn't written.
    std::function<std::optional<SavedLookTarget>(const LookTarget&)> lookTarget;
};

// Script data tables (0x3053CF74) as the game writes them for an object or a neighbor: the tables
// and each table's pairs in the order the game's hash maps list them.
datatables::DataTables savedDataTables(const DataTables& tables);

// The objects `object` saves relationships towards: those in its relationship table it holds
// variables towards. One a failed lookup left empty is left out, as the game's saves hold none.
std::vector<std::uint32_t> savedRelationships(const World& world, const SimObject& object);

// The object on the running lot that continues the one the object map lists at `id` with the type
// at `typeIndex`: the object at that id now, when its GUID is that type's. Ids are reused, so an
// object of another type there is a new one. Null for an id out of range.
const SimObject* continuingObject(const World& world, const objt::ObjectTypeTable& types, std::int32_t id,
                                  std::int32_t typeIndex);

// The counters a save gives new interactions their ids and numbers from: the simulator's id counter
// and the number the game numbers interactions from.
struct SaveCounters {
    std::uint16_t lastLinkId = 0;
    std::int32_t lastNumber = 0;
};

// The object's saved record as the game writes it from a running lot: its attributes, its object
// data, its position and level, the values its scripts left in its temporary registers and its
// token, the arrays and container slots it keeps, and a Sim's motives and person data. The stack
// its scripts are suspended in is written when every frame's code has an entry in the table, since
// that is how a frame names the object whose code it runs. A Sim's interactions are written as it
// has them now, new ones taking ids and numbers from `counters` (from 0 when none are given).
// Everything else, the parts of the record whose meaning is not known yet among them, is kept from
// `loaded`.
xobj::SavedObject objectRecord(const xobj::SavedObject& loaded, const SimObject& object, const TypeOwners& owners,
                               SaveCounters* counters = nullptr);

// The lot camera as the player left it, in the game's lot coordinates, for the view saved with the lot.
struct LotCameraView {
    savedcamera::ViewState state;
    camera::Config rig;  // the camera file the view follows, for its zoom levels and orientations
    savedcamera::Angles angles;  // those saved to keys since the lot was opened
    // Slot 0 is where the free camera is or was left, once it was used on the lot.
    savedcamera::FreeViews free;
};

// Whether the lot holds the records a save writes, at the version the game writes or at the
// version the game ships lots at, which a save upgrades. A lot last saved by another older version
// of the game holds records NeoTS2 does not write yet.
bool canSaveLot(const dbpf::PackageImage& package);

// Gives `owners` an entry for each type of an object on the running lot that the lot's type table
// does not hold yet, numbered after the table's last, as the game adds them when it saves. A Sim's
// type is added only when it has a character file, or the same save writes one (writtenNewSims).
void addNewTypes(const dbpf::PackageImage& package, LotSimulation& simulation, TypeOwners& owners);

// An object archive (0x4F6FD33D) the save built for objects put away in a Sim's own inventory, for
// the Sim's character file: its id, the neighbor whose file keeps it, and its bytes.
struct WrittenArchive {
    std::uint32_t id = 0;
    std::int16_t owner = 0;
    std::vector<std::uint8_t> bytes;
    std::vector<archive::PictureCopy> pictures;
};

// What a save put into a lot's package, for the log and the tests.
struct LotSaveCounts {
    int simulator = 0;   // simulator records written
    int objectMap = 0;   // object maps written
    int typesAdded = 0;  // types added to the object type table
    int typeTable = 0;   // object type tables written
    int camera = 0;      // cameras whose views were written
    int objects = 0;     // objects whose saved state was written
    int scenes = 0;      // objects whose scene record was written
    int objectsAdded = 0;  // objects made since the load given a record of their own
    int relationships = 0; // relationship records written, one for each object an object lists
    int dataTables = 0;         // objects whose script data tables were written
    int dataTablesRemoved = 0;  // data table records taken out, their objects holding no tables
    // New objects left out: the lot's table holds no entry for their type, there is no record to
    // start theirs from, or their record does not write.
    int objectsUnnamed = 0;
    int objectsRemade = 0;   // objects left out, the lot making them again as it loads
    int objectsKept = 0;   // objects left as loaded, having gone from the lot
    int stacksKept = 0;    // objects whose stack was left as loaded, a frame's code having no entry
    int routes = 0;        // routes in progress written into Sims' routing aggregates
    int objectsFresh = 0;  // new objects with no record of their type to start from, given an object just made's
    int keptAsLoaded = 0;  // resources written back as the lot was loaded with them
    std::uint16_t lastLinkId = 0;  // the simulator's id counter once the save gave out its ids
    // The archives of objects put away since the lot loaded. One whose objects don't write is left out.
    std::vector<WrittenArchive> archives;
    int archivesLeftOut = 0;
};

// Where a standing Sim is in its scene record: its position with the lot's x and y swapped (the
// scene's x is the position's y), at height `floorHeight`, turned about the up axis by the heading it
// is drawn at. Object data 0x6C to 0x6F move and turn it from there.
cobject::Place standingScenePlace(const SimObject& sim, float floorHeight);

// Where a Sim is in its scene record: in a slot, how far from the slot's bone it is drawn, else where it
// stands at `floorHeight`. A staircase piece stands at its step's height instead.
cobject::Place simScenePlace(const SimObject& sim, const std::function<float(std::int32_t, float, float)>& floorHeight);

// Puts into `package` the records NeoTS2 can build from the running lot: the simulator's state, the
// object map, every object the lot was loaded with, and the live and free cameras' views when given.
// Every other resource stays as the lot was loaded with it, so saving a lot never loses what NeoTS2
// does not fill yet. An object made since the lot loaded gets a record of its own, started from
// one of its type (see addNewObjects).
LotSaveCounts fillLotPackage(dbpf::PackageImage& package, const World& world, std::span<const std::int16_t> globals,
                             std::uint32_t tickRandomState, const TypeOwners& owners, const LotCameraView* view);
// `writtenNewSims` are the Sims made this run whose character files the same save writes. A lot
// holding any other Sim made this run is refused with std::runtime_error.
// Without `lookBoxPoint` Sims' new looks at an object without a slot aren't saved.
LotSaveCounts fillLotPackage(dbpf::PackageImage& package, LotSimulation& simulation, const LotCameraView* view,
                             const std::set<std::int16_t>& writtenNewSims = {},
                             std::function<std::optional<cobject::Place>(std::int16_t)> drawnPlace = {},
                             std::function<std::optional<std::vector<cobject::PosedJoint>>(std::int16_t)> drawnJoints = {},
                             std::function<std::vector<xobj::Effect>(std::int16_t)> runningEffects = {},
                             std::function<std::optional<std::vector<cobject::NamedWeight>>(std::int16_t)> drawnMorphs = {},
                             std::function<std::optional<std::vector<cobject::PosedJoint>>(const std::string&)> modelJoints = {},
                             std::function<std::optional<std::array<float, 3>>(std::int16_t)> lookBoxPoint = {});

void putViewRecord(dbpf::PackageImage& package, const lotrecords::ViewRecord& record);

// For a package whose object map and storeys are written already. Returns whether the record changed.
bool putTileLists(dbpf::PackageImage& package, const World& world);

} // namespace ts2::sim
