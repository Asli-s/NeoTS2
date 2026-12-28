#include "sim/lot_pack.hpp"

#include "content/lot.hpp"
#include "content/lot_content.hpp"
#include "formats/long_path.hpp"
#include "formats/sims2pack.hpp"
#include "scene/assets.hpp"
#include "scene/sim_content.hpp"
#include "sim/lot_pack_household.hpp"
#include "sim/lot_place.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

namespace {

sims2pack::PackedFile segment(std::string name, std::string type, const dbpf::PackageImage& image) {
    sims2pack::PackedFile file;
    file.name = std::move(name);
    file.type = std::move(type);
    file.bytes = dbpf::writeImage(image);
    dbpf::verifyImage(file.bytes, image);
    file.size = file.bytes.size();
    file.identity = sims2pack::identify(image);
    return file;
}

} // namespace

std::size_t packageLot(const std::filesystem::path& lotFile, const MoveHood& hood, const dbpf::PackageImage& hoodPackage, std::int32_t id,
                       std::uint8_t language, content::ResourceIndex& downloads, const HouseholdSource* household, const std::filesystem::path& target,
                       const std::atomic<bool>& stop) {
    std::ifstream in(files::longPath(lotFile), std::ios::binary);
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    auto lot = dbpf::readImage(bytes);
    if (const std::string problem = prepareLotForPack(hood, hoodPackage, id, language, lot); !problem.empty()) {
        throw std::runtime_error(problem);
    }
    std::vector<sims2pack::PackedFile> files;
    files.push_back(segment("lotSegmentForUpload.sims", "Lot", lot));
    auto content = content::lotContent(content::loadLot(lotFile), downloads, stop);
    std::size_t packages = content.size();
    std::move(content.begin(), content.end(), std::back_inserter(files));

    if (household != nullptr) {
        const PackedHousehold packed = packHousehold(*household->mainHood, id, language, household->characterFiles, household->picture, stop, PackFor::File,
                                                     household->ownedLots);
        files.push_back(segment("familySegmentForUpload.sims", "Family", packed.family));
        const auto overlays = scene::downloadOverlays(downloads);
        std::set<std::string> there;  // checksums: two Sims' same hair is packed once
        for (const PackedSim& sim : packed.sims) {
            if (stop) {
                throw std::runtime_error("stopped");
            }
            for (const std::size_t package : scene::simContent(*household->assets, sim.file, downloads, overlays)) {
                auto file = content::packedDownload(downloads, package, "SimSkin");
                if (there.insert(file.identity.checksum).second) {
                    files.push_back(std::move(file));
                    ++packages;
                }
            }
            files.push_back(segment(std::format("characterSegmentForUpload_{:08x}.sims", sim.guid), "Person", sim.character));
        }
    }
    sims2pack::write(target, files);
    return packages;
}

} // namespace ts2::sim
