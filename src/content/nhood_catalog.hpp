#pragma once

#include "content/install.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ts2::content {

// An entry of the neighborhood object catalog: the model it shows ("<model>_cres"), its catalog
// section ("flora", "stone", "landmark", "effects", "misc"), and how a lot placed over it treats it:
// whether it may stand on a lot ("allowedinlot") and whether placing a lot takes it away
// ("removeonlotplop"). Every shipped entry has both. An entry without them is taken as allowed and
// kept, as the game's default is not known yet. The decorations bin's tool also reads whether it may
// stand on a road ("allowedonroad", no when missing) and the ground it needs ("placementsurface":
// 0 land, 1 water, 2 either, taken as 0 when missing, as the game's default is not known yet).
struct NeighborhoodObjectType {
    std::string model;
    std::string sort;
    bool allowedOnLot = true;
    bool removedByLot = false;
    bool allowedOnRoad = false;
    std::uint32_t surface = 0;
};

// The neighborhood object catalog by guid: TSData/Res/Catalog/CANHObjects of every product, then the
// entries in the chosen Downloads (addDownloads). Later products override earlier ones and Downloads
// override them all.
std::map<std::uint32_t, NeighborhoodObjectType> neighborhoodObjectTypes(const std::vector<Product>& products);

// A decoration the neighborhood's decorations bin lists: its catalog sort (0 flora, 1 stone,
// 2 landmark, 3 effects, 4 misc) and its name and description from its string set, in the game's
// language. The description is empty when the entry has none. `pictureGroup` and `picture` name
// the UI image the entry gives as its own picture ("thumbnailgroupid", "thumbnailinstanceid"), 0
// when it names none.
struct DecorationEntry {
    std::uint32_t guid = 0;
    int sort = 0;
    std::string name, description;
    std::string model;  // the model its picture is drawn from when the cache has none
    std::uint32_t pictureGroup = 0, picture = 0;
    std::filesystem::path custom;  // the Downloads package it came from, empty for the game's own
};

// The decorations the bin lists, in the game's catalog order: the newest product first, each
// package's entries in file order, a guid listed once where it comes first. Entries with
// "showincatalog" 0 and entries of an unknown sort are left out. Downloads entries come after the
// install's, though where the game lists them is not known yet.
std::vector<DecorationEntry> decorationCatalog(const std::vector<Product>& products);

} // namespace ts2::content
