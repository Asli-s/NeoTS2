#pragma once

// How a beach lot's ground goes down to the sea, on its own ground and in the neighborhood under it.
// Its sea side is across from its front: 0 past its highest x, 1 before its lowest y, 2 before its
// lowest x, 3 past its highest y.

#include "content/lot.hpp"
#include "formats/lot_description.hpp"
#include "sim/lot_move_detail.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>

namespace ts2::sim {

// The flags of a beach lot, and of a lot that was placed or moved since it was last entered.
constexpr std::uint32_t kBeachLotFlag = 0x80, kMovedLotFlag = 0x100;

using LotCornerHeight = std::function<float(std::int32_t x, std::int32_t y)>;
using PutLotCorner = std::function<void(std::int32_t x, std::int32_t y, float height)>;

// Shapes the 20 rows of ground before the sea side `side` of a lot `width` by `depth` tiles: 8 rows of
// sea floor 3 under the sea, 4 that rise and 8 at the sea's height. `sea` and the heights put are over
// the lot's elevation. The lot's edge corners stay.
void shapeBeach(int side, std::int32_t width, std::int32_t depth, float sea, const PutLotCorner& put);

// Whether a lot's beach has to be made again on entering it: a beach lot placed or moved since it was
// last entered.
bool beachMoved(std::uint32_t lotFlags);

// Marks the beach as made again, in the lot info of the lot's own package. Saving the lot copies that to
// the neighborhood.
void clearBeachMoved(dbpf::PackageImage& lot);

// Makes a moved beach lot's beach again where it stands now: its shape, and its edges along the sea
// and beside the beach, which take the neighborhood's ground. False when the lot or the neighborhood's
// ground doesn't fit its description, and then nothing has changed.
bool reshapeMovedBeach(content::Lot& lot, const MoveHood& hood, std::int32_t id);

namespace movedetail {

// The last check of a spot for a beach lot: its road side (the last one, with its elevation) lies at
// most 10 over the sea and within 1 of the elevation the lot was built at, when it was, and a corner
// of its sea side is at the sea's height or under it.
bool beachFits(const Ground& ground, const TileRect& rect, const std::array<bool, 4>& roadSides, const std::array<float, 4>& elevations,
               std::optional<float> builtAt);

// Shapes the neighborhood's ground under a beach lot put down with its front at `side`: the corners at
// the sea go 3 under it, the two rows behind them to its height, and lower ground behind those comes
// up to it, all but the lot's front row.
void shapeBeachUnder(Ground& ground, const TileRect& rect, int side);

} // namespace movedetail

} // namespace ts2::sim
