#pragma once

#include "scene/scene.hpp"

namespace ts2::scene {

// Not in the original game: gives each primitive of a mesh lists of fewer and fewer triangles for when
// it is small on screen (see Primitive::lighter). Edges are closed up, the flattest and shortest first,
// while the surface stays within a small share of the mesh's height of where it was. What is thinner
// than that, such as the smallest branches, goes away. A crown of many separate leaves gets fewer but
// larger ones instead, whose vertices are added after the others.
void makeLighter(Mesh& mesh);

}  // namespace ts2::scene
