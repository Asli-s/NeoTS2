#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

namespace ts2::city {

// A SimCity 4 city file, from which the game makes a custom neighborhood. Only what the game takes
// is read: the ground, the road tiles, the bridge tiles and the trees. Positions are in
// neighborhood units, x and y along the ground and z up.

// One tile of road. A corner is its position, then u and v.
struct RoadTile {
    std::array<std::array<float, 5>, 4> corners{};
    std::uint32_t piece = 0;    // the road texture, or the model of a bridge tile
    std::uint32_t value = 0;    // meaning not known yet, kept in the neighborhood's road
    std::uint8_t rotation = 0;  // quarter turns, the top bit a flag the neighborhood keeps
    std::uint32_t sides = 0;    // a byte per side: 0 no road, 2 a street, others other networks
};

struct BridgeTile {
    RoadTile road;
    std::array<float, 3> start{};
};

// A group of trees. The low 4 bits of its kind say how many stand there.
struct TreeGroup {
    std::uint32_t kind = 0;
    std::array<float, 3> position{};
};

struct City {
    std::uint32_t columns = 0, rows = 0;  // ground corners each way
    std::vector<float> heights;           // row by row
    std::vector<RoadTile> roads;
    std::vector<BridgeTile> bridges;
    std::vector<TreeGroup> trees;
};

// Why a file gives no neighborhood. The game shows a message for each.
enum class Problem { Unreadable, NotSmall };

// The corners each way of a small city, the only size the game takes.
constexpr std::uint32_t kSmallCityCorners = 65;

// Whether the package is a city the game takes, without reading what stands on it.
std::optional<Problem> checkCity(std::span<const std::uint8_t> file);

// Reads a small city. Records the game can't read are left out one by one, as it does.
std::variant<City, Problem> readCity(std::span<const std::uint8_t> file);

// The readers of each resource, for a body already unpacked.
std::vector<RoadTile> readRoadTiles(std::span<const std::uint8_t> body);
std::vector<BridgeTile> readBridgeTiles(std::span<const std::uint8_t> body);
std::vector<TreeGroup> readTreeGroups(std::span<const std::uint8_t> body);

} // namespace ts2::city
