#pragma once

#include "content/resource_index.hpp"
#include "scene/assets.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace ts2::scene {

// The Downloads skin tones and makeup, by the family (a GUID, lower case) a face names them by.
using DownloadOverlays = std::multimap<std::string, const content::ResourceIndex::Resource*>;
DownloadOverlays downloadOverlays(content::ResourceIndex& downloads);

// The numbers of the Downloads packages a Sim's looks come from: for each part it wears in the outfit
// it is in and in the 0x80 outfits, the part, its model, shapes, materials and overrides, and the
// overlays on its face. Each is there once. Clothes only owned or worn in other outfits are left out.
std::vector<std::size_t> simContent(Assets& assets, const std::filesystem::path& characterFile, const content::ResourceIndex& downloads,
                                    const DownloadOverlays& overlays);

} // namespace ts2::scene
