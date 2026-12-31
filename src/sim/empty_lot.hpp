#pragma once

#include <cstdint>

namespace ts2::sim {

struct EmptyLot {
    std::uint8_t type = 0;
    bool owned = false;
    std::int32_t neighborhoodType = 1;
};

struct EmptyLotMessage {
    std::uint32_t text = 0;
    bool communityPicture = false;
};

EmptyLotMessage emptyLotMessage(const EmptyLot& lot);

// An apartment building's card has a layout of its own.
enum class EmptyLotCard : std::uint8_t { Community, OwnedCommunity, VacationHome, Lodging, ForSale };

EmptyLotCard emptyLotCard(const EmptyLot& lot);

} // namespace ts2::sim
