// The round pool corners Build mode's round corner tool makes: finding, adding, removing and saving them.
// The check of where one may go is TerrainEdit::roundCornerRefusal.

#pragma once

#include "content/lot.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ts2::content {

// The corners of the lot's saved record, and the id its next corner follows (see Lot::curvedPoolIds).
void readCurvedPools(Lot& lot, std::span<const std::uint8_t> record);
std::vector<std::uint8_t> curvedPoolRecord(const std::vector<CurvedPoolCorner>& corners);

// The round corner tile (x, y) belongs to.
std::optional<CurvedPoolCorner> curvedPoolOnTile(const Lot& lot, std::int32_t x, std::int32_t y);
// The round corner whose 2 by 2 tiles have the tile corner (x, y) inside them or on their edge, one
// centred there first.
std::optional<CurvedPoolCorner> curvedPoolAtCorner(const Lot& lot, std::int32_t x, std::int32_t y);

// A corner without an id gets the next one. Returns the corner as added.
CurvedPoolCorner addCurvedPool(Lot& lot, CurvedPoolCorner corner);
void removeCurvedPool(Lot& lot, const CurvedPoolCorner& corner);

} // namespace ts2::content
