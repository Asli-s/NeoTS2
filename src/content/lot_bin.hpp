#pragma once

#include <cstdint>
#include <optional>

namespace ts2::content {

// Neighborhood types: 1 main, 2 college, 3 downtown, 4 shopping district, 5 to 7 vacation destinations. Lot types:
// 0 house, 1 community lot, 8 and 9 apartments, 2 to 4, 6, 7 and 10 college lots.

constexpr bool leftOutOfLotBin(std::int32_t neighborhoodType, std::uint8_t lotType) {
    const bool apartment = lotType == 8 || lotType == 9;
    if (neighborhoodType == 2) {
        return apartment;
    }
    const bool vacation = neighborhoodType >= 5 && neighborhoodType <= 7;
    return (lotType >= 2 && lotType <= 4) || lotType == 6 || lotType == 7 || lotType == 10 || (vacation && apartment);
}

enum class LotBinView { All, Occupied, Unoccupied };

// `familyKind` is FAMI value 8: 2 for students, 1 for others. A household shows only where its kind belongs,
// and in a vacation destination not with All.
constexpr bool inLotBin(LotBinView view, std::int32_t neighborhoodType, std::uint8_t lotType, std::optional<std::uint32_t> familyKind) {
    if (leftOutOfLotBin(neighborhoodType, lotType)) {
        return false;
    }
    if (!familyKind) {
        return view != LotBinView::Occupied;
    }
    const bool vacation = neighborhoodType >= 5 && neighborhoodType <= 7;
    return *familyKind == (neighborhoodType == 2 ? 2u : 1u) && view != LotBinView::Unoccupied && !(vacation && view == LotBinView::All);
}

} // namespace ts2::content
