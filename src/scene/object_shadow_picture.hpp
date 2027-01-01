#pragma once
// How the game frames a lot object's picture from the sun, and where the picture falls.

#include "scene/object_shadow.hpp"
#include "scene/scene.hpp"

#include <array>
#include <optional>

namespace ts2::scene::objectshadow {

// The camera the game frames a box (in world units) with from the sun line `toSun`: world to the
// picture's clip space (see Picture::camera), the box raised to `ground` where it reaches below
// it, with half a unit spare on either side across and up. None for a box under 0.15 in every
// direction or a sun the picture can't look along.
std::optional<std::array<float, 16>> boxCamera(std::array<float, 3> low, std::array<float, 3> high, const std::array<float, 3>& toSun,
                                               float ground = 0);

// The picture of a model at a facing, looking along the sun line `toSun` (toward the sun). The
// picture holds the box around the model's vertices, every group counted, turned to the facing,
// with half a unit spare on either side across. None for a model under 0.15 in every direction.
std::optional<Picture> picture(const Mesh& mesh, int meshIndex, int facing, const std::array<float, 3>& toSun);

// `joints` poses a mesh that follows its holder (see Mesh::followsHolder), which may be far from its bind pose.
std::optional<std::array<float, 16>> liveCamera(const Mesh& mesh, const Transform& at, const std::array<float, 3>& moved, float height,
                                                const std::array<float, 3>& toSun, const std::vector<Transform>* joints = nullptr);

// The pictures and places of a scene's objects whose shadow is Sun. `toSun` is in the lot's own
// frame, and `place` puts the lot where the scene shows it (its objects, floor heights and rooms are
// the lot's). The places come back in the scene's frame.
// An object taken away or hidden casts none.
Layout layout(const Scene& scene, const std::array<float, 3>& toSun, const Transform& place = {});

// The layout again after objects moved, came or went, under the same sun and rooms. It keeps the
// pictures of `was` in their order and adds new ones after them, so only those are left to draw.
Layout laidAgain(const Scene& scene, const Layout& was);

} // namespace ts2::scene::objectshadow
