#pragma once

#include "formats/city_file.hpp"
#include "formats/nhood_objects.hpp"
#include "formats/nhood_terrain.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace ts2::sim {

// The object catalog's crossing signs, which the game stands on every three-way and four-way
// crossing of the roads it makes.
constexpr std::uint32_t kThreeWayCrossing = 0x31;
constexpr std::uint32_t kFourWayCrossing = 0x32;

struct CityImport {
    std::string terrainType;  // "Temperate", "Desert", "Dirt" or "Concrete"
    // One seed for the whole import, so every group of trees spreads the same way, as in the game.
    std::uint32_t treeSeed = 0;
    std::function<std::uint32_t()> plant;  // the catalog guid of the next tree
    // The ground a plant or sign of the given guid covers at a place, turned by an angle in degrees.
    std::function<std::array<float, 4>(std::uint32_t type, const std::array<float, 3>& position, float angle)> bounds;
};

struct CityNeighborhood {
    nhood::TerrainRecord terrain;
    nhood::ObjectsRecord objects;
};

// Makes a neighborhood's ground, roads, bridges, trees and crossing signs from a city, as the game
// does for a custom neighborhood. Each city tile becomes two by two neighborhood tiles.
CityNeighborhood importCity(const city::City& city, const CityImport& how);

} // namespace ts2::sim
