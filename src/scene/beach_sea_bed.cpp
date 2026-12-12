#include "scene/beach_sea_bed.hpp"

#include "scene/neighborhood_scene.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

// Tiles out to sea and to the sides that the bed may be lowered.
constexpr int kReach = 6, kAside = 3;
constexpr float kDry = 1.0f;

float eased(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}

} // namespace

std::optional<BeachLot> beachLot(const LotFootprint& lot, float tileSize) {
    if (!lot.beachSide || *lot.beachSide > 3 || tileSize <= 0) {
        return std::nullopt;
    }
    const auto corner = [&](float at) { return static_cast<int>(std::lround(at / tileSize)); };
    // Beach side 0 is the far end of x, 1 is y 0, 2 is x 0 and 3 the far end of y, on the lot's axes.
    constexpr float kOut[4][2] = {{1, 0}, {0, -1}, {-1, 0}, {0, 1}};
    float from[3] = {0, 0, 0}, to[3] = {kOut[*lot.beachSide][0], kOut[*lot.beachSide][1], 0};
    lot.place.apply(from, true);
    lot.place.apply(to, true);
    const BeachLot out{lot.id, corner(lot.x0), corner(lot.y0), corner(lot.x1), corner(lot.y1), static_cast<int>(std::lround(to[0] - from[0])),
                       static_cast<int>(std::lround(to[1] - from[1]))};
    if (std::abs(out.dx) + std::abs(out.dy) != 1 || out.x0 >= out.x1 || out.y0 >= out.y1) {
        return std::nullopt;
    }
    return out;
}

void deepenAroundBeachLots(std::vector<float>& heights, std::uint32_t columns, std::uint32_t rows, float waterLevel, std::span<const BeachLot> lots) {
    if (lots.empty() || columns == 0 || heights.size() != static_cast<std::size_t>(columns) * rows) {
        return;
    }
    const std::vector<float> saved = heights;
    const auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < static_cast<int>(columns) && y < static_cast<int>(rows); };
    const auto index = [&](int x, int y) { return static_cast<std::size_t>(y) * columns + static_cast<std::size_t>(x); };
    const auto lower = [&](int x, int y, float to) {
        const bool onLot = std::any_of(lots.begin(), lots.end(), [&](const BeachLot& l) { return x >= l.x0 && x <= l.x1 && y >= l.y0 && y <= l.y1; });
        if (!onLot) {
            heights[index(x, y)] = std::min(heights[index(x, y)], to);
        }
    };
    for (const BeachLot& lot : lots) {
        // Corners are counted `out` tiles from the beach side's edge, out to sea, and `along` it.
        const bool alongY = lot.dx != 0;
        const int edge = lot.dx > 0 ? lot.x1 : lot.dx < 0 ? lot.x0 : lot.dy > 0 ? lot.y1 : lot.y0;
        const int first = alongY ? lot.y0 : lot.x0, last = alongY ? lot.y1 : lot.x1;
        const int depth = alongY ? lot.x1 - lot.x0 : lot.y1 - lot.y0;
        const auto xOf = [&](int along, int out) { return alongY ? edge + lot.dx * out : along; };
        const auto yOf = [&](int along, int out) { return alongY ? along : edge + lot.dy * out; };
        const auto bed = [&](int along, int out) -> std::optional<float> {
            if (!inside(xOf(along, 0), yOf(along, 0)) || !inside(xOf(along, out), yOf(along, out))) {
                return std::nullopt;
            }
            const float here = saved[index(xOf(along, out), yOf(along, out))], atEdge = saved[index(xOf(along, 0), yOf(along, 0))];
            if (out <= 0 || atEdge >= waterLevel || here <= atEdge) {
                return here;
            }
            for (int far = out + 1; far <= kReach && inside(xOf(along, far), yOf(along, far)); ++far) {
                if (const float deep = saved[index(xOf(along, far), yOf(along, far))]; deep <= atEdge) {
                    return atEdge + (deep - atEdge) * std::pow(static_cast<float>(out) / static_cast<float>(far), 1.5f);
                }
            }
            return atEdge + (here - atEdge) * eased(static_cast<float>(out) / static_cast<float>(kReach));
        };
        for (int out = -depth; out < kReach; ++out) {
            if (out > 0) {
                for (int along = first; along <= last; ++along) {
                    if (const auto h = bed(along, out)) {
                        lower(xOf(along, out), yOf(along, out), *h);
                    }
                }
            }
            for (const int side : {-1, 1}) {
                const auto beside = bed(side < 0 ? first : last, out);
                if (!beside || *beside >= waterLevel) {
                    continue;
                }
                for (int away = 1; away <= kAside; ++away) {
                    const int along = side < 0 ? first - away : last + away;
                    const int x = xOf(along, out), y = yOf(along, out);
                    if (!inside(x, y) || saved[index(x, y)] > waterLevel + kDry) {
                        break;
                    }
                    const float own = saved[index(x, y)];
                    lower(x, y, *beside + (own - *beside) * eased(static_cast<float>(away) / static_cast<float>(kAside + 1)));
                }
            }
        }
    }
}

} // namespace ts2::scene
