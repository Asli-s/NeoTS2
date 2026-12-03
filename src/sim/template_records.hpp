#pragma once

#include "formats/dbpf_writer.hpp"
#include "sim/template_sims.hpp"

#include <cstdint>
#include <functional>

namespace ts2::sim {

// Merges what else one template brings into `hood`, the neighborhood package, after its households
// and Sims (see mergeTemplateHouseholds and mergeTemplateSims), as the game does:
// - The neighborhood record is written at its newest version. Each template household and Sim the
//   neighborhood gets takes the template's inventory in place of its own (a new ordinary household an
//   empty one when the template has none), with the ids inside mapped:
//   a token's GUID when it is a copied Sim's, a memory's Sim ids and GUID, a pregnancy's other parent
//   and every Sim of a lot export token (-1 for one the neighborhood does not get). A token of an
//   object the game lacks is left out, and so is a memory flagged 0x4.
// - The family ties gain the copied Sims' ties, with the ids mapped, in neighbor id order.
// - The DNA index gains the copied Sims, and the counter new neighbor ids start from moves past them.
// Throws std::runtime_error for a record that can't be read.
// Whether the game has the object a token names (by GUID).
using ObjectExists = std::function<bool(std::uint32_t)>;

void mergeTemplateRecords(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const TemplateSims& sims, const ObjectExists& objectExists);

} // namespace ts2::sim
