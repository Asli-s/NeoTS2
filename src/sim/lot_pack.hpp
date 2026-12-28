#pragma once

#include "content/resource_index.hpp"
#include "formats/dbpf_writer.hpp"
#include "sim/lot_move.hpp"
#include "sim/lot_pack_household.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace ts2::scene {
class Assets;
}

namespace ts2::sim {

struct HouseholdSource {
    const dbpf::PackageImage* mainHood = nullptr;            // as saved, with every household
    std::vector<std::filesystem::path> characterFiles;
    std::vector<std::uint8_t> picture;                       // a PNG, empty for none
    scene::Assets* assets = nullptr;
    std::vector<OwnedLot> ownedLots;
};

// Packs a lot and its custom content into a new Sims2Pack at `target`, with its household when
// `household` is given. `downloads` holds only the Downloads packages. Returns how many packages of
// custom content went in. Throws when it can't or `stop` is set, and then there is no file.
std::size_t packageLot(const std::filesystem::path& lotFile, const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id,
                       std::uint8_t language, content::ResourceIndex& downloads, const HouseholdSource* household, const std::filesystem::path& target,
                       const std::atomic<bool>& stop);

} // namespace ts2::sim
