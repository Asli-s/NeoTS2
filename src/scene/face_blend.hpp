#pragma once

#include "formats/face_shape.hpp"
#include "formats/scenegraph.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// A face region's weights: each point of its mask mesh, by texture coordinates.
struct MaskPoint {
    float u = 0, v = 0, weight = 0;
};
using FaceMasks = std::map<std::string, std::vector<MaskPoint>>;

// Two regions the blend takes together, in FaceInfo's order, and the regions moved up or down to
// keep the seam between them in its range.
struct FacePair {
    std::string a, b, up, down;
};

// How far apart, in height, two regions' seam may be for a face of one age and gender: the mean
// height of region a's full-weight vertices less region b's. FaceInfo's age numbers are the face
// shape's (0 toddler to 5 baby), and so are its genders.
struct FaceRange {
    std::uint32_t age = 0, gender = 0;
    std::string a, b;
    float low = 0, high = 0;
};

struct FaceInfo {
    std::vector<FacePair> pairs;
    std::vector<FaceRange> ranges;
};

// Each face region, from parent `a` (true) or `b`.
using FacePicks = std::vector<std::pair<std::string, bool>>;

// A mask mesh's points. A point's weight is its vertex colour's alpha, and points weighing nothing
// are left out.
std::vector<MaskPoint> maskPoints(const scenegraph::Mesh& mesh);

// The face pairs and seam ranges a FaceInfo resource lists, in order. Throws when it can't be read.
FaceInfo readFaceInfo(std::span<const std::uint8_t> bytes);

// The face pairs a FaceInfo resource lists, in order. Throws when it can't be read.
std::vector<FacePair> readFacePairs(std::span<const std::uint8_t> bytes);

// Whether a newborn's face is blended at all: without picks, or without a baby face in either
// parent's shape, the game leaves the base face as it is, its normals too.
bool blendsBabyFace(const std::optional<faceshape::FaceShape>& a, const std::optional<faceshape::FaceShape>& b, const FacePicks& picks);

// Turns the base baby face `mesh` into a newborn's: each region is taken from parent `a` or `b` as
// `picks` say (a region missing from them from `a`), in the order of `pairs`, both regions of a pair
// only when both have masks. Copied vertices move toward the parent's by the region's mask weight.
// The hair and neck stay as the base has them, and normals are made again from the new triangles
// except where the "normals" mask keeps the base's.
void blendBabyFace(scenegraph::Mesh& mesh, const std::optional<faceshape::FaceShape>& a, const std::optional<faceshape::FaceShape>& b,
                   const FacePicks& picks, const FaceMasks& masks, const std::vector<FacePair>& pairs);

// Turns a base face `mesh` into a face template's (face archetype), as the game builds a made Sim's
// face at full weight: each vertex of the template's mesh, group by group, takes the place of every
// base vertex at its texture coordinates, the last one winning. Base vertices it doesn't reach, and
// the hair and neck, stay as they are. Normals are made again from the new triangles except where
// the "normals" mask keeps the base's.
void applyFaceTemplate(scenegraph::Mesh& mesh, const scenegraph::Mesh& faceTemplate, const FaceMasks& masks);

// Moves a base face to a Sim template's face shape. Normals are made again except where the
// "normals" mask keeps the base's.
void applyFaceShape(scenegraph::Mesh& mesh, const faceshape::FaceShape::Mesh& shape, const FaceMasks& masks);

} // namespace ts2::scene
