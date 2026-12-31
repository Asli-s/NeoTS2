#pragma once

#include "content/lot.hpp"
#include "content/neighborhood.hpp"
#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ts2::sim {

struct LotWorldProblem {
    std::uint32_t id = 0;
    std::string message;
};

struct LotWorldReport {
    std::size_t objects = 0;
    std::size_t threads = 0;
    // Objects and Sims whose type changed since the lot was saved, by id: the game resets them
    // when the lot loads instead of letting them resume (see LotSimulation).
    std::vector<std::int16_t> changedType;
    // Data table records of objects the lot no longer has (the game leaves them in the package).
    std::size_t staleDataTables = 0;
    // Placeholders and TemplatePersons marked for delete as the lot loaded (see World::keepUntilUnload).
    std::size_t keptUntilUnload = 0;
    // Objects whose saved use count (object data 0x3E) names users the lot no longer has, now 0.
    std::vector<std::int16_t> leftInUse;
    std::vector<LotWorldProblem> problems;
};

// The saved room grid, or with none the rooms built from the room wall graph.
RoomMap lotRooms(const content::Lot& lot);

// Recreates a loaded lot's objects in `world` under their saved ids, with their saved
// attributes, semi-attributes, temps, object data, motives, person data and script stack
// (each frame with its own stack object).
LotWorldReport buildWorld(const content::Lot& lot, CodeSource& code, World& world);

// Makes a neighbor for the Sim type `guid`, an adult with nothing else set, which isn't saved. Returns
// its id, or nothing without a neighborhood.
constexpr std::int16_t kTypeNeighborLifeStage = 19;
std::optional<std::int16_t> addTypeNeighbor(World& world, std::uint32_t guid);

// Whether a Sim takes person data `index` from its neighbor and a save gives it back. The rest only counts on
// the lot.
bool sharedWithNeighbor(std::size_t index);

// Whether Sims walk through it: its data 8 has bit 0x04 or 0x10, or it is a Sim with person data 0x44 bit
// 0x08, such as a ghost. A Sim like that still stops an object being placed.
bool passesOthers(const SimObject& object);
// Whether nothing stops the Sim: passesOthers, or person data 0x44 bit 0x02.
bool meetsNothing(const SimObject& sim);

// Copies a Sim's shared person data to its neighbor, so the next save writes it.
void giveToNeighbor(World& world, const SimObject& sim);

// Gives a Sim the id of its neighbor (person data 0x1F) and the person data they share.
void takeNeighborPersonData(SimObject& sim, std::int16_t id, std::span<const std::int16_t> data);

// Links each loaded Sim to the neighbor with its GUID (see takeNeighborPersonData). This is
// what gives the Sims of a lot placed with its household their neighborhood ids. A Sim with no
// neighbor keeps what it was saved with. Values an older NeoTS2 lost are brought back first.
void linkSimsToNeighbors(World& world);

// Gives each person type (OBJD type 2) without a neighbor a new one, as the game does at each
// neighborhood load, so an NPC a script makes later (Rod Humble) has a neighbor id. Ids are given
// in our definition order (the game's order is not known yet). The neighbor holds only life stage
// 19 (person data 0x3A), as the game's do.
void addTypeNeighbors(World& world, CodeSource& code);

// Gives an object of `type` the state it was saved with, as the game's object reader loads it:
// attributes, semi-attributes, object data, temps, token, arrays, material names, slots, effects
// and a Sim's motives and person data. Not its place, stack or animations. Returns what didn't fit.
std::vector<std::string> applySavedState(SimObject& object, const xobj::SavedObject& state, CodeSource& code, const ObjectType& type);

// The lot's platform regions as World::platformRegion reads them, or none when the lot has no
// region grid. The lookup keeps its own copy of the grid.
World::PlatformRegion platformRegions(const content::Lot& lot);

// The lot's road and sidewalk tiles, by storey (0 the ground's) and tile. Keeps a copy of their grid.
// Empty for a lot without one.
World::LockedTile lockedTiles(const content::Lot& lot);

// Sets every neighbor's family number (person data 0x3D) from the family member lists, 0 for a
// neighbor in no family. A Sim two families list takes the higher id. The game's order is not known yet.
void repairFamilyNumbers(SavedNeighborhood& hood);

// The neighborhood's neighbors and relationships, ready to share between worlds. As the game loads
// a neighborhood it drops every neighbor whose Sim isn't a person (OBJD type 2) or a family-tree-only
// Sim (type 0x11), its type unknown included, with its relationships both ways and its family ties.
// Wants saved by an older game take the numbers they lack from `wantDefs`, as the game's load does.
// `all` are the Neighborhoods folder's identities in the order the game adds them
// (content::neighborhoodRecords). The first of each prefix starts its list. A later main
// neighborhood (type 1) takes the head and puts the one it replaces at the end, and any other is
// added at the end. `names` are the neighborhoods' names by id.
std::shared_ptr<const SavedNeighborhood> savedNeighborhood(const content::Neighborhood& hood, CodeSource& code,
                                                          std::vector<nhoodid::NeighborhoodId> all = {},
                                                          const content::WantDefinitions* wantDefs = nullptr,
                                                          std::map<std::int32_t, std::string> names = {});

} // namespace ts2::sim
