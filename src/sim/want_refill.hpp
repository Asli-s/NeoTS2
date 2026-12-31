#pragma once

#include "content/wants.hpp"
#include "formats/swaf.hpp"
#include "formats/want_trees.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace ts2::sim {

class World;
class Vm;
class CodeSource;
struct SimObject;

// How the game offers a Sim new wants and fears. A satisfied want goes into the Sim's history and
// queues the Sim. Each tick the wants manager takes a queued Sim, makes candidates from the want
// trees and the history, scores them and fills the Sim's empty slots from the best.

// The want every Sim's history begins with, recorded when its history is first made.
constexpr std::uint32_t kHistoryStartWant = 0xAD9ACD9A;

// The want trees' code for a Sim's life stage (person data 0x3A): Baby 13, Toddler 2, Child 1,
// Teen 3, Adult 0, Elder 4.
int wantAgeCode(std::int16_t lifeStage);

// An aspiration score (person data 0xA2 times 10) on -100..100 by its age's levels, rock bottom to perfect:
// -100 at rock bottom, -50, 0 at neutral, 25, 50, 75 and 100 at perfect, straight between them.
std::int32_t aspirationLevel(const std::array<std::int32_t, 7>& levels, std::int32_t score);

// Sets a Sim's aspiration in its person data `values`, from a score as above or, with `asLevel`, a level. Nothing
// happens while lockAspiration holds it (0xC1).
void giveAspiration(const content::WantDefinitions* wants, std::span<std::int16_t> values, std::int32_t value, bool asLevel);

// The other way: the score (person data 0xA2 times 10) a level on -100..100 stands for, straight
// between the same points and kept within the age's levels.
std::int32_t aspirationScore(const std::array<std::int32_t, 7>& levels, std::int32_t level);

// The aspiration level a score (person data 0xA2 times 10) reaches by its age's levels: 0 failure,
// 1 distress, 2 normal, 3 bronze, 4 silver and 5 gold, the highest whose threshold it meets.
std::int32_t aspirationBand(const std::array<std::int32_t, 7>& levels, std::int32_t score);

// What a want record's argument and value are compared with: the operators of the definitions.
bool wantCompare(content::WantOperator op, std::int32_t got, std::int32_t wanted);

// Whether a Sim's want (or fear) is the one a satisfied record names: the same Sim and GUID, then
// by the want's argument kind. 0 in the want accepts any argument. `categoryOf` gives an object
// type's want category (OBJD field 0x2F) by GUID.
bool wantMatches(const swaf::Want& want, const swaf::Want& request, content::WantOperator op,
                 const std::function<std::int32_t(std::uint32_t)>& categoryOf);

// What the want trees need from the rest of the simulation.
struct WantContext {
    World& world;
    CodeSource& code;
    Vm& vm;
    std::uint32_t installedPacks = 0;  // content::installedPacksMask
};

// Queues the Sim (a neighbor id) for new wants and fears. A Sim already queued keeps the lowest
// level asked for (see WantsState::queue). A Sim not queued yet has its lists saved for levels 0 and 1.
void queueWantRefill(World& world, std::int16_t neighbor, int level);

// Gets a Sim's wants ready as it is made or comes with the lot, once it is linked to its neighbor. A
// lifetime want the installed packs don't offer is dropped, and the Sim gets at least 4 places for wants and 3
// for fears. A Sim that lacked any of these is queued for new wants. Pets have none.
void loadSimWants(const WantContext& context, const SimObject& sim);

// Saves the Sim's wants and fears for its next refill and sets their times to 0. A satisfied want
// does this for a Sim not queued yet, before the want leaves its place.
void saveWantsForRefill(World& world, std::int16_t neighbor);

// Whether the Sim waits for new wants and fears: queued, or its refill has not filled them yet.
bool wantRefillWaiting(World& world, std::int16_t neighbor);

// The wants manager's step each tick: its clock moves on 2 sim seconds and the refill moves on one
// stage. A refill takes a queued Sim (the selected Sim first, then by neighbor id), then makes the
// candidates, scores and sorts them, fills the empty places, and ends a tick later, so the next Sim
// is taken on the tick after that. While the game is paused only the clock stands still.
void stepWants(const WantContext& context, bool paused = false);

// Runs the wants manager's refills until the Sim has none waiting, as the game does before it saves
// the Sim's wants: the refill in progress ends, then the Sim's own runs. The clock doesn't move.
void finishWantRefill(const WantContext& context, std::int16_t neighbor);

// Gets the wants of every Sim on the lot and every Sim whose history is in use ready to be saved:
// each Sim's waiting refill is run (see finishWantRefill) and its history made (see wantHistory),
// as the game's save does for each Sim it writes. History records two refills in a row had no use for
// are dropped.
void prepareWantsForSave(const WantContext& context);

// Forgets which tree node filled a place of the Sim's wants (or fears) once the place empties.
void forgetWantPlace(World& world, std::int16_t neighbor, std::size_t place, bool fear);

// Forgets what the Sim's wants have done. Its history starts again at time 0 with the start want.
// A refill the Sim waits for ends first.
void clearWantHistory(const WantContext& context, std::int16_t neighbor);

// Sets the clock of the Sim's history (sim seconds), or moves it on (back when negative). The want
// trees then see the history's records as older or younger.
void setWantClock(World& world, std::int16_t neighbor, std::int32_t time);
void moveWantClock(World& world, std::int16_t neighbor, std::int32_t seconds);

// Takes away the Sim's wants and fears that may no longer be offered, other than the held ones, and
// queues the Sim for new ones when any went.
void verifyWants(const WantContext& context, std::int16_t neighbor);

// How newLifetimeWant chooses from the tuning's lifetime wants.
enum class LifetimeWantPick {
    Random,         // any the Sim may have
    Next,           // the one after the Sim's own in the tuning's order, of those it may have
    NextUnchecked,  // the same without asking the wants' check trees, so of every aspiration
};

// Gives the Sim a new lifetime want, or none when it may have none.
void newLifetimeWant(const WantContext& context, std::int16_t neighbor, LifetimeWantPick pick);

// Puts a satisfied want into the Sim's history at the history's current time.
void addWantHistory(World& world, std::int16_t neighbor, swaf::Want record);

// The Sim's history in use, made from the saved one the first time. Records whose want definition
// is unknown are dropped, as the game drops them when it loads them, and their group stays empty.
// A history without a record of the start want (kHistoryStartWant) gets one at its clock's next
// step, as a new Sim's does.
struct WantHistory;
WantHistory& wantHistory(World& world, std::int16_t neighbor);

} // namespace ts2::sim
