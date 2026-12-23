#pragma once

// A lot placed empty from the lots bin has a lot package with nothing in it. The first time it is
// entered, the game builds it from a lot template (TSData/Res/LotTemplates): the template turned to
// the lot's own facing, its lot info from the neighborhood's description, its ground following the
// neighborhood's terrain and a road strip along each road side. The lot is then loaded and saved
// as any other.

#include "content/install.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/lot_description.hpp"
#include "sim/lot_move.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

// Whether the game has never entered a lot: its package holds no world database record (cWorldDB),
// which every lot gets when it is first built.
bool neverEntered(const dbpf::PackageImage& lot);

// The name of the template a lot is built from: by its type (and the beach flag 0x80), then its
// width and depth in tiles, swapped when its own facing is odd. "LotTemplate20x30" for a 2 by 3
// residential lot facing 0.
std::string lotTemplateName(const nhood::LotInfoRecord& own);

// The newest pack's copy of a template. Empty when no pack has one.
std::optional<std::filesystem::path> findLotTemplate(const std::vector<content::Product>& products, const std::string& name);

// Builds lot `lot` of the neighborhood from its template's package, as the game does on first
// entry: every grid turned to the lot's own facing, the floors cleared and a road strip laid along
// each road side, the ground heights taken from the neighborhood terrain and smoothed, the water
// level half a unit under the ground, the lot texture's canvas from the description, the objects
// turned with the lot and the lot info taken from the description. The records the game writes on
// the lot's first save that the template lacks or holds at older versions are added as the game
// writes them. A beach lot's ground goes down to the sea on the side across from its front. `firstSeason` is
// firstQuadrantSeason of the lot's neighborhood, for the lot's weather record. `europeanRoads` picks the
// European crosswalks. Empty with `why` set for a template that can't be read.
std::optional<dbpf::PackageImage> firstEntryPackage(const dbpf::PackageImage& lotTemplate, std::int32_t lot, const MoveHood& hood, bool europeanRoads,
                                                    std::optional<std::int32_t> firstSeason, std::string& why);

// The season of quadrant 0 of the neighborhood whose package this is (its identity record
// 0xAC8A7A2E), which a new lot's weather record starts in. Empty when the package has no such record.
std::optional<std::int32_t> firstQuadrantSeason(const dbpf::PackageImage& hood);

} // namespace ts2::sim
