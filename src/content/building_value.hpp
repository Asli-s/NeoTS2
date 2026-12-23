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

// What one tile or wall side with a covering adds to its room's score: its price times its
// niceness multiplier, and what it takes away.
struct CoveringWorth {
    float niceness = 0;
    float crapScore = 0;
};

// What the build catalog charges for the parts of a building, and what else it holds of its coverings.
struct BuildingPrices {
    std::map<std::uint32_t, std::int32_t> wallStyles;  // wall styles by id, fences and half walls by GUID
    std::map<std::int32_t, std::int32_t> platforms;    // decks, foundations and pools by product id
    std::map<std::uint32_t, std::int32_t> wallCoverings, floorCoverings;  // by GUID
    std::map<std::uint32_t, CoveringWorth> wallWorths, floorWorths;       // by GUID
    // Every floor pattern's walking cost and surface, by the name lots give it in lower case: a script's
    // pattern name or a GUID in hex. See BuildScripts::floorRoutingCosts and floorSurfaces.
    std::map<std::string, float> floorRoutingCosts;
    std::map<std::string, std::string> floorSurfaces;
    // Every terrain paint's sound underfoot. See BuildScripts::groundSounds and addGroundSounds.
    std::map<std::string, std::string> groundSounds;
    std::int32_t stairRailing = 0;  // one modular stair piece's railing
};

BuildingPrices loadBuildingPrices(const std::filesystem::path& install, const std::vector<Product>& products, const BuildScripts& scripts);

// The floor patterns of a lot's quarter tiles. The lot has to outlive it.
class FloorQuarters {
public:
    explicit FloorQuarters(const Lot& lot);
    // Levels and tiles count from the lot's first, as its grids do. 0 for bare ground and for a hole
    // such as a stairwell.
    std::uint16_t pattern(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter) const;
    // The same with what is left under a hole.
    std::uint16_t laid(std::int32_t level, std::int32_t x, std::int32_t y, std::size_t quarter) const;

private:
    const array3d::Array3D* floors_;
    const array3d::Array3D* solid_;
};

// The building part of a lot's value: each wall, half wall and fence, with the coverings on both sides
// where they may be painted, then a quarter of each floor quarter's covering and of the deck,
// foundation or pool under it. A wall counts when a tile beside it is on the lot and isn't locked,
// and a quarter when its tile isn't locked. Fence arches and the floor of a split-level platform count
// nothing, while its sides count as walls. None when the lot's bounds or walls couldn't be read.
std::optional<std::int32_t> buildingValue(const Lot& lot, const BuildScripts& scripts, const BuildingPrices& prices);

// Whether the lot has any wall, half wall or fence, or a floor or pool on a tile that isn't locked.
bool hasBuilding(const Lot& lot, const BuildScripts& scripts);

} // namespace ts2::content
