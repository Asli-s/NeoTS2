#pragma once

#include "sim/inventory.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ts2::sim {

class CodeSource;
class World;

// The dishes in a neighbor's inventory they can enter in a food contest, as places in its singular
// tokens: full serving platters and bowls, only the best one of each food.
[[nodiscard]] std::vector<std::size_t> contestDishes(const World& world, CodeSource& code, const Inventory& inventory, std::int16_t neighbor);

} // namespace ts2::sim
