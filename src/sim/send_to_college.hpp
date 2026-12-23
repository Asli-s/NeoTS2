#pragma once

#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/fcns.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// The most Sims sent at a time.
constexpr int kMostSentToCollege = 8;

// A teen the family bin's Send Sims to College offers.
struct CollegeBound {
    std::int16_t neighbor = 0;
    std::uint32_t guid = 0;
    bool household = false;  // of a household the player can play, not a townie
    std::int32_t brings = 0;  // the money it brings, its scholarships included
};

// The teens who can go, by neighbor id. A household's teen needs the lowest grade college takes, has
// to have its household at home and can't own its home as a business. A townie always can go.
// `tunings` is the game's list for families, null for its own values.
std::vector<CollegeBound> collegeBound(const content::Neighborhood& hood, const fcns::Tunings* tunings,
                                       const std::function<bool(std::uint32_t guid)>& hasCharacterFile);

struct SentToCollege {
    std::uint32_t household = 0;         // the one made for them
    std::set<std::uint32_t> left;        // the households they left
    std::set<std::int32_t> emptyHomes;   // homes left without anyone that another package places
};

// Makes a household for the student bin from Sims of the main neighborhood's package. Each leaves its
// own household, and a household left without members goes. `album` is the new household's story album.
// Throws std::runtime_error when the package can't take it, half changed and not to be saved.
SentToCollege sendToCollege(dbpf::PackageImage& main, const std::string& name, std::span<const CollegeBound> sims, std::uint32_t album);

// Marks those of `lots` a neighborhood's package places as moved out of, with no owner, and gives them.
std::set<std::int32_t> markMovedOut(dbpf::PackageImage& hood, const std::set<std::int32_t>& lots);

} // namespace ts2::sim
