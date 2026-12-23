#include "sim/lot_move_detail.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>

namespace ts2::sim::movedetail {

namespace {

// A side's step in tiles: 0 -x, 1 +y, 2 +x, 3 -y.
constexpr std::array<std::int32_t, 4> kStepX{-1, 0, 1, 0};
constexpr std::array<std::int32_t, 4> kStepY{0, 1, 0, -1};

// Road heights that differ by no more than this count as one.
constexpr float kSameHeight = 0.01f;

// The overlap of two rects, edges and corners included. Empty when they don't touch.
std::optional<TileRect> touching(const TileRect& a, const TileRect& b) {
    if (a.x1 < b.x0 || b.x1 < a.x0 || a.y1 < b.y0 || b.y1 < a.y0) {
        return std::nullopt;
    }
    return TileRect{std::max(a.x0, b.x0), std::max(a.y0, b.y0), std::min(a.x1, b.x1), std::min(a.y1, b.y1)};
}

void addOnce(std::vector<std::size_t>& list, std::size_t road) {
    if (std::find(list.begin(), list.end(), road) == list.end()) {
        list.push_back(road);
    }
}

} // namespace

bool groupElevation(const Ground& ground, const std::vector<std::size_t>& roads, float& elevation, bool given) {
    if (roads.empty()) {
        return false;
    }
    float low = -std::numeric_limits<float>::max(), high = std::numeric_limits<float>::max();
    if (given) {
        low = high = elevation;
    }
    for (const std::size_t road : roads) {
        const TileRect tiles = ground.roadTiles(road);
        const std::int32_t lot = ground.lotAt(ground.grown(tiles, 1));
        if (lot == 0) {
            continue;
        }
        const auto shared = touching(tiles, ground.lotRect(lot));
        if (!shared) {
            continue;
        }
        for (std::int32_t y = shared->y0; y <= shared->y1; ++y) {
            for (std::int32_t x = shared->x0; x <= shared->x1; ++x) {
                const float h = ground.heightAt(x, y);
                if (low - h > kSameHeight || h - high > kSameHeight) {
                    return false;
                }
                low = high = h;
            }
        }
    }
    if (low == high) {
        elevation = low;
        return true;
    }
    const TileRect first = ground.roadTiles(roads.front());
    elevation = ground.heightAt(first.x0, first.y0);
    return true;
}

void flattenRoads(Ground& ground, const std::vector<std::size_t>& roads, float elevation) {
    for (const std::size_t road : roads) {
        const TileRect tiles = ground.roadTiles(road);
        for (std::int32_t y = tiles.y0; y <= tiles.y1; ++y) {
            for (std::int32_t x = tiles.x0; x <= tiles.x1; ++x) {
                ground.setHeight(x, y, elevation);
            }
        }
    }
}

namespace {

// The straight run of road a piece is in: from it both ways while it is connected that way, up to
// (not including) the first corner or crossing piece. The run's tiles come back in `area`.
std::vector<std::size_t> straightRun(const Ground& ground, std::size_t road, TileRect& area) {
    std::vector<std::size_t> run{road};
    area = ground.roadTiles(road);
    bool alongX = false, alongY = false;
    for (int side = 0; side < 4; ++side) {
        if (ground.connected(road, side)) {
            (side % 2 == 0 ? alongX : alongY) = true;
        }
    }
    if (alongX == alongY) {
        return run;
    }
    const int first = alongX ? 0 : 3;
    for (int pass = 0; pass < 2; ++pass) {
        const int side = (first + 2 * pass) % 4;
        std::size_t at = road;
        std::int32_t x = ground.roadTiles(road).x0, y = ground.roadTiles(road).y0;
        while (ground.connected(at, side)) {
            x += kStepX[side];
            y += kStepY[side];
            // A road off the map can only come from a broken file, and would never end the run.
            if (x < 0 || y < 0 || x >= ground.width() || y >= ground.height()) {
                break;
            }
            const auto next = ground.roadOn(x, y);
            if (!next || ground.turning(*next)) {
                break;
            }
            addOnce(run, *next);
            area = {std::min(area.x0, x), std::min(area.y0, y), std::max(area.x1, x + 1), std::max(area.y1, y + 1)};
            at = *next;
        }
    }
    return run;
}

bool touchedIn(const Ground& ground, const TileRect& rect) {
    for (const ObjectRef& o : ground.objectsIn(rect, kRoad)) {
        if (ground.touched.contains(o.index)) {
            return true;
        }
    }
    return false;
}

// Grades the straight run through a piece: its corners along one edge line are sampled and smoothed,
// pinned at both ends and where a lot or an already graded piece is near, and both edge lines take
// the result.
void gradeRun(Ground& ground, std::size_t road) {
    TileRect area;
    straightRun(ground, road, area);
    // A run one tile deep is sampled along x, any other along y (a lone piece too).
    const bool alongX = area.y1 - area.y0 == 1;
    const std::int32_t count = (alongX ? area.x1 - area.x0 : area.y1 - area.y0) + 1;
    // Only a broken road's bounds give no samples.
    if (count < 1) {
        return;
    }
    std::vector<Sample> samples(static_cast<std::size_t>(count));
    // How far a free sample may move up or down.
    constexpr float kReach = 10.0f;
    for (std::int32_t k = 0; k < count; ++k) {
        const Vertex v = alongX ? Vertex{area.x0 + k, area.y0} : Vertex{area.x0, area.y0 + k};
        const Vertex across = alongX ? Vertex{v.x, v.y + 1} : Vertex{v.x + 1, v.y};
        const TileRect nearV{v.x - 1, v.y - 1, v.x + 1, v.y + 1};
        const TileRect nearAcross{across.x - 1, across.y - 1, across.x + 1, across.y + 1};
        float h = 0;
        bool pinned = true;
        if (ground.lotAt(nearV) != 0) {
            h = ground.heightAt(v.x, v.y);
        } else if (ground.lotAt(nearAcross) != 0) {
            h = ground.heightAt(across.x, across.y);
        } else if (touchedIn(ground, nearV)) {
            h = ground.heightAt(v.x, v.y);
        } else if (touchedIn(ground, nearAcross)) {
            h = ground.heightAt(across.x, across.y);
        } else {
            h = ground.heightAt(v.x, v.y);
            pinned = k == 0 || k == count - 1;
        }
        Sample& s = samples[static_cast<std::size_t>(k)];
        s.height = h;
        s.highest = pinned ? h : h + kReach;
        s.lowest = pinned ? h : h - kReach;
    }
    // The game's grading: 20 sweeps, a drop of more than 1.1 between neighbours is eased.
    smoothRun(samples, 20, 1.1f);
    for (std::int32_t k = 0; k < count; ++k) {
        const Vertex v = alongX ? Vertex{area.x0 + k, area.y0} : Vertex{area.x0, area.y0 + k};
        const Vertex across = alongX ? Vertex{v.x, v.y + 1} : Vertex{v.x + 1, v.y};
        const float h = samples[static_cast<std::size_t>(k)].height;
        ground.setHeight(v.x, v.y, h);
        ground.setHeight(across.x, across.y, h);
    }
}

} // namespace

void smoothRun(std::vector<Sample>& samples, int passes, float talus) {
    constexpr float kShare = 0.3f;
    const auto n = static_cast<std::int32_t>(samples.size());
    if (n < 2) {
        return;
    }
    const auto ease = [&](Sample& high, Sample& low) {
        const float drop = high.height - low.height;
        if (!(talus < drop)) {
            return;
        }
        const float e = (drop - talus) * kShare;
        const float lowered = high.height - e;
        high.height = high.lowest <= lowered ? lowered : high.lowest;
        const float raised = e + low.height;
        low.height = raised <= low.highest ? raised : low.highest;
    };
    for (int pass = 0; pass < passes; ++pass) {
        for (std::int32_t i = 0; i < n; ++i) {
            if (i > 0) {
                ease(samples[static_cast<std::size_t>(i)], samples[static_cast<std::size_t>(i - 1)]);
            }
            if (i + 1 < n) {
                ease(samples[static_cast<std::size_t>(i)], samples[static_cast<std::size_t>(i + 1)]);
            }
        }
    }
}

float roundCorner(double height) {
    // The game rounds by adding 1.5 * 2^23 to the quotient in single precision.
    constexpr float kStep = 0.1875f;
    const auto rounded = static_cast<float>(height / kStep + 12582912.0);
    const std::int32_t whole = std::bit_cast<std::int32_t>(rounded) - 0x4B400000;
    return static_cast<float>(static_cast<double>(whole) * kStep);
}

float roundElevation(float height) {
    // Multiples of 3/16, the nearest (ties to even, as the game rounds).
    constexpr float kSteps = 16.0f / 3.0f, kStep = 0.1875f;
    const float n = static_cast<float>(std::nearbyint(static_cast<double>(height) * static_cast<double>(kSteps)));
    return n * kStep;
}

TileRect edgeRow(int side, const TileRect& r) {
    switch (side) {
    case 0: return {r.x0, r.y0, r.x0 + 1, r.y1};
    case 1: return {r.x0, r.y1 - 1, r.x1, r.y1};
    case 2: return {r.x1 - 1, r.y0, r.x1, r.y1};
    default: return {r.x0, r.y0, r.x1, r.y0 + 1};
    }
}

bool roadElevations(Ground& ground, const TileRect& rect, const std::array<bool, 4>& roadSides, std::array<float, 4>& elevations, bool apply) {
    std::array<std::vector<std::size_t>, 4> rows;
    std::array<bool, 4> done{};
    for (int side = 0; side < 4; ++side) {
        done[static_cast<std::size_t>(side)] = !roadSides[static_cast<std::size_t>(side)];
        if (roadSides[static_cast<std::size_t>(side)]) {
            for (const ObjectRef& o : ground.objectsIn(edgeRow(side, rect), kRoad)) {
                rows[static_cast<std::size_t>(side)].push_back(o.index);
            }
        }
    }
    for (int side = 0; side < 4; ++side) {
        if (done[static_cast<std::size_t>(side)]) {
            continue;
        }
        // Road sides next to each other form one group with one elevation.
        done[static_cast<std::size_t>(side)] = true;
        std::vector<int> group{side};
        std::vector<std::size_t> roads = rows[static_cast<std::size_t>(side)];
        for (const int step : {1, 3}) {
            for (int other = (side + step) % 4; !done[static_cast<std::size_t>(other)]; other = (other + step) % 4) {
                for (const std::size_t road : rows[static_cast<std::size_t>(other)]) {
                    addOnce(roads, road);
                }
                group.push_back(other);
                done[static_cast<std::size_t>(other)] = true;
            }
        }
        float elevation = 0;
        if (!groupElevation(ground, roads, elevation, false)) {
            return false;
        }
        elevation = roundElevation(elevation);
        for (const int s : group) {
            elevations[static_cast<std::size_t>(s)] = elevation;
        }
        if (apply) {
            flattenRoads(ground, roads, elevation);
        }
    }
    return true;
}

void gradeRoadsAround(Ground& ground, const TileRect& rect) {
    for (const ObjectRef& o : ground.objectsIn(rect, kRoad)) {
        ground.touched.insert(o.index);
    }
    for (const ObjectRef& o : ground.objectsIn(ground.grown(rect, 1), kRoad)) {
        if (ground.touched.contains(o.index)) {
            continue;
        }
        if (ground.turning(o.index)) {
            ground.touched.insert(o.index);
        } else {
            gradeRun(ground, o.index);
        }
    }
}

std::vector<Vertex> roadPartners(const Ground& ground, std::size_t road, const Vertex& corner) {
    const TileRect t = ground.roadTiles(road);
    const std::array<Vertex, 4> corners{Vertex{t.x0, t.y0}, Vertex{t.x0, t.y1}, Vertex{t.x1, t.y1}, Vertex{t.x1, t.y0}};
    const auto at = std::find(corners.begin(), corners.end(), corner);
    if (at == corners.end()) {
        return {};
    }
    const auto c = static_cast<std::size_t>(at - corners.begin());
    const bool alongX = ground.connected(road, 0) || ground.connected(road, 2);
    const bool alongY = ground.connected(road, 1) || ground.connected(road, 3);
    if (alongX && alongY) {
        std::vector<Vertex> out;
        for (std::size_t i = 0; i < 4; ++i) {
            if (i != c) {
                out.push_back(corners[i]);
            }
        }
        return out;
    }
    // The corner across the road: across y for a road along x, across x for one along y.
    constexpr std::array<std::size_t, 4> kAcrossY{1, 0, 3, 2}, kAcrossX{3, 2, 1, 0};
    if (alongX) {
        return {corners[kAcrossY[c]]};
    }
    if (alongY) {
        return {corners[kAcrossX[c]]};
    }
    return {};
}

} // namespace ts2::sim::movedetail
