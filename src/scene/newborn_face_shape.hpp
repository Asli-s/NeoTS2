#pragma once

#include "formats/face_shape.hpp"
#include "scene/assets.hpp"
#include "scene/face_blend.hpp"
#include "scene/face_sliders.hpp"
#include "scene/outfit_catalog.hpp"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

// A newborn's face shape (LxNR) for its character file, blended from its parents' as the game does
// at a birth. `picks` names the parent each region comes from, parent `a` when it names none.
//
// The arithmetic is the game's at double precision, as it runs until its graphics device is reset
// (after a reset its results differ in the last bits, open question LT-3).
//
// None, with a warning, when a base face or FaceInfo is missing.
std::optional<faceshape::FaceShape> newbornFaceShape(Assets& assets, const faceshape::FaceShape& a, const faceshape::FaceShape& b,
                                                     const FacePicks& picks, const std::string& skinTone, bool seamLimits = true);

// A Sim's face shape as Make New Character makes it: for every age, gender and level of detail, the
// base face of skin tone `skinTone` moved to the face template of `family` (catalog order, see
// OutfitCatalog) for that age and gender, as applyFaceTemplate moves it. A mesh with no such template
// (every baby's) and every mesh of a Sim with no family move nothing. None, with a warning, when a
// base face is missing or a template can't be read.
std::optional<faceshape::FaceShape> madeFaceShape(Assets& assets, const std::vector<CatalogPart>& faceTemplates, const std::string& family,
                                                  const std::string& skinTone);

// A face edited in Create a Sim, every age, gender and level: the `start` face (the base face where
// it has no mesh) changed by `steps` in order. None, with a warning, when a base face is missing.
std::optional<faceshape::FaceShape> editedFaceShape(Assets& assets, const OutfitCatalog& catalog, const faceshape::FaceShape& start,
                                                    std::span<const FaceStep> steps, const std::string& skinTone);

// `ageFlag` is a catalog age flag, `genderFlag` 1 female, 2 male. `skinTone` only counts when the catalog has
// no plain face.
std::optional<std::vector<std::uint8_t>> baseFaceNode(Assets& assets, std::uint32_t ageFlag, std::uint32_t genderFlag, bool far,
                                                      const std::string& skinTone);

// One mesh of a newborn's face (face shape age and gender, near or far away): the base face mesh's
// vertices moved to the blended face, and their normals, three floats each per vertex. Each
// triangle corner takes its triangle's unit normal, or the base's where the "normals" mask is
// above 0, and each vertex the unit-length sum of its corners' normals.
struct NewbornFaceVertices {
    std::vector<float> positions, normals;
    std::vector<float> uvs;  // two per vertex, from editedFaceVertices only
};

// One mesh of one age and gender of editedFaceShape's face, quick enough for a slider's drag.
std::optional<NewbornFaceVertices> editedFaceVertices(Assets& assets, const OutfitCatalog& catalog, const faceshape::FaceShape& start,
                                                      std::span<const FaceStep> steps, const std::string& skinTone, std::uint8_t age,
                                                      std::uint8_t gender, bool far = false);

std::optional<NewbornFaceVertices> newbornFaceVertices(Assets& assets, const faceshape::FaceShape& a, const faceshape::FaceShape& b,
                                                       const FacePicks& picks, const std::string& skinTone, std::uint8_t age,
                                                       std::uint8_t gender, bool far, bool seamLimits = true);

// One mesh of a made Sim's face (face shape age and gender, near or far away), as madeFaceShape
// moves it, with its normals made by the newborn rule, also where the template has no mesh of that
// age. None when the base face is missing or a template can't be read.
std::optional<NewbornFaceVertices> madeFaceVertices(Assets& assets, const std::vector<CatalogPart>& faceTemplates, const std::string& family,
                                                    const std::string& skinTone, std::uint8_t age, std::uint8_t gender, bool far);

// The same for a Sim template's face shape laid on the base face. The base face where the shape has
// no fitting mesh. None when the base face is missing.
std::optional<NewbornFaceVertices> shapedFaceVertices(Assets& assets, const faceshape::FaceShape& shape, const std::string& skinTone,
                                                      std::uint8_t age, std::uint8_t gender, bool far);

std::optional<scenegraph::Mesh> farFaceMesh(Assets& assets, const std::string& skinTone, std::uint8_t age, std::uint8_t gender,
                                            const std::optional<NewbornFaceVertices>& face);

// A grip's place on a new Sim's face (glasses_grip, mouth_grip), for its model's bone adjustments.
struct FaceGrip {
    std::string bone;
    std::array<float, 3> translation{};
    std::array<float, 4> rotation{};  // quaternion x, y, z, w
};

// The grips of a newborn's face model at character file age number `age` (7 young adult) and
// catalog gender flag `genderFlag`, glasses then mouth. Each starts from the grip's node in the
// catalog face model of the age (the adult's for a baby and a young adult), else in the skeleton
// model `skeletonName`. Apart from a baby's, each then moves by the mean move of its face region's
// full-weight triangle corners in the blended face ("eyes" for the glasses, "mouth" for the mouth),
// turned into the grip's parent joint's space. Its rotation is the node's. A grip whose node is
// missing, or whose region has no full-weight corner, is left out. `singlePrecision` gives the
// game's results after its graphics device is reset (open question LT-3), for checks against such
// saves. Throws std::runtime_error when the skeleton or face model can't be read.
std::vector<FaceGrip> newbornFaceGrips(Assets& assets, const faceshape::FaceShape& a, const faceshape::FaceShape& b, const FacePicks& picks,
                                       const std::string& skinTone, int age, std::uint32_t genderFlag, const std::string& skeletonName,
                                       bool singlePrecision = false, bool seamLimits = true);

// The grips of a made Sim's face model, by the newborn rule with its face moved to the face template
// (see madeFaceShape) in place of the blended face. Throws when a template can't be read.
std::vector<FaceGrip> madeFaceGrips(Assets& assets, const std::vector<CatalogPart>& faceTemplates, const std::string& family,
                                    const std::string& skinTone, int age, std::uint32_t genderFlag, const std::string& skeletonName);

std::vector<FaceGrip> shapedFaceGrips(Assets& assets, const faceshape::FaceShape& shape, const std::string& skinTone, int age,
                                      std::uint32_t genderFlag, const std::string& skeletonName);

// An overlay's base texture, its drawing order (lowest first) and its material's name without
// "_txmt".
struct FaceOverlayTexture {
    std::string texture;
    std::uint32_t layer = 0;
    std::string material;
};

// What a new Sim's face material at one age is made from. A texture is empty when the catalog has no such
// overlay. `others` has one for each family asked for, in that order.
struct FaceMaterialParts {
    std::vector<std::uint8_t> catalogMaterial;
    FaceOverlayTexture eye, brow;
    std::vector<FaceOverlayTexture> others;
};

std::optional<std::vector<std::uint8_t>> baseFaceMaterial(Assets& assets, std::uint32_t ageFlag, std::uint32_t genderFlag, const std::string& skinTone);

// For a face whose skin texture is missing: medium skin's, or the plain mannequin face, which pets always get.
std::string standInFaceTexture(Assets& assets, std::uint32_t age, std::uint32_t gender, std::uint32_t species);

// The part baseFaceMaterial takes its material from.
std::optional<scenegraph::Link> baseFacePart(Assets& assets, std::uint32_t ageFlag, std::uint32_t genderFlag, const std::string& skinTone);

// None when the catalog has no base face part or material for the age, gender and tone.
std::optional<FaceMaterialParts> newbornFaceMaterialParts(Assets& assets, std::uint32_t ageFlag, std::uint32_t genderFlag, const std::string& skinTone,
                                                          const std::string& eyeColour, const std::string& hairTone, const std::string& browFamily,
                                                          std::span<const std::string> otherFamilies = {});

} // namespace ts2::scene
