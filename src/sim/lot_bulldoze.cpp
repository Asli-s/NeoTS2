#include "sim/lot_bulldoze.hpp"

#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"

#include <algorithm>
#include <optional>

namespace ts2::sim {

namespace {

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

bool isLotDescription(const dbpf::ResourceKey& key, std::int16_t lot) {
    return key.type == nhood::kLotDescriptionType && key.instance == static_cast<std::uint32_t>(lot);
}

} // namespace

std::string removePlacedLot(dbpf::PackageImage& hood, std::int16_t lot) {
    if (std::none_of(hood.resources.begin(), hood.resources.end(), [&](const dbpf::StoredResource& r) { return isLotDescription(r.key, lot); })) {
        return "the lot is not in the neighborhood's package";
    }
    const auto record = std::find_if(hood.resources.begin(), hood.resources.end(), [](const dbpf::StoredResource& r) { return r.key.type == ngbh::kType; });
    if (record == hood.resources.end()) {
        return "the neighborhood's package has no neighborhood record";
    }
    std::optional<ngbh::Record> read = ngbh::readRecord(bodyOf(*record));
    if (!read) {
        return "the neighborhood record is of a version the game has not saved yet (a neighborhood as shipped), which NeoTS2 can't write";
    }
    // A lot without an inventory of its own has nothing in the record to take out.
    std::erase_if(read->lots, [&](const auto& entry) { return entry.first == lot; });
    *record = dbpf::storeResource(record->key, ngbh::writeRecord(*read));
    dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return isLotDescription(key, lot); });
    return {};
}

} // namespace ts2::sim
