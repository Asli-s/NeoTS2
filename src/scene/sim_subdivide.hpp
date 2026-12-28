// Not in the original game: Sims built with smoother meshes, the Smoother Sims launcher option.
#pragma once

#include "scene/scene.hpp"

namespace ts2::scene {

// Whether Sims' bodies and faces are built smoother (see smoothSubdivide). Set once at start,
// before any Sim is built. Off by default.
void setSmoothSims(bool on);
bool smoothSims();

// Splits each of `p`'s triangles in four and rounds the surface as Loop subdivision does, the
// smoothing modelling tools use on triangle meshes. Points move only in or out along the surface,
// so textures stay where they were, and half of Loop's inward pull is given back against the curved
// surface the mesh's normals describe, so thin parts such as fingers keep their size. Where surfaces
// touch, such as closed lips, all of it is given back, so no gap opens. Borders stay
// where they are, so the mesh still meets the ones beside it, and edges the mesh splits with
// normals more than 30 degrees apart stay sharp. New vertices take their other data (texture
// coordinates, colours, tangents, eye coordinates, joint weights, normals and their deltas) from
// the edge they split. Morphs move each vertex to where smoothing the morphed mesh would put it, so
// a face keeps its rounding as it changes. A primitive without normals or triangles is left as it is.
void smoothSubdivide(Primitive& p);

// Made once from a primitive before smoothing. Null when smoothSubdivide leaves it as it is.
struct SmoothFollow;
std::shared_ptr<const SmoothFollow> smoothFollow(const Primitive& unsmoothed);
std::size_t smoothedVertices(const SmoothFollow& follow);

// Moves a smoothed primitive as smoothing would when its original vertices move by `moves` and take
// `normals`. Morphs aren't made again. False, changing nothing, when the sizes don't fit.
bool followSmoothing(const SmoothFollow& follow, const std::vector<float>& moves, const std::vector<float>& normals,
                     std::vector<float>& positions, std::vector<float>& smoothedNormals);

} // namespace ts2::scene
