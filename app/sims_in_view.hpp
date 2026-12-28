#pragma once

#include "render/renderer.hpp"
#include "scene/scene.hpp"

#include <cstdint>
#include <vector>

namespace app {

// The object ids of the actors drawn in the last frame. The list is the same one each call, filled anew.
const std::vector<std::int16_t>& simsInView(const ts2::scene::Scene& scene, const ts2::render::IRenderer& renderer,
                                            const ts2::render::Camera& c, int width, int height);

} // namespace app
