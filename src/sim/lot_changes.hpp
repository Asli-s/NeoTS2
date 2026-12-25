#pragma once

#include "formats/lot_description.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <utility>

namespace ts2::sim {

// What scripts changed of a placed lot's description while playing, kept until a save writes it. An
// empty value was not changed.
struct LotChanges {
    std::optional<std::int32_t> owner;  // a neighbor id, 0 for none
    std::optional<std::uint8_t> type;  // see content::Neighborhood::lotTypes
    std::optional<std::uint8_t> apartments;
    std::optional<std::uint32_t> lowestRent, highestRent;
    // An apartment building's tenants, by family.
    std::map<std::uint32_t, std::uint32_t> controlRooms, roommates;
    std::uint32_t flagsSet = 0, flagsCleared = 0;
    std::optional<std::pair<std::uint32_t, bool>> standing;  // see World::setLotStanding
};

// The lot's own description, as its package keeps it.
void applyLotChanges(nhood::LotInfoRecord& info, const LotChanges& changes);

// The neighborhood's description of the lot, with the lot's own inside it.
void applyLotChanges(nhood::LotDescriptionRecord& description, const LotChanges& changes);

} // namespace ts2::sim
