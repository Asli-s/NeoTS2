#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

// What a pack's sub-neighborhood file takes from the neighborhood it joins, the first time the game
// opens that neighborhood with the pack installed.
struct SubNeighborhoodPlace {
    std::string mainId;           // the neighborhood it joins ("N001")
    std::int32_t number = 0;      // its neighborhood number: the first one no neighborhood of the save folder has
    std::uint32_t newestPack = 0; // the newest installed pack's number (17, Mansion & Garden Stuff)
    // The template's lot ids and the ids its lots take in the neighborhood.
    std::map<std::int32_t, std::int32_t> lotIds;
    // The object types the game holds type attributes for (TATT), each with its number of them
    // (object data 0x5A). Every one the template lacks is added with that many zero values.
    std::map<std::uint32_t, std::uint16_t> typeAttributes;
    // The installed packs record (0xEBFEE342) the game writes into every package it saves.
    std::vector<std::uint8_t> installedPacks;
};

// Makes a pack's sub-neighborhood file from the pack's neighborhood template package
// (TSData/Res/NeighborhoodTemplate/<id>/<id>_Neighborhood.package), as the game does: the template's
// resources as they are, but its neighborhood record (newest version, its household and Sim
// inventories gone to the neighborhood it joins, its lots' under their new ids), its objects record
// and type attributes at the newest version, its info record naming the neighborhood it joins, its
// terrain's corner bytes zero, and the installed packs record. Its lots' descriptions take their new
// ids at the newest version, and their string tables (0x8000 + the id) move with them. Throws
// std::runtime_error for a template whose records can't be read.
dbpf::PackageImage makeSubNeighborhood(const dbpf::PackageImage& tmpl, const SubNeighborhoodPlace& place);

} // namespace ts2::sim
