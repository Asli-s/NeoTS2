#include "scene/auto_roof.hpp"

#include "content/floor_edit.hpp"
#include "diag/log.hpp"
#include "sim/rooms.hpp"

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <utility>

namespace ts2::scene {

namespace {

constexpr int kQuarters = 4;

// A lot's marked tiles as a grid over the box round them.
struct TileGrid {
    TileRect box;
    std::vector<std::uint8_t> marked;

    explicit TileGrid(const std::vector<OpenTile>& tiles) {
        if (tiles.empty()) {
            return;
        }
        box = {tiles.front().x, tiles.front().y, tiles.front().x + 1, tiles.front().y + 1};
        for (const auto& t : tiles) {
            box = {std::min(box.x0, t.x), std::min(box.y0, t.y), std::max(box.x1, t.x + 1), std::max(box.y1, t.y + 1)};
        }
        marked.assign(static_cast<std::size_t>(box.x1 - box.x0) * static_cast<std::size_t>(box.y1 - box.y0), 0);
        for (const auto& t : tiles) {
            marked[index(t.x, t.y)] = 1;
        }
    }
    std::size_t index(std::int32_t x, std::int32_t y) const {
        return static_cast<std::size_t>(y - box.y0) * static_cast<std::size_t>(box.x1 - box.x0) + static_cast<std::size_t>(x - box.x0);
    }
};

// Adds a row's run of marked tiles to the rectangles open above it. One inside the run grows by the row.
// One that only overlaps it leaves the shared columns as a rectangle of their own. The run opens one
// too, unless the open ones reach all its tiles.
void addRun(std::set<TileRect>& open, const TileRect& run) {
    std::set<TileRect> grown, shared;
    std::vector<bool> reached(static_cast<std::size_t>(run.x1 - run.x0), false);
    for (const auto& o : open) {
        const TileRect meet{std::max(o.x0, run.x0), o.y0, std::min(o.x1, run.x1), o.y1 + 1};
        if (o.y1 != run.y0 || meet.x0 >= meet.x1) {
            continue;
        }
        (meet.x0 == o.x0 && meet.x1 == o.x1 ? grown : shared).insert(meet);
        std::fill(reached.begin() + (meet.x0 - run.x0), reached.begin() + (meet.x1 - run.x0), true);
    }
    for (const auto& g : grown) {
        open.erase({g.x0, g.y0, g.x1, g.y1 - 1});
        open.insert(g);
    }
    for (const auto& s : shared) {
        if (std::ranges::none_of(grown, [&](const TileRect& g) { return g.x0 == s.x0 && g.x1 == s.x1; })) {
            open.insert(s);
        }
    }
    if (std::ranges::find(reached, false) != reached.end()) {
        open.insert(run);
    }
}

float timesAsLong(const TileRect& r) {
    const auto w = static_cast<float>(r.x1 - r.x0), h = static_cast<float>(r.y1 - r.y0);
    return std::max(w / h, h / w);
}

} // namespace

std::vector<OpenTile> openTiles(const content::Lot& lot, const RoofHeights& roofs, std::int32_t level) {
    // The rooms below must be in both of the game's outer room layers, the tile itself outside in the second.
    const auto inner = lot.layerGraphs.find(content::kLayerGraphInstances[0]), outer = lot.layerGraphs.find(content::kLayerGraphInstances[1]);
    if (inner == lot.layerGraphs.end() || outer == lot.layerGraphs.end()) {
        return {};
    }
    const sim::RoomMap innerRooms(inner->second), outerRooms(outer->second);
    const std::int32_t gridLevel = content::groundGridLevel(lot) + level;
    // A quarter is tested at a third of a tile from the middle.
    constexpr float kOut = 1.0f / 3.0f;
    constexpr std::array<std::array<float, 2>, kQuarters> kTowards{{{-kOut, 0}, {0, kOut}, {kOut, 0}, {0, -kOut}}};
    std::vector<OpenTile> tiles;
    for (std::int32_t y = 0; y < outerRooms.height(); ++y) {
        for (std::int32_t x = 0; x < outerRooms.width(); ++x) {
            OpenTile tile{x, y, 0};
            for (int q = 0; q < kQuarters; ++q) {
                const auto& to = kTowards[static_cast<std::size_t>(q)];
                if (outerRooms.quarterRoom(level - 1, x, y, q) > 0 && innerRooms.quarterRoom(level - 1, x, y, q) > 0 &&
                    outerRooms.quarterRoom(level, x, y, q) <= 0 && content::floorPatternAt(lot, gridLevel, x, y, q).empty() &&
                    !roofs.covers(static_cast<float>(x) + 0.5f + to[0], static_cast<float>(y) + 0.5f + to[1], level)) {
                    tile.quarters |= static_cast<std::uint8_t>(1 << q);
                }
            }
            if (tile.quarters != 0) {
                tiles.push_back(tile);
            }
        }
    }
    return tiles;
}

std::vector<TileRect> autoRoofRects(const std::vector<OpenTile>& tiles) {
    const TileGrid grid(tiles);
    const auto& box = grid.box;
    // Guards against a broken lot whose rooms leave a pattern with no end of rectangles.
    constexpr std::size_t kMostRects = 4096;
    std::set<TileRect> open, done;
    for (std::int32_t y = box.y0; y < box.y1; ++y) {
        for (std::int32_t x = box.x0; x < box.x1; ++x) {
            if (grid.marked[grid.index(x, y)] == 0) {
                continue;
            }
            const std::int32_t from = x;
            while (x < box.x1 && grid.marked[grid.index(x, y)] != 0) {
                ++x;
            }
            addRun(open, {from, y, x, y + 1});
        }
        for (auto it = open.begin(); it != open.end();) {
            if (it->y1 <= y) {
                done.insert(*it);
                it = open.erase(it);
            } else {
                ++it;
            }
        }
        if (open.size() + done.size() > kMostRects) {
            diag::warnOnce("auto roof: rooms too broken up to roof are left open");
            return {};
        }
    }
    done.merge(open);

    std::vector<int> covers(grid.marked.size(), 0);
    // Takes `by` more roofs over the rectangle's tiles, and returns whether all of them still have one.
    const auto cover = [&](const TileRect& r, int by) {
        bool all = true;
        for (std::int32_t y = r.y0; y < r.y1; ++y) {
            for (std::int32_t x = r.x0; x < r.x1; ++x) {
                all = (covers[grid.index(x, y)] += by) > 0 && all;
            }
        }
        return all;
    };
    for (const auto& r : done) {
        cover(r, 1);
    }
    std::vector<TileRect> longest(done.begin(), done.end());
    std::ranges::stable_sort(longest, std::greater{}, timesAsLong);
    constexpr float kLong = 2.0f;
    for (const auto& r : longest) {
        // A long one that stays no longer counts as cover for the next, as in the game.
        if (timesAsLong(r) > kLong && cover(r, -1)) {
            done.erase(r);
        }
    }
    return {done.begin(), done.end()};
}

std::uint32_t autoRoofType(AutoRoof kind, const TileRect& rect) {
    constexpr std::uint32_t kGable = 4, kOtherGable = 3, kHip = 5;
    const std::int32_t dx = rect.x1 - rect.x0, dy = rect.y1 - rect.y0;
    switch (kind) {
    case AutoRoof::Hipped: return kHip;
    case AutoRoof::ShortGabled: return kGable;
    case AutoRoof::ShortHippedMix: return dy <= dx ? kHip : kGable;
    case AutoRoof::TallShortMix: return dx <= dy ? kGable : kOtherGable;
    case AutoRoof::Floor: break;
    }
    return 0;
}

} // namespace ts2::scene
