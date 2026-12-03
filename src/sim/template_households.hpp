#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>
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
};

// The order the game makes a template's households in: first the ones it makes anew (every ordinary
// one, and the special ones `hood` lacks), in the order their records lie in the template file, then
// the ones `hood` already has (household 0 and the special ones an earlier pack made) by id.
// Throws std::runtime_error for a household record of the template with an id out of range.
std::vector<std::int16_t> templateHouseholdOrder(const dbpf::PackageImage& tmpl, const dbpf::PackageImage& hood);

// Merges one template's households into `hood`, the neighborhood package, as the game does, and gives
// each template household's id in the neighborhood. Call it before mergeTemplateSims, with the
// templates in pack order.
// - Every household record of the neighborhood is written at version 0x55, with value 8 set to 1.
// - An ordinary household takes the next free id, with the template's record, the next running number,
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
