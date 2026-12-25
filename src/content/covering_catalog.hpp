#pragma once

#include "content/covering_colors.hpp"
#include "content/install.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ts2::content {

// A wall or floor covering as Build mode's catalog lists it, from its pattern property set (XOBJ
// resource 0xCCA8E925 in each product's Catalog/Patterns packages).
struct Covering {
    CoveringKind kind = CoveringKind::Floor;
    std::uint32_t guid = 0;
    std::string subsort;  // the catalog button's name: "brick", "lino", "paint" and so on
    std::string name, description;
    std::string filename;  // the catalog lists coverings by this, ignoring case
    int cost = 0;
    // What a room's score makes of it: its price counts this many times, and `crapScore` is taken away.
    float nicenessMultiplier = 1;
    float crapScore = 0;
    // What walking a tile of a floor costs a route, and what it sounds like underfoot.
    float routingCost = 1;
    std::string surfaceType;
    std::filesystem::path custom;  // the Downloads package that holds it, empty for the game's own
};

// The coverings the catalog shows, in its order: by file name, ignoring case. A later product's
// covering takes the place of an earlier one with the same GUID. Those with showincatalog 0 (pool
// siding and the like) or deprecated set are left out unless `hidden` is true, and so is anything
// that can't be read.
std::vector<Covering> loadCoverings(const std::vector<Product>& products, bool hidden = false);

// Adds what each terrain paint sounds like underfoot, from its property set (resource 0x4DCADB7E in
// each product's Catalog/Patterns packages, then in Downloads), by its name in lower case. A set
// without a soundsuffix is silent. It takes the place of what `sounds` had under that name.
void addGroundSounds(const std::vector<Product>& products, std::map<std::string, std::string>& sounds);

// A terrain paint as Build mode's Grass catalog lists it, from the same property sets.
struct CatalogGroundPaint {
    std::string name, description;
    std::string texture;  // the name the lot keeps it by
    int price = 0;
    std::filesystem::path custom;  // the Downloads package that holds it, empty for the game's own
};
// The terrain paints the catalog shows: custom ones first, then the newest product's first, and within
// a package in the order their data lies in the file. Those with showincatalog 0 or deprecated set are
// left out, and so is anything that can't be read.
std::vector<CatalogGroundPaint> loadGroundPaints(const std::vector<Product>& products);

// The name a covering's cached catalog picture is filed under: its GUID as 8 lower-case hex digits.
std::string coveringPictureName(std::uint32_t guid);

// A fence, half wall or roof pattern as its catalog lists it: a fence or roof property set (resource
// 0x2CB230B8 or 0xACA8EA06 in each product's Catalog/Patterns packages). Its name, description and
// price are strings 0, 1 and 2 of the string table the set names (stringsetgroupid, stringsetid).
struct CatalogFence {
    std::uint32_t guid = 0;  // the id of a script's fence or roof pattern
    std::string name, description;
    int price = 0;
    bool listed = true;  // whether the catalog shows it
    std::filesystem::path custom;  // the Downloads package that holds it, empty for the game's own
};

// The half walls the catalog shows (the sets with ishalfwall), in its order: the newest product's
// first, and within a package in the order their property sets' data lies in the file. Anything
// that can't be read is left out.
std::vector<CatalogFence> loadHalfWalls(const std::vector<Product>& products);

// The fences the Fences catalog shows, cheapest first. The game sorts `scriptFences` (fences.txt's)
// and then the sets without ishalfwall, the newest product's first as it numbers them and within a
// package in the order their data lies in the file, and leaves out those not listed unless `hidden`
// is true: greenhouse fences (isgreenhouse) and script fences marked notInCatalog. A set whose GUID
// came already is passed over. The fence arches the catalog lists after the fences aren't in this list.
std::vector<CatalogFence> loadFences(const std::vector<Product>& products, std::vector<CatalogFence> scriptFences, bool hidden = false);

// The roof patterns the Roof Patterns catalog shows, sorted as the fences are, but with the script's
// (roofPatterns.txt) after the sets before the sort.
std::vector<CatalogFence> loadRoofPatterns(const std::vector<Product>& products, std::vector<CatalogFence> scriptPatterns);

} // namespace ts2::content
