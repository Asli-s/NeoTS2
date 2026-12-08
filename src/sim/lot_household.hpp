#pragma once

// Placing a lived-in lot from the lots bin: the lot catalog's house that was saved with its
// household, whose Sims and family join the neighborhood when the lot is placed.

#include "formats/dbpf_writer.hpp"
#include "sim/hood_first_load.hpp"
#include "sim/template_records.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

// Whether a lot catalog package holds a household (a family record).
bool holdsHousehold(const dbpf::PackageImage& catalog);

struct LotHouseholdInput {
    dbpf::PackageImage catalog;                   // LotCatalog/cx_<n>.package
    std::vector<dbpf::PackageImage> characters;   // its LotCatalog/cx_Character_cx_<n>_<guid>.package files
    std::int32_t lotId = 0;                       // the id the placed lot got
    std::string hoodId;                           // "N002"
    std::vector<std::string> characterFiles;      // the file names in the neighborhood's Characters folder
    std::vector<std::uint8_t> installedPacks;     // see installedPacksRecord
    ObjectExists objectExists;
};

struct LotHouseholdOutput {
    dbpf::PackageImage lot;  // the new lot file
    // The household's new character files, by name without ".package" ("N002_User00570").
    std::vector<std::pair<std::string, dbpf::PackageImage>> characters;
};

// Brings a catalog lot's household into `hood`, the neighborhood package, as the game does when the
// lot is placed: the lot package holds the household as a neighborhood template does, so it joins
// as a template's would (see mergeTemplateHouseholds, mergeTemplateSims, mergeTemplateRecords and
// mergeTemplateWardrobes), with these differences.
// - The Sims are copied in the order of their old GUIDs taken as signed numbers. Each takes the
//   next free neighbor id and a GUID of its own (one count each, not a batch of eight).
// - The family keeps its id 7. Its lot and current lot become the placed lot.
// - Each Sim's inventory comes from the lot (0xCDB8BDC4 at its id there).
// - The lot file is the catalog's (see catalogLotPackage) without the household's records, with the
//   GUID table gaining the Sims' old and new GUIDs and the exported tables written again at
//   instance 2 with the ids and GUIDs the Sims got.
// - The character files are made as a template's are (see copyTemplateCharacter), but each keeps
//   its own installed packs record.
// Not known yet: why the game writes some relationships again without the bytes past their values
// (two Sims' records in both directions in the one sample), which the reader never reads, so they
// are copied as they are. The first wardrobe entry's number is drawn from the GUID count, which the
// game draws earlier than the Sims' GUIDs, at a time not known yet.
// Throws std::runtime_error for a catalog lot without exactly one household or with records that
// can't be read, a Sim without a character file, or no free neighbor id left.
LotHouseholdOutput importLotHousehold(dbpf::PackageImage& hood, const LotHouseholdInput& in, const FirstLoadDraws& draws);

} // namespace ts2::sim
