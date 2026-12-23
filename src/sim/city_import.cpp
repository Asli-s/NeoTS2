#include "sim/city_import.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace ts2::sim {

namespace {

constexpr float kTile = 10.0f;
constexpr float kSeaLevel = 312.5f;  // a city's 250 in neighborhood units
constexpr float kRoadLift = 0.4f;

// The road pieces: the texture each names.
constexpr std::uint32_t kStraight = 0x4B00, kEnd = 0x300, kCorner = 0xF00, kThreeWay = 0x5700, kFourWay = 0x20700;

// One neighborhood tile a city's road tile turns into: where it lies from the city tile's first
// one, its piece, its quarter turns and the sides its road runs off (see nhood::RoadTile).
struct Piece {
    std::uint8_t x, y;
    std::uint32_t piece;
    std::uint8_t rotation, sides;
};

// The game's pieces for each set of sides a city tile's road runs off. A city tile covers two by
// two tiles, and its road runs along the first row and column of them.
const std::vector<Piece>& piecesOf(std::uint8_t sides) {
    static const std::array<std::vector<Piece>, 16> pieces{{
        {},
        {{0, 0, kEnd, 1, 1}},
        {{0, 1, kEnd, 0, 2}},
        {{0, 0, kCorner, 1, 3}, {0, 1, kStraight, 0, 10}},
        {{1, 0, kEnd, 3, 4}},
        {{0, 0, kStraight, 1, 5}, {1, 0, kStraight, 1, 5}},
        {{0, 0, kCorner, 0, 6}, {1, 0, kStraight, 1, 5}, {0, 1, kStraight, 0, 10}},
        {{0, 0, kThreeWay, 1, 7}, {1, 0, kStraight, 1, 5}, {0, 1, kStraight, 0, 10}},
        {{0, 0, kEnd, 2, 8}},
        {{0, 0, kCorner, 2, 9}},
        {{0, 0, kStraight, 0, 10}, {0, 1, kStraight, 0, 10}},
        {{0, 0, kThreeWay, 2, 11}, {0, 1, kStraight, 0, 10}},
        {{0, 0, kCorner, 3, 12}, {1, 0, kStraight, 1, 5}},
        {{0, 0, kThreeWay, 3, 13}, {1, 0, kStraight, 1, 5}},
        {{0, 0, kThreeWay, 0, 14}, {1, 0, kStraight, 1, 5}, {0, 1, kStraight, 0, 10}},
        {{0, 0, kFourWay, 0, 15}, {1, 0, kStraight, 1, 5}, {0, 1, kStraight, 0, 10}},
    }};
    return pieces.at(sides);
}

// The sides a city tile's road runs off, as nhood::RoadTile numbers them. Empty for a tile where a
// road of another kind joins, which the game leaves out.
std::optional<std::uint8_t> streetSides(std::uint32_t sides) {
    constexpr std::uint32_t kStreet = 2;
    constexpr std::array<int, 4> kSide{0, 3, 2, 1};
    int out = 0;
    for (std::size_t i = 0; i < kSide.size(); ++i) {
        const std::uint32_t kind = (sides >> (8 * i)) & 3;
        if (kind == kStreet) {
            out |= 1 << kSide[i];
        } else if (kind != 0) {
            return std::nullopt;
        }
    }
    return static_cast<std::uint8_t>(out);
}

// The random numbers the game spreads trees with: a Mersenne Twister in its older seeding.
class TreeRandom {
public:
    explicit TreeRandom(std::uint32_t seed) {
        std::uint32_t x = seed | 1;
        for (auto& word : state_) {
            const std::uint32_t next = x * 69069u;
            word = (x & 0xFFFF0000u) | (next >> 16);
            x = next * 69069u + 69070u;
        }
    }

    std::uint32_t below(std::uint32_t count) { return static_cast<std::uint32_t>((std::uint64_t{next()} * count) >> 32); }

    double between(double low, double high) {
        const double unit = static_cast<double>(static_cast<std::int32_t>(next())) / 4294967296.0 + 0.5;
        return low + unit * (high - low);
    }

private:
    std::uint32_t next() {
        constexpr std::size_t kFar = 397;
        if (at_ == state_.size()) {
            for (std::size_t i = 0; i < state_.size(); ++i) {
                const std::uint32_t y = (state_[i] & 0x80000000u) | (state_[(i + 1) % state_.size()] & 0x7FFFFFFFu);
                state_[i] = state_[(i + kFar) % state_.size()] ^ (y >> 1) ^ ((y & 1) != 0 ? 0x9908B0DFu : 0u);
            }
            at_ = 0;
        }
        std::uint32_t v = state_[at_++];
        v ^= v >> 11;
        v ^= (v << 7) & 0x9D2C5680u;
        v ^= (v << 15) & 0xEFC60000u;
        return v ^ (v >> 18);
    }

    std::array<std::uint32_t, 624> state_{};
    std::size_t at_ = 624;
};

nhood::TerrainRecord makeTerrain(const city::City& city, const std::string& type) {
    nhood::TerrainRecord out;
    out.width = city.columns * 2 - 2;
    out.height = city.rows * 2 - 2;
    out.seaLevel = kSeaLevel;
    out.type = type;
    out.heightColumns = out.extraColumns = out.width + 1;
    out.heightRows = out.extraRows = out.height + 1;
    out.heights.reserve(std::size_t{out.heightColumns} * out.heightRows);
    // A corner between two of the city's is their mean, one in the middle of a city tile the mean
    // of its four.
    const auto at = [&](std::uint32_t x, std::uint32_t y) { return city.heights[std::size_t{y} * city.columns + x]; };
    for (std::uint32_t y = 0; y < out.heightRows; ++y) {
        for (std::uint32_t x = 0; x < out.heightColumns; ++x) {
            const std::uint32_t x0 = x / 2, y0 = y / 2, x1 = x0 + x % 2, y1 = y0 + y % 2;
            out.heights.push_back((at(x0, y0) + at(x1, y0) + at(x0, y1) + at(x1, y1)) * 0.25f);
        }
    }
    out.extra.assign(out.heights.size(), 0);
    return out;
}

float cornerHeight(const nhood::TerrainRecord& terrain, std::uint32_t x, std::uint32_t y) {
    return terrain.heights[std::size_t{y} * terrain.heightColumns + x];
}

// The ground's height at a point on the map, each tile two triangles.
float groundHeight(const nhood::TerrainRecord& terrain, float x, float y) {
    const auto tile = [](float at, std::uint32_t count) { return std::min(static_cast<std::uint32_t>(at / kTile), count - 1); };
    const std::uint32_t i = tile(x, terrain.width), j = tile(y, terrain.height);
    const float u = x / kTile - static_cast<float>(i), v = y / kTile - static_cast<float>(j);
    const float near = cornerHeight(terrain, i, j), far = cornerHeight(terrain, i + 1, j + 1);
    if (u >= v) {
        const float side = cornerHeight(terrain, i + 1, j);
        return near + (side - near) * u + (far - side) * v;
    }
    const float side = cornerHeight(terrain, i, j + 1);
    return near + (far - side) * u + (side - near) * v;
}

void placeCentre(nhood::RoadRecord& road) {
    const auto& c = road.corners;
    for (std::size_t i = 0; i < 3; ++i) {
        road.center[i] = (c[0][i] + c[2][i]) * 0.5f;
    }
    road.bounds = {std::min(c[0][0], c[2][0]), std::min(c[0][1], c[2][1]), std::max(c[0][0], c[2][0]), std::max(c[0][1], c[2][1])};
}

void addSign(CityNeighborhood& out, const nhood::RoadRecord& road, std::uint8_t rotation, const CityImport& how) {
    if (road.piece != kThreeWay && road.piece != kFourWay) {
        return;
    }
    nhood::PlacedRecord sign;
    sign.type = road.piece == kThreeWay ? kThreeWayCrossing : kFourWayCrossing;
    sign.position = road.center;
    sign.angle = static_cast<float>(rotation) * 90.0f;
    sign.bounds = how.bounds(sign.type, sign.position, sign.angle);
    out.objects.decorations.push_back(sign);
}

void addRoads(CityNeighborhood& out, const city::City& city, const CityImport& how) {
    static constexpr std::array<std::uint32_t, 5> kTaken{kStraight, kEnd, kCorner, kThreeWay, kFourWay};
    constexpr std::array<std::array<std::uint8_t, 2>, 4> kCorners{{{0, 0}, {0, 1}, {1, 1}, {1, 0}}};
    for (const city::RoadTile& tile : city.roads) {
        const auto sides = streetSides(tile.sides);
        if (std::find(kTaken.begin(), kTaken.end(), tile.piece) == kTaken.end() || !sides) {
            continue;
        }
        const float left = std::nearbyint(tile.corners[0][0] / kTile), low = std::nearbyint(tile.corners[0][1] / kTile);
        // A broken file's tile off the map is left out.
        if (!(left >= 0 && low >= 0 && left + 2 <= static_cast<float>(out.terrain.width) && low + 2 <= static_cast<float>(out.terrain.height))) {
            continue;
        }
        for (const Piece& piece : piecesOf(*sides)) {
            nhood::RoadRecord road;
            for (std::size_t i = 0; i < kCorners.size(); ++i) {
                const std::uint32_t x = static_cast<std::uint32_t>(left) + piece.x + kCorners[i][0];
                const std::uint32_t y = static_cast<std::uint32_t>(low) + piece.y + kCorners[i][1];
                const auto& uv = kCorners[(i + piece.rotation) % kCorners.size()];
                road.corners[i] = {static_cast<float>(x) * kTile, static_cast<float>(y) * kTile, cornerHeight(out.terrain, x, y) + kRoadLift,
                                   static_cast<float>(uv[0]), static_cast<float>(uv[1])};
            }
            placeCentre(road);
            road.piece = piece.piece;
            road.value = tile.value;
            road.flags1 = 1;
            road.sides = piece.sides;
            addSign(out, road, piece.rotation, how);
            out.objects.roads.push_back(std::move(road));
        }
    }
}

// A bridge keeps the city tile's own height and shape, cut to the half its road runs along.
void addBridges(CityNeighborhood& out, const city::City& city) {
    constexpr std::uint8_t kAlongX = 5, kAlongY = 10;
    for (const city::BridgeTile& tile : city.bridges) {
        const auto sides = streetSides(tile.road.sides);
        if (sides != kAlongX && sides != kAlongY) {
            continue;
        }
        nhood::BridgeRecord bridge;
        auto& corners = bridge.road.corners;
        corners = tile.road.corners;
        if (sides == kAlongX) {
            corners[1][1] = corners[2][1] = (corners[1][1] + corners[0][1]) * 0.5f;
        } else {
            corners[2][0] = corners[3][0] = (corners[3][0] + corners[0][0]) * 0.5f;
        }
        placeCentre(bridge.road);
        // A broken file's bridge off the map is left out.
        const auto& c = bridge.road.center;
        if (!(c[0] >= 0 && c[1] >= 0 && c[0] <= static_cast<float>(out.terrain.width) * kTile && c[1] <= static_cast<float>(out.terrain.height) * kTile)) {
            continue;
        }
        bridge.road.piece = tile.road.piece;
        bridge.road.value = tile.road.value;
        bridge.road.flags1 = tile.road.rotation >> 7;
        // The game leaves a bridge's sides and end point unset, so whatever the memory held is in
        // its files. They stay zero here.
        bridge.start = tile.start;
        const float half = static_cast<float>(tile.road.rotation & 0x7F) * 3.14159265358979f * 0.25f;
        bridge.rotation = {0, 0, std::sin(half), std::cos(half)};
        out.objects.bridges.push_back(std::move(bridge));
    }
}

void addTrees(CityNeighborhood& out, const city::City& city, const CityImport& how) {
    constexpr float kStep = 5.3f;
    constexpr double kJitter = 2.6, kMostTurn = 359.0;
    constexpr float kEdge = 2.0f;  // no tree stands closer to the map's edge
    constexpr std::array<std::array<float, 2>, 9> kCells{
        {{-kStep, kStep}, {0, kStep}, {kStep, kStep}, {-kStep, 0}, {0, 0}, {kStep, 0}, {-kStep, -kStep}, {0, -kStep}, {kStep, -kStep}}};
    constexpr std::array<int, 5> kCounts{1, 3, 5, 7, 9};
    const float right = static_cast<float>(out.terrain.width) * kTile - kEdge, top = static_cast<float>(out.terrain.height) * kTile - kEdge;
    for (const city::TreeGroup& group : city.trees) {
        TreeRandom random(how.treeSeed);
        std::array<bool, kCells.size()> taken{};
        // Kinds 0 and 1 wrap around to the largest groups.
        const std::uint32_t size = std::min((group.kind & 0xF) - 2u, static_cast<std::uint32_t>(kCounts.size() - 1));
        for (int left = kCounts[size]; left > 0; --left) {
            std::size_t cell = random.below(static_cast<std::uint32_t>(kCells.size()));
            while (taken[cell]) {
                cell = (cell + 1) % kCells.size();
            }
            taken[cell] = true;
            const double dx = random.between(-kJitter, kJitter), dy = random.between(-kJitter, kJitter);
            nhood::PlacedRecord tree;
            tree.angle = static_cast<float>(random.between(0, kMostTurn));
            tree.position[0] = std::clamp(group.position[0] + static_cast<float>(kCells[cell][0] + dx), kEdge, right);
            tree.position[1] = std::clamp(group.position[1] + static_cast<float>(kCells[cell][1] + dy), kEdge, top);
            tree.position[2] = groundHeight(out.terrain, tree.position[0], tree.position[1]);
            tree.type = how.plant();
            tree.bounds = how.bounds(tree.type, tree.position, tree.angle);
            out.objects.flora.push_back(tree);
        }
    }
}

} // namespace

CityNeighborhood importCity(const city::City& city, const CityImport& how) {
    if (city.columns < 2 || city.rows < 2 || city.columns > 1024 || city.rows > 1024 ||
        city.heights.size() != std::size_t{city.columns} * city.rows) {
        throw std::runtime_error("city import: the ground does not match the city's size");
    }
    CityNeighborhood out;
    out.terrain = makeTerrain(city, how.terrainType);
    addTrees(out, city, how);
    addRoads(out, city, how);
    addBridges(out, city);
    return out;
}

} // namespace ts2::sim
