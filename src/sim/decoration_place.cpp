#include "sim/decoration_place.hpp"

#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::sim {

using movedetail::Ground;

std::array<float, 4> decorationBounds(const std::array<float, 4>& extents, const std::array<float, 3>& position, float angle) {
    const double a = static_cast<double>(angle) * 3.14159265358979323846 / 180.0;
    const double c = std::cos(a), s = std::sin(a);
    double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
    for (const float x : {extents[0], extents[2]}) {
        for (const float y : {extents[1], extents[3]}) {
            const double rx = x * c - y * s + position[0], ry = x * s + y * c + position[1];
            lo[0] = std::min(lo[0], rx);
            lo[1] = std::min(lo[1], ry);
            hi[0] = std::max(hi[0], rx);
            hi[1] = std::max(hi[1], ry);
        }
    }
    return {static_cast<float>(lo[0]), static_cast<float>(lo[1]), static_cast<float>(hi[0]), static_cast<float>(hi[1])};
}

float decorationHeight(MoveHood& hood, float x, float y, std::uint32_t surface) {
    const Ground ground(hood);
    const float z = ground.groundAt(x, y);
    return surface <= 1 ? std::max(z, ground.seaLevel()) : z;
}

DecorationProblem checkDecoration(MoveHood& hood, const nhood::PlacedRecord& decoration, const DecorationRules& rules) {
    const Ground ground(hood);
    const TileRect tiles = ground.objectTiles(decoration.bounds);
    if ((rules.removedByLot || !rules.allowedOnLot) && ground.lotAt(tiles) != 0) {
        return DecorationProblem::OnLot;
    }
    // A tile is land when its four corners are at or above the sea, water when all are below. A
    // tile off the map is neither.
    if (rules.surface <= 1) {
        const bool land = rules.surface == 0;
        for (std::int32_t y = tiles.y0; y < tiles.y1; ++y) {
            for (std::int32_t x = tiles.x0; x < tiles.x1; ++x) {
                bool fits = x >= 0 && y >= 0 && x < ground.width() && y < ground.height();
                for (const auto [cx, cy] : {std::pair{x, y}, std::pair{x + 1, y}, std::pair{x, y + 1}, std::pair{x + 1, y + 1}}) {
                    fits = fits && (ground.heightAt(cx, cy) >= ground.seaLevel()) == land;
                }
                if (!fits) {
                    return land ? DecorationProblem::NotLand : DecorationProblem::NotWater;
                }
            }
        }
    }
    if (!rules.allowedOnRoad) {
        const auto& b = decoration.bounds;
        for (const auto& road : ground.objectsIn(tiles, movedetail::kRoad)) {
            const auto& r = ground.boundsOf(road);
            if (b[2] >= r[0] && b[0] <= r[2] && b[3] >= r[1] && b[1] <= r[3]) {
                return DecorationProblem::OnRoad;
            }
        }
    }
    return DecorationProblem::None;
}

std::size_t applyDecorationChanges(nhood::ObjectsRecord& objects, const std::vector<DecorationChange>& changes) {
    std::size_t missing = 0;
    for (const DecorationChange& change : changes) {
        auto& list = change.flora ? objects.flora : objects.decorations;
        if (change.kind == DecorationChange::Kind::Add) {
            list.push_back(change.after);
            continue;
        }
        const auto& b = change.before;
        const auto found = std::find_if(list.begin(), list.end(), [&](const nhood::PlacedRecord& r) {
            return r.type == b.type && r.position == b.position && r.bounds == b.bounds && r.angle == b.angle;
        });
        if (found == list.end()) {
            ++missing;
        } else if (change.kind == DecorationChange::Kind::Move) {
            *found = change.after;
        } else {
            list.erase(found);
        }
    }
    return missing;
}

} // namespace ts2::sim
