#pragma once

#include "render/renderer.hpp"
#include "scene/scene.hpp"

#include <cstdint>
#include <vector>

namespace app {

// The Sims (object ids) the camera sees: their middle inside the view. The list is the same one each
// call, filled anew.
const std::vector<std::int16_t>& simsInView(const ts2::scene::Scene& scene, const ts2::render::Camera& c, int width, int height);

} // namespace app
