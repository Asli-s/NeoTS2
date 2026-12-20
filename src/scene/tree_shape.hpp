#pragma once

#include "scene/scene.hpp"

#include <cstddef>
#include <map>

namespace ts2::scene {

// The two trees of the functions below in another season than summer. Bare and snowy trees show no leaves
// to measure, so the shape comes from the summer trees. The result keeps the season's own pictures and
// colours, without tints.
struct SeasonTrees {
    const Mesh& full;
    const Mesh& simple;
};

// Not in the original game: `full`, a detailed tree, made to look like `simple`, a neighborhood tree drawn
// with a few pictures of itself. The crown takes the outline and the leaf colour of those pictures. Trees
// of another `kind` number are also turned, twisted and mirrored differently, so that their branches
// differ. Both meshes' materials and images are the scene's, which also gets the tinted ones. Returns a mesh without primitives when either
// tree shows no leaves.
Mesh shapedTree(Scene& scene, const Mesh& full, const Mesh& simple, int kind, const SeasonTrees* season = nullptr);

// Not in the original game: `full`, a detailed fir, made as high, wide and coloured as `simple`, a
// neighborhood pine drawn with a few pictures of its needles. The fir's boughs are used twice and hang
// down, so that the tree is dense from the side too. Both meshes' materials and images are the scene's, which also gets
// the tinted ones. Returns a mesh without primitives when either tree shows nothing to go by.
Mesh shapedPine(Scene& scene, const Mesh& full, const Mesh& simple, const SeasonTrees* season = nullptr);

// Not in the original game: the neighborhood's hedgerow in full. Each bush of `simple`, a few crossed pictures
// around one middle, becomes the crown of `full`, a detailed tree, without its flowers and wood. The crowns
// take the size and leaf colour of their bushes. Both meshes' materials and images are the scene's, which
// also gets the tinted ones. Returns a mesh without primitives when `simple` isn't such a row or `full`
// shows no leaves. In autumn the leaves may be of any colour. A bare hedge takes all of `full`, a bare tree,
// in its own colours.
enum class HedgeLook { Green, Autumn, Bare };
Mesh shapedHedge(Scene& scene, const Mesh& full, const Mesh& simple, HedgeLook look = HedgeLook::Green);

// Not in the original game: the trees of `simple`, a clump of them or one behind a fence, in full. Each,
// a few crossed pictures around one trunk, becomes a shapedTree of `full` in its place. What shows no
// leaves, such as the fence, stays as it is. Both meshes' materials and images are the scene's, which also
// gets the tinted ones. Returns a mesh without primitives when `simple` is too detailed to be such a clump
// or either mesh shows no leaves.
Mesh shapedClump(Scene& scene, const Mesh& full, const Mesh& simple, const SeasonTrees* season = nullptr);

// Not in the original game: `plant` with softer greens than its pictures have, which look neon beside the
// trees of lots. The changed pictures are added to the scene, and `softened` remembers them by the image
// each was made from.
Mesh softerGreens(Scene& scene, const Mesh& plant, std::map<int, int>& softened);

// How many looks variedTree gives a tree.
constexpr std::size_t kTreeLooks = 8;

// Not in the original game: `tree` in another of its looks, so that trees of one kind don't look alike.
// Each is turned, sized and tinted its own way, leans a little, and every other one is mirrored. Look 0 is
// the tree itself. The tinted materials are added to the scene.
Mesh variedTree(Scene& scene, const Mesh& tree, std::size_t look);

}  // namespace ts2::scene
