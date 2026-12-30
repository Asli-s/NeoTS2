#pragma once

#include "formats/face_shape.hpp"
#include "scene/assets.hpp"
#include "scene/face_blend.hpp"
#include "scene/builder.hpp"

#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// The face region masks and pairs every newborn's face is blended with, read on first use and kept
// for the babies after.
struct NewbornFaceData {
    std::once_flag read;  // meshes are built on several threads
    FaceMasks masks;
    std::vector<FacePair> pairs;
};

// The change that turns the base baby face (buFace) into a newborn's face blended from its parents'.
// Without picks, or when a parent's shape has no baby face, the base face stays, as in the game. Each
// region comes from parent `a` (true) or `b` as `picks` say, in the game's face pair order (FaceInfo),
// missing ones from `a`, its vertices moved toward the parent's by the region's mask weight. Hair and
// neck stay as the base has them, and normals are remade except where the base's are kept. `gender` is
// 1 female, 2 male, 0 for no simpler mesh.
MeshEdit newbornFaceEdit(Assets& assets, std::shared_ptr<NewbornFaceData> data, std::string key, std::optional<faceshape::FaceShape> a,
                         std::optional<faceshape::FaceShape> b, std::vector<std::pair<std::string, bool>> picks, std::uint32_t gender = 0,
                         std::string skinTone = {});

// The mesh of a shape (SHPE) resource: the first of its geometry nodes that has one, looking from
// node `from` on. None when missing.
struct MeshSource {
    std::vector<std::uint8_t> node, mesh;  // the geometry node (GMND) and the mesh (GMDC) it draws
};
std::optional<MeshSource> shapeMeshSource(Assets& assets, const scenegraph::Link& link, std::size_t from = 0);
std::optional<scenegraph::Mesh> shapeMesh(Assets& assets, const scenegraph::Link& link, std::size_t from = 0);

// The face region masks (face region sets) for a face of age flag `age`, by region name, the first
// of each name. Faces of every age share the "hairneck" and "normals" masks.
FaceMasks faceRegionMasks(Assets& assets, std::uint32_t age);

enum class SavedShape { Born, Worn };
std::optional<faceshape::FaceShape> faceShapeOf(const std::filesystem::path& characterFile, SavedShape which = SavedShape::Born);
std::optional<faceshape::FaceShape> faceShapeOf(std::span<const std::uint8_t> characterFile, SavedShape which = SavedShape::Born);

} // namespace ts2::scene
