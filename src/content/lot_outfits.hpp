#pragma once

#include "formats/scenegraph.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ts2::content {

// An outfit saved with a lot: a work outfit its business gives employees. It is age data as a
// Sim's character file holds it: properties and the resources they name by number.
struct LotOutfit {
    std::map<std::string, std::string> properties;
    std::vector<scenegraph::Link> references;
    bool made = false;  // made since the lot loaded, so a save writes it
};

// A lot's outfits by number, from 1. A Sim's person data 0x69 holds the number of its work outfit.
using LotOutfits = std::map<std::uint32_t, LotOutfit>;

} // namespace ts2::content
