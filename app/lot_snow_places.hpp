#pragma once

#include "content/lot.hpp"
#include "scene/lot_snow.hpp"
#include "scene/scene.hpp"
#include "sim/world.hpp"

#include <array>
#include <memory>
#include <optional>

namespace app {

// Everything that decides where snow lies on a lot, as it is built now and with the objects in `world`.
ts2::scene::SnowPlaces lotSnowPlaces(std::shared_ptr<const ts2::content::Lot> lot, const ts2::sim::World& world, bool poolStylePonds);

// Where a piece of a fence or an awning stands, in the scene's coordinates: a rail by its middle, the
// others by their own place. None for anything else.
std::optional<std::array<float, 2>> fencePlace(const ts2::scene::Instance& instance);

} // namespace app
