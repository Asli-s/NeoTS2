#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

// The routes cars drive along a neighborhood's roads. Each route has one car, which starts over at
// the route's first tile when it reaches the last.

// A road tile and the sides its road runs off: bit 0 toward lower x, 1 toward higher y, 2 toward
// higher x, 3 toward lower y.
struct RoadCell {
    int x = 0, y = 0;
    std::uint8_t sides = 0;
};

using CarRoute = std::vector<std::array<int, 2>>;  // tiles, each beside the one before

// Up to 10 routes of 20 to 220 tiles. Each starts at a road tile in list order and turns at random,
// back only at a dead end, and the routes together pass a tile at most 4 times. `seed` picks the turns.
std::vector<CarRoute> carRoutes(std::span<const RoadCell> roads, std::uint32_t seed);

// The lines cars follow over one tile, for a car that came in over its side toward lower x and
// drives on the right: straight on, turning right, turning left and turning back. In world units
// from the tile's corner.
struct CarTracks {
    std::array<std::vector<std::array<float, 2>>, 4> lines;
    bool complete() const;
};

// Reads the AutomataTracks section of Neighborhood.ini. A line that can't be read stays empty.
CarTracks parseCarTracks(std::string_view ini);

// A neighborhood's terrain heights, row by row, `columns` corners in each, as the game blends them
// for cars: each tile is two triangles split from its first corner to the one across.
struct CornerHeights {
    std::span<const float> heights;
    std::uint32_t columns = 0;
    float at(float x, float y) const;  // 0 off the terrain
};

// The points in the world a car passes on `route`, on the ground. The route's first and last tiles
// only give the car its way in and out.
std::vector<std::array<float, 3>> carPath(const CarRoute& route, const CarTracks& tracks, bool onRight, const CornerHeights& ground);

// The effect that drives a car along a path, by the neighborhood's type (see nhoodid::NeighborhoodId).
std::string carEffect(std::int32_t neighborhoodType);

} // namespace ts2::scene
