#include "content/round_pool_corner.hpp"

#include "content/terrain_edit.hpp"
#include "formats/lot_records.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace ts2::content {

namespace {

bool holdsTile(const CurvedPoolCorner& c, std::int32_t x, std::int32_t y) { return x >= c.x - 1 && x <= c.x && y >= c.y - 1 && y <= c.y; }

} // namespace

void readCurvedPools(Lot& lot, std::span<const std::uint8_t> record) {
    lot.curvedPools = curvedPoolCorners(record);
    lot.curvedPoolIds = 0;
    for (const auto& c : lot.curvedPools) {
        lot.curvedPoolIds = std::max(lot.curvedPoolIds, c.id + 1);
    }
}

std::vector<std::uint8_t> curvedPoolRecord(const std::vector<CurvedPoolCorner>& corners) {
    lotrecords::WordTable table{lotrecords::kFourWordTableType, {}};
    for (const auto& c : corners) {
        table.words.insert(table.words.end(), {c.id, static_cast<std::uint32_t>(c.x), static_cast<std::uint32_t>(c.y), static_cast<std::uint32_t>(c.direction)});
    }
    return lotrecords::writeWordTable(table);
}

std::optional<CurvedPoolCorner> curvedPoolOnTile(const Lot& lot, std::int32_t x, std::int32_t y) {
    const auto found = std::ranges::find_if(lot.curvedPools, [&](const auto& c) { return holdsTile(c, x, y); });
    return found != lot.curvedPools.end() ? std::optional(*found) : std::nullopt;
}

std::optional<CurvedPoolCorner> curvedPoolAtCorner(const Lot& lot, std::int32_t x, std::int32_t y) {
    std::optional<CurvedPoolCorner> beside;
    for (const auto& c : lot.curvedPools) {
        if (c.x == x && c.y == y) {
            return c;
        }
        if (!beside && x >= c.x - 1 && x <= c.x + 1 && y >= c.y - 1 && y <= c.y + 1) {
            beside = c;
        }
    }
    return beside;
}

CurvedPoolCorner addCurvedPool(Lot& lot, CurvedPoolCorner corner) {
    if (corner.id == 0) {
        corner.id = ++lot.curvedPoolIds;
    }
    lot.curvedPools.push_back(corner);
    return corner;
}

void removeCurvedPool(Lot& lot, const CurvedPoolCorner& corner) {
    std::erase_if(lot.curvedPools, [&](const CurvedPoolCorner& c) { return c == corner; });
}

std::optional<TerrainRefusal> TerrainEdit::roundCornerRefusal(const CurvedPoolCorner& corner, float rim) const {
    // Placement errors. The last is refused without a message.
    constexpr int kOffLot = 0x02, kOverPool = 0x46, kCornerGround = 0x82, kWallStays = 0x85, kNotHere = 0x87, kBeach = 0xA2, kSilent = 0;
    constexpr int kAllBands = 7;
    const auto refused = [](int code, std::int32_t x, std::int32_t y) {
        return TerrainRefusal{code, static_cast<float>(x), static_cast<float>(y), 0};
    };
    const std::int32_t cx = corner.x + bounds_.minX, cy = corner.y + bounds_.minY;
    for (std::int32_t x = cx - 1; x <= cx + 1; ++x) {
        for (std::int32_t y = cy - 1; y <= cy + 1; ++y) {
            if (height({x, y, 0}) != rim && !check({x, y, 0}, rim, kWallFlags, nullptr)) {
                return refused(kCornerGround, x, y);
            }
        }
    }
    const auto regions = lot_.grids.find(kPlatformRegionGridInstance);
    constexpr std::size_t kRegionCell = 16;
    if (regions == lot_.grids.end() || regions->second.elementSize != kRegionCell) {
        return refused(kNotHere, cx, cy);
    }
    // Whether a quarter of the tile has a platform, or a pool on the storey below.
    const auto taken = [&](const TerrainCorner& tile) {
        const auto built = [&](std::int32_t level) {
            const std::int32_t l = gridIndex(lot_, level), x = tile.x - bounds_.minX, y = tile.y - bounds_.minY;
            if (!regions->second.contains(l, x, y)) {
                return false;
            }
            const auto cell = regions->second.at(l, x, y);
            return std::ranges::any_of(std::array<std::size_t, 4>{0, 1, 2, 3}, [&](std::size_t q) {
                std::int32_t product = -1;
                std::memcpy(&product, cell.data() + q * sizeof product, sizeof product);
                return product != -1;
            });
        };
        return built(0) || built(-1);
    };
    for (std::int32_t x = cx - 1; x <= cx; ++x) {
        for (std::int32_t y = cy - 1; y <= cy; ++y) {
            const TerrainCorner tile{x, y, 0};
            if (!tileInLot(tile) || tileLocked(tile)) {
                return refused(kOffLot, x, y);
            }
            if (taken(tile)) {
                return refused(kNotHere, x, y);
            }
            if (const auto why = poolGroundRefusal(tile)) {
                return refused(*why, x, y);
            }
        }
    }

    // On the two sides the pool goes on over, straight pool may lie or both tiles of another round corner,
    // unless that one curves away from here. No pool may lie on the two sides the curve closes.
    struct Beside {
        std::int32_t dx, dy;               // the first of the side's two tiles, from the corner
        std::int32_t stepX, stepY;         // to the second
        // The directions whose pool goes on over this side. A corner across it with one of them curves away.
        std::array<std::int32_t, 2> open;
    };
    constexpr std::array<Beside, 4> kSides{{{-1, -2, 1, 0, {0, 2}}, {1, -1, 0, 1, {2, 4}}, {-1, 1, 1, 0, {4, 6}}, {-2, -1, 0, 1, {0, 6}}}};
    for (const auto& side : kSides) {
        const bool open = std::ranges::find(side.open, corner.direction) != side.open.end();
        int rounded = 0;
        for (std::int32_t i = 0; i < 2; ++i) {
            const std::int32_t x = cx + side.dx + i * side.stepX, y = cy + side.dy + i * side.stepY;
            if (!poolBelow({x, y, 0})) {
                continue;
            }
            const auto other = curvedPoolOnTile(lot_, x - bounds_.minX, y - bounds_.minY);
            if (!open || (other && std::ranges::find(side.open, other->direction) != side.open.end())) {
                return refused(kSilent, x, y);
            }
            rounded += other ? 1 : 0;
        }
        if (rounded == 1) {
            return refused(kSilent, cx, cy);
        }
    }

    const float x0 = static_cast<float>(cx - 1), y0 = static_cast<float>(cy - 1), x1 = static_cast<float>(cx + 1), y1 = static_cast<float>(cy + 1);
    const auto within = [&](float x, float y) { return x >= x0 && x <= x1 && y >= y0 && y <= y1; };
    for (std::int32_t level = bounds_.minLevel; level <= bounds_.maxLevel; ++level) {
        for (std::int32_t x = cx - 1; x <= cx + 1; ++x) {
            for (std::int32_t y = cy - 1; y <= cy + 1; ++y) {
                for (const auto& wall : walls_.wallsAt(static_cast<float>(x), static_cast<float>(y), level)) {
                    const auto& s = wall.segment;
                    // A wall that only ends at the area's edge is let through.
                    if (!within(s.ax, s.ay) || !within(s.bx, s.by)) {
                        continue;
                    }
                    const float mx = (s.ax + s.bx) / 2, my = (s.ay + s.by) / 2;
                    const bool across = mx > x0 && mx < x1 && my > y0 && my < y1;
                    // On the ground storey no wall may stand over the water, across the area or between it and
                    // a pool beside it.
                    if (level == 0 && (across || poolUnder(leftQuarter(s)) || poolUnder(leftQuarter(s.reversed())))) {
                        return TerrainRefusal{kOverPool, mx, my, level};
                    }
                    const auto style = scripts_.wallStyles.find(wall.style);
                    if (style == scripts_.wallStyles.end() || (style->second.deleteTools & WallStyle::kDeleteLevelRoom) == 0) {
                        return TerrainRefusal{kWallStays, mx, my, level};
                    }
                }
            }
        }
    }
    // No side of the area may lie on a beach.
    const auto beach = [&](float x, float y) { return isBeachLocation(bounds_, beachSide_, x, y, kAllBands); };
    for (float t = 0; t < 2; ++t) {
        const std::array<std::array<float, 4>, 4> edges{{{x0 + t, y0, x0 + t + 1, y0}, {x0 + t, y1, x0 + t + 1, y1}, {x0, y0 + t, x0, y0 + t + 1}, {x1, y0 + t, x1, y0 + t + 1}}};
        for (const auto& e : edges) {
            if (beach(e[0], e[1]) && beach(e[2], e[3])) {
                return TerrainRefusal{kBeach, e[0], e[1], 0};
            }
        }
    }
    return std::nullopt;
}

} // namespace ts2::content
