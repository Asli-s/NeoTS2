#pragma once

#include "scene/rig.hpp"
#include "scene/scene.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace ts2::scene {

// What a portrait's pose and framing depend on.
struct PortraitKind {
    std::uint32_t age = 0, gender = 0, species = 1;  // as its look has them (see SimLook)
    std::uint16_t lifeStates = 0;                    // person data 0x54
};
PortraitKind portraitKind(const Actor& actor);

// How many UI poses a Sim can be drawn in for its portrait.
int portraitPoseCount(const PortraitKind& kind);

// The animation (without "_anim") of UI pose `pick` (1 to portraitPoseCount): "a-UIPose-M03" for an
// adult man, "a-UIPose-FVampire03" for a vampire woman, "c-..." for children, "p-..." for toddlers and
// babies, "d-UIPose-pose2" for a big dog. Teens and elders use the adults' poses.
std::string portraitPose(const PortraitKind& kind, int pick);

// The poses of the Sim on a hate letter.
constexpr int kHateLetterPoses = 2;
std::string hateLetterPose(int pick);

// The camera a portrait is drawn with: in front of the Sim's head, looking straight back at it.
struct PortraitCamera {
    std::array<float, 3> eye{}, target{};
    std::array<float, 3> up{0, 0, 1};  // the Sim's up, so a Sim lying in someone's arms is the right way up
    float fovY = 0, nearPlane = 0, farPlane = 0;
    static constexpr unsigned kSize = 256;  // the picture is this many pixels square
};

// The portrait camera for a Sim standing at `place` whose head joint is at `head` in its model. A pet's
// head is framed by a box for its species, a young one's by a smaller box.
PortraitCamera portraitCamera(const Transform& place, const std::array<float, 3>& head, const PortraitKind& kind = {});

// The appearance editor's Sim view camera for a `width` x `height` view of a Sim at the origin
// (facing +y) whose head joint is at `head`: it frames a box round the head (0.3 wide and deep,
// from 0.1 below the joint to 0.2 above it) with a 20 degree view across, from straight in front.
// The Sim is turned `turn` radians about its up axis (positive turns its face to the view's right).
// `away` moves the camera that many times as far off.
PortraitCamera simViewCamera(const std::array<float, 3>& head, unsigned width, unsigned height, float turn = 0, float away = 1);

// How a dialog's script sets its Sim view: the view across in radians (twice its kFOV) and whether the
// eye rises as it comes nearer (its kVerticalOffset).
struct ViewLens {
    float across = 0.34906585f;
    bool rises = true;
};

// Plan Outfit's Sim view camera for a `width` x `height` view of a Sim at the origin (facing +y) whose
// posed box has its centre at `centre`. As simViewCamera, it fits a box 1 wide and 2 deep, whatever
// the Sim's size, from 0.9 of the distance that fits it, and looks level at the centre. The Sim starts
// turned 45 degrees to the view's left, as the dialog's kZAxisRotation (225 degrees) sets it against
// the appearance editor's 180.
// With `zoom`, as Plan Business Outfit's camera buttons set it, the eye stands at that part of the
// distance and rises as it comes nearer, so it ends near the Sim's head.
PortraitCamera outfitViewCamera(const std::array<float, 3>& centre, unsigned width, unsigned height, float turn = 0,
                                std::optional<float> zoom = std::nullopt, const ViewLens& lens = {});

// The pose the Sim view shows a Sim of this age (its look's age flag) in, without "_anim".
std::string simViewPose(std::uint32_t age);

// How a portrait is lit, whatever the lot: no ambient and five lights fixed to the camera (a bright
// key from the front left, others from below, the right and behind), turned into the world.
ObjectLighting portraitLighting(const PortraitCamera& camera);

// A Sim posed for its portrait: `pose` at its first frame (at rest when null). Gives each skinned
// instance's joint matrices, the face's morph weights and eye values the pose gives (its smile, brows
// and gaze), the camera and the lighting. False when the actor has no rig or no head joint.
struct PortraitShot {
    std::vector<std::pair<std::size_t, std::vector<Transform>>> joints;
    std::vector<std::pair<std::size_t, std::vector<float>>> morphs;  // by Mesh::morphs, 0 where the pose weighs none
    std::vector<std::pair<std::size_t, std::array<float, 4>>> eyes;  // see mixEyes
    PortraitCamera camera;
    ObjectLighting lighting;
};
[[nodiscard]] bool portraitShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, PortraitShot& out);

// The same pose for a part picture, which brings its own camera and lights: only the joints, morph
// weights and eyes are set. False when the actor has no rig or nothing skinned.
[[nodiscard]] bool posedForPicture(const Scene& scene, const Actor& actor, const RigAnimation* pose, PortraitShot& out);

// Adds the pose of a lot object's skinned instance to `out`: as `clip` has it at `atMs`, at rest for
// none. Its shapes start with the weights in `shapes`, by name.
void poseObjectForPicture(const Scene& scene, std::size_t instance, const Rig& rig, const RigAnimation* clip, float atMs,
                          std::span<const cobject::SavedBlend> shapes, PortraitShot& out);

struct ViewHair {
    HairMotion motion;
    double seconds = 0;
};

// The same pose for the appearance editor's Sim view, with its camera (see simViewCamera) and the
// portrait's lights, `away` as there. False when the actor has no rig, no head joint or nothing skinned.
[[nodiscard]] bool simViewShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height,
                               float turn, ViewHair& hair, PortraitShot& out, float away = 1);

// The same for Plan Outfit's Sim view (see outfitViewCamera), aimed at the centre of the posed Sim's
// box as the family picture's shadow bounds it. False when the actor has no rig or nothing skinned.
[[nodiscard]] bool outfitViewShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height,
                                  float turn, ViewHair& hair, PortraitShot& out, std::optional<float> zoom = std::nullopt,
                                  const ViewLens& lens = {});

} // namespace ts2::scene
