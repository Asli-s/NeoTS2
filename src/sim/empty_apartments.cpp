#include "sim/empty_apartments.hpp"

#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/lot_description.hpp"
#include "formats/qfs.hpp"
#include "sim/lot_bulldoze.hpp"
#include "sim/move_in_rules.hpp"

#include <algorithm>
#include <exception>
#include <optional>

namespace ts2::sim {

namespace {

std::optional<nhood::LotDescriptionRecord> description(const std::vector<std::uint8_t>& body) {
    auto record = nhood::readLotDescriptionRecord(body);
    return record ? record : nhood::readOlderLotDescriptionRecord(body);
}

} // namespace

std::vector<std::int32_t> apartments(dbpf::Package& hood) {
    std::vector<std::int32_t> found;
    for (const auto& entry : hood.entries()) {
        if (entry.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        try {
            const auto lot = description(hood.read(entry));
            if (lot && lot->own.type == lot_type::kApartment) {
                found.push_back(static_cast<std::int32_t>(entry.key.instance));
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("a lot's description can't be read to look for empty apartments: ") + ex.what());
        }
    }
    return found;
}

std::string removeEmptyApartment(dbpf::PackageImage& hood, std::int32_t apartment) {
    constexpr std::uint32_t kChanged = 0x20;
    for (dbpf::StoredResource& resource : hood.resources) {
        if (resource.key.type != nhood::kLotDescriptionType) {
            continue;
        }
        auto lot = description(resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes);
        if (!lot || lot->own.type != lot_type::kApartments) {
            continue;
        }
        if (std::erase_if(lot->entries, [&](const auto& tenant) { return tenant[0] == static_cast<std::uint32_t>(apartment); }) > 0) {
            lot->own.flags |= kChanged;
            resource = dbpf::storeResource(resource.key, nhood::writeLotDescriptionRecord(*lot));
        }
    }
    return removePlacedLot(hood, static_cast<std::int16_t>(apartment));
}

} // namespace ts2::sim
