#pragma once

#include "formats/dbpf_writer.hpp"
#include "formats/neighbor_remap.hpp"

#include <cstdint>
#include <stdexcept>
#include <span>
#include <vector>

namespace ts2::sim {

constexpr std::uint32_t kGuidTableType = 0x47746162;  // "Gtab", instance 1
constexpr std::uint32_t kSignatureType = 0x45585069;  // holds the bytes "sig", instance 2
constexpr std::uint32_t kRemapInstance = 2;

// A lot's GUID table: 64 zero bytes, "batG", version 0x55, a zero, then the count and each copied
// Sim's template GUID and new GUID, by template GUID taken as a signed number.
std::vector<std::uint8_t> writeGuidTable(const neighbor_remap::Pairs& guids);

// The lot file one of a template's lots becomes in the neighborhood's Lots folder, as the game makes
// it from the template's (<template>/Lots/<id>_Lot<n>.package): the file copied, then the GUID table,
// "sig" and the remap tables `tables` added and the package saved in place. Every resource keeps its
// place and bytes. The new ones go where the game's package writer puts them, then a new compression
// directory, index and hole list, with the old directory and index left as holes.
// `ownGroup` is the group the game's resource manager gave the new file (see largeIndexOrder), which
// only changes the index's order.
// Throws std::runtime_error for a file that is not a DBPF 1 package with index 7.1 or 7.2, looks
// broken or has no compression directory, and TemplateLotCompacts when it would have so many holes
// that the game would compact it, which is not known yet.
struct TemplateLotCompacts : std::runtime_error {
    using std::runtime_error::runtime_error;
};
std::vector<std::uint8_t> copyTemplateLot(std::span<const std::uint8_t> tmpl, std::uint32_t ownGroup, const neighbor_remap::Tables& tables);

// Whether a template lot already holds a GUID table, as two University template lots do.
bool hasGuidTable(const dbpf::PackageImage& lot);

// The resources of a template lot's copy, for a copy that can't be saved in place as copyTemplateLot
// does it: one whose template already holds a GUID table, or one the game compacts. Every resource
// is as it is, the GUID table holds the template's pairs (if it has one) and the new ones together,
// and "sig" and the remap tables are added. Throws std::runtime_error for a GUID table that can't be
// read.
dbpf::PackageImage copyTemplateLotWhole(const dbpf::PackageImage& lot, const neighbor_remap::Tables& tables);

} // namespace ts2::sim
