#include "sim/lot_changes.hpp"

#include "sim/world.hpp"

#include <algorithm>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint8_t kBuilding = 8, kApartment = 9;  // lot types
// A tenant's values (see SavedNeighborhood::apartments).
constexpr std::size_t kTenantFamily = 1, kTenantControlRoom = 2, kTenantRoommate = 3;
// The lot's flag while a family is on vacation there.
constexpr std::uint32_t kVacationStay = 0x40;

void putNumber(std::array<std::uint8_t, 22>& bytes, std::size_t at, std::uint32_t value) {
    for (std::size_t i = 0; i < 4; ++i) {
        bytes[at + i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

} // namespace

void applyLotChanges(nhood::LotInfoRecord& info, const LotChanges& changes) {
    // Places in the record's last fields: how many apartments, then the highest and lowest rent,
    // then the standing its class comes from and whether it is kept.
    constexpr std::size_t kApartments = 8, kHighestRent = 9, kLowestRent = 13, kStanding = 17, kStandingKept = 21;
    info.flags = (info.flags & ~changes.flagsCleared) | changes.flagsSet;
    if (changes.type) {
        info.type = *changes.type;
    }
    if (changes.apartments) {
        info.rest[kApartments] = *changes.apartments;
    }
    if (changes.highestRent) {
        putNumber(info.rest, kHighestRent, *changes.highestRent);
    }
    if (changes.lowestRent) {
        putNumber(info.rest, kLowestRent, *changes.lowestRent);
    }
    if (changes.standing) {
        putNumber(info.rest, kStanding, changes.standing->first);
        info.rest[kStandingKept] = changes.standing->second ? 1 : 0;
    }
}

void applyLotChanges(nhood::LotDescriptionRecord& description, const LotChanges& changes) {
    applyLotChanges(description.own, changes);
    if (changes.owner) {
        description.owner = *changes.owner;
    }
    // Only the first tenant of a family changes, as in the game.
    const auto change = [&](const std::map<std::uint32_t, std::uint32_t>& values, std::size_t place) {
        for (const auto& [family, value] : values) {
            const auto tenant = std::ranges::find(description.entries, family, [](const auto& t) { return t[kTenantFamily]; });
            if (tenant != description.entries.end()) {
                (*tenant)[place] = value;
            }
        }
    };
    change(changes.controlRooms, kTenantControlRoom);
    change(changes.roommates, kTenantRoommate);
}

void World::setLotOwner(std::int32_t lot, std::int32_t neighbor) {
    if (placedLotOwner(lot) != neighbor) {
        ownNeighborhood().lotOwners[lot] = neighbor;
        lotChanges_[lot].owner = neighbor;
    }
}

bool World::setTenantValue(std::int32_t lot, std::uint32_t family, std::uint32_t value, TenantValue which) {
    constexpr int kMostSteps = 16;  // see lotApartments
    for (int step = 0; step < kMostSteps && placedLotType(lot) == kApartment; ++step) {
        lot = placedLotBuilding(lot);
    }
    if (placedLotType(lot) != kBuilding) {
        return false;
    }
    auto& tenants = ownNeighborhood().apartments[lot];
    const auto tenant = std::ranges::find(tenants, family, [](const auto& t) { return t[kTenantFamily]; });
    if (tenant == tenants.end()) {
        return false;
    }
    const bool room = which == TenantValue::ControlRoom;
    (*tenant)[room ? kTenantControlRoom : kTenantRoommate] = value;
    LotChanges& changes = lotChanges_[lot];
    (room ? changes.controlRooms : changes.roommates)[family] = value;
    return true;
}

void World::changeLotType(std::int32_t lot, std::uint8_t type) {
    if (!placedLotType(lot)) {
        return;
    }
    ownNeighborhood().lotTypes[lot] = type;
    lotChanges_[lot].type = type;
    if (lotNumber_ == lot) {
        lotType_ = type;
    }
}

void World::setLotFlags(std::int32_t lot, std::uint32_t flags, bool set) {
    LotChanges& changes = lotChanges_[lot];
    changes.flagsSet = set ? changes.flagsSet | flags : changes.flagsSet & ~flags;
    changes.flagsCleared = set ? changes.flagsCleared & ~flags : changes.flagsCleared | flags;
    if ((flags & kVacationStay) != 0 && hood_ && hood_->visitedLots.contains(lot) != set) {
        auto& visited = ownNeighborhood().visitedLots;
        if (set) {
            visited.insert(lot);
        } else {
            visited.erase(lot);
        }
    }
}

std::uint32_t World::lotStanding(std::int32_t lot) const {
    if (!hood_) {
        return 0;
    }
    const auto it = hood_->lotStandings.find(lot);
    return it != hood_->lotStandings.end() ? it->second.first : 0;
}

bool World::lotStandingKept(std::int32_t lot) const {
    if (!hood_) {
        return false;
    }
    const auto it = hood_->lotStandings.find(lot);
    return it != hood_->lotStandings.end() && it->second.second;
}

void World::setLotStanding(std::int32_t lot, std::uint32_t standing, bool kept) {
    const auto type = placedLotType(lot);
    if (!type || type == kBuilding) {
        return;
    }
    auto& now = ownNeighborhood().lotStandings[lot];
    if (now.second && !kept) {
        return;
    }
    now = {standing, kept};
    lotChanges_[lot].standing = now;
}

void World::clearLotStanding(std::int32_t lot) {
    if (placedLotType(lot)) {
        lotChanges_[lot].standing = ownNeighborhood().lotStandings[lot] = {0, false};
    }
}

std::optional<std::array<std::int32_t, 2>> World::placedLotCorner(std::int32_t lot) const {
    if (!hood_) {
        return std::nullopt;
    }
    const auto it = hood_->lotRects.find(lot);
    return it != hood_->lotRects.end() ? std::optional(std::array{it->second[0], it->second[1]}) : std::nullopt;
}

// A lot that isn't 0 also becomes the family's current lot, and the lot being played is marked as a
// vacation stay. With 0 the family is back at its home lot and the lot it stayed at loses the mark,
// unless that is the lot being played.
void World::setFamilyVacationLot(std::uint32_t family, std::int32_t lot) {
    const auto lots = familyLotIds(family);
    if (!lots) {
        return;
    }
    if (lot != 0) {
        if (lotNumber_) {
            setLotFlags(*lotNumber_, kVacationStay, true);
        }
    } else if (lotNumber_ && *lotNumber_ != lots->vacation && placedLotType(lots->vacation)) {
        setLotFlags(lots->vacation, kVacationStay, false);
    }
    SavedNeighborhood& hood = ownNeighborhood();
    hood.familyVacationLots[family] = lot;
    hood.familyCurrentLots[family] = lot != 0 ? lot : lots->home;
}

void World::arriveOnLot(bool vacationPlace) {
    constexpr std::uint8_t kHouse = 0, kDorm = 2;
    if (!hood_ || !lotNumber_) {
        return;
    }
    if (const auto family = familyAtHomeOn(*lotNumber_);
        family && !vacationPlace && (lotType_ == kHouse || lotType_ == kDorm || lotType_ == kApartment) && familyLotIds(*family)->vacation != 0) {
        ownNeighborhood().familyVacationLots[*family] = 0;
    }
    const auto family = lotTrip_.onTrip && lotTrip_.homeLot != 0 ? familyAtHomeOn(lotTrip_.homeLot) : std::nullopt;
    const auto lots = family ? familyLotIds(*family) : std::nullopt;
    if (!lots) {
        return;
    }
    SavedNeighborhood& hood = ownNeighborhood();
    const bool owner = lotTrip_.ownsLot || (lotType_ == kHouse && ownersHomeLot() == lotTrip_.homeLot);
    if (!owner) {
        hood.familyCurrentLots[*family] = lots->vacation != 0 ? lots->vacation : lots->home;
        return;
    }
    if (vacationPlace && lotType_ == kHouse) {
        hood.familyVacationLots[*family] = *lotNumber_;
    }
    hood.familyCurrentLots[*family] = *lotNumber_;
    setLotFlags(*lotNumber_, kVacationStay, true);
}

void World::endLotVisit(bool goingHome) {
    const auto family = hood_ && lotTrip_.homeLot != 0 ? firstFamilyAt(hood_->familyLots, lotTrip_.homeLot) : std::nullopt;
    const auto lots = family ? familyLotIds(*family) : std::nullopt;
    if (!lots || !lotNumber_) {
        return;
    }
    const std::int32_t staysAt = lots->vacation != 0 ? lots->vacation : lots->home;
    if (staysAt != *lotNumber_ || goingHome) {
        setLotFlags(*lotNumber_, kVacationStay, false);
    }
    ownNeighborhood().familyCurrentLots[*family] = goingHome ? lots->home : staysAt;
}

void World::cancelTravel() {
    const auto before = std::exchange(beforeTravel_, std::nullopt);
    if (!before) {
        return;
    }
    lotTrip_ = before->trip;
    tripEnded_ = before->tripEnded;
    if (before->family && hasFamily(*before->family)) {
        ownNeighborhood().familyCurrentLots[*before->family] = before->currentLot;
    }
    if (lotNumber_ && lotVisited(*lotNumber_) != before->visited) {
        setLotFlags(*lotNumber_, kVacationStay, before->visited);
    }
}

} // namespace ts2::sim
