#pragma once

#include "content/lighting.hpp"
#include "formats/scenegraph.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

class Assets;

// The age a Create-A-Sim part picture is made for, which picks its camera and pose. Young adults
// and elders take the adults'.
enum class PictureAge { Toddler, Child, Teen, Adult };
PictureAge pictureAge(std::uint32_t age);  // from an age flag (1 toddler, 2 child, 4 teen...)

// The single-frame pose (an animation name without "_anim") the Sim of a part picture stands in,
// except for bottoms pictures.
std::string picturePose(PictureAge age);

// The camera and lights of a part picture, in the space of the picture's Sim standing at the origin.
struct PictureView {
    std::array<float, 3> eye{}, target{}, up{0, 0, 1};
    float fovY = 0, nearPlane = 0, farPlane = 0;  // radians from top to bottom, then world units
    ObjectLighting lighting;
    static constexpr unsigned kSize = 256;  // the picture is this many pixels square
};

// The view from picture camera `cameraNode` (a model whose camera node holds a lens), lit by the
// lights of the picture light rig `rig` (a model of light nodes) with the light files' settings
// over each light's own. Nullopt when the camera can't be read.
std::optional<PictureView> pictureView(const scenegraph::ResourceNode& cameraNode, const scenegraph::ResourceNode& rig,
                                       const std::vector<scenegraph::LightResource>& rigLights, const content::Lighting& lighting);

// The view a hair's picture is drawn with, from the game's files. Nullopt when they can't be read.
std::optional<PictureView> hairPictureView(Assets& assets, PictureAge age);
// The same for one of Create-A-Sim's picture shots, the camera named after the age and `shot`
// ("face_hair_square" for hairs, "face_fullFace_cropH" for a whole face, "face_brow_square" for eyebrows).
std::optional<PictureView> casPictureView(Assets& assets, PictureAge age, const std::string& shot);
// The same for a pet's picture, whose cameras are named after its species (a flag, 2 large dog, 4 small
// dog, 8 cat), and the pose the pet sits in for its head and collar.
std::optional<PictureView> petPictureView(Assets& assets, std::uint32_t species, const std::string& shot);
std::string petPicturePose(std::uint32_t species);
// The pose of a whole pet's picture, which stands.
std::string petStandPose(std::uint32_t species);

// The shot and pose a clothing piece's picture is drawn with, from the piece's part flags (`parts`):
// a top alone "clothes_tops_square", a bottom alone "clothes_bottoms_cropH" in the lower body pose,
// anything else "clothes_fullbody_cropH". Toddlers always stand in their clothing pose.
std::string clothingPictureShot(std::uint32_t parts);
// And of a human face overlay's picture by its kind and bin: eyebrows and jewelry close up, others on
// the whole face.
std::string overlayPictureShot(std::uint32_t subtype, std::uint32_t bin);
std::string clothingPicturePose(PictureAge age, std::uint32_t parts);

// The view for the catalog picture of an object with no picture of its own: lit by the "Thumbnails"
// light rig's four brightest lights, from a camera turned 160 degrees about z and tilted 30 degrees
// down that fits the model's box `low` to `high`. Nullopt when the rig can't be read or the box is empty.
std::optional<PictureView> objectPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high);
// The same for a model that names its own picture camera (its "thumbnailExtension" data list): the
// camera model `camera` (a name ending "_cres"), which looks at the model as it stands at the origin.
std::optional<PictureView> objectPictureView(Assets& assets, const std::string& camera);
// The view for an awning's catalog picture, whose box is `low` to `high`: like an object's, turned 150
// degrees and tilted 25, and a tenth further away.
std::optional<PictureView> awningPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high);
// The same for a dormer, seen from its front.
std::optional<PictureView> dormerPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high);
// The same for a foundation, deck or stage, seen from the front or, for a diagonal kind, at a corner.
std::optional<PictureView> platformPictureView(Assets& assets, std::array<float, 3> low, std::array<float, 3> high, bool diagonal);
// The view for model `model` (a name ending "_cres") with box `low` to `high`: its own picture
// camera when it names one, else the camera that fits the box.
std::optional<PictureView> modelPictureView(Assets& assets, const std::string& model, std::array<float, 3> low, std::array<float, 3> high);
// The object picture is drawn this many pixels square.
inline constexpr unsigned kObjectPictureSize = 128;

// Where the household's family picture is taken (casNeighborhoodPose_cres): each slot's place by
// its number (the simMark_<n> nodes), and the view from camera `camera` (a letter, see
// sim::FamilyPicture) lit by the stage's lights. Nullopt when the game's files can't give them.
struct FamilyPictureStage {
    std::map<int, Transform> slots;
    PictureView view;
    static constexpr unsigned kSize = 512;  // the picture is this many pixels square
};
std::optional<FamilyPictureStage> familyPictureStage(Assets& assets, const std::string& camera);

// What a photo booth's four pictures are like.
enum class BoothMood { Normal, Romantic, Goofy };
constexpr const char* kBoothBackdrop = "photoBoothBackdrop";
// Where they are taken, before the backdrop model lit by its spot lights: a Sim alone stands in slot
// 3, two Sims in slots 1 and 2. Nullopt when the game's files can't give it.
std::optional<FamilyPictureStage> photoBoothStage(Assets& assets);
// The pose (an animation name without "_anim") of the Sim in slot `slot` in picture `number` (1 to 4).
// A vampire alone has poses of its own for the normal mood.
std::string photoBoothPose(BoothMood mood, int number, int slot, bool child, bool vampire);

} // namespace ts2::scene
