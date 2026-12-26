#pragma once

#include "sim/household_combine.hpp"
#include "sim/lot_move.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

// The lot description's types that decide who can move in.
namespace lot_type {
constexpr std::uint8_t kResidential = 0, kCommunity = 1, kDorm = 2, kGreekHouse = 3, kHotel = 5, kApartments = 8, kApartment = 9;
}

// A household living on a lot, as one from the family bin meets it.
struct LivingThere {
    HouseholdCount count;
    bool away = false;  // visiting another lot
};

// What moving in asks about a lot.
struct MoveInLot {
    std::uint8_t type = 0;
    bool movedOutOf = false;  // lot flag 8, a household moved out of it
    std::optional<std::int64_t> value;  // none when it isn't known
    std::optional<LivingThere> household;
    // An apartment building's tenants, and how many apartments it has, at most 4 while any is lived in.
    // A tenant is none when no household has the apartment as its home.
    std::vector<std::optional<LivingThere>> tenants;
    int apartments = 0;
};

enum class MoveInRefusal {
    None,
    Unknown,  // refused without a message
    Community,
    GreekHouse,
    TooMany,
    TooManyWithBabies,
    CannotAfford,
    Away,
    NoHumans,
    Hotel,
    NoApartment,
};

// Why a household from the family bin can't move into a lot, or join the household living there.
MoveInRefusal moveInRefusal(const MoveInLot& lot, const HouseholdCount& moving, std::int64_t funds, const HouseholdLimits& limits);

// What a household can do in an apartment building.
enum class ApartmentChoice {
    Either,      // take an empty apartment or join a tenant, so the player is asked
    JoinTenant,
    TakeEmpty,
    None,
    NoHumans,
};
ApartmentChoice apartmentChoice(const MoveInLot& lot, const HouseholdCount& moving, const HouseholdLimits& limits);

// Makes the apartment a family moves into: a lot of its own under `id`, described as its building and
// named after it with the family's number, and listed among the building's tenants. The lot's package
// is a copy of the building's. `replaced` gets an older apartment of the building left under the same
// name, whose lot is to be removed. Returns an empty text when it worked, else why not, with `hood`
// unchanged.
std::string addApartment(MoveHood& hood, std::int32_t building, std::int32_t id, std::uint32_t family, std::optional<std::int32_t>& replaced);

std::string apartmentName(const std::string& building, std::uint32_t family);

void describeApartment(dbpf::PackageImage& lot, const nhood::LotInfoRecord& own);

} // namespace ts2::sim
