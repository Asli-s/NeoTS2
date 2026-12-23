#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <vector>

namespace ts2::sim {

// How one pack's neighborhood template's households join the neighborhood, the first time the game
// opens it with the pack installed.
struct TemplateHouseholds {
    // The template's household ids in the order the game makes them (see templateHouseholdOrder).
    // Each household it makes takes the next running number (household value 4).
    std::vector<std::int16_t> order;
    // The id 7 each ordinary household (ids 1 to 31,999) takes, by template id. The game hands them
    // out from the count it gives new Sims their GUIDs from.
    std::map<std::int16_t, std::uint32_t> ids7;
    // The new GUIDs of the template's copied Sims, by template household id, in the order the Sims
    // were copied.
    std::map<std::int16_t, std::vector<std::uint32_t>> members;
    // The ordinary households without members in the neighborhood file as it was read (see
    // unloadedHouseholds). The game doesn't load them, so their ids are free.
    std::set<std::int16_t> unloaded;
    // The template's lot ids and the new ids its lots take. A household's lot and current lot move
    // with their lot, as the game moves them.
    std::map<std::int32_t, std::int32_t> lots;
};

// The ids of the ordinary households of `hood` without members.
std::set<std::int16_t> unloadedHouseholds(const dbpf::PackageImage& hood);

// The order the game makes a template's households in: first the ones it makes anew (every ordinary
// one, and the special ones `hood` lacks), in the order their records lie in the template file, then
// the ones `hood` already has (household 0 and the special ones an earlier pack made) by id.
// Throws std::runtime_error for a household record of the template with an id out of range.
std::vector<std::int16_t> templateHouseholdOrder(const dbpf::PackageImage& tmpl, const dbpf::PackageImage& hood);

// Whether a sub-neighborhood made from a template brings one of the template's households into the
// neighborhood. `ofType` is how many sub-neighborhoods of its type the neighborhood has, with it.
// - A University brings its own households each time, but the townies (0x7FFF) only with the first,
//   its staff (0x7FFE) only while the neighborhood has fewer than 50 for each University, and never a
//   household 0x7FFC. `staff` counts the neighborhood's household 0x7FFE Sims that are young adults
//   and not unlinked.
// - A downtown or a vacation place brings its households only when it is the first of its type.
// - A suburb or a shopping district always brings them.
// One made from a city (`custom`) takes the households of a template like it, but not those that live
// there: a University's own, or any of a shopping district's.
// The Sims of a household left out aren't copied.
bool bringsTemplateHousehold(std::uint32_t type, std::int16_t household, int ofType, int staff, bool custom = false);

// Merges one template's households into `hood`, the neighborhood package, as the game does, and gives
// each template household's id in the neighborhood. Call it before mergeTemplateSims, with the
// templates in pack order.
// - Every household record of the neighborhood is written at version 0x55.
// - An ordinary household takes the first id no household has, or one of `unloaded` (whose record is
//   written over), with the template's record, the next running number,
//   its new id 7 and its copied Sims as members. Its name table holds only language 1's name and
//   description, with no table name and no descriptions. A wardrobe left at that id first goes (see
//   dropWardrobe).
// - Household 0, the one of Sims in none, stays as it is.
// - A special household (id 32,000 and up) the neighborhood already has keeps its record and
//   gains the copied Sims as members. Its name table keeps every language but language 1, which takes
//   the template's texts. One the neighborhood lacks is made with its id as an ordinary one is.
// - A household loaded from the template has its last saved funds set to its funds.
// Throws std::runtime_error for a template household record that can't be read or no free id left.
std::map<std::int16_t, std::int16_t> mergeTemplateHouseholds(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl,
                                                             const TemplateHouseholds& households);

} // namespace ts2::sim
