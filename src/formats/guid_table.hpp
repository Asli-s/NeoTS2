#pragma once

#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace ts2::guid_table {

// A lot's GUID table (types::kGuidTable, instance 1), which the game writes into each lot it copies
// from a template: pairs of a template Sim's GUID and the GUID its copy took. Laid out as 64 zero
// bytes, "batG", the version, a word, the count and the pairs.
using Pairs = std::vector<std::pair<std::uint32_t, std::uint32_t>>;

// Throws on a broken table.
Pairs parse(std::span<const std::uint8_t> data);

// The GUID `guid` becomes, as the game looks it up when it reads the lot's object types: a pair
// whose first GUID matches gives its second, and the lookup goes on from there, each pair used once.
// A GUID no pair names stays as it is.
std::uint32_t map(const Pairs& pairs, std::uint32_t guid);

} // namespace ts2::guid_table
