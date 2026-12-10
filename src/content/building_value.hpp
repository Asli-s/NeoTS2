#pragma once

#include "content/build_scripts.hpp"
#include "content/install.hpp"
#include "content/lot.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <vector>

namespace ts2::content {

// What the build catalog charges for the parts of a building.
struct BuildingPrices {
    std::map<std::uint32_t, std::int32_t> wallStyles;  // wall styles by id, fences and half walls by GUID
    std::map<std::int32_t, std::int32_t> platforms;    // decks, foundations and pools by product id
    std::map<std::uint32_t, std::int32_t> wallCoverings, floorCoverings;  // by GUID
    std::int32_t stairRailing = 0;  // one modular stair piece's railing
};

BuildingPrices loadBuildingPrices(const std::filesystem::path& install, const std::vector<Product>& products, const BuildScripts& scripts);

// The building part of a lot's value: each wall, half wall and fence, with the coverings on both sides
// where they may be painted, then a quarter of each floor quarter's covering and of the deck,
// foundation or pool under it. A wall counts when a tile beside it is on the lot and isn't locked,
// and a quarter when its tile isn't locked. Fence arches and the floor of a split-level platform count
// nothing, while its sides count as walls. None when the lot's bounds or walls couldn't be read.
std::optional<std::int32_t> buildingValue(const Lot& lot, const BuildScripts& scripts, const BuildingPrices& prices);

// Whether the lot has any wall, half wall or fence, or a floor or pool on a tile that isn't locked.
bool hasBuilding(const Lot& lot, const BuildScripts& scripts);

} // namespace ts2::content
