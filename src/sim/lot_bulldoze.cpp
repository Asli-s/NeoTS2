#include "sim/lot_bulldoze.hpp"

#include "formats/lot_description.hpp"
#include "formats/ngbh.hpp"
#include "formats/qfs.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <vector>

namespace ts2::sim {

namespace {

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

bool isLotDescription(const dbpf::ResourceKey& key, std::int16_t lot) {
    return key.type == nhood::kLotDescriptionType && key.instance == static_cast<std::uint32_t>(lot);
}

// The home of the closest living relative of `sim` who has a house other than `lot`.
std::optional<std::int32_t> relativesHome(const content::Neighborhood& hood, std::int16_t sim, std::int32_t lot) {
    constexpr std::size_t kFamilyPersonData = 0x3D, kGhostFlags = 0x44, kUnlinkedPersonData = 0xA5;
    constexpr int kDead = 0x1;
    constexpr std::uint8_t kHouse = 0;
    using famt::TieType;
    const auto ties = hood.familyTies.find(sim);
    if (ties == hood.familyTies.end()) {
        return std::nullopt;
    }
    const auto homeOf = [&](std::int16_t relative) -> std::optional<std::int32_t> {
        const auto neighbor = hood.neighbors.find(relative);
        if (neighbor == hood.neighbors.end() || neighbor->second.personData.size() <= kUnlinkedPersonData) {
            return std::nullopt;
        }
        const auto& data = neighbor->second.personData;
        if ((data[kGhostFlags] & kDead) != 0 || data[kUnlinkedPersonData] != 0 || data[kFamilyPersonData] <= 0) {
            return std::nullopt;
        }
        const auto family = hood.families.find(static_cast<std::uint32_t>(data[kFamilyPersonData]));
        const std::int32_t home = family != hood.families.end() ? family->second.lot : 0;
        const auto type = hood.lotTypes.find(home);
        const bool house = home > 0 && home != lot && type != hood.lotTypes.end() && type->second == kHouse;
        return house && hood.lotIds.contains(home) && hood.lotNeighborhoods.contains(home) ? std::optional(home) : std::nullopt;
    };
    for (const TieType type : {TieType::Spouse, TieType::Child, TieType::Father, TieType::Mother, TieType::Sibling}) {
        for (const famt::Tie& tie : ties->second) {
            if (tie.type != static_cast<std::uint32_t>(type)) {
                continue;
            }
            if (const auto home = homeOf(tie.other)) {
                return home;
            }
        }
    }
    return std::nullopt;
}

// The community lot of the lowest number in a neighborhood, other than `lot`.
std::optional<std::int32_t> communityLot(const content::Neighborhood& hood, std::int32_t neighborhood, std::int32_t lot) {
    constexpr std::uint8_t kCommunityLot = 1;
    for (const auto& [id, type] : hood.lotTypes) {
        const auto placedIn = hood.lotNeighborhoods.find(id);
        if (type == kCommunityLot && id != lot && hood.lotIds.contains(id) && placedIn != hood.lotNeighborhoods.end() && placedIn->second == neighborhood) {
            return id;
        }
    }
    return std::nullopt;
}

constexpr std::uint32_t kGraveToken = 0xCF6FF511;

// The number a grave token has for an urnstone's object type, empty for any other type.
std::optional<std::int16_t> urnstoneType(std::uint32_t guid) {
    static constexpr std::array<std::uint32_t, 9> kUrnstones = {
        0xCDB66B3F,  // Family
        0x2DB66EB0,  // Friends
        0x0DB66F06,  // Knowledge
        0x2ED43D0D,  // Moderate
        0xADB66F48,  // Romance
        0xADB66FA6,  // Wealth
        0x6F57F44A,  // Grilled Cheese
        0x0F57F349,  // Pleasure Seeker
        0xF14A5922,  // Pet
    };
    const auto at = std::ranges::find(kUrnstones, guid);
    return at != kUrnstones.end() ? std::optional(static_cast<std::int16_t>(at - kUrnstones.begin())) : std::nullopt;
}

// Lists the graves a lot has that are not listed yet, as its urnstones do when the lot opens.
void listGraves(std::vector<xobj::Token>& tokens, const content::Neighborhood& hood, const content::Lot& saved, std::int16_t lot,
                std::int16_t neighborhood) {
    constexpr std::size_t kLook = 0, kSim = 1;  // an urnstone's attributes
    constexpr std::size_t kDirection = 1;       // object data
    constexpr std::size_t kGhostFlags = 0x44;   // person data
    constexpr int kDead = 0x1;
    std::set<std::int16_t> listed;
    for (const xobj::Token& token : tokens) {
        if (token.guid == kGraveToken && token.properties.size() > 1) {
            listed.insert(token.properties[1]);
        }
    }
    // A lot brought in from elsewhere and never opened still has its Sims' ids from there. Its remap
    // table gives their ids here, and the game drops a grave the table lacks.
    const bool remaps = !saved.importSignatures.empty();
    for (const content::LotObject& object : saved.objects) {
        const auto type = object.type ? urnstoneType(object.type->guid) : std::nullopt;
        if (!type || object.state.attributes.size() <= kSim) {
            continue;
        }
        std::int16_t sim = object.state.attributes[kSim];
        if (remaps) {
            if (!saved.neighborRemap) {
                continue;
            }
            const auto here = saved.neighborRemap->neighborIds.find(static_cast<std::uint32_t>(sim));
            if (here == saved.neighborRemap->neighborIds.end()) {
                continue;
            }
            sim = static_cast<std::int16_t>(here->second);
        }
        // A Sim brought back to life has no grave, and a Sim listed elsewhere has their grave there.
        const auto neighbor = hood.neighbors.find(sim);
        if (sim <= 0 || neighbor == hood.neighbors.end() || neighbor->second.personData.size() <= kGhostFlags ||
            (neighbor->second.personData[kGhostFlags] & kDead) == 0 || !listed.insert(sim).second) {
            continue;
        }
        tokens.push_back({kGraveToken, 0, 0, 0, 0,
                          {lot, sim, *type, object.state.attributes[kLook], neighborhood, -1, 0, 0, static_cast<std::int16_t>(object.state.data[kDirection])}});
    }
}

} // namespace

// BUGFIX: the game has a script for a lot about to be removed that unlinks the Sims buried there, so
// they lose their relationships. Here they stay linked and their graves go to another lot.
std::optional<std::size_t> moveGraves(dbpf::PackageImage& main, const content::Neighborhood& hood, std::int16_t lot, const content::Lot* saved) {
    // A grave token's properties: the lot and the Sim (a neighbor id), the urnstone's type, whether it
    // shows as an urn or a gravestone, the neighborhood, the tile, the level and the direction.
    // With the tile's first number at -1 the lot finds the grave a place, as for "Move this Grave".
    constexpr std::size_t kLot = 0, kSim = 1, kNeighborhood = 4, kTileY = 5, kTileX = 6;
    const auto resource = std::ranges::find_if(main.resources, [](const dbpf::StoredResource& r) { return r.key.type == ngbh::kType; });
    const auto placedIn = hood.lotNeighborhoods.find(lot);
    if (resource == main.resources.end() || placedIn == hood.lotNeighborhoods.end()) {
        return std::nullopt;
    }
    const std::vector<std::uint8_t> body = bodyOf(*resource);
    auto record = ngbh::readRecord(body);
    if (!record) {
        record = ngbh::readOlderRecord(body);
    }
    if (!record) {
        return std::nullopt;
    }
    if (saved != nullptr) {
        listGraves(record->global.singular, hood, *saved, lot, static_cast<std::int16_t>(placedIn->second));
    }
    std::size_t moved = 0;
    for (xobj::Token& token : record->global.singular) {
        auto& p = token.properties;
        if (token.guid != kGraveToken || p.size() <= kTileX || p[kLot] != lot || p[kNeighborhood] != placedIn->second) {
            continue;
        }
        auto to = relativesHome(hood, p[kSim], lot);
        if (!to) {
            to = communityLot(hood, placedIn->second, lot);
        }
        p[kLot] = to ? static_cast<std::int16_t>(*to) : std::int16_t{-1};
        p[kNeighborhood] = to ? static_cast<std::int16_t>(hood.lotNeighborhoods.at(*to)) : std::int16_t{-1};
        p[kTileY] = -1;
        ++moved;
    }
    if (moved > 0) {
        *resource = dbpf::storeResource(resource->key, ngbh::writeRecord(*record));
    }
    return moved;
}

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
