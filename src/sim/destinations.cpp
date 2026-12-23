#include "world.hpp"

#include <algorithm>
#include <limits>

namespace ts2::sim {

namespace {

constexpr std::uint8_t kResidentialLot = 0, kCommunityLot = 1, kHotelLot = 5, kSecretVacationLot = 6, kHobbyLot = 7;
constexpr std::int32_t kUniversityType = 2, kFirstVacationType = 5, kLastVacationType = 7;
constexpr std::int32_t kSeasonsPack = 6, kFreeTimePack = 13, kApartmentLifePack = 16;
constexpr std::int32_t kSpecialWorld = 0x04, kLeftOut = 0x08;  // identity flags

bool isVacation(const nhoodid::NeighborhoodId& hood) { return hood.type >= kFirstVacationType && hood.type <= kLastVacationType; }
bool isSpecialWorld(const nhoodid::NeighborhoodId& hood, std::int32_t pack) { return hood.pack == pack && (hood.flags & kSpecialWorld) != 0; }

} // namespace

std::uint32_t World::hobbyLotMemberships(std::int16_t neighbor) {
    constexpr std::uint32_t kMembershipToken = 0x53F9DF4E;
    constexpr std::int16_t kFirstHobby = 0xCC, kLastHobby = 0xD5;
    std::uint32_t hobbies = 0;
    const Inventory* held = neighbor != 0 ? inventory(InventoryKind::Neighbor, neighbor) : nullptr;
    if (held == nullptr) {
        return 0;
    }
    for (const auto& token : held->singular) {
        if (token->guid != kMembershipToken) {
            continue;
        }
        for (const std::int16_t value : token->properties) {
            if (value >= kFirstHobby && value <= kLastHobby) {
                hobbies |= 1u << (value - kFirstHobby);
            }
        }
    }
    return hobbies;
}

bool World::isVacationPlace(std::int32_t neighborhood) const {
    if (!hood_ || !hood_->allNeighborhoods) {
        return false;
    }
    const auto it = hood_->allNeighborhoods->find(neighborhood);
    return it != hood_->allNeighborhoods->end() && isVacation(it->second);
}

bool World::householdOwnsLot(std::uint32_t family, std::int32_t lot) const {
    constexpr std::size_t kFamily = 0x3D;  // person data: the Sim's family
    const std::int32_t owner = placedLotOwner(lot);
    const SavedNeighbor* sim = owner > 0 && owner <= std::numeric_limits<std::int16_t>::max() ? neighbor(static_cast<std::int16_t>(owner)) : nullptr;
    if (sim == nullptr || sim->personData.size() <= kFamily) {
        return false;
    }
    const auto owners = static_cast<std::uint32_t>(static_cast<std::int32_t>(sim->personData[kFamily]));
    if (!lotTrip_.onTrip) {
        return owners == family;
    }
    const auto theirs = familyLotIds(owners);
    return theirs && lotTrip_.homeLot != 0 && theirs->home == lotTrip_.homeLot;
}

std::vector<World::DestinationPlace> World::lodgingToBook(std::uint32_t family) const {
    std::vector<DestinationPlace> places;
    const std::optional<std::int32_t> open = openNeighborhood();
    if (!open || !hood_->allNeighborhoods) {
        return places;
    }
    const auto& all = *hood_->allNeighborhoods;
    const auto here = all.find(*open);
    const auto* ids = here != all.end() ? neighborhoodList(here->second.prefix) : nullptr;
    if (ids == nullptr) {
        return places;
    }
    const bool away = isVacation(here->second);
    for (const std::int32_t id : *ids) {
        const auto hood = all.find(id);
        if (hood == all.end() || !isVacation(hood->second) || (away && id != *open)) {
            continue;
        }
        DestinationPlace place{id, {}};
        for (const auto& [lot, type] : hood_->lotTypes) {
            if (lot != lotNumber_ && placedLotNeighborhood(lot) == id && (type == kHotelLot || householdOwnsLot(family, lot))) {
                place.lots.push_back(lot);
            }
        }
        places.push_back(std::move(place));
    }
    return places;
}

std::vector<World::DestinationPlace> World::lotsToDeal(DestinationRequest::Kind kind, std::int16_t neighbor) const {
    using Kind = DestinationRequest::Kind;
    std::vector<DestinationPlace> places;
    const std::optional<std::int32_t> open = openNeighborhood();
    if (!open || !hood_->allNeighborhoods) {
        return places;
    }
    const auto& all = *hood_->allNeighborhoods;
    const auto here = all.find(*open);
    const auto* ids = here != all.end() ? neighborhoodList(here->second.prefix) : nullptr;
    if (ids == nullptr) {
        return places;
    }
    const bool buys = kind == Kind::BuyCommunityLot || kind == Kind::BuyVacationHome;
    const auto listed = [&](const nhoodid::NeighborhoodId& hood) {
        if (kind == Kind::Anywhere) {
            return true;
        }
        if (kind == Kind::BuyVacationHome) {
            return isVacation(hood);
        }
        return hood.type != kUniversityType && (hood.flags & kLeftOut) == 0 && !isSpecialWorld(hood, kSeasonsPack) &&
               !isSpecialWorld(hood, kFreeTimePack) && !isSpecialWorld(hood, kApartmentLifePack) &&
               (kind != Kind::BuyCommunityLot || !isVacation(hood));
    };
    const auto offered = [&](std::int32_t lot, std::uint8_t type) {
        if (buys) {
            return placedLotOwner(lot) != neighbor && type == (kind == Kind::BuyVacationHome ? kResidentialLot : kCommunityLot);
        }
        if (lot == lotNumber_) {
            return false;
        }
        const bool tripHome = lotTrip_.onTrip && type == kResidentialLot && lot == lotTrip_.homeLot;
        return kind == Kind::Anywhere ||
               ((type == kResidentialLot || type == kCommunityLot) && placedLotOwner(lot) == neighbor && !tripHome);
    };
    for (const std::int32_t id : *ids) {
        const auto hood = all.find(id);
        if (hood == all.end() || !listed(hood->second)) {
            continue;
        }
        DestinationPlace place{id, {}};
        for (const auto& [lot, type] : hood_->lotTypes) {
            if (placedLotNeighborhood(lot) == id && offered(lot, type)) {
                place.lots.push_back(lot);
            }
        }
        places.push_back(std::move(place));
    }
    return places;
}

World::ArrivalLots World::arrivalLots(std::int32_t neighborhood, std::uint32_t family) const {
    ArrivalLots out;
    if (!hood_) {
        return out;
    }
    const auto lodging = familyLotIds(family);
    out.lodging = isVacationPlace(neighborhood) && lodging && lodging->vacation == 0;
    for (const auto& [lot, type] : hood_->lotTypes) {
        const bool fits = out.lodging ? type == kHotelLot || (type == kResidentialLot && householdOwnsLot(family, lot)) : type == kCommunityLot;
        if (fits && placedLotNeighborhood(lot) == neighborhood) {
            out.lots.push_back(lot);
        }
    }
    return out;
}

std::vector<World::DestinationPlace> World::placesToVisit(const DestinationQuery& query) const {
    std::vector<DestinationPlace> places;
    if (!hood_) {
        return places;
    }
    const std::optional<std::int32_t> open = openNeighborhood();
    const auto record = [&](std::int32_t id) -> const nhoodid::NeighborhoodId* {
        if (!hood_->allNeighborhoods) {
            return nullptr;
        }
        const auto it = hood_->allNeighborhoods->find(id);
        return it != hood_->allNeighborhoods->end() ? &it->second : nullptr;
    };
    const nhoodid::NeighborhoodId* here = open ? record(*open) : nullptr;
    const auto* ids = here != nullptr ? neighborhoodList(here->prefix) : nullptr;
    if (ids == nullptr) {
        return places;
    }
    const nhoodid::NeighborhoodId* home = lotTrip_.onTrip ? record(lotTrip_.homeNeighborhood) : here;
    const bool colleges = query.grave || home == nullptr || home->type == kUniversityType;
    // The travellers are the household whose home the trip started from.
    const auto lots = familyLotIds(query.family);
    const bool lodging = lots && lots->vacation != 0;
    const auto listed = [&](const nhoodid::NeighborhoodId& hood) {
        if (isSpecialWorld(hood, kApartmentLifePack)) {
            return false;  // only a witch goes there, and the game's test for one is not known yet
        }
        if (isSpecialWorld(hood, kFreeTimePack)) {
            return !query.grave && !isVacation(*here) && query.hobbyMember;
        }
        if ((query.type != 0 && hood.type != query.type) || (hood.type == kUniversityType && !colleges) || (hood.flags & kLeftOut) != 0 ||
            isSpecialWorld(hood, kSeasonsPack)) {
            return false;
        }
        return query.grave || (isVacation(*here) ? hood.id == here->id : !isVacation(hood));
    };
    const auto visited = [&](const nhoodid::NeighborhoodId& hood, std::int32_t lot, std::uint8_t type) {
        if (isVacation(hood)) {
            if (type == kSecretVacationLot) {
                return query.secretLotMap;
            }
            if (!lodging) {
                return type == kHotelLot || householdOwnsLot(query.family, lot);
            }
        }
        if (type == kHobbyLot && isSpecialWorld(hood, kFreeTimePack)) {
            const auto hobbies = hood_->lotHobbies.find(lot);
            return hobbies != hood_->lotHobbies.end() && (hobbies->second & query.hobbies) != 0;
        }
        return type == kCommunityLot || type == kHotelLot;
    };
    for (const std::int32_t id : *ids) {
        const nhoodid::NeighborhoodId* hood = record(id);
        if (hood == nullptr || !listed(*hood)) {
            continue;
        }
        DestinationPlace place{id, {}};
        for (const auto& [lot, type] : hood_->lotTypes) {
            if (lot != lotNumber_ && placedLotNeighborhood(lot) == id && visited(*hood, lot, type)) {
                place.lots.push_back(lot);
            }
        }
        places.push_back(std::move(place));
    }
    return places;
}

} // namespace ts2::sim
