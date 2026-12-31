#include "sim/empty_lot.hpp"

#include "sim/move_in_rules.hpp"

namespace ts2::sim {

namespace {

constexpr std::int32_t kCollege = 2, kFirstVacation = 5, kLastVacation = 7;

bool isVacationPlace(const EmptyLot& lot) {
    return lot.neighborhoodType >= kFirstVacation && lot.neighborhoodType <= kLastVacation;
}

std::uint32_t vacationPlaceText(const EmptyLot& lot) {
    constexpr std::uint32_t kHotel = 0x00DD001A, kFreeHome = 0x00DD001B, kOwnedHome = 0x00DD001C;  // string ids, leakcheck: ok
    constexpr std::uint32_t kCommunity = 0x00DD001D, kForSale = 0x0082000E;  // string ids, leakcheck: ok
    switch (lot.type) {
    case lot_type::kCommunity: return kCommunity;
    case lot_type::kResidential: return lot.owned ? kOwnedHome : kFreeHome;
    case lot_type::kHotel: return kHotel;
    default: return kForSale;
    }
}

std::uint32_t ordinaryText(const EmptyLot& lot) {
    constexpr std::uint32_t kCommunity = 0x0082000F, kDorm = 0x00C90020, kOwnedHome = 0x00DD000B;  // string ids, leakcheck: ok
    constexpr std::uint32_t kHotel = 0x00DD0022, kForRent = 0x00C9000D, kForSale = 0x0082000E;  // string ids, leakcheck: ok
    if (lot.type == lot_type::kCommunity) {
        return kCommunity;
    }
    if (lot.type == lot_type::kDorm) {
        return kDorm;
    }
    if (lot.type == lot_type::kResidential && lot.owned) {
        return kOwnedHome;
    }
    if (lot.type == lot_type::kHotel) {
        return kHotel;
    }
    return lot.neighborhoodType == kCollege ? kForRent : kForSale;
}

} // namespace

EmptyLotMessage emptyLotMessage(const EmptyLot& lot) {
    return {isVacationPlace(lot) ? vacationPlaceText(lot) : ordinaryText(lot), lot.type == lot_type::kCommunity};
}

EmptyLotCard emptyLotCard(const EmptyLot& lot) {
    constexpr std::uint8_t kSecondCommunity = 7, kThirdCommunity = 10;
    switch (lot.type) {
    case lot_type::kCommunity:
    case kSecondCommunity:
    case kThirdCommunity: return lot.owned ? EmptyLotCard::OwnedCommunity : EmptyLotCard::Community;
    case lot_type::kHotel: return EmptyLotCard::Lodging;
    case lot_type::kResidential: return isVacationPlace(lot) ? EmptyLotCard::VacationHome : EmptyLotCard::ForSale;
    default: return EmptyLotCard::ForSale;
    }
}

} // namespace ts2::sim
