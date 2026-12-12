#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <tuple>

namespace ts2::sim {

// A household's wardrobe in a neighborhood package: its collection (0x6C4F359D) and that
// collection's reference list (3IDR) at the household's id, and binary indexes (0x0C560F39), each
// with a reference list naming the collection and one outfit.
constexpr std::uint32_t kWardrobeType = 0x6C4F359D;
constexpr std::uint32_t kWardrobeEntryType = 0x0C560F39;

// The keys (type, group, instance) of the wardrobe `hood` keeps at `household`, as dropWardrobe takes them out. Empty when it
// has no collection.
std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> wardrobeKeys(const dbpf::PackageImage& hood, std::uint32_t household);

// Takes out the wardrobe `hood` keeps at `household`: the collection, its reference list and every
// binary index naming it, with their reference lists. The game does this for each household it
// makes, so a wardrobe a deleted household left behind at a reused id goes. Binary indexes naming a
// collection the package lacks stay, as the game finds a wardrobe's entries through its collection.
void dropWardrobe(dbpf::PackageImage& hood, std::uint32_t household);

// How one template's household wardrobes join the neighborhood. Not known yet: the counter the game
// numbers new entries from, so each wardrobe's first instance is given.
struct TemplateWardrobes {
    // The instance of each wardrobe's first entry, by template household id.
    std::map<std::int16_t, std::uint32_t> firstEntries;
};

// Copies the wardrobes of the template's households into `hood`, each at the id `households` gives
// (what mergeTemplateHouseholds returns), as the game does. The collection and its reference list
// are the template's. Each entry is the template's with its collection reference set to the new id,
// numbered on from the first instance, skipping instances in use, in the order of the outfits' keys.
// Not known yet: the sortindex the game gives each entry, which depends on where its package
// allocator puts every resource during the load, so the template's is kept. Also not known: the
// extra entries some wardrobes gain (outfits of type 0x0C1FE246).
// Throws std::runtime_error for an entry whose reference list can't be read.
void mergeTemplateWardrobes(dbpf::PackageImage& hood, const dbpf::PackageImage& tmpl, const std::map<std::int16_t, std::int16_t>& households,
                            const TemplateWardrobes& wardrobes);

} // namespace ts2::sim
