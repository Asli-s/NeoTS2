#pragma once

#include "content/build_scripts.hpp"
#include "content/ground_paints.hpp"
#include "content/building_value.hpp"
#include "content/install.hpp"
#include "content/neighborhood.hpp"
#include "content/recolour_catalog.hpp"
#include "content/resource_index.hpp"
#include "sim/clock.hpp"
#include "sim/index_code_source.hpp"
#include "sim/lot_residents.hpp"
#include "sim/lot_world.hpp"
#include "sim/motive_update.hpp"
#include "sim/object_surroundings.hpp"
#include "sim/placement_errors.hpp"
#include "sim/placement_ground.hpp"
#include "sim/placement_roofs.hpp"
#include "sim/placement_walls.hpp"
#include "sim/room_score.hpp"
#include "sim/route_goals.hpp"
#include "sim/route_portals.hpp"
#include "sim/route_search.hpp"
#include "sim/route_world.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstddef>
#include <deque>
#include <cstdint>
#include <initializer_list>
#include <filesystem>
#include <functional>
#include <future>
#include <span>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <unordered_set>
#include <utility>

namespace ts2::sim {

content::ResourceIndex loadGameCode(const std::filesystem::path& install, const std::filesystem::path& neighborhood);
// Null when the install has no Lua scripts. `code` must outlive them.
std::shared_ptr<LuaRuntime> loadGameScripts(const std::filesystem::path& install, CodeSource& code);

// The packages of the index whose object definitions the game keeps in its list of definitions:
// the newest objects.package snapshot (the last one loaded), the stuff packs' and the catalog
// bundles. Definitions only in older snapshots, and the neighborhood's characters, are not among
// them. Downloads are counted in. Whether the game counts them is not known yet.
std::function<bool(std::size_t)> definitionPackages(const content::ResourceIndex& index, const std::filesystem::path& install);
// Each package's rank in the game's list of definitions, lowest first: catalog bundles, the objects
// package, the stuff packs' objects, then any other package.
std::function<int(std::size_t)> definitionRanks(const content::ResourceIndex& index);
// The packages whose object definitions are object types: those of the list of definitions and the
// neighborhood's characters. A type only older snapshots define is unknown to the game, so a lot's
// object of that type loads as a missing type (the old phone services and phone work objects).
std::function<bool(std::size_t)> objectTypePackages(const content::ResourceIndex& index, const std::filesystem::path& install);
// The packages of the index from an install's Res/Overrides folder (see content::overridePackages).
std::function<bool(std::size_t)> overridePackagesOf(const content::ResourceIndex& index, const std::filesystem::path& install);

// A saved lot brought to life: the game's object code, scripts and want definitions, and the lot's
// objects with their saved script stacks, run a tick at a time.
class LotSimulation {
public:
    // How far a tick moves the simulation's clock, in ms. How many ticks run a second is the speed
    // clock's (see TickPacer).
    static constexpr double kNormalTickMs = 1000.0 / 23.83;

    // Loads the code from the install's object packages and the lot from its package. `onLoadStep`
    // watches the scripts objects run as the lot loads. `seed` stands in for the clock where the game
    // seeds its random draws from it, so runs repeat. A lot's saved random state still comes first.
    // `lastNeighborhood` is the id of the neighborhood shown before the current one (-1 when there was
    // none), which the game gives the lot as global 0x2B. Without it the lot keeps its saved value.
    // `beforeLoad` runs just before the objects' load scripts, to give the world the lookups they may
    // ask, such as the Sims' looks.
    // `neighborhoodPackage`: the neighborhood a lot outside one is opened from (Create a Sim's).
    LotSimulation(const std::filesystem::path& install, const std::filesystem::path& lot,
                  std::function<void(const StepInfo&)> onLoadStep = {}, std::optional<std::uint32_t> seed = std::nullopt,
                  std::optional<std::int16_t> lastNeighborhood = std::nullopt,
                  const std::function<void(LotSimulation&)>& beforeLoad = {}, const std::filesystem::path& neighborhoodPackage = {});

    // Moves a family from the family bin into this lot, as the game's move-in does. Call it from
    // beforeLoad. The family pays `cost` (the lot's value) and becomes the lot's household. Once the
    // objects have loaded, Current Family and the funds are the family's, the clock is set to the
    // "new family start hour" tuning, and every object's "reset lot" tree runs, which sends the lot
    // load controller down its move-in path.
    void moveIn(std::uint32_t family, std::int32_t cost);
    // Gives the lot the trip under way, if any (see World::LotTrip). Call it from beforeLoad. On a
    // trip, global 0x2C "Lot Entry Method" becomes 1, which sends the arriving lot's scripts down
    // their path that brings the travellers in. Without a trip it keeps its saved value.
    // A visit the lot was saved during goes on in place of `trip` (see World::resumedTrip).
    void enterLot(const World::LotTrip& trip);
    // The lot was just built from its template and never entered before: a beach lot then gets the
    // objects along its sea (see makeBeachObjects). Call it from beforeLoad.
    void setNewLot() { newLot_ = true; }

    // True when the game saves the lot and the neighborhood as soon as the lot is built, before its
    // first tick: after a move-in, and on the first load of a lot that holds an import signature
    // (a lot placed from the lots bin or copied for a college).
    bool savesAfterLoad() const { return movingIn_.has_value() || imported_; }
    // True when a household moved in as the lot loaded (see moveIn).
    bool movedIn() const { return movingIn_.has_value(); }
    bool askedToShow() const { return askedToShow_; }

    // Runs one tick: sleeping scripts wait out their ticks and the others run until they sleep, end
    // or stop. Then the Sim clock moves on. The world's clock (animation time) moves on a normal tick.
    void tick();
    // Whether the last tick started a camera move, so the frame should be drawn before the next one.
    bool cameraStarted() const { return cameraStarted_; }
    // Turns Live mode's tool on or off. While on it holds a Go Here destination made out of the world,
    // as the game's tool does from the moment it turns on. Turning it off deletes the destination. The
    // game turns the tool on as Live mode starts and off for Buy, Build and Options, so a save never
    // holds it.
    void setLiveTool(bool on);
    // The screen the player is on. A lot loads in Mode::Loading, so scripts waiting for Live mode wait
    // until the first other call. As Live mode (or Create a Sim) starts every object runs Start Live
    // Mode (OBJf 0x21), and as it stops Stop Live Mode (OBJf 0x22): chairs are pushed in and counters
    // count their row again. Nothing runs when the mode stays the same.
    enum class Mode { Loading, Live, Buy, Build, Options, Rewards, CreateASim };
    void setMode(Mode mode);
    void tellSaving(std::uint32_t flags, std::uint32_t screen);
    // Ends Live mode before the lot is saved.
    void showLoadingScreen();
    // Runs one pass while the game is paused, as the game does on each frame then: only objects that
    // run while paused (SimObject::runsWhilePaused) count their sleeps down or run, then their timers.
    // Neither clock moves.
    void pausedPass();
    // Tells overlays' event trees of what has happened by `nowMs` on the animation clock (a little past
    // the last tick while animations play on between ticks). Overlays that have ended stay until the
    // next tick ends them.
    void tellAnimationEvents(double nowMs);
    // Tells a Sim's look trees of the states its looks took (see tellLookStates), and puts its look
    // into its person data.
    void tellLookStates(std::int16_t id, std::span<const LookController::Change> changes);

    // Each Sim with no disable flags (object data 0x38) gets the next minute of the day (hour * 60 + minute + 1)
    // in its object data 102, which scripts' "On Screen?" compares with the clock.
    void markOnScreen(std::span<const std::int16_t> objects);

    // The simulator globals (the clock, the speed, the funds...), as saved with the lot at first.
    std::span<std::int16_t> globals() { return vm_.globals; }
    // The script machine, for tools that watch it step.
    Vm& vm() { return vm_; }

    World& world() { return world_; }
    CodeSource& code() { return code_; }
    // The objects the lot made as it loaded, its controllers among them, as opposed to those the
    // save held or play made since. A deleted one leaves the set, so an object made later at its
    // id, such as the travel controller of a trip, is saved as new.
    const std::unordered_set<std::int16_t>& madeAsLoaded() const { return madeAsLoaded_; }
    // Whether a model's node tree has a node named "post_trans", for the placement test.
    void setPostTransTest(std::function<bool(const std::string& model)> test) { postTrans_ = std::move(test); }
    // A fence or half wall by its GUID: its height (the top of its post, or of its rail without one)
    // and whether it is a greenhouse fence. None for any other style. Gates need it.
    struct FenceKind {
        float height = 0;
        bool greenhouse = false;
    };
    void setFenceKinds(std::function<std::optional<FenceKind>(std::uint32_t style)> kinds) { fenceKinds_ = std::move(kinds); }
    // Whether the fence post at the grid point (x, y) on wall graph level `level` is left out, as a
    // double gate's middle post is.
    void setHiddenPosts(std::function<bool(std::int32_t level, std::int32_t x, std::int32_t y)> hidden) { hiddenPosts_ = std::move(hidden); }
    // See IndexCodeSource::setTextTables.
    void setTextTables(std::function<std::vector<std::string>(std::uint32_t group, std::uint16_t instance)> lookup) {
        code_.setTextTables(std::move(lookup));
    }
    // The installed packs, one bit each as nGameState.IsEPInstalled tests them.
    std::uint32_t installedPacks() const { return installedPacks_; }

    // Where routing reads models and fences (the scene's assets). The route world is built from them
    // the first time it is asked for. Scripts find bone slots in the models from then on.
    void setRouteSources(RouteSources sources);
    // The lot's route grids with every footprint up to date, as the game has them before routing
    // work, null until route sources are set or when the lot has no floors.
    const RouteWorld* routeWorld();
    // The words that name a footstep's sound: what the Sim steps on and the shoe it wears (see footsteps.hpp).
    std::string footstepSurface(const SimObject& sim);
    std::optional<std::string> footstepShoe(const SimObject& sim, std::uint32_t shoe) const;
    // Takes the walls, floors and ground again from `lot` after Build mode changed them, routing too.
    void lotChanged(const content::Lot& lot);
    // Takes only the walls and heights the placement test reads, for a plan that may go back again.
    void lotPlanned(const content::Lot& lot) { takeLotShape(lot); }
    // Takes only the terrain paints again, which decide how steps on bare ground sound.
    void groundPainted(const content::Lot& lot) { paintsUnderfoot_ = content::PaintsUnderfoot(lot); }
    // Works out the lot's value and sets the globals it shows in, as the game does whenever it
    // enters Live mode, at midnight and in a save. `lot` is the lot as it stands. The value stays as
    // saved without the lot's neighborhood, as the roads beside the lot are not known, and when the
    // prices or walls can't be read.
    void enterLiveMode(const content::Lot& lot);
    void valueBuilding(const content::Lot& lot);
    void valueObjects();
    // Works out the lot's class for a save (see classSavedLot). A lot whose value isn't known keeps its own.
    void classLotForSave();
    // How bright the floor is where a Sim stands, 0 to 1, for the room's score (see RoomScores). Without
    // it, or where it has no answer, the floor counts as well lit.
    void setFloorLight(std::function<std::optional<float>(const SimObject&)> light) { floorLight_ = std::move(light); }
    // Without it every object counts as having a model.
    void setHasModel(std::function<bool(const SimObject&)> hasModel) { hasModel_ = std::move(hasModel); }
    std::size_t ticks() const { return ticks_; }

    // Why scripts stopped (outcome, reason and detail), how often, and the first time it happened.
    struct Stop {
        std::size_t count = 0;
        RunResult first;
        std::int16_t object = 0;
        std::size_t tick = 0;
    };
    const std::map<std::string, Stop>& stops() const { return stops_; }

    // The household living on the lot: its Sims' object ids, in the order of the family's members.
    // It follows the family as it changes, so a Sim born or added during play is in it. The list
    // is kept and only changes when the household does.
    const std::vector<std::int16_t>& household() const;
    // The Sims on the lot the player can select (see isSelectable), by id. The game's household
    // thumbnails and Live mode button go by these, not by the lot's family, so a family visiting a
    // community lot is played there. The list only changes when they do.
    const std::vector<std::int16_t>& selectableSims() const;
    // An image resource of a Sim's character file, by instance, empty when missing.
    std::vector<std::uint8_t> simImage(std::int16_t sim, std::uint32_t instance);
    // A neighbor's character file (by neighbor id), on the lot or not: the one whose object
    // definition has the neighbor's GUID. Nullopt when unknown. Only looks it up, reads nothing.
    [[nodiscard]] std::optional<std::filesystem::path> characterFile(std::int16_t neighbor) const;
    [[nodiscard]] const std::filesystem::path& lotFile() const { return lotFile_; }
    // The floor height at (x, y) in the lot's tiles (the scene's x and y) on storey `level` (1 = ground),
    // blended between its tile's corners, from the height grid the lot was saved with.
    [[nodiscard]] float floorHeight(std::int32_t level, float x, float y) const;
    // Records that a save wrote neighbor `neighbor`'s character file at `path`.
    void addCharacterFile(std::int16_t neighbor, const std::filesystem::path& path);
    // Reads again a package of the lot's code that a save has replaced (a character file).
    void refreshPackage(const std::filesystem::path& path) { index_.refreshPackage(path); }
    // The group of a neighbor's object type, where a neighbor without a character file keeps its looks.
    [[nodiscard]] std::optional<std::uint32_t> characterGroup(std::int16_t neighbor);

    // A script error held for the game's "Object Error" dialog. With testingCheatsEnabled on the game
    // asks the player what to do with the object instead of resetting it.
    struct ObjectError {
        std::int16_t object = 0;
        std::size_t tick = 0;
        std::string text;  // what went wrong, in the game's words where they are known
        RunResult run;     // where it stopped, for the stack trace
    };
    // The errors waiting for an answer, oldest first.
    const std::deque<ObjectError>& objectErrors() const { return objectErrors_; }
    enum class ErrorAnswer { Cancel, Reset, Delete };
    // Answers the oldest error. Cancel leaves the object as it is, Reset gives it the reset it gets
    // with the cheat off, and Delete removes it.
    void answerObjectError(ErrorAnswer answer);
    // Answers now a failure that a run outside an object's thread left on it, as its next turn would:
    // the Object Error dialog with testingCheatsEnabled on, else a reset. The game answers a choice
    // run at once from the pie menu this way, while paused too. Returns whether there was one.
    bool settleFailedRun(std::int16_t id);

    const LotWorldReport& report() const { return report_; }
    // Objects reset when the lot loaded because their type changed since the save.
    std::size_t resets() const { return resets_; }

    const content::RecolourCatalog& recolours() const { return recolours_; }
    // Takes out those of a deleted Downloads package.
    void removeCustomRecolours(const std::filesystem::path& package) { recolours_.removeCustom(package); }
    // Pointers into recolours() are no longer valid after.
    void addCustomRecolours(const std::filesystem::path& package) {
        for (content::RecolourMaterial& material : content::packageRecolours(package)) {
            if (recolours_.find(material.model, material.subset, material.name) == nullptr) {
                recolours_.add(std::move(material));
            }
        }
    }

    using PlaceRefusal = PlacementError;
    // The game's placement test for `placed` at (x, y) on `level` facing `direction`, the whole object
    // for a part of a multi-tile object. Every part is tested at its turned offset from `placed` (see
    // partSpots) as an object of one tile, and the parts must all stand on a stage or none of them.
    // Windows and the parts of a master of object type 5 never count as on a stage. One that stands on a
    // fence or half wall (data 0x2A bit 0x2000) does when a stage touches its tile corner.
    // Every rule is tested, and the refusal is the one the game's message is about (see
    // PlacementErrors). With firstOnly the test stops at the first rule broken, when only whether the
    // object fits is asked. With fencesAllowed, fences and half walls don't count in the wall rules (see
    // PlacementWalls).
    std::optional<PlaceRefusal> groupRefusal(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction,
                                             bool fencesAllowed = false, bool firstOnly = false);
    // The nearest tile corner to (x, y) for an object that stands on fence posts (data 0x2A bit
    // 0x2000), when a free post of a fence or half wall stands there. That spot skips the placement test.
    std::optional<std::array<float, 2>> fencePostSpot(const SimObject& placed, float x, float y, std::int32_t level) const;
    // How far above the floor an object on a fence post sits: that fence's height. 0 for others.
    float fencePostLift(const SimObject& object) const;
    // Object data 0x3F and 0x2A are read from the part given. The game reads them from a multi-tile object's
    // first part.
    bool mayStandOnStage(const SimObject& object);
    // `level` is 1 on the ground, with x and y as for World::standingLift. An object that floats on the ground
    // storey (data 0x2A bit 0x4000) isn't raised. Not done yet: a fence gate at a stage's edge.
    float standingRise(const SimObject& object, std::int32_t level, double x, double y);
    bool groupFits(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction) {
        return !groupRefusal(placed, x, y, level, direction, false, true);
    }
    // An object's footprint rectangles where it stands, on the simulation's axes, a part of a multi-tile
    // object taking its lead's model. Empty for an object of an unknown type.
    std::vector<RouteRect> standingFootprint(const SimObject& object);
    std::vector<RouteRect> spanningFootprint(const SimObject& object);
    // Runs object function `entry` (an OBJf entry) of object `id` there and then, to its end within the
    // usual step limit. Nothing happens when the object is gone or the function or its tree is missing.
    void runObjectFunction(std::int16_t id, std::uint16_t entry, std::span<const std::int16_t> args = {});
    // None when the object is gone or has no such check tree.
    std::optional<bool> checkObjectFunction(std::int16_t id, std::uint16_t entry);
    // OBJf entry 0x36, which gives a lit, broken or dirty object the new colour's material for that.
    void updateAfterRecolour(std::int16_t id);
    // Object function 0x30 (Get Model Type), a stair piece's railings (see stair_railing.hpp).
    std::optional<std::int16_t> modelType(std::int16_t id);
    // Object function 0x2F (Set Model by Type).
    void setModelType(std::int16_t id, std::int16_t type);
    std::int32_t stairRailingPrice() const;
    // Runs the tree `name` from the code of the first object with the GUID, there and then.
    void runNamedTree(std::uint32_t guid, const std::string& name);
    // Runs the global tree `name` with `args` there and then, as the game's panels ask scripts for
    // their numbers: temps 0 to 2 as the tree leaves them, none when there is no such tree or it fails.
    // The object it runs on gets its own temps back.
    std::optional<std::array<std::int16_t, 3>> askGlobalTree(const std::string& name, std::span<const std::int16_t> args);
    // Runs the tree `name` on object `id` there and then, with the object as its own stack object: its
    // own tree of that name, else its semi-global's or a global one. Gives temps 0 to 2 as
    // askGlobalTree does.
    std::optional<std::array<std::int16_t, 3>> askObjectTree(std::int16_t id, const std::string& name, std::span<const std::int16_t> args = {});
    // Runs the tree `name` of object type `guid` as object `id` there and then, with `first` in its
    // temp 0. Gives temps 0 to 2 as askGlobalTree does.
    std::optional<std::array<std::int16_t, 3>> askTypeTree(std::int16_t id, std::uint32_t guid, const std::string& name, std::int16_t first);
    // Placement (OBJf 9), then Room Changed (OBJf 7) when the rooms the object's portals join changed,
    // with the object as its stack object and the two rooms as its params (see portalRoomsChanged).
    void runPlacement(std::int16_t id);
    // Around a move of the objects `ids` by the hand: call leavingSpot before and cameToSpot after with
    // what it returned, before Placement (see settleSurroundings).
    std::vector<TileSpot> leavingSpot(const std::vector<std::int16_t>& ids);
    void cameToSpot(const std::vector<std::int16_t>& ids, const std::vector<TileSpot>& left);
    // Whether the hand's slot test takes `object` in container slot `slot` of `container`: the game's
    // slot test (see containerSlotRefusal), then the container's OBJf entry 0x34, run with `object` as
    // its stack object and the slot as its first param, which refuses it by returning true. Slot
    // kinds 5 to 7 are always refused.
    bool takesInSlot(std::int16_t object, std::int16_t container, std::int16_t slot);
    // Where `object`'s tree named "Slot Redirection" (its own, its semi-global's or a global one)
    // sends what the hand holds: run on `object`, with it as the stack object and params `held`,
    // `lastSlot` and `lastContainer`, it ends true and leaves in temps 0 to 2 the object whose slots
    // to use and the first and last slot to start from. None when it ends false or there is no tree.
    struct SlotRedirect {
        std::int16_t object = 0;
        std::int16_t first = 0;
        std::int16_t last = 0;
        // `count` slots past the first, back to it after the last.
        std::int64_t startFrom(std::int64_t count) const {
            const std::int64_t slots = std::int64_t{last} + 1 - first;
            return first + (slots > 0 ? count % slots : count);
        }
    };
    std::optional<SlotRedirect> slotRedirection(std::int16_t object, std::int16_t held, std::int16_t lastSlot, std::int16_t lastContainer);
    // An object's model: the one the lot saved for it, or for an object made since, the one it was made
    // with (see createdModelName). Empty for none.
    std::string modelOf(const SimObject& object);

private:
    content::ResourceIndex index_;
    content::RecolourCatalog recolours_;
    // Character files by their Sim's GUID, gathered while the simulation is built.
    std::map<std::uint32_t, std::filesystem::path> characterFiles_;
    std::filesystem::path lotFile_;
    IndexCodeSource code_;
    std::unordered_set<std::int16_t> madeAsLoaded_;
    std::optional<std::uint32_t> movingIn_;  // the family moveIn set
    bool imported_ = false;                  // the lot loaded with an import signature
    bool newLot_ = false;
    World world_;
    Vm vm_;
    std::uint32_t installedPacks_ = 0;
    MotiveUpdate motiveUpdate_;
    RoomScores roomScores_;
    std::optional<std::size_t> objectsScoredAt_;  // the tick roomScores_ last counted the objects at
    std::function<std::optional<float>(const SimObject&)> floorLight_;
    std::function<bool(const SimObject&)> hasModel_;
    void scoreBuilding(const content::Lot& lot);
    LotWorldReport report_;
    std::int16_t liveToolDestination_ = 0;  // 0 while the tool is off
    std::size_t ticks_ = 0;
    std::map<std::string, Stop> stops_;
    std::size_t resets_ = 0;
    // Sims whose reset is running, so resetting what they use can't start their reset again.
    std::unordered_set<std::int16_t> resettingSims_;
    std::deque<ObjectError> objectErrors_;
    std::vector<std::int16_t> household_;
    mutable std::vector<std::int16_t> familyHousehold_;  // the family's Sims on the lot, as household() last found them
    mutable std::vector<std::int16_t> selectable_;       // as selectableSims() last found them
    std::shared_ptr<const content::Lot> lot_;  // kept until the route world is built
    std::function<float(std::int32_t, float, float)> floorHeight_;
    std::function<bool(const std::string&)> postTrans_;
    std::function<std::optional<FenceKind>(std::uint32_t)> fenceKinds_;
    std::function<bool(std::int32_t, std::int32_t, std::int32_t)> hiddenPosts_;
    std::vector<content::Product> products_;
    content::BuildScripts buildScripts_;
    std::shared_future<std::optional<content::BuildingPrices>> buildingPrices_;  // none when they can't be read
    std::optional<content::Neighborhood::LotShape> lotDescription_;
    void takeLotShape(const content::Lot& lot);
    // The lot's fences that aren't installed (see content::replaceMissingWalls).
    bool replaceMissingWalls(content::Lot& lot);
    content::PaintsUnderfoot paintsUnderfoot_;
    std::map<std::uint16_t, std::string> floorNames_;  // the lot's floor patterns, names in lower case
    // What each floor pattern costs a route, and what the catalog holds of its floors (null when it can't be read).
    const std::map<std::string, float>& floorCosts() const;
    float groundCost();
    const content::BuildingPrices* prices() const;
    bool runOwnFunction(std::int16_t id, std::uint16_t entry, const std::array<std::int16_t, 4>& args, bool keepTemps = false);
    bool snowLies() const;
    bool openSnowAt(int level, float x, float y) const;
    // Snow that comes or goes changes what the ground costs a route.
    void routeThroughSnow();
    std::int32_t stairRailings(const std::vector<std::int16_t>& pieces);
    struct ValuedBuilding {
        std::int32_t land = 0, building = 0, stairRailing = 0;
        bool stands = false;
    };
    std::optional<ValuedBuilding> valuedBuilding_;
    std::map<std::uint32_t, std::string> objectModels_;  // the lot's model name of each object id
    std::map<std::uint32_t, std::uint32_t> savedGuids_;  // the type (GUID) each id had when the lot was saved
    std::map<std::uint32_t, std::vector<cobject::SavedJoint>> savedJoints_;  // as the lot saved each object's model posed
    std::optional<RouteSources> routeSources_;
    std::optional<RouteWorld> routeWorld_;
    std::optional<PlacementGround> placementGround_;  // the lot's ground for the placement test
    std::optional<PlacementWalls> placementWalls_;
    std::optional<PlacementRoofs> placementRoofs_;
    std::map<std::int32_t, std::vector<std::array<float, 2>>> awningPosts_;  // by level (0 = ground), on the game's axes
    std::map<int, RouteLinks> routeLinks_;  // by level, rebuilt when the grids change
    std::map<std::int16_t, std::vector<StairPortal>> doorWays_;  // by door lead, found again when its parts or the grids change
    std::optional<std::vector<StairPortal>> stairs_;             // the lot's stairs and portals, kept the same way
    void markLinksStale(int level) {
        if (const auto it = routeLinks_.find(level); it != routeLinks_.end()) {
            it->second.stale = true;
        }
    }
    bool routing_ = false;  // while a route is being searched for
    RouteRandom routeJitter_{1};             // the search's small step costs run on from plan to plan, as the game's
    std::uint32_t routePlans_ = 0;
    // The last start each Sim logged (object and interaction), so a loop of the same one is logged once.
    std::map<std::int16_t, std::pair<std::int16_t, std::uint16_t>> loggedStarts_;
    std::size_t loggedStartCount_ = 0;

    // The VM and its callbacks point into this object, so it stays where it was made.
    LotSimulation(const LotSimulation&) = delete;
    LotSimulation& operator=(const LotSimulation&) = delete;
    void logInteractionStart(const SimObject& sim, const QueuedInteraction& started);

    void startObjects();
    // As each game hour starts on a college's lot, every selectable Sim's college hours (person
    // data 0xAC) go down by 1, to no lower than -10.
    void countCollegeHour();
    // At midnight every object ages and loses value (see passDay). A Sim's memories fade, and in a
    // vacation place its vacation gets a day shorter (person data 0xC8, to no lower than -10).
    void dayPassed();
    void updateMemoryScore(SimObject& sim);
    // Runs the game's two scripts for a lot that comes into view. They play the scene of a household
    // that just moved in, or of students who arrive at college, and let the loading controller go.
    void startLotShownScripts();
    bool askedToShow_ = false;
    bool cameraStarted_ = false;
    std::optional<std::int32_t> loadedInSeason_;
    void runOnEveryObject(std::uint16_t entry);
    void writeMode();
    void deliverPosted();
    FunctionRunner functionRunner();
    Mode mode_ = Mode::Loading;
    // As each game minute starts, every Sim's date or outing time left (person data 0xBD, in
    // minutes) goes down by 1 while above 0.
    void countOutingMinute();
    // The things in the Sims' inventories run it too. Param 0 is 1 for a lot copied from a neighborhood
    // template, else 0.
    void runImportLot(bool fromTemplate);
    void startMoveIn(std::uint32_t family);
    void runTreeOnObjects(const std::vector<std::int16_t>& ids, const std::string& name, std::array<std::int16_t, 4> args);
    // OBJf entry 0x34, which refuses by returning true.
    bool containerRefuses(SimObject& holder, std::int16_t object, std::int16_t slot);
    void restartSim(SimObject& sim, const ObjectType& type);
    // `inUse`: what the stopped run's frames had in use (see RunResult::inUse), when they are gone.
    // A Sim's reset also resets the objects it was using, unless `resetUsed` is false.
    void resetAfterFailure(SimObject& object, const ObjectType& type, std::span<const std::int16_t> inUse = {}, bool resetUsed = true);
    void resetFailed(std::int16_t id, std::span<const std::int16_t> inUse = {});
    void tellSimsToForget(std::int16_t id);
    // Resets an object a Sim lets go of, once no tree run at once for it is in progress.
    void resetLetGo(SimObject& object, const ObjectType& type);
    // Ends the Sim's scripts and frees the objects they had in use, the last one first, each of them
    // reset too when `resetUsed`. `inUse` is as for resetAfterFailure.
    void letGoOfUsed(SimObject& sim, std::span<const std::int16_t> inUse, bool resetUsed);
    void freeLeftInUse();
    // Holds the error for the dialog when testingCheatsEnabled is on, and is false otherwise.
    bool holdForDialog(const SimObject& object, const RunResult& r);
    // Clears the lot of what its old household left, when it moved out since the lot was last saved.
    void clearAfterMoveOut();
    void removeSimsWhoLeft(const std::map<std::int16_t, SimAsSaved>& saved);
    void forgetRemoved();
    void purgeRemoved();
    void freeRemoved();
    void forget(SimObject& sim, std::int16_t removed);
    void takeRooms(const content::Lot& lot);
    void checkRooms();
    void checkRoom(std::int16_t id);
    void stepObject(std::int16_t id);
    void updateStepOvers();
    void noticePeople(SimObject& sim);
    void runTimers(std::int16_t id);
    void findHousehold(const content::Neighborhood& hood, const std::filesystem::path& lot);
    RouteIntersects intersectionsFor(const SimObject& sim);
    bool portalRefused(const SimObject& sim, std::initializer_list<std::int16_t> parts, std::span<const std::int16_t> params);
    void findCharacterFiles();
    void note(const RunResult& r, std::int16_t object);
    // The tree `name` of an object type's own code, else of its semi-global's or a global one.
    std::optional<std::uint16_t> treeByName(const ObjectType& type, const std::string& name);
    std::optional<std::array<std::int16_t, 3>> askTree(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                                                       std::span<const std::int16_t> args);
    std::vector<std::pair<float, float>> placementSpots(const SimObject& placed, const SimObject& owner, const slot::Entry& slot,
                                                        std::span<const std::optional<ModelBone>> joints);
    bool objectFits(const SimObject& placed, float x, float y, std::int32_t level, std::int16_t direction);
    std::optional<PlaceRefusal> oneTileRefusal(const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                                               std::int16_t direction);
    void groundErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                      std::span<const GameRect> footprint);
    void roofAndRoomErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                           std::int16_t direction, std::span<const GameRect> footprint);
    bool onStage(float x, float y, std::int32_t level) const;
    float standHeight(float x, float y, std::int32_t level) const;
    std::function<bool(int level, float x, float y)> otherRoomThan(const SimObject& owner) const;
    std::function<bool(int level, float x, float y)> unevenFrom(const SimObject& owner) const;
    void oneTileErrors(PlacementErrors& errors, const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                       std::int16_t direction, bool fencesAllowed);
    // A part of a multi-tile object at the place the test asks about.
    struct PlacedPart {
        const SimObject* part = nullptr;
        float x = 0, y = 0;
        std::int32_t level = 1;
        std::int16_t facing = 0;
    };
    void gateErrors(PlacementErrors& errors, std::span<const PlacedPart> parts);
    std::vector<GameRect> placementFootprint(const SimObject& placed, const ObjectType& type, float x, float y, std::int16_t direction);
    bool awningPostIn(std::span<const GameRect> footprint, std::int32_t level) const;
    // The object standing at the grid corner (x, y) of a position, but for those `leaveOut` names.
    const SimObject* objectOnPost(std::int32_t x, std::int32_t y, std::int32_t level,
                                  const std::function<bool(const SimObject&)>& leaveOut) const;
    const SimObject& modelLead(const SimObject& object) const;
    std::vector<RouteRect> doorRoom(const SimObject& door, int graphic);
    std::vector<RouteRect> doorRoomAt(const SimObject& door, int graphic, float x, float y, std::int16_t direction);
    // The room a door keeps to open (data 0x0D bits 0x50), none for any other object.
    std::optional<std::vector<RouteRect>> keptRoomAt(const SimObject& door, int type, float x, float y, std::int16_t direction);
    std::vector<RouteRect> clickFootprint(const SimObject& object);
    std::array<float, 2> clearSpot(const SimObject& sim, float x, float y, std::int32_t level);
    std::int16_t stepBlocker(const SimObject& sim, float x, float y, std::int32_t level);
    std::optional<std::int16_t> placeTest(const SimObject& sim, float x, float y, std::int32_t level, const RouteIntersects& intersects,
                                          float border = 0);
    World::SnapRefused snapBlocker(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction,
                                   GoalFit fit = GoalFit::Square);
    std::optional<std::int16_t> snapTileCode(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction);
    std::int16_t snapObstacle(const SimObject& sim, float x, float y, std::int32_t level, std::int16_t direction, GoalFit fit);
    std::optional<std::int16_t> objectInTheWay(const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                                               std::int16_t direction, float border = 0);
    std::optional<std::int16_t> sameTileRefusal(const SimObject& placed, const SimObject& other, float x, float y, std::int16_t direction);
    std::optional<std::array<float, 2>> wallInTheWay(const SimObject& placed, const ObjectType& type, float x, float y, std::int32_t level,
                                                     std::int16_t direction, bool fencesAllowed = false);
    // Whether the object at an id is still the one the lot saved there (ids are given to new objects).
    bool isSaved(const SimObject& object) const;
    std::int16_t blockerObject(const RouteBlocker& blocker, std::span<const StairPortal> stairs) const;
    SlotRoute routeToSlot(const SimObject& sim, const SimObject& owner, const slot::Entry& slot,
                          const std::vector<std::optional<ModelBone>>& joints);
    void ringSims(const SimObject& sim, std::int16_t target);
};

} // namespace ts2::sim
