#pragma once

#include "object_materials.hpp"
#include "content/recolour_catalog.hpp"
#include "scene/portrait.hpp"
#include "scene/age_data.hpp"
#include "scene/animation_library.hpp"
#include "scene/cas_picture.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/cutscene_lights.hpp"
#include "scene/edited_sim.hpp"
#include "scene/face_sliders.hpp"
#include "scene/jewelry.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/object_effects.hpp"
#include "scene/object_fade.hpp"
#include "scene/outfit_hair.hpp"
#include "scene/outfit_properties.hpp"
#include "scene/pet_sliders.hpp"
#include "scene/platform_turn.hpp"
#include "scene/scene.hpp"
#include "scene/newborn_face.hpp"
#include "scene/scene_ray.hpp"
#include "scene/sim_heads.hpp"
#include "scene/sims.hpp"
#include "sim/build_limits.hpp"
#include "sim/character_look.hpp"
#include "sim/chimney_plan.hpp"
#include "sim/clock.hpp"
#include "sim/family_picture.hpp"
#include "content/ui_meters.hpp"
#include "content/wall_manager.hpp"
#include "sim/elevator_shaft.hpp"
#include "formats/cobject_record.hpp"
#include "formats/tga.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/lot_simulation.hpp"
#include "sim/newborn_file.hpp"
#include "sim/newborn_save.hpp"
#include "sim/pet_look_edit.hpp"
#include "sim/pet_steps.hpp"
#include "sim/pie_menu.hpp"
#include "sim/shop_prices.hpp"
#include "sim/snap.hpp"
#include "sim/speed_clock.hpp"
#include "sim/stored_objects.hpp"
#include "route_sources.hpp"
#include "sim_loader.hpp"
#include "skin_catalogs.hpp"
#include "sim/sewn_outfit.hpp"
#include "sim/shopping_cart.hpp"

#include <array>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <unordered_set>
#include <vector>

namespace app {

// What the lot's load scripts asked about the Sims' looks (CachedNeighbor:getOutfitProperty). The
// loading thread answers with an asset reader of its own, opened only once a script asks.
struct LoadLooks {
    std::unique_ptr<ts2::scene::Assets> assets;
    std::unique_ptr<ts2::scene::OutfitProperties> outfits;
};

// A lot's simulation as loaded, and the looks its load scripts asked about. LotLife keeps those
// answers, as the game keeps each Sim's answers once given.
struct LoadedSimulation {
    std::unique_ptr<ts2::sim::LotSimulation> sim;  // null when it can't be built
    std::string problem;                           // why not
    std::shared_ptr<LoadLooks> looks;
    SkinCatalogs catalogs;
};

// A lot's simulation. Its sim is null (saying why) when it can't be built.
// A move-in is a family from the family bin and what it pays for the lot (see LotSimulation::moveIn).
// `neighborhoodPackage` is for a lot outside the neighborhoods. `newLot` is for a lot just built from
// its template.
struct MoveIn {
    std::uint32_t family = 0;
    std::int32_t cost = 0;
};
// The texts new Sims are named from. The lot's load scripts can make Sims, so they are given first.
struct NameTexts {
    std::map<std::uint16_t, std::vector<std::string>> tables;
    std::map<std::uint16_t, ts2::sim::World::LanguageLists> languageTables;
    ts2::sim::World::NewbornNames newborns;
};
LoadedSimulation loadSimulation(const std::filesystem::path& install, const std::filesystem::path& lot,
                                std::optional<std::uint32_t> seed = std::nullopt,
                                std::optional<std::int16_t> lastNeighborhood = std::nullopt,
                                std::optional<MoveIn> moveIn = std::nullopt,
                                std::vector<std::string> customStations = {},
                                std::optional<ts2::sim::World::LotTrip> trip = std::nullopt,
                                const std::filesystem::path& neighborhoodPackage = {}, std::optional<NameTexts> names = std::nullopt,
                                bool newLot = false);

// A lot's Sims driven by their own scripts: the lot's simulation, run in step with real time, and
// each Sim's actor playing the animation its scripts started last (its idle loop until then).
class LotLife {
public:
    // Builds the lot's route world from `routeModels` (read ahead with the lot, or read now when null).
    LotLife(LoadedSimulation loaded, ts2::scene::Assets& assets, std::shared_ptr<const RouteModelTable> routeModels = nullptr);

    // Builds the Sims scripts wait for (Generic Sims Call 0x1D) in the background, one at a time, with
    // an asset reader of its own for `install`. Without it they are ready at once and each new Sim is
    // built as it appears.
    void loadSimsInBackground(const std::filesystem::path& install, const std::filesystem::path& petBreeds);
    // The save folder's Downloads, where sewn outfits go.
    void setDownloads(const std::filesystem::path& downloads) { downloads_ = downloads; }
    const std::filesystem::path& downloads() const { return downloads_; }
    void takeRecolour(const std::filesystem::path& package);
    // Lists the unsaved colours from `instance` on for the object, and gives the first.
    std::optional<ts2::content::RecolourChoice> offerUnsaved(std::uint32_t object, std::uint32_t instance);
    void placeUnsaved(std::uint32_t object, const std::string& family, const std::string& from);
    void leaveOutUnsaved(std::uint32_t object, const std::set<std::string>& families);

    // Runs the simulation for `ms` of real time at its speed, then has each Sim's actor play what its
    // scripts animate. It runs whole ticks and the rest waits for the next call. Nothing runs while paused.
    void update(double ms, ts2::scene::Scene& scene);

    // Tells the Sims' scripts which objects are on screen now (see LotSimulation::markOnScreen).
    void markOnScreen(std::span<const std::int16_t> objects) { sim_->markOnScreen(objects); }

    // The game speed and pause, kept in the simulator's globals (scripts change them too).
    ts2::sim::Speed speed();
    void setSpeed(ts2::sim::Speed speed);
    void speedThroughSleep();
    bool paused();
    void setPaused(bool paused);
    // The speed clock's time in ms, which runs at the game speed and stops while paused.
    std::int64_t speedClockMs() const { return pacer_.clock().timeMs(); }

    // The Sim clock as the live panel shows it, with the days' short names (Monday first), and the
    // household's funds.
    std::string clockText(std::span<const std::string> days) { return ts2::sim::clockText(sim_->globals(), days); }
    std::int32_t funds() { return ts2::sim::funds(sim_->globals()); }
    bool timeFrozen() { return ts2::sim::timeFrozen(sim_->globals()); }
    // The selected Sim's Aspiration person data (0 when no Sim is selected).
    std::int16_t aspiration();
    // The selected Sim's object id (0: none), and picking another Sim.
    std::int16_t selected();
    // Sizes a Sim's skeleton for the stretchSkeleton cheat, 1 as its bones are made. It lasts until the Sim's
    // look is built again.
    void stretchSkeleton(ts2::scene::Scene& scene, std::int16_t sim, float stretch);
    void select(std::int16_t sim);
    // Passes control to the next Sim in the game's order (see sim::nextSelected).
    void selectNext();
    // The household's Sims (object ids, in family order), and a Sim's portrait for its life stage
    // from its character file.
    const std::vector<std::int16_t>& household() const { return sim_->household(); }
    const std::vector<std::int16_t>& selectableSims() const { return sim_->selectableSims(); }
    [[nodiscard]] std::optional<ts2::tga::Pixels> portrait(std::int16_t sim);
    // A Sim's neighbor id (0 when it has none), and where a neighbor's portrait for its life stage
    // is: its character file and the picture's instance there (nullopt when unknown or when the
    // file holds no such picture, as many NPCs' files the game writes don't).
    std::int16_t neighborId(std::int16_t sim);
    struct PortraitFile {
        std::filesystem::path file;
        std::uint32_t instance = 0;
    };
    [[nodiscard]] std::optional<PortraitFile> neighborPortrait(std::int16_t neighbor);
    // The portrait of an NPC without a character file (Rod Humble, the Grim Reaper): the picture for
    // its life stage in its object type's group, read once. Nullopt when there is none.
    [[nodiscard]] std::optional<ts2::tga::Pixels> npcPortrait(std::int16_t neighbor);
    // The portrait of a Sim known only by its character file's object, such as a family's
    // ancestor in a premade neighborhood's story: the one life stage portrait its file holds.
    // Nothing when it has none, or more than one (which the game shows then is not known yet).
    [[nodiscard]] std::optional<ts2::tga::Pixels> characterObjectPortrait(std::uint32_t guid);
    // A Sim whose portrait is out of date, to draw it again: it got its new age's body, as the game
    // keeps a portrait for each life stage, or a script asked for it. Nullopt when there is none.
    std::optional<std::int16_t> takeStalePortrait();
    // True while a new look is asked for or being made.
    [[nodiscard]] bool lookPending(const ts2::sim::SimObject& sim) const;
    // Turns Create a Sim's podium (an object) and what stands on it by `radians`, on top of earlier turns.
    void turnPlatform(std::int16_t object, float radians) { platformTurns_[static_cast<std::uint32_t>(object)].add(radians, drawnMs()); }
    // Builds a body for a Sim still to be made in the background, so that it can appear at once. Only
    // the last one asked for is kept. madeSimPrepared tells once it is built, or can't be.
    void prepareMadeSim(ts2::scene::Scene& scene, ts2::scene::MadeLook look);
    bool madeSimPrepared() const { return preparedSim_ && preparedSim_->built; }
    // The neighbor made for the prepared body, which it wears as it is first drawn.
    void givePreparedSim(std::int16_t neighbor);
    // The look of a Sim made without a character file, as Create a Sim's are, for its next drawing.
    void setMadeLook(std::int16_t neighbor, ts2::scene::MadeLook look);
    // The outfit category flag such a Sim is drawn in instead of its person data's. None goes back.
    void setMadeCategory(std::int16_t neighbor, std::optional<std::uint32_t> category);
    std::optional<std::uint32_t> madeCategory(std::int16_t neighbor) const {
        const auto it = madeCategories_.find(neighbor);
        return it != madeCategories_.end() ? std::optional{it->second} : std::nullopt;
    }
    // Builds such a Sim's body again from its look, in the background. takeRemadeSim tells once the
    // Sim wears it (or keeps its old body after trouble, which is logged).
    void remakeSim(const ts2::scene::Scene& scene, std::int16_t sim);
    std::optional<std::int16_t> takeRemadeSim();
    bool setMadePetLook(std::int16_t neighbor, const ts2::sim::PetLook& look);
    void remakePet(const ts2::scene::Scene& scene, std::int16_t sim, const ts2::sim::PetLook& look);
    void forgetLook(std::int16_t neighbor);
    const std::filesystem::path& petBreeds() const { return petBreeds_; }
    // Gives a drawn Sim the body shape of its age and fitness again, after its person data changed.
    void shapeDrawnSim(std::int16_t sim, ts2::scene::Scene& scene) const;
    // The skin catalog looks are picked from, read in the background.
    std::shared_future<ts2::scene::OutfitCatalog> outfitCatalog() const { return outfitCatalog_; }
    // A Sim's life stage (person data 0x3A), its motives as the panels show them (whole numbers)
    // and its mood (motive 3). 0 for a Sim that is gone.
    std::int16_t lifeStage(std::int16_t sim);
    std::array<int, 16> motives(std::int16_t sim);
    void setMotive(std::int16_t sim, std::size_t motive, int value);
    void setPersonData(std::int16_t sim, std::size_t field, std::int16_t value);
    int mood(std::int16_t sim);
    // A Sim's current wants and fears, and what a want is (null for an unknown one).
    const std::vector<ts2::swaf::Want>& wants(std::int16_t sim);
    const std::vector<ts2::swaf::Want>& fears(std::int16_t sim);
    ts2::swaf::Slots wantSlots(std::int16_t sim);
    // Whether a Sim waits for new wants and fears, and how many times each of its places was
    // satisfied on this lot (fears from 1000).
    bool wantsRefilling(std::int16_t sim);
    const std::map<std::size_t, std::uint32_t>& satisfiedWantPlaces(std::int16_t sim);
    const ts2::content::TuningCurve* influenceLevels() const { return sim_->world().influenceLevels(); }
    // Puts a hold on a Sim's want or fear (by its place in the list), or takes it off: the game's
    // right click. A held one keeps its place until fulfilled (want flags bit 0x01). Past the Sim's
    // hold limit the oldest hold comes off.
    void toggleHold(std::int16_t neighbor, std::size_t index, bool fear);
    void fulfilWant(std::int16_t neighbor, std::size_t index, bool fear);
    const ts2::content::WantDefinition* wantDefinition(std::uint32_t guid) const { return sim_->world().wantDefinition(guid); }
    // A neighbor's first and last name (its character's catalog strings, lines 0 and 2) and whether
    // she is female (person data 0x41 == 1). Nullopt for an unknown neighbor.
    struct NeighborName {
        std::string first, last;
        bool female = false;
    };
    std::optional<NeighborName> neighborName(std::int16_t id);
    // The parts of a Sim's name as the game shows it over the Sim and its portraits: its neighbor's
    // first and last name, or without a neighbor its character's first name alone. `title` is person
    // data 0xE6, a witch's title (0 for none).
    struct SimName {
        std::string first, last;
        std::int16_t title = 0;
    };
    SimName simName(std::int16_t sim);
    // A Sim's bio: as edited in Simology while playing, else its character file's (its catalog
    // strings' second entry). Empty for none.
    std::string bio(std::int16_t sim);
    // Changes whenever a first name is given while playing (see World::namesVersion).
    std::uint32_t namesVersion() const { return sim_->world().namesVersion(); }
    // An object's catalog name (its catalog strings' first line). Empty when unknown.
    std::string objectName(std::uint32_t guid);
    std::string objectDescription(std::uint32_t guid);
    // Line `line` of an object's catalog texts (0 its name, 1 its description) as shown for this very
    // object. An urnstone's or an apartment door's "%s" takes the Sim it is for, the name their full
    // name and the description their first name, and without that Sim both are line 2. `title` puts a
    // title (person data 0xE6) around a full name.
    std::string shownObjectText(std::uint32_t object, std::uint16_t line, const std::function<std::string(std::int16_t, const std::string&)>& title);
    bool knowsNeighbor(std::int16_t id) const { return sim_->world().neighbor(id) != nullptr; }
    const ts2::content::WantCategory* wantCategory(std::uint32_t id) const { return sim_->world().wantCategory(id); }
    // A Sim's person data (until the simulation next runs). Empty for a Sim that is gone.
    std::span<const std::int16_t> personData(std::int16_t sim);
    // A neighbor a Sim has a relationship with, as the relationships panel lists it.
    struct Relationship {
        std::int16_t neighbor = 0;
        std::int16_t daily = 0, flags = 0, lifetime = 0;  // relationship values 0, 1 and 2
        bool familyTie = false;                           // value 3 not 0
        bool coins = false;                               // value 9 bit 0
        std::int16_t species = 0, lifeStage = 0;          // the neighbor's person data 0xBA, 0x3A
        bool female = false, skip = false;                // person data 0x41 == 1, 0x44 bit 0
        bool household = false;                           // one of this lot's household
        bool onLot = false;                               // on this lot now
        // The panel lists first the Sim behind the selected Sim's running interaction's icon (0), then
        // behind its running nested interaction's (1), then Sims on the lot (2), then the rest (3).
        int rank = 3;
        int chemistry = 0, chemistryKey = 0;              // see ts2::sim::chemistryOf
    };
    // The neighbors a Sim holds relationships towards (itself left out), in neighbor id order. Empty
    // for a Sim that is gone or has no family.
    std::vector<Relationship> relationships(std::int16_t sim);
    // A memory as the Simology memories page shows it.
    struct Memory {
        std::uint32_t guid = 0;      // the memory object
        std::uint32_t subject = 0;   // the GUID of who or what it is about (0: nothing)
        bool good = true;
        std::string name;            // with the subject's name put in
        std::string description;     // the same
        std::string subjectFullName; // first and last name when the subject is a Sim, else empty
        std::int16_t subjectNeighbor = 0;  // the subject Sim's neighbor id (0: none)
        std::uint32_t pictureGroup = 0;  // the memory object's group (its picture is image 1 there)
    };
    // A Sim's memories, the last one in its inventory first. Empty for a Sim that is gone.
    std::vector<Memory> memories(std::int16_t sim);
    // `name` is the last one's own.
    struct InventoryObject {
        std::uint32_t guid = 0;
        int count = 0;
        std::string name;
    };
    using TitledName = std::function<std::string(std::int16_t, const std::string&)>;
    // The objects in a Sim's own inventory as the inventory panel lists them: tokens that are shown
    // (flag 1) and are neither memories (flag 2) nor marked for deletion (flag 4), one entry per
    // object type in the order each first appears. Each call reads at most one name from file, and the
    // others are catalog names until then.
    std::vector<InventoryObject> inventoryObjects(std::int16_t sim, const TitledName& title);
    // Value 0 of the token of `guid` in a Sim's own inventory. Nullopt when it has none.
    std::optional<std::int16_t> inventoryValue(std::int16_t sim, std::uint32_t guid);
    // All values of the token of `guid` in a Sim's own inventory. Empty when it has none.
    std::vector<std::int16_t> inventoryValues(std::int16_t sim, std::uint32_t guid);
    // Whether the Sim's own inventory holds a token of `guid`, found as Manage Inventory finds one
    // with no flags asked: not marked 0x04 and of category 0.
    bool hasInventoryToken(std::int16_t sim, std::uint32_t guid);
    // The values of every token of `guid` in a Sim's own inventory, in inventory order: singular
    // tokens, then counted ones unless `singularOnly`.
    std::vector<std::vector<std::int16_t>> inventoryTokenValues(std::int16_t sim, std::uint32_t guid, bool singularOnly = false);
    // A Sim's family friends as the job panel counts them: its family's, or its own mutual friends
    // without a family.
    std::int16_t familyFriends(std::int16_t sim);
    // A Sim's mutual friends (neighbor data field 5).
    std::int16_t mutualFriends(std::int16_t sim) { return sim_->world().mutualFriends(neighborId(sim)); }
    // The inventory panel's click on an object type of a Sim's own inventory: the object made from
    // the last shown token of `guid`, out of the world, for the hand. Its archive's objects when the
    // token names one, else a new object of the type. A token made into an object before, since the
    // panel last tidied up, gives that object again. None when nothing could be made.
    // `place` picks another of the shown tokens of `guid` than the last, from 0.
    std::optional<std::uint32_t> inventoryTake(std::int16_t sim, std::uint32_t guid, std::optional<std::size_t> place = std::nullopt);
    // The hand put down an object inventoryTake() made: its token is marked for deletion (flag 4).
    // Returns whether it was such an object.
    bool inventoryPlaced(std::uint32_t object);
    // Undo took such an object back: its token is shown again (flag 4 cleared, flag 1 set).
    void inventoryUnplaced(std::uint32_t object);
    void openCart(std::int16_t sim);
    ts2::sim::ShoppingCart& cart() { return cart_; }
    bool carriesPurchases(std::int16_t sim);
    // Whether a Sim may put `object` into its own inventory, with what its slots hold: none is a Sim,
    // and each passes its own "CT - Can Be Put In Personal Inventory" when it has one, then the global
    // "CT - Can Be Put In Personal Inventory Global Check", given the Sim's neighbor id.
    bool inventoryAccepts(std::int16_t sim, std::uint32_t object);
    // Puts `object`, which the hand let go of out of the world, into a Sim's own inventory. One made
    // from a token since the panel last tidied up gets that token back. Otherwise it gets a new
    // token (flag 1) naming a new archive of the Sim's character file, and it and what its slots hold
    // are kept aside until a save writes the archive. Returns whether it went in.
    bool inventoryPutIn(std::int16_t sim, std::uint32_t object);
    // An aspiration reward (OBJD field 0x28 bit 0x400) put down from the inventory panel costs the
    // Sim its value in reward points: person data 0xA1 drops by the value in tens, rounded down, and
    // stays within 0 to 32767. The value is the object's worth as a sale counts it. With `refund`, as
    // undo takes the reward back, the points are given back the same way. Returns whether `object` was
    // such a reward.
    bool spendRewardPoints(std::int16_t sim, std::uint32_t object, bool refund = false);
    // What an object sells for, as the game reckons it for selling and for reward points. None for
    // an object not on the lot.
    std::optional<int> saleValue(std::uint32_t object);
    // Whether an object is an aspiration reward (OBJD field 0x28 bit 0x400).
    bool isAspirationReward(std::uint32_t object);
    // The inventory panel tidies up as its list closes: tokens marked for deletion leave the
    // inventories, and objects that aren't in the world, made from tokens or put away, are deleted.
    void inventoryCommit();
    // Whether a Sim's own inventory has a counted token of `guid` (a career reward it has earned).
    bool hasCountedToken(std::int16_t sim, std::uint32_t guid);
    // A career reward of type `guid` put down uses up one of the Sim's counted tokens of it, and
    // `giveBack`, as undo takes the reward back, adds one again (kind 0, count 1).
    void useCareerReward(std::int16_t sim, std::uint32_t guid, bool giveBack);
    // A Sim's aspiration score (person data 0xA0). 0 for a Sim that is gone.
    std::int16_t aspirationScore(std::int16_t sim);
    // Whether the mouse can use an object or a Sim (the selected Sim itself too): one on which the
    // selected Sim's pie menu would offer something. The hover marks the object with whether `shift` is
    // held, and with testingCheatsEnabled on a marked object counts only its debug lines.
    bool hoverable(std::uint32_t object, bool shift = false);
    bool isSim(std::uint32_t object);
    // The object a click at a point of the scene on `object` picks, as the game does: for a
    // multi-tile object the part whose spot on its floor is nearest the point (the side of a double
    // bed clicked), for any other the object itself.
    std::uint32_t partAt(std::uint32_t object, const std::array<float, 3>& scenePoint, const ts2::scene::Scene& scene);
    // The selected Sim's pie menu on an object, clicked with `shift` held or not. With testingCheatsEnabled
    // on a Shift-click gives the debug lines alone. Empty when it offers nothing.
    std::vector<ts2::sim::PieChoice> pieMenu(std::uint32_t object, bool shift = false);
    // Build and Buy modes show the lot's plants in their summer look, whatever the season.
    void setSummerLooks(bool on) { summerLooks_ = on; }
    // `shop` is the business's build tools page being open (see saleStyle).
    void setSaleLooks(bool buyOrBuild, bool shop) {
        buyOrBuild_ = buyOrBuild;
        shopOpen_ = shop;
    }
    // The lot as it is built now.
    void setLot(std::shared_ptr<const ts2::content::Lot> lot) { lot_ = std::move(lot); }
    const ts2::content::Lot* lot() const { return lot_.get(); }
    void setTestingCheats(bool on) { sim_->world().testingCheats = on; }
    void setMoveObjects(bool on) { moveObjects_ = on; }
    void setPetActionCancel(bool on) { petActionCancel_ = on; }
    void setControlPets(bool on) { controlPets_ = on; }
    void setSlowMotion(std::int64_t stepMs) { pacer_.setMaxStep(stepMs); }
    bool moveObjects() const { return moveObjects_; }
    // What the lot's type keeps Buy and Build mode from changing, asked again as either opens.
    void setLimits(ts2::sim::BuildLimits limits) { limits_ = std::move(limits); }
    const ts2::sim::BuildLimits& limits() const { return limits_; }
    bool testingCheats() const { return sim_->world().testingCheats; }
    // Only when the relationship has that value already.
    void setRelationshipValue(std::int16_t sim, std::int16_t neighbor, std::size_t index, int value);
    // A click on empty floor or ground at a point of the scene, on a storey (1 = ground): the game
    // makes a destination object there for the selected Sim and opens its pie menu. Object 0 when
    // none is made.
    struct GroundMenu {
        std::uint32_t object = 0;
        std::vector<ts2::sim::PieChoice> choices;
    };
    GroundMenu groundPieMenu(const std::array<float, 3>& scenePoint, int storey);
    // Rugs, but not garden plots.
    bool showsFloorMenu(std::uint32_t object);
    // The queued interaction's id, 0 for one done at once or by another Sim, nothing when it couldn't be
    // taken.
    std::optional<std::uint32_t> choose(std::uint32_t object, const ts2::sim::PieChoice& choice);
    // An interaction as the queue shows it, and what its icon pictures: picture `index` of the
    // object type `guid` (0: its usual one) or, when `neighbor` is set, that Sim.
    struct QueuedAction {
        std::uint32_t id = 0;
        bool running = false, cancelled = false, nested = false;
        std::uint32_t guid = 0, index = 0;
        std::int16_t neighbor = 0;
        std::string name;  // its tooltip
    };
    // A Sim's interactions that have an icon: the one it runs and its sub-interaction, then those
    // waiting, in order.
    std::vector<QueuedAction> queue(std::int16_t sim);
    // Pets, roommates and visiting pals need the controlPets cheat.
    bool takesOrders();
    // Pets and Sims without the player's full control need the petActionCancel cheat.
    bool mayCancelActions(std::int16_t sim);
    // The player's click on a queue icon (see ts2::sim::Vm::cancelInteraction).
    bool cancelInteraction(std::int16_t sim, std::uint32_t id);
    // How far a Sim is through its life stage.
    ts2::content::AgeProgress ageProgress(std::int16_t sim);

    // The time the actors are posed at, in seconds on the simulation's clock: animations go on
    // smoothly between ticks, so this runs ahead of the last tick by the time since it.
    double seconds() const { return drawnMs() / 1000.0; }

    ts2::sim::LotSimulation& simulation() { return *sim_; }
    // Null while they are still being read.
    const ts2::scene::CatalogBins* catalogBins() const {
        const bool read = catalogBins_.valid() && catalogBins_.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        return read ? &catalogBins_.get() : nullptr;
    }

    // Where Buy mode's hand holds an object: a position in tiles (the simulation's x and y), its
    // storey (1 = ground) and its facing (object data 1).
    struct HandSpot {
        float x = 0, y = 0;
        int storey = 1;
        std::int16_t facing = 0;
        std::int16_t container = 0;  // the object whose container slot `slot` it is in, 0 on the floor
        std::int16_t slot = -1;
        float elevation = 0;  // over the floor
    };
    // Why the hand can't lift an object: the game's placement error code (0x26 it can't be moved,
    // 0x27 a part of it is in use, 0x39 a Sim is in its slots, 0x3A something in its slots is in use)
    // and the object the game's message points at. Code 0 refuses with no message.
    struct HandRefusal {
        int code = 0;
        std::uint32_t at = 0;
    };
    // Why the hand can't lift `object` (a multi-tile part counts as its lead), empty when it can.
    std::optional<HandRefusal> handRefusal(std::uint32_t object);
    bool handLiftable(std::uint32_t object) { return !handRefusal(object); }
    // Counts the object's other parts, and slots inside slots.
    bool simInSlots(std::uint32_t object);
    // Whether `object` belongs to the apartment building, where the lot is one or an apartment in one.
    bool partOfBuilding(std::uint32_t object);
    // Whether a spot is in the family's own rooms, where the lot is an apartment.
    bool inOwnRooms(const HandSpot& spot) const;
    // Whether an apartment or its building keeps the hand from putting `object` down at `spot`, which
    // has no message. A Sim lifted with the moveObjects cheat can go anywhere.
    bool limitsRefuse(std::uint32_t object, const HandSpot& spot);
    // The object the hand holds when `object` is clicked: the lead of a multi-tile object, which
    // brings its other parts along, else `object` itself.
    std::uint32_t handLead(std::uint32_t object);
    // Where `object` stands in the scene (its model's origin), if it is drawn.
    std::optional<std::array<float, 3>> handScenePoint(std::uint32_t object, const ts2::scene::Scene& scene) const;
    // Where `object` stands now, if on the lot.
    std::optional<HandSpot> handSpotOf(std::uint32_t object);
    // To the middle of the tile, to the nearest quarter of a tile on each axis, or not at all.
    enum class HandSnap { Tile, Quarter, None };
    HandSpot handSpotAt(const std::array<float, 3>& scenePoint, int storey, std::int16_t facing, HandSnap snap = HandSnap::Tile) const;
    // Not when OBJD field 0x22 is 1 or the object type is 8, 9 or 0x13. Rugs may, though
    // the original keeps them to whole tiles, but not pieces of a driveway, which have a rug's type.
    bool handQuarterTiles(std::uint32_t object);
    // Why `object` fails the game's placement test at `spot`, with all its parts, if it does. With
    // `fencesAllowed`, fences and half walls don't count in its wall rules. `firstOnly` stops at the first
    // reason found, which may not be the one the game shows.
    std::optional<ts2::sim::LotSimulation::PlaceRefusal> handPlaceRefusal(std::uint32_t object, const HandSpot& spot, bool fencesAllowed = false,
                                                                             bool firstOnly = false);
    std::optional<HandSpot> handFencePostSpot(std::uint32_t object, const HandSpot& at);
    // Fence lamps and the like, with object data 0x2A bit 0x2000.
    bool handStandsOnPosts(std::uint32_t object);
    bool handFits(std::uint32_t object, const HandSpot& spot, bool fencesAllowed = false) {
        return !handPlaceRefusal(object, spot, fencesAllowed, true);
    }
    // Whether the hand turns `object` to fit against walls: any of bits 0x5F of its data 0x0D is set,
    // and its category (data 0x3B) isn't 0x7D.
    bool handTurnsToWalls(std::uint32_t object);
    // Doors and windows have their own sound, and so do objects whose multi-tile master's OBJD field
    // 0x45 has bit 0x04.
    std::uint32_t handPutDownSound(std::uint32_t object);
    bool handHoldsDoorOrWindow(std::uint32_t object);
    // An object's object data 4 (the surfaces it may stand on) and 0x2A (its placement flags).
    std::array<std::uint16_t, 2> handPlacementFlags(std::uint32_t object);
    // A lot position (in tiles) at the floor of `storey`, in the scene.
    std::array<float, 3> scenePointAt(float x, float y, int storey, const ts2::scene::Scene& scene) const;
    // A scene point as a route position on the lot (x and y, see SimObject::x).
    std::array<float, 2> routePoint(const std::array<float, 3>& scenePoint) const;
    // The sides of the shaft round an elevator (see sim/elevator_shaft.hpp), or only those that go when
    // it does. Empty for anything else.
    std::vector<ts2::content::WallSegment> handShaftSides(std::uint32_t object, bool goingAway);
    // Links the lot's elevators anew, but not the one in the hand (`held`, 0 for none).
    void linkElevators(std::uint32_t held) {
        ts2::sim::linkElevators(sim_->world(), static_cast<std::int16_t>(held));
        elevatorMarkersStale_ = true;
    }
    // What the sledgehammer takes with `object`: every elevator above and below an elevator, else just
    // the object.
    std::vector<std::uint32_t> smashedWith(std::uint32_t object);
    // A placement error code, 0 when it can be deleted. This may run a check tree of the object.
    int deleteRefusal(std::uint32_t object);
    // The hand also needs bit 0x02 of data 0x6A set or bit 0x40 of data 0x2B clear, even with moveObjects.
    int handDeleteRefusal(std::uint32_t object);
    // Fireplace pieces, and unused objects of category (data 0x3B) 0x70 or 0x71, go even when they can't be
    // deleted.
    bool smashedAnyway(std::uint32_t object);
    // Category 0x7B loses only what is in its slots when it can't be deleted.
    bool staysWhenSmashed(std::uint32_t object);
    // One list for each part.
    std::vector<std::vector<std::uint32_t>> partContents(std::uint32_t object);
    std::optional<HandSpot> handPartSpot(std::uint32_t object, std::uint32_t guid);
    void handShareWall(std::uint32_t object, bool share);
    // The stair pieces the railing tool changes. None when a piece holds something in a slot, such as a Sim.
    struct RailingTarget {
        std::vector<std::uint32_t> pieces;
        int side = 0;
        bool typeTen = false;  // OBJD type 10
    };
    std::optional<RailingTarget> railingTarget(std::uint32_t object, const std::array<float, 2>& point);
    // Moves `object` to `spot`, with what sits in its slots.
    void handMove(std::uint32_t object, const HandSpot& spot);
    // Raises (`way` 1) or lowers (-1) an object with data 0x52 bit 0x200 by a tenth of a tile. 0 puts it back.
    // Its model stays between the floor and the ceiling.
    void handRaise(std::uint32_t object, int way);
    // Takes `object` out of the world, where the game keeps what the hand holds until a spot fits.
    void handLeaveLot(std::uint32_t object);
    // Runs the User Placement function (OBJf entry 11) of `object`, or of its lead for a part of a
    // multi-tile object. Connecting columns join their neighbours there.
    void handUserPlacement(std::uint32_t object);
    // Runs the User Pickup function (OBJf entry 12), as the hand takes `object` up or a new catalog
    // item comes into it, and the User Delete function (OBJf entry 50) before it is deleted. Each
    // runs in every piece of a multi-tile object. Connecting columns let their neighbours go there.
    void handUserPickup(std::uint32_t object);
    void handUserDelete(std::uint32_t object);
    // Leaves a Come And See where `object` was just bought, or its Deleted kind where `object` is about
    // to be sold from (see sim/come_and_see.hpp).
    void handComeAndSee(std::uint32_t object, const HandSpot& spot, bool sold);
    // Runs the Placement function (OBJf entry 9), and Room Changed after it when its portals' rooms
    // changed (see LotSimulation::runPlacement), as `object` comes to a spot or is turned, and the
    // Pickup function (OBJf entry 10) as it leaves one. Only a single-tile object runs them here. A
    // multi-tile object runs none as it leaves, and every part's Placement once it stands (see handPut).
    void handPlacement(std::uint32_t object);
    void handPickup(std::uint32_t object);
    // The game's way of taking `object` from its spot: Pickup, after Placement when it is `turned` to
    // its facing again first, as every put and a refused spot do.
    void handLeave(std::uint32_t object, bool turned);
    // The game's way of putting `object` at `spot`: it leaves where it was, comes to the spot and runs
    // Placement, then User Placement when it is a single-tile object.
    void handPut(std::uint32_t object, const HandSpot& spot);
    // Placement, then User Placement for a single-tile object, as the hand takes a new catalog item
    // and as an undone sale brings its object back.
    void handSettle(std::uint32_t object);
    // The container slot the hand puts `object` into on the tile of `spot`, as the game's carry tests
    // it before the floor: the first object on that tile with a container slot of a kind the object's
    // allowed heights (object data 4) include, free or holding it, that the slot test then takes (see
    // LotSimulation::takesInSlot). An object with bit 0x04 of its data 0x62 (a counter, a store
    // display) first runs its Slot Redirection, which may send the hand to another object's slots
    // and say which slot to start from. A multi-tile part with OBJD field 0x1F above 0 offers the
    // slots of the part whose field 0x1F is its negative. The slot and container last found go to the
    // next Slot Redirection, and handNextSlot moves the start on.
    std::optional<HandSpot> handSlotAt(std::uint32_t object, const HandSpot& spot);
    // The next slot search starts one slot further on. A search that finds no slot, or one of another
    // object than the last, starts from the first again.
    void handNextSlot();
    // Forgets the slot and container last found, as a new object comes into the hand.
    void handForgetSlot() { handSlotMemory_ = {}; }
    // Whether the hand also runs `object`'s User Placement before testing a spot and again after
    // putting it there: bit 0x200 of object data 0x28 on it, or on its lead.
    bool handUserPlacementWhileCarried(std::uint32_t object);
    // What the held object's panel tells of `object`: its catalog item's GUID (a multi-tile object's
    // master) and what selling it brings.
    struct HandSale {
        std::uint32_t guid = 0;
        std::int32_t value = 0;
    };
    std::optional<HandSale> handSale(std::uint32_t object);
    std::optional<std::uint32_t> eyedropGuid(std::uint32_t object);
    // The row of its model names an object shows now, when it isn't its type's own: an urnstone is a
    // gravestone outside and an urn inside. 0 for any other.
    std::uint32_t changedGraphic(std::uint32_t object);
    // A door, window or curtain's other version, diagonal or straight, when it has one.
    std::optional<std::uint32_t> otherVersion(std::uint32_t guid);
    // Whether catalog item `guid` is a door or a window (object type 8 or 9).
    bool isDoorOrWindow(std::uint32_t guid);
    // What it sold for, none when it isn't on the lot. Doesn't ask whether it may be deleted.
    std::optional<std::int32_t> handSell(std::uint32_t object);
    // Puts `object` aside as a sale does, so Buy mode's undo can bring it back, and adds
    // `fundsChange` to the funds (nothing in free build). False when it isn't on the lot.
    bool handKeep(std::uint32_t object, std::int32_t fundsChange);
    // Follows pond water that changed on these tiles (x and y in the lot's grids). What floats there
    // moves with the surface, and what is no longer over water leaves the lot for good, unpaid.
    void followWater(const ts2::scene::Scene& scene, const std::vector<std::array<std::int32_t, 2>>& tiles);
    // Brings back an object handKeep() put aside and adds `fundsChange` as handKeep() does. False
    // once the object is gone for good.
    bool handRestore(std::uint32_t object, std::int32_t fundsChange);
    // Whether `object` is on the lot, in the world or out of it, and not deleted.
    bool handHas(std::uint32_t object) {
        const auto* o = lotObject(object);
        return o != nullptr && !o->removed;
    }
    // A new object of type `guid` for Buy mode's hand, made out of the world and started as the game
    // starts a new object. A multi-tile master makes all its parts and gives their lead. None for a type
    // that isn't known.
    std::optional<std::uint32_t> handCreate(std::uint32_t guid);
    // Stretches a placed object's post, the joint "post_trans" a deck's support column has, up to the
    // floor of the storey above, as the game does when it puts the object down, from the next update.
    // Nothing for a model without one.
    void stretchPost(std::uint32_t object) { postsToStretch_.push_back(object); }
    // A piece of a staircase the stairs tool builds: the catalog item (a multi-tile master makes all its
    // parts), where it stands with its direction (object data 1), the height its step stands at, the
    // price it is worth (object data 0x29), whether it is a step of the run, and object data 0x0D when
    // the tool sets it.
    struct StairPiece {
        std::uint32_t guid = 0;
        float x = 0, y = 0;
        int storey = 1;
        std::int16_t direction = 0;
        float height = 0;
        std::int16_t price = 0;
        bool step = false;
        std::optional<std::int16_t> wallFlags;
    };
    // Makes a staircase piece and puts it where it fits, as the game's stairs tool adds each one. None,
    // with nothing made, when it can't be made or doesn't fit there.
    std::optional<std::uint32_t> addStairPiece(const StairPiece& piece);
    // Whether another object stands in the way of a piece of type `guid` at (x, y) on `storey`, by the
    // part of the placement test that compares it with what is round it. Each type is tested with one
    // object kept off the lot until dropStairTesters.
    bool stairPieceBlocked(std::uint32_t guid, float x, float y, int storey, std::int16_t direction);
    void dropStairTesters();
    // Models a Build tool shows on the lot (the stairs tool's target icons and preview), each by its
    // model name at a point of a storey's floor (in the lot's object axes), raised by `lift` and turned
    // as an object of that direction (object data 1) would be. Shown from the next frame.
    struct ToolMarker {
        std::string model;
        float x = 0, y = 0;
        int storey = 1;
        float lift = 0;
        std::int16_t direction = 0;
        bool alwaysShown = false;  // in views of lower storeys too
        bool fullWhite = false;    // with full white ambient light added (the game's WhiteAmbient draw style)
    };
    void setToolMarkers(std::vector<ToolMarker> markers) { toolMarkers_ = std::move(markers); }
    // Markers over every elevator on the lot while the hand holds one (`held`, 0 for nothing), of one kind
    // where it opens into a room and another where it doesn't. One not bought yet (`buying`) has none. As
    // in the game they change only when an elevator comes into the hand, is put down, undone or redone, so
    // a lifted one's old place keeps its marker.
    void showElevatorMarkers(std::uint32_t held, bool buying);
    // The see-through box the platform tool shows while dragging, in the lot's object axes: its base
    // from corner (x0, y0) along sides (ax, ay) and (bx, by), a rectangle or a diamond, standing from
    // height z0 to z1 in the lot's frame. In the game's colour for a box that can go (`placeable`) or
    // can't. Shown from the next frame.
    struct ToolBox {
        float x0 = 0, y0 = 0, ax = 1, ay = 0, bx = 0, by = 1, z0 = 0, z1 = 0;
        int storey = 1;  // the storey it stands on, for the views that hide storeys
        bool placeable = true;
    };
    void setToolBox(std::optional<ToolBox> box) { toolBox_ = box; }
    // A tile the platform tool lights in the game's tile shader tileShaderMayLevel (green) or
    // tileShaderMayNotLevel (red): at (x, y) in the lot's object axes, its corners' heights in the
    // lot's frame at (x, y), (x + 1, y), (x, y + 1) and (x + 1, y + 1).
    // A tile of bare ground follows the ground as it is drawn instead. Only the quarters in `quarters`
    // are lit, as bits in the floor grid's quarter order.
    struct ToolTile {
        float x = 0, y = 0;
        std::array<float, 4> heights{};
        bool bareGround = false;
        std::uint8_t quarters = 0x0F;
        bool refused = false;  // red even when the rest are green, as the level terrain tool shows a tile it can't level
    };
    // The tiles lit, on `storey`, green, or all red when not `placeable`. Shown from the next frame.
    void setToolTiles(std::vector<ToolTile> tiles, int storey, bool placeable) {
        toolTiles_ = std::move(tiles);
        toolTilesStorey_ = storey;
        toolTilesPlaceable_ = placeable;
        toolTilesChanged_ = true;
    }
    // Finishes a staircase as the game applies one: the steps linked down the run in order (object data
    // 0x51 and attribute 0 the step above, 0x50 and attribute 1 the one below, -1 at the ends, on every
    // part), then every piece given the first number the lot's staircase list has no entry for, and
    // that entry added.
    void finishStaircase(std::span<const std::uint32_t> pieces, std::span<const std::uint32_t> steps);
    // Run on an object's first model load: each Design tool subset with no chosen colour takes the
    // colour family of the material the model draws on it, whatever its material names list.
    void giveModelColours(ts2::sim::SimObject& part);
    // The first recolour `object` or another of its parts has, with the object group that files its picture.
    std::optional<std::pair<ts2::sim::ChosenRecolour, std::uint32_t>> handRecolourOf(std::uint32_t object);
    // Gives `object` and its other parts colour choices, each replacing any colour its subset had. The
    // save keeps them.
    void handRecolour(std::uint32_t object, std::span<const ts2::content::RecolourChoice> choices);
    // The models of `object` and its other parts, each with the object group that files its colour
    // pictures.
    std::vector<std::pair<std::string, std::uint32_t>> designModels(std::uint32_t object);
    // The subsets the Design tool recolours on the catalog item `guid` with these models, at most two,
    // each once (see Assets::designSubsets), and those of `object` and its other parts.
    std::vector<ts2::content::DesignSubset> designSubsetsOf(std::span<const std::string> models, std::uint32_t guid);
    std::vector<ts2::content::DesignSubset> designSubsets(std::uint32_t object);
    void orderUnsaved(std::uint32_t object, std::vector<ts2::content::RecolourChoice>& choices) const;
    std::vector<const ts2::content::RecolourMaterial*> unsavedOn(std::uint32_t object);
    // Not in the original game: the subsets that only recolours in Downloads make recolourable.
    const std::vector<ts2::content::DesignSubset>& downloadedSubsets(const std::string& model, std::uint32_t guid);
    std::vector<ts2::content::DesignSubset> plainSubsets(std::uint32_t object);
    bool recolourable(std::uint32_t object);
    std::vector<std::string> modelsOf(const ts2::sim::SimObject& object);
    std::vector<ts2::sim::World::LinkedGroup> followingGroups(std::span<const std::string> models, const std::string& subset, const std::string& material);
    std::vector<ts2::sim::World::LinkedGroup> linkedGroups(const ts2::sim::SimObject& object, const std::string& group);
    struct DrawnPart {
        std::uint32_t object = 0;
        std::size_t instance = 0;
        std::string model;
        std::vector<ts2::scenegraph::MaterialOverride> overrides;
    };
    std::vector<DrawnPart> drawnParts(std::uint32_t object, const ts2::scene::Scene& scene);
    std::vector<int> shownMaterials(const DrawnPart& part, ts2::scene::Scene& scene);
    int shownMaterial(const DrawnPart& part, const std::string& group, ts2::scene::Scene& scene);
    // The colour strips of `object` for the Design tool's dialog, each starting at the colour the
    // object has.
    std::vector<ts2::content::RecolourStrip> designStrips(std::uint32_t object);
    // Keeps the colours of `object` and its other parts for designRestore to put back after the Design
    // dialog tries others.
    void designKeep(std::uint32_t object);
    void designRestore();
    // Whether the Design tool can recolour `object`: one of its models has a recolourable subset.
    bool designable(std::uint32_t object);
    // In an apartment it must be in the family's rooms or be its front door.
    bool designAllowed(std::uint32_t object);
    // The object the Design tool, eyedropper or sledgehammer would take (0 for none), drawn in the
    // refused look in grey.
    void setDesignHovered(std::uint32_t object) { designHovered_ = object; }
    // Whether Buy mode's eyedropper, or its sledgehammer, takes `object` under the mouse.
    bool toolTakes(std::uint32_t object, bool sledgehammer);
    bool toolTakesByData(const ts2::sim::SimObject& object, bool sledgehammer);
    // The colours `object` has that its catalog item doesn't start with, which a copy the eyedropper
    // takes gets.
    std::vector<ts2::content::RecolourChoice> eyedropColours(std::uint32_t object);
    // Whether nothing is in `object`'s slots and it isn't in use.
    bool handEmptyAndFree(std::uint32_t object);
    // Deletes a new object the hand held without buying it.
    void handDrop(std::uint32_t object);
    // What buying an object of `object`'s type costs: its OBJD price, or its master's for a part of a
    // multi-tile object.
    std::int32_t handPrice(std::uint32_t object);
    // Buying at wholesale: what Buy and Build mode buy is stock, and goes for sale at price level
    // `level` (1 to 7) as it is put down. 0 buys for the home.
    void buyWholesale(int level) { wholesaleLevel_ = level; }
    bool buysWholesale() const { return wholesaleLevel_ != 0; }
    // What something of catalog price `price` costs now, at wholesale or not.
    std::int32_t catalogPrice(std::int32_t price);
    // What `object`'s type costs now.
    std::int32_t handPurchasePrice(std::uint32_t object) { return catalogPrice(handPrice(object)); }
    const ts2::sim::shop::Prices& shopPrices();
    // The lot's business's wholesale multiplier, 1 without a business.
    float wholesaleMultiplier();
    // What the For Sale tool tells about an object.
    struct SaleMark {
        enum class What { None, OutOfStock, Price, CantAfford, NotSellable, EmptyDisplay, Unmarked } what = What::None;
        ts2::sim::shop::Asked asked;  // for Price
    };
    // Whether `object` can be marked for sale.
    bool sellable(std::uint32_t object);
    // What resting the tool on `object` tells.
    SaleMark saleMark(std::uint32_t object);
    // Marks `object` for sale at price level `level`, or takes the mark off, as the tool's click does.
    // Unmarked when the mark went, and None when nothing changed and there is nothing to tell.
    SaleMark toggleForSale(std::uint32_t object, int level);
    // Writes what a new object costs at wholesale on it.
    void keepWholesaleCost(std::uint32_t object);
    // Puts an object just bought at wholesale up for sale, at no further cost.
    void stockWholesale(std::uint32_t object);
    // Whether the hand takes another of catalog item `guid` once one is bought (see the rule there).
    bool handRepeats(std::uint32_t object, std::uint32_t guid, bool always);
    // Whether `object` or another of its parts is a fireplace's mantle or hearth by its own code.
    bool handIsFireplace(std::uint32_t object);
    bool isMantleOrHearth(ts2::sim::SimObject& part);
    // A sim::FireplacePiece, 0 for another object.
    std::int16_t fireplacePiece(ts2::sim::SimObject& part);
    struct FireplaceLink {
        std::uint32_t below = 0, above = 0;
        ts2::sim::FireplacePiece kind = ts2::sim::FireplacePiece::None;
    };
    FireplaceLink fireplaceLink(std::uint32_t object);
    // A click on the piece right above a mantle takes the mantle. Else the lead of `object`.
    std::uint32_t firesideOf(std::uint32_t object);
    // The leads of all linked pieces, from the bottom up.
    std::vector<std::uint32_t> fireplaceChain(std::uint32_t object);
    // Skips pieces no longer on the lot.
    void linkFireplace(std::span<const std::uint32_t> chain);
    // Pieces of `chimney` may share the tile.
    bool chimneyTileFree(std::uint32_t piece, std::span<const std::uint32_t> chimney);
    std::optional<std::uint32_t> addChimneyPiece(std::uint32_t guid, const HandSpot& spot, float elevation);
    // The piece of a standing chimney right behind the mantle, 0 for none. Refused when it isn't behind
    // every part of the mantle, or has a mantle there already.
    struct StandingChimney {
        std::uint32_t piece = 0;
        bool refused = false;
    };
    StandingChimney chimneyBehind(std::uint32_t mantle);
    bool dormKeeps(const ts2::sim::SimObject& object);
    // Takes a purchase's `cost` from the funds, or nothing in free build.
    void handPay(std::int32_t cost) { changeFunds(-std::int64_t{cost}); }
    // Whether a family lives on the lot: a family has it as its home lot.
    bool hasFamily() const { return sim_->world().lotHousehold().has_value(); }
    bool familyHasMembers() const {
        const auto family = sim_->world().lotHousehold();
        return family && !sim_->world().familyMemberGuids(*family).empty();
    }
    // Free build: on a lot with no family and no selected Sim, Buy and Build mode cost nothing and
    // give nothing back, and the funds never change.
    bool freeBuild() { return !hasFamily() && selected() == 0; }
    // Whether Buy or Build mode can pay `cost`: it is nothing, within the funds, or free build.
    bool canPay(std::int64_t cost) { return cost <= 0 || freeBuild() || cost <= funds(); }
    // The facing (object data 1) of `object`, on the lot or not.
    std::int16_t handFacing(std::uint32_t object);
    // A step of (dx, dy) in the simulation's x and y as a direction in the scene.
    std::array<float, 3> sceneDirection(float dx, float dy) const;
    // Deletes the sold objects for good, except those in `held`, which the hand can still put back.
    void handFinishSales(std::span<const std::uint32_t> held);
    // Draws `object` as the hand does over a spot where it can't stand (0 for none): red and see-through.
    void setHandRefused(std::uint32_t object);
    // Shows the hand's footprint marker under `object` and each of its other parts (0 for none): the
    // game's objectPlacementIconGood model, or objectPlacementIconBad where the object can't stand.
    void setHandMarker(std::uint32_t object, bool good);

    // An object's model morphs with the weights they are drawn at in `pose`, in the order the game's
    // scene record lists them, for a save. None for an object not drawn skinned (its weights are as
    // the lot loaded them).
    std::optional<std::vector<ts2::cobject::NamedWeight>> drawnMorphs(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose,
                                                                      std::int16_t object);
    // Null while no clip moves the object's whole model (see followClips).
    const ts2::scene::Transform* placeBeforeClip(std::size_t instance) const {
        const auto base = clipBases_.find(instance);
        return base != clipBases_.end() ? &base->second : nullptr;
    }
    // Three quarters up the object's box, in its lead part's model.
    std::optional<std::array<float, 3>> lookBoxPoint(std::int16_t id);
    // The character files a save into neighborhood folder `hoodFolder` writes for the Sims born or
    // made this run. A made Sim's file holds the look it is drawn in, and with `laterAges` a face for
    // every age ahead.
    ts2::sim::NewCharacterFiles newCharacterFiles(const std::filesystem::path& hoodFolder, std::span<const std::uint8_t> installedPacks,
                                               bool laterAges = false) {
        auto made = ts2::sim::newCharacterFiles(*sim_, assets_, babyCatalog_.get(), hoodFolder, &outfitCatalog_.get(), [this](std::int16_t id) {
            const auto* neighbor = sim_->world().neighbor(id);
            return neighbor != nullptr && neighbor->madeAs ? madeLook(id, *neighbor->madeAs) : nullptr;
        }, laterAges, [this](std::int16_t id) {
            const auto pet = madePet(id);
            return pet ? &pet->parts.look : nullptr;
        }, [this](std::int16_t id) { return grownFile(id); }, std::nullopt, installedPacks);
        savedMaterials_.clear();
        return made;
    }
    void setNeighborhoodFolder(std::filesystem::path folder) { hoodFolder_ = std::move(folder); }
    ts2::scene::AnimationLibrary& animations() { return animations_; }

    // The lot objects the last update moved because a script did (scene instance, where it is drawn
    // now), for the renderer. Objects in a Sim's hand follow the Sim's pose instead.
    const std::vector<std::pair<std::size_t, ts2::scene::Transform>>& movedObjects() const { return moved_; }
    // Lets RayTrace see the lot as it is drawn: its scene, its Sims' poses and the instances shown
    // (all when empty). They must outlive this. Objects created or moved since the last update are
    // brought into the scene before each ray, as the game's are there at once.
    void traceIn(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const std::vector<std::uint8_t>& shown);

    // Tells of the effects clips have reached since the last call, as commands.
    void clipEffects(const ts2::scene::Scene& scene, const ts2::scene::ObjectEffects::PlaceOf& places,
                     const std::function<void(const ts2::sim::EffectCommand&)>& send);
    // Where an object's node, or a bone of it, is now, for its effects. An empty bone or "locator" is
    // the node. Effects hide on storeys above `highestLevelShown`.
    ts2::scene::ObjectEffects::Where effectPlace(const ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, std::int16_t object, const std::string& bone, int highestLevelShown);
    // Where the camera's eye is in the scene, for Sims that turn to face it.
    void setCamera(const std::array<float, 3>& eye) { cameraEye_ = eye; }
    void setObjectHiding(std::optional<int> storey) { hidingUnder_ = storey; }
    // How objects fade near the camera, none for a camera whose file doesn't ask for it.
    void setObjectFade(const std::optional<ts2::scene::objectfade::View>& view) { objectFade_ = view; }
    // The same for a view that changed after the scene was brought up to date, as a cutscene's camera
    // does. `pose` is the scene's as last posed.
    void fadeObjects(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const std::optional<ts2::scene::objectfade::View>& view);

    // Called after `update` each frame. True when the light sets got new numbers (see
    // Renderer::replaceLightSets).
    bool lightCutscene(ts2::scene::Scene& scene, const ts2::scene::ScenePose& pose, const ts2::scene::Transform& origin);
    bool endCutsceneLights(ts2::scene::Scene& scene);

    // The lot objects whose materials the last update changed (scene instance, its materials), for
    // the renderer. Materials new to the lot were added to its scene.
    const std::vector<std::pair<std::size_t, std::vector<int>>>& changedMaterials() const { return objectMaterials_.changed(); }
    // The materials scripts put on objects, TV stations' screens among them.
    ObjectMaterials& objectMaterials() { return objectMaterials_; }
    ts2::scene::Assets& assets() { return assets_; }

    // The lot instances the last update added or replaced for objects scripts created or removed, in
    // order, for the renderer (see Renderer::setInstance). Their meshes and materials are in the scene.
    const std::vector<std::size_t>& changedInstances() const { return changedInstances_; }
    // The dirt piles on the lot that go down into the ground (see ts2::scene::GroundHole), by object id.
    struct DirtPile {
        std::int16_t object = 0;
        int graphic = 0;  // object data 0, its size
        ts2::scene::Transform place;  // in the scene
        bool operator==(const DirtPile& o) const { return object == o.object && graphic == o.graphic && place.m == o.place.m; }
    };
    std::vector<DirtPile> dirtPiles(const ts2::scene::Scene& scene) const;
    // The scene's meshes whose shapes changed this frame, to be uploaded again (their instances are
    // among changedInstances).
    const std::vector<std::size_t>& changedMeshes() const { return changedMeshes_; }
    void showNewDetail() { meshesAtDetail_ = 0; }
    // Whether the last update hid or showed an instance, so what is shown must be worked out again.
    bool shownChanged() const { return shownChanged_; }
    // The lot instances the last update lit anew because they moved into other light or shade (see
    // Renderer::setLights).
    const std::vector<std::size_t>& relitInstances() const { return relit_; }
    // The lot instances whose shape colour the last update changed (see Renderer::setShapeColor).
    const std::vector<std::size_t>& shapeColored() const { return shapeColored_; }
    const std::vector<std::size_t>& fadedNearCamera() const { return fadedNearCamera_; }
    const std::vector<std::size_t>& shaded() const { return shaded_; }
    // The lot instances the last update took out of reflections or gave back (see Renderer::setNoReflection).
    const std::vector<std::size_t>& reflectionChanged() const { return reflectionChanged_; }
    void relightAll(ts2::scene::Scene& scene);

    // The hairs the appearance editor offers the Sim `simId` in its everyday outfit and own hair
    // colour, as the game's Sim builder lists them, with the Sim's age flag, gender (1 female, 2
    // male), species flag and hair colour, its age data and its hair in each outfit. No hairs when
    // the Sim has no character file.
    struct AppearanceHairs {
        std::uint32_t age = 0, gender = 0, species = 1;
        std::string tone;  // its age data's "haircolor", a hair tone GUID
        std::string skin;  // its "skincolor", a skin tone GUID
        std::vector<ts2::scenegraph::Link> hairs;
        ts2::scene::AgeData data;
        ts2::scene::HairSlots slots;
        std::filesystem::path characterFile;
        std::int16_t neighbor = 0;
        std::uint32_t family = 0;  // person data 0x3D
        std::uint32_t leftOutFlags = 1;  // parts with one of these flags aren't offered (1 the hidden ones)
    };
    AppearanceHairs appearanceHairs(std::int16_t simId);
    // The hairs offered a Sim like `sim` in hair colour `tone`, or with `custom` the Custom hairs of any colour.
    std::vector<ts2::scenegraph::Link> appearanceHairs(const AppearanceHairs& sim, const std::string& tone, bool custom,
                                                       std::uint32_t category = 0x1);
    // The clothing bins' parts in the game's order.
    const std::vector<const ts2::scene::CatalogPart*>& clothing();
    // Parts are 4 top, 8 body, 16 bottom.
    std::vector<ts2::scenegraph::Link> clothingPieces(const AppearanceHairs& sim, std::uint32_t part, std::uint32_t category);
    std::vector<ts2::scenegraph::Link> clothingPieces(const ts2::scene::BuyCollection& collection, const AppearanceHairs& sim, std::uint32_t part,
                                                      std::uint32_t category);
    std::vector<ts2::scene::SimTemplate> collectionTemplates(const ts2::scene::BuyCollection& collection, std::uint32_t age, std::uint32_t gender,
                                                             const std::string* skinTone);
    std::vector<ts2::scene::SimTemplate> headBinTemplates(std::uint32_t age, std::uint32_t gender, const std::string& skinTone);
    std::vector<ts2::scene::SimTemplate> simBinTemplates(std::uint32_t age, std::uint32_t gender);
    // `part` runs from 0 (face) to 5 (chin). Empty while the catalogs are still being read.
    std::vector<const ts2::scene::FaceSlider*> faceSliders(int part, std::uint32_t age, std::uint32_t gender);
    std::array<std::string, 2> faceSliderTips(int part, const ts2::scene::FaceSlider& slider);
    std::vector<const ts2::scene::CatalogPart*> facePresets(const std::string& list, std::uint32_t age, std::uint32_t gender);
    std::vector<ts2::scene::pet::SliderChoice> petSliders(std::uint32_t page, const ts2::scene::pet::Wearer& who, const ts2::sim::PetLook& look);
    std::vector<std::string> petBaseShapes(const ts2::scene::pet::Wearer& who);
    std::vector<const ts2::scene::pet::PetRecord*> petBodyOptions(const ts2::scene::pet::Wearer& who, std::uint32_t option);
    std::uint32_t petParts(const ts2::sim::PetLook& look);
    // `region` is brow, eyes, nose, mouth, jaw, or empty for the whole face.
    std::optional<ts2::scene::Actor> addPresetPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender, const std::string& family);
    std::optional<ts2::scene::PictureView> presetPictureView(std::uint32_t age, const std::string& region);
    // Null when it can't be made.
    std::shared_ptr<const ts2::faceshape::FaceShape> editedFace(const ts2::scene::EditedSim& sim, const std::vector<ts2::scene::FaceStep>& steps);
    // Make a Child's face on the base face of skin tone `skin`, each region from `father` or `mother`
    // as `picks` say. Null when it can't be made.
    std::shared_ptr<const ts2::faceshape::FaceShape> childFace(const ts2::scene::EditedSim& father, const ts2::scene::EditedSim& mother,
                                                               const std::vector<std::pair<std::string, bool>>& picks, const std::string& skin,
                                                               bool seamLimits);
    std::optional<ts2::scene::NewbornFaceVertices> editedFaceVertices(const ts2::scene::EditedSim& sim,
                                                                     const std::vector<ts2::scene::FaceStep>& steps, bool far);
    // Plastic surgery. The face shape the Sim wears, null when its character file has none. The face
    // `start` after `steps`, whole or only the drawn age's vertices, near or far, null when it can't be made.
    std::shared_ptr<const ts2::faceshape::FaceShape> wornFaceShape(const AppearanceHairs& sim);
    std::shared_ptr<const ts2::faceshape::FaceShape> reshapedFace(const AppearanceHairs& sim, const ts2::faceshape::FaceShape& start,
                                                                  const std::vector<ts2::scene::FaceStep>& steps);
    std::optional<ts2::scene::NewbornFaceVertices> reshapedFaceVertices(const AppearanceHairs& sim, const ts2::faceshape::FaceShape& start,
                                                                        const std::vector<ts2::scene::FaceStep>& steps, bool far);
    // Gives the Sim a face of this shape under the overlays it wears. With `everyAge` a save builds its
    // faces of the ages ahead anew too. False when it can't.
    bool wearReshapedFace(std::int16_t simId, std::shared_ptr<const ts2::faceshape::FaceShape> shape, bool everyAge);
    // Which of the appearance editor's tabs a Sim like `sim` is offered, in the dialog's tab order
    // (app::ChangeAppearanceDialog::Tab): a face overlay tab when the cosmetics bins hold one of its
    // kinds for the Sim, and jewelry when the family's wardrobe owns a piece.
    std::array<bool, 8> appearanceTabs(const AppearanceHairs& sim);
    // A face overlay row's choices (a family each, in the order shown) for a Sim like `sim` with hair
    // colour `hairTone`: the Sim builder's overlay search kept to overlays of `subtypes`, and of `bins`
    // when it names any, one choice per family where it first comes.
    struct AppearanceOverlay {
        std::string family;            // the family's GUID, as the catalog keeps it
        std::uint32_t product = 0xFFFF;
        std::optional<ts2::scenegraph::Link> icon;  // its first overlay's catalog icon, a UI image
        std::uint32_t subtype = 0, bin = 0;  // its first overlay's kind and bin
        bool mesh = false;                   // its first overlay is a mesh overlay (glasses, mesh beards)
        bool downloaded = false;             // not one of the game's, nor a mod's version of one
    };
    std::vector<AppearanceOverlay> appearanceOverlays(const AppearanceHairs& sim, const std::string& hairTone,
                                                      const std::vector<std::uint32_t>& subtypes, const std::vector<std::uint32_t>& bins);
    // The overlay families the Sim's everyday face wears (the face picked since the lot was saved, else
    // its character file's), as the catalog keeps GUIDs. Jewelry is left out.
    std::vector<std::string> appearanceWornOverlays(const AppearanceHairs& sim);
    std::string wornFaceTone(const AppearanceHairs& sim);
    // The jewelry of any of `bins` the Sim's household owns that fits it in an outfit category, one
    // piece a family where it first comes.
    struct AppearanceJewelry {
        AppearanceOverlay overlay;
        ts2::scenegraph::Link key;
    };
    std::vector<AppearanceJewelry> appearanceJewelry(const AppearanceHairs& sim, const std::vector<std::uint32_t>& bins, std::uint32_t category);
    // The same for a Sim being made, from all of the game's "EP6 - Non Vacation" collection.
    std::vector<AppearanceJewelry> madeSimJewelry(const AppearanceHairs& sim, const std::vector<std::uint32_t>& bins, std::uint32_t category);
    // The catalog bins with any jewelry for such a Sim.
    std::set<std::uint32_t> jewelryBins(const AppearanceHairs& sim);
    std::string overlayFamily(const ts2::scenegraph::Link& overlay);  // empty when the catalog lacks it
    void wearJewelry(ts2::scene::JewelryLists& lists, std::uint32_t outfits, std::uint32_t bin,
                     const std::optional<ts2::scenegraph::Link>& piece);
    // The bin of overlay family `family`'s first overlay for a Sim like `sim`, nullopt when the catalog
    // has none for it.
    std::optional<std::uint32_t> overlayBin(const AppearanceHairs& sim, const std::string& family);
    // A hair tone GUID.
    std::string facialHairTone(const AppearanceHairs& sim) const;
    // A hair's own colour (a hair tone GUID), empty when it has none or isn't in the catalog.
    std::string hairTone(const ts2::scenegraph::Link& hair);
    bool downloadedPart(const ts2::scenegraph::Link& part);
    // The package of Downloads that deleting a part, or a face overlay of this family, deletes. Empty for
    // the game's own, for a mod's version of one, and for sewn outfits, which all share one package.
    std::filesystem::path deletablePackage(const ts2::scenegraph::Link& part);
    std::filesystem::path deletableOverlay(const std::string& family);
    std::filesystem::path deletableSkin(const std::string& family);
    // Returns the parts dropped.
    std::vector<ts2::scene::CatalogPart> dropDownload(const std::filesystem::path& package);
    // The version of `hair` a Sim like `sim` wears in outfit `category` with hair colour `tone` (see
    // ts2::scene::outfitHair).
    std::optional<ts2::scenegraph::Link> outfitHair(const AppearanceHairs& sim, const ts2::scenegraph::Link& hair, std::uint32_t category,
                                                    const std::string& tone, bool customTones);
    // The appearance editor's OK on the hair page: the Sim takes the hair colour and its outfits the
    // slots' hairs (see ts2::scene::wearHairs), and it wears its outfit again at once.
    void wearAppearanceHairs(std::int16_t simId, const ts2::scene::HairSlots& slots, const std::string& tone);
    // The appearance editor's OK after a face change: the Sim's face is built anew from overlay
    // `families` (the face's list as picked) in hair tone `hairTone`, and it wears its outfit again at once.
    // The jewelry its outfits list goes on with them.
    void wearAppearanceFace(std::int16_t simId, const std::vector<std::string>& families, const std::string& hairTone);
    // Its face takes the new jewelry only when it is built anew with wearAppearanceFace.
    void wearAppearanceJewelry(std::int16_t simId, const ts2::scene::JewelryLists& lists);
    // Plan Outfit's rack for a Sim like `sim` planning outfit category `category`: its household's
    // wardrobe pieces it may wear there (see ts2::scene::outfitRack).
    ts2::scene::OutfitRack outfitRack(const AppearanceHairs& sim, std::uint32_t category);
    // The rack of Suggest an Outfit: the catalog's clothes for a Sim like `sim` in that category, but
    // for the top, bottom and body it wears there. "Try On" has those too (`withWorn`).
    ts2::scene::OutfitRack shopRack(const AppearanceHairs& sim, std::uint32_t category, bool withWorn = false);
    // Buy Clothing's rack for an age and gender: the catalog's clothes in that category. The first ones
    // of `starting` are what the figure has on before anything is picked.
    struct ShopClothes {
        ts2::scene::OutfitRack rack;
        std::vector<ts2::scenegraph::Link> starting;
    };
    ShopClothes shopClothes(std::uint32_t age, std::uint32_t gender, std::uint32_t species, std::uint32_t category);
    // Whether each top and bottom of `cart` has something in the cart or the family's wardrobe to go
    // with in the category.
    bool cartMakesOutfits(std::uint32_t family, std::uint32_t category, const std::vector<ts2::scenegraph::Link>& cart);
    // The hair of `sim` for another age or gender, as it wears it in outfit `category`. Nullopt when
    // the hair has none for them.
    std::optional<ts2::scenegraph::Link> shopViewHair(const AppearanceHairs& sim, std::uint32_t age, std::uint32_t gender, std::uint32_t category);
    // All a jewelry counter sells: the jewelry of the game's "EP6 - Non Vacation" collection, and in a
    // vacation neighborhood of its own collection too. `neighborhoodType` is global 0x36.
    struct ShopJewelry {
        ts2::scenegraph::Link piece;
        std::uint32_t age = 0, gender = 0, bin = 0;
        std::string family;
    };
    std::vector<ShopJewelry> shopJewelry(std::int16_t neighborhoodType);
    // Every pet collar a rack sells, in the catalog's order. Those a gift code still locks are among them.
    struct ShopCollar {
        ts2::scenegraph::Link piece;
        std::uint32_t species = 0;  // flags
        std::string family;         // as 32 hex digits
    };
    std::vector<ShopCollar> shopCollars();
    // What Buy Jewelry's figure of an age and gender wears in outfit `category`: the buyer's own clothes
    // when they are the buyer's, else the first starting outfit of the catalog.
    std::vector<ts2::scenegraph::Link> shopViewOutfit(const AppearanceHairs& buyer, std::uint32_t age, std::uint32_t gender, std::uint32_t category);
    // A clothing piece's part flags (4 top, 8 body, 0x10 bottom), 0 when the catalog hasn't it.
    std::uint32_t pieceParts(const ts2::scenegraph::Link& piece);
    // Plan Outfit's OK: the Sim's lists of outfit `category` become `planned` (see
    // ts2::scene::wearPlannedOutfit) and are saved with its look. It is drawn in them at its next outfit
    // change, as the dresser script's spin makes. False when nothing changed.
    bool wearPlannedOutfit(std::int16_t simId, std::uint32_t category, const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned);
    // "Try On" at a clothing rack: the try-on outfit (category 0x400) becomes the one the Sim wears in
    // `category` with the picked `pieces` in place of its clothes. The rack's script then dresses the Sim in it.
    void wearTryOnOutfit(std::int16_t simId, std::uint32_t category, const std::vector<ts2::scenegraph::Link>& pieces);
    // A Sim that aged or had its look changed in the appearance editor this run: its character file,
    // its look as it is now and, after a makeup change, its face as picked and its GUID (which a
    // new face material's name counts on from), for a save to write.
    struct ChangedLook {
        std::int16_t neighbor = 0;
        std::filesystem::path file;
        ts2::sim::OutfitLook look;
        std::optional<ts2::sim::FaceOverlays> face;
        // Plastic surgery's face, saved in place of `face`.
        std::optional<ts2::sim::MadeLookParts> reshaped;
        // The face lists as they are once the face is written, which names its mesh overlays as parts.
        std::map<std::uint32_t, std::vector<ts2::dbpf::ResourceKey>> faceLists;
        std::uint32_t guid = 0;
    };
    std::vector<ChangedLook> changedLooks();
    std::vector<std::uint8_t> withNewFace(std::span<const std::uint8_t> characterFile, const ChangedLook& changed,
                                          const std::set<std::uint64_t>& takenMaterials);
    std::vector<std::uint8_t> reshapedCharacterFile(std::span<const std::uint8_t> characterFile, const ts2::sim::MadeLookParts& parts) {
        return ts2::sim::reshapedCharacterFile(assets_, outfitCatalog_.get(), characterFile, parts);
    }
    // Puts the Sim a hair's picture is drawn on (see hairPictureLook) into `scene`, standing at the
    // origin in its picture pose, out of the lot's actors. Its instances are new or reused ones that
    // drew nothing. Nullopt when it can't be built. Take it out again with removePictureSim.
    std::optional<ts2::scene::Actor> addHairPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                       const ts2::scenegraph::Link& hair);
    // The same for a face overlay's picture: the picture Sim without hair, its face wearing overlay
    // family `family` in hair tone `hairTone`.
    std::optional<ts2::scene::Actor> addOverlayPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                          const std::string& family, const std::string& hairTone);
    // The same for a pet collar's picture, with the view and pose it is drawn in.
    struct CollarPicturePet {
        ts2::scene::Actor actor;
        ts2::scene::PictureView view;
        std::string pose;
    };
    std::optional<CollarPicturePet> addCollarPicturePet(ts2::scene::Scene& scene, const ts2::scenegraph::Link& collar);
    // A whole pet standing in `look`.
    std::optional<CollarPicturePet> addPetLookSim(ts2::scene::Scene& scene, const ts2::sim::PetLook& look, const std::string& shot = "entiresim");
    std::optional<CollarPicturePet> addPetOptionSim(ts2::scene::Scene& scene, std::uint32_t species, const std::string& family, std::uint32_t option);
    std::optional<CollarPicturePet> addPetShapeSim(ts2::scene::Scene& scene, std::uint32_t species, const std::string& family, const std::string& region);
    std::optional<ts2::sim::PetLook> petLook(std::int16_t neighbor);
    // Gives a pet a new look: its body on the lot, its genes and, once the lot is saved, its character
    // file. False when it can't be made.
    bool changePetLook(std::int16_t neighbor, const ts2::sim::PetLook& look);
    const std::vector<std::uint8_t>* changedCharacter(std::int16_t neighbor) const;
    bool hasLookInMemory(std::int16_t neighbor) const { return changedFiles_.contains(neighbor); }
    void characterSaved(std::int16_t neighbor, const std::vector<std::uint8_t>& written);
    // The catalog's coat colours (subtype 10), markings (12) and collars (5, those the household owns) for a pet.
    struct PetOverlay {
        const ts2::scene::CatalogPart* part = nullptr;
        std::optional<ts2::scenegraph::Link> icon;
        std::uint32_t parts = 0;
    };
    std::vector<PetOverlay> petOverlays(const ts2::scene::pet::Wearer& pet, std::optional<std::uint32_t> household, const std::vector<std::uint32_t>& subtypes,
                                        const std::vector<std::uint32_t>& bins);
    std::string petOverlayName(const std::string& family);
    const ts2::scene::CatalogPart* petOverlayOf(const std::string& family);
    // The name a collar's or marking's picture has in the game's picture cache, empty for one the catalog lacks.
    std::string petOverlayPictureName(const ts2::scenegraph::Link& overlay);
    // Puts the model of object type `guid` (its list 0x85 entry `named`, else its own) into `scene`
    // at the origin without shadows, for its catalog picture. Nullopt when it has no model or the
    // light rig can't be read. Take it out with removeObjectPicture.
    struct ObjectPicture {
        std::vector<std::size_t> instances;
        ts2::scene::PictureView view;
        ts2::scene::PortraitShot posed;  // the joints and shapes of the instances that have any
    };
    std::optional<ObjectPicture> addObjectPicture(ts2::scene::Scene& scene, std::uint32_t guid, std::uint32_t named = 0);
    // Puts a photo booth's backdrop into `scene` at the origin. Nullopt when it can't be built. Take
    // it out with removeObjectPicture.
    std::optional<ObjectPicture> addPhotoBackdrop(ts2::scene::Scene& scene);
    // The same for model `model` with material overrides `overrides`, as a colour choice's picture is drawn.
    std::optional<ObjectPicture> addModelPicture(ts2::scene::Scene& scene, const std::string& model,
                                                 const std::vector<ts2::scenegraph::MaterialOverride>& overrides);
    // The same for what archive `archive` of neighbor `owner`'s inventory holds (0 for the
    // neighborhood's), each object where it sits in the first: a dish with its food as it was put away.
    std::optional<ObjectPicture> addStoredPicture(ts2::scene::Scene& scene, std::uint32_t archive, std::int16_t owner);
    // The same for an awning, shown as two tiles of its end piece `cap` back to back.
    std::optional<ObjectPicture> addAwningPicture(ts2::scene::Scene& scene, const std::string& cap);
    // For a dormer's catalog picture.
    std::optional<ObjectPicture> addDormerPicture(ts2::scene::Scene& scene, const std::string& name);
    // The same for the foundation, deck or stage kind with catalog key `key`, shown as one tile of it
    // with the post a raised deck stands on.
    std::optional<ObjectPicture> addPlatformPicture(ts2::scene::Scene& scene, std::int32_t key);
    // The model name of object type `guid`: its list 0x85 entry `named`, or its default model's.
    std::optional<std::string> objectModelName(std::uint32_t guid, std::uint32_t named = 0) const;
    void removeObjectPicture(ts2::scene::Scene& scene, const ObjectPicture& picture) {
        for (const std::size_t instance : picture.instances) {
            freeSimInstance(scene, instance);
        }
    }
    // Puts the Sim the appearance editor's Sim view shows into `scene`: a copy of the Sim `sim` with
    // the look picked, standing at the origin in its Sim view pose, out of the lot's actors. Nullopt
    // when it can't be built. Take it out again with removePictureSim.
    std::optional<ts2::scene::Actor> addSimViewSim(ts2::scene::Scene& scene, const AppearanceHairs& sim,
                                                   const ts2::scene::AppearanceLook& picked);
    // A copy of the Sim's hair and face (a pet's head parts) as drawn now, out of the lot's actors,
    // sharing its meshes, with the objects it wears on its head (see wornOnHead). `wornJoints` gets the
    // joints of those that have any, as posed now. Nullopt when the Sim isn't drawn. Take it out with
    // removePictureSim.
    std::optional<ts2::scene::Actor> addPieHeadSim(ts2::scene::Scene& scene, std::int16_t simId, ts2::scene::PoseJoints& wornJoints);
    // The same of the whole Sim in what it wears now, standing at `place`, without what it holds.
    std::optional<ts2::scene::Actor> addPhotoSim(ts2::scene::Scene& scene, std::int16_t simId, const ts2::scene::Transform& place);
    // Puts the Sim Plan Outfit's Sim view shows into `scene`: a copy of the Sim `sim` wearing the
    // outfit `planned` (by part, see ts2::scene::plannedOutfit), standing at the origin in its Sim
    // view pose, out of the lot's actors. Nullopt when it can't be built. Take it out again with
    // removePictureSim.
    std::optional<ts2::scene::Actor> addPlanOutfitSim(ts2::scene::Scene& scene, const AppearanceHairs& sim,
                                                      const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned);
    // The same for a clothing piece's picture: the picture mannequin of `age` and `gender` wearing
    // `piece` (see ts2::scene::clothingPictureLook), in the piece's picture pose.
    std::optional<ts2::scene::Actor> addClothingPictureSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                           const ts2::scenegraph::Link& piece);
    // The same for the figure of Buy Clothing and Buy Jewelry (see ts2::scene::shopViewLook), with the
    // jewelry `families` on.
    std::optional<ts2::scene::Actor> addShopViewSim(ts2::scene::Scene& scene, std::uint32_t age, std::uint32_t gender,
                                                    const std::vector<ts2::scenegraph::Link>& pieces,
                                                    const std::optional<ts2::scenegraph::Link>& hair, const std::vector<std::string>& families = {});
    std::optional<ts2::scene::Actor> addHeadPictureSim(ts2::scene::Scene& scene, std::uint32_t age, const ts2::scene::MadeLook& look);
    // The view a clothing piece's picture is drawn with, and the name the game's picture cache files
    // it under for a Sim of `age` and `gender` (empty when the piece isn't in the catalog).
    std::optional<ts2::scene::PictureView> clothingPictureView(std::uint32_t age, const ts2::scenegraph::Link& piece);
    std::string clothingPictureName(std::uint32_t age, std::uint32_t gender, const ts2::scenegraph::Link& piece);
    // The age and gender flags of the mannequin a shop shows a piece on: the first of those it is for,
    // young adults before adults. Nullopt for a piece not in the catalog.
    std::optional<std::pair<std::uint32_t, std::uint32_t>> shopPictureSim(const ts2::scenegraph::Link& piece);
    // The pack the piece came with (see ts2::scene::CatalogPart), 0xFFFF for none.
    std::uint32_t pieceProduct(const ts2::scenegraph::Link& piece);
    std::uint32_t pieceMark(const ts2::scenegraph::Link& piece);
    // A copy of the Sim `simId` in its everyday outfit, standing at the origin out of the lot's
    // actors, while it wears another outfit (its pajamas, a towel), as the game's portraits always
    // show the everyday one. Nullopt when it wears that already (unless `fromData`, for an outfit
    // planned but not worn yet) or the copy can't be built. Take it out again with removePictureSim.
    std::optional<ts2::scene::Actor> addEverydaySim(ts2::scene::Scene& scene, std::int16_t simId, bool fromData = false);
    // Whether an outfit asked for the Sim is still being made, so the Sim isn't drawn in it yet.
    bool redressing(std::int16_t simId) const { return latestOutfit_.contains(simId); }
    // Sews clothes of a player's own design and keeps the outfit in Downloads, where the game looks for
    // it too. Nothing when it can't be read or written.
    std::optional<ts2::scenegraph::Link> sewClothes(const ts2::sim::SewnClothes& clothes);
    // False when it can't be read or written.
    bool registerBreed(std::int16_t pet, const std::string& name, const std::string& creator);
    // Whether this human was made in play and has no character file until the save.
    bool isMadeHuman(std::int16_t neighbor) const;
    // What the neighbor brings into a household's wardrobe, see World::setNeighborOutfits.
    std::vector<ts2::scenegraph::Link> neighborOutfits(std::int16_t neighbor);
    // Whether this Sim's look is in the game's object files, as the genie's and the Grim Reaper's.
    bool looksFromObject(const ts2::sim::SimObject& sim) const;
    // A copy of neighbor `neighbor` in its everyday outfit, built from its character file at `place`
    // out of the lot's actors, for the family picture or a portrait. It needs no Sim on the lot.
    // Nullopt when it can't be built. Take it out again with removePictureSim.
    std::optional<ts2::scene::Actor> addFamilyPictureSim(ts2::scene::Scene& scene, std::int16_t neighbor, const ts2::scene::Transform& place);
    // How the lot's household stands in its family picture, nullopt without a household.
    std::optional<ts2::sim::FamilyPicture> familyPicture() const;
    // Frees a picture Sim's instances, which join changedInstances.
    void removePictureSim(ts2::scene::Scene& scene, const ts2::scene::Actor& actor);
    // The camera and lights of a hair's picture for a Sim of this age flag. Nullopt when the game's
    // files can't give them.
    std::optional<ts2::scene::PictureView> hairPictureView(std::uint32_t age);
    // The same for a face overlay's picture (see ts2::scene::overlayPictureShot).
    std::optional<ts2::scene::PictureView> overlayPictureView(std::uint32_t age, const std::string& shot);
    std::optional<ts2::scene::PictureView> wholeSimPictureView(std::uint32_t age);
    // The name the game files that picture under in its cache (see ts2::scene::overlayPictureName).
    std::string overlayPictureName(std::uint32_t age, std::uint32_t gender, const std::string& family, const std::string& hairTone);
    // The family picture's stage seen from camera `camera`. Nullopt when the game's files can't give it.
    std::optional<ts2::scene::FamilyPictureStage> familyPictureStage(const std::string& camera);
    std::optional<ts2::scene::FamilyPictureStage> photoBoothStage() { return ts2::scene::photoBoothStage(assets_); }

    std::vector<std::size_t> plumbobInstances(const ts2::scene::Scene& scene) const;

private:
    // Adds `change` to the funds for something bought or sold back, unless in free build.
    void changeFunds(std::int64_t change) {
        if (!freeBuild()) {
            ts2::sim::spendFunds(&sim_->world(), sim_->globals(), ts2::sim::kBuildingCategory, -change);
        }
    }
    // The clock's time the actors are posed at, in milliseconds (see seconds).
    double drawnMs() const { return sim_->world().clockMs() + leadMs_; }
    // The lot object of a scene object id, null for none.
    ts2::sim::SimObject* lotObject(std::uint32_t id);
    // A Sim's own inventory, null for a Sim that is gone or has none.
    const ts2::sim::Inventory* ownInventory(std::int16_t sim);
    // Poses one Sim's actor for this frame: what it plays, where it stands and its lights.
    void poseSim(ts2::scene::Actor& actor, const ts2::sim::SimObject& object, ts2::scene::Scene& scene);
    void placeObjects(ts2::scene::Scene& scene);
    // One pass of placeObjects: the objects that moved since the last frame (on the first pass) and those
    // in `movedContainers`, placed in the pass before. `placedNow` gets the ones it places.
    void placeObjectsOnce(ts2::scene::Scene& scene, const std::set<std::uint32_t>& movedContainers, bool firstPass,
                          std::set<std::uint32_t>& placedNow);
    // Cuts and closes the holes that objects in slots make, such as a sink's in a counter's top.
    void cutHoles(ts2::scene::Scene& scene);
    void cutHole(const ts2::scene::Scene& scene, std::int16_t container, const std::string& group, const std::string& mask);
    // What a model's resource node says about holes: the mask it cuts what it stands in with, and the
    // mesh group that others cut in it. Either may be empty.
    struct HoleNames {
        std::string mask, group;
    };
    const HoleNames& holeNames(const std::string& model);
    void hideModels(ts2::scene::Scene& scene);
    bool waitsBelow(const ts2::sim::SimObject& object);
    void followClips(ts2::scene::Scene& scene);
    void animateObjects(ts2::scene::Scene& scene);
    void hangInAnimated(ts2::scene::Scene& scene);
    void moveWithHolders(ts2::scene::Scene& scene);
    bool carriedBySim(const ts2::sim::SimObject& object) const;
    void shadeHeld(ts2::scene::Scene& scene);
    void shapeColors(ts2::scene::Scene& scene);
    float simNearFade(const ts2::scene::Scene& scene, std::int16_t sim) const;
    bool goneBeforeCamera(const ts2::scene::Scene& scene, const ts2::sim::SimObject& sim) const;
    void fadeSims(ts2::scene::Scene& scene);
    // The alpha the camera's nearness gives an object, 1 when it doesn't fade.
    float nearFade(const ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed, const ts2::sim::SimObject& object) const;
    void leaveOutOfReflections(ts2::scene::Scene& scene);
    void layWallShadows(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot);
    void shadePlaced(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, std::int16_t direction);
    void layObjectShadows(ts2::scene::Scene& scene);
    void shadeChanged(ts2::scene::Scene& scene);
    void relayRug(ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed, const ts2::sim::SimObject& object,
                  const ts2::scene::Transform& inLot);
    void lookHeads(ts2::scene::Scene& scene, double nowMs);
    // What a Sim's current look aims at on the lot, worked out where the simulation may be read.
    struct LookAim {
        int request = 0;  // the look it is for, 0 for none
        std::int16_t object = 0;  // the object looked at, the lead part for a multi-tile object
        bool objectSlot = false;  // an object's targeting or routing slot, placed by `local`
        bool slotFound = false;
        std::optional<ts2::scene::Transform> local;  // none when the object has no such slot or bone
        // A slot at a bone: the object's model, its rig and the bone's joint, placed as drawn.
        std::string model, joint;
        std::shared_ptr<const ts2::scene::Rig> rig;
        int node = -1;
    };
    LookAim lookAim(const ts2::sim::LookTarget& target, const ts2::scene::Scene& scene);
    LookAim lookAim(const ts2::sim::SimObject& sim, const ts2::scene::Scene& scene);
    std::optional<std::array<float, 3>> lookPoint(const ts2::sim::LookTarget& target, const LookAim& aim, double nowMs);
    struct PosedSim {
        const ts2::scene::Actor* actor;
        const std::vector<ts2::scene::Transform>* nodes;  // its rig's, as last posed
    };
    std::optional<PosedSim> posedSim(std::int16_t sim, const ts2::scene::Scene& scene) const;
    std::optional<bool> lookReaches(const ts2::sim::SimObject& sim, const ts2::sim::LookTarget& target, const ts2::scene::Scene& scene);
    // `kind` is 1 for targeting slots, 2 for routing slots.
    void aimAtSlot(LookAim& aim, const ts2::sim::SimObject& object, int kind, std::size_t slot, const ts2::scene::Scene& scene);
    bool slopedOffGround(const ts2::scene::Scene& scene, const ts2::scene::SceneRays::Hit& hit) const;
    ts2::scene::SceneRays::Point rayPoint(const ts2::sim::RayPoint& point, const ts2::scene::Scene& scene);
    std::optional<ts2::scene::Transform> drawnJoint(const LookAim& aim, double nowMs);
    std::optional<ts2::scene::Transform> partSlot(std::int16_t part, std::size_t slot, const ts2::scene::Scene& scene);
    std::optional<ts2::scene::Transform> slotPlace(const ts2::scene::PlacedObject& placed, std::size_t slot, const ts2::scene::Scene& scene,
                                                   const ts2::scene::Transform* drawnBase = nullptr);
    std::optional<ts2::scene::Transform> simSlotPlace(std::int16_t sim, std::size_t slot, const ts2::scene::Scene& scene) const;
    std::optional<ts2::sim::World::SlotBonePlace> slotBonePlace(const ts2::sim::SimObject& container, std::int16_t slot, ts2::scene::Scene& scene);
    float platformTurn(const ts2::sim::SimObject& object);
    const ts2::scene::Transform& standingPlace(const ts2::scene::PlacedObject& placed, const ts2::scene::Scene& scene) const;
    void removeGoneSims(ts2::scene::Scene& scene);
    void addCreatedObjects(ts2::scene::Scene& scene);
    // Puts a Sim created during play into the scene. False when it has no look to draw.
    bool addCreatedSim(ts2::scene::Scene& scene, const ts2::sim::SimObject& sim);
    const ts2::scene::MadeLook* madeLook(std::int16_t neighbor, const ts2::sim::SavedNeighbor::MadeAs& as);
    // The pet made this run as `neighbor`, its look drawn once and kept. Null for any other neighbor,
    // one with a character file, and a pet no look is found for.
    std::shared_ptr<const SimLoader::MadePet> madePet(std::int16_t neighbor);
    SimLoader::MadePet madePetWith(std::int16_t neighbor, const ts2::sim::SavedNeighbor& saved, ts2::sim::PetLook look) const;
    // Has the loader build `neighbor` when it is a pet made this run.
    void loadMadePet(std::int16_t neighbor);
    // Puts a Sim the loader built into the scene, with what it brought of meshes, materials and textures.
    bool addLoadedSim(ts2::scene::Scene& scene, const ts2::sim::SimObject& sim, SimLoader::Built built);
    // Whether a new Sim waits for the loader still, to be drawn once built.
    bool simLoading(const ts2::sim::SimObject& sim) const;
    void wearChangedOutfits(ts2::scene::Scene& scene);
    // Puts on a Sim an outfit the worker made, when it is still the one the Sim wears next.
    void wearDressed(ts2::scene::Scene& scene, ObjectMaterials::DressedSim& dressed);
    bool keepPreparedSim(ts2::scene::Scene& scene, ObjectMaterials::DressedSim& dressed);
    // Outfits asked of the worker so far, and each Sim's latest one not yet worn.
    std::uint64_t outfitsAsked_ = 0;
    std::map<std::int16_t, std::uint64_t> latestOutfit_;
    std::map<std::int16_t, float> stretchedFrom_;  // the stretch a Sim's rig had before the stretchSkeleton cheat
    // Applies the special outfit looks scripts put on or took off (Generic Sims Call 0x4E), as the
    // game does: each fitting part of the collection joins or leaves the age data lists of its outfit
    // categories (taking off removes one copy), each face overlay joins or leaves the face, and the
    // Sim wears its outfit again. A toggle waits while the catalogs load.
    void wearLookToggles(ts2::scene::Scene& scene);
    void toggleVampireParts(const std::function<void(const std::function<void(ts2::scene::AgeData&)>&)>& editLists,
                            const ts2::scene::SpecialOutfitSim& who, bool on);
    // Puts what shoppers bought into their age data before their scripts' outfit changes draw it.
    void wearBoughtClothes(const ts2::scene::Scene& scene);
    // Changes a Sim's age data, saved with its look. The Sim is drawn with it only when its script
    // changes outfit, as the dresser's spin does. False when `change` changed nothing.
    bool changeAgeData(const ts2::sim::SimObject& sim, const std::function<bool(ts2::scene::AgeData&)>& change);
    // Applies the hair overrides scripts gave or took off (Generic Sims Calls 0x2E and 0x2F), as the
    // game does: of the catalog's hairs fitting the Sim's age, gender, species and tones, the last of
    // the override's family for each outfit category becomes that category's override. Taking it off
    // empties them all. The Sim then wears its outfit again. An override waits while the catalog loads.
    void wearHairOverrides(ts2::scene::Scene& scene);
    // Applies the face overrides scripts put on or took off (Generic Sims Call 0x35) to a human's
    // everyday face, as the game's face editing does. An overlay already as asked is left. One put
    // on takes the place of the first worn overlay of its bin whose priority is no higher than its
    // own, else it is worn last. One taken off goes. The face is then drawn anew. An override waits
    // while the catalog loads.
    void wearFaceOverrides(ts2::scene::Scene& scene);
    // Applies the skins scripts gave (Generic Sims Call 0x3C), as the game does: the skin goes into
    // the age data, the bare skin outfit is picked anew, the face is built again with the Sim's
    // overlays, and the Sim wears its outfit again. A change waits while the catalog loads.
    void wearSkinChanges(ts2::scene::Scene& scene);
    void buildNewAges(ts2::scene::Scene& scene);
    // The names of the bones a Sim's slots follow. A Sim without a character file takes them from its
    // template (GUID in definition fields 0x46 and 0x47).
    std::vector<std::string> slotBonesOf(const ts2::sim::SimObject& sim, bool targeting);
    void wearNewBody(ts2::scene::Scene& scene, ts2::scene::Actor& actor, ts2::scene::Actor built, const ts2::scene::SimLook& look,
                     const std::vector<std::string>& slotBones, const std::vector<std::string>& targetBones);
    void dressMadeSim(const ts2::scene::Scene& scene, const ts2::scene::Actor& actor, const ts2::sim::SimObject& sim);
    std::optional<std::set<std::uint32_t>> buildAgeData(const ts2::sim::SimObject& sim, std::uint32_t age);
    void checkNeighborOutfits(std::int16_t neighbor);
    // The age data of the object of `guid`, each with its parts, in instance order (an outfit object's).
    // `only` is an instance.
    std::vector<ts2::scene::AgeData> outfitAgeData(std::uint32_t guid, std::optional<std::uint32_t> only = {});
    std::optional<ts2::sim::World::BuiltOutfit> buildOutfit(const ts2::sim::SimObject& sim,
                                                            const ts2::sim::World::OutfitBuildRequest& request);
    // A Sim the game dresses from an outfit source as it loads (person data 0x77-0x78, a uniform)
    // wears that outfit once drawn, and one saved in another outfit of its own (person data 0x08)
    // wears that one.
    void dressFromSource(std::int16_t id);
    void relight(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey);
    // Past this a thing keeps the light it has.
    static constexpr std::size_t kMaxLightSets = 4096;
    void giveOpeningLights(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey);
    void giveLights(ts2::scene::Scene& scene, std::size_t index, const ts2::scene::Transform& inLot, int storey,
                    const ts2::scene::objectlights::SceneLamps* lamps);
    std::uint32_t cutsceneGroups(std::int16_t id) const;
    struct CutsceneLit {
        ts2::scene::Transform inLot;
        int storey = 0;
        std::uint32_t groups = 0;
    };
    std::map<std::size_t, CutsceneLit> cutsceneLit_;
    std::unique_ptr<ts2::scene::cutscenelights::LightRig> cutsceneRig_;
    // Gives the lot's plants and outdoor objects the look of the season and the snow on the ground,
    // whenever those change.
    void dressForSeason(ts2::scene::Scene& scene);
    // A Sim's scene instance draws nothing from now on and goes to the next Sim drawn.
    std::optional<ts2::scene::Actor> copyDrawnSim(ts2::scene::Scene& scene, std::int16_t simId, std::uint32_t parts, const ts2::scene::Transform& place);
    std::size_t copyForPicture(ts2::scene::Scene& scene, std::size_t from, const ts2::scene::Transform& place);
    std::size_t addPictureInstance(ts2::scene::Scene& scene, int mesh, const std::string& model, const ts2::scene::Transform& place);
    void freeSimInstance(ts2::scene::Scene& scene, std::size_t index);
    // Gives a Sim's figure the shape its body flags ask for. The game does so each time it dresses a
    // Sim, so flags a script sets show from its next outfit on.
    static void shapeBody(ts2::scene::Actor& actor, const ts2::sim::SimObject& sim);
    // The same for a figure of a neighbor, who may not be on the lot.
    void shapeNeighbor(ts2::scene::Actor& actor, std::int16_t neighbor) const;
    // Marks a Sim's parts for the renderer. A Sim drawn during play keeps them to free when it goes:
    // `drawnNow` for one drawn this frame, else they replace those it had.
    void keepSimParts(std::int16_t id, const ts2::scene::Actor& actor, bool drawnNow);
    // Gives the assets' object definitions the fields scripts set since last time, those of the lot's
    // loading first.
    void followDefinitionChanges();
    std::size_t definitionChangesFollowed_ = 0;
    ts2::scene::Assets& assets_;
    std::map<std::string, std::vector<ts2::scene::Assets::DesignSubset>> designSubsetsByModel_;  // by lowercase model
    std::map<std::string, std::vector<ts2::scene::Assets::PlainSubset>> plainSubsetsByModel_;
    std::map<std::uint32_t, std::vector<std::string>> offeredUnsaved_;  // families in the order shown, by object
    std::map<std::string, bool> followingMaterials_;
    const std::vector<ts2::scene::Assets::PlainSubset>& plainSubsetsOf(const std::string& model);
    std::map<std::pair<std::string, std::uint32_t>, std::vector<ts2::content::DesignSubset>> downloadedSubsets_;
    std::size_t recoloursSeen_ = 0;
    std::map<std::string, std::map<std::string, std::vector<ts2::scene::Assets::LinkedSubset>>> linkedSubsetsByModel_;  // by lowercase model
    std::unique_ptr<ts2::sim::LotSimulation> sim_;
    ts2::scene::AnimationLibrary animations_;
    // Each animation's SimAntics events, made once as the animations are.
    std::map<std::string, std::vector<ts2::sim::AnimationEvent>, std::less<>> animationEvents_;
    struct ClipEffect {
        float ms = 0;
        ts2::anim::EffectEvent event;
        std::string sound;  // a sound event instead, which may be a step in snow or rain
    };
    std::map<std::string, std::vector<ClipEffect>, std::less<>> clipEffects_;  // each clip's, by time
    // How far each playing clip's effects have been told: by its object, start and name, in milliseconds on the clock.
    std::map<std::tuple<std::int16_t, double, std::string>, double> clipEffectsTold_;
    bool clipEffectsStarted_ = false;
    ts2::scene::OutfitProperties outfits_;
    ObjectMaterials objectMaterials_;
    std::vector<std::uint32_t> postsToStretch_;
    void stretchPosts(ts2::scene::Scene& scene);
    std::unique_ptr<ts2::scene::SceneRays> rays_;
    const ts2::scene::ScenePose* pose_ = nullptr;  // the Sims as last posed
    // The states each Sim's looks took as it was last posed, told at the next update.
    std::map<std::int16_t, std::vector<ts2::sim::LookController::Change>> lookChanges_;
    // The pictures each character file holds, by instance, as of the file's write time.
    // A character file's pictures as last read: when it was written, its image instances, and its
    // first portrait in the file's order (0 for none).
    struct FilePictures {
        std::filesystem::file_time_type written;
        std::set<std::uint32_t> images;
        std::uint32_t firstPortrait = 0;
    };
    std::map<std::filesystem::path, FilePictures> filePictures_;
    std::map<std::int16_t, std::optional<ts2::tga::Pixels>> npcPortraits_;  // by neighbor, once read
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> characterObjectPortraits_;  // by object type, once read
    std::vector<std::int16_t> stalePortraits_;
    std::vector<std::int16_t> remadeSims_;
    std::set<std::int16_t> remakingPets_;
    std::map<std::uint32_t, ts2::scene::PlatformTurn> platformTurns_;  // by object
    std::optional<std::array<float, 3>> cameraEye_;
    std::optional<ts2::scene::objectfade::View> objectFade_;
    const ts2::scene::ScenePose* fadePose_ = nullptr;  // only during fadeObjects
    std::set<std::size_t> fadedSims_;
    std::set<std::int16_t> goneSims_;
    ts2::scene::Transform lotFrame_;  // the lot's place in the scene
    ts2::sim::TickPacer pacer_;
    double watchMs_ = 0;      // real ms the speed clock has run, which stops while paused
    double frameTicksMs_ = 0;  // real ms the last frame's ticks took, already in watchMs_
    bool wasPaused_ = false;
    double leadMs_ = 0;
    // Per object: its latest own animation (Animate Sim), kept after it ends so its last pose holds, and
    // the one before, fading out under it.
    struct OwnAnimations {
        std::optional<ts2::sim::PlayingAnimation> current, previous;
        // Where the Sim stood as each of its clips started (first drawn), by name and start, for the
        // clips still drawn: one with a root joint plays on there (see LayeredClip::placeMove).
        struct Started {
            std::string name;
            double startMs = 0;
            ts2::scene::Transform place;
            // While the Sim is carried or sits in an object's slot: that place as seen from the bone it
            // hangs at, and which holder and slot that is.
            std::optional<ts2::scene::Transform> fromCarrier;
            std::pair<std::int16_t, std::int16_t> carrierSlot{std::int16_t{0}, std::int16_t{-1}};
        };
        std::vector<Started> started;
        // Keeps where the Sim stands now as the start place of each of its clips that has none yet (its
        // own animation unless it walks, and its overlays), and forgets the clips no longer drawn. A
        // clip started in a slot hangs from the slot's bone as it is now (`hung`), so a driver whose
        // clip starts as the car drives in stays in the seat. One started as the Sim snaps into a
        // carrier's slot (the bone not posed with it yet) plays where the Sim hangs from that bone
        // (`snapped`), as the game hangs a carried Sim. A newborn's clips start while the birth turns
        // that bone fast. Out of the world nothing is kept yet.
        void noteStarts(const ts2::sim::SimObject& object, const ts2::scene::Transform& place, bool walks,
                        const std::optional<ts2::scene::Transform>& hung, const std::optional<ts2::scene::Transform>& snapped,
                        std::pair<std::int16_t, std::int16_t> holderSlot);
        // Where and on which storey its lights were last picked.
        std::array<float, 12> litPlace{};
        int litLevel = -1;
        // The last animation that played out and faded, whose last pose the Sim still holds: a walk
        // starting from it fades in over that pose.
        std::optional<ts2::sim::PlayingAnimation> held;
        bool walking = false;  // while the Sim walks, `previous` is what it did before the walk
        double walkStartMs = 0;  // when that walk started (a walk straight after another starts anew)
        // The walk that handed back, while its clips play out their fade (under the next walk too), and
        // the heading they were last drawn at while it walked.
        std::optional<ts2::sim::SimObject::WalkTail> tail;
        float tailHeading = 0;
        float endedHeading = 0;  // the heading the walk in progress was last drawn at
        // When the Sim's last stopped walk settled (see SimObject::walkSettledMs), and where the
        // Sim stood then.
        std::optional<double> settledMs;
        std::optional<ts2::scene::Transform> settledAt;
        std::uint32_t neutralFaces = 0;  // the reset count its face was last made neutral for
    };
    std::vector<ts2::sim::WalkPose> walkPoses_;
    std::vector<ts2::sim::WalkPose> tailPoses_;
    std::map<std::uint32_t, OwnAnimations> ownAnimations_;
    // Per lot object: where the simulation had it when last drawn (place, facing, container, slot and
    // how far from it).
    struct ObjectPlace {
        std::int32_t x = 0, y = 0, level = 0;
        std::int16_t direction = 0, container = 0, slot = 0;
        bool gone = false;
        ts2::sim::SimObject::DrawnOffset offset;
        float hangHeight = 0;
        float elevation = 0;
        bool operator==(const ObjectPlace&) const = default;
    };
    // By object id, read for every object each frame. Ids stop at INT16_MAX, so this stays small.
    struct KnownPlace {
        ObjectPlace place;
        bool known = false;
        bool again = false;  // placed again though it hasn't moved, as the water under it did
        std::uint32_t materials = 0;  // its materialVersion then
    };
    std::vector<KnownPlace> objectPlaces_;
    // The world's objects version when the created objects were last looked for (see addCreatedObjects).
    std::optional<std::uint64_t> createdFor_;
    // Per scene instance moved by its object's clip (see followClips): where it stands without the clip.
    std::map<std::size_t, ts2::scene::Transform> clipBases_;
    // Per multi-tile part and container slot: where the slot's bone sits in its lead's model (see partSlot).
    std::map<std::pair<std::int16_t, std::size_t>, std::optional<ts2::scene::Transform>> partSlots_;
    std::set<std::uint32_t> unskinned_;  // objects whose model can't be drawn skinned (see animateObjects)
    std::set<std::size_t> heldNow_;  // the scene instances Sims hold, this frame
    // By scene instance: the skinned mesh a worn object is drawn with and its own (see moveWithHolders).
    std::map<std::size_t, std::pair<int, int>> onHolders_;
    // The shadow each held object had before a Sim took it, by scene instance (see shadeHeld).
    std::map<std::size_t, ts2::scene::objectshadow::Kind> heldShadows_;
    // Per neighbor: its held wants and fears (GUIDs) in the order they were held. Saved holds come
    // first, wants before fears.
    struct Hold {
        bool fear = false;
        std::uint32_t guid = 0;
        bool operator==(const Hold&) const = default;
    };
    std::map<std::int16_t, std::deque<Hold>> holds_;
    std::vector<std::pair<std::size_t, ts2::scene::Transform>> moved_;
    // The type (GUID) of the object each id was drawn for, the lot's objects and those created since.
    // A freed id goes to the next object created, which may be of another type.
    std::map<std::int16_t, std::uint32_t> drawnTypes_;
    // The lot's objects that loaded outside the world, in a container or not. One the lot's scene left
    // out is drawn as a created object once a script brings it in: a lot nobody lives on keeps its
    // plumbobs there, and a family coming home by car finds its plumbob saved off the lot.
    std::set<std::int16_t> outsideWorld_;
    // The model scripts had given each created object when it was drawn (see SimObject::model). An
    // object a script gives another model is drawn again, a lot object too.
    std::map<std::int16_t, std::string> drawnModels_;
    // What a room's score leaves out. A hidden object has a model all the same.
    void noteObjectsWithoutModel(const ts2::scene::Scene& scene);
    bool hasGeometry(const std::string& model);
    std::map<std::string, bool> modelGeometry_;
    std::unordered_set<std::int16_t> withoutModel_;
    // Each object's material version when its drawn groups were last checked against what its
    // scripts show, and the objects to draw again for a group their model left out (see addCreatedObjects).
    std::map<std::int16_t, std::uint32_t> groupsCheckedAt_;
    std::set<std::int16_t> regroup_;
    bool summerLooks_ = false;
    bool buyOrBuild_ = false, shopOpen_ = false;
    // Its own style (data 0x47) or a sale style.
    std::int16_t drawStyle(const ts2::sim::SimObject& object) const;
    static bool isLaidRug(const ts2::scene::Scene& scene, const ts2::scene::Instance& instance);
    // A laid rug's own model, drawn over it in its sale colour, and what it was last shown with.
    struct SaleRug {
        std::size_t instance = 0;
        std::string model;
        std::uint32_t materialVersion = 0;
        std::int16_t style = 0;
        ts2::scene::Transform place;
        int level = 0, lightSet = -1;
        bool shown = false;
    };
    std::map<std::uint32_t, SaleRug> saleRugs_;  // by object
    // Called after the materials' update.
    void showSaleRugs(ts2::scene::Scene& scene);
    // False when the object is no laid rug or has no sale colour.
    bool showSaleRug(ts2::scene::Scene& scene, const ts2::scene::PlacedObject& placed);
    std::shared_ptr<const ts2::content::Lot> lot_;
    std::optional<ts2::scene::SeasonLook> dressedFor_;  // the season the lot's objects wear
    std::map<std::int16_t, std::size_t> created_;  // created objects in the scene: id -> instance
    std::vector<std::size_t> freeInstances_;       // instances of removed created objects, for reuse
    std::vector<std::size_t> freeSimInstances_;    // instances of removed Sims, for the next Sim drawn
    std::map<std::int16_t, std::vector<std::size_t>> createdSims_;  // Sims created during play: id -> instances
    std::shared_future<ts2::scene::BabyCatalog> babyCatalog_;  // read in the background, before the lot opens
    std::shared_future<ts2::scene::OutfitCatalog> outfitCatalog_;  // the same, for aging Sims' new outfits and made Sims' looks
    // Kept for the face template and skin tone it was made for, as making it takes a while.
    std::pair<std::string, std::string> faceStartFor_;
    std::shared_ptr<const ts2::faceshape::FaceShape> faceStart_;
    std::shared_ptr<const ts2::faceshape::FaceShape> faceStart(const ts2::scene::EditedSim& sim);
    bool petCatalogsRead() const;
    std::shared_future<ts2::scene::CatalogBins> catalogBins_;      // the catalog bins, for the parts the game offers
    std::optional<std::vector<const ts2::scene::CatalogPart*>> clothing_;  // clothing(), made when first asked
    std::optional<std::vector<const ts2::scene::CatalogPart*>> cosmetics_;  // the cosmetics bins' overlays, made when first asked
    std::optional<std::vector<const ts2::scene::CatalogPart*>> collectionJewelry_;  // what a Sim being made is offered, made when first asked
    std::map<const ts2::scene::CatalogPart*, std::string> cosmeticNames_;
    std::map<const ts2::scene::CatalogPart*, ts2::scenegraph::Link> cosmeticIcons_;  // their binary indexes' icons
    // A Sim's face as the appearance editor left it, by neighbor: its face material, the overlay
    // families drawn over its skin, the hair tone that colours its eyebrows and facial hair, and the
    // jewelry fitted to it.
    struct PickedFace {
        std::string material;
        std::vector<std::string> families;
        std::string hairTone;
        std::vector<ts2::scene::WornJewelry> jewelry;
        // Plastic surgery's face with a name of its own, null for the face the Sim had.
        std::shared_ptr<const ts2::faceshape::FaceShape> shape = nullptr;
        std::string shapeName = {};
        bool everyAge = false;  // see wearReshapedFace
    };
    std::map<std::int16_t, PickedFace> pickedFaces_;
    // Draws `look`'s face anew over the skin of `face`'s material.
    void wearFace(ts2::scene::SimLook& look, const PickedFace& face);
    // The same on any thread, with the catalog given.
    static void wearFaceOn(ts2::scene::Assets& assets, const ts2::scene::OutfitCatalog& catalog, ts2::scene::SimLook& look,
                           const PickedFace& face);
    void wearPickedFace(std::int16_t neighbor, ts2::scene::SimLook& look);
    std::optional<ts2::sim::FaceOverlays> savedFace(const ts2::scene::AgeData& data, const PickedFace& face);
    ts2::sim::MadeLookParts reshapedParts(const ts2::scene::AgeData& data, const PickedFace& face);
    // Gives the Sim one of the game's failed surgery faces at random.
    bool failSurgery(const ts2::sim::SimObject& sim);
    std::uint64_t shapesNamed_ = 0;
    const std::vector<const ts2::scene::CatalogPart*>& cosmetics();
    // The jewelry among `from` for such a Sim's category and bins, one piece a family. Only what its
    // household owns when `owned`.
    std::vector<AppearanceJewelry> fittingJewelry(const std::vector<const ts2::scene::CatalogPart*>& from, const AppearanceHairs& sim,
                                                  const std::vector<std::uint32_t>& bins, std::uint32_t category, bool owned) const;
    std::map<std::int16_t, ts2::scene::MadeLook> madeLooks_;      // by neighbor (see madeLook)
    std::map<std::int16_t, std::uint32_t> madeCategories_;        // by neighbor
    std::map<std::uint32_t, std::shared_ptr<const SimLoader::MadePet>> madePets_;  // by the pet's own GUID
    struct ChangedFile {
        std::filesystem::path name;
        std::vector<std::uint8_t> bytes;
    };
    std::map<std::int16_t, ChangedFile> changedFiles_;
    std::set<std::uint64_t> madeMaterials_;
    std::map<std::filesystem::path, std::set<std::uint64_t>> savedMaterials_;
    void noteMaterials(std::span<const std::uint8_t> characterFile);
    std::set<std::uint64_t> materialsToSkip(const std::filesystem::path& folder);
    std::optional<std::filesystem::path> lookFile(std::int16_t neighbor) const;
    std::optional<ts2::faceshape::FaceShape> savedFaceShape(std::int16_t neighbor, ts2::scene::SavedShape which) const;
    std::vector<ts2::scene::CatalogPart> ownParts(std::int16_t neighbor, const std::filesystem::path& file) const;
    std::filesystem::path hoodFolder_;
    enum class NewParts { None, Copied, Rebuilt };
    bool makeFileToGrow(std::int16_t neighbor);
    std::optional<std::vector<std::uint8_t>> grownFile(std::int16_t neighbor);
    ChangedLook changedLook(std::int16_t neighbor, const ts2::scene::AgeData& data, const std::filesystem::path& file);
    ts2::sim::OutfitLook lookToSave(std::int16_t neighbor, const ts2::scene::AgeData& data) const;
    NewParts addPartsOfAge(std::int16_t neighbor, std::uint32_t age, const ts2::scene::AgeData& old);
    std::optional<PickedFace> wornFace(std::int16_t neighbor, const ts2::scene::AgeData& data);
    std::set<std::filesystem::path> collarPicturePets_;  // the picture pets already made, kept in assets_
    std::filesystem::path petBreeds_, downloads_;
    std::future<void> installedBreeds_;
    // The catalogs from before each outfit was sewn. Lists made from them still point into them.
    std::vector<std::shared_future<ts2::scene::OutfitCatalog>> olderCatalogs_;
    struct PreparedSim {
        std::uint64_t job = 0;
        ts2::scene::MadeLook look;
        std::int16_t neighbor = 0;
        bool built = false;
        ts2::scene::SimLook parts;
        ts2::scene::Actor actor;  // without a rig when it couldn't be built
    };
    std::optional<PreparedSim> preparedSim_;
    // The Sim builder's hairs found by family, which made Sims' looks and the appearance editor's OK
    // share, as the game's one builder does. The game keeps them for its whole run, this lot's life
    // only while the lot is open.
    ts2::scene::HairFamilies hairFamilies_;
    // The age data of Sims that aged on this lot or had an outfit written into it, by neighbor id. Their
    // character files don't hold it yet.
    std::map<std::int16_t, ts2::scene::AgeData> agedData_;
    std::set<std::int16_t> looksChanged_;  // neighbors whose look changed while the lot is open
    // Of those, the ones whose resource list the save makes anew: the ones the appearance editor changed
    // or that got a new skin. The others aged, or only scripts changed their looks.
    std::set<std::int16_t> looksRebuilt_;
    // Each Sim's working copy of its age data, which it is dressed from, by neighbor id (see buildOutfit).
    std::map<std::int16_t, ts2::scene::AgeData> outfitData_;
    bool loadedSimsDressed_ = false;
    std::shared_ptr<ts2::scene::NewbornFaceData> newbornFaces_ = std::make_shared<ts2::scene::NewbornFaceData>();
    std::map<std::int16_t, std::uint32_t> triedSims_;  // Sims already drawn or tried: id -> type (GUID)
    std::unique_ptr<SimLoader> simLoader_;
    std::set<std::int16_t> claimingSims_;  // Sims that took their loaded character (see SimLoader::claim)
    // The loader's meshes, materials, images and cubes -> the scene's.
    std::map<int, int> loadedMeshes_, loadedMaterials_, loadedImages_, loadedCubes_;
    std::vector<std::size_t> changedInstances_;
    bool shownChanged_ = false;
    std::optional<int> hidingUnder_;
    std::vector<std::size_t> relit_;
    std::vector<std::size_t> shapeColored_;
    std::vector<std::size_t> fadedNearCamera_;
    std::vector<std::size_t> shaded_;
    std::vector<std::size_t> reflectionChanged_;
    std::set<std::uint32_t> handRefusedParts_;  // the refused object and its other parts
    std::uint32_t designHovered_ = 0;           // see setDesignHovered
    struct KeptColours {
        std::int16_t id = 0;
        std::vector<ts2::sim::MaterialChange> changes;
        std::vector<ts2::sim::ChosenRecolour> recolours;
        std::vector<std::string> names;
        std::optional<std::vector<std::string>> savedNames;
    };
    std::vector<KeptColours> designKept_;  // see designKeep
    // See sim::shaftLinesUp.
    bool breaksShaft(const ts2::sim::SimObject& object, const ts2::sim::SnapTarget& spot) const;
    // `object` and, for a part of a multi-tile object, its other parts.
    std::vector<std::int16_t> handGroup(std::uint32_t object);
    struct HandSlotMemory {
        std::int16_t slot = -1;
        std::int16_t container = -1;
        std::uint32_t skipped = 0;
    };
    HandSlotMemory handSlotMemory_;  // see handSlotAt
    bool moveObjects_ = false;
    bool petActionCancel_ = false;
    bool controlPets_ = false;
    ts2::sim::BuildLimits limits_;
    int wholesaleLevel_ = 0;  // see buyWholesale
    std::optional<ts2::sim::shop::Prices> shopPrices_;
    // A price with the household's own cheaper or dearer catalog.
    std::int32_t householdPrice(std::int32_t price);
    // What the game wants the household to have before it lets `object` be taken off sale: how much
    // its catalog price is over the cost the price levels go by.
    std::int32_t unmarkingCost(std::uint32_t object);
    void toggleSellBit(std::uint32_t object, int level);
    // The objects inventoryTake() made since the last inventoryCommit(), with their tokens.
    struct MadeFromToken {
        std::weak_ptr<ts2::sim::InventoryToken> token;
        std::int16_t neighbor = 0;  // whose inventory it is in
        std::uint32_t object = 0;
    };
    // By whose inventory (see archiveOwner) and archive id, which is given only once.
    std::map<std::pair<std::int16_t, std::uint32_t>, ts2::sim::StoredName> storedNames_;
    // A name on file is read only when `mayRead`, which it then clears.
    std::string inventoryObjectName(const ts2::sim::InventoryToken& token, std::int16_t neighbor, const TitledName& title, bool& mayRead);
    std::string textNamedAfter(const ts2::sim::ObjectType& type, std::uint16_t line, std::int16_t id, const TitledName& title);
    std::vector<MadeFromToken> madeFromTokens_;
    std::vector<MadeFromToken> putIntoInventory_;  // those inventoryPutIn() gave a new token since then
    ts2::sim::ShoppingCart cart_;
    std::int16_t cartBuyer_ = 0;
    void closeCart();
    void tellTakenFromCart(const ts2::sim::InventoryToken& token, std::int16_t place);
    ts2::sim::Inventory* lotInventory();
    // Deletes an object whose token stays in the inventory, as inventoryCommit() does.
    void deleteInventoried(const MadeFromToken& from);
    // The object the hand holds as an archive lists it: the GUID it is archived by and its parts. None
    // when its parts don't match its type's.
    std::optional<ts2::sim::World::PendingObject> inventoryObject(std::uint32_t object);
    // What putting `object` into a Sim's inventory archives: it, then each object its parts' slots
    // hold. None when the Sim may not put it away.
    std::optional<std::vector<ts2::sim::World::PendingObject>> inventoryObjects(std::int16_t sim, std::uint32_t object);
    std::map<std::uint32_t, std::uint32_t> stairTesters_;  // see stairPieceBlocked
    std::map<std::string, HoleNames> holeNames_;  // by model
    // Each object that cuts a hole: its container and the group it cuts. A counter changes its model as
    // its sink goes, and the new one may name no group.
    std::map<std::int16_t, std::pair<std::int16_t, std::string>> cutting_;
    bool holesDue_ = true;  // an object moved or was drawn again since cutHoles last looked
    std::set<std::int16_t> handSold_;  // sold objects Buy mode's undo could still bring back
    std::map<std::int16_t, std::vector<std::int16_t>> handKeptWith_;  // what each put aside object took with it
    std::uint32_t handMarked_ = 0;   // see setHandMarker
    std::set<std::int16_t> handHeldParts_;  // it and its other parts
    bool handMarkerGood_ = true;
    std::array<std::vector<std::size_t>, 2> handMarkers_;  // the good and bad marker instances made so far
    void placeHandMarker(ts2::scene::Scene& scene);
    void placeToolMarkers(ts2::scene::Scene& scene);
    std::vector<ToolMarker> toolMarkers_, elevatorMarkers_;
    bool elevatorMarkersShown_ = false, elevatorMarkersStale_ = false;
    std::map<std::string, std::vector<std::size_t>> toolMarkerInstances_;  // by model, see placeToolMarkers
    std::optional<ToolBox> toolBox_;
    std::array<std::size_t, 2> toolBoxInstances_{};  // the placeable and not placeable boxes, once made
    bool toolBoxesMade_ = false;
    void placeToolBox(ts2::scene::Scene& scene);
    std::vector<ToolTile> toolTiles_;
    int toolTilesStorey_ = 1;
    bool toolTilesPlaceable_ = true;
    // One mesh of all the tiles in green and one in red, each with its instance, made again when the
    // tiles change.
    std::array<std::size_t, 2> toolTileInstances_{};
    std::array<int, 2> toolTileMeshes_{-1, -1};
    bool toolTilesChanged_ = false;
    void placeToolTiles(ts2::scene::Scene& scene);
    std::vector<std::size_t> changedMeshes_;
    void remakeForDetail(ts2::scene::Scene& scene);
    std::size_t meshesAtDetail_ = 0;
    // Each rug instance's meshes (see relayRug): its texinfo model (-1 for none) and
    // its own model, found once for the object and model it draws.
    struct RugParts {
        std::uint32_t object = 0;
        std::string model;
        int texinfo = -1, own = -1;
        int laid = -1;  // the mesh made for it when it was first laid
    };
    std::map<std::size_t, RugParts> rugParts_;
};

} // namespace app
