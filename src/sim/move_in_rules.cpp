#include "sim/move_in_rules.hpp"

#include "formats/qfs.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kFlagChanged = 0x20;

MoveInRefusal joinRefusal(const LivingThere& there, const HouseholdCount& moving, const HouseholdLimits& limits) {
    switch (combineRefusal(there.count, moving, there.away, limits)) {
    case CombineRefusal::None: return MoveInRefusal::None;
    case CombineRefusal::Away: return MoveInRefusal::Away;
    case CombineRefusal::TooMany: return MoveInRefusal::TooMany;
    case CombineRefusal::TooManyWithBabies: return MoveInRefusal::TooManyWithBabies;
    case CombineRefusal::NoHumans: return MoveInRefusal::NoHumans;
    }
    return MoveInRefusal::Unknown;
}

} // namespace

ApartmentChoice apartmentChoice(const MoveInLot& lot, const HouseholdCount& moving, const HouseholdLimits& limits) {
    const bool canJoin = std::ranges::any_of(lot.tenants, [&](const auto& tenant) {
        return tenant && joinRefusal(*tenant, moving, limits) == MoveInRefusal::None;
    });
    const bool full = std::cmp_greater_equal(lot.tenants.size(), lot.apartments);
    if (moving.humans == 0) {
        return !full && !canJoin ? ApartmentChoice::NoHumans : ApartmentChoice::JoinTenant;
    }
    if (full) {
        return canJoin ? ApartmentChoice::JoinTenant : ApartmentChoice::None;
    }
    return canJoin ? ApartmentChoice::Either : ApartmentChoice::TakeEmpty;
}

MoveInRefusal moveInRefusal(const MoveInLot& lot, const HouseholdCount& moving, std::int64_t funds, const HouseholdLimits& limits) {
    switch (lot.type) {
    case lot_type::kCommunity: return MoveInRefusal::Community;
    case lot_type::kGreekHouse:
        // A Greek house is an ordinary house once its household moved out.
        if (!lot.movedOutOf) {
            return MoveInRefusal::GreekHouse;
        }
        break;
    case lot_type::kHotel: return MoveInRefusal::Hotel;
    // These types take no family, and no message says why.
    case 6:
    case 7:
    case 10: return MoveInRefusal::Unknown;
    case lot_type::kApartments: {
        const ApartmentChoice choice = apartmentChoice(lot, moving, limits);
        return choice == ApartmentChoice::None       ? MoveInRefusal::NoApartment
               : choice == ApartmentChoice::NoHumans ? MoveInRefusal::NoHumans
                                                     : MoveInRefusal::None;
    }
    default: break;
    }
    if (lot.household) {
        return joinRefusal(*lot.household, moving, limits);
    }
    if (moving.humans == 0) {
        return MoveInRefusal::NoHumans;
    }
    if (lot.type == lot_type::kDorm) {
        return MoveInRefusal::None;
    }
    if (!lot.value) {
        return MoveInRefusal::Unknown;
    }
    return *lot.value > funds ? MoveInRefusal::CannotAfford : MoveInRefusal::None;
}

void describeApartment(dbpf::PackageImage& lot, const nhood::LotInfoRecord& own) {
    for (dbpf::StoredResource& resource : lot.resources) {
        if (resource.key.type != nhood::kLotInfoType) {
            continue;
        }
        if (auto info = nhood::readLotInfo(resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes)) {
            info->type = own.type;
            info->flags = own.flags;
            info->name = own.name;
            info->description = own.description;
            resource = dbpf::storeResource(resource.key, nhood::writeLotInfo(*info));
        }
    }
}

std::string apartmentName(const std::string& building, std::uint32_t family) { return std::format("{} {}", building, family); }

std::string addApartment(MoveHood& hood, std::int32_t building, std::int32_t id, std::uint32_t family, std::optional<std::int32_t>& replaced) {
    replaced.reset();
    const auto found = hood.lots.find(building);
    if (found == hood.lots.end() || found->second.own.type != lot_type::kApartments) {
        return "the lot is not an apartment building";
    }
    if (id <= 0 || hood.lots.contains(id)) {
        return "the new apartment has no free lot id";
    }
    nhood::LotDescriptionRecord apartment = found->second;
    apartment.own.name = apartmentName(found->second.own.name, family);
    // The text the original gives every apartment.
    apartment.own.description = "Does this string actually show up anywhere???";
    apartment.own.type = lot_type::kApartment;
    apartment.own.flags |= nhood::kApartmentFlag | kFlagChanged;
    apartment.id = id;
    apartment.value1 = building;
    apartment.entries.clear();
    // An apartment of this name is one the family left behind. Only the building's own are taken, so
    // that a house with the same name is safe.
    for (const auto& [other, lot] : hood.lots) {
        if (lot.own.type == lot_type::kApartment && lot.value1 == building && lot.own.name == apartment.own.name) {
            replaced = other;
        }
    }
    auto& tenants = found->second.entries;
    if (replaced) {
        std::erase_if(tenants, [&](const auto& entry) { return entry[0] == static_cast<std::uint32_t>(*replaced); });
        hood.lots.erase(*replaced);
        hood.changedLots.erase(*replaced);
    }
    tenants.push_back({static_cast<std::uint32_t>(id), family, 0, 0});
    found->second.own.flags |= kFlagChanged;
    hood.changedLots.insert(building);
    hood.lots.emplace(id, std::move(apartment));
    hood.newLots.insert(id);
    return {};
}

} // namespace ts2::sim
