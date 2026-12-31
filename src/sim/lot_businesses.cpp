#include "sim/lot_businesses.hpp"

#include "formats/lot_description.hpp"
#include "sim/clock.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <limits>

namespace ts2::sim {

namespace {

constexpr std::uint8_t kResidential = 0, kCommunity = 1, kHotel = 5;  // lot types

// Whether the lot being played can have a business that is the player's.
bool playsBusinessLot(const World& world, std::span<const std::int16_t> globals) {
    constexpr std::int16_t kOpenForBusiness = 0x08;  // its Game Edition bit
    return globals.size() > global::kGameEdition && (globals[global::kGameEdition] & kOpenForBusiness) != 0 && world.lotNumber() &&
           (world.lotType() == kResidential || world.lotTrip().ownsLot);
}

} // namespace

const business::Business* World::business(std::int32_t lot) const {
    if (const auto changed = changedBusinesses_.find(lot); changed != changedBusinesses_.end()) {
        return changed->second ? &*changed->second : nullptr;
    }
    if (hood_) {
        if (const auto saved = hood_->businesses.find(lot); saved != hood_->businesses.end() && saved->second) {
            return &*saved->second;
        }
    }
    return nullptr;
}

business::Business* World::changeBusiness(std::int32_t lot) {
    const business::Business* now = business(lot);
    if (now == nullptr) {
        return nullptr;
    }
    const auto [changed, added] = changedBusinesses_.try_emplace(lot);
    if (added) {
        changed->second = *now;
    }
    return &*changed->second;
}

bool World::businessUnreadable(std::int32_t lot) const {
    if (!hood_ || changedBusinesses_.contains(lot)) {
        return false;
    }
    const auto saved = hood_->businesses.find(lot);
    return saved != hood_->businesses.end() && !saved->second;
}

bool World::createBusiness(std::int32_t lot) {
    // One that can't be read stays as it is in the save.
    if (business(lot) != nullptr || businessUnreadable(lot)) {
        return false;
    }
    changedBusinesses_[lot] = business::Business{};
    return true;
}

bool World::removeBusiness(std::int32_t lot) {
    if (business(lot) == nullptr) {
        return false;
    }
    changedBusinesses_[lot] = std::nullopt;
    return true;
}

void World::dropUnknownFromBusiness(std::int32_t lot) {
    const business::Business* now = business(lot);
    if (now == nullptr || !hood_) {
        return;
    }
    const auto unknown = [&](const auto& entry) { return !hood_->neighborIds.contains(entry.first); };
    if (std::ranges::none_of(now->customers, unknown) && std::ranges::none_of(now->employees, unknown)) {
        return;
    }
    business::Business* changed = changeBusiness(lot);
    std::erase_if(changed->customers, unknown);
    std::erase_if(changed->employees, unknown);
}

void World::startBusinessDay(const LotTrip& trip) {
    if (!trip.onTrip || !lotNumber_ || (trip.ownsLot && hood_ && hood_->visitedLots.contains(*lotNumber_))) {
        return;
    }
    if (business::Business* business = changeBusiness(*lotNumber_)) {
        business->startPeriod();
    }
}

bool World::tripOwnsLot(const LotTrip& trip) const {
    return trip.onTrip && trip.homeLot != 0 && (lotType_ == kResidential || lotType_ == kCommunity) && ownersHomeLot() == trip.homeLot;
}

std::optional<World::LotTrip> World::tripFromHome(std::optional<std::uint32_t> family) const {
    const auto lots = family ? familyLotIds(*family) : std::nullopt;
    if (!lots || lots->home == 0 || lots->home == lotNumber_) {
        return std::nullopt;
    }
    // A broken save can name a home that isn't there, and the trip could never end.
    const auto neighborhood = placedLotNeighborhood(lots->home);
    return neighborhood ? std::optional(LotTrip{true, true, *neighborhood, lots->home}) : std::nullopt;
}

std::optional<World::LotTrip> World::resumedTrip(bool travelling, bool vacationPlace) const {
    if (!hood_ || !lotNumber_) {
        return std::nullopt;
    }
    if (lotType_ == kHotel) {
        return travelling ? std::nullopt : tripFromHome(familyStayingAt(*lotNumber_));
    }
    if (lotType_ != kResidential && lotType_ != kCommunity) {
        return std::nullopt;
    }
    if (hood_->visitedLots.contains(*lotNumber_)) {
        return tripFromHome(ownersFamily(*lotNumber_));
    }
    const bool vacationHome = vacationPlace && lotType_ == kResidential && placedLotOwner(*lotNumber_) > 0;
    return vacationHome && !travelling ? tripFromHome(familyStayingAt(*lotNumber_)) : std::nullopt;
}

std::optional<std::uint32_t> World::ownersFamily(std::int32_t lot) const {
    constexpr std::size_t kFamily = 0x3D;  // person data: the Sim's family
    const std::int32_t owner = placedLotOwner(lot);
    const SavedNeighbor* sim = owner > 0 && owner <= std::numeric_limits<std::int16_t>::max() ? neighbor(static_cast<std::int16_t>(owner)) : nullptr;
    if (sim == nullptr || sim->personData.size() <= kFamily) {
        return std::nullopt;
    }
    const auto family = static_cast<std::uint32_t>(static_cast<std::int32_t>(sim->personData[kFamily]));
    return hasFamily(family) ? std::optional(family) : std::nullopt;
}

std::optional<std::int32_t> World::ownersHomeLot() const {
    const auto family = lotNumber_ ? ownersFamily(*lotNumber_) : std::nullopt;
    const auto lots = family ? familyLotIds(*family) : std::nullopt;
    return lots ? std::optional(lots->home) : std::nullopt;
}

business::Business* currentBusiness(World& world, std::span<const std::int16_t> globals) {
    return playsBusinessLot(world, globals) ? world.changeBusiness(*world.lotNumber()) : nullptr;
}

const business::Business* seenBusiness(const World& world, std::span<const std::int16_t> globals) {
    return playsBusinessLot(world, globals) ? world.business(*world.lotNumber()) : nullptr;
}

void spendFunds(World* world, std::span<std::int16_t> globals, std::int32_t category, std::int64_t amount) {
    setFunds(globals, std::int64_t{funds(globals)} - amount);
    if (world == nullptr) {
        return;
    }
    constexpr std::int64_t kMost = std::numeric_limits<std::int32_t>::max();
    const auto booked = static_cast<std::int32_t>(std::clamp(amount, -kMost, kMost));
    if (world->householdBudget) {
        world->householdBudget->add(category, booked);
    }
    if (business::Business* business = currentBusiness(*world, globals)) {
        business->current().add(category, booked);
    }
}

void countBusinessHour(World& world, std::span<const std::int16_t> globals, bool midnight) {
    business::Business* business = currentBusiness(world, globals);
    if (business == nullptr) {
        return;
    }
    ++business->current().hours;
    if (midnight) {
        business->startPeriod();
    }
}

int saveBusinesses(dbpf::PackageImage& hood, const World& world, const std::set<std::int16_t>& leftOut) {
    int changed = 0;
    for (const auto& [lot, business] : world.changedBusinesses()) {
        const auto instance = static_cast<std::uint32_t>(lot);
        const auto find = [&](std::uint32_t type) {
            return std::ranges::find_if(hood.resources, [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == instance; });
        };
        const auto description = find(nhood::kLotDescriptionType);
        if (description == hood.resources.end()) {
            continue;
        }
        const auto saved = find(business::kType);
        if (!business) {
            if (saved != hood.resources.end()) {
                dbpf::removeResources(hood, [&](const dbpf::ResourceKey& key) { return key.type == business::kType && key.instance == instance; });
                ++changed;
            }
            continue;
        }
        business::Business written = *business;
        for (const std::int16_t neighbor : leftOut) {
            written.customers.erase(neighbor);
            written.employees.erase(neighbor);
        }
        dbpf::ResourceKey key = description->key;
        key.type = business::kType;
        if (saved != hood.resources.end()) {
            *saved = dbpf::storeResource(saved->key, business::write(written));
        } else {
            hood.resources.push_back(dbpf::storeResource(key, business::write(written)));
            hood.dataOrder.push_back(hood.resources.size() - 1);
        }
        ++changed;
    }
    return changed;
}

} // namespace ts2::sim
