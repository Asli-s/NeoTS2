#pragma once

#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// What a pack's sub-neighborhood file takes from the neighborhood it joins, the first time the game
// opens that neighborhood with the pack installed.
struct SubNeighborhoodPlace {
    std::string mainId;           // the neighborhood it joins ("N001")
    std::int32_t number = 0;      // its neighborhood number: the first one no neighborhood of the save folder has
    std::uint32_t newestPack = 0; // the newest installed pack's number (17, Mansion & Garden Stuff)
    std::string templateId;       // the template it is made from ("P001"), which its info record names
    std::uint32_t type = 4;       // its neighborhood type: 2 a University, 3 a downtown, 4 a suburb, 5 to 7 a vacation place
    // The pack its info record names. 0 keeps the template's, as a pack's suburb does. One made in a
    // dialog takes the dialog's.
    std::uint32_t pack = 0;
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

void moveLotOwners(dbpf::PackageImage& made, const std::map<std::int32_t, std::int32_t>& lotIds,
                   const std::map<std::int16_t, std::int16_t>& neighborIds);

// How one of a template's Sims joins the neighborhood.
struct TemplateSimCopy {
    std::string fileName;    // its character file's new name, without ".package" ("N001_User00171")
    std::uint32_t guid = 0;  // its new GUID
    bool specialFamily = false;  // its family in the neighborhood is 0x7FFF, 0x7FFE or 0x7FFC
    // The random first name and surname it gets in each of the game's languages (language - 1), when
    // getsRandomName says so. Empty keeps its names.
    std::vector<std::pair<std::string, std::string>> newNames;
};

// Whether a template Sim joining a family 0x7FFF, 0x7FFE or 0x7FFC gets a random first name and
// surname, from its character file: when its definition's field 0x30 is 0 (role NPCs have it set
// and keep their names). The game puts a title before the first name of the Professor and the Count
// (their template GUID in fields 0x46 and 0x47), which is not known yet, so they keep their names.
// The names come from Live.package's tables like Make New Character's: 0x96 or 0x97 for a man's or
// woman's first name, 0x98 or 0xCC for the surname (0xEA, 0xEB, 0xEC, 0xED for pets), one row of
// each drawn and taken in every language (see inEveryLanguage). Throws std::runtime_error for a file
// without a definition.
bool getsRandomName(const dbpf::PackageImage& file);

// Makes the character file one of a template's Sims gets in the neighborhood it joins, from the
// template's (<template>/Characters/<id>_User<n>.package), as the game does: every resource as it
// is, but its catalog strings written again, its definition named "<new file> - <first name>" with
// the new GUID at the newest version, and the installed packs record. The catalog strings lose
// their table name and take language 1's descriptions, and a Sim of a special family gets every
// language. With new names, each language's first text takes the first name and its third the
// surname, and the definition takes the new first name. Throws std::runtime_error for a file whose
// definition or strings can't be read, or new names for a Sim of no special family or with fewer
// than three texts.
dbpf::PackageImage copyTemplateCharacter(const dbpf::PackageImage& file, const TemplateSimCopy& copy,
                                         std::span<const std::uint8_t> installedPacks);

} // namespace ts2::sim
