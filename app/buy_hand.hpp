#pragma once

#include "chimney_hand.hpp"
#include "lot_life.hpp"

#include "scene/pick.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace app {

// Where a ray from `eye` along `ray` first meets the ground of `lot`, as a distance in units of `ray`,
// none when it misses the lot. Ground with no surface (over a pool) is passed through unless `poolTops`
// is set, which stops the ray at the ground's height there.
std::optional<float> groundHit(const ts2::scene::Scene& scene, const ts2::content::Lot& lot, const std::array<float, 3>& eye,
                               const std::array<float, 3>& ray, bool poolTops = false);

// Buy mode's hand. A click lifts an object, which then follows the mouse from tile centre to tile
// centre, or as the snap cheats set. "," and "." or a drag turn it, and the next click or letting go
// puts it down. Over a refused spot it follows the mouse unsnapped, drawn red. A catalog item comes
// in as a new object and is bought as it is put down, and the hand puts it into a container slot on
// the tile before the floor. Not done yet: wall objects.
class BuyHand {
public:
    struct FloorPoint {
        std::array<float, 3> point{};  // in the scene
        int storey = 1;
    };
    // The floor point under the mouse as the game's hand finds it: the first floor, storey grid or
    // ground the ray from the camera hits among the shown instances, passing through anything else
    // (objects, walls, roofs and pool water), so over empty air upstairs it is the ground below. With
    // `lot`, the ground is found by groundHit, `poolTops` as there.
    [[nodiscard]] static std::optional<FloorPoint> floorPoint(const ts2::scene::Scene& scene, std::span<const std::uint8_t> shown,
                                                              const ts2::scene::Picker& picker, const std::array<float, 3>& eye,
                                                              const std::array<float, 3>& ray, int groundLevel,
                                                              const ts2::content::Lot* lot = nullptr, bool poolTops = false);

    bool carrying() const { return carried_ != 0; }
    std::uint32_t carried() const { return carried_; }
    // Whether the held object is a catalog item not bought yet.
    bool buying() const { return buying_ != 0; }
    // Whether the held object was given to the hand out of the world, as the inventory panel gives
    // an inventory item or a reward, and hasn't been put down yet.
    bool takingOut() const { return carried_ != 0 && takingOut_; }
    // Whether the spot under the mouse failed the placement test last time it moved.
    bool badSpot() const { return bad_; }

    // What a click did: nothing, a purchase for `cost`, no purchase for lack of funds, a refusal, a
    // lift or a put-down.
    struct Paid {
        enum class What { Nothing, Bought, CantAfford, Refused, Lifted, PutDown, Placed } what = What::Nothing;
        std::int32_t cost = 0;
        // A refusal's placement error code, the object its message is about and, for a put-down, the spot.
        int refusal = 0;
        std::uint32_t refusedAt = 0;
        std::optional<ts2::sim::LotSimulation::PlaceRefusal> spot;
        std::uint32_t sound = 0;  // the UI sound of a put-down
        std::uint32_t placed = 0;  // the object a takeOut() gave, as it is first put down (Placed)
    };
    // A left click on the lot with `object` under the mouse (0 for none): lifts it when nothing is
    // held and the hand can lift it, else puts the held one down where it stands, if it can stand there.
    // A catalog item is bought as it is put down, when the household can pay its price.
    Paid click(LotLife& lot, std::uint32_t object);
    // A catalog item picked: the hand drops what it holds and takes a new object of type `guid`.
    // `colours` are the catalog's colour choices for it, which each copy bought gets.
    void buy(LotLife& lot, std::uint32_t guid, std::vector<ts2::content::RecolourChoice> colours = {});
    // The hand drops what it holds and takes `object`, made out of the world, as the inventory panel
    // gives it an inventory item or a reward, `reward` for a reward. It costs nothing to put down.
    // Esc puts it out of the world again, or deletes a reward. `owner` is the Sim whose panel gave it.
    void takeOut(LotLife& lot, std::uint32_t object, bool reward, std::int16_t owner);
    // A career reward picked in the inventory panel: the hand takes catalog item `guid` as a purchase
    // does, and putting it down uses up one of `owner`'s career reward tokens of it.
    void buyCareer(LotLife& lot, std::uint32_t guid, std::int16_t owner);
    // Whether the held object is a career reward buyCareer() gave, not put down yet.
    bool givingCareer() const { return carried_ != 0 && careerOwner_ != 0; }
    // Called as a career reward is put down (`placed`) and as undo takes it back and redo puts it
    // down again, with its GUID and the Sim whose token it uses.
    void setCareerUsed(std::function<void(std::uint32_t guid, std::int16_t owner, bool placed)> used) { careerUsed_ = std::move(used); }
    // Called as an object takeOut() gave is put down (`placed`) and as undo takes it back and redo
    // puts it down again, with the Sim whose panel gave it and whether it is a reward.
    void setTakenOut(std::function<void(std::uint32_t object, std::int16_t owner, bool reward, bool placed)> takenOut) {
        takenOut_ = std::move(takenOut);
    }
    // Lets go of the held object out of the world, for the inventory to take it, and gives it. 0 when
    // the hand holds none or a catalog item not bought.
    std::uint32_t putAway(LotLife& lot);
    // Swaps the held catalog copy for one in `colours`, where it was.
    void recolour(LotLife& lot, std::vector<ts2::content::RecolourChoice> colours);
    // Puts the held object back where it was lifted from, or drops a catalog item not bought.
    void cancel(LotLife& lot);
    // `refusal` is a placement error code, 0 without a message.
    struct Sold {
        bool done = false;
        std::int32_t money = 0;
        int refusal = 0;
        std::uint32_t refusedAt = 0;
    };
    // Delete, or a click on the held object's panel: sells the held object where the game allows it.
    // A refused object stays in the hand.
    Sold sell(LotLife& lot);
    // All of `objects` go, with what sits in their slots, or none does. One undo brings everything back.
    Sold smash(LotLife& lot, std::span<const std::uint32_t> objects);
    // Doesn't ask whether they may be deleted. None when nothing was sold.
    std::optional<std::int32_t> smashAll(LotLife& lot, std::span<const std::uint32_t> objects);
    // Buys a one-tile `guid` for each spot that still fits it, undone together.
    void plant(LotLife& lot, std::uint32_t guid, std::span<const LotLife::HandSpot> spots);
    // The mouse moved over `at`: the held object goes to the spot it snaps to there, or to `at`
    // itself where it can't stand.
    void moved(LotLife& lot, const FloorPoint& at);
    void nextSlot(LotLife& lot);
    // The UI sound the held object made since last asked, 0 for none.
    std::uint32_t takeSound() { return std::exchange(sound_, 0u); }
    // `grid` is snapObjectsToGrid. `quarters` is the hand's Ctrl+F toggle with
    // quarterTilePlacementEnabled on, for objects that allow quarter tiles.
    struct Snap {
        bool grid = true;
        bool quarters = false;
        bool operator==(const Snap&) const = default;
    };
    void setSnap(LotLife& lot, Snap snap);
    // Ctrl+Alt lets the held object share a wall with other wall objects.
    void shareWall(LotLife& lot, bool share);
    // In eighths of a full turn, clockwise when positive.
    void turn(LotLife& lot, int eighths);
    // Hangs the held object higher (+1) or lower (-1), or at its usual height (0).
    void raise(LotLife& lot, int way);
    // Turns the held object to `facing` (object data 1) where it stands, as dragging with the button
    // held does.
    void face(LotLife& lot, std::int16_t facing);
    // The drag turn's facing: the game takes the quarter of the screen the mouse was dragged toward
    // from where the button went down (more than 16 pixels across and down together, else none), and
    // the held object faces that way on screen. `front` gives a facing's front as a screen direction.
    // Also gives the quarter, 0 to 3 going anticlockwise from up and right, for the drag cursor.
    struct DragTurn {
        std::int16_t facing = 0;
        int quarter = 0;
    };
    [[nodiscard]] static std::optional<DragTurn> dragTurn(int dx, int dy, const std::function<std::array<float, 2>(std::int16_t)>& front);
    // Ctrl+Z or the undo arrow takes back the last change, money included, and Ctrl+Y or the redo arrow
    // does it again. Each returns whether it did anything. The hand must be empty.
    bool undo(LotLife& lot);
    // Notes a Design tool change to `object`, from colours `before` to `after`, for `cost`.
    void recordRecolour(std::uint32_t object, std::vector<ts2::content::RecolourChoice> before,
                        std::vector<ts2::content::RecolourChoice> after, std::int32_t cost);
    bool redo(LotLife& lot);
    // Notes walls built for `cost`. Undo calls `walls` with false and refunds, redo calls it with true
    // and pays again.
    void recordWalls(std::uint32_t id, std::int32_t cost);
    void setWalls(std::function<void(std::uint32_t id, bool in)> walls) { walls_ = std::move(walls); }
    // Builds the invisible walls round an elevator's shaft as it is put down (`stands`) and takes them
    // out as it is lifted, sold or smashed. Gives the id to record them with, none when nothing changed.
    void setShaft(std::function<std::optional<std::uint32_t>(std::uint32_t object, bool stands)> shaft) { shaft_ = std::move(shaft); }
    // What a held object does to the lot around its spot, as driveways, garage doors and columns do.
    struct LotPlan {
        // The facing toward the road, for an object that always faces it.
        std::function<std::optional<std::int16_t>(std::uint32_t object)> facing;
        // Moves a spot to the road's side of the lot, for an object that belongs there.
        std::function<void(std::uint32_t object, LotLife::HandSpot& spot)> pull;
        // Changes the ground, floors and walls for `spot`, in place of the last plan. False when there is nothing to change.
        std::function<bool(std::uint32_t object, const LotLife::HandSpot& spot)> show;
        std::function<void()> refused;  // takes out the planned walls, and leaves the ground and floors
        std::function<void()> drop;
        std::function<std::uint32_t()> keep;  // gives the id to record the plan with
    };
    void setLotPlan(LotPlan plan) { lotPlan_ = std::move(plan); }
    void setChimneys(ChimneyHand::Planner planner) { chimney_.setPlanner(std::move(planner)); }
    // Notes floors laid or taken up for `cost` (negative for a refund), undone and redone as walls are.
    void recordFloors(std::uint32_t id, std::int32_t cost);
    void setFloors(std::function<void(std::uint32_t id, bool in)> floors) { floors_ = std::move(floors); }
    // Notes a foundation, deck or stage tile taken out, for `cost`, undone and redone as walls are.
    void recordPlatform(std::uint32_t id, std::int32_t cost);
    void setPlatforms(std::function<void(std::uint32_t id, bool in)> platforms) { platforms_ = std::move(platforms); }
    // Notes roofs built or taken down for `cost`, undone and redone as walls are.
    void recordRoofs(std::uint32_t id, std::int32_t cost);
    void setRoofs(std::function<void(std::uint32_t id, bool in)> roofs) { roofs_ = std::move(roofs); }
    // Notes awnings built or taken away for `cost`, undone and redone as walls are.
    void recordAwnings(std::uint32_t id, std::int32_t cost);
    void setAwnings(std::function<void(std::uint32_t id, bool in)> awnings) { awnings_ = std::move(awnings); }
    // Notes wall sides painted for `cost`, undone and redone as walls are.
    void recordPaint(std::uint32_t id, std::int32_t cost);
    void setPaint(std::function<void(std::uint32_t id, bool in)> paint) { paint_ = std::move(paint); }
    // Notes a staircase built for `cost`, undone and redone as walls are.
    void recordStairs(std::uint32_t id, std::int32_t cost);
    void setStairs(std::function<void(std::uint32_t id, bool in)> stairs) { stairs_ = std::move(stairs); }
    void recordRailings(std::uint32_t id, std::int32_t cost);
    void setRailings(std::function<void(std::uint32_t id, bool in)> railings) { railings_ = std::move(railings); }
    // The pirate ship's decks and stairs, laid as it is put down (`stands`) and taken out as it is lifted.
    void setDecks(std::function<std::optional<std::uint32_t>(std::uint32_t object, bool stands)> decks,
                  std::function<void(std::uint32_t id, bool in)> toggle) {
        decks_ = std::move(decks);
        toggleDecks_ = std::move(toggle);
    }
    // Notes ground levelled by the level terrain tool for `cost`, undone and redone as walls are.
    void recordTerrain(std::uint32_t id, std::int32_t cost);
    void setTerrain(std::function<void(std::uint32_t id, bool in)> terrain) { terrain_ = std::move(terrain); }
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    // Leaving Buy mode ends the history, and what was sold is deleted for good.
    void clearHistory(LotLife& lot);
    // Whether a change was recorded since the lot loaded or was saved, undone or not.
    bool changedLot() const { return changedLot_; }
    void lotSaved() { changedLot_ = false; }
    // Notes a change to the lot that has no undo step.
    void noteChange() { changedLot_ = true; }
    // Whether the hand works for Build mode, where every catalog item it buys gives it another.
    void setInBuild(bool build) { inBuild_ = build; }
    // Ctrl `down` while the hand holds a door or window from the catalog puts it away, and letting go
    // brings a new copy back. Meanwhile a click deletes a door or window instead.
    void stash(LotLife& lot, bool down);
    bool stashed() const { return stashed_; }

private:
    struct Change {
        // TakeOut is an inventory item put down and Reward an aspiration reward put down, both given by
        // the inventory panel. TakeOutSale is an inventory item sold before it was put down. Group is
        // several changes made, undone and redone as one.
        enum class Kind { Move, Sale, Purchase, Recolour, Walls, Floors, Platform, Roofs, Awnings, Paint, Stairs, Terrain, Railings, Decks, Swap, TakeOut, Reward, TakeOutSale, Chimney, Group } kind = Kind::Move;
        std::uint32_t object = 0;  // or the id given to recordById
        LotLife::HandSpot from, to;
        std::int32_t money = 0;  // what a sale brought, or what the change cost
        std::vector<ts2::content::RecolourChoice> before, after;  // a recolour's colours
        std::uint32_t replaced = 0;  // a swap's lifted object, put aside for its other version
        std::int16_t owner = 0;      // the Sim whose panel gave a taken-out object or a career reward
        std::uint32_t career = 0;    // a career reward purchase's GUID
        std::vector<Change> changes;  // a group's, in the order they were made
        ChimneyHand::Change chimney;
    };
    struct Smashing {
        std::vector<Change> changes;
        std::int32_t money = 0;
        int refusal = 0;
        std::uint32_t refusedAt = 0;
        std::set<std::uint32_t> seen;  // a broken save can nest slots in a loop
        // The game shows the lowest of several codes.
        void refuse(int code, std::uint32_t object);
    };
    enum class Cleared { Goes, Stays, Refused };
    Cleared clearForSmash(LotLife& lot, std::uint32_t lead, Smashing& smashing, int depth);
    bool smashContents(LotLife& lot, const std::vector<std::uint32_t>& contents, Smashing& smashing, int depth);
    void takeSmashed(LotLife& lot, std::uint32_t lead, Smashing& smashing);
    // Undoes all but the first `count` changes.
    void putBackSmashed(LotLife& lot, Smashing& smashing, std::size_t count);
    void recordSmash(const Smashing& smashing);
    void setBad(LotLife& lot, std::optional<ts2::sim::LotSimulation::PlaceRefusal> refusal);
    // Takes `object` off its tiles and runs its User Delete, as the game does before deleting it.
    static void deleteOffTiles(LotLife& lot, std::uint32_t object);
    // Tests the held object facing `facing` at the tile under the mouse and moves it there, snapped
    // when it fits. With `turnToWalls`, an object hung on walls first turns to the first facing that
    // fits from `facing` on, as it does when carried onto a new tile and after each turn.
    void retest(LotLife& lot, std::int16_t facing, bool turnToWalls = false);
    LotLife::HandSnap snapping(LotLife& lot);
    LotLife::HandSpot spotAt(LotLife& lot, const FloorPoint& at, std::int16_t facing, LotLife::HandSnap snap) const;
    std::optional<std::int16_t> roadFacing() const;
    void dropPlan();
    // The game's test of a spot for the held object: it leaves the spot it stood at, then is put at
    // `spot` when that fits, or else stands out of the world, drawn at `shown`.
    void place(LotLife& lot, const LotLife::HandSpot& spot, const LotLife::HandSpot& shown);
    void record(const Change& change);
    // Records a change to the held object together with its shaft's walls and its decks.
    void recordHeld(const Change& change, bool stands);
    void recordChimney(std::optional<ChimneyHand::Change> chimney, std::int32_t cost);
    // Makes one group of the changes recorded since there were `count`.
    void groupSince(std::size_t count);
    // Takes one change back or makes it again. Returns false when it can't be.
    bool undoChange(LotLife& lot, const Change& change);
    bool redoChange(LotLife& lot, const Change& change);
    void recordById(Change::Kind kind, std::uint32_t id, std::int32_t cost);
    // The callback that takes such a change out (false) or puts it back (true). Empty for other kinds.
    const std::function<void(std::uint32_t, bool)>& toggleOf(Change::Kind kind) const;
    void markSharing(LotLife& lot, bool share);
    void release(LotLife& lot);
    void takeNew(LotLife& lot, std::optional<LotLife::HandSpot> at);
    // Brings back the lifted object put aside for its other version and drops the new one.
    void unswap(LotLife& lot);

    std::uint32_t carried_ = 0;
    std::uint32_t buying_ = 0;  // the catalog item's GUID while the held object isn't bought
    std::vector<ts2::content::RecolourChoice> colours_;  // the catalog item's colour choices
    std::optional<LotLife::HandSpot> from_;  // where the held object was lifted from
    // The lifted object, put aside where it stood while the hand holds its other version instead.
    std::uint32_t lifted_ = 0;
    std::optional<std::array<float, 3>> lastSpot_;  // x, y and storey
    // The spot a door or window last made its sound at. The next one held is still silent there.
    std::optional<std::array<float, 3>> doorSoundSpot_;
    std::uint32_t sound_ = 0;
    Snap snap_;
    std::optional<FloorPoint> point_;  // where the mouse last was
    bool bad_ = false;
    bool inWorld_ = false;  // whether the held object stands at a spot, as after a put that fit
    bool planned_ = false;  // whether the lot shows a plan of lotPlan_
    bool inBuild_ = false;
    bool takingOut_ = false;  // see takingOut
    bool dropOnCancel_ = false;  // a reward, see takeOut
    std::int16_t owner_ = 0;     // see takeOut
    std::int16_t careerOwner_ = 0;  // see buyCareer
    bool stashed_ = false;
    bool changedLot_ = false;
    std::optional<LotLife::HandSpot> stashedAt_;  // where the copy put away stood
    std::optional<ts2::sim::LotSimulation::PlaceRefusal> refusal_;  // why the spot held over is refused
    std::vector<Change> undo_, redo_;
    std::function<void(std::uint32_t, bool)> walls_;
    std::function<std::optional<std::uint32_t>(std::uint32_t, bool)> shaft_;
    LotPlan lotPlan_;
    ChimneyHand chimney_;
    std::optional<std::uint32_t> liftedShaft_;  // the shaft walls taken out as the held object was lifted
    std::function<std::optional<std::uint32_t>(std::uint32_t, bool)> decks_;
    std::function<void(std::uint32_t, bool)> toggleDecks_;
    std::optional<std::uint32_t> liftedDecks_;
    std::function<void(std::uint32_t, bool)> railings_;
    bool sharesWall_ = false;
    std::function<void(std::uint32_t, bool)> floors_;
    std::function<void(std::uint32_t, bool)> platforms_;
    std::function<void(std::uint32_t, bool)> roofs_;
    std::function<void(std::uint32_t, bool)> awnings_;
    std::function<void(std::uint32_t, bool)> paint_;
    std::function<void(std::uint32_t, bool)> stairs_;
    std::function<void(std::uint32_t, bool)> terrain_;
    std::function<void(std::uint32_t, std::int16_t, bool, bool)> takenOut_;
    std::function<void(std::uint32_t, std::int16_t, bool)> careerUsed_;
};

} // namespace app
