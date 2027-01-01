#pragma once

#include "content/lot_outfits.hpp"
#include "content/lot_pictures.hpp"
#include "content/price_levels.hpp"
#include "content/purchase_amount.hpp"
#include "content/wants.hpp"
#include "formats/bhav.hpp"
#include "formats/business.hpp"
#include "formats/cobject.hpp"
#include "formats/famt.hpp"
#include "formats/lot_records.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/object_archive.hpp"
#include "formats/objd.hpp"
#include "formats/scenegraph.hpp"
#include "formats/simi.hpp"
#include "formats/swaf.hpp"
#include "formats/weather.hpp"
#include "sim/animation.hpp"
#include "sim/boxed.hpp"
#include "sim/camera_command.hpp"
#include "sim/cutscene.hpp"
#include "sim/idle_spot.hpp"
#include "sim/look_at.hpp"
#include "sim/lot_changes.hpp"
#include "sim/lot_value.hpp"
#include "sim/data_tables.hpp"
#include "sim/dialog_queue.hpp"
#include "sim/genetics.hpp"
#include "sim/clothing_token.hpp"
#include "sim/inventory.hpp"
#include "sim/message_subscriptions.hpp"
#include "sim/ray_trace.hpp"
#include "sim/object_timer.hpp"
#include "sim/reaching.hpp"
#include "sim/outside_grid.hpp"
#include "sim/rooms.hpp"
#include "sim/turn.hpp"
#include "sim/tv_links.hpp"
#include "sim/walk_plan.hpp"
#include "sim/walking.hpp"
#include "sim/want_history.hpp"
#include "formats/slot.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <climits>
#include <compare>
#include <functional>
#include <iterator>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// Sizes cover the highest index the game's scripts use. The engine's real limits are unknown.
constexpr std::size_t kTempCount = 8;
constexpr std::size_t kSemiAttributeCount = 64;
constexpr std::size_t kObjectDataCount = 128;
constexpr std::size_t kPersonDataCount = 256;
constexpr std::size_t kLifeStagePersonData = 0x3A;
// The platform region of a split-level interior foundation ("stage"), and how far its floor stands
// above its storey's.
constexpr std::int32_t kStagePlatformRegion = 4;
constexpr float kStageLift = 0.75f;
// The two platform region kinds of a pool, where a Sim stands at the water's surface. What tells them
// apart is not known yet.
constexpr std::int32_t kPoolPlatformRegion = 3, kOtherPoolPlatformRegion = 5;
// A pool corner rounded with the curved pool tool, on the platform grid's axes (see
// content::CurvedPoolCorner).
struct RoundedPoolCorner {
    std::int32_t x = 0, y = 0, direction = 0;
};
constexpr std::size_t kGenderPersonData = 0x41;  // 1 female
constexpr std::size_t kSwimmingPersonData = 0x40;  // Is Swimming?
// A neighbor's copy of its person data has exactly this many values in the game.
constexpr std::size_t kNeighborPersonDataCount = 231;
constexpr std::size_t kMotiveCount = 16;
constexpr float kMotiveMin = -100.0f;
constexpr float kMotiveMax = 100.0f;

constexpr std::size_t kObjectIdField = 0x0B;
// A multi-tile part's lead (its own id for single-tile objects and leads, as every saved object has).
constexpr std::size_t kLeadTileField = 0x13;
// Number of object arrays a new object has.
constexpr std::size_t kObjectArrayCountField = objd::field::kObjectArrayCount;
// Object data 0x43, the number of container slots the object has (a car's passenger seats count).
constexpr std::size_t kSlotCountField = 0x43;
constexpr std::uint16_t kPersonType = 2;
// The code group of "Controller - Ingame Help", which shows the Game Tips.
constexpr std::uint32_t kGameTipsGroup = 0x7FE066DD;

struct Frame {
    std::shared_ptr<const bhav::Behavior> code;
    std::uint32_t group = 0;
    std::uint32_t codeOwner = 0;
    std::uint16_t instance = 0;
    std::uint16_t pc = 0;
    std::vector<std::int16_t> params;
    std::vector<std::int16_t> locals;
    std::int16_t stackObjectId = 0;
    // The object the frame's code runs on: the Sim itself for its own trees, an interaction's
    // object while the Sim runs that interaction, the door, stair or other object a walk's tree is
    // about. Called trees keep their caller's.
    std::int16_t runningOnId = 0;
    // The caller continues on its true branch when this frame returns, whatever it returns
    // (an interaction started by Idle for Input).
    bool callerContinuesTrue = false;
    // The caller's Idle for Input runs again when this frame returns (an interaction it started
    // from the queue).
    bool callerIdlesAgain = false;
    // The Idle for Input at pc started an interaction, which has ended when it runs again.
    bool idleStarted = false;
    // The caller runs its instruction again when this frame returns (a turn's or walk's pre-route tree).
    bool callerReruns = false;
    // The route the lot saved for the routing primitive at pc, until it runs again. Its walk then picks
    // up without the pre-route tree, and a save before that writes the route back as it was loaded.
    std::optional<lotrecords::RouteObject> resumedRoute;
    // The route's pause saved with the lot: the caller's id, then the three words its pause tree gets.
    std::optional<std::array<std::int16_t, 4>> resumedPause;
    // The Dialog at pc posted a dialog and waits for its answer.
    bool dialogOpen = false;
    // The "Set Price" at pc writes the price into its object on OK.
    bool keepsPrice = false;
    // The Make New Character at pc made children and waits for them to be built.
    bool childrenPending = false;
    // Ticks a Generic Sims Call 0x1D in this frame may still wait for a character to load, below 0 for
    // no end. None until one first runs. Like the game's, it carries on to the next 0x1D in the frame.
    std::optional<std::int16_t> characterWaits;
    // How far the Camera Control at pc has got (0 not started).
    std::uint8_t cameraStep = 0;
    // The frame runs the Sim's current interaction, which ends when it returns.
    bool runsInteraction = false;
    // Which one (its QueuedInteraction::id).
    std::uint32_t interactionId = 0;
    // The frame is in its Sim's list of objects in use: pushing it raised the use count (object data
    // 0x3E) of the object it runs on, and taking it off lowers it. Interactions, the trees Run
    // Functional Tree pushes and the trees of walks and turns are, but not a door's Portal tree.
    bool inUseList = false;
};

struct ThreadState {
    std::array<std::int16_t, kTempCount> temps{};
    // The stack object a new run starts with (and the bottom frame's when a run ends). While
    // running, each frame keeps its own and a called tree starts with its caller's.
    std::int16_t stackObjectId = 0;
    std::vector<Frame> frames;
    std::uint32_t codeGroup = 0;
    std::optional<bool> pendingResult;
    std::int32_t sleepTicks = 0;
    // The step count as this thread raised the step limit. Lowering it puts the count back to this,
    // so steps run under the raised limit don't count (see Limits::maxRaisedSteps).
    std::size_t stepsAtRaise = 0;
    // How often the object was started over or reset while its own code ran. A run in progress sees by
    // it that its frames were replaced.
    std::uint32_t restarts = 0;
    // The Sim's route ends once the primitive that is still working on it returns. The walk's clips
    // fade out when the Sim starts over, and are gone at once when it is reset.
    enum class RouteEnd : std::uint8_t { None, Fading, AtOnce };
    RouteEnd routeEnd = RouteEnd::None;
    // The object is to be reset once the tree run at once for it has returned.
    bool resetWaits = false;
    // Of the last finished instruction, or the last tree that returned to it.
    bool lastResult = false;

    bool isRunning() const { return !frames.empty(); }
};

// The tile an object stands on, as the game keeps it: the whole parts of the saved x and y
// and the level, one byte each.
class CodeSource;
class LuaRuntime;

// A joint of an object's model at rest: its place in the model (model units are tiles), its turn
// about the vertical axis in radians and its height above the model's origin.
struct ModelBone {
    float x = 0;
    float y = 0;
    float yaw = 0;
    float z = 0;
    bool missing = false;  // stands in for a joint the model lacks (see jointOrMiddle)
};

struct Tile {
    std::uint8_t x = 0;
    std::uint8_t y = 0;
    std::uint8_t level = 0;

    auto operator<=>(const Tile&) const = default;
};

// A change Set Motive Change put on a Sim: the motive moves by perTick each tick until it
// reaches limit.
struct MotiveChange {
    std::uint8_t motive = 0;
    float perTick = 0;
    float limit = 0;
};

constexpr std::int32_t kOffLot = -65536;

// The queue icon an interaction gets before it is queued (a pie menu line, autonomy's pick): picture
// `index` of the object type `guid` when that is set, else the object `object` (0: the one the
// interaction is on).
struct InteractionIcon {
    std::int16_t object = 0;
    std::uint32_t guid = 0;
    std::uint32_t index = 0;
};

// One of autonomy's picks a Sim remembers: the line `interaction` (its id) on `object` (a multi-tile
// object's lead) until the tick `until`.
struct AutonomyMemory {
    std::int16_t object = 0;
    std::uint16_t interaction = 0;
    std::uint64_t until = 0;
};

// An interaction waiting in a Sim's queue: interaction `index` of an object's interaction table.
struct QueuedInteraction {
    std::int16_t object = 0;
    std::uint32_t group = 0;  // the object's code group
    std::uint16_t index = 0;
    std::uint16_t action = 0;
    std::int16_t priority = 0;
    std::array<std::int16_t, 4> args{};
    // Who it is with (the game's second object of an interaction): the object, unless Push
    // Interaction names another. 0 means the object. Social animations are named for it.
    std::int16_t partner = 0;
    // Who queued it: a script's push, the player's pie menu, or a push autonomy chose (for the log).
    enum class Source : std::uint8_t { Script, Player, Autonomy };
    Source source = Source::Script;
    // Push Interaction byte 3 bit 3, the game's flag 0x40.
    bool keepsShownName = false;
    // A continuation (Push Interaction byte 3 bit 2): it starts as soon as the interaction before
    // it ends, before the Sim's main loop runs again.
    bool continuation = false;
    // Push Interaction byte 14 bit 4, the game's flag 0x4000. While the Sim's interrupted interaction
    // has it (SimObject::interrupted), Idle for Input starts no continuation.
    bool holdsContinuations = false;
    // It joins what another Sim does, from a pie menu's join line.
    bool joining = false;
    // The object whose script pushed it, which the game saves with it. -1 for one the player or
    // autonomy picked.
    std::int16_t pushedBy = -1;
    // The selected Sim's queue has shown it. Showing it reads its name, which takes the game's flag
    // 0x80 (name not read yet) off for good.
    bool nameShown = false;
    // The game's flags 4, 8, 0x10 and 0x2000 from its last test (see testedFlags), which it saves
    // with it. Empty when it has not been tested since the lot loaded.
    std::optional<std::int32_t> testFlags;
    // The Sim's object data 0x65 after that test, which the game saves with it too.
    std::int16_t testValue = 0;
    // Its picture object was deleted while it ran, which leaves it without one and gives it the
    // game's flag 0x10.
    bool lostIcon = false;
    // Whether it counts as autonomous ("Interaction Autonomous", person data 0xA6, while it runs).
    // The game's flag 0x400, which it saves with it: set on autonomy's pick and, on a Sim's push,
    // copied from the interaction that Sim runs as it pushes.
    bool markedAutonomous = false;
    // Its interaction table line's flags and attenuation code and value (see attenuationOf), from
    // which the game works out what it saves with a new interaction. 0 for none.
    std::uint32_t lineFlags = 0;
    std::uint32_t attenuationCode = 0;
    float lineAttenuation = 0;
    // The queue shows picture `iconIndex` of the object type `iconGuid` when it is set, else of
    // icon(). With neither it leaves the interaction out.
    std::uint32_t iconGuid = 0;
    std::uint32_t iconIndex = 0;
    std::int16_t iconObject = 0;
    // Push Interaction named the Sim it is with, but no object has that id. Then it has no icon
    // object, as with the pregnancy's hidden "*" interactions.
    bool noIconObject = false;
    // The object whose picture the queue shows: `iconObject`, else `partner`, else `object`.
    // 0 for none.
    std::int16_t icon() const {
        return iconObject != 0 ? iconObject : noIconObject ? std::int16_t{0} : partner != 0 ? partner : object;
    }
    // Interaction table flag 0x8000: the queue shows it in a column under its first icon.
    bool nested = false;
    // It runs a tree of its own rather than one of its object's interaction table lines, as a save
    // gives it with line -1. Its index is then 0.
    bool ownTree = false;
    // The player cancelled it while it ran. The queue shows it crossed out until it ends.
    bool cancelled = false;
    // Tells it from the Sim's other interactions while it waits and runs (1 and up, see
    // SimObject::nextInteractionId).
    std::uint32_t id = 0;
    // Push Interaction can link interactions, even on different Sims, so that one ending drops the
    // other (see dropLinkedInteractions). `linkId` is its own link number and `linkedId` the one it
    // drops. 0 for none.
    std::uint16_t linkId = 0;
    std::uint16_t linkedId = 0;
    // The id it was saved with, for one the lot gave back. A save writes it over the saved
    // interaction with that id, which keeps the fields the engine does not work from.
    std::optional<std::uint16_t> savedId;
    // Its name in the queue's tooltip: the pie menu line it was chosen from. Empty for its
    // interaction table line's.
    std::string name;
    // The game's flag 0x20. Empty until it stops being the running one.
    std::optional<bool> resultWhenLeft;
};

// A material Change Material put on a mesh group of an object's model (an empty group: the whole model).
struct MaterialChange {
    std::string group;
    std::string material;
    bool operator==(const MaterialChange&) const = default;
};

// A recolour chosen for one subset of an object's model, as the save's per-subset recolour list
// holds it: the model, the subset and the material of the recolour family.
struct ChosenRecolour {
    std::string model;
    std::string subset;
    std::string material;
};

// How many attributes the game gives a new object of a type: the definition's count (OBJD 0x3A), at
// least 8.
inline std::size_t attributeCount(const objd::ObjectDefinition& definition) {
    constexpr std::size_t kLeast = 8;
    return std::max<std::size_t>(definition.field(objd::field::kNumAttributes), kLeast);
}

// Why a tree another object ran on an object at once failed.
struct FailedRun {
    std::string why;
    // It was a primitive the engine doesn't run yet, which never asks the player.
    bool gap = false;
    // The tree that failed and its line, for the log. All zero when not known.
    std::uint32_t group = 0;
    std::uint16_t instance = 0, line = 0;
};

struct SimObject {
    std::int16_t id = 0;
    // When it came onto the lot, counted from 1 over created and loaded objects alike. The game
    // keeps its Sims in this order. Not saved.
    std::uint32_t addOrder = 0;
    // How strongly its lights shine (set by Change Light, 1 until a script sets it). Not saved.
    float lightStrength = 1;
    // Change Material's changes in the order they apply. One for the whole model replaces all
    // before it. `materialVersion` goes up whenever they change. Not saved yet.
    std::vector<MaterialChange> materialChanges;
    std::uint32_t materialVersion = 0;
    // The mesh groups cut as an object went into or left one of its slots, each with the material it
    // showed then, named "<material>-cutout-<mask>": the hole a sink makes in a counter's top. The
    // mask "0" is no hole.
    std::vector<MaterialChange> holes;
    // The shapes it had when it was put away, for one made from an archive (an eaten cake slice).
    std::vector<cobject::SavedBlend> storedShapes;
    // Its per-subset recolour list: the save's, or the colours Buy mode gave it when it was bought.
    std::vector<ChosenRecolour> recolours;
    // Its recolor's materials, entry n + 1 standing in for entry n of its material names (string
    // table 0x88) when not empty. Read from the lot's save.
    std::vector<std::string> materialNames;
    // The material names as the lot's save holds them, kept once a chosen recolour fills in more.
    // The game's saves write them back without the recolour's names.
    std::optional<std::vector<std::string>> savedMaterialNames;
    // The model a script last gave it by changing its graphic (object data 0), as its model names
    // (string table 0x85) give it. Empty until then, and the saved or created model shows. Not saved yet.
    std::string model;
    std::uint32_t group = 0;
    objd::ObjectDefinition definition;
    // World lists it by this GUID, whatever a script writes to its definition later.
    std::uint32_t addedGuid = 0;
    // As many as the type's definition gives a new object (attributeCount), or as many as the save
    // kept for a loaded one. A loaded object whose type changed since the save takes its type's count.
    std::vector<std::int16_t> attributes;
    std::array<std::int16_t, kSemiAttributeCount> semiAttributes{};
    std::array<std::int16_t, kObjectDataCount> data{};
    // Only Sims use most of it: it takes no memory on an object until something writes it (see LazyArray).
    LazyArray<std::int16_t, kPersonDataCount> personData;
    std::array<float, kMotiveCount> motives{};
    // The objects it holds relationship variables towards, in the order the game's table keeps
    // them (see relationship_table.hpp). Saved as its relationship list.
    std::vector<std::uint32_t> relationshipTable;
    // The motives as the last decay step left them, before the mood was worked out. Saved as the
    // Sim's second set of motives.
    std::array<float, kMotiveCount> motivesAtDecay{};
    std::vector<MotiveChange> motiveChanges;
    // The tick a Sim's motives last decayed (they decay every 60 ticks). Not saved.
    std::int64_t motivesUpdatedAt = 0;
    std::vector<QueuedInteraction> queue;  // a Sim's interaction queue, oldest first
    // The running interaction's name in the queue's tooltip: its own when it starts, then what
    // Add/Change the Action String sets (empty: its interaction table line's).
    std::string actionString;
    // Who the interaction it runs is with (see QueuedInteraction::partner). A load takes it from the
    // saved interaction's icon object.
    std::int16_t interactionPartner = 0;
    // Object flag 0x2000: Shift was held at the last hover or click on it (or another part with the same
    // lead, object data 0x13). With testingCheatsEnabled on, its lines that start are only debug lines.
    bool shiftClicked = false;
    std::uint32_t actionIconGuid = 0;
    std::uint32_t actionIconIndex = 0;
    std::int16_t actionIconObject = 0;
    // The interaction the Sim runs, from when Idle for Input or Gosub Found Action starts it until
    // its tree returns. Its icon is the action icon above. Not saved yet.
    Boxed<QueuedInteraction> running;
    // The one Idle for Input started at once (operand byte 4 bit 0) on top of it, until its tree
    // returns, with its own name and icon. Not saved yet.
    Boxed<QueuedInteraction> runningSub;
    // The last interaction on an object that stopped being the running one. Empty once its object is deleted.
    Boxed<QueuedInteraction> interrupted;
    // The id the Sim's last queued interaction got.
    std::uint32_t nextInteractionId = 0;
    // The depths of the trees started on a Sim's own stack as runs of their own (Run Tree by Name
    // modes 2 and 3, Run Functional Tree, Idle for Input, Gosub Found Action, a walk's or a turn's
    // trees), each until it returns.
    std::vector<std::size_t> runDepths;
    // The Sim's current interaction as the game keeps it beside the queue: none yet, a blank one
    // while the Sim has nothing to do, or the interaction it started last. Each time a Sim's runs
    // all return with a blank one, the blank one is replaced by a new one with the next id from
    // the simulator's id counter. A Sim loaded with the lot keeps the runs and the kind of current
    // interaction it was saved with, or starts with a blank one.
    enum class CurrentInteraction : std::uint8_t { None, Blank, Started };
    CurrentInteraction currentInteraction = CurrentInteraction::None;
    // The id of that blank interaction, which a save writes. 0 while the Sim has none yet.
    std::uint16_t blankId = 0;
    // The vacation collectibles the Sim has unlocked, a bit each (bits 0-31, then 32-63), saved with it.
    std::array<std::uint32_t, 2> vacationCollectibles{};
    // The queue icon of autonomy's last pick, which Gosub Found Action gives the interaction it
    // starts. Not saved yet.
    InteractionIcon foundIcon;
    // Its name (empty: its line's) and the params its action tree runs with. Not saved yet.
    std::string foundName;
    std::array<std::int16_t, 4> foundParams{};
    // Object arrays (Array Operation), each a list of 16-bit values.
    std::vector<std::vector<std::int16_t>> arrays;
    // One iterator (an element index) per array, saved after the arrays.
    std::vector<std::int16_t> arrayIterators;
    // Container slots: the id of the object held in each, 0 when empty.
    std::vector<std::int16_t> slots;
    // A Sim's objects in view for Set to Next 0x18. Each tick the Sim runs marks the list stale. The
    // next search from the start then makes it again, and later searches walk the same list.
    std::vector<std::int16_t> inView;
    bool inViewStale = true;
    // The other Sims this one has in sight, by id (see watchPeople). Never saved, so a loaded Sim
    // notices everyone anew.
    std::vector<std::int16_t> peopleInSight;
    // The tick a Sim last looked for something to do by itself (Find Best Interaction runs once a tick).
    std::optional<std::uint64_t> autonomyTick;
    // Autonomy's recent picks (see findBestInteraction). Not saved yet.
    std::vector<AutonomyMemory> autonomyMemory;
    // Script data tables (ObjectDataTable).
    DataTables dataTables;
    // Whether a script changed the tables since the lot loaded, which has the save write them.
    bool dataTablesChanged = false;
    // The object's own token, which Manage Inventory copies tokens into and out of, and where the
    // last token copied in came from. Trees read and write these values as data owner 0x27
    // (Temporary Token), fields 0-7 in this order, and the object saves them.
    InventoryToken token;
    struct TokenSource {
        std::int16_t kind = 0;
        std::int16_t id = 0;
        std::int16_t counted = 0;  // 0 singular, anything else counted
        std::int16_t index = 0;    // counted from 0
        std::int16_t guidLow = 0;
        std::int16_t guidHigh = 0;
        std::int16_t flags = 0;    // the token's flags when copied in
        std::int16_t propertyCount = 0;
    } tokenSource;
    // None while the object is not on the lot (new objects, objects saved off the lot).
    std::optional<Tile> tile;
    // 0 when it was never put on a tile.
    std::uint64_t tileOrder = 0;
    // Exact position in 1/65536 tiles, as the game keeps it. -1 tile (-65536) when off the lot.
    std::int32_t x = kOffLot;
    std::int32_t y = kOffLot;
    std::int32_t level = 1;  // 1 = ground
    // Object data 0x6C to 0x6F as of the last placing, in hundredths of a tile and degrees.
    struct DrawnOffset {
        std::int16_t x = 0, y = 0, height = 0, turn = 0;
        bool operator==(const DrawnOffset&) const = default;
    };
    static constexpr std::size_t kDrawnOffsetField = 0x6C;
    DrawnOffset drawnOffset;
    void takeDrawnOffset() {
        drawnOffset = {data[kDrawnOffsetField], data[kDrawnOffsetField + 1], data[kDrawnOffsetField + 2], data[kDrawnOffsetField + 3]};
    }
    // The offset it is drawn with out of a slot. A walk's clips play without one.
    DrawnOffset offsetOnLot() const { return walking && walking->started ? DrawnOffset{} : drawnOffset; }
    // A stair piece's staircase number (saved as its record's header value 4), -1 for other objects,
    // and the height its step stands at (header value 3), which needn't be its storey's floor.
    std::int32_t staircase = -1;
    float stairHeight = 0;
    // Height over the storey's floor of other objects (header value 3), such as a chimney's tops.
    float elevation = 0;
    // Above its usual place, for objects with data 0x52 bit 0x200.
    float hangHeight = 0;
    bool rehung = false;  // the player changed hangHeight since the lot loaded
    // Held with Ctrl+Alt down.
    bool sharesWall = false;
    ThreadState thread;
    // The outfit Change Outfit last put on a Sim, for the scene to draw: a category (in the scripts'
    // numbering, as person data 0x08 "Current Outfit" keeps it) and, when given, the GUID of the
    // outfit's source.
    struct OutfitChange {
        std::int16_t category = 0;
        std::optional<std::uint32_t> sourceGuid;
        // The category flag the game gives the outfit number, as age data keys its lists: 1
        // everyday for 0, 7, 12 and any number it doesn't know.
        std::uint32_t categoryFlag() const;
    };
    std::optional<OutfitChange> outfitChange;
    // None before the Sim is dressed. Person data 0x08 can be ahead of it, as a dresser sets that
    // before the clothes change.
    std::optional<std::int16_t> wornOutfit;
    // Special outfit looks (Seasons' frost, sunburn and rosy cheeks) Generic Sims Call 0x4E toggled
    // since the scene last dressed the Sim, oldest first. The collection is an instance of type
    // 0x6C4F359D, group 0x4F184AA9.
    struct LookToggle {
        std::uint32_t collection = 0;
        bool on = false;
        bool vampire = false;  // a vampire's body and scalp (Generic Sims Call 0x45) in place of a collection
    };
    std::vector<LookToggle> lookToggles;
    // Clothes bought in a shop since the scene last dressed the Sim, oldest first, for the outfit of
    // this category flag. Only Sims who aren't played wear them at once.
    struct BoughtClothes {
        std::uint32_t category = 1;
        std::vector<scenegraph::Link> pieces;
    };
    std::vector<BoughtClothes> boughtClothes;
    // Hair overrides Generic Sims Calls 0x2E and 0x2F gave or took off since the scene last dressed the
    // Sim, oldest first: the hair's family GUID as text, or none to take the override off.
    std::vector<std::optional<std::string>> hairOverrides;
    // Face overrides Generic Sims Call 0x35 put on or took off since the scene last drew the Sim's
    // face, oldest first: a face overlay's family GUID as text, and whether it is worn.
    struct FaceOverride {
        std::string family;
        bool on = false;
    };
    std::vector<FaceOverride> faceOverrides;
    // Skins Generic Sims Call 0x3C gave the Sim since the scene last dressed it, oldest first, each a
    // GUID as text.
    std::vector<std::string> skinChanges;
    // The age Age last gave a Sim, for the scene to build its new body: 1 toddler, 2 child, 4 teen,
    // 8 adult, 0x10 elder, 0x40 young adult.
    std::optional<std::uint32_t> newAge;
    // What Animate Sim or Animate Object last started on it, while it plays.
    std::optional<PlayingAnimation> animation;
    // The Animate Sim clip a Sim was playing when the lot was saved, with its rate and how far it had
    // played. The game keeps that clip for the Animate Sim the Sim waits in, so that primitive carries on
    // with it when it runs again instead of starting the clip anew from its operands and temps.
    struct ResumedClip {
        std::string name;
        float speed = 1;
        double playedMs = 0;
        std::optional<AnimationAnchor> anchor;  // the one it was saved with
        float hurryRate = 1;
        float fadesPast = 0;
        std::optional<float> atMs;              // set only for a clip hurried or started partway
        float turn = 0;
        float weight = 1;
    };
    Boxed<ResumedClip> resumedClip;
    // When the last Animate Sim clip or walk ends and began fading out (clock ms). What starts right after
    // can start by them (see walkStart). A walk's clips play on until `walkGoneMs`. The next clip or walk
    // clears them.
    struct LastClip {
        double endMs = 0;
        double fadeOutMs = 0;
        std::optional<double> walkGoneMs;
    };
    std::optional<LastClip> lastClip;
    // See LocoClip::loopPhase. 0.5 when not known.
    float lastFoot = 0.5f;
    // The clip Animate Sim or Reach/Put started last, which a save names.
    std::string lastStarted;
    // The container a Sim was last put in and the name hash of its slot's bone (see AnimationAnchor),
    // and when, on the world's clock. Animations it starts while still there hang from that bone.
    AnimationAnchor anchor;
    double anchoredAtMs = 0;
    // The room at the last Room Changed check (OBJf 7), -1 before the first.
    std::int16_t checkedRoom = -1;
    // The Animate Sim clip it last finished, while that fades out (see PlayingAnimation::blendsOut).
    // For an object, the clip Animate Object last replaced. An instant Animate Stop removes it.
    std::optional<PlayingAnimation> ending;
    // The last few clips an object lost before that, newest last. A clip can come and go within one
    // tick, unseen, and the shape it gave its model still stays: a served plate's whole pastries.
    std::vector<PlayingAnimation> goneClips;
    void loseClip(std::optional<PlayingAnimation>& clip);
    // Animations laid over it, oldest first.
    std::vector<PlayingOverlay> overlays;
    // Where a Sim's head looks (Look At): the head's controller, and what each look it was given
    // looks at, newest last, while the controller may still tell of it.
    LookController look;
    std::vector<LookTarget> lookTargets;
    double lookCallsAtMs = -1;
    int lookCalls = 0;
    int looksStarted = 0;
    // `entry` is which of the Sim's attached animations it was.
    struct RestoredLook {
        int request = 0;
        std::size_t entry = 0;
        double atMs = 0;
    };
    std::optional<RestoredLook> restoredLook;
    // A Sim's facing once it has turned (see turn.hpp). Before that, its direction (data 1).
    std::optional<float> heading;
    Boxed<Turning> turning;
    Boxed<Walking> walking;
    // Clock ms.
    std::optional<double> routeEndedMs;
    // The walk sets Assign Locomotion Animations pushed, newest last. With none a Sim walks with its
    // own set.
    std::vector<PushedWalkSet> walkSets;
    // Which entry of the Sim's walk list its walks last took, as a save holds it: 0 and 1 are its own
    // walk and run, then two for each pushed set. kNoWalkEntry when that set was taken off since, and
    // none when not known.
    std::optional<std::int32_t> walkEntry;
    // The entry my walks take now, the newest walk's. My runs' is the one after it.
    std::int32_t newestWalkEntry() const { return static_cast<std::int32_t>(2 * walkSets.size()); }
    // Once sets were taken off: the entry my walks last took may be gone with them.
    void forgetRemovedWalkEntry() {
        if (walkEntry && *walkEntry > newestWalkEntry() + 1) {
            walkEntry = kNoWalkEntry;
        }
    }
    // My last walk once its route handed back to its script: its clips play out their fade under
    // what I do next (see walkWeight). It only shows, so it isn't saved.
    struct WalkTail {
        WalkPlan plan;
        double startMs = 0;  // when the walk started, on the world's clock
        WalkPath path;       // the walk's path, which its clips play on to the end of
        std::int32_t level = 1;
    };
    Boxed<WalkTail> walkTail;
    // When my last interrupted or blocked walk settled (clock ms): the pose I was in fades out over
    // kSettlePoseMs while the walk pose fades in and out over kSettleWalkPoseMs. It only shows, so it
    // isn't saved.
    std::optional<double> walkSettledMs;
    // A routing slot this object was given in place of its type's slot 0 (see route_destinations.hpp).
    Boxed<slot::Entry> ownRoutingSlot;
    // The destinations a Sim's router made for it to make way, until nothing uses them.
    std::vector<std::int16_t> destinations;
    Boxed<PostRouteWait> postRoute;
    Boxed<Reaching> reaching;
    // Reaches whose script is gone because the Sim started over. Their objects still change hands
    // when the clip gets there, and its other events still come. They aren't saved.
    std::vector<Reaching> leftReaches;
    // The object my last animation was aimed at or played on, 0 for none. Some of its sounds are named after it.
    std::int16_t handling = 0;
    // Timers On Timer set on it, in the order they were set.
    std::vector<ObjectTimer> timers;
    // The effects it was playing when the lot was saved, which start again as the lot opens: by name,
    // the bone they play at, their number, what started them (as EffectCommand::kind) and the byte
    // saved for whether stops of all its effects spare them (nonzero). Emptied once started.
    struct SavedEffect {
        std::string name, bone;
        std::int32_t number = 0;
        std::uint8_t kind = 2;
        std::uint8_t keep = 0;
    };
    std::vector<SavedEffect> savedEffects;
    std::uint32_t simResets = 0;
    // It is reset as its turn ends, or on its next turn when another object ran the tree.
    std::optional<FailedRun> failedRun;
    // Whether its scripts run on while the game is paused (the plumbob, which follows the selected
    // Sim). It is object data 0x3C as the object was last loaded or reset, so a script setting that
    // field later changes nothing until the next reset.
    bool runsWhilePaused = false;
    // Its own type is gone (see content::useFallbackTypes).
    bool fallbackType = false;
    // The "Route - Step Over" object by which Sims step over this one while it lies on the floor, 0 for
    // none (see updateStepOver). Object data 0x50 holds it too, and the portal's data 0x51 this object.
    std::int16_t stepOver = 0;
    static constexpr std::size_t kStepOverField = 0x50, kStepOverOwnerField = 0x51;
    bool removed = false;
    // Removed for scripts but kept on the lot until it unloads (see World::keepUntilUnload).
    bool keptUntilUnload = false;
    // Kept after a script deleted it, for the archive of an inventory it was put away in. It is not
    // drawn.
    bool keptForArchive = false;
    // Whether its On Delete function (OBJf entry 0x31) has run since it was last deleted, so an object
    // kept for its archive runs it once, when the script deletes it, as the game does.
    bool onDeleteRan = false;
    // While its delete runs its functions. Set to Next passes over it then, so the new plumbob a
    // plumbob's Cleanup makes doesn't find the old one still in its holder and delete itself.
    bool deleting = false;
    // While Remove Object takes it away, so a script that runs meanwhile doesn't start that over.
    bool removing = false;
    // Deleted without "clean up all": a Sim reset because it was using this keeps from resetting the
    // other objects it was using (see LotSimulation::forget).
    bool sparesOthersInUse = false;
    // The two rooms its portals joined when it last checked (see portalRoomsChanged), -1 before.
    // Not saved, as in the game.
    std::array<std::int16_t, 2> portalRooms{-1, -1};

    bool isPerson() const { return definition.field(objd::field::kType) == kPersonType; }

    // Motive changes end with the interaction that added them. An interaction on no object leaves the
    // interrupted one as it was.
    void leaveInteraction() {
        motiveChanges.clear();
        if (running && running->object != 0) {
            interrupted = running;
            interrupted->resultWhenLeft = thread.lastResult;
        }
    }
};

// Data 0x2A bit 0x2000, as fence lamps have.
inline bool standsOnFencePost(const SimObject& object) {
    constexpr std::uint16_t kOnFenceTop = 0x2000;
    return (static_cast<std::uint16_t>(object.data[0x2A]) & kOnFenceTop) != 0;
}

// A sound a script starts or stops (Play/Stop Sound Event) on an object (its source).
struct SoundEvent {
    std::string name;
    std::int16_t source = 0;
    bool stop = false;
};

// What an Effect Stop/Start primitive asks of an object's effects.
struct EffectCommand {
    enum class Do : std::uint8_t {
        Start,      // starts `name`, `hard` as said, `keep` protecting it from stops of all
        StartOnce,  // plays `name` once, with no way to stop it
        Stop,       // stops `name`, `hard` as said
        StopAll,    // stops all of `kind` (0: every kind) but those with `keep`, `hard` as said
        SetState,   // `state` of the state lists, for effects with `keep` too
    };
    Do what = Do::Start;
    std::int16_t object = 0;
    std::string name;
    std::string bone;  // empty: on the object's own node
    int number = 0;    // a third name, for the same effect on the same bone several times over
    int kind = 2;      // 2 the primitive's effects, 5 its queued ones, 7 a kind nothing is seen to start
    bool hard = false;
    bool keep = false;
    // After a start, the texture to show instead of the effect's own and the atlas frame to start at, as balloons
    // show a picture. No texture: none given.
    std::string picture;
    int firstFrame = 0;
    // With a GUID, `picture` names a picture still to be made: that object type's thumbnail, using its image
    // `pictureIndex`, or the portrait of neighbor `pictureNeighbor` when the type is a Sim's.
    std::uint32_t pictureGuid = 0;
    std::int16_t pictureNeighbor = 0;
    std::uint32_t pictureIndex = 0;
    bool pictureIsMemory = false;  // a type that isn't a Sim's shows its picture as a memory, or none if it isn't one
    std::optional<int> pictureNumber;  // a score to show as text instead, drawn with its sign
    std::optional<swaf::Want> pictureWant;  // a want or fear to show as its target or icon and its badge instead
    // A start that waits its turn in the object's queue: the highest priority first, given up after `queueWait` ticks.
    bool queued = false;
    int queuePriority = 0, queueWait = 0;
    bool clearsQueue = false;  // a stop that also forgets the object's queue
    int state = 0;
};

// A text notification (Dialog type 8), the message bubble at the top right of live mode. Style 0
// shows a Sim's bubble, 1 the system's, 2 the system's with Ignore and Learn More buttons. The
// picture is a neighbor's Sim or an object type, and `extra` names an object shown beside the text
// (0 for none). Priority puts it before lower ones, and it closes itself after `timeout` seconds of
// unpaused real time (0: only when closed). `version` changes whenever its text, picture, priority
// or timeout does, which starts its countdown again.
struct Notification {
    std::int16_t id = 0;
    std::uint8_t style = 0;
    std::string text;
    std::int16_t neighbor = 0;
    std::uint32_t objectType = 0;
    std::int16_t extra = 0;
    std::uint8_t priority = 0;
    std::uint8_t timeout = 0;
    std::uint32_t version = 0;
};

// A neighborhood's neighbors and relationships as saved. Relationship values are 32-bit, as the
// game keeps them. The Relationship primitive moves their low 16 bits.
struct SavedNeighbor {
    std::uint32_t guid = 0;
    std::vector<std::int16_t> personData;
    Genome genes;  // its DNA (SDNA), empty when none is saved
    // A baby made during play: the parents its genes are from (the first one carried it). A human's
    // face is blended from theirs, by which gave each region, and a draw picks its eyebrows.
    std::int16_t parentA = 0, parentB = 0;
    FacePicks facePicks;
    // As the faceBlendLimits cheat was at its birth.
    bool faceBlendLimits = true;
    std::uint32_t browDraw = 0;
    // Made from a template during play (Make New Character): its age flag, gender (1 female, 2 male),
    // the skin asked for (1 to 4 a tone, anything else drawn) and the GUID of the outfit object its
    // clothes come from (0 for none).
    struct MadeAs {
        int age = 0, gender = 0, skin = 0;
        std::uint32_t outfit = 0;
    };
    std::optional<MadeAs> madeAs;
    // Made for a person type without a neighbor (an NPC such as Rod Humble), at load or as such a Sim
    // is made or starts over. Its look comes with the type, so it has no character file.
    bool forType = false;
    // The neighbors its description lists relationships towards, in the order the game's table
    // holds them after loading it (see relationship_table.hpp).
    std::vector<std::uint32_t> relationshipTable;
};

struct SavedNeighborhood {
    std::set<std::int16_t> neighborIds;
    std::map<std::int16_t, SavedNeighbor> neighbors;
    std::set<std::int32_t> lotIds;
    std::map<std::int32_t, std::uint8_t> lotTypes;    // each placed lot's type (its description)
    std::map<std::int32_t, std::string> lotNames;     // and its name
    std::map<std::int32_t, std::int32_t> lotOwners;   // and its owner, a neighbor id
    std::set<std::int32_t> visitedLots;
    // The businesses by lot, empty for a record that can't be read.
    std::map<std::int32_t, std::optional<business::Business>> businesses;
    std::map<std::int32_t, std::uint32_t> lotHobbies;  // and its hobby flags, bit 0 the first hobby
    std::map<std::int32_t, std::pair<std::uint32_t, bool>> lotStandings;  // and its standing (see content::Neighborhood)
    std::map<std::int32_t, std::int32_t> lotBuildings;  // each apartment's building
    // Each building's apartments lived in: lot, family, control room and roommate (see content::Neighborhood).
    std::map<std::int32_t, std::vector<std::array<std::uint32_t, 4>>> apartments;
    std::map<std::int32_t, std::map<std::int16_t, std::int16_t>> lotRoomLights;  // each lot's saved room light percents
    std::map<std::int32_t, std::int32_t> lotNeighborhoods;  // and the id of the neighborhood placing it
    // And the tiles it covers in that neighborhood: its corner and its corner plus its size, end
    // exclusive. The size is turned when it is placed a quarter turn from how it was built.
    std::map<std::int32_t, std::array<std::int32_t, 4>> lotRects;
    // Each neighborhood's saved values by its id, which scripts read as neighborhood data (NGBH).
    using Values = std::array<std::int16_t, 16>;
    std::map<std::int32_t, Values> neighborhoodValues;
    std::map<std::uint32_t, std::int32_t> familyLots;  // each family's home lot (FAMI instance -> lot, 0 for none)
    std::map<std::uint32_t, std::string> familyNames;  // and its name
    std::set<std::uint32_t> emptyFamilies;
    std::vector<std::string> groupNames;               // the outing groups' names (see content::Neighborhood)
    std::optional<std::int32_t> nextGroupNumber;       // and the number the next group gets
    std::map<std::int32_t, std::string> neighborhoodNames;  // each neighborhood's name by id
    std::map<std::uint32_t, std::int32_t> familyCurrentLots;   // and the two other lots its FAMI saves
    std::map<std::uint32_t, std::int32_t> familyVacationLots;
    std::map<std::uint32_t, std::int32_t> familyFunds;       // and its funds (FAMI)
    std::map<std::uint32_t, std::int32_t> familySavedFunds;  // and its funds when its lot was last saved (FAMI)
    std::map<std::uint32_t, std::uint32_t> familyFlags;  // each family's saved flags (FAMI)
    std::map<std::uint32_t, std::uint32_t> familyAlbums;  // and its story album's number, 0 for none (FAMI)
    // Each family's FAMI value4, which orders the game's families (highest first). Its meaning is not known yet.
    std::map<std::uint32_t, std::int32_t> familyRanks;
    std::set<std::uint32_t> studentFamilies;  // the households of university students (FAMI)
    std::map<std::uint32_t, std::vector<std::uint32_t>> familyMembers;  // each family's members' GUIDs (FAMI)
    std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>> relationships;
    std::map<std::int16_t, std::vector<famt::Tie>> familyTies;  // each neighbor's, in saved order
    std::map<std::int16_t, std::vector<swaf::Want>> wants;  // each neighbor's current wants
    std::map<std::int16_t, std::vector<swaf::Want>> fears;  // and fears
    std::map<std::int16_t, swaf::Slots> wantSlots;          // and their slots and hold limit
    std::map<std::int16_t, WantHistory> wantHistories;      // and their want histories
    std::map<std::int16_t, swaf::Want> lifetimeWants;       // and their lifetime wants
    std::shared_ptr<const ngbh::Neighborhood> record;      // inventories, null when not saved
    std::map<std::int16_t, DataTables> dataTables;         // each neighbor's script data tables
    std::optional<std::int32_t> id;                         // this neighborhood's id
    std::optional<std::int16_t> nextNeighborId;             // where new neighbor ids start, as saved
    // Every neighborhood of the Neighborhoods folder by id, as NeighborhoodManager lists them.
    std::shared_ptr<const std::map<std::int32_t, nhoodid::NeighborhoodId>> allNeighborhoods;
    // By prefix, the ids of a main neighborhood and its sub-neighborhoods as the game keeps them
    // (see savedNeighborhood): the main one first, then the others.
    std::shared_ptr<const std::map<std::string, std::vector<std::int32_t>>> neighborhoodLists;
};

// The distance between two objects in tiles, as Get Distance To and the scripts' ObjectManager
// getDistanceBetweenObjects measure it: a storey between them counts as 10 tiles.
float objectDistance(const SimObject& a, const SimObject& b);

// The seconds since 1997-02-02 00:00 on this computer's clock, which new GUIDs count (see
// World::nextGuidCount).
std::int64_t secondsSince1997();

// Takes `counts` new GUID counts in a row and gives the first. The counts are the seconds since 1997,
// each at least one past the last count any caller took this run, as the game has one GUID maker for
// the whole run. Safe to call from any thread.
std::uint32_t takeGuidCounts(std::uint32_t counts);

struct WantText {
    std::string name, help;
};

class World {
public:
    // A new object under the lowest free id, as the game gives them. A removed object keeps its id until
    // the purge. Objects run in id order each tick, so the id decides when a new one runs.
    SimObject& create(std::uint32_t group, objd::ObjectDefinition definition, std::size_t containerSlots = 0);
    // The highest id held since the lot loaded. A freed id stays a free slot below it, so this never goes down.
    std::int16_t highestId() const { return highestId_; }
    // Recreates a saved object under its saved id.
    SimObject& restore(std::int16_t id, std::uint32_t group, objd::ObjectDefinition definition);
    SimObject* find(std::int16_t id);
    const SimObject* find(std::int16_t id) const;
    std::size_t size() const { return objects_.size() - removedCount_ - keptCount_; }

    // Removal only marks the object, as the game queues the delete: find() and searches stop
    // seeing it at once, but findIncludingRemoved() still finds it by id, so code may keep using
    // its data until purge() frees removed objects at the end of the tick.
    SimObject* findIncludingRemoved(std::int16_t id);
    const SimObject* findIncludingRemoved(std::int16_t id) const {
        return id > 0 ? byId_[static_cast<std::size_t>(id)] : nullptr;
    }
    // Removing any part of a multi-tile object removes all of its parts, as the game deletes the
    // whole object through its lead.
    void remove(SimObject& object);
    // Buy mode's sale of one object: it is removed for scripts and routes as keepUntilUnload()
    // removes it, but purge() keeps it while the undo history could bring it back. remove() then
    // deletes it for good, and restoreKept() puts it back.
    void keepSold(SimObject& object);
    void restoreKept(SimObject& object);
    // Marks an object removed for scripts, as remove() does, but leaves it on the lot: purge() keeps
    // it and it is still drawn. The game does this to a saved Placeholder or TemplatePerson as the
    // lot loads. A later remove() deletes it at the end of that tick. A save leaves it out, as no lot
    // the game has saved holds a Placeholder or TemplatePerson.
    void keepUntilUnload(SimObject& object);
    // Goes up when an object comes or goes, a script writes an object's own definition fields, which
    // hold its GUID, or gives it another model. What was worked out from the objects and their types
    // stands until it changes.
    std::uint64_t objectsVersion() const { return objectsVersion_; }
    void definitionWritten() { ++objectsVersion_; }
    void modelChanged() { ++objectsVersion_; }
    // For flipping an object's removed flag outside remove() and the other calls here. The Sim kept
    // for each neighbor stays as it was.
    void removedFlagChanged() { ++objectsVersion_; }
    // The id of the first object in id order with the GUID (a Sim only, with `person`) that scripts
    // can see, 0 when there is none. Scripts ask it inside check trees, so the answers are kept
    // until objectsVersion() moves.
    std::int16_t firstWithGuid(std::uint32_t guid, bool person) const;
    void purge();
    // The removed objects purge() has yet to free, by id.
    std::vector<std::int16_t> removedIds() const;
    const std::vector<std::int16_t>& newlyKept() const { return newlyKept_; }
    // The objects kept for their archive since the last call, whose delete runs On Delete now.
    std::vector<std::int16_t> takeNewlyKept() { return std::exchange(newlyKept_, {}); }
    // An object's use count (object data 0x3E) is how many Sims have it in their list of objects in
    // use (see Frame::inUseList): one more when such a frame goes on a Sim's stack, one less when it
    // comes off, by returning or by a reset. Frames read from a save were counted in the saved data.
    void countUse(const Frame& interaction);
    void releaseUse(const Frame& frame);
    void releaseUses(const std::vector<Frame>& frames);

    // The id of the part a choice from the pie menu on `part` runs on. A multi-tile part whose interaction
    // group (OBJD field 8) is N above 0 hands its interactions to the part whose group is -N, as the Wedding
    // Arch's end parts do to its middle. Push Interaction doesn't hand on, or a delivery car's driver would
    // never get out.
    std::int16_t interactionPart(const SimObject& part) const;

    // Objects whose route footprint may have changed: new and removed ones, and those Update
    // Footprint names. The route world takes them before it is next used, as the game does.
    // Marking any part of a multi-tile object marks every part, since all parts route by the lead.
    void markFootprintChanged(std::int16_t id);
    std::set<std::int16_t> takeFootprintChanges() { return std::exchange(footprintChanges_, {}); }
    // The same objects for the portals Sims step over them by (see updateStepOver).
    std::set<std::int16_t> takeStepOverChanges() { return std::exchange(stepOverChanges_, {}); }
    // The portal Sims step over the object by, null without one. Another object can have its id once a
    // script deleted it.
    SimObject* stepOverPortal(const SimObject& object);
    // Deletes the object's step over portal, if it has one.
    void removeStepOver(SimObject& object);

    // Objects keeping Build and Buy mode off (Generic Sims Calls 0x0A and 0x0B). An object is listed
    // once per call that blocks, and deleting it drops every entry it has.
    void blockBuildBuy(std::int16_t id) { buildBuyBlockers_.push_back(id); }
    void unblockBuildBuy(std::int16_t id) {
        if (const auto it = std::ranges::find(buildBuyBlockers_, id); it != buildBuyBlockers_.end()) {
            buildBuyBlockers_.erase(it);
        }
    }
    bool buildBuyBlocked() const { return !buildBuyBlockers_.empty(); }
    const std::vector<std::int16_t>& buildBuyBlockers() const { return buildBuyBlockers_; }

    void askToShowLot() { showLotAsked_ = true; }
    bool takeShowLot() { return std::exchange(showLotAsked_, false); }

    // Relationship variables `from` holds towards `to`, empty until first grown. A new one joins
    // `from`'s relationship table.
    std::vector<std::int16_t>& relationship(std::int16_t from, std::int16_t to);
    // The relationship variables `from` holds towards `to`, null when it holds none.
    const std::vector<std::int16_t>* relationshipIfAny(std::int16_t from, std::int16_t to) const {
        const auto it = relationships_.find({from, to});
        return it != relationships_.end() ? &it->second : nullptr;
    }

    // Rooms of the lot this world was built from (empty for worlds made in code).
    void setRooms(RoomMap rooms) { rooms_ = std::move(rooms); }
    const RoomMap& rooms() const { return rooms_; }
    // The lot's walls and fences as the game layers them for room field 6, and the GUIDs of the
    // catalog's greenhouse walls. Null until a lot sets them.
    void setWallOutline(std::shared_ptr<const WallOutline> outline, std::set<std::uint32_t> greenhouse) {
        wallOutline_ = std::move(outline);
        greenhouseFences_ = std::move(greenhouse);
    }
    const WallOutline* wallOutline() const { return wallOutline_.get(); }
    const std::set<std::uint32_t>& greenhouseFences() const { return greenhouseFences_; }
    // The lot's fences a Sim may walk over, which join the rooms on their two sides (see roomGraph).
    void setRoomJoiningWalls(std::vector<WallPiece> walls) { roomJoiningWalls_ = std::move(walls); }
    const std::vector<WallPiece>& roomJoiningWalls() const { return roomJoiningWalls_; }
    // Object data 0x1D holds the room the object stands in. Scripts compare it right after a move,
    // so every move sets it again. A spot outside the room map leaves it as it was. What is in the object's
    // slots, and in theirs, comes along to its place, level and room.
    void updateRoom(SimObject& object);
    // The objects to check for Room Changed (see SimObject::checkedRoom).
    std::vector<std::int16_t> takeRoomsToCheck() { return std::exchange(roomsToCheck_, {}); }
    // Last in the tile's list, even when it was on that tile already.
    void putOnTile(SimObject& object, const Tile& tile) {
        object.tile = tile;
        object.tileOrder = ++tilePuts_;
    }
    // Called once a lot's objects are in the order of its saved tile lists.
    void tilesLoaded() { loadedTilePuts_ = tilePuts_; }
    // True too for one never put on a tile.
    bool putSinceLoad(const SimObject& object) const { return object.tileOrder == 0 || object.tileOrder > loadedTilePuts_; }

    // The neighborhood as saved, shared between worlds (a world keeps its own changes).
    // The regions of the lot's second room layer (wall graph instance 6): 0 where its walls enclose
    // nothing. Seasons' weather counts only region 0 as possibly outside.
    const RoomMap& weatherRegions() const { return weatherRegions_; }
    void setWeatherRegions(RoomMap regions) { weatherRegions_ = std::move(regions); }
    // The floor pattern on quarter `quarter` (0-3) of tile (x, y) on `level` (0 = ground), as the lot's
    // floor grid keeps it, with x and y along the grid (as scripts count tiles). Nothing off the grid.
    using FloorPattern = std::function<std::optional<std::uint16_t>(int level, int x, int y, int quarter)>;
    void setFloorPattern(FloorPattern f) { floorPattern_ = std::move(f); }
    const FloorPattern& floorPattern() const { return floorPattern_; }
    // Whether a quarter has a surface to stand on: no pool or sunken pond, and above the ground a level tile.
    // Levels and quarters are as for the floor pattern. Unset for worlds not built from a lot.
    using Surface = std::function<bool(int level, int x, int y, int quarter)>;
    void setSurface(Surface f) { surface_ = std::move(f); }
    const Surface& surface() const { return surface_; }
    // Whether the lot's locked-tile grid marks tile (x, y) of `level` (from 0, as scripts give it),
    // none off the grid. Set by the simulation from the lot. Unset for worlds not built from a lot.
    using LockedTile = std::function<std::optional<bool>(int level, int x, int y)>;
    void setLockedTile(LockedTile f) { lockedTile_ = std::move(f); }
    const LockedTile& lockedTile() const { return lockedTile_; }
    // The platform region of a quarter, from the lot's region grid (c3DArray instance 0x14), with the
    // same levels and quarters as the floor pattern. The regions are the same on every lot: 0 the
    // house's foundation, 1 and 2 decks, 3 and 5 pools, 4 split-level interior foundations ("stages").
    // -1 or nothing where no platform is.
    using PlatformRegion = std::function<std::optional<std::int32_t>(int level, int x, int y, int quarter)>;
    void setPlatformRegion(PlatformRegion f) { platformRegion_ = std::move(f); }
    const PlatformRegion& platformRegion() const { return platformRegion_; }
    // The ground's height at tile corner (x, y), along the grid as scripts count tiles, from the lot's
    // corner height grid. A corner past the lot's edge takes the nearest edge corner's height.
    using TerrainHeight = std::function<std::optional<float>(int x, int y)>;
    void setTerrainHeight(TerrainHeight f) { terrainHeight_ = std::move(f); }
    // The lot's water height at tile corner (x, y), clamped as terrainHeight is.
    const TerrainHeight& waterHeight() const { return waterHeight_; }
    void setWaterHeight(TerrainHeight f) { waterHeight_ = std::move(f); }
    const TerrainHeight& terrainHeight() const { return terrainHeight_; }
    // Which of a tile's four triangles (split along both diagonals) holds the point (fx, fy) inside it,
    // each from 0 to 1, as the floor and platform grids number their quarters.
    static int pointQuarter(double fx, double fy);
    // How much higher than its storey's floor a Sim stands at (x, y) on `level`: 0.75 on a quarter of
    // a stage, else 0. The level and point are the platform grid's: level 0 is the ground, one below a
    // Sim's own level, and x and y run along the grid, an object's y and x.
    float standingLift(int level, double x, double y) const;
    // Level and point as for standingLift.
    bool stageAtCorner(int level, double x, double y) const;
    // Whether a Sim at (x, y) on `level` stands in a pool's region, swimming yet or not. Level and point
    // as for standingLift.
    bool standsInPool(int level, double x, double y) const;
    // Whether quarter `quarter` of tile (x, y) on `level` is in a pool's region. Level and tile as for
    // standingLift, quarters as pointQuarter numbers them.
    bool poolQuarter(int level, int x, int y, int quarter) const;
    // Whether a clicked point on `level` is pool water, where a click makes the Swim Here destination:
    // in a pool's region, and within 1.85 tiles of the inner corner of the first rounded corner whose 2
    // by 2 tiles hold it, if any. Level and point as for standingLift.
    bool inPoolWater(int level, double x, double y) const;
    // Under a pond's water. A beach lot's sea and pools don't count. x and y as for standingLift.
    int wetCorners(int x, int y) const;
    // With no deck, foundation or stage over it. A click there makes the Fish Here destination.
    bool openWater(int x, int y) const;
    void setRoundedPoolCorners(std::vector<RoundedPoolCorner> corners) { roundedPoolCorners_ = std::move(corners); }

    // The lot's neighbor id remap table (Generic Sims Call 0x30): the neighbor id each id maps to.
    // None when the lot has no remap tables.
    using NeighborRemap = std::unordered_map<std::uint32_t, std::uint32_t>;
    void setNeighborRemap(std::optional<NeighborRemap> remap) { neighborRemap_ = std::move(remap); }
    const std::optional<NeighborRemap>& neighborRemap() const { return neighborRemap_; }
    // The lot id each lot id of the template the lot came from maps to (Generic Sims Call 0x4A).
    void setLotRemap(NeighborRemap lots) { lotRemap_ = std::move(lots); }
    const NeighborRemap& lotRemap() const { return lotRemap_; }
    // The work outfits saved with the lot, by number.
    // `unread` are the numbers of those that couldn't be read, which no new outfit gets.
    void setLotOutfits(content::LotOutfits outfits, std::set<std::uint32_t> unread = {}) {
        lotOutfits_ = std::move(outfits);
        unreadLotOutfits_ = std::move(unread);
    }
    const content::LotOutfits& lotOutfits() const { return lotOutfits_; }
    // Adds a work outfit under the first free number, which it gives.
    std::uint32_t addLotOutfit(content::LotOutfit outfit);
    void removeLotOutfit(std::uint32_t number);
    // The numbers taken off since the lot loaded, whether or not a new outfit has one now.
    const std::set<std::uint32_t>& removedLotOutfits() const { return removedLotOutfits_; }

    // Where rain and snow reach (see OutsideGrid).
    const OutsideGrid& outside() const { return outside_; }
    void setOutside(OutsideGrid outside) { outside_ = std::move(outside); }

    // The lot's walls, tile by tile.
    const WallTiles& walls() const { return walls_; }
    void setWalls(WallTiles walls) { walls_ = std::move(walls); }
    // The walls that block a Sim's view (Set to Next 0x18): built walls only.
    const WallTiles& sightWalls() const { return sightWalls_; }
    void setSightWalls(WallTiles walls) { sightWalls_ = std::move(walls); }
    // The walls Snap won't move a Sim across: walls and fences with a covering.
    const WallTiles& snapWalls() const { return snapWalls_; }
    void setSnapWalls(WallTiles walls) { snapWalls_ = std::move(walls); }
    const WallTiles& stageSides() const { return stageSides_; }
    void setStageSides(WallTiles walls) { stageSides_ = std::move(walls); }
    // The walls a Sim may not snap close to (see snapRefusal): the pieces that stop Sims.
    const WallTiles& nearWalls() const { return nearWalls_; }
    // The walls that hold up the storey above: wall styles with bearsLoad, and greenhouse fences.
    const WallTiles& loadWalls() const { return loadWalls_; }
    void setLoadWalls(WallTiles walls) { loadWalls_ = std::move(walls); }
    void setNearWalls(WallTiles walls) { nearWalls_ = std::move(walls); }

    // The neighborhood's weather and season, as scripts read and change them.
    weather::Weather& weather() { return weather_; }
    const weather::Weather& weather() const { return weather_; }

    // The messages objects subscribed to. Deleted objects leave them when purge() frees them.
    MessageSubscriptions& messageSubscriptions() { return messageSubscriptions_; }
    const MessageSubscriptions& messageSubscriptions() const { return messageSubscriptions_; }
    // A message for the objects that subscribed to it (see Vm::sendMessage), delivered as the next
    // tick or paused pass starts. False when too many are waiting, which only a runaway script does.
    using MessageValues = std::array<std::int16_t, 4>;
    bool postMessage(std::uint32_t message, const MessageValues& values) {
        constexpr std::size_t kMostWaiting = 4096;
        if (postedMessages_.size() >= kMostWaiting) {
            return false;
        }
        postedMessages_.emplace_back(message, values);
        return true;
    }
    std::vector<std::pair<std::uint32_t, MessageValues>> takePostedMessages() { return std::exchange(postedMessages_, {}); }

    void setNeighborhood(std::shared_ptr<const SavedNeighborhood> hood) {
        hood_ = std::move(hood);
        ownHood_.reset();
        changedGroupNames_.clear();
        groupNumberChanged_ = false;
        nextNeighborId_ = !hood_                  ? std::int16_t{1}
                          : hood_->nextNeighborId ? *hood_->nextNeighborId
                          : !hood_->neighborIds.empty() ? static_cast<std::int16_t>(*hood_->neighborIds.rbegin() + 1)
                                                        : std::int16_t{1};
        neighborRelationships_.clear();
        neighborRelationshipsAdded_.clear();
        neighborPersonData_.clear();
        neighborWants_.clear();
        neighborFears_.clear();
        newLifetimeWants_.clear();
        wants_ = {};
        neighborDataTables_.clear();
        neighborDataTablesChanged_.clear();
        changedBusinesses_.clear();
        inventories_.clear();
        unlinkedNeighbors_.clear();
    }
    // Ids of the neighborhood's neighbors, null until a neighborhood is set.
    const std::set<std::int16_t>* neighbors() const { return hood_ ? &hood_->neighborIds : nullptr; }
    // Lot ids of the neighborhood, null until a neighborhood is set.
    const std::set<std::int32_t>* lotIds() const { return hood_ ? &hood_->lotIds : nullptr; }
    // A placed lot's type and owner (a neighbor id) from its description, if the neighborhood places it.
    std::optional<std::uint8_t> placedLotType(std::int32_t id) const {
        if (!hood_) {
            return std::nullopt;
        }
        const auto it = hood_->lotTypes.find(id);
        return it != hood_->lotTypes.end() ? std::optional(it->second) : std::nullopt;
    }
    // Ids of the placed lots, those of this neighborhood and of its sub-neighborhoods, ascending.
    std::vector<std::int32_t> placedLotIds() const {
        std::vector<std::int32_t> ids;
        if (hood_) {
            for (const auto& lot : hood_->lotTypes) {
                ids.push_back(lot.first);
            }
        }
        return ids;
    }
    // The id of the neighborhood that places a lot, if known.
    std::optional<std::int32_t> placedLotNeighborhood(std::int32_t id) const {
        if (!hood_) {
            return std::nullopt;
        }
        const auto it = hood_->lotNeighborhoods.find(id);
        return it != hood_->lotNeighborhoods.end() ? std::optional(it->second) : std::nullopt;
    }
    // The values saved with the neighborhood that places the lot being played, all 0 when it saved none.
    SavedNeighborhood::Values neighborhoodValues() const {
        const auto id = lotNumber_ ? placedLotNeighborhood(*lotNumber_) : std::nullopt;
        if (!hood_ || !id) {
            return {};
        }
        const auto it = hood_->neighborhoodValues.find(*id);
        return it != hood_->neighborhoodValues.end() ? it->second : SavedNeighborhood::Values{};
    }
    // The tiles a lot covers in the neighborhood (see SavedNeighborhood::lotRects). The game keeps
    // these only for the lots placed by the neighborhood package that places the lot being played,
    // so other lots give nothing.
    std::optional<std::array<std::int32_t, 4>> neighborhoodLotRect(std::int32_t id) const {
        if (!hood_) {
            return std::nullopt;
        }
        const auto it = hood_->lotRects.find(id);
        const std::optional<std::int32_t> open = lotNumber_ ? placedLotNeighborhood(*lotNumber_) : hood_->id;
        if (it == hood_->lotRects.end() || !open || placedLotNeighborhood(id) != open) {
            return std::nullopt;
        }
        return it->second;
    }
    // How many placed lots are community lots (type 1), 0 without a neighborhood.
    std::int16_t communityLotCount() const {
        constexpr std::uint8_t kCommunityLot = 1;
        if (!hood_) {
            return 0;
        }
        const auto n = std::ranges::count_if(hood_->lotTypes, [](const auto& lot) { return lot.second == kCommunityLot; });
        return static_cast<std::int16_t>(std::min<std::ptrdiff_t>(n, INT16_MAX));
    }
    // The apartments lived in that a lot lists: an apartment building's own (lot type 8), an
    // apartment's (type 9) its building's, none for other lots. Each is its lot, family, control room
    // and roommate. The game follows an apartment's building without a limit, here a chain of
    // apartments stops after 16 steps so a broken neighborhood can't loop.
    std::vector<std::array<std::uint32_t, 4>> lotApartments(std::int32_t id) const {
        constexpr std::uint8_t kBuilding = 8, kApartment = 9;
        constexpr int kMostSteps = 16;
        for (int step = 0; hood_ && step < kMostSteps; ++step) {
            const auto type = placedLotType(id);
            if (type == kBuilding) {
                const auto it = hood_->apartments.find(id);
                return it != hood_->apartments.end() ? it->second : std::vector<std::array<std::uint32_t, 4>>{};
            }
            const auto building = hood_->lotBuildings.find(id);
            if (type != kApartment || building == hood_->lotBuildings.end()) {
                return {};
            }
            id = building->second;
        }
        return {};
    }
    // The light percent of a region of room layer 0. Region 0, the outdoors, is always 100.
    std::int16_t roomLightPercent(std::int16_t room) const {
        constexpr std::int16_t kFull = 100;
        if (room == 0) {
            return kFull;
        }
        const auto& percents = roomLightPercents();
        const auto it = percents.find(room);
        return it != percents.end() ? it->second : kFull;
    }
    const std::map<std::int16_t, std::int16_t>& roomLightPercents() const {
        if (roomLights_) {
            return *roomLights_;
        }
        static const std::map<std::int16_t, std::int16_t> kNone;
        if (hood_ && lotNumber_) {
            if (const auto it = hood_->lotRoomLights.find(*lotNumber_); it != hood_->lotRoomLights.end()) {
                return it->second;
            }
        }
        return kNone;
    }
    void setRoomLightPercent(std::int16_t room, std::int16_t percent) {
        if (!roomLights_) {
            roomLights_ = roomLightPercents();
        }
        (*roomLights_)[room] = percent;
        ++roomLightsVersion_;
    }
    // Goes up whenever a script sets a room's light percent.
    std::uint64_t roomLightsVersion() const { return roomLightsVersion_; }
    // The building a placed lot names in its description, as an apartment's own lot does, else 0.
    std::int32_t placedLotBuilding(std::int32_t id) const {
        if (hood_) {
            if (const auto it = hood_->lotBuildings.find(id); it != hood_->lotBuildings.end()) {
                return it->second;
            }
        }
        return 0;
    }
    // Lot flag 0x40: another household stays there.
    bool lotVisited(std::int32_t id) const { return hood_ && hood_->visitedLots.contains(id); }
    std::optional<std::uint32_t> ownersFamily(std::int32_t lot) const;
    std::int32_t placedLotOwner(std::int32_t id) const {
        if (!hood_) {
            return 0;
        }
        const auto it = hood_->lotOwners.find(id);
        return it != hood_->lotOwners.end() ? it->second : 0;
    }
    // What scripts change of a placed lot's description. A save writes it (see LotChanges). Only for
    // lots the neighborhood places.
    void setLotOwner(std::int32_t lot, std::int32_t neighbor);
    void setLotApartmentCount(std::int32_t lot, std::uint8_t count) { lotChanges_[lot].apartments = count; }
    void setLotLowestRent(std::int32_t lot, std::uint32_t rent) { lotChanges_[lot].lowestRent = rent; }
    void setLotHighestRent(std::int32_t lot, std::uint32_t rent) { lotChanges_[lot].highestRent = rent; }
    // A value of the first tenant of `family` in an apartment building, or in the building an
    // apartment is in. False for any other lot and a family that doesn't live there.
    enum class TenantValue { ControlRoom, Roommate };
    bool setTenantValue(std::int32_t lot, std::uint32_t family, std::uint32_t value, TenantValue which);
    // Makes a placed lot another type (see content::Neighborhood::lotTypes), the lot being played too.
    void changeLotType(std::int32_t lot, std::uint8_t type);
    // Sets or clears flags of a lot's own description.
    void setLotFlags(std::int32_t lot, std::uint32_t flags, bool set);
    // The standing a placed lot's class comes from (see sim/lot_class.hpp). One marked as kept is only
    // replaced by another marked so. An apartment building has none.
    std::uint32_t lotStanding(std::int32_t lot) const;
    bool lotStandingKept(std::int32_t lot) const;
    void setLotStanding(std::int32_t lot, std::uint32_t standing, bool kept);
    // Takes it away, also a kept one.
    void clearLotStanding(std::int32_t lot);
    // A placed lot's corner in neighborhood tiles.
    std::optional<std::array<std::int32_t, 2>> placedLotCorner(std::int32_t lot) const;
    const std::map<std::int32_t, LotChanges>& lotChanges() const { return lotChanges_; }
    // A neighborhood of the Neighborhoods folder by id, or null, and the id of the one the lot is in.
    const nhoodid::NeighborhoodId* neighborhoodById(std::int32_t id) const {
        if (!hood_ || !hood_->allNeighborhoods) {
            return nullptr;
        }
        const auto it = hood_->allNeighborhoods->find(id);
        return it != hood_->allNeighborhoods->end() ? &it->second : nullptr;
    }
    // By quadrant, for this run only. No save writes them.
    void setNeighborhoodSeasons(std::int32_t id, const std::array<std::int32_t, 4>& seasons);
    std::optional<std::int32_t> neighborhoodId() const { return hood_ ? hood_->id : std::nullopt; }
    const std::map<std::int32_t, nhoodid::NeighborhoodId>* allNeighborhoods() const {
        return hood_ ? hood_->allNeighborhoods.get() : nullptr;
    }
    // The ids of the neighborhoods with that prefix, the main one first, or null when none has it.
    const std::vector<std::int32_t>* neighborhoodList(const std::string& prefix) const {
        if (!hood_ || !hood_->neighborhoodLists) {
            return nullptr;
        }
        const auto it = hood_->neighborhoodLists->find(prefix);
        return it != hood_->neighborhoodLists->end() ? &it->second : nullptr;
    }
    // Whether Sims show speech and thought balloons (the showHeadlines cheat).
    bool showsHeadlines() const { return showsHeadlines_; }
    void setShowsHeadlines(bool shows) { showsHeadlines_ = shows; }
    // This lot's type (see content::Neighborhood::lotTypes). 0 when the neighborhood doesn't place it.
    std::uint8_t lotType() const { return lotType_; }
    void setLotType(std::uint8_t type) { lotType_ = type; }
    // The lot's number in its neighborhood (Lots/<hood>_Lot<n>), if known.
    std::optional<std::int32_t> lotNumber() const { return lotNumber_; }
    void setLotNumber(std::int32_t number) { lotNumber_ = number; }
    // On a beach lot, its beach's side (the lot description's ownFacing, see content::isBeachLocation).
    struct LotShape {
        std::optional<std::uint8_t> beachSide;
    };
    const LotShape& lotShape() const { return lotShape_; }
    void setLotShape(LotShape shape) { lotShape_ = shape; }
    // The lot's first and last tile on each of the game's axes, from its cWorldDB record (see
    // content::WorldBounds). Unset for worlds not built from a lot.
    struct TileBounds {
        std::int32_t minX = 0, minY = 0, maxX = 0, maxY = 0;
        std::int32_t minLevel = 0, maxLevel = 0;
    };
    const std::optional<TileBounds>& tileBounds() const { return tileBounds_; }
    void setTileBounds(std::optional<TileBounds> bounds) { tileBounds_ = bounds; }
    // The lot's full room walls: drawn, of a style that spans floor to floor (not fences, attic, deck
    // or stage walls), in the order of the lot's saved wall coverings. Scripts number them from 0
    // (nWorld.GetNumWallSections, GetRoomOnSideOfWall). Unset for worlds not built from a lot.
    struct WallSection {
        // Its two room graph points. A wall the room graph doesn't have still counts, without them.
        wallgraph::Point from;
        wallgraph::Point to;
        bool placed = false;
    };
    const std::optional<std::vector<WallSection>>& wallSections() const { return wallSections_; }
    void setWallSections(std::vector<WallSection> sections);
    // The same walls by tile, those the room graph has.
    const WallTiles& roomWalls() const { return roomWalls_; }
    // A neighbor's saved description, null when unknown.
    const SavedNeighbor* neighbor(std::int16_t id) const {
        if (!hood_) {
            return nullptr;
        }
        const auto it = hood_->neighbors.find(id);
        return it != hood_->neighbors.end() ? &it->second : nullptr;
    }
    // Person data 0x3D of the Sims Make New Character makes, 0 for none.
    std::int16_t madeCharacterFamily() const { return madeCharacterFamily_; }
    void setMadeCharacterFamily(std::int16_t family) { madeCharacterFamily_ = family; }
    // Only for a neighbor made this run.
    void setNeighborGenes(std::int16_t id, Genome genes) {
        if (hood_ && addedNeighbors_.contains(id)) {
            if (const auto it = ownNeighborhood().neighbors.find(id); it != ownNeighborhood().neighbors.end()) {
                it->second.genes = std::move(genes);
            }
        }
    }
    // Puts a pet's new look in its genes, all of the kinds `genes` holds, and has its saved DNA written again.
    void changePetGenes(std::int16_t id, const Genome& genes);
    const std::set<std::int16_t>& changedGenes() const { return changedGenes_; }
    void keepMadeGenes(std::int16_t id, Genome genes);
    const std::set<std::int16_t>& givenGenes() const { return givenGenes_; }
    // The game's eleven "neighbor data" values of a neighbor (0 for an unknown neighbor): 0 the
    // neighbor's Sim on this lot, 1 whether it belongs to the lot's family, 2 age, 3 and 4 always 0,
    // 5 its mutual friends, 6-10 from its family (see neighborData in world.cpp).
    static constexpr std::uint16_t kNeighborDataCount = 11;
    [[nodiscard]] std::optional<std::int16_t> neighborData(std::int16_t neighborId, std::uint16_t field) const;
    std::int16_t mutualFriends(std::int16_t id) const;
    std::int16_t familyFriends(std::uint32_t family) const;
    bool neighborsAreFriends(std::int16_t a, std::int16_t b) const;
    const std::vector<std::int16_t>* livePersonData(std::int16_t id) const;

    // Whether the family ties record has an entry for neighbor `id`.
    bool hasFamilyTies(std::int16_t id) const { return hood_ && hood_->familyTies.contains(id); }
    // Ends the family tie between neighbors `a` and `b` (Generic Sims Call 0x17): each loses its first
    // tie to the other, of any type. Each gets an entry in the record if it had none. It lasts for
    // this run only, as nothing is saved yet.
    void removeFamilyTie(std::int16_t a, std::int16_t b);
    // Unlinks neighbor `id`'s character (Generic Sims Call 0x26): it loses its relationships both
    // ways and its family (person data 0x3D), person data 0xA5 marks it unlinked and its type
    // becomes family-tree-only. Deleting its Sims is the caller's. The next save writes it, and keeps
    // only the names and pictures in its character file. The lots it owns as businesses lose their owner
    // and lot flag 0x40.
    void unlinkNeighbor(std::int16_t id);
    // Whether neighbor `id` was unlinked during this run, which makes it family-tree-only.
    bool unlinkedNeighbor(std::int16_t id) const { return unlinkedNeighbors_.contains(id); }
    const std::set<std::int16_t>& unlinkedNeighbors() const { return unlinkedNeighbors_; }
    // Makes neighbor `a` neighbor `b`'s `type` (father, mother, spouse, sibling or child), as the game's
    // family ties do, and returns whether every step took. See World::setFamilyTie.
    bool setFamilyTie(std::int16_t a, std::int16_t b, famt::TieType type);
    // Puts `ties` in place of neighbor `id`'s family ties, as Create a Sim's Family Tree page does.
    void setFamilyTies(std::int16_t id, std::vector<famt::Tie> ties) {
        if (hood_) {
            ownNeighborhood().familyTies[id] = std::move(ties);
        }
    }
    // The neighbors neighbor `id` has a family tie of `type` with, in the order the record lists them.
    std::vector<std::int16_t> familyTies(std::int16_t id, famt::TieType type) const {
        std::vector<std::int16_t> out;
        if (hood_) {
            if (const auto it = hood_->familyTies.find(id); it != hood_->familyTies.end()) {
                for (const auto& tie : it->second) {
                    if (tie.type == static_cast<std::uint32_t>(type)) {
                        out.push_back(tie.other);
                    }
                }
            }
        }
        return out;
    }

    // Relationship variable `index` neighbor `from` holds towards `to`, without adding a record, 0
    // when there is none.
    std::int16_t neighborRelationshipValue(std::int16_t from, std::int16_t to, std::size_t index) const {
        const std::vector<std::int32_t>* values = neighborRelationshipIfAny(from, to);
        return values && index < values->size() ? static_cast<std::int16_t>((*values)[index]) : std::int16_t{0};
    }
    // The relationship variables `from` holds towards `to`, as the game keeps them, null without a record.
    const std::vector<std::int32_t>* neighborRelationshipValues(std::int16_t from, std::int16_t to) const {
        return neighborRelationshipIfAny(from, to);
    }
    // How many relationship variables `from` holds towards `to` (0 without a record).
    std::size_t neighborRelationshipSize(std::int16_t from, std::int16_t to) const {
        const std::vector<std::int32_t>* values = neighborRelationshipIfAny(from, to);
        return values ? values->size() : 0;
    }

    // The relationships made since the neighborhood loaded, which it had no record of, in the order
    // they were made. One a neighbor unlinked since is still listed.
    std::span<const std::pair<std::int16_t, std::int16_t>> neighborRelationshipsAdded() const { return neighborRelationshipsAdded_; }
    // The first neighbor after `after`, in id order, towards whom `from` holds a record that
    // `matches(to, values)` accepts, 0 when there is none. A grown record hides the saved one. This
    // walks only the records of `from`, not every neighbor.
    template <typename Predicate>
    std::int16_t nextNeighborRelationship(std::int16_t from, std::int16_t after, Predicate matches) const {
        using Records = std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>>;
        static const Records kNone;
        const Records& saved = hood_ ? hood_->relationships : kNone;
        if (after == INT16_MAX) {
            return 0;
        }
        const std::pair<std::int16_t, std::int16_t> start{from, static_cast<std::int16_t>(after + 1)};
        auto grown = neighborRelationships_.lower_bound(start);
        auto old = saved.lower_bound(start);
        const auto ends = [from](const Records& records, Records::const_iterator it) {
            return it == records.end() || it->first.first != from;
        };
        while (true) {
            const bool grownDone = ends(neighborRelationships_, grown), oldDone = ends(saved, old);
            if (grownDone && oldDone) {
                return 0;
            }
            Records::const_iterator next;
            if (oldDone || (!grownDone && grown->first.second <= old->first.second)) {
                if (!oldDone && old->first.second == grown->first.second) {
                    ++old;
                }
                next = grown++;
            } else {
                next = old++;
            }
            if (matches(next->first.second, next->second)) {
                return next->first.second;
            }
        }
    }

    // The neighbors `from` holds relationship variables towards (saved or grown), in id order.
    std::vector<std::int16_t> neighborRelationshipTargets(std::int16_t from) const {
        std::set<std::int16_t> targets;
        for (auto it = neighborRelationships_.lower_bound(std::pair<std::int16_t, std::int16_t>{from, static_cast<std::int16_t>(INT16_MIN)}); it != neighborRelationships_.end() && it->first.first == from; ++it) {
            targets.insert(it->first.second);
        }
        if (hood_) {
            for (auto it = hood_->relationships.lower_bound(std::pair<std::int16_t, std::int16_t>{from, static_cast<std::int16_t>(INT16_MIN)}); it != hood_->relationships.end() && it->first.first == from; ++it) {
                targets.insert(it->first.second);
            }
        }
        return {targets.begin(), targets.end()};
    }

    // Relationship variables neighbor `from` holds towards neighbor `to`. They live on the neighbor,
    // so they outlive the lot: the saved values until changed, empty if none were saved.
    std::vector<std::int32_t>& neighborRelationship(std::int16_t from, std::int16_t to) {
        const std::pair key{from, to};
        auto it = neighborRelationships_.find(key);
        if (it == neighborRelationships_.end()) {
            std::vector<std::int32_t> saved;
            if (hood_) {
                if (const auto s = hood_->relationships.find(key); s != hood_->relationships.end()) {
                    saved = s->second;
                }
            }
            const bool added = !hood_ || !hood_->relationships.contains(key);
            it = neighborRelationships_.emplace(key, std::move(saved)).first;
            if (added) {
                neighborRelationshipsAdded_.push_back(key);
            }
        }
        return it->second;
    }

    bool neighborPersonDataChanged(std::int16_t id) const;

    // Person data `index` of a neighbor, without making its copy, 0 when there is none.
    std::int16_t neighborPersonValue(std::int16_t id, std::size_t index) const {
        if (const auto it = neighborPersonData_.find(id); it != neighborPersonData_.end()) {
            return index < it->second.size() ? it->second[index] : 0;
        }
        const SavedNeighbor* n = neighbor(id);
        return n && index < n->personData.size() ? n->personData[index] : 0;
    }

    // Adds a neighbor made while playing (Make New Character) and returns its id, or nothing when the
    // neighborhood has no free id. It is kept for this run only, as nothing is saved yet.
    std::optional<std::int16_t> addNeighbor(SavedNeighbor neighbor);
    // The neighbors addNeighbor made this run, which the saved neighborhood does not hold.
    const std::set<std::int16_t>& addedNeighbors() const { return addedNeighbors_; }
    void dropAddedNeighbor(std::int16_t id);
    // Where the next new neighbor's id search starts, which the neighborhood saves.
    std::int16_t nextNeighborId() const { return nextNeighborId_; }
    // Every neighbor's family ties, null without a neighborhood.
    const std::map<std::int16_t, std::vector<famt::Tie>>* allFamilyTies() const { return hood_ ? &hood_->familyTies : nullptr; }
    // The 29-bit count under a new GUID made during play: the seconds since 1997-02-02 00:00 local
    // time, wrapping at 2^29. Each count is at least one past the last. The game waits for the next
    // second to get that, and the engine moves the count on instead.
    std::uint32_t nextGuidCount();
    // The seconds since 1997-02-02 00:00 local time, for tests that need a fixed clock.
    using GuidClock = std::function<std::int64_t()>;
    void setGuidClock(GuidClock clock) { guidClock_ = std::move(clock); }
    // Adds a family with no home lot unless the neighborhood has it. It lasts for this run only.
    void addFamily(std::uint32_t family);
    // A new household in no lot, under the first free number. The next save writes its records. Empty
    // without a neighborhood or when every number is taken.
    std::optional<std::uint32_t> makeFamily(std::string name, bool college, std::int32_t funds);
    const std::set<std::uint32_t>& madeFamilies() const { return madeFamilies_; }
    // A family moving into the lot being played: this lot becomes its home lot and its current lot.
    void moveFamilyIn(std::uint32_t family);
    // A family leaving its home for good: the lot loses its owner and its furnishings no longer count
    // in its value. A Greek house becomes a residential lot, and its members' tokens go.
    void moveFamilyOut(std::uint32_t family);
    // Deletes a family. The next save takes its records out.
    void removeFamily(std::uint32_t family);
    const std::set<std::uint32_t>& removedFamilies() const { return removedFamilies_; }
    // Adds a Sim's GUID to the end of a family's members unless it is there. It lasts for this run only.
    void addFamilyMember(std::uint32_t family, std::uint32_t guid);
    // Takes a Sim's GUID out of a family's members. It lasts for this run only.
    void removeFamilyMember(std::uint32_t family, std::uint32_t guid);
    bool hasFamily(std::uint32_t family) const { return hood_ && hood_->familyLots.contains(family); }
    bool hasNeighborhood() const { return hood_ != nullptr; }
    // The neighborhood as it was saved, null without one.
    const SavedNeighborhood* savedNeighborhood() const { return hood_.get(); }
    // Each household's wardrobe by family id, as content::readHouseholdWardrobes reads it.
    void setFamilyWardrobes(std::map<std::uint32_t, std::vector<scenegraph::Link>> wardrobes) {
        familyWardrobes_ = std::move(wardrobes);
        addedToWardrobes_.clear();
    }
    // A family's wardrobe in key order, empty when it has none.
    const std::vector<scenegraph::Link>& familyWardrobe(std::uint32_t family) const;
    // Whether a family's wardrobe owns the outfit or mesh overlay `key`.
    bool familyWardrobeHas(std::uint32_t family, const scenegraph::Link& key) const;
    // Gives a family's wardrobe an outfit or mesh overlay, for family ids 1 to 31999 as in the game.
    // An age data key, which the game takes as all of its outfits, isn't done yet.
    void addToFamilyWardrobe(std::uint32_t family, const scenegraph::Link& key);
    // What was given so since the neighborhood loaded, by family id and in key order, for a save to file.
    const std::map<std::uint32_t, std::vector<scenegraph::Link>>& addedToWardrobes() const { return addedToWardrobes_; }
    // The household of the lot being played: of the families whose home is this lot, the one the
    // game lists first. On a hotel, or on a trip to a lot that counts as the household's own, it is the
    // one picked as the lot opened.
    std::optional<std::uint32_t> lotHousehold() const {
        if (!lotNumber_) {
            return std::nullopt;
        }
        return guestHousehold_ ? guestHousehold_ : familyAtHomeOn(*lotNumber_);
    }
    // The household being played, whose snapshots and photo albums are made here: on a trip the one
    // living on the trip's home lot, else the one whose home is this lot.
    std::optional<std::uint32_t> playedFamily() const {
        return lotTrip_.onTrip ? familyAtHomeOn(lotTrip_.homeLot) : lotNumber_ ? familyAtHomeOn(*lotNumber_) : std::nullopt;
    }
    // A family's saved name and a lot's, empty for one the neighborhood doesn't have.
    std::string familyName(std::uint32_t family) const {
        const auto it = hood_ ? hood_->familyNames.find(family) : decltype(hood_->familyNames.end()){};
        return hood_ && it != hood_->familyNames.end() ? it->second : std::string();
    }
    std::string lotName(std::int32_t lot) const {
        const auto it = hood_ ? hood_->lotNames.find(lot) : decltype(hood_->lotNames.end()){};
        return hood_ && it != hood_->lotNames.end() ? it->second : std::string();
    }
    // The building's name for an apartment.
    std::optional<std::string> shownLotName(std::int32_t lot) const {
        constexpr std::uint8_t kApartment = 9;
        const std::int32_t building = placedLotType(lot) == kApartment ? placedLotBuilding(lot) : 0;
        const std::int32_t named = placedLotType(building) ? building : lot;
        return hood_ && hood_->lotNames.contains(named) ? std::optional(lotName(named)) : std::nullopt;
    }
    std::string homeLotName(std::int16_t neighborId) const {
        const SavedNeighbor* sim = neighbor(neighborId);
        const auto family = sim != nullptr ? familyWithMember(sim->guid) : std::nullopt;
        const auto lots = family ? familyLotIds(*family) : std::nullopt;
        if (!lots || lots->home == 0) {
            return {};
        }
        return shownLotName(lots->home).value_or(std::string());
    }
    bool studentHousehold(std::uint32_t family) const { return hood_ && hood_->studentFamilies.contains(family); }
    // Picks the household of a lot that isn't its home, once as the lot opens: the trip's household on
    // a lot that counts as its own, else on a hotel (lot type 5) the first family staying there. It stays
    // picked when a script sends the family home, so the hotel's bill still comes from its funds.
    void pickGuestHousehold() {
        constexpr std::uint8_t kHotel = 5;
        guestHousehold_.reset();
        if (lotTrip_.ownsLot) {
            guestHousehold_ = familyAtHomeOn(lotTrip_.homeLot);
        } else if (lotNumber_ && lotType_ == kHotel) {
            guestHousehold_ = familyStayingAt(*lotNumber_);
        }
    }
    // Of the families staying on a lot now, by their current lot, the one the game lists first.
    std::optional<std::uint32_t> familyStayingAt(std::int32_t lot) const {
        return hood_ ? firstFamilyAt(hood_->familyCurrentLots, lot) : std::nullopt;
    }
    // The family whose home is lot `lot`, for Generic Sims Call 0x24.
    std::optional<std::uint32_t> familyAtHomeOn(std::int32_t lot) const {
        return hood_ ? firstFamilyAt(hood_->familyLots, lot) : std::nullopt;
    }
    // Whether a family lives on the lot being played or a Sim owns it. Such a lot keeps its own weather.
    bool lotIsHome() const { return lotNumber_ && (familyAtHomeOn(*lotNumber_) || placedLotOwner(*lotNumber_) != 0); }
    // The funds a lot opens with, whatever the lot itself saved: its household's, or on a trip those of
    // the household living on the trip's home lot. 0 on a lot opened with neither.
    std::int32_t openingFunds() const {
        auto family = lotHousehold();
        if (!family && lotTrip_.homeLot != 0) {
            family = familyAtHomeOn(lotTrip_.homeLot);
        }
        return family ? familyFunds(*family).value_or(0) : 0;
    }
    // A family's lots as CachedFamily reads them, or nothing for a family the neighborhood doesn't have.
    // A family added during this run has 0 for all three.
    struct FamilyLotIds {
        std::int32_t home = 0, current = 0, vacation = 0;
    };
    std::optional<FamilyLotIds> familyLotIds(std::uint32_t family) const {
        if (!hasFamily(family)) {
            return std::nullopt;
        }
        const auto lotIn = [family](const std::map<std::uint32_t, std::int32_t>& lots) {
            const auto it = lots.find(family);
            return it != lots.end() ? it->second : 0;
        };
        return FamilyLotIds{lotIn(hood_->familyLots), lotIn(hood_->familyCurrentLots), lotIn(hood_->familyVacationLots)};
    }
    // CachedFamily:setVacationLotId: the lot a family is on vacation at, 0 when it is back.
    void setFamilyVacationLot(std::uint32_t family, std::int32_t lot);
    // The household is then at home when it goes there or has no vacation lot, else at its vacation lot.
    void endLotVisit(bool goingHome);
    // A household away from its own lots is noted at the one it stays at, else at home.
    void arriveOnLot(bool vacationPlace);
    // A family's funds when its lot was last saved, as CachedFamily:getLastSavedFunds reads them: what
    // a save this run gave it, else its FAMI's. Spending doesn't change them. A family added during this
    // run has 0. Nothing for a family the neighborhood doesn't have.
    std::optional<std::int32_t> familyLastSavedFunds(std::uint32_t family) const {
        if (const auto it = savedFunds_.find(family); it != savedFunds_.end()) {
            return it->second;
        }
        if (!hasFamily(family)) {
            return std::nullopt;
        }
        const auto it = hood_->familySavedFunds.find(family);
        return it != hood_->familySavedFunds.end() ? it->second : 0;
    }
    // The last saved funds this run gave a family, nothing when its FAMI's stand.
    std::optional<std::int32_t> familyLastSavedFundsSet(std::uint32_t family) const {
        const auto it = savedFunds_.find(family);
        return it != savedFunds_.end() ? std::optional(it->second) : std::nullopt;
    }
    // A family's funds: what a script set this run, else its FAMI's. Nothing for a family the
    // neighborhood doesn't have. The household playing the lot keeps its funds in the Budget globals,
    // which these don't follow.
    std::optional<std::int32_t> familyFunds(std::uint32_t family) const {
        if (const auto set = familyFundsSet(family)) {
            return set;
        }
        if (!hasFamily(family)) {
            return std::nullopt;
        }
        const auto it = hood_->familyFunds.find(family);
        return it != hood_->familyFunds.end() ? it->second : 0;
    }
    void setFamilyFunds(std::uint32_t family, std::int32_t funds) { familyFunds_[family] = funds; }
    // The funds a script gave a family this run, if any.
    std::optional<std::int32_t> familyFundsSet(std::uint32_t family) const {
        const auto it = familyFunds_.find(family);
        return it != familyFunds_.end() ? std::optional(it->second) : std::nullopt;
    }
    // A lot save gives the family living there these funds as its last saved funds.
    void setFamilyLastSavedFunds(std::uint32_t family, std::int32_t funds) { savedFunds_[family] = funds; }
    static constexpr std::uint32_t kHasTelephone = 1, kHasBaby = 2, kHasComputer = 8, kHomeFlags = kHasTelephone | kHasBaby | kHasComputer;
    std::uint32_t familyFlags(std::uint32_t family) const {
        std::uint32_t flags = 0;
        if (hood_) {
            const auto it = hood_->familyFlags.find(family);
            flags = it != hood_->familyFlags.end() ? it->second : 0;
        }
        const auto set = familyHomeFlags(family);
        return set ? (flags & ~kHomeFlags) | *set : flags;
    }
    std::optional<std::uint32_t> familyHomeFlags(std::uint32_t family) const {
        const auto it = familyHomeFlags_.find(family);
        return it != familyHomeFlags_.end() ? std::optional(it->second) : std::nullopt;
    }
    void setFamilyHomeFlags(std::uint32_t family, std::uint32_t flags) { familyHomeFlags_[family] = flags & kHomeFlags; }
    // The number of a family's story album, 0 when it has none yet.
    std::uint32_t familyAlbum(std::uint32_t family) const {
        if (const auto made = familyAlbumSet(family)) {
            return *made;
        }
        if (!hood_) {
            return 0;
        }
        const auto it = hood_->familyAlbums.find(family);
        return it != hood_->familyAlbums.end() ? it->second : 0;
    }
    // The number a family got this run, if any. The next save keeps it.
    std::optional<std::uint32_t> familyAlbumSet(std::uint32_t family) const {
        const auto it = familyAlbums_.find(family);
        return it != familyAlbums_.end() ? std::optional(it->second) : std::nullopt;
    }
    void setFamilyAlbum(std::uint32_t family, std::uint32_t album) { familyAlbums_[family] = album; }
    // The GUIDs of a family's Sims in its FAMI's order, empty for an unknown family.
    std::span<const std::uint32_t> familyMemberGuids(std::uint32_t family) const {
        if (!hood_) {
            return {};
        }
        const auto it = hood_->familyMembers.find(family);
        return it != hood_->familyMembers.end() ? std::span<const std::uint32_t>(it->second) : std::span<const std::uint32_t>{};
    }
    // The family whose FAMI lists the Sim with this GUID, the first the game lists when more do: the
    // highest rank (familyRanks), then the highest id.
    std::optional<std::uint32_t> familyWithMember(std::uint32_t guid) const {
        if (!hood_) {
            return std::nullopt;
        }
        const auto rankOf = [&](std::uint32_t family) {
            const auto it = hood_->familyRanks.find(family);
            return std::pair{it != hood_->familyRanks.end() ? it->second : 0, family};
        };
        std::optional<std::uint32_t> first;
        for (const auto& [family, members] : hood_->familyMembers) {
            if (std::ranges::find(members, guid) != members.end() && (!first || rankOf(family) > rankOf(*first))) {
                first = family;
            }
        }
        return first;
    }
    // A lot's household funds and value as its package's simulator state saved them (simi::readFunds
    // and simi::lotValue), none when the package or that state can't be read. The value is none when
    // the lot's own description can't be read. Without a reader no lot has them.
    struct SavedLotMoney {
        std::optional<std::int32_t> funds = 0;  // none for a lot never played, worth its land
        std::optional<std::int32_t> value;
    };
    using SavedLotMoneyReader = std::function<std::optional<SavedLotMoney>(std::int32_t lot)>;
    void setSavedLotMoneyReader(SavedLotMoneyReader f) { savedLotMoneyReader_ = std::move(f); }
    std::optional<SavedLotMoney> savedLotMoney(std::int32_t lot) const {
        return savedLotMoneyReader_ ? savedLotMoneyReader_(lot) : std::nullopt;
    }

    // Pets' rewards with gift codes, for the career scripts of pets. Without them there are none left.
    struct GiftRewardHooks {
        std::function<int()> unlockRandom;  // the unlocked reward's id, -1 for none left
        std::function<int()> lockedCount;
    };
    void setGiftRewards(GiftRewardHooks hooks) { giftRewards_ = std::move(hooks); }
    int unlockGiftReward() { return giftRewards_.unlockRandom ? giftRewards_.unlockRandom() : -1; }
    int lockedGiftRewards() const { return giftRewards_.lockedCount ? giftRewards_.lockedCount() : 0; }

    // The business on a lot: the saved one until changed, null for none or one that can't be read.
    // changeBusiness gives it for changing, which a save then writes (see saveBusinesses).
    const business::Business* business(std::int32_t lot) const;
    business::Business* changeBusiness(std::int32_t lot);
    bool businessUnreadable(std::int32_t lot) const;
    // False when the lot has one already.
    bool createBusiness(std::int32_t lot);
    // Whether there was one to remove.
    bool removeBusiness(std::int32_t lot);
    // Takes the customers and employees the neighborhood has no record of out of a lot's business. A
    // dead Sim with a record stays, as in the game.
    void dropUnknownFromBusiness(std::int32_t lot);
    // The businesses changed since the neighborhood loaded by lot, empty for a removed one.
    const std::map<std::int32_t, std::optional<business::Business>>& changedBusinesses() const { return changedBusinesses_; }

    // None when the lot was saved without one.
    std::optional<simi::Budget> householdBudget;

    const std::optional<LotValueParts>& lotValueParts() const { return lotValueParts_; }
    void setLotValueParts(std::optional<LotValueParts> parts) { lotValueParts_ = parts; }

    // A neighbor's copy of its person data: the saved values until changed, null for an unknown
    // neighbor.
    std::vector<std::int16_t>* neighborPersonData(std::int16_t id) {
        auto it = neighborPersonData_.find(id);
        if (it == neighborPersonData_.end()) {
            const SavedNeighbor* n = neighbor(id);
            if (n == nullptr) {
                return nullptr;
            }
            std::vector<std::int16_t> values = n->personData;
            values.resize(kNeighborPersonDataCount, 0);
            it = neighborPersonData_.emplace(id, std::move(values)).first;
        }
        return &it->second;
    }

    // A neighbor's script data tables (NeighborDataTable): the saved ones until changed.
    DataTables& neighborDataTables(std::int16_t id) {
        auto it = neighborDataTables_.find(id);
        if (it == neighborDataTables_.end()) {
            DataTables saved;
            if (hood_) {
                if (const auto s = hood_->dataTables.find(id); s != hood_->dataTables.end()) {
                    saved = s->second;
                }
            }
            it = neighborDataTables_.emplace(id, std::move(saved)).first;
        }
        return it->second;
    }
    // The neighbors whose script data tables are in use, as neighborDataTables made them, by id.
    const std::map<std::int16_t, DataTables>& neighborDataTablesInUse() const { return neighborDataTables_; }
    // Marks a neighbor's script data tables as changed by a script since the neighborhood loaded.
    void markNeighborDataTablesChanged(std::int16_t id) { neighborDataTablesChanged_.insert(id); }
    bool neighborDataTablesChanged(std::int16_t id) const { return neighborDataTablesChanged_.contains(id); }

    // One of the neighborhood's inventories (the id picks the lot, family or neighbor): the saved
    // one until changed. A family or neighbor without one gets a new empty inventory, as in the
    // game. So does lot 0 and a lot placed by the neighborhood or one of its sub-neighborhoods. Any
    // other lot has none (null). The game-wide inventory is the one given to setGameWideInventory,
    // else an empty one of this world's own.
    Inventory* inventory(InventoryKind kind, std::int32_t id) {
        if (kind == InventoryKind::GameWide && gameWide_) {
            return gameWide_.get();
        }
        const auto key = std::pair{kind, (kind == InventoryKind::Global || kind == InventoryKind::GameWide) ? 0 : id};
        if (auto it = inventories_.find(key); it != inventories_.end()) {
            return &it->second;
        }
        const ngbh::Inventory* saved = nullptr;
        const ngbh::Neighborhood* record = hood_ ? hood_->record.get() : nullptr;
        auto find = [&](const std::map<std::int32_t, ngbh::Inventory>& m) {
            const auto it = m.find(id);
            return it != m.end() ? &it->second : nullptr;
        };
        switch (kind) {
        case InventoryKind::Global:   saved = record ? &record->global : nullptr; break;
        case InventoryKind::Lot:      saved = record ? find(record->lots) : nullptr; break;
        case InventoryKind::Family:   saved = record ? find(record->families) : nullptr; break;
        case InventoryKind::Neighbor: saved = record ? find(record->neighbors) : nullptr; break;
        case InventoryKind::GameWide: break;
        }
        if (saved == nullptr && kind == InventoryKind::Lot && id != 0 && !(hood_ && hood_->lotNeighborhoods.contains(id))) {
            return nullptr;
        }
        return &inventories_.emplace(key, saved ? toInventory(*saved) : Inventory{}).first->second;
    }

    // Whose file keeps the objects put away in an inventory: the neighbor for a Sim's own (the
    // character file), minus the id of the sub-neighborhood that places it for a lot's, and 0, the main
    // neighborhood, for every other. Each file numbers its archives on its own.
    std::int16_t archiveOwner(InventoryKind kind, std::int32_t id) const;

    using ArchivedGuid = std::function<std::optional<std::uint32_t>(std::uint32_t archive, std::int16_t owner)>;
    void dropForeignArchives(CodeSource& code, const ArchivedGuid& archivedGuid);
    // The ids of the archives in an owner's file, nullopt when it can't be read.
    using ArchiveIds = std::function<std::optional<std::set<std::uint32_t>>(std::int16_t owner)>;
    // A saved item whose archive is gone, or already another item's, becomes a plain item of its type.
    // Returns how many did.
    std::size_t dropLostArchives(const ArchiveIds& archiveIds);

    // A new id for an object put away in the game-wide inventory. What its archive would keep of the
    // object is not modelled yet.
    std::uint32_t nextArchiveId() { return ++lastArchiveId_; }

    // Objects put away in an inventory since the lot loaded. They are kept aside, as a Buy mode sale
    // keeps an object, until a save writes their archive into its owner's file (see archiveOwner).
    // The first object is the one put away, then what its slots hold.
    struct PendingObject {
        std::uint32_t guid = 0;            // a multi-tile object's master GUID, else its own
        std::vector<std::int16_t> parts;  // lead first, in the order the game makes them
    };
    struct PendingArchive {
        std::uint32_t id = 0;
        std::int16_t owner = 0;
        std::vector<PendingObject> objects;
        // Every part as it was when put away. The archive is written from these, as the game writes
        // it at that moment.
        std::vector<SimObject> state;
        // The objects were only copied (Inventory:createTokenFromObject, or a token copied into another
        // inventory), so the archive doesn't own them. Taking it out makes new ones from `state`.
        bool copied = false;
        // Whether an object of it left the lot since, as it does when it is put away.
        bool putAway = false;
        // A copy of an archive the files hold: its bytes, in place of `objects` and `state`.
        std::vector<std::uint8_t> record;
        std::vector<archive::PictureCopy> pictures;
    };
    // The next archive id of an owner's file (see archiveOwner): one past the last its counter
    // (resource 0x0F9F0C21) gave, or 1000 for a file without one. Each id is given once, as the game
    // moves the counter on as soon as it gives one.
    std::uint32_t nextArchiveId(std::int16_t owner) {
        auto last = lastArchiveIds_.find(owner);
        if (last == lastArchiveIds_.end()) {
            last = lastArchiveIds_.emplace(owner, savedLastArchiveId(owner)).first;
        }
        return ++last->second;
    }
    using ArchiveCounterReader = std::function<std::optional<std::uint32_t>(std::int16_t owner)>;
    void setArchiveCounterReader(ArchiveCounterReader f) { archiveCounterReader_ = std::move(f); }
    std::optional<std::uint32_t> lastArchiveId(std::int16_t owner) const {
        const auto last = lastArchiveIds_.find(owner);
        return last != lastArchiveIds_.end() ? std::optional(last->second) : std::nullopt;
    }
    void addPendingArchive(PendingArchive archive) {
        for (const PendingObject& object : archive.objects) {
            for (const std::int16_t id : object.parts) {
                if (const SimObject* part = findIncludingRemoved(id)) {
                    archive.state.push_back(*part);
                    archive.putAway = archive.putAway || part->removed;
                }
            }
        }
        pendingArchives_.push_back(std::move(archive));
    }
    // Adds a copy of the singular token at `index` (from 0) of one inventory to another, or to the same,
    // with a copy of the objects put away under it. False without such a token or archive, or when the
    // inventory is full.
    bool copyToken(InventoryKind fromKind, std::int32_t fromId, std::int32_t index, InventoryKind toKind, std::int32_t toId);
    // Copies the archive `id` of owner `from` for an inventory of owner `to`, and gives the copy's id.
    std::optional<std::uint32_t> copyArchive(std::uint32_t id, std::int16_t from, std::int16_t to);
    bool inPendingArchive(std::int16_t id) const {
        return std::any_of(pendingArchives_.begin(), pendingArchives_.end(), [&](const PendingArchive& a) {
            return !a.copied && std::any_of(a.objects.begin(), a.objects.end(),
                               [&](const PendingObject& o) { return std::find(o.parts.begin(), o.parts.end(), id) != o.parts.end(); });
        });
    }
    // Archives whose tokens left their inventories since the last save, as id and owner (see
    // PendingArchive). The save deletes them from the files.
    void deleteArchive(std::uint32_t id, std::int16_t owner) { deletedArchives_.emplace_back(id, owner); }
    // Game-wide tokens have none, and outlive the neighborhood that gave them their number.
    void deleteArchiveOf(const InventoryToken& token, InventoryKind kind, std::int32_t id) {
        if (token.value2 != 0 && kind != InventoryKind::GameWide) {
            const std::int16_t owner = archiveOwner(kind, id);
            deleteArchive(token.value2, owner);
            takePendingArchive(token.value2, owner);
        }
    }
    const std::vector<std::pair<std::uint32_t, std::int16_t>>& deletedArchives() const { return deletedArchives_; }
    void forgetDeletedArchives(std::int16_t owner) {
        std::erase_if(deletedArchives_, [&](const auto& a) { return a.second == owner; });
    }
    // The objects of the archive never left the lot, so it only copied them (see PendingArchive).
    void keepOnlyCopied(std::uint32_t id, std::int16_t owner) {
        for (PendingArchive& archive : pendingArchives_) {
            archive.copied = archive.copied || (archive.id == id && archive.owner == owner);
        }
    }
    const std::vector<PendingArchive>& pendingArchives() const { return pendingArchives_; }
    const PendingArchive* findPendingArchive(std::uint32_t id, std::int16_t owner) const {
        const auto it = std::find_if(pendingArchives_.begin(), pendingArchives_.end(),
                                     [&](const PendingArchive& a) { return a.id == id && a.owner == owner; });
        return it != pendingArchives_.end() ? &*it : nullptr;
    }
    // Takes the archive `id` of `owner`'s inventory out of those waiting, if it is one.
    std::optional<PendingArchive> takePendingArchive(std::uint32_t id, std::int16_t owner) {
        const auto it = std::find_if(pendingArchives_.begin(), pendingArchives_.end(),
                                     [&](const PendingArchive& a) { return a.id == id && a.owner == owner; });
        if (it == pendingArchives_.end()) {
            return std::nullopt;
        }
        PendingArchive out = std::move(*it);
        pendingArchives_.erase(it);
        return out;
    }

    // The game-wide inventory belongs to the game, not to a neighborhood, so it is shared by every
    // lot played until the game quits (see ngbh::kGameWideType).
    void setGameWideInventory(std::shared_ptr<Inventory> inventory) { gameWide_ = std::move(inventory); }

    // The inventories scripts have used since the neighborhood loaded (see inventory), by kind and id.
    // A game-wide inventory given to setGameWideInventory is not among them.
    const std::map<std::pair<InventoryKind, std::int32_t>, Inventory>& usedInventories() const { return inventories_; }

    // A neighbor's current wants: the saved ones until changed, empty if none were saved.
    std::vector<swaf::Want>& neighborWants(std::int16_t id) {
        auto it = neighborWants_.find(id);
        if (it == neighborWants_.end()) {
            std::vector<swaf::Want> saved;
            if (hood_) {
                if (const auto s = hood_->wants.find(id); s != hood_->wants.end()) {
                    saved = s->second;
                }
            }
            // A list has a place for each slot, and an empty place is a want with GUID 0.
            saved.resize(std::max<std::size_t>(saved.size(), wantSlots(id).wants));
            it = neighborWants_.emplace(id, std::move(saved)).first;
        }
        return it->second;
    }

    // A neighbor's current fears: the saved ones until changed, empty if none were saved.
    std::vector<swaf::Want>& neighborFears(std::int16_t id) {
        auto it = neighborFears_.find(id);
        if (it == neighborFears_.end()) {
            std::vector<swaf::Want> saved;
            if (hood_) {
                if (const auto s = hood_->fears.find(id); s != hood_->fears.end()) {
                    saved = s->second;
                }
            }
            // A list has a place for each slot, and an empty place is a want with GUID 0.
            saved.resize(std::max<std::size_t>(saved.size(), wantSlots(id).fears));
            it = neighborFears_.emplace(id, std::move(saved)).first;
        }
        return it->second;
    }

    // A neighbor's lifetime want: the saved one until a new one is set, null for none.
    const swaf::Want* lifetimeWant(std::int16_t id) const {
        if (const auto it = newLifetimeWants_.find(id); it != newLifetimeWants_.end()) {
            return it->second ? &*it->second : nullptr;
        }
        if (hood_) {
            if (const auto s = hood_->lifetimeWants.find(id); s != hood_->lifetimeWants.end()) {
                return &s->second;
            }
        }
        return nullptr;
    }

    void setLifetimeWant(std::int16_t id, std::optional<swaf::Want> want) { newLifetimeWants_[id] = std::move(want); }
    // Whether a neighbor's lifetime want was set this run, so the save writes it.
    bool lifetimeWantChanged(std::int16_t id) const { return newLifetimeWants_.contains(id); }

    // The want history the neighborhood saved for a neighbor, null when none was.
    const WantHistory* savedWantHistory(std::int16_t id) const {
        if (hood_) {
            if (const auto s = hood_->wantHistories.find(id); s != hood_->wantHistories.end()) {
                return &s->second;
            }
        }
        return nullptr;
    }

    // The wants manager's clock, queue and the histories in use (see sim/want_refill.hpp).
    WantsState& wantsState() { return wants_; }
    const WantsState& wantsState() const { return wants_; }
    // A neighbor's wants (or fears) as they are now, without making a working copy: the changed
    // list, else the saved one.
    std::vector<swaf::Want> wantsNow(std::int16_t id, bool fears) const {
        const auto& changed = fears ? neighborFears_ : neighborWants_;
        if (const auto it = changed.find(id); it != changed.end()) {
            return it->second;
        }
        if (hood_) {
            const auto& saved = fears ? hood_->fears : hood_->wants;
            if (const auto it = saved.find(id); it != saved.end()) {
                return it->second;
            }
        }
        return {};
    }
    void setWantTrees(std::shared_ptr<const std::vector<want_trees::Tree>> trees) { wantTrees_ = std::move(trees); }
    const std::vector<want_trees::Tree>* wantTrees() const { return wantTrees_.get(); }

    // A neighbor's want and fear slots and hold limit (the game's defaults if none were saved).
    swaf::Slots wantSlots(std::int16_t id) const {
        if (hood_) {
            if (const auto s = hood_->wantSlots.find(id); s != hood_->wantSlots.end()) {
                return s->second;
            }
        }
        return {};
    }

    // Sets a neighbor's want and fear slots and hold limit. Each list grows with empty places or loses
    // its last ones to match. Our limit of 64 stops a script adding slots in a loop from growing the
    // lists without end.
    void setWantSlots(std::int16_t id, swaf::Slots slots) {
        constexpr std::uint32_t kMostSlots = 64;
        slots.wants = std::min(slots.wants, kMostSlots);
        slots.fears = std::min(slots.fears, kMostSlots);
        slots.holds = std::min(slots.holds, kMostSlots);
        ownNeighborhood().wantSlots[id] = slots;
        neighborWants(id).resize(slots.wants);
        neighborFears(id).resize(slots.fears);
        wantSlotsChanged_.insert(id);
    }
    // Whether a neighbor's slots were set this run, so the save writes them.
    bool wantSlotsChanged(std::int16_t id) const { return wantSlotsChanged_.contains(id); }

    // The neighbor whose Sim is this object (matched by GUID), 0 when there is none.
    std::int16_t neighborIdOf(const SimObject& sim) const { return sim.isPerson() ? neighborIdWithGuid(sim.definition.guid()) : 0; }

    // When a damaged neighborhood gives two neighbors the same GUID, the higher id counts.
    std::int16_t neighborIdWithGuid(std::uint32_t guid) const {
        if (hood_ && guid != 0) {
            for (auto it = hood_->neighbors.rbegin(); it != hood_->neighbors.rend(); ++it) {
                if (it->second.guid == guid) {
                    return it->first;
                }
            }
        }
        return 0;
    }

    // The GUID of a neighbor's Sim, none when the neighborhood has no such neighbor.
    std::optional<std::uint32_t> neighborGuid(std::int16_t id) const {
        if (hood_) {
            if (const auto it = hood_->neighbors.find(id); it != hood_->neighbors.end()) {
                return it->second.guid;
            }
        }
        return std::nullopt;
    }

    // The simulation's clock in milliseconds, moved on by whoever runs the world. Animations are
    // timed by it.
    double clockMs() const { return clockMs_; }
    // When what runs now happens on the animation clock: the moment of the animation event being told
    // (which falls between ticks), else the clock. Animations started now start then.
    double eventClockMs() const { return eventMs_.value_or(clockMs_); }
    void setEventClock(std::optional<double> ms) { eventMs_ = ms; }
    void advanceClock(double ms) { clockMs_ += ms; }
    // Simulation ticks run so far.
    std::uint64_t ticks() const { return ticks_; }
    void countTick() {
        ++ticks_;
        ++lotTicks_;
    }
    // Ticks over all visits, which the save keeps. Motives decay by this clock.
    std::int64_t lotTicks() const { return lotTicks_; }
    void setLotTicks(std::int32_t ticks) { lotTicks_ = ticks; }

    // Text notifications (Dialog) shown now, oldest first, by the ids the game hands out. The oldest
    // go when a broken script shows too many.
    std::int16_t showNotification(Notification n) {
        constexpr std::size_t kMostShown = 64;
        if (notifications_.size() >= kMostShown) {
            notifications_.erase(notifications_.begin());
        }
        lastNotification_ = static_cast<std::int16_t>(lastNotification_ == INT16_MAX ? 1 : lastNotification_ + 1);
        n.id = lastNotification_;
        n.version = ++notificationsVersion_;
        notifications_.push_back(std::move(n));
        return lastNotification_;
    }
    bool notificationShown(std::int16_t id) const { return findNotification(id) != nullptr; }
    bool hideNotification(std::int16_t id) {
        const bool removed = std::erase_if(notifications_, [&](const Notification& n) { return n.id == id; }) != 0;
        notificationsVersion_ += removed ? 1 : 0;
        return removed;
    }
    // Gives a shown notification new text (added to the old with `append`), picture and extra.
    // False when it isn't shown.
    bool modifyNotification(std::int16_t id, std::string text, std::int16_t neighbor, std::uint32_t objectType, std::int16_t extra, bool append) {
        Notification* n = findNotification(id);
        if (n == nullptr) {
            return false;
        }
        n->text = append ? n->text + text : std::move(text);
        n->neighbor = neighbor;
        n->objectType = objectType;
        n->extra = extra;
        n->version = ++notificationsVersion_;
        return true;
    }
    // Sets a shown notification's timeout and priority. Only a change counts as one.
    void setNotificationTiming(std::int16_t id, std::uint8_t timeout, std::uint8_t priority) {
        Notification* n = findNotification(id);
        if (n != nullptr && (n->timeout != timeout || n->priority != priority)) {
            n->timeout = timeout;
            n->priority = priority;
            n->version = ++notificationsVersion_;
        }
    }
    const std::vector<Notification>& notifications() const { return notifications_; }
    // Changes whenever a notification is shown, changed or removed.
    std::uint32_t notificationsVersion() const { return notificationsVersion_; }

    // An interaction with line flag 0x4. Only one can run at a time.
    struct RunningAtOnce {
        std::int16_t sim = 0;
        std::string name;
    };
    const std::optional<RunningAtOnce>& runningAtOnce() const { return runningAtOnce_; }
    void setRunningAtOnce(std::optional<RunningAtOnce> running) { runningAtOnce_ = std::move(running); }
    // Naming Sims (Dialog "Set Baby Name"). Whoever shows the dialog turns asking on, and a request
    // then waits for its answer. With asking off the dialog waits a tick and is true, and no name
    // changes, as OK on the untouched names would. As in the game, the requests wait in one list in
    // the order they were made, one per asking object, and are shown one at a time. A reset leaves an
    // object's request in the list, still shown or holding its answer, and its next naming takes it.
    void setAsksNames(bool asks) { asksNames_ = asks; }
    bool asksNames() const { return asksNames_; }
    // The first neighbor is the newborn or the Sim renamed, the others its twin or litter, 0 where there is
    // none. A request of the asker's still waiting or answered is taken instead, and one shown is asked anew.
    void askNames(std::int16_t asker, std::vector<std::int16_t> neighbors);
    // The neighbors the shown request names, empty when none is shown.
    const std::vector<std::int16_t>& namesAsked() const;
    // Answers the shown request and shows the next. OK gives each neighbor asked its name in `names`,
    // in the same order, trimmed of spaces and tabs as the game trims them. A neighbor past the end of
    // `names`, and the 0 places, keep theirs. Cancel changes nothing.
    void answerNames(bool ok, const std::vector<std::string>& names);
    // The phone book (Dialog "Phone Invite", the Personal Phonebook): a list of neighbors to pick
    // one from. Whoever shows it turns asking on. With asking off the dialog waits a tick and is
    // true, as OK on the first neighbor would be. Requests wait in the order made, one per asking
    // object, and are shown one at a time.
    struct PhoneBookRequest {
        std::int16_t asker = 0;
        std::vector<std::int16_t> neighbors;  // the stack object's object array 0, in its order
        // Where its texts come from: the string table 0x12D of this group, the title and the
        // caption above the picked Sim ("Call %s") numbered from 1, 0 for none.
        std::uint32_t textGroup = 0;
        std::uint16_t title = 0, caption = 0;
    };
    // The Game Tips controller asks "Do you want Game Tips?" when a lot opens, and its script turns
    // the tips off for No. Until the player can answer that question, the engine answers it Yes, or
    // No when this is set.
    void setDeclinesGameTips(bool declines) { declinesGameTips_ = declines; }
    bool declinesGameTips() const { return declinesGameTips_; }
    // Create a Sim's backdrop makes no Sim a visitor (person data 0x20 stays 0), so its lines that
    // visitors may not run, as the college's face line, still run.
    void setCreateSimLot(bool createSim) { createSimLot_ = createSim; }
    bool createSimLot() const { return createSimLot_; }
    void setAsksPhoneBook(bool asks) { asksPhoneBook_ = asks; }
    bool asksPhoneBook() const { return asksPhoneBook_; }
    // Asks anew for the asker, closing its earlier request. One still waiting or answered is kept.
    void askPhoneBook(PhoneBookRequest request) { phoneBooks_.ask(std::move(request)); }
    // The request shown, null when none is.
    const PhoneBookRequest* phoneBookAsked() const { return phoneBooks_.shown(); }
    // Answers the shown request with the neighbor picked, or nothing for Cancel, and shows the next.
    void answerPhoneBook(std::optional<std::int16_t> picked) { phoneBooks_.answer(picked.value_or(0)); }
    // The asker's answer once given: the neighbor picked, or 0 for Cancel. Nothing while it waits.
    // 0 too when the asker has none, which only a broken caller can see.
    std::optional<std::int16_t> takePhoneBookAnswer(std::int16_t asker) { return phoneBooks_.take(asker, 0); }
    // "Where would you like to go?" (Dialog type 0x1E, asked as a taxi or car arrives for a trip) and
    // "Where would you like to move the grave?" (type 0x1D): the neighborhoods to pick from, the main
    // one first, each with its lots. Asking and the order of requests work as for the phone book. With
    // asking off the dialog waits a tick and is true, leaving temps 0 and 1 as they were.
    struct DestinationPlace {
        std::int32_t neighborhood = 0;
        std::vector<std::int32_t> lots;
    };
    struct DestinationRequest {
        std::int16_t asker = 0;
        std::vector<DestinationPlace> places;
        // The line over the lists: string table 0x12D of this group, numbered from 1, 0 for none.
        std::uint32_t textGroup = 0;
        std::uint16_t message = 0;
        // Trip, a grave's new lot (type 0x1D), a booked vacation's lodging (0x47), any lot (0x44), a
        // community lot (0x25) or vacation home (0x43) to buy, a lot of the asker's own (0x27) or one
        // to give to another Sim (0x26).
        enum class Kind { Trip, Grave, Lodging, Anywhere, BuyCommunityLot, BuyVacationHome, OwnLot, TransferLot };
        Kind kind = Kind::Trip;
        bool onVacation = false;  // a lodging asked for from a vacation place
    };
    // What decides which neighborhoods and lots a traveller may pick.
    struct DestinationQuery {
        bool grave = false;
        std::int32_t type = 0;       // only neighborhoods of this type, 0 for any
        std::uint32_t family = 0;    // the household being played
        bool hobbyMember = false;    // the traveller is a member of a secret hobby lot
        std::uint32_t hobbies = 0;   // and of which hobbies' (see hobbyLotMemberships)
        bool secretLotMap = false;   // the traveller holds the map to the vacation place's secret lot
        bool witch = false;          // the traveller is a witch, who may visit the witches' secret lots
    };
    // A trip leads to the main neighborhood and its sub-neighborhoods. A vacation place offers only
    // its own lots and is not offered elsewhere, and colleges are offered only to students. On
    // vacation without lodging, hotels and the household's own lots are the only choice.
    std::vector<DestinationPlace> placesToVisit(const DestinationQuery& query) const;
    // Where a household can lodge: the hotels and its own lots of every vacation place, or of the one
    // it is in.
    std::vector<DestinationPlace> lodgingToBook(std::uint32_t family) const;
    // What the windows for buying, selling and any lot list for a Sim (see DestinationRequest::Kind).
    // Community lots on sale are those the Sim doesn't own, outside colleges and vacation places, and
    // vacation homes on sale are the homes of vacation places. Lots owned by others are listed too.
    std::vector<DestinationPlace> lotsToDeal(DestinationRequest::Kind kind, std::int16_t neighbor) const;
    // The lots a household that reached a neighborhood without naming one can go on to: its community
    // lots, or in a vacation place, while it has no lodging, the hotels and its own homes.
    struct ArrivalLots {
        bool lodging = false;
        std::vector<std::int32_t> lots;
    };
    ArrivalLots arrivalLots(std::int32_t neighborhood, std::uint32_t family) const;
    std::optional<std::int32_t> openNeighborhood() const { return lotNumber_ ? placedLotNeighborhood(*lotNumber_) : hood_ ? std::optional(hood_->id) : std::nullopt; }
    // Whether a Sim of the household owns the lot. On a trip the household is the one whose home the
    // trip started from.
    bool householdOwnsLot(std::uint32_t family, std::int32_t lot) const;
    bool isVacationPlace(std::int32_t neighborhood) const;
    // The hobbies whose secret lot a neighbor is a member of, bit 0 the first hobby.
    std::uint32_t hobbyLotMemberships(std::int16_t neighbor);
    struct Destination {
        std::int32_t neighborhood = 0, lot = 0;  // lot 0 for the neighborhood itself
    };
    void setAsksDestination(bool asks) { asksDestination_ = asks; }
    bool asksDestination() const { return asksDestination_; }
    void askDestination(DestinationRequest request) { destinations_.ask(std::move(request)); }
    const DestinationRequest* destinationAsked() const { return destinations_.shown(); }
    // Answers the shown request with the lot picked, or nothing for Cancel, and shows the next.
    void answerDestination(std::optional<Destination> picked) { destinations_.answer(picked); }
    // The asker's answer once given: the lot picked, or nothing inside for Cancel. Nothing while it
    // waits.
    std::optional<std::optional<Destination>> takeDestinationAnswer(std::int16_t asker) {
        return destinations_.take(asker, std::nullopt);
    }
    // "Choose Vacation Benefits" (Dialog type 0x4A): a party home from a good vacation spends points on
    // six benefits, each Sim for themself. Asking and the order of requests work as for the phone book.
    // With asking off the dialog waits a tick and is true, and nobody gets a benefit.
    struct VacationBenefitsRequest {
        struct Traveller {
            std::int16_t neighbor = 0;
            bool child = false, bigfoot = false;  // some benefits do nothing for them
        };
        std::int16_t asker = 0;
        std::int16_t points = 0;  // for each Sim
        std::uint32_t textGroup = 0;
        std::vector<Traveller> travellers;
    };
    static constexpr std::size_t kVacationBenefits = 6;
    struct VacationBenefits {
        std::int16_t neighbor = 0;
        std::array<bool, kVacationBenefits> chosen{};
    };
    void setAsksVacationBenefits(bool asks) { asksVacationBenefits_ = asks; }
    bool asksVacationBenefits() const { return asksVacationBenefits_; }
    void askVacationBenefits(VacationBenefitsRequest request) { vacationBenefits_.ask(std::move(request)); }
    const VacationBenefitsRequest* vacationBenefitsAsked() const { return vacationBenefits_.shown(); }
    void answerVacationBenefits(std::vector<VacationBenefits> chosen) { vacationBenefits_.answer(std::move(chosen)); }
    std::optional<std::vector<VacationBenefits>> takeVacationBenefitsAnswer(std::int16_t asker) { return vacationBenefits_.take(asker, {}); }
    // How much to buy: groceries by phone or computer (Dialog type 0x0E), food in a shop (0x2A), the Grim
    // Reaper's service (0x1B) or the Gypsy Matchmaker's (0x1F). With asking off the dialog is false and nothing
    // is bought.
    struct PurchaseRequest {
        enum class Kind { Groceries, ShopFood, Resurrection, Matchmaking };
        std::int16_t asker = 0;
        Kind kind = Kind::Groceries;
        content::PurchaseAmount amount;
        std::int32_t stockMost = 0;
        std::int16_t neighbor = 0;  // the Sim to resurrect, or the matchmaker
    };
    void setAsksPurchase(bool asks) { asksPurchase_ = asks; }
    bool asksPurchase() const { return asksPurchase_; }
    void askPurchase(PurchaseRequest request) { purchases_.ask(request); }
    const PurchaseRequest* purchaseAsked() const { return purchases_.shown(); }
    void answerPurchase(std::optional<std::int32_t> amount) { purchases_.answer(amount); }
    std::optional<std::optional<std::int32_t>> takePurchaseAnswer(std::int16_t asker) { return purchases_.take(asker, std::nullopt); }
    // The food in the fridge (Dialog type 0x42), or the dishes a Sim can enter in a food contest (0x4F). With
    // asking off the dialog is false and no food is taken.
    struct LeftoversRequest {
        struct Dish {
            std::uint32_t guid = 0;
            std::int16_t number = 0;  // its place in the inventory, from 1
            std::uint32_t archive = 0;  // the archive with the dish and its food, 0 for none
        };
        std::int16_t asker = 0;
        std::vector<Dish> dishes;
        std::int16_t contestant = 0;  // the neighbor whose dishes these are, 0 for the fridge
        std::int16_t owner = 0;
    };
    void setAsksLeftovers(bool asks) { asksLeftovers_ = asks; }
    bool asksLeftovers() const { return asksLeftovers_; }
    void askLeftovers(LeftoversRequest request) { leftovers_.ask(std::move(request)); }
    const LeftoversRequest* leftoversAsked() const { return leftovers_.shown(); }
    // Answers the shown request with a dish's number, 0 for none picked and nothing for Cancel, and
    // shows the next.
    void answerLeftovers(std::optional<std::int16_t> number) { leftovers_.answer(number); }
    std::optional<std::optional<std::int16_t>> takeLeftoversAnswer(std::int16_t asker) { return leftovers_.take(asker, std::nullopt); }
    // What a rack sells (Dialog types 0x0B, 0x0D, 0x2B and 0x2D): the objects of the stack object's object
    // array 0. With asking off the dialog is true and the array stays.
    struct RackRequest {
        struct Item {
            std::int16_t object = 0;
            std::uint32_t guid = 0;
            std::int32_t price = 0;
        };
        std::int16_t asker = 0;
        std::vector<Item> items;
        bool showsPrices = false, several = false;
        bool shop = false;  // a player's shop, with its own prices and a stock
        std::int16_t stock = 0, mostStock = 0;
    };
    void setAsksRack(bool asks) { asksRack_ = asks; }
    bool asksRack() const { return asksRack_; }
    void askRack(RackRequest request) { racks_.ask(std::move(request)); }
    const RackRequest* rackAsked() const { return racks_.shown(); }
    void answerRack(std::optional<std::vector<std::int16_t>> objects) { racks_.answer(std::move(objects)); }
    std::optional<std::optional<std::vector<std::int16_t>>> takeRackAnswer(std::int16_t asker) { return racks_.take(asker, std::nullopt); }
    // The name and description for something a Sim made (Dialog type 0x54), or for a product made to sell
    // (0x23), which gets its colours in the same window. With asking off the dialog is true and the object
    // keeps its catalog texts.
    struct NamingRequest {
        std::int16_t asker = 0;
        std::int16_t object = 0;
        std::string title, name, description;
        bool product = false;
    };
    struct NamingAnswer {
        std::string name, description;
    };
    void setAsksNaming(bool asks) { asksNaming_ = asks; }
    bool asksNaming() const { return asksNaming_; }
    void askNaming(NamingRequest request) { namings_.ask(std::move(request)); }
    const NamingRequest* namingAsked() const { return namings_.shown(); }
    void answerNaming(std::optional<NamingAnswer> texts) { namings_.answer(std::move(texts)); }
    std::optional<std::optional<NamingAnswer>> takeNamingAnswer(std::int16_t asker) { return namings_.take(asker, std::nullopt); }
    // Dialog type 0x35, or 0x50 for a draft. With asking off the dialog is true and the canvas stays as it
    // is.
    struct CustomPictureRequest {
        std::int16_t asker = 0;
        std::string material;
        bool draft = false;
    };
    void setAsksCustomPicture(bool asks) { asksCustomPicture_ = asks; }
    bool asksCustomPicture() const { return asksCustomPicture_; }
    void askCustomPicture(CustomPictureRequest request) { customPictures_.ask(std::move(request)); }
    const CustomPictureRequest* customPictureAsked() const { return customPictures_.shown(); }
    // Nothing for Cancel. A nameless picture leaves the canvas as it is.
    void answerCustomPicture(std::optional<content::LotPicture> picture) { customPictures_.answer(std::move(picture)); }
    std::optional<std::optional<content::LotPicture>> takeCustomPictureAnswer(std::int16_t asker) { return customPictures_.take(asker, std::nullopt); }
    // The plot and cover of a novel a Sim starts (Dialog type 0x53). With asking off the dialog is true and the
    // temps stay.
    struct NovelRequest {
        std::int16_t asker = 0;
    };
    struct NovelPlot {
        std::vector<std::int16_t> plot;  // five picture numbers
        std::int16_t cover = 0;
    };
    void setAsksNovel(bool asks) { asksNovel_ = asks; }
    bool asksNovel() const { return asksNovel_; }
    void askNovel(NovelRequest request) { novels_.ask(std::move(request)); }
    const NovelRequest* novelAsked() const { return novels_.shown(); }
    void answerNovel(std::optional<NovelPlot> plot) { novels_.answer(std::move(plot)); }
    std::optional<std::optional<NovelPlot>> takeNovelAnswer(std::int16_t asker) { return novels_.take(asker, std::nullopt); }
    // The bugs a Sim caught (Dialog type 0x51). With asking off the dialog is true.
    struct BugBoxRequest {
        std::int16_t asker = 0, neighbor = 0;
    };
    void setAsksBugBox(bool asks) { asksBugBox_ = asks; }
    bool asksBugBox() const { return asksBugBox_; }
    void askBugBox(BugBoxRequest request) { bugBoxes_.ask(request); }
    const BugBoxRequest* bugBoxAsked() const { return bugBoxes_.shown(); }
    void answerBugBox(bool accepted) { bugBoxes_.answer(accepted); }
    std::optional<bool> takeBugBoxAnswer(std::int16_t asker) { return bugBoxes_.take(asker, false); }
    // The name for a song composed on the synthesizer (Dialog type 0x52), nothing when cancelled. With asking
    // off the dialog is true.
    struct SongRequest {
        std::int16_t asker = 0;
    };
    void setAsksSong(bool asks) { asksSong_ = asks; }
    bool asksSong() const { return asksSong_; }
    void askSong(SongRequest request) { songs_.ask(request); }
    const SongRequest* songAsked() const { return songs_.shown(); }
    void answerSong(std::optional<std::string> name) { songs_.answer(std::move(name)); }
    std::optional<std::optional<std::string>> takeSongAnswer(std::int16_t asker) { return songs_.take(asker, std::nullopt); }
    // The business on a lot (Dialog type 0x2F). With asking off the dialog is true.
    struct BusinessInfoRequest {
        std::int16_t asker = 0;
        std::int32_t lot = 0;
    };
    void setAsksBusinessInfo(bool asks) { asksBusinessInfo_ = asks; }
    bool asksBusinessInfo() const { return asksBusinessInfo_; }
    void askBusinessInfo(BusinessInfoRequest request) { businessInfos_.ask(request); }
    const BusinessInfoRequest* businessInfoAsked() const { return businessInfos_.shown(); }
    void answerBusinessInfo(bool accepted) { businessInfos_.answer(accepted); }
    std::optional<bool> takeBusinessInfoAnswer(std::int16_t asker) { return businessInfos_.take(asker, false); }
    // The viewfinder a picture is framed in (Change Material's snapshot mode). With asking off it counts as
    // cancelled.
    struct SnapshotRequest {
        enum class Frame { Tall, Square, Wide };
        std::int16_t asker = 0;
        Frame frame = Frame::Tall;
        std::string material;  // the one the picture's material is a copy of
        bool asFile = false;   // kept as a photo of the household instead, with no material
        bool sketch = false;
        // Not 0: nobody frames anything, the picture is the portrait of the Sim with this GUID or the
        // catalog picture of the object type.
        std::uint32_t portraitOf = 0;
        bool hateLetter = false;  // the Sim poses for a hate letter
        // Set: the four pictures of a photo booth in one, of up to two Sims (their object ids, 0 or a
        // Sim that isn't there for none) in the mood of temp 0: 0 normal, 1 romantic, 2 goofy.
        struct Booth {
            int mood = 0;
            std::array<std::int16_t, 2> sims{};
        };
        std::optional<Booth> booth;
    };
    struct Snapshot {
        std::uint32_t number = 0;  // the one in the picture's name
        content::LotPicture picture;  // empty when it is kept as a file
    };
    void setAsksSnapshot(bool asks) { asksSnapshot_ = asks; }
    bool asksSnapshot() const { return asksSnapshot_; }
    void askSnapshot(SnapshotRequest request) { snapshots_.ask(std::move(request)); }
    const SnapshotRequest* snapshotAsked() const { return snapshots_.shown(); }
    void answerSnapshot(std::optional<Snapshot> taken) { snapshots_.answer(std::move(taken)); }
    std::optional<std::optional<Snapshot>> takeSnapshotAnswer(std::int16_t asker) { return snapshots_.take(asker, std::nullopt); }
    void addLotPicture(content::LotPicture picture) {
        if (showLotPicture_) {
            showLotPicture_(picture);
        }
        std::erase_if(lotPictures_, [&](const content::LotPicture& p) { return p.name == picture.name; });
        lotPictures_.push_back(std::move(picture));
    }
    void setShowLotPicture(std::function<void(const content::LotPicture&)> f) { showLotPicture_ = std::move(f); }
    const std::vector<content::LotPicture>& lotPictures() const { return lotPictures_; }
    void showSavedLotPicture(const content::LotPicture& picture) const {
        if (showLotPicture_) {
            showLotPicture_(picture);
        }
    }
    using SavedLotPictureReader = std::function<std::optional<content::LotPicture>(const std::string& name)>;
    void setSavedLotPictureReader(SavedLotPictureReader f) { savedLotPictureReader_ = std::move(f); }
    std::optional<content::LotPicture> savedLotPicture(const std::string& name) const {
        return savedLotPictureReader_ ? savedLotPictureReader_(name) : std::nullopt;
    }
    // A witch's spell book (Dialog type 0x55). With asking off the dialog is true.
    struct SpellbookRequest {
        std::int16_t asker = 0, neighbor = 0;
    };
    void setAsksSpellbook(bool asks) { asksSpellbook_ = asks; }
    bool asksSpellbook() const { return asksSpellbook_; }
    void askSpellbook(SpellbookRequest request) { spellbooks_.ask(request); }
    const SpellbookRequest* spellbookAsked() const { return spellbooks_.shown(); }
    void answerSpellbook(bool accepted) { spellbooks_.answer(accepted); }
    std::optional<bool> takeSpellbookAnswer(std::int16_t asker) { return spellbooks_.take(asker, false); }
    // Goods to move between a Sim's inventory and a fridge (Dialog type 0x3F) or a juicer (0x41). With asking
    // off the dialog is false and nothing moves.
    struct StockRequest {
        enum class Kind { Fridge, Juicer, TakeOut };
        struct Good {
            std::uint32_t guid = 0;
            std::int16_t number = 0;    // its place in the Sim's inventory, from 1, or the object's id for TakeOut
            std::uint32_t archive = 0;  // the archive of the Sim's inventory that holds it, 0 for none
        };
        std::int16_t asker = 0, object = 0;
        Kind kind = Kind::Fridge;
        std::int16_t held = 0, most = 0;  // how many pieces a juicer holds, and the most
        std::vector<Good> goods;
    };
    struct StockAnswer {
        StockRequest::Kind kind = StockRequest::Kind::Fridge;
        std::vector<std::int16_t> numbers;  // of the goods moved, in that order
    };
    void setAsksStock(bool asks) { asksStock_ = asks; }
    bool asksStock() const { return asksStock_; }
    void askStock(StockRequest request) { stocks_.ask(std::move(request)); }
    const StockRequest* stockAsked() const { return stocks_.shown(); }
    void answerStock(std::optional<std::vector<std::int16_t>> numbers) {
        if (const StockRequest* asked = stocks_.shown()) {
            stocks_.answer(numbers ? std::optional(StockAnswer{asked->kind, std::move(*numbers)}) : std::nullopt);
        }
    }
    std::optional<std::optional<StockAnswer>> takeStockAnswer(std::int16_t asker) { return stocks_.take(asker, std::nullopt); }
    // Things of its own a Sim gives another (Dialog type 0x40). With asking off the dialog is false and nothing
    // is given.
    struct GiftRequest {
        std::int16_t asker = 0, giver = 0, receiver = 0;  // the asker by object id, the others by neighbor id
        std::vector<StockRequest::Good> gifts;
    };
    void setAsksGift(bool asks) { asksGift_ = asks; }
    bool asksGift() const { return asksGift_; }
    void askGift(GiftRequest request) { gifts_.ask(std::move(request)); }
    const GiftRequest* giftAsked() const { return gifts_.shown(); }
    void answerGift(std::optional<std::vector<std::int16_t>> numbers) {
        if (gifts_.shown() != nullptr) {
            gifts_.answer(std::move(numbers));
        }
    }
    std::optional<std::optional<std::vector<std::int16_t>>> takeGiftAnswer(std::int16_t asker) { return gifts_.take(asker, std::nullopt); }
    // New employees for a business: those who can be hired (Dialog type 0x24), or one Sim offered a job
    // in person (type 0x32). OK gives the Sims hired, for an offer an empty list. With asking off the
    // dialog waits a tick and is false.
    struct HireRequest {
        std::int16_t asker = 0;
        std::vector<std::int16_t> neighbors;
        std::int16_t most = 0;  // how many can be hired
        bool offer = false;
    };
    void setAsksHire(bool asks) { asksHire_ = asks; }
    bool asksHire() const { return asksHire_; }
    void askHire(HireRequest request) { hires_.ask(std::move(request)); }
    const HireRequest* hireAsked() const { return hires_.shown(); }
    void answerHire(std::optional<std::vector<std::int16_t>> hired) {
        if (hires_.shown() != nullptr) {
            hires_.answer(std::move(hired));
        }
    }
    std::optional<std::optional<std::vector<std::int16_t>>> takeHireAnswer(std::int16_t asker) { return hires_.take(asker, std::nullopt); }
    // A Sim's college major (Dialog type 0x1A). Asking and the order of requests work as for the phone
    // book. With asking off the dialog waits a tick and is false, and the major stays.
    struct MajorRequest {
        std::int16_t asker = 0, neighbor = 0;
    };
    void setAsksMajor(bool asks) { asksMajor_ = asks; }
    bool asksMajor() const { return asksMajor_; }
    void askMajor(MajorRequest request) { majors_.ask(request); }
    const MajorRequest* majorAsked() const { return majors_.shown(); }
    // Answers the shown request with a major's GUID, nothing for Cancel, and shows the next.
    void answerMajor(std::optional<std::uint32_t> major) { majors_.answer(major); }
    std::optional<std::optional<std::uint32_t>> takeMajorAnswer(std::int16_t asker) { return majors_.take(asker, std::nullopt); }
    // "Set Price" (Dialog type 0x28) for a thing a business sells or its ticket machine, and "Set Wage"
    // (0x30) for an employee. Asking and the order of requests work as for the phone book. With asking
    // off the dialog waits a tick and is false, and the price or wage stays.
    struct PriceRequest {
        enum class Kind { Price, Markup, Wage };
        std::int16_t asker = 0, object = 0;
        Kind kind = Kind::Price;
        std::int32_t price = 0, base = 0;
        content::PriceFactors factors{};
        int level = 0;  // 1 to 7, or kCustomPrice
    };
    struct PriceAnswer {
        int level = 0;
        std::int32_t price = 0;
    };
    void setAsksPrice(bool asks) { asksPrice_ = asks; }
    bool asksPrice() const { return asksPrice_; }
    void askPrice(PriceRequest request) { prices_.ask(request); }
    const PriceRequest* priceAsked() const { return prices_.shown(); }
    // Answers the shown request, with nothing for Cancel, and shows the next.
    void answerPrice(std::optional<PriceAnswer> answer) { prices_.answer(answer); }
    std::optional<std::optional<PriceAnswer>> takePriceAnswer(std::int16_t asker) { return prices_.take(asker, std::nullopt); }
    // A Sim's aspiration, and the two turn-ons and the turn-off, picked as they grow up (Dialog type
    // 0x18) or drink ReNuYuSenso (0x22, turn-ons only). Asking and the order of requests work as for
    // the phone book. With asking off the dialog waits a tick and is true, and nothing changes.
    struct AspirationRequest {
        std::int16_t asker = 0, neighbor = 0;
        bool turnOnsOnly = false;
    };
    struct AspirationPick {
        std::int16_t aspiration = 0;       // its flag, without the secondary aspiration's
        std::array<int, 3> turnOns{};      // two turn-ons and the turn-off, by number from 1
    };
    void setAsksAspiration(bool asks) { asksAspiration_ = asks; }
    bool asksAspiration() const { return asksAspiration_; }
    void askAspiration(AspirationRequest request) { aspirations_.ask(request); }
    const AspirationRequest* aspirationAsked() const { return aspirations_.shown(); }
    void answerAspiration(std::optional<AspirationPick> pick) { aspirations_.answer(pick); }
    std::optional<std::optional<AspirationPick>> takeAspirationAnswer(std::int16_t asker) { return aspirations_.take(asker, std::nullopt); }
    // The object type picker (Dialog type 0x34, "Call Sim Options" and the service phone book):
    // object types listed by catalog name, to pick one from. Asking and the order of requests work
    // as for the phone book. With asking off the dialog waits a tick and is true.
    struct TypePickerRequest {
        std::int16_t asker = 0;
        std::vector<std::uint32_t> types;  // GUIDs, from the stack object's object array 0 in its order
        // Where its texts come from: the string table 0x12D of this group, the title and the
        // caption numbered from 1, 0 for none.
        std::uint32_t textGroup = 0;
        std::uint16_t title = 0, caption = 0;
        // Someone to stay with the children instead (Dialog type 0x05), answered by their object's id.
        struct Sitters {
            struct Choice {
                std::int16_t object = 0;
                std::string name;
                std::int16_t pictureNeighbor = 0;
                std::uint32_t pictureType = 0;
            };
            std::string title, caption;
            std::vector<Choice> choices;
        };
        std::optional<Sitters> sitters = std::nullopt;
    };
    void setAsksTypePicker(bool asks) { asksTypePicker_ = asks; }
    bool asksTypePicker() const { return asksTypePicker_; }
    void askTypePicker(TypePickerRequest request) { typePickers_.ask(std::move(request)); }
    const TypePickerRequest* typePickerAsked() const { return typePickers_.shown(); }
    // Answers the shown request with the GUID picked, or nothing for Cancel.
    void answerTypePicker(std::optional<std::uint32_t> picked) { typePickers_.answer(picked.value_or(0)); }
    // The asker's answer once given: the GUID picked, or 0 for Cancel (and for an asker with none).
    std::optional<std::uint32_t> takeTypePickerAnswer(std::int16_t asker) { return typePickers_.take(asker, 0); }
    // The Sim picker (Dialog type 0x46, "Pick Sims" before a trip). With asking off the dialog waits
    // a tick and is true, leaving the array as it was.
    struct SimPickerRequest {
        std::int16_t asker = 0;
        std::vector<std::int16_t> neighbors;
        // An empty text keeps the window's own. `most` is the line under the picked list, with %d for the
        // limit, and is hidden when empty.
        std::string title, available, picked, most;
        std::int16_t limit = 0;  // the most Sims that can be picked, none when 0 or less
        // A restaurant's menu instead (Dialog type 0x33): the dishes to put on it, answered by their
        // objects' ids.
        struct Dish {
            std::int16_t object = 0;
            std::uint32_t guid = 0;
            std::string name;
            std::int16_t skill = 0;  // the cooking skill it needs, 0 to 10
            bool onMenu = false;
        };
        struct Menu {
            std::string title, off, on, skill;  // the texts, `skill` empty when no dish shows its skill
            std::vector<Dish> dishes;
        };
        std::optional<Menu> menu;
        bool givesUpPets = false;  // "Who Do You Want to Give Up for Adoption?" (Dialog type 0x37)
    };
    void setAsksSimPicker(bool asks) { asksSimPicker_ = asks; }
    bool asksSimPicker() const { return asksSimPicker_; }
    void askSimPicker(SimPickerRequest request) { simPickers_.ask(std::move(request)); }
    const SimPickerRequest* simPickerAsked() const { return simPickers_.shown(); }
    void answerSimPicker(std::optional<std::vector<std::int16_t>> picked) { simPickers_.answer(std::move(picked)); }
    // The asker's answer once given: the neighbors picked, or nothing inside for Cancel and for an
    // asker with none. Nothing while it waits.
    std::optional<std::optional<std::vector<std::int16_t>>> takeSimPickerAnswer(std::int16_t asker) {
        return simPickers_.take(asker, std::nullopt);
    }
    // "Adopt a Pet" (Dialog type 0x38), with the pets waiting for a home. OK gives the chosen pet's
    // neighbor id and new first name. With asking off the dialog is cancelled.
    struct AdoptionRequest {
        struct Pet {
            std::int16_t neighbor = 0;
            std::int16_t fee = 0;
        };
        std::int16_t asker = 0;
        std::vector<Pet> pets;
    };
    struct AdoptionAnswer {
        std::int16_t neighbor = 0;
        std::string firstName;  // empty when it keeps its own
    };
    void setAsksAdoption(bool asks) { asksAdoption_ = asks; }
    bool asksAdoption() const { return asksAdoption_; }
    void askAdoption(AdoptionRequest request) { adoptions_.ask(std::move(request)); }
    const AdoptionRequest* adoptionAsked() const { return adoptions_.shown(); }
    void answerAdoption(std::optional<AdoptionAnswer> answer) { adoptions_.answer(std::move(answer)); }
    std::optional<std::optional<AdoptionAnswer>> takeAdoptionAnswer(std::int16_t asker) { return adoptions_.take(asker, std::nullopt); }
    // "Register a Breed" (Dialog type 0x3D) for the pet with this neighbor id, at this price. The
    // answer is whether the breed was registered. With asking off the dialog is cancelled.
    struct BreedRequest {
        std::int16_t asker = 0;
        std::int16_t pet = 0;
        std::int16_t price = 0;
    };
    void setAsksBreed(bool asks) { asksBreed_ = asks; }
    bool asksBreed() const { return asksBreed_; }
    void askBreed(BreedRequest request) { breeds_.ask(std::move(request)); }
    const BreedRequest* breedAsked() const { return breeds_.shown(); }
    void answerBreed(bool registered) { breeds_.answer(registered); }
    std::optional<bool> takeBreedAnswer(std::int16_t asker) { return breeds_.take(asker, false); }

    // "Change Your Pet's Appearance" (Dialog type 0x3B) at a mirror, for the pet with this neighbor id.
    // The answer is whether OK was clicked. With asking off the dialog is cancelled.
    struct PetLookRequest {
        std::int16_t asker = 0;
        std::int16_t pet = 0;
    };
    void setAsksPetLook(bool asks) { asksPetLook_ = asks; }
    bool asksPetLook() const { return asksPetLook_; }
    void askPetLook(PetLookRequest request) { petLooks_.ask(std::move(request)); }
    const PetLookRequest* petLookAsked() const { return petLooks_.shown(); }
    void answerPetLook(bool changed) { petLooks_.answer(changed); }
    std::optional<bool> takePetLookAnswer(std::int16_t asker) { return petLooks_.take(asker, false); }

    // "Custom Clothing" (Dialog type 0x4E) at the sewing machine, for clothes of this age and gender,
    // given as flags. The answer is the outfit sewn, or nothing for Cancel. With asking off the dialog
    // is cancelled.
    struct CustomClothingRequest {
        std::int16_t asker = 0;
        std::uint32_t age = 0, gender = 0;
    };
    void setAsksCustomClothing(bool asks) { asksCustomClothing_ = asks; }
    bool asksCustomClothing() const { return asksCustomClothing_; }
    void askCustomClothing(CustomClothingRequest request) { customClothing_.ask(std::move(request)); }
    const CustomClothingRequest* customClothingAsked() const { return customClothing_.shown(); }
    void answerCustomClothing(std::optional<scenegraph::Link> outfit) { customClothing_.answer(std::move(outfit)); }
    std::optional<std::optional<scenegraph::Link>> takeCustomClothingAnswer(std::int16_t asker) { return customClothing_.take(asker, std::nullopt); }

    // "Choose a Pet" (Dialog type 0x3E) for the bird or womrat object just bought for a cage. The
    // answer is its name, or nothing for Cancel. With asking off the pet keeps its look and name.
    struct CagePetRequest {
        std::int16_t asker = 0;
        std::int16_t pet = 0;
    };
    void setAsksCagePet(bool asks) { asksCagePet_ = asks; }
    bool asksCagePet() const { return asksCagePet_; }
    void askCagePet(CagePetRequest request) { cagePets_.ask(std::move(request)); }
    const CagePetRequest* cagePetAsked() const { return cagePets_.shown(); }
    void answerCagePet(std::optional<std::string> name) { cagePets_.answer(std::move(name)); }
    std::optional<std::optional<std::string>> takeCagePetAnswer(std::int16_t asker) { return cagePets_.take(asker, std::nullopt); }
    // The photo organizer (Dialog type 0x48), where a photo or an album of photos is ordered. Closing
    // it without an order cancels. With asking off the dialog is cancelled.
    struct PhotoOrderRequest {
        std::int16_t asker = 0;
        std::int32_t albumPrice = 0, printPrice = 0;
        std::string material;  // the one an ordered photo's material is a copy of
    };
    struct PhotoOrder {
        std::uint32_t number = 0;  // the album's, or the one in the photo's picture's name
        std::optional<content::LotPicture> print;  // the photo ordered, nothing for an album
    };
    void setAsksPhotoOrder(bool asks) { asksPhotoOrder_ = asks; }
    bool asksPhotoOrder() const { return asksPhotoOrder_; }
    void askPhotoOrder(PhotoOrderRequest request) { photoOrders_.ask(std::move(request)); }
    const PhotoOrderRequest* photoOrderAsked() const { return photoOrders_.shown(); }
    void answerPhotoOrder(std::optional<PhotoOrder> order) { photoOrders_.answer(std::move(order)); }
    std::optional<std::optional<PhotoOrder>> takePhotoOrderAnswer(std::int16_t asker) { return photoOrders_.take(asker, std::nullopt); }
    // A photo album being looked at (Dialog type 0x49).
    struct PhotoAlbumRequest {
        std::int16_t asker = 0;
        std::uint32_t album = 0;
    };
    void setAsksPhotoAlbum(bool asks) { asksPhotoAlbum_ = asks; }
    bool asksPhotoAlbum() const { return asksPhotoAlbum_; }
    void askPhotoAlbum(PhotoAlbumRequest request) { photoAlbums_.ask(request); }
    const PhotoAlbumRequest* photoAlbumAsked() const { return photoAlbums_.shown(); }
    void answerPhotoAlbum() { photoAlbums_.answer(true); }
    std::optional<bool> takePhotoAlbumAnswer(std::int16_t asker) { return photoAlbums_.take(asker, true); }
    // "Gather Sims Together in Groups!" (Dialog type 0x20) changes the neighborhood's groups, and
    // "Group Phone Book" (type 0x21) picks one of the asker's (see SimGroups). OK gives the group
    // picked, with its number 0 when there is none.
    struct GroupRequest {
        std::int16_t asker = 0;
        bool picks = false;      // the phone book
        std::int16_t limit = 0;  // the most Sims in a group
        std::string most;        // the line that tells the limit, with a %d, empty for none
    };
    struct PickedGroup {
        std::int16_t number = 0;
        std::vector<std::int16_t> members;  // neighbor ids
    };
    void setAsksGroups(bool asks) { asksGroups_ = asks; }
    bool asksGroups() const { return asksGroups_; }
    void askGroups(GroupRequest request) { groupDialogs_.ask(std::move(request)); }
    const GroupRequest* groupsAsked() const { return groupDialogs_.shown(); }
    void answerGroups(std::optional<PickedGroup> picked) { groupDialogs_.answer(std::move(picked)); }
    std::optional<std::optional<PickedGroup>> takeGroupsAnswer(std::int16_t asker) { return groupDialogs_.take(asker, std::nullopt); }
    // Sets line `line` (from 1) of the neighborhood's group names, and the number the next group gets.
    void setGroupName(int line, std::string name);
    void setNextGroupNumber(std::int32_t number);
    // The lines set since the neighborhood loaded, and whether the number was.
    const std::set<int>& changedGroupNames() const { return changedGroupNames_; }
    bool groupNumberChanged() const { return groupNumberChanged_; }
    // "Roommate postings for the day" (Dialog type 0x56), with the neighbors who would move in. OK gives
    // the one picked. With asking off the dialog is cancelled.
    struct RoommateRequest {
        std::int16_t asker = 0;
        std::vector<std::int16_t> candidates;
    };
    void setAsksRoommate(bool asks) { asksRoommate_ = asks; }
    bool asksRoommate() const { return asksRoommate_; }
    void askRoommate(RoommateRequest request) { roommates_.ask(std::move(request)); }
    const RoommateRequest* roommateAsked() const { return roommates_.shown(); }
    void answerRoommate(std::optional<std::int16_t> neighbor) { roommates_.answer(neighbor); }
    std::optional<std::optional<std::int16_t>> takeRoommateAnswer(std::int16_t asker) { return roommates_.take(asker, std::nullopt); }
    // "Trip Planning" (Dialog type 0x45) and the newlyweds' box (0x4C), with the friends who can come.
    struct TripPlanRequest {
        std::int16_t asker = 0;
        std::vector<std::int16_t> friends;
        std::int16_t today = 0;  // the weekday, 0 Monday
        bool honeymoon = false;
    };
    struct TripPlan {
        std::vector<std::int16_t> guests;
        std::int16_t startDay = 0, days = 0;
        std::int32_t airfare = 0;
    };
    void setAsksTripPlan(bool asks) { asksTripPlan_ = asks; }
    bool asksTripPlan() const { return asksTripPlan_; }
    void askTripPlan(TripPlanRequest request) { tripPlans_.ask(std::move(request)); }
    const TripPlanRequest* tripPlanAsked() const { return tripPlans_.shown(); }
    void answerTripPlan(std::optional<TripPlan> plan) { tripPlans_.answer(std::move(plan)); }
    std::optional<std::optional<TripPlan>> takeTripPlanAnswer(std::int16_t asker) { return tripPlans_.take(asker, std::nullopt); }
    // The appearance editor (Dialog type 0x15, Change Appearance at a mirror or dresser) for the Sim
    // that runs it. Asking and the order of requests work as for the phone book. With asking off the
    // dialog waits a tick and is true, as OK on an unchanged look would be.
    struct ChangeAppearanceRequest {
        std::int16_t asker = 0;  // the Sim whose look it edits
        bool surgery = false;    // the Home Plastic Surgery Kit's, which reshapes the face
    };
    void setAsksChangeAppearance(bool asks) { asksChangeAppearance_ = asks; }
    bool asksChangeAppearance() const { return asksChangeAppearance_; }
    void askChangeAppearance(ChangeAppearanceRequest request) { changeAppearances_.ask(request); }
    const ChangeAppearanceRequest* changeAppearanceAsked() const { return changeAppearances_.shown(); }
    // Answers the shown request, true for OK and false for Cancel.
    void answerChangeAppearance(bool ok) { changeAppearances_.answer(ok); }
    // The asker's answer once given (false too for an asker with none). Nothing while it waits.
    std::optional<bool> takeChangeAppearanceAnswer(std::int16_t asker) { return changeAppearances_.take(asker, false); }
    // Plan Outfit (Dialog type 0x11, at a dresser) for the Sim that runs it, on the outfit category
    // temp 0 numbers (6 counts as 0). Asking, the order of requests and the answers work as for
    // the appearance editor.
    struct PlanOutfitRequest {
        std::int16_t asker = 0;    // the Sim whose outfit it plans
        std::uint32_t category = 1;  // the outfit's category flag, as age data keys its lists
    };
    void setAsksPlanOutfit(bool asks) { asksPlanOutfit_ = asks; }
    bool asksPlanOutfit() const { return asksPlanOutfit_; }
    void askPlanOutfit(PlanOutfitRequest request) { planOutfits_.ask(request); }
    const PlanOutfitRequest* planOutfitAsked() const { return planOutfits_.shown(); }
    void answerPlanOutfit(bool ok) { planOutfits_.answer(ok); }
    std::optional<bool> takePlanOutfitAnswer(std::int16_t asker) { return planOutfits_.take(asker, false); }
    // Suggest an Outfit (Dialog type 0x31, at a shop's clothing rack) for the Sim that runs it, a
    // shopper the player doesn't play. The answer is the pieces picked, or none for Cancel. With
    // asking off the dialog waits a tick and is false.
    struct SuggestOutfitRequest {
        std::int16_t asker = 0;
        ClothingChoice choice;
    };
    void setAsksSuggestOutfit(bool asks) { asksSuggestOutfit_ = asks; }
    bool asksSuggestOutfit() const { return asksSuggestOutfit_; }
    void askSuggestOutfit(SuggestOutfitRequest request) { suggestOutfits_.ask(request); }
    const SuggestOutfitRequest* suggestOutfitAsked() const { return suggestOutfits_.shown(); }
    void answerSuggestOutfit(std::optional<std::vector<scenegraph::Link>> pieces) { suggestOutfits_.answer(std::move(pieces)); }
    std::optional<std::optional<std::vector<scenegraph::Link>>> takeSuggestOutfitAnswer(std::int16_t asker) {
        return suggestOutfits_.take(asker, std::nullopt);
    }
    // Buy Clothing at a clothing rack (Dialog types 0x10 and 0x2E), Buy Jewelry at a jewelry counter
    // (0x0C and 0x2C) or Buy Collar at a pet collar rack (0x36), for the Sim that runs it. The answer is
    // the pieces left in the cart, or none for Cancel. With asking off the dialog waits a tick and is
    // false.
    struct BuyClothesRequest {
        std::int16_t asker = 0;
        ClothingChoice choice;
        // A player's shop: the pieces are paid for at the register, and the rack has a stock. False on
        // other community lots, where OK pays for them.
        bool shop = false;
        bool jewelry = false, collars = false;
        // The sewing machine's "Sew Clothing" (0x4D). Nothing is paid, and the answer is the one outfit
        // picked.
        bool sewing = false;
        // "Try On" (0x14) at a clothing rack. Nothing is paid, and the answer is what the Sim puts on.
        bool tryOn = false;
        std::int32_t stock = 0, mostStock = 0;  // pieces on the rack, and when full
        std::vector<scenegraph::Link> cart;     // what the Sim already took from this rack and hasn't paid for
    };
    void setAsksBuyClothes(bool asks) { asksBuyClothes_ = asks; }
    bool asksBuyClothes() const { return asksBuyClothes_; }
    void askBuyClothes(BuyClothesRequest request) { buyClothes_.ask(std::move(request)); }
    const BuyClothesRequest* buyClothesAsked() const { return buyClothes_.shown(); }
    void answerBuyClothes(std::optional<std::vector<scenegraph::Link>> pieces) { buyClothes_.answer(std::move(pieces)); }
    std::optional<std::optional<std::vector<scenegraph::Link>>> takeBuyClothesAnswer(std::int16_t asker) {
        return buyClothes_.take(asker, std::nullopt);
    }
    // Plan Business Outfit (Dialog type 0x29) for the Sim that runs it. Asking, the order of requests
    // and the answers work as for the appearance editor.
    struct BusinessOutfitRequest {
        std::int16_t asker = 0;
    };
    void setAsksBusinessOutfit(bool asks) { asksBusinessOutfit_ = asks; }
    bool asksBusinessOutfit() const { return asksBusinessOutfit_; }
    void askBusinessOutfit(BusinessOutfitRequest request) { businessOutfits_.ask(request); }
    const BusinessOutfitRequest* businessOutfitAsked() const { return businessOutfits_.shown(); }
    void answerBusinessOutfit(bool ok) { businessOutfits_.answer(ok); }
    std::optional<bool> takeBusinessOutfitAnswer(std::int16_t asker) { return businessOutfits_.take(asker, false); }
    // The game's message box (Dialog types 0, 1, 2 and 4, the newspaper's job offer among them): a
    // title over a text, and buttons that answer it. Asking and the order of requests work as for the
    // phone book. With asking off the dialog waits a tick and answers its first button.
    struct MessageRequest {
        std::int16_t asker = 0;
        std::uint8_t type = 0;
        // Its texts with their tokens filled. An empty button text is the button's usual one
        // (OK, Yes, No or Cancel), and an empty title shows none.
        std::string title, message;
        std::vector<std::string> buttons;  // the first button, then the second and third, as the type has them
        // Its picture: a neighbor's portrait, else an object type's picture, else none.
        std::int16_t pictureNeighbor = 0;
        std::uint32_t pictureType = 0;
    };
    void setAsksMessages(bool asks) { asksMessages_ = asks; }
    bool asksMessages() const { return asksMessages_; }
    void askMessage(MessageRequest request) { messages_.ask(std::move(request)); }
    const MessageRequest* messageAsked() const { return messages_.shown(); }
    // Generic Sims Call 0x00 "Exit Lot" asks to leave the lot for the neighborhood with this id. The
    // app takes the request and acts on it once the tick is done. A later ask replaces an earlier one.
    void requestExitLot(std::uint16_t neighborhood) { exitLot_ = neighborhood; }
    std::optional<std::uint16_t> takeExitLot() { return std::exchange(exitLot_, std::nullopt); }
    // A trip away from home: set as the family leaves its home lot for another lot, and kept while it
    // visits lots until it goes home. The app keeps it between lots and gives it to each lot it opens.
    // The game also keeps the trip's start time and an error state, which nothing here reads.
    struct LotTrip {
        bool onTrip = false;
        bool ownsLot = false;  // the lot is played as the household's own: it owns it, or its stay goes on
        std::int32_t homeNeighborhood = 0;
        std::int32_t homeLot = 0;
    };
    const LotTrip& lotTrip() const { return lotTrip_; }
    void setLotTrip(const LotTrip& trip) { lotTrip_ = trip; }
    // Whether this is a house or community lot whose owner's family lives on the trip's home lot.
    bool tripOwnsLot(const LotTrip& trip) const;
    // The trip that goes on as this lot opens: of the owner's family on a house or community lot marked as
    // visited, else of the family staying at a hotel or an owned vacation house. With a household arriving
    // now (`travelling`) only the first counts.
    std::optional<LotTrip> resumedTrip(bool travelling, bool vacationPlace) const;
    // A trip to a lot with a business starts a new day in its books, unless the owner's own visit goes on
    // from a save.
    void startBusinessDay(const LotTrip& trip);
    // Set when a travel request goes back to the trip's home lot. The app clears the trip before it
    // opens the next lot, as the game does.
    bool tripEnded() const { return tripEnded_; }
    // nGameState.GetTransitionsEnabled: lot changes are allowed while this count is above 0. It is 1
    // when a lot opens and Generic Sims Call 0x28 moves it up or down by 1.
    bool transitionsEnabled() const { return transitionsCount_ > 0; }
    // nGameState.GetSaveLotEnabled: whether the lot may be saved now. Its count works like the one
    // above and moves with it. Never on lot types 6, 7 and 10, nor on a community lot (type 1) while
    // on a trip unless the household owns it. The game also refuses in the tutorial
    // neighborhood and while Create-a-Sim is open.
    bool saveLotEnabled() const {
        constexpr std::uint8_t kCommunityLotType = 1;
        if (saveCount_ <= 0 || lotType_ == 6 || lotType_ == 7 || lotType_ == 10) {
            return false;
        }
        return lotType_ != kCommunityLotType || !lotTrip_.onTrip || lotTrip_.ownsLot;
    }
    // Generic Sims Call 0x28: moves both counts up by 1 for true, down by 1 for false.
    void enableTransitions(bool enable) {
        transitionsCount_ += enable ? 1 : -1;
        saveCount_ += enable ? 1 : -1;
    }
    // A script's ask to go to another lot (Generic Sims Calls 0x1A, 0x50 and 0x14). Lot 0 is the
    // neighborhood. The flags are the game's for the lot change: 0x7900 when the lot left may be
    // saved, else 0x3100. The app takes the request once the tick is done.
    struct TravelRequest {
        std::int32_t lot = 0;
        std::int32_t neighborhood = 0;
        std::uint32_t flags = 0;
    };
    // Asks to go to `lot` in `neighborhood` as the game does. Refused (false) only when no trip is on
    // and the lot may not be saved. Leaving home starts the trip, from this lot and `current`
    // neighborhood. On a trip the family whose home lot is the trip's has its funds and last saved
    // funds set to `funds`, the lot's funds, and its visit ends (see endLotVisit). Going to the trip's
    // home lot ends the trip.
    bool requestTravel(std::int32_t lot, std::int32_t neighborhood, std::int16_t current, std::int32_t funds);
    std::optional<TravelRequest> takeTravel() { return std::exchange(travel_, std::nullopt); }
    // Puts the trip and the visit back as they were before the request.
    void cancelTravel();
    // Answers the shown request with the button pressed, counted from 0.
    void answerMessage(std::uint8_t button) { messages_.answer(button); }
    // The asker's answer once given: the button pressed (0 too for an asker with none).
    std::optional<std::uint8_t> takeMessageAnswer(std::int16_t asker) { return messages_.take(asker, 0); }
    // Marks a hover or click on `object` with or without Shift, on every part with its lead.
    void markShiftClick(SimObject& object, bool shift);
    // The testingCheatsEnabled cheat, which lets a Shift-clicked object start debug lines.
    bool testingCheats = false;
    // The cheat, for babies born from now on.
    bool faceBlendLimits = true;
    // The cheats that add choices to a Sim's menu: Set Age, and Add Sim to Family for a Sim of no family.
    struct MenuCheats {
        bool ageSims = false, addToFamily = false;
    } menuCheats;
    // The outfit part lists that hold a part, each keyed (category << 16) | part, of Sims that aged
    // on this lot, by the Sim's GUID. Their character files don't hold them yet. Change Outfit reads
    // these in place of the file's, as aging changes the Sim's own age data at once.
    std::map<std::uint32_t, std::set<std::uint32_t>> agedOutfitLists;
    // The answer to `asker`'s request once given (true for OK), which ends the request. Nothing while
    // it waits or shows. False when the asker has none, which only a broken caller can see.
    std::optional<bool> takeNamesAnswer(std::int16_t asker);
    // A newborn's first names, a male's then a female's (Live texts 0x95 and 0xE6).
    struct NewbornNames {
        std::array<std::string, 2> babies, puppies, kittens;
    };
    void setNewbornNames(NewbornNames names) { newbornNames_ = std::move(names); }
    // `species` is person data 0xBA, 0 a human and 3 a cat.
    const std::string& newbornName(std::int16_t species, bool female) const {
        const auto& names = species == 0 ? newbornNames_.babies : species == 3 ? newbornNames_.kittens : newbornNames_.puppies;
        return names[female ? 1 : 0];
    }
    // The game's name tables (string tables of the UI text) Make New Character names its Sims from, by
    // table instance.
    void setNameTables(std::map<std::uint16_t, std::vector<std::string>> tables) { nameTables_ = std::move(tables); }
    const std::vector<std::string>* nameTable(std::uint16_t instance) const {
        const auto it = nameTables_.find(instance);
        return it != nameTables_.end() ? &it->second : nullptr;
    }
    // The same tables in every language, by table instance, then by language - 1 (an empty list for
    // a language the table lacks). Without them a made Sim's names are known in US English alone.
    using LanguageLists = std::vector<std::vector<std::string>>;
    void setLanguageNameTables(std::map<std::uint16_t, LanguageLists> tables) { languageNameTables_ = std::move(tables); }
    const LanguageLists* languageNameTable(std::uint16_t instance) const {
        const auto it = languageNameTables_.find(instance);
        return it != languageNameTables_.end() ? &it->second : nullptr;
    }
    // A made Sim's first name and surname in each of the game's 44 languages (by language - 1), as
    // its character file's name text holds them. Empty when they are not known.
    void setNeighborLanguageNames(std::int16_t id, std::vector<std::pair<std::string, std::string>> names) {
        languageNames_[id] = std::move(names);
    }
    const std::vector<std::pair<std::string, std::string>>* neighborLanguageNames(std::int16_t id) const {
        const auto it = languageNames_.find(id);
        return it != languageNames_.end() ? &it->second : nullptr;
    }
    void setNeighborFirstName(std::int16_t id, std::string name) {
        firstNames_[id] = std::move(name);
        ++namesVersion_;
    }
    // Saving the lot also writes this name into the Sim's character file.
    void renameFirstName(std::int16_t id, std::string name) {
        setNeighborFirstName(id, std::move(name));
        renamedFirstNames_.insert(id);
    }
    const std::set<std::int16_t>& renamedFirstNames() const { return renamedFirstNames_; }
    // Counts the first names given while playing, so a name shown can tell it has changed.
    std::uint32_t namesVersion() const { return namesVersion_; }
    // A neighbor's first name when the game gave it one while playing, nothing when its character
    // file's name stands.
    std::optional<std::string> neighborFirstName(std::int16_t id) const {
        const auto it = firstNames_.find(id);
        return it == firstNames_.end() ? std::nullopt : std::optional<std::string>{it->second};
    }
    // The same for surnames. A new baby takes one at birth.
    void setNeighborSurname(std::int16_t id, std::string name) {
        surnames_[id] = std::move(name);
        ++namesVersion_;
    }
    // A surname a script gave a Sim while playing (such as Copy Last Name). Saving the lot writes it into the
    // Sim's character file when it has one.
    void renameSurname(std::int16_t id, std::string name) {
        setNeighborSurname(id, std::move(name));
        renamedSurnames_.insert(id);
    }
    const std::set<std::int16_t>& renamedSurnames() const { return renamedSurnames_; }
    std::optional<std::string> neighborSurname(std::int16_t id) const {
        const auto it = surnames_.find(id);
        return it == surnames_.end() ? std::nullopt : std::optional<std::string>{it->second};
    }
    // A neighbor's bio as the player or a script changed it, nothing while its character file's stands.
    // Saving the lot writes it into the character file.
    void setNeighborBio(std::int16_t id, std::string bio) { bios_[id] = std::move(bio); }
    const std::map<std::int16_t, std::string>& neighborBios() const { return bios_; }
    std::optional<std::string> neighborBio(std::int16_t id) const {
        const auto it = bios_.find(id);
        return it == bios_.end() ? std::nullopt : std::optional<std::string>{it->second};
    }

    // Who plays the sounds scripts start and stop. Without it they go unheard.
    using EffectCommands = std::function<void(const EffectCommand&)>;
    void setEffectCommands(EffectCommands commands) { effectCommands_ = std::move(commands); }
    const EffectCommands& effectCommands() const { return effectCommands_; }
    // Which TVs show which station (Change Material with its TV flag).
    TvLinks& tvLinks() { return tvLinks_; }
    const TvLinks& tvLinks() const { return tvLinks_; }
    using SoundEvents = std::function<void(const SoundEvent&)>;
    void setSoundEvents(SoundEvents events) { soundEvents_ = std::move(events); }
    const SoundEvents& soundEvents() const { return soundEvents_; }
    // The names of the player's own radio stations, as GetCustomStationNames gives them to scripts.
    using CustomStationNames = std::function<std::vector<std::string>()>;
    void setCustomStationNames(CustomStationNames names) { customStationNames_ = std::move(names); }
    const CustomStationNames& customStationNames() const { return customStationNames_; }
    // Stops every sound of one object: Stop All Sounds (0x30).
    using SoundStopAll = std::function<void(std::int16_t source)>;
    void setSoundStopAll(SoundStopAll stop) { soundStopAll_ = std::move(stop); }
    const SoundStopAll& soundStopAll() const { return soundStopAll_; }
    // What a ray meets in the lot as it is drawn (RayTrace). Without it RayTrace stops the script.
    void setRayQuery(RayQuery query) { rayQuery_ = std::move(query); }
    const RayQuery& rayQuery() const { return rayQuery_; }
    // Where the camera is, as a position on the lot (x and y in tiles, as objects' positions). Without
    // it Turn Body Towards can't face the camera and stops the script.
    using CameraPoint = std::function<std::optional<std::array<float, 2>>()>;
    void setCameraPoint(CameraPoint point) { cameraPoint_ = std::move(point); }
    const CameraPoint& cameraPoint() const { return cameraPoint_; }

    // What scripts asked of the player's view, oldest first. The app takes them each frame.
    void askCamera(CameraCommand command) {
        constexpr std::size_t kMost = 16;  // with no app to take them, only the latest are kept
        if (cameraCommands_.size() >= kMost) {
            cameraCommands_.erase(cameraCommands_.begin());
        }
        cameraCommands_.push_back(command);
    }
    std::vector<CameraCommand> takeCameraCommands() { return std::exchange(cameraCommands_, {}); }

    // Sims, by GUID, whose picture a script asked to have made again, as its look changed. Each is kept
    // once, and the app takes them each frame.
    void askNewPicture(std::uint32_t guid) {
        constexpr std::size_t kMost = 64;  // with no app to take them
        if (newPictures_.size() < kMost && std::ranges::find(newPictures_, guid) == newPictures_.end()) {
            newPictures_.push_back(guid);
        }
    }
    std::vector<std::uint32_t> takeNewPictures() { return std::exchange(newPictures_, {}); }

    // Money that scripts float over objects, positive for money earned. The app takes it each frame.
    struct MoneyShown {
        std::int16_t object = 0;
        std::int32_t amount = 0;
    };
    void showMoney(std::int16_t object, std::int32_t amount) {
        constexpr std::size_t kMost = 64;
        if (moneyShown_.size() < kMost) {
            moneyShown_.push_back({object, amount});
        }
    }
    std::vector<MoneyShown> takeMoneyShown() { return std::exchange(moneyShown_, {}); }

    void setInterfaceHidden(bool hidden) { interfaceHidden_ = hidden; }
    bool interfaceHidden() const { return interfaceHidden_; }

    // Sims whose body is drawn again after a change of fitness. The app takes them each frame.
    void askNewBody(std::int16_t sim) { newBodies_.insert(sim); }
    std::set<std::int16_t> takeNewBodies() { return std::exchange(newBodies_, {}); }

    // The buttons scripts pressed for the player, oldest first: the ids of the top window and of the
    // button in it. A game tip opens the panel it tells of that way. The app takes one each frame, as a
    // panel has to open before a button in it can be clicked.
    struct ButtonPress {
        std::uint32_t top = 0, button = 0;
    };
    void pressButton(ButtonPress press) {
        constexpr std::size_t kMost = 16;  // with no app to take them, only the latest are kept
        if (buttonPresses_.size() >= kMost) {
            buttonPresses_.erase(buttonPresses_.begin());
        }
        buttonPresses_.push_back(press);
    }
    std::optional<ButtonPress> takeButtonPress() {
        if (buttonPresses_.empty()) {
            return std::nullopt;
        }
        const ButtonPress press = buttonPresses_.front();
        buttonPresses_.erase(buttonPresses_.begin());
        return press;
    }

    void setWantTexts(std::function<WantText(const swaf::Want&)> texts) { wantTexts_ = std::move(texts); }
    const std::function<WantText(const swaf::Want&)>& wantTexts() const { return wantTexts_; }

    // Where the game's cutscenes are read from. Without it the Cinematic primitive plays none.
    void setCutsceneScenes(CutsceneScenes scenes) { cutsceneScenes_ = std::move(scenes); }
    const CutsceneScenes& cutsceneScenes() const { return cutsceneScenes_; }
    // The cutscene loaded or playing now.
    std::optional<Cutscene>& cutscene() { return cutscene_; }
    const std::optional<Cutscene>& cutscene() const { return cutscene_; }
    // Objects still playing their clip of a scene that is over.
    std::vector<std::int16_t>& cutsceneClips() { return cutsceneClips_; }
    std::uint32_t nextCutsceneNumber() { return ++cutscenes_; }

    // How long animations last. Without it, animations end as soon as they start.
    void setAnimationLengths(AnimationLengths lengths) { animationLengths_ = std::move(lengths); }
    const AnimationLengths& animationLengths() const { return animationLengths_; }
    void setAnimationCarries(AnimationCarries carries) { animationCarries_ = std::move(carries); }
    const AnimationCarries& animationCarries() const { return animationCarries_; }
    void setAnimationMovesSkeleton(AnimationMovesSkeleton moves) { animationMovesSkeleton_ = std::move(moves); }
    const AnimationMovesSkeleton& animationMovesSkeleton() const { return animationMovesSkeleton_; }
    void setAnimationTurns(AnimationTurns turns) { animationTurns_ = std::move(turns); }
    // The mesh groups whose material follows `group`'s, each lowercase with the material the model
    // draws on it.
    struct LinkedGroup {
        std::string group, material;
    };
    using LinkedGroups = std::function<std::vector<LinkedGroup>(const SimObject& object, const std::string& group)>;
    void setLinkedGroups(LinkedGroups linked) { linkedGroups_ = std::move(linked); }
    // Called for each object create makes, before any of its scripts run.
    using ObjectMade = std::function<void(SimObject& object)>;
    void setObjectMade(ObjectMade made) { objectMade_ = std::move(made); }
    const LinkedGroups& linkedGroups() const { return linkedGroups_; }
    // A locomotion clip's header as the walk planner reads it (see walk_plan.hpp). Without it,
    // walking Sims move at a fixed pace without clips.
    using LocoClips = std::function<std::optional<LocoClip>(const std::string& name)>;
    // When an animation's SimAntics event `id` ("event=N") comes, in milliseconds from its start.
    using AnimationEventTime = std::function<std::optional<float>(const std::string& name, int id)>;
    void setAnimationEventTime(AnimationEventTime time) { animationEventTime_ = std::move(time); }
    const AnimationEventTime& animationEventTime() const { return animationEventTime_; }
    using GripHeight = std::function<std::optional<float>(const std::string& name)>;
    void setGripHeight(GripHeight height) { gripHeight_ = std::move(height); }
    const GripHeight& gripHeight() const { return gripHeight_; }
    // An animation's SimAntics events in the order they come, empty when it has none.
    // The list stays valid while the world does, as it is read for every playing clip each tick.
    using AnimationEvents = std::function<const std::vector<AnimationEvent>&(const std::string& name)>;
    void setAnimationEvents(AnimationEvents events) { animationEvents_ = std::move(events); }
    const AnimationEvents& animationEvents() const { return animationEvents_; }
    // Plays an animation's sound mark ("sound_name=...") on the object it plays on. Without one, the
    // marks are ignored.
    using AnimationSound = std::function<void(std::int16_t object, const std::string& name)>;
    void setAnimationSound(AnimationSound sound) { animationSound_ = std::move(sound); }
    const AnimationSound& animationSound() const { return animationSound_; }
    void setLocoClips(LocoClips clips) { locoClips_ = std::move(clips); }
    const LocoClips& locoClips() const { return locoClips_; }
    // The walk lines a pet walks by when nothing pushed it a walk set: the game's own default pet set
    // (lines 6 to 8 of the global locomotion strings), kept once read. Empty until then.
    void setPetWalkLines(WalkSetLines lines) { petWalkLines_ = WalkSet{std::move(lines), {}}; }
    const std::optional<WalkSet>& petWalkLines() const { return petWalkLines_; }
    // The walk set a Sim walks by: its newest pushed one, else a pet's default one. Null for a human
    // with none pushed, who walks by the fixed walk clips.
    const WalkSet* walkSetOf(const SimObject& sim) const;
    // A Sim's size against its skeleton's own (its age data's stretch: teens 0.94), which shortens
    // how far its steps carry it. Without it, 1.
    using SimScale = std::function<float(std::int16_t object)>;
    void setSimScale(SimScale scale) { simScale_ = std::move(scale); }
    const SimScale& simScale() const { return simScale_; }
    // The object definition fields scripts set (SetObjectDefinitionField), in order, so that other
    // copies of the definitions, such as the renderer's, can follow them.
    struct DefinitionFieldChange {
        std::uint32_t guid = 0;
        std::size_t field = 0;
        std::uint32_t value = 0;
    };
    void noteDefinitionFieldChange(const DefinitionFieldChange& change) { definitionChanges_.push_back(change); }
    const std::vector<DefinitionFieldChange>& definitionFieldChanges() const { return definitionChanges_; }
    // A neighbor's outfit property that comes from its looks (makeup, facial hair, hair flags, see
    // scene::OutfitProperties). Without it, scripts that ask stop as unsupported.
    using OutfitProperty = std::function<std::optional<std::int16_t>(std::int16_t neighbor, std::uint16_t category, std::uint16_t property)>;
    void setOutfitProperty(OutfitProperty f) { outfitProperty_ = std::move(f); }
    const OutfitProperty& outfitProperty() const { return outfitProperty_; }
    // See broughtOutfits.
    using NeighborOutfits = std::function<std::vector<scenegraph::Link>(std::int16_t neighbor)>;
    void setNeighborOutfits(NeighborOutfits f) { neighborOutfits_ = std::move(f); }
    const NeighborOutfits& neighborOutfits() const { return neighborOutfits_; }
    // The clothes of an outfit object type that suit a neighbor's gender, as a household's wardrobe
    // would own them. Set by the app, which reads looks.
    struct OutfitObjectClothes {
        bool simFound = false;  // the neighbor has age data of its own
        bool anyFits = false;   // the object holds an outfit for its gender
        std::vector<scenegraph::Link> outfits;
    };
    using OutfitObjectClothesOf = std::function<OutfitObjectClothes(std::uint32_t guid, std::int16_t neighbor)>;
    void setOutfitObjectClothes(OutfitObjectClothesOf f) { outfitObjectClothes_ = std::move(f); }
    const OutfitObjectClothesOf& outfitObjectClothes() const { return outfitObjectClothes_; }
    // Whether a neighbor's Sim is defined in a character file of its own (the neighborhood's
    // Characters folder), the only kind the game unlinks. Without it, none is.
    using HasCharacterFile = std::function<bool(std::int16_t neighbor)>;
    void setHasCharacterFile(HasCharacterFile f) { hasCharacterFile_ = std::move(f); }
    const HasCharacterFile& hasCharacterFile() const { return hasCharacterFile_; }
    // Whether a neighbor has a character file or was made this run. The types the game ships, such as a Servo
    // not yet made into a Sim, have neither.
    bool hasOwnCharacter(std::int16_t neighbor) const;
    // Without it every neighbor has one.
    using HasFaceShape = std::function<bool(std::int16_t neighbor)>;
    void setHasFaceShape(HasFaceShape f) { hasFaceShape_ = std::move(f); }
    bool hasFaceShape(std::int16_t neighbor) const { return !hasFaceShape_ || hasFaceShape_(neighbor); }
    using ArchiveReader = std::function<std::optional<std::vector<std::uint8_t>>(std::uint32_t archive, std::int16_t owner)>;
    void setArchiveReader(ArchiveReader f) { archiveReader_ = std::move(f); }
    std::optional<std::vector<std::uint8_t>> archive(std::uint32_t id, std::int16_t owner = 0) const {
        return archiveReader_ ? archiveReader_(id, owner) : std::nullopt;
    }
    using ArchivePictureReader = std::function<std::vector<archive::PictureCopy>(std::uint32_t archive, std::int16_t owner)>;
    void setArchivePictureReader(ArchivePictureReader f) { archivePictureReader_ = std::move(f); }
    std::vector<archive::PictureCopy> archivePictures(std::uint32_t id, std::int16_t owner) const {
        return archivePictureReader_ ? archivePictureReader_(id, owner) : std::vector<archive::PictureCopy>{};
    }
    // Whether an object's looks have a whole outfit in an outfit category (a flag: everyday 1,
    // see scene::OutfitProperties::hasOutfit), none when its looks aren't found. Without it,
    // scripts that ask stop as unsupported.
    using HasOutfit = std::function<std::optional<bool>(const SimObject& object, std::uint32_t category)>;
    void setHasOutfit(HasOutfit f) { hasOutfit_ = std::move(f); }
    const HasOutfit& hasOutfit() const { return hasOutfit_; }
    // How many outfits family `family`'s wardrobe makes for Sims of `age`, `gender` and outfit
    // category `category` (flags, all bits for any, see scene::wardrobeOutfitCount). Without it,
    // scripts that ask stop as unsupported.
    using WardrobeOutfits = std::function<std::uint32_t(std::uint32_t family, std::uint32_t age, std::uint32_t gender, std::uint32_t category)>;
    void setWardrobeOutfits(WardrobeOutfits f) { wardrobeOutfits_ = std::move(f); }
    const WardrobeOutfits& wardrobeOutfits() const { return wardrobeOutfits_; }
    // The jewelry Sims find on a beach: piece `index` of the collection that lists it, none past its
    // end. Without it a find gives nothing.
    using BeachJewelry = std::function<std::optional<scenegraph::Link>(std::size_t index)>;
    void setBeachJewelry(BeachJewelry f) { beachJewelry_ = std::move(f); }
    const BeachJewelry& beachJewelry() const { return beachJewelry_; }
    // The colours babies inherit, read when first asked. Without it babies get no genes.
    using GeneticsCatalogSource = std::function<const content::GeneticsCatalog*()>;
    void setGeneticsCatalog(GeneticsCatalogSource f) { geneticsCatalog_ = std::move(f); }
    const content::GeneticsCatalog* geneticsCatalog() const { return geneticsCatalog_ ? geneticsCatalog_() : nullptr; }
    // The generator the game draws babies' genes on, apart from the simulator's. Where its state
    // comes from is not known yet.
    SimRandom& geneticsRandom() { return geneticsRandom_; }
    // The character factory's own generator, which names the Sims Make New Character makes. Where its
    // state comes from is not known yet.
    SimRandom& characterRandom() { return characterRandom_; }
    // The joint named `bone` (lower case) in an object's model, none without one. Without it, bone
    // slots are not known.
    using ModelBoneLookup = std::function<std::optional<ModelBone>(std::int16_t object, const std::string& bone)>;
    void setModelBones(ModelBoneLookup f) { modelBones_ = std::move(f); }
    const ModelBoneLookup& modelBones() const { return modelBones_; }
    // Route coordinates, tiles above its level's floor, and its turn on the scene's axes with the turn about
    // the up axis taken out.
    struct SlotBonePlace {
        float x = 0, y = 0, height = 0;
        std::array<float, 4> tilt{0, 0, 0, 1};
    };
    using SlotBoneLookup = std::function<std::optional<SlotBonePlace>(const SimObject& container, std::int16_t slot)>;
    void setSlotBones(SlotBoneLookup f) { slotBones_ = std::move(f); }
    const SlotBoneLookup& slotBones() const { return slotBones_; }
    // None when the Sim or the target isn't drawn.
    using LookReach = std::function<std::optional<bool>(const SimObject& sim, const LookTarget& target)>;
    void setLookReach(LookReach f) { lookReach_ = std::move(f); }
    const LookReach& lookReach() const { return lookReach_; }
    // Plans Go To Routing Slot: a Sim's route to `slot` of `owner` (`joints`: a bone slot's joints, in
    // its order). Set by the simulation, which keeps the route grids. Without it routing is unsupported.
    using SlotRouter = std::function<SlotRoute(const SimObject& sim, const SimObject& owner, const slot::Entry& slot,
                                               const std::vector<std::optional<ModelBone>>& joints)>;
    void setSlotRouter(SlotRouter f) { slotRouter_ = std::move(f); }
    const SlotRouter& slotRouter() const { return slotRouter_; }
    // Find Location For's spots for placing `placed` by routing slot `slot` of `owner` (a bone slot by
    // `joints`, as for routing), best first (x, y in tiles). Set by the simulation, which keeps the
    // route grids. Without it those forms are unsupported.
    using PlacementSpots = std::function<std::vector<std::pair<float, float>>(
        const SimObject& placed, const SimObject& owner, const slot::Entry& slot, std::span<const std::optional<ModelBone>> joints)>;
    void setPlacementSpots(PlacementSpots f) { placementSpots_ = std::move(f); }
    const PlacementSpots& placementSpots() const { return placementSpots_; }
    // Whether a roof saved on a storey from the ground's up to `topLevel` covers the point, its overhang
    // included, with x and y as scripts count them.
    using RoofOver = std::function<bool(float x, float y, std::int32_t topLevel)>;
    void setRoofOver(RoofOver f) { roofOver_ = std::move(f); }
    const RoofOver& roofOver() const { return roofOver_; }
    // The rectangles {x0, y0, x1, y1} an object takes on the floor where it stands, x and y as scripts
    // count them.
    using ObjectFootprint = std::function<std::vector<std::array<float, 4>>(const SimObject& object)>;
    void setObjectFootprint(ObjectFootprint f) { objectFootprint_ = std::move(f); }
    const ObjectFootprint& objectFootprint() const { return objectFootprint_; }
    void setSpanningFootprint(ObjectFootprint f) { spanningFootprint_ = std::move(f); }
    const ObjectFootprint& spanningFootprint() const { return spanningFootprint_; }
    // The window a script puts up while it works (nUI's progress dialog): opens it by its UI script id,
    // with `flag` pausing the lot until it closes, closes it, or shows or hides (`flag`) the control
    // `id` in it. ShowControl says false when an open window has no such control. Set by the app.
    struct ProgressWindow {
        enum class Do { Open, Close, ShowControl } action = Do::Open;
        std::uint32_t id = 0;
        bool flag = false;
    };
    using ProgressWindows = std::function<bool(const ProgressWindow& change)>;
    void setProgressWindows(ProgressWindows f) { progressWindows_ = std::move(f); }
    const ProgressWindows& progressWindows() const { return progressWindows_; }
    // Whether the lot is still loading, before the player is on any of its screens.
    bool loadingLot() const { return loadingLot_; }
    void setLoadingLot(bool loading) { loadingLot_ = loading; }
    // Whether `placed` may stand at (x, y) in tiles on `level` facing `direction` (object data 1), by
    // the game's object placement test. Set by the simulation. Without it every spot passes.
    using ObjectFits = std::function<bool(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction)>;
    void setObjectFits(ObjectFits f) { objectFits_ = std::move(f); }
    const ObjectFits& objectFits() const { return objectFits_; }
    // Stages are left out. Without it all floors are at 0.
    using FloorHeights = std::function<float(float x, float y, std::int32_t level)>;
    void setFloorHeights(FloorHeights f) { floorHeights_ = std::move(f); }
    float floorHeightAt(float x, float y, std::int32_t level) const { return floorHeights_ ? floorHeights_(x, y, level) : 0.0f; }
    // False when the material isn't known.
    using GiveRecolour = std::function<bool(SimObject& object, const ChosenRecolour& recolour)>;
    void setGiveRecolour(GiveRecolour f) { giveRecolour_ = std::move(f); }
    const GiveRecolour& giveRecolour() const { return giveRecolour_; }
    // 0.4 tiles clear of the objects and Sims round it.
    using ClearSpot = std::function<std::array<float, 2>(const SimObject& sim, float x, float y, std::int32_t level)>;
    void setClearSpot(ClearSpot f) { clearSpot_ = std::move(f); }
    const ClearSpot& clearSpot() const { return clearSpot_; }
    // Whether another object or a Sim stands in the way of `placed` at (x, y) in tiles on `level` facing
    // `direction`, by the part of the placement test that compares it with what is round it. Objects
    // must stay `border` tiles clear of it. Set by the simulation. Without it nothing is ever in the way.
    using ObjectInTheWay =
        std::function<bool(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction, float border)>;
    void setObjectInTheWay(ObjectInTheWay f) { objectInTheWay_ = std::move(f); }
    const ObjectInTheWay& objectInTheWay() const { return objectInTheWay_; }
    // Whether the character of neighbor `neighbor` is loaded, for Generic Sims Call 0x1D. Asking
    // starts its load when it isn't. Nullopt when it has nothing to load. Set by the app, which loads
    // Sims one at a time. Without it every character is loaded at once.
    using CharacterLoad = std::function<std::optional<bool>(std::int16_t neighbor)>;
    void setCharacterLoad(CharacterLoad f) { characterLoad_ = std::move(f); }
    const CharacterLoad& characterLoad() const { return characterLoad_; }
    // Builds a Sim's age data for a new age (Age's age flag: 1 toddler, 2 child, 4 teen, 8 adult,
    // 0x10 elder, 0x40 young adult), as the game's Age does at once, and gives the keys of its part
    // lists that hold a part (see agedOutfitLists). Nullopt when it can't be built. Set by the app.
    using AgeDataBuild = std::function<std::optional<std::set<std::uint32_t>>(const SimObject& sim, std::uint32_t age)>;
    void setAgeDataBuild(AgeDataBuild f) { ageDataBuild_ = std::move(f); }
    const AgeDataBuild& ageDataBuild() const { return ageDataBuild_; }
    // The working copy of a Sim's age data that Change Outfit dresses it from, as the game keeps one
    // per Sim. `sourceGuid` (0 for none) is an object whose age data holds an outfit (a uniform) to
    // put on the copy. `renew` makes the copy anew from the Sim's own age data first and `commit`
    // writes it back into the Sim's own after. Set by the app.
    struct OutfitBuildRequest {
        std::uint32_t sourceGuid = 0;
        bool renew = false, commit = false;
    };
    struct BuiltOutfit {
        std::set<std::uint32_t> lists;  // the copy's part lists that hold a part (see agedOutfitLists)
        bool sourceFound = false;  // an outfit of the source was put on
    };
    using OutfitBuild = std::function<std::optional<BuiltOutfit>(const SimObject& sim, const OutfitBuildRequest& request)>;
    void setOutfitBuild(OutfitBuild f) { outfitBuild_ = std::move(f); }
    const OutfitBuild& outfitBuild() const { return outfitBuild_; }
    // Gives a Sim a face at random from the failed plastic surgeries, for Generic Sims Call 0x3B. False
    // when it can't. Set by the app. Without it the call leaves the face as it is.
    using FailedSurgery = std::function<bool(const SimObject& sim)>;
    void setFailedSurgery(FailedSurgery f) { failedSurgery_ = std::move(f); }
    const FailedSurgery& failedSurgery() const { return failedSurgery_; }
    // Whether the game's clothing packages or the mods hold an outfit, which the simulation's own files
    // don't tell. Set by the app.
    using OutfitExists = std::function<bool(const scenegraph::Link& outfit)>;
    void setOutfitExists(OutfitExists f) { outfitExists_ = std::move(f); }
    const OutfitExists& outfitExists() const { return outfitExists_; }
    // Checks the outfits in the age data of neighbor `neighbor` as Create New Object Instance makes
    // its Sim, as the game's Sim builder does for humans other than servos (see checkNeighborOutfits).
    // Set by the app. Without it the outfits stay as they are.
    using NeighborOutfitCheck = std::function<void(std::int16_t neighbor)>;
    void setNeighborOutfitCheck(NeighborOutfitCheck f) { neighborOutfitCheck_ = std::move(f); }
    const NeighborOutfitCheck& neighborOutfitCheck() const { return neighborOutfitCheck_; }
    // The id of the first Sim or object in the way of walking `sim` stepping to (x, y) in tiles on
    // `level`, 0 when the way is free. Set by the simulation. Without it no walk is ever blocked.
    using StepBlocker = std::function<std::int16_t(const SimObject& sim, float x, float y, std::int32_t level)>;
    void setStepBlocker(StepBlocker f) { stepBlocker_ = std::move(f); }
    const StepBlocker& stepBlocker() const { return stepBlocker_; }
    // The placement code, 0 for a free spot. With 0xC `blocker` is what is in the way, 0 for an awning's post.
    struct SnapRefused {
        std::int16_t code = 0;
        std::int16_t blocker = 0;
    };
    using SnapBlocker = std::function<SnapRefused(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction)>;
    void setSnapBlocker(SnapBlocker f) { snapBlocker_ = std::move(f); }
    const SnapBlocker& snapBlocker() const { return snapBlocker_; }
    // An object within 0.3 tiles of it, or of the point behind a grown pet, counts too.
    using IdleSpotTaken = std::function<bool(const SimObject& sim)>;
    void setIdleSpotTaken(IdleSpotTaken f) { idleSpotTaken_ = std::move(f); }
    const IdleSpotTaken& idleSpotTaken() const { return idleSpotTaken_; }
    const AnimationTurns& animationTurns() const { return animationTurns_; }

    // The game's Lua state, shared by every world (the game has one).
    void setScripts(std::shared_ptr<LuaRuntime> scripts) { scripts_ = std::move(scripts); }
    // The names of the two secret witch lots in the game's language, the evil witches' first.
    using WitchLotNames = std::function<std::array<std::string, 2>()>;
    void setWitchLotNames(WitchLotNames names) { witchLotNames_ = std::move(names); }
    std::array<std::string, 2> witchLotNames() const { return witchLotNames_ ? witchLotNames_() : std::array<std::string, 2>{}; }
    LuaRuntime* scripts() const { return scripts_.get(); }

    void setWantDefinitions(std::shared_ptr<const content::WantDefinitions> defs) { wantDefs_ = std::move(defs); }
    bool hasWantDefinitions() const { return wantDefs_ != nullptr; }
    const content::WantDefinitions* wantDefinitions() const { return wantDefs_.get(); }
    const content::WantDefinition* wantDefinition(std::uint32_t guid) const {
        if (!wantDefs_) {
            return nullptr;
        }
        const auto it = wantDefs_->byGuid.find(guid);
        return it != wantDefs_->byGuid.end() ? &it->second : nullptr;
    }
    // Influence level by influence points (the want tuning's influence curve inverted), null if none.
    const content::TuningCurve* influenceLevels() const {
        return wantDefs_ && wantDefs_->influenceLevels ? &*wantDefs_->influenceLevels : nullptr;
    }
    // An object category wants can be about, null for an unknown one.
    const content::WantCategory* wantCategory(std::uint32_t id) const {
        if (!wantDefs_) {
            return nullptr;
        }
        const auto it = wantDefs_->categories.find(id);
        return it != wantDefs_->categories.end() ? &it->second : nullptr;
    }

    // The ids of the objects that match, removed ones too, in id order.
    template <typename Predicate>
    std::vector<std::int16_t> idsIncludingRemoved(Predicate matches) const {
        std::vector<std::int16_t> ids;
        for (const auto& [id, object] : objects_) {
            if (matches(*object)) {
                ids.push_back(id);
            }
        }
        return ids;
    }

    template <typename Predicate>
    SimObject* nextAfter(std::int16_t id, Predicate matches) {
        for (auto it = objects_.upper_bound(id); it != objects_.end(); ++it) {
            if (!it->second->removed && matches(*it->second)) {
                return it->second.get();
            }
        }
        return nullptr;
    }
    template <typename Predicate>
    const SimObject* nextAfter(std::int16_t id, Predicate matches) const {
        for (auto it = objects_.upper_bound(id); it != objects_.end(); ++it) {
            if (!it->second->removed && matches(*it->second)) {
                return it->second.get();
            }
        }
        return nullptr;
    }

    // The first match after object `id` in the game's object list, or from the front when no object
    // has that id. Null at the end of the list. Unlike nextAfter this follows the list, not ids.
    template <typename Predicate>
    SimObject* nextInList(std::int16_t id, Predicate matches) {
        std::int16_t at = find(id) != nullptr ? listNext_[static_cast<std::size_t>(id)] : listNext_[0];
        for (; at != 0; at = listNext_[static_cast<std::size_t>(at)]) {
            SimObject* object = byId_[static_cast<std::size_t>(at)];
            if (object != nullptr && !object->removed && matches(*object)) {
                return object;
            }
        }
        return nullptr;
    }
    // The first match after Sim `id` in the game's list of Sims, which holds them in the order they
    // were added, or from the front when `id` is 0. Null at the end of the list, and when `id` is
    // not a Sim, as the game's search can't find where to go on from.
    template <typename Predicate>
    SimObject* nextPerson(std::int16_t id, Predicate matches) {
        std::uint32_t after = 0;
        if (id != 0) {
            const SimObject* from = findIncludingRemoved(id);
            if (from == nullptr || !from->isPerson()) {
                return nullptr;
            }
            after = from->addOrder;
        }
        SimObject* next = nullptr;
        for (const auto& [objectId, object] : objects_) {
            if (object->addOrder > after && (next == nullptr || object->addOrder < next->addOrder) &&
                object->isPerson() && !object->removed && matches(*object)) {
                next = object.get();
            }
        }
        return next;
    }
    // From the front when `id` is 0. Null when `id` is not in the list.
    template <typename Predicate>
    SimObject* nextOfType(std::uint32_t guid, std::int16_t id, Predicate matches) {
        const auto list = typeLists_.find(guid);
        if (list == typeLists_.end()) {
            return nullptr;
        }
        auto at = list->second.begin();
        if (id != 0) {
            at = std::ranges::find(list->second, id);
            if (at == list->second.end()) {
                return nullptr;
            }
            ++at;
        }
        for (; at != list->second.end(); ++at) {
            if (SimObject* object = find(*at); object != nullptr && matches(*object)) {
                return object;
            }
        }
        return nullptr;
    }
    // In the order they were added, those waiting to be deleted too. Some may be gone.
    const std::vector<std::int16_t>& personList();
    // The lot's staircases (ObjM instance 2): each staircase number with its pieces' object ids, the
    // steps from the top down, then the top landing, the placeholders and the foot landing. A new
    // staircase takes the first number with no entry, and deleting one goes through its list. The
    // game's saves keep entries whose objects are gone, so loaded entries stay as they are.
    std::map<std::int32_t, std::vector<std::int16_t>> staircases;
    // Puts the objects into the list in the order of `ids`, as the lot's saved object list (ObjM
    // instance 1) holds them. The game appends each object to its list in that order as the lot
    // loads, and adds each Sim to its list of Sims in that order too. An id with no object is
    // passed over.
    void orderList(const std::vector<std::uint32_t>& ids);
    // The object ids in list order, removed ones too.
    std::vector<std::int16_t> listOrder() const;

    // Going down by id, wrapping round to `id` itself.
    template <typename Predicate>
    SimObject* previousAround(std::int16_t id, Predicate matches) {
        auto start = objects_.lower_bound(id);
        for (auto it = std::make_reverse_iterator(start); it != objects_.rend(); ++it) {
            if (!it->second->removed && matches(*it->second)) {
                return it->second.get();
            }
        }
        for (auto it = objects_.rbegin(); it != objects_.rend() && it->first >= id; ++it) {
            if (!it->second->removed && matches(*it->second)) {
                return it->second.get();
            }
        }
        return nullptr;
    }

private:
    // Of the families `lots` puts on lot `lot`, the one the game lists first: the highest rank
    // (familyRanks) and then the highest id. Called with a neighborhood only.
    std::optional<std::uint32_t> firstFamilyAt(const std::map<std::uint32_t, std::int32_t>& lots, std::int32_t lot) const {
        const auto rankOf = [&](std::uint32_t family) {
            const auto it = hood_->familyRanks.find(family);
            return std::pair{it != hood_->familyRanks.end() ? it->second : 0, static_cast<std::int32_t>(family)};
        };
        std::optional<std::uint32_t> first;
        for (const auto& [family, at] : lots) {
            if (at == lot && (!first || rankOf(family) > rankOf(*first))) {
                first = family;
            }
        }
        return first;
    }
    std::optional<std::int32_t> standingRegion(int level, double x, double y) const;

    std::map<std::int16_t, std::unique_ptr<SimObject>> objects_;
    std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int16_t>> relationships_;
    RoomMap rooms_;
    std::shared_ptr<const WallOutline> wallOutline_;
    std::set<std::uint32_t> greenhouseFences_;
    std::vector<WallPiece> roomJoiningWalls_;
    std::shared_ptr<const SavedNeighborhood> hood_;
    std::shared_ptr<SavedNeighborhood> ownHood_;  // hood_ once something was added to it
    std::map<std::uint32_t, std::vector<scenegraph::Link>> familyWardrobes_;  // each in key order
    std::map<std::uint32_t, std::vector<scenegraph::Link>> addedToWardrobes_;
    SavedNeighborhood& ownNeighborhood();
    std::optional<std::int32_t> ownersHomeLot() const;
    std::optional<LotTrip> tripFromHome(std::optional<std::uint32_t> family) const;
    void closeGreekHouse(std::int32_t lot);
    std::set<std::int16_t> unlinkedNeighbors_;
    std::uint8_t lotType_ = 0;
    bool showsHeadlines_ = true;
    std::int16_t nextNeighborId_ = 1;  // where the search for a new neighbor's id starts
    std::set<std::int16_t> addedNeighbors_;
    weather::Weather weather_;
    MessageSubscriptions messageSubscriptions_;
    std::vector<std::pair<std::uint32_t, MessageValues>> postedMessages_;
    std::optional<std::int32_t> lotNumber_;
    std::optional<std::map<std::int16_t, std::int16_t>> roomLights_;  // set once a script changes one
    std::uint64_t roomLightsVersion_ = 0;
    WallTiles walls_;
    LotShape lotShape_;
    std::optional<TileBounds> tileBounds_;
    std::optional<std::vector<WallSection>> wallSections_;
    WallTiles roomWalls_;
    WallTiles sightWalls_;
    WallTiles snapWalls_;
    WallTiles stageSides_;
    WallTiles nearWalls_;
    WallTiles loadWalls_;
    RoomMap weatherRegions_;
    OutsideGrid outside_;
    std::map<std::pair<std::int16_t, std::int16_t>, std::vector<std::int32_t>> neighborRelationships_;
    std::vector<std::pair<std::int16_t, std::int16_t>> neighborRelationshipsAdded_;  // in the order made
    std::int16_t madeCharacterFamily_ = 0;
    const std::vector<std::int32_t>* neighborRelationshipIfAny(std::int16_t from, std::int16_t to) const {
        const std::pair key{from, to};
        if (const auto it = neighborRelationships_.find(key); it != neighborRelationships_.end()) {
            return &it->second;
        }
        if (hood_) {
            if (const auto s = hood_->relationships.find(key); s != hood_->relationships.end()) {
                return &s->second;
            }
        }
        return nullptr;
    }
    std::map<std::int16_t, std::vector<std::int16_t>> neighborPersonData_;
    std::map<std::int16_t, std::vector<swaf::Want>> neighborWants_, neighborFears_;
    std::map<std::int16_t, std::optional<swaf::Want>> newLifetimeWants_;
    std::set<std::int16_t> wantSlotsChanged_;
    std::map<std::int16_t, DataTables> neighborDataTables_;
    std::set<std::int16_t> neighborDataTablesChanged_;
    std::map<std::int32_t, std::optional<business::Business>> changedBusinesses_;
    std::map<std::pair<InventoryKind, std::int32_t>, Inventory> inventories_;
    std::shared_ptr<Inventory> gameWide_;
    std::uint32_t savedLastArchiveId(std::int16_t owner) const;
    std::uint32_t lastArchiveId_ = 0;
    static constexpr std::uint32_t kFirstArchiveId = 1000;
    std::map<std::int16_t, std::uint32_t> lastArchiveIds_;
    // The highest id dropLostArchives took from an item of each owner's file, which still names it until
    // that inventory is saved.
    std::map<std::int16_t, std::uint32_t> lastLostArchiveIds_;
    ArchiveCounterReader archiveCounterReader_;
    SavedLotMoneyReader savedLotMoneyReader_;
    GiftRewardHooks giftRewards_;
    std::optional<LotValueParts> lotValueParts_;
    std::vector<PendingArchive> pendingArchives_;
    std::vector<std::pair<std::uint32_t, std::int16_t>> deletedArchives_;
    std::shared_ptr<const content::WantDefinitions> wantDefs_;
    std::shared_ptr<const std::vector<want_trees::Tree>> wantTrees_;
    WantsState wants_;
    std::shared_ptr<LuaRuntime> scripts_;
    WitchLotNames witchLotNames_;
    double clockMs_ = 0;
    std::uint64_t ticks_ = 0;
    std::int64_t lotTicks_ = 0;
    std::optional<double> eventMs_;
    std::vector<CameraCommand> cameraCommands_;
    std::vector<ButtonPress> buttonPresses_;
    std::vector<std::uint32_t> newPictures_;
    std::vector<MoneyShown> moneyShown_;
    std::set<std::int16_t> newBodies_;
    bool interfaceHidden_ = false;
    CutsceneScenes cutsceneScenes_;
    std::function<WantText(const swaf::Want&)> wantTexts_;
    std::optional<Cutscene> cutscene_;
    std::vector<std::int16_t> cutsceneClips_;
    std::uint32_t cutscenes_ = 0;
    AnimationLengths animationLengths_;
    AnimationCarries animationCarries_;
    AnimationMovesSkeleton animationMovesSkeleton_;
    SoundEvents soundEvents_;
    CustomStationNames customStationNames_;
    TvLinks tvLinks_;
    SoundStopAll soundStopAll_;
    EffectCommands effectCommands_;
    Notification* findNotification(std::int16_t id) {
        const auto it = std::find_if(notifications_.begin(), notifications_.end(), [&](const Notification& n) { return n.id == id; });
        return it != notifications_.end() ? &*it : nullptr;
    }
    const Notification* findNotification(std::int16_t id) const { return const_cast<World*>(this)->findNotification(id); }
    std::vector<Notification> notifications_;
    std::int16_t lastNotification_ = 0;
    std::uint32_t notificationsVersion_ = 0;
    std::optional<RunningAtOnce> runningAtOnce_;
    bool asksNames_ = false;
    std::uint32_t namesVersion_ = 0;
    struct NameRequest {
        enum class State { Waiting, Shown, Ok, Cancelled };
        std::int16_t asker = 0;
        std::vector<std::int16_t> neighbors;
        State state = State::Waiting;
    };
    std::vector<NameRequest> nameRequests_;  // in the order asked
    bool asksPhoneBook_ = false, asksTypePicker_ = false, asksMessages_ = false, declinesGameTips_ = false,
         asksChangeAppearance_ = false, asksDestination_ = false, asksPlanOutfit_ = false, asksSimPicker_ = false, asksTripPlan_ = false, asksBusinessOutfit_ = false,
         asksSuggestOutfit_ = false,
         asksBuyClothes_ = false,
         createSimLot_ = false;
    DialogQueue<PhoneBookRequest, std::int16_t> phoneBooks_;     // answers: the neighbor, 0 for Cancel
    DialogQueue<DestinationRequest, std::optional<Destination>> destinations_;  // answers: none for Cancel
    DialogQueue<TypePickerRequest, std::uint32_t> typePickers_;  // answers: the GUID, 0 for Cancel
    DialogQueue<TripPlanRequest, std::optional<TripPlan>> tripPlans_;
    DialogQueue<VacationBenefitsRequest, std::vector<VacationBenefits>> vacationBenefits_;
    bool asksVacationBenefits_ = false;
    DialogQueue<AspirationRequest, std::optional<AspirationPick>> aspirations_;
    bool asksAspiration_ = false;
    DialogQueue<PriceRequest, std::optional<PriceAnswer>> prices_;
    bool asksPrice_ = false;
    DialogQueue<MajorRequest, std::optional<std::uint32_t>> majors_;
    bool asksMajor_ = false;
    DialogQueue<PurchaseRequest, std::optional<std::int32_t>> purchases_;
    bool asksPurchase_ = false;
    DialogQueue<LeftoversRequest, std::optional<std::int16_t>> leftovers_;
    bool asksLeftovers_ = false;
    DialogQueue<RackRequest, std::optional<std::vector<std::int16_t>>> racks_;
    bool asksRack_ = false;
    DialogQueue<AdoptionRequest, std::optional<AdoptionAnswer>> adoptions_;
    bool asksAdoption_ = false;
    DialogQueue<BreedRequest, bool> breeds_;
    bool asksBreed_ = false;
    DialogQueue<PetLookRequest, bool> petLooks_;
    std::set<std::int16_t> changedGenes_;  // neighbors whose saved DNA no longer holds their genes
    std::set<std::int16_t> givenGenes_;
    bool asksPetLook_ = false;
    DialogQueue<CustomClothingRequest, std::optional<scenegraph::Link>> customClothing_;
    bool asksCustomClothing_ = false;
    DialogQueue<CagePetRequest, std::optional<std::string>> cagePets_;
    bool asksCagePet_ = false;
    DialogQueue<PhotoOrderRequest, std::optional<PhotoOrder>> photoOrders_;
    bool asksPhotoOrder_ = false;
    DialogQueue<PhotoAlbumRequest, bool> photoAlbums_;
    bool asksPhotoAlbum_ = false;
    DialogQueue<GroupRequest, std::optional<PickedGroup>> groupDialogs_;
    bool asksGroups_ = false;
    DialogQueue<RoommateRequest, std::optional<std::int16_t>> roommates_;
    bool asksRoommate_ = false;
    std::set<int> changedGroupNames_;
    bool groupNumberChanged_ = false;
    DialogQueue<NamingRequest, std::optional<NamingAnswer>> namings_;
    bool asksNaming_ = false;
    DialogQueue<CustomPictureRequest, std::optional<content::LotPicture>> customPictures_;
    bool asksCustomPicture_ = false;
    DialogQueue<NovelRequest, std::optional<NovelPlot>> novels_;
    bool asksNovel_ = false;
    DialogQueue<BugBoxRequest, bool> bugBoxes_;
    bool asksBugBox_ = false;
    DialogQueue<SongRequest, std::optional<std::string>> songs_;
    bool asksSong_ = false;
    DialogQueue<SnapshotRequest, std::optional<Snapshot>> snapshots_;
    bool asksSnapshot_ = false;
    std::vector<content::LotPicture> lotPictures_;
    std::function<void(const content::LotPicture&)> showLotPicture_;
    SavedLotPictureReader savedLotPictureReader_;
    ArchivePictureReader archivePictureReader_;
    DialogQueue<SpellbookRequest, bool> spellbooks_;
    bool asksSpellbook_ = false;
    DialogQueue<BusinessInfoRequest, bool> businessInfos_;
    bool asksBusinessInfo_ = false;
    DialogQueue<StockRequest, std::optional<StockAnswer>> stocks_;
    bool asksStock_ = false;
    DialogQueue<GiftRequest, std::optional<std::vector<std::int16_t>>> gifts_;
    bool asksGift_ = false;
    DialogQueue<HireRequest, std::optional<std::vector<std::int16_t>>> hires_;
    bool asksHire_ = false;
    DialogQueue<SimPickerRequest, std::optional<std::vector<std::int16_t>>> simPickers_;  // answers: none for Cancel
    DialogQueue<ChangeAppearanceRequest, bool> changeAppearances_;  // answers: true for OK
    DialogQueue<PlanOutfitRequest, bool> planOutfits_;  // answers: true for OK
    DialogQueue<SuggestOutfitRequest, std::optional<std::vector<scenegraph::Link>>> suggestOutfits_;  // answers: none for Cancel
    DialogQueue<BuyClothesRequest, std::optional<std::vector<scenegraph::Link>>> buyClothes_;
    DialogQueue<BusinessOutfitRequest, bool> businessOutfits_;  // answers: true for OK
    DialogQueue<MessageRequest, std::uint8_t> messages_;         // answers: the button, from 0
    // Drops the requests of an object that leaves the lot. Every dialog queue belongs in this list.
    void forgetDialogs(std::int16_t asker) {
        const auto forget = [asker](auto&... queues) { (queues.forget(asker), ...); };
        forget(phoneBooks_, destinations_, typePickers_, tripPlans_, vacationBenefits_, aspirations_, prices_, majors_,
               purchases_, leftovers_, racks_, adoptions_, breeds_, petLooks_, customClothing_, cagePets_, photoOrders_,
               photoAlbums_, groupDialogs_, roommates_, namings_, customPictures_, novels_, bugBoxes_, songs_, snapshots_, spellbooks_,
               businessInfos_, stocks_, gifts_, hires_, simPickers_, changeAppearances_, planOutfits_, suggestOutfits_,
               buyClothes_, businessOutfits_, messages_);
    }
    std::optional<std::uint16_t> exitLot_;
    LotTrip lotTrip_;
    std::optional<std::uint32_t> guestHousehold_;  // see pickGuestHousehold
    bool tripEnded_ = false;
    std::int32_t transitionsCount_ = 1, saveCount_ = 1;
    std::optional<TravelRequest> travel_;
    struct BeforeTravel {
        LotTrip trip;
        bool tripEnded = false;
        bool visited = false;
        std::optional<std::uint32_t> family;
        std::int32_t currentLot = 0;
    };
    std::optional<BeforeTravel> beforeTravel_;
    // Shows the first waiting request when none is shown.
    void showNextNames();
    std::map<std::int16_t, std::string> firstNames_;
    std::map<std::int16_t, std::string> surnames_;
    std::set<std::int16_t> renamedFirstNames_, renamedSurnames_;
    std::map<std::int32_t, LotChanges> lotChanges_;
    std::map<std::int16_t, std::string> bios_;
    NewbornNames newbornNames_;
    RayQuery rayQuery_;
    CameraPoint cameraPoint_;
    FloorPattern floorPattern_;
    Surface surface_;
    LockedTile lockedTile_;
    PlatformRegion platformRegion_;
    std::vector<RoundedPoolCorner> roundedPoolCorners_;
    TerrainHeight terrainHeight_;
    TerrainHeight waterHeight_;
    std::optional<NeighborRemap> neighborRemap_;
    NeighborRemap lotRemap_;
    content::LotOutfits lotOutfits_;
    std::set<std::uint32_t> removedLotOutfits_, unreadLotOutfits_;
    std::optional<std::int64_t> lastGuidCount_;
    GuidClock guidClock_;
    AnimationTurns animationTurns_;
    LinkedGroups linkedGroups_;
    ObjectMade objectMade_;
    OutfitProperty outfitProperty_;
    NeighborOutfits neighborOutfits_;
    OutfitObjectClothesOf outfitObjectClothes_;
    HasCharacterFile hasCharacterFile_;
    HasFaceShape hasFaceShape_;
    ArchiveReader archiveReader_;
    HasOutfit hasOutfit_;
    WardrobeOutfits wardrobeOutfits_;
    BeachJewelry beachJewelry_;
    GeneticsCatalogSource geneticsCatalog_;
    SimRandom geneticsRandom_{0};
    SimRandom characterRandom_{0};
    std::map<std::uint16_t, std::vector<std::string>> nameTables_;
    std::map<std::uint16_t, LanguageLists> languageNameTables_;
    std::map<std::int16_t, std::vector<std::pair<std::string, std::string>>> languageNames_;
    ModelBoneLookup modelBones_;
    SlotBoneLookup slotBones_;
    LookReach lookReach_;
    LocoClips locoClips_;
    std::optional<WalkSet> petWalkLines_;
    std::map<std::uint32_t, std::int32_t> savedFunds_;  // last saved funds a save this run set
    std::map<std::uint32_t, std::uint32_t> familyAlbums_;  // story albums made this run
    std::map<std::uint32_t, std::uint32_t> familyHomeFlags_;
    std::map<std::uint32_t, std::int32_t> familyFunds_;  // funds a script set this run
    std::set<std::uint32_t> removedFamilies_;
    std::set<std::uint32_t> madeFamilies_;
    SimScale simScale_;
    std::vector<DefinitionFieldChange> definitionChanges_;
    AnimationEventTime animationEventTime_;
    GripHeight gripHeight_;
    AnimationEvents animationEvents_;
    AnimationSound animationSound_;
    SlotRouter slotRouter_;
    PlacementSpots placementSpots_;
    ObjectFits objectFits_;
    FloorHeights floorHeights_;
    GiveRecolour giveRecolour_;
    ClearSpot clearSpot_;
    RoofOver roofOver_;
    ObjectFootprint objectFootprint_;
    ObjectFootprint spanningFootprint_;
    ProgressWindows progressWindows_;
    bool loadingLot_ = false;
    ObjectInTheWay objectInTheWay_;
    CharacterLoad characterLoad_;
    AgeDataBuild ageDataBuild_;
    OutfitBuild outfitBuild_;
    NeighborOutfitCheck neighborOutfitCheck_;
    FailedSurgery failedSurgery_;
    OutfitExists outfitExists_;
    StepBlocker stepBlocker_;
    SnapBlocker snapBlocker_;
    IdleSpotTaken idleSpotTaken_;
    std::size_t removedCount_ = 0;
    std::size_t keptCount_ = 0;  // objects kept until the lot unloads
    std::vector<std::int16_t> newlyKept_;  // see takeNewlyKept
    std::vector<std::int16_t> roomsToCheck_;  // see takeRoomsToCheck
    bool relationshipAdded_ = false;  // since the last purge
    std::set<std::int16_t> footprintChanges_, stepOverChanges_;
    void footprintChanged(std::int16_t id) {
        footprintChanges_.insert(id);
        stepOverChanges_.insert(id);
    }
    // Each object by its id (1..32767), beside objects_, so find() is one read: scripts look objects
    // up all the time. Null for ids with no object.
    std::vector<SimObject*> byId_ = std::vector<SimObject*>(0x8000, nullptr);
    std::int16_t highestId_ = 0;
    std::uint32_t addCount_ = 0;
    std::vector<std::int16_t> personList_;
    std::uint32_t personListCount_ = 0;  // addCount_ when personList_ was made
    // By GUID, in the order they were added.
    std::unordered_map<std::uint32_t, std::vector<std::int16_t>> typeLists_;
    void joinTypeList(SimObject& object);
    void leaveTypeList(const SimObject& object);
    // The game's object list, which Set to Next's general searches walk: each id's next and
    // previous id, with id 0 standing for the list's ends. A loaded object joins the back and a new
    // object the front, as in the game.
    std::vector<std::int16_t> listNext_ = std::vector<std::int16_t>(0x8000, 0);
    std::vector<std::int16_t> listPrev_ = std::vector<std::int16_t>(0x8000, 0);
    void linkBefore(std::int16_t id, std::int16_t before);
    void unlink(std::int16_t id);
    std::vector<std::int16_t> buildBuyBlockers_;
    bool showLotAsked_ = false;
    // The Sim each neighbor GUID is on this lot (0: none), as neighborData field 0 finds it. Social
    // check trees ask it thousands of times a tick, so it's kept until objects are added or removed.
    mutable std::map<std::uint32_t, std::int16_t> simOfNeighbor_;
    std::uint64_t objectsVersion_ = 0;
    std::uint64_t tilePuts_ = 0;
    std::uint64_t loadedTilePuts_ = 0;
    mutable std::map<std::pair<std::uint32_t, bool>, std::int16_t> firstWithGuid_;
    mutable std::uint64_t firstWithGuidVersion_ = 0;
    void objectsChanged() {
        simOfNeighbor_.clear();
        ++objectsVersion_;
    }
    void removeOne(SimObject& object);
};

} // namespace ts2::sim
