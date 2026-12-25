#pragma once

#include "content/lot.hpp"
#include "content/resource_index.hpp"
#include "formats/sims2pack.hpp"

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace ts2::content {

// Whether a floor tile (`wall` false) or a wall of the lot has the covering with this GUID.
[[nodiscard]] bool usesCovering(const Lot& lot, bool wall, std::uint32_t guid);

// Whether a wall of the lot is this kind of fence or half wall, by its GUID.
[[nodiscard]] bool usesFence(const Lot& lot, std::uint32_t guid);

// Whether the terrain paint with this texture name shows anywhere on the lot's ground.
[[nodiscard]] bool hasGroundPaint(const Lot& lot, const std::string& texture);

sims2pack::PackedFile packedDownload(const ResourceIndex& downloads, std::size_t package, const std::string& type);

// The Downloads packages of a lot's patterns, roof patterns, terrain paints that show, fences and
// objects, with every recolour of those objects, used on the lot or not. Each package is there once,
// as what it was first found to be. Recolours of objects that aren't custom content, Sims and global
// Sim objects (object data 0x2A) are left out. `downloads` holds only the Downloads packages. Throws
// once `stop` is set.
std::vector<sims2pack::PackedFile> lotContent(const Lot& lot, const ResourceIndex& downloads, const std::atomic<bool>& stop);

} // namespace ts2::content
