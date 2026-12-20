// The holes dirt piles leave in a lot's ground, where a pet or a Sim dug. The pile's model goes down
// into the ground, and the game draws no ground where the pile's mask texture is solid.

#pragma once

#include "scene/scene.hpp"

#include <vector>

namespace ts2::scene {

// One hole: the mask of the pile's size (see dirtPileMask) and the lot's frame to the pile's, which
// has the tile the mask covers around its middle.
struct GroundHole {
    const Image* mask = nullptr;
    Transform toPile;
};

// The mask texture of a dirt pile by its graphic (object data 0): 2 small, 3 medium, 4 large. Null
// for one just begun, which has no hole yet.
const char* dirtPileMask(int graphic);

// Cuts these holes, and only these, into the lot's ground as drawn (see Scene::lotGround). Returns the
// meshes it changed, none when the ground had no holes and gets none.
std::vector<std::size_t> cutGroundHoles(Scene& scene, const std::vector<GroundHole>& holes);

} // namespace ts2::scene
