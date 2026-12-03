#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>

namespace ts2::sim {

// How one pack's neighborhood template's Sims join the neighborhood, the first time the game opens it
// with the pack installed.
struct TemplateSims {
    // Each template Sim the neighborhood gets: its template neighbor id and its id in the neighborhood.
    // A copied Sim takes a new id. A Sim the neighborhood already has (the same GUID, such as the
    // shared service NPCs) keeps the neighborhood's.
    std::map<std::int16_t, std::int16_t> ids;
    // The copied Sims' new GUIDs, by template neighbor id. A Sim in `ids` but not here is one the
    // neighborhood already has.
    std::map<std::int16_t, std::uint32_t> guids;
    // Each template household's id in the neighborhood.
    std::map<std::int16_t, std::int16_t> families;
};

// Merges one template's Sims into `hood`, the neighborhood package, as the game does. The templates go
// in in pack order, oldest first, as a later one changes what an earlier one wrote.
// - A copied Sim gets the template's description at the newest version, its household number (person
//   data 0x3D) and relationship list mapped, and its DNA, data tables and wants (Sim ids mapped).
// - A Sim the neighborhood already has takes the template's person data, data tables and wants, and
//   adds the template's relationships to its list. So the last template holding it wins.
// - Every template relationship between two Sims the neighborhood gets is copied when the first one
//   lists the second.
// Not known yet: why the game leaves out the relationships of two Bon Voyage Sims (template ids 69
// and 74) with the shared NPCs, ten records and two entries of each NPC's list, which this keeps.
// Throws std::runtime_error for a template record that can't be read or a Sim the neighborhood
// should already have and lacks.
void mergeTemplateSims(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims);

} // namespace ts2::sim
