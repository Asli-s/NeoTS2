#include "scene/car_routes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <random>

namespace ts2::scene {

namespace {

constexpr float kTile = 10;
constexpr std::size_t kMostRoutes = 10, kFewestTiles = 20, kMostTiles = 220;
constexpr int kMostPasses = 4;
// The step over each side of a tile.
constexpr std::array<std::array<int, 2>, 4> kSteps{{{-1, 0}, {0, 1}, {1, 0}, {0, -1}}};

enum Turn : std::size_t { kStraight, kRight, kLeft, kBack };
using Line = std::vector<std::array<float, 2>>;

// The side of `from` that `to` lies over, or 4 when it isn't beside it.
std::size_t sideToward(const std::array<int, 2>& from, const std::array<int, 2>& to) {
    std::size_t side = 0;
    while (side < 4 && (to[0] - from[0] != kSteps[side][0] || to[1] - from[1] != kSteps[side][1])) {
        ++side;
    }
    return side;
}

// The line of a car driving on the right that came in over `side`.
Line rightLine(const CarTracks& tracks, std::size_t side, std::size_t turn) {
    Line line = tracks.lines[turn];
    for (auto& p : line) {
        for (std::size_t i = 0; i < side; ++i) {
            p = {p[1], kTile - p[0]};
        }
    }
    return line;
}

// On the left, cars drive the right-hand line between the same two sides the other way.
Line lineOver(const CarTracks& tracks, std::size_t side, std::size_t turn, bool onRight) {
    if (onRight) {
        return rightLine(tracks, side, turn);
    }
    constexpr std::array<std::size_t, 4> kOtherTurn{kStraight, kLeft, kRight, kBack}, kOtherSide{2, 3, 1, 0};
    Line line = rightLine(tracks, (side + kOtherSide[turn]) % 4, kOtherTurn[turn]);
    std::reverse(line.begin(), line.end());
    return line;
}

} // namespace

std::vector<CarRoute> carRoutes(std::span<const RoadCell> roads, std::uint32_t seed) {
    std::map<std::array<int, 2>, std::size_t> byTile;
    for (std::size_t i = 0; i < roads.size(); ++i) {
        byTile.emplace(std::array<int, 2>{roads[i].x, roads[i].y}, i);
    }
    std::vector<int> passes(roads.size(), 0);
    std::mt19937 random(seed);
    constexpr std::size_t kNone = SIZE_MAX;

    const auto walk = [&](std::size_t at) {
        CarRoute route;
        std::size_t before = kNone;
        while (at != kNone) {
            route.push_back({roads[at].x, roads[at].y});
            ++passes[at];
            if (route.size() >= kMostTiles) {
                break;
            }
            std::array<std::size_t, 4> ways{};
            std::size_t count = 0;
            int sides = 0;
            for (std::size_t side = 0; side < 4; ++side) {
                if (!(roads[at].sides >> side & 1)) {
                    continue;
                }
                ++sides;
                const auto next = byTile.find({roads[at].x + kSteps[side][0], roads[at].y + kSteps[side][1]});
                if (next != byTile.end() && next->second != before && passes[next->second] < kMostPasses) {
                    ways[count++] = next->second;
                }
            }
            std::size_t to = kNone;
            if (count > 0) {
                to = ways[random() % count];
            } else if (sides == 1 && before != kNone && passes[before] < kMostPasses) {
                to = before;
            }
            before = at;
            at = to;
        }
        return route;
    };

    std::vector<CarRoute> out;
    for (int round = 0; round < 2; ++round) {
        for (std::size_t i = 0; i < roads.size() && out.size() < kMostRoutes; ++i) {
            if (passes[i] >= kMostPasses) {
                continue;
            }
            CarRoute route = walk(i);
            if (route.size() >= kFewestTiles) {
                out.push_back(std::move(route));
            }
        }
    }
    return out;
}

bool CarTracks::complete() const {
    return std::none_of(lines.begin(), lines.end(), [](const Line& l) { return l.empty(); });
}

CarTracks parseCarTracks(std::string_view ini) {
    constexpr std::size_t kMostNumbers = 512;  // a guard against broken files, the game's lines have 26 at most
    CarTracks out;
    bool inside = false;
    while (!ini.empty()) {
        const std::size_t end = ini.find('\n');
        std::string line(ini.substr(0, end));
        ini.remove_prefix(end == std::string_view::npos ? ini.size() : end + 1);
        if (line.starts_with('[')) {
            inside = line.starts_with("[AutomataTracks]");
            continue;
        }
        const std::size_t equals = line.find('=');
        if (!inside || line.starts_with(';') || equals == std::string::npos) {
            continue;
        }
        const unsigned long track = std::strtoul(line.c_str(), nullptr, 16);
        if (track >= out.lines.size()) {
            continue;
        }
        std::vector<float> numbers;
        const char* at = line.c_str() + equals + 1;
        while (numbers.size() < kMostNumbers) {
            char* after = nullptr;
            const float v = std::strtof(at, &after);
            if (after == at || !std::isfinite(v)) {
                break;
            }
            numbers.push_back(v);
            at = after;
            while (*at == ',' || *at == ' ') {
                ++at;
            }
        }
        Line& points = out.lines[track];
        points.clear();
        if (numbers.size() % 2 == 0) {
            for (std::size_t i = 0; i < numbers.size(); i += 2) {
                // The file counts down the tile.
                points.push_back({numbers[i] * kTile, (1 - numbers[i + 1]) * kTile});
            }
        }
    }
    return out;
}

float CornerHeights::at(float x, float y) const {
    if (columns < 2 || heights.size() < std::size_t{columns} * 2 || !(x >= 0) || !(y >= 0)) {
        return 0;
    }
    const std::size_t rows = heights.size() / columns;
    const float across = x / kTile, up = y / kTile;
    if (across > static_cast<float>(columns - 1) || up > static_cast<float>(rows - 1)) {
        return 0;
    }
    const std::size_t column = std::min(static_cast<std::size_t>(across), std::size_t{columns} - 2);
    const std::size_t row = std::min(static_cast<std::size_t>(up), rows - 2);
    const float fx = across - static_cast<float>(column), fy = up - static_cast<float>(row);
    const std::size_t first = row * columns + column;
    const float low = heights[first], high = heights[first + columns + 1];
    if (fx <= fy) {
        const float above = heights[first + columns];
        return low + (high - above) * fx + (above - low) * fy;
    }
    const float beside = heights[first + 1];
    return low + (beside - low) * fx + (high - beside) * fy;
}

std::vector<std::array<float, 3>> carPath(const CarRoute& route, const CarTracks& tracks, bool onRight, const CornerHeights& ground) {
    // By the side a car leaves over, counted from the one it came in over.
    constexpr std::array<std::size_t, 4> kTurnBySide{kBack, kLeft, kStraight, kRight};
    std::vector<std::array<float, 3>> out;
    for (std::size_t i = 1; i + 1 < route.size(); ++i) {
        const std::size_t in = sideToward(route[i], route[i - 1]), off = sideToward(route[i], route[i + 1]);
        if (in > 3 || off > 3) {
            continue;
        }
        const Line line = lineOver(tracks, in, kTurnBySide[(off + 4 - in) % 4], onRight);
        // A tile's line starts where the last one ended.
        for (std::size_t p = out.empty() ? 0 : 1; p < line.size(); ++p) {
            const float x = static_cast<float>(route[i][0]) * kTile + line[p][0];
            const float y = static_cast<float>(route[i][1]) * kTile + line[p][1];
            out.push_back({x, y, ground.at(x, y)});
        }
    }
    return out;
}

std::string carEffect(std::int32_t neighborhoodType) {
    switch (neighborhoodType) {
    case 3: return "EP2_nhoodRoadPath";
    case 5: return "EP6FarEast_nhoodRoadPath";
    case 6: return "EP6Mountain_nhoodRoadPath";
    case 7: return "EP6Tropical_nhoodRoadPath";
    default: return "nhoodRoadPath";
    }
}

} // namespace ts2::scene
