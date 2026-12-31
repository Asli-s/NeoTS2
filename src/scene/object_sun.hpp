#pragma once

#include "scene/lot_shadow.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

namespace ts2::scene::objectsun {

// How much of the sun reaches a point under the buildings' shadow: all of it off the shadow's grid
// or above the shadow, fading out over `zone` below it.
float at(const lotshadow::Grid& shadow, float zone, const std::array<float, 3>& point);

// Where an object of this type is tested. The game never tests stairs, so they stay sunlit in a
// building's shadow. With lights by type they are tested just above their top.
SunTest testFor(std::uint32_t objectType);

// The points an instance is tested at, one per primitive of its mesh, by its SunTest.
std::vector<std::array<float, 3>> testPoints(const Scene& scene, const Instance& instance);

// Sets every lot object's Instance::sun from its test points.
void shade(Scene& scene, const lotshadow::Grid& shadow, float zone);

// The same for one object wherever it stands (see Scene::thingSun), for objects created or moved
// after the lot was lit.
ThingSun thingSun(std::shared_ptr<const lotshadow::Grid> shadow, float zone);

} // namespace ts2::scene::objectsun
