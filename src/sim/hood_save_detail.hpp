#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/ngbh.hpp"
#include "formats/propset.hpp"
#include "sim/genetics.hpp"

#include <cstdint>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ts2::sim {

class World;
struct Inventory;
enum class HoodPart;

namespace hoodsave {

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource);

// A neighbor's DNA (0xEBFEE33F) as the game writes a new one: genes 6, 2, 1, 3 and 5, each
// dominant then recessive. A pet's holds genes 3, 14, 7, 8, 12, 13, 9 and 10, its coat layer by layer
// (colour, mask, amount), 11 and the shape steps, then 15 and the mesh overlays. One born from two
// parents has its genes 6, 2, 1, 3 and 5 first, then 7 to 10, 12 to 15 and the lists. Empty for a
// genome holding another gene, whose place in that order is not known yet.
std::optional<std::vector<propset::Property>> dnaProperties(const Genome& genome, bool bornPet = false);

// Adds a description (0xAACE2EFB) for each neighbor made since the neighborhood loaded that the
// package has none of: its working copy of the person data, no relationships yet and both closing
// values 0, as the game's new ones have. The save then fills it like any other. Those in `leftOut` get none.
// Returns how many.
int addNewDescriptions(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut);

// Adds the DNA of each neighbor made since the neighborhood loaded, and of each parent a birth gave
// genes, that has no DNA record, and lists it in the DNA index (0x2C310F46). Returns how many.
int addNewDna(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut);

// Writes the DNA record of each neighbor whose genes changed since it was saved (changePetGenes) again.
// Returns how many.
int saveChangedDna(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut);

// Rewrites the family ties record (FAMT) with the ties the neighbors hold now: each listed Sim's
// ties, and a new entry, with the value 1 every game entry has, for a Sim that gained its first.
// The Sims in `leftOut` and every tie to them are left out. False when nothing changed or the
// record is of another version.
bool saveFamilyTies(dbpf::StoredResource& resource, const World& world, const std::set<std::int16_t>& leftOut);

// Rewrites the counter new neighbor ids start from (0xCC2A6A34). False when it did not change.
bool saveNeighborCounter(dbpf::StoredResource& resource, const World& world);

// Writes the group names that changed (string table 0x1F4) and the number the next group gets
// (0x0FDFB4F5), each made when the package has none. Returns how many names were written.
int saveGroups(dbpf::PackageImage& hood, const World& world);

// Keeps the list in ascending id order.
void putInventory(std::vector<std::pair<std::int16_t, ngbh::Inventory>>& list, std::int16_t id, const Inventory& inventory);

// Rewrites the neighborhood record (NGBH) with every inventory scripts used since it loaded, as the
// world holds it now (a birth takes the pregnancy token away). Each keyed list stays in ascending id
// order as the game keeps it, a new inventory going in by its id. The inventories of the neighbors
// in `leftOut` are left out. `part` Place writes only the inventories of lot `lotId` and of the lots
// `place` (see World::archiveOwner) places. A sub-neighborhood's lots are left out of the others.
// Returns how many inventories were written, 0 for a record of another version.
int saveInventories(dbpf::StoredResource& resource, const World& world, const std::set<std::int16_t>& leftOut,
                    HoodPart part, std::uint32_t lotId, std::int16_t place);

// Writes the wants record (SWAF) of every Sim whose want history is in use, but those in
// `leftOut`: its wants and fears without the empty places, its history in use, and the extra want
// and hold count it was loaded with, which NeoTS2 doesn't change yet. The game writes a record over
// the one it had without cutting it short, so a shorter record keeps the old bytes after it. A record
// of another version is left as it is. Returns how many were written.
int saveWants(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut);

// Writes the script data tables (0x3053CF74) of each neighbor a script used them for, but those in
// `leftOut`, as the game's neighborhood save does. Tables are written only when a script changed
// them since the neighborhood loaded, and a neighbor left with none loses its record. A neighbor
// whose tables no script used keeps its record as it is. Returns how many were written and removed.
std::pair<int, int> saveNeighborDataTables(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut);

} // namespace hoodsave
} // namespace ts2::sim
