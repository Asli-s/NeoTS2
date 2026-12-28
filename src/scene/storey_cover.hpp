#pragma once

#include "formats/array3d.hpp"
#include "scene/pick.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <span>

namespace ts2::scene {

// In the lot's own coordinates. Storeys count from 1, the ground's. `surface` is its surface grid, may be null.
bool floorBetween(const Scene& lot, const array3d::Array3D* surface, const std::array<float, 3>& from, const std::array<float, 3>& to, int storey,
                  int highest);

bool wallOrRoofBetween(const Scene& scene, const Picker& picker, std::span<const std::uint8_t> shown, const std::array<float, 3>& from,
                       const std::array<float, 3>& to);

} // namespace ts2::scene
