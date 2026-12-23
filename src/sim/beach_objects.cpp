#include "sim/beach_objects.hpp"

#include "sim/snap.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <cstdint>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPortalGuid = 0xF32F8109, kWavesGuid = 0x53351608;
// Where they stand, in tiles from the lot's edge at the sea.
constexpr std::int32_t kPortalFromSea = 13, kWavesFromSea = 2;
constexpr std::int32_t kFirstWaves = 2, kWavesApart = 10;
// The widest lot whose tiles still fit the byte an object keeps its tile in.
constexpr std::int32_t kWidestLot = 256;
constexpr std::int32_t kTile = 0x10000;

} // namespace

void makeBeachObjects(World& world, Vm& vm) {
    const auto& side = world.lotShape().beachSide;
    const auto& bounds = world.tileBounds();
    if (!side || *side > 3 || !bounds) {
        return;
    }
    // An object's x runs along the lot's y. The sea is past the last y for side 3, the first y for side
    // 1, the last x for side 0 and the first x for side 2.
    const bool alongY = *side % 2 == 0;
    const bool seaAtEnd = *side == 0 || *side == 3;
    const std::int64_t minX = bounds->minX, maxX = bounds->maxX, minY = bounds->minY, maxY = bounds->maxY;
    if (minX < 0 || minY < 0 || maxX < minX || maxY < minY || maxX >= kWidestLot || maxY >= kWidestLot) {
        return;
    }
    const auto start = static_cast<std::int32_t>(alongY ? minY : minX), end = static_cast<std::int32_t>(alongY ? maxY : maxX) + 1;
    const auto sea = static_cast<std::int32_t>(alongY ? (seaAtEnd ? maxX + 1 : minX) : (seaAtEnd ? maxY + 1 : minY));
    const auto place = [&](std::uint32_t guid, bool parts, std::int32_t fromSea, std::int32_t row, int direction) {
        const std::int32_t across = seaAtEnd ? sea - fromSea : sea + fromSea - 1;
        if (across < 0 || across >= kWidestLot) {
            return;
        }
        SimObject* made = parts ? vm.createMultiTile(guid) : vm.create(guid);
        if (made == nullptr) {
            return;
        }
        SnapTarget target;
        target.x = (alongY ? row : across) * kTile + kTile / 2;
        target.y = (alongY ? across : row) * kTile + kTile / 2;
        target.facing = static_cast<std::int16_t>(direction & 7);
        snapTo(world, *made, target);
    };
    // Rows count from the lot's start for sides 0 and 1, from its end for the others. The waves count
    // from the other end.
    const bool fromStart = *side < 2;
    const int direction = 2 * *side;
    for (std::int32_t i = 0; i < end - start; ++i) {
        place(kPortalGuid, true, kPortalFromSea, fromStart ? start + i : end - 1 - i, direction);
    }
    for (std::int32_t i = kFirstWaves; i <= end - start; i += kWavesApart) {
        place(kWavesGuid, false, kWavesFromSea, fromStart ? end - i : start + i - 1, direction + 4);
    }
}

} // namespace ts2::sim
