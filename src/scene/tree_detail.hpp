#pragma once

#include "formats/scenegraph.hpp"

#include <array>
#include <map>
#include <string>
#include <vector>

namespace ts2::scene {

class SceneBuilder;

// Not in the original game: the detailed model for a neighborhood plant drawn with a simple one. Some
// plants are the far version of a lot object ("treeBirchSingleLOD90" of "treeBirchSingle"). `model` is
// the plant's model and `mesh` its mesh in the builder's scene. The detailed mesh is scaled to the
// height of the simple one, as a few of the pairs differ in size. The birches that have no pair get the
// single birch's model in shapes and colours of their own, and the hedgerow gets a
// tree's leaves. The two clumps and the tree with a fence get birches like those. Returns -1 without a detailed model.
int detailedPlant(SceneBuilder& builder, const std::string& model, int mesh);

// The looks the plant's trees share out among them, as meshes of the builder's scene (see variedTree). The
// first is `detail`, from detailedPlant. Trees and forests without a detailed model have their simple one in
// softer greens instead (see softerGreens, which takes `softened`). Plants that aren't single trees have one
// look, which is -1 when they are drawn as they are.
std::vector<int> plantLooks(SceneBuilder& builder, const std::string& model, int mesh, int detail, std::map<int, int>& softened);

// Which of `count` looks the plant at a position has, always the same one there.
std::size_t plantLookAt(const std::array<float, 3>& position, std::size_t count);

// The same as detailedPlant for a tree that stands on a lot, drawn with its far version in `colours` while the lot isn't
// played. The detailed mesh keeps its own size, the tree's size on the lot. Returns -1 also for anything
// but a tree, and when the detailed model lacks one of the colours.
int detailedLotTree(SceneBuilder& builder, const std::string& model, int mesh, const std::vector<scenegraph::MaterialOverride>& colours);

}  // namespace ts2::scene
