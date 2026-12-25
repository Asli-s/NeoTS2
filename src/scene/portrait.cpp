#include "scene/portrait.hpp"

#include "scene/assets.hpp"
#include "scene/family_picture_shadow.hpp"
#include "scene/hair_swing.hpp"
#include "scene/rig_layers.hpp"
#include "scene/sims.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kToddler = 1, kChild = 2, kBaby = 0x20;
// Person data 0x54.
constexpr std::uint16_t kZombieState = 0x01, kVampireState = 0x04, kWerewolfState = 0x40;

// 20 degrees from top to bottom.
constexpr float kFovY = 0.34906585f;

// The box round the head joint a portrait frames, in the Sim's model (it faces +y).
struct HeadBox {
    float width = 0.3f, depth = 0.3f, height = 0.3f;
    float raise = 0.05f;  // its centre above the joint
    float margin = 1;     // the part of the view's angle it fills
};

HeadBox headBox(const PortraitKind& kind) {
    constexpr float kPetMargin = 0.666f;
    const bool young = kind.age == kBaby;
    switch (kind.species) {
    case kDogSpecies:
    case kSmallDogSpecies:
        return young                         ? HeadBox{0.17f, 0.17f, 0.17f, 0, kPetMargin}
               : kind.species == kDogSpecies ? HeadBox{0.22f, 0.32f, 0.25f, 0, kPetMargin}
                                             : HeadBox{0.13f, 0.16f, 0.14f, 0, kPetMargin};
    case kCatSpecies: return young ? HeadBox{0.15f, 0.15f, 0.15f, 0, kPetMargin} : HeadBox{0.17f, 0.17f, 0.17f, 0, kPetMargin};
    default:          return {};
    }
}

// Half the Sim material lighting scale (0.8): the thumbnail material lights at half and doubles.
constexpr float kThumbnailScale = 0.4f;

// The portrait lights in the camera's space (x right, y into the picture, z up): toward each
// light, then its colour.
constexpr float kLights[5][6] = {
    {-0.43493f, -0.79454f, 0.42373f, 1.6452f, 1.6452f, 1.4076f},
    {0.00001f, 0.0f, -1.0f, 0.864f, 0.864f, 0.96f},
    {0.98162f, 0.0f, 0.19084f, 0.84f, 0.798f, 0.714f},
    {-0.29339f, 0.82903f, 0.47606f, 0.6912f, 0.6668f, 0.56333f},
    {0.38028f, 0.91677f, -0.12216f, 0.2976f, 0.39633f, 0.6f},
};

std::array<float, 3> normalized(std::array<float, 3> v) {
    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    return l > 0 ? std::array<float, 3>{v[0] / l, v[1] / l, v[2] / l} : std::array<float, 3>{0, 0, 1};
}

} // namespace

ObjectLighting portraitLighting(const PortraitCamera& camera) {
    const auto forward = normalized({camera.target[0] - camera.eye[0], camera.target[1] - camera.eye[1], camera.target[2] - camera.eye[2]});
    // The lights turn with the camera, which tilts only with a Sim that doesn't stand upright.
    const auto& u = camera.up;
    const auto right = normalized({forward[1] * u[2] - forward[2] * u[1], forward[2] * u[0] - forward[0] * u[2],
                                   forward[0] * u[1] - forward[1] * u[0]});
    const std::array<float, 3> up{right[1] * forward[2] - right[2] * forward[1], right[2] * forward[0] - right[0] * forward[2],
                                  right[0] * forward[1] - right[1] * forward[0]};
    ObjectLighting l;
    l.thumbnailScale = kThumbnailScale;
    for (const auto& k : kLights) {
        ObjectLighting::Light light;
        for (int i = 0; i < 3; ++i) {
            light.direction[i] = k[0] * right[i] + k[1] * forward[i] + k[2] * up[i];
        }
        light.direction = normalized(light.direction);
        light.color = {k[3], k[4], k[5]};
        l.lights.push_back(light);
    }
    return l;
}

PortraitKind portraitKind(const Actor& actor) { return {actor.age, actor.gender, actor.species, actor.lifeStates}; }

int portraitPoseCount(const PortraitKind& kind) {
    constexpr int kPoses = 8, kVampirePoses = 5, kZombiePoses = 3, kWerewolfPoses = 3;
    const bool young = kind.age == kBaby;
    switch (kind.species) {
    case kDogSpecies:      return young ? 1 : 4;
    case kSmallDogSpecies: return young ? 1 : 3;
    case kCatSpecies:      return young ? 1 : 5;
    default:               break;
    }
    return kind.lifeStates & kWerewolfState ? kWerewolfPoses
           : kind.lifeStates & kZombieState ? kZombiePoses
           : kind.lifeStates & kVampireState ? kVampirePoses
                                             : kPoses;
}

std::string portraitPose(const PortraitKind& kind, int pick) {
    pick = std::clamp(pick, 1, portraitPoseCount(kind));
    if (const std::string pet = petPrefix(kind.age, kind.species); !pet.empty()) {
        return pet + "UIPose-pose" + std::to_string(pick);
    }
    const char* age = kind.age == kChild ? "c" : kind.age == kToddler || kind.age == kBaby ? "p" : "a";
    const char* state = kind.lifeStates & kWerewolfState  ? "Werewolf"
                        : kind.lifeStates & kZombieState  ? "zombie"
                        : kind.lifeStates & kVampireState ? "Vampire"
                                                          : "";
    return std::string(age) + "-UIPose-" + (kind.gender == 1 ? "F" : "M") + state + "0" + std::to_string(pick);
}

std::string hateLetterPose(int pick) { return "a-hateLetterPose-0" + std::to_string(std::clamp(pick, 1, kHateLetterPoses)); }

PortraitCamera portraitCamera(const Transform& place, const std::array<float, 3>& head, const PortraitKind& kind) {
    const HeadBox box = headBox(kind);
    const float fit = std::max(box.width, box.height) / (2 * std::tan(box.margin * kFovY / 2));
    const float ahead = 2 * box.depth + fit;
    PortraitCamera c;
    float eye[3] = {head[0], head[1] + ahead, head[2] + box.raise};
    float back[3] = {0, -1, 0};
    float up[3] = {0, 0, 1};
    place.apply(eye, true);
    place.apply(back, false);
    place.apply(up, false);
    c.eye = {eye[0], eye[1], eye[2]};
    c.target = {eye[0] + back[0], eye[1] + back[1], eye[2] + back[2]};
    c.up = normalized({up[0], up[1], up[2]});
    c.fovY = kFovY;
    c.nearPlane = 0.8f * fit;
    c.farPlane = 1.2f * ahead;
    return c;
}

namespace {

// The camera that frames a box `boxWidth` x `boxHeight` x `boxDepth` centred at `centre` with `fovAcross`
// radians across, from straight in front of a Sim facing +y, the Sim turned `turn` radians. It stands back
// far enough for the box's width (or its height, in a view wider than the box) to fill the view.
PortraitCamera framingCamera(const std::array<float, 3>& centre, float boxWidth, float boxHeight, float boxDepth, unsigned width,
                             unsigned height, float turn, float nearer = 1.0f, bool rises = false, float fovAcross = ViewLens{}.across) {
    const float aspect = height > 0 ? static_cast<float>(width) / static_cast<float>(height) : 1.0f;
    const float across = boxWidth / boxHeight < aspect ? aspect * boxHeight : boxWidth;
    const float tanHalf = std::tan(fovAcross / 2);
    const float fit = std::max(0.01f, across / (2 * tanHalf));
    const float distance = boxDepth / 2 + fit;
    PortraitCamera c;
    c.target = centre;
    if (rises && nearer < 1.0f) {
        constexpr float kRise = 1.5f;
        c.target[2] += (1.0f - nearer) * tanHalf * kRise * distance;
    }
    c.eye = {c.target[0], c.target[1] + distance * nearer, c.target[2]};
    // Turning the Sim about its own up axis is the camera going round it the other way.
    const float cs = std::cos(-turn), sn = std::sin(-turn);
    for (auto* p : {&c.eye, &c.target}) {
        const float x = (*p)[0], y = (*p)[1];
        (*p)[0] = x * cs - y * sn;
        (*p)[1] = x * sn + y * cs;
    }
    c.fovY = 2 * std::atan(tanHalf / aspect);
    c.nearPlane = fit * 0.2f;
    c.farPlane = distance * 2.4f;
    return c;
}

} // namespace

PortraitCamera outfitViewCamera(const std::array<float, 3>& centre, unsigned width, unsigned height, float turn, std::optional<float> zoom,
                                const ViewLens& lens) {
    constexpr float kBoxWidth = 1.0f, kBoxHeight = 0.3f, kBoxDepth = 2.0f;
    constexpr float kStartTurn = -0.78539816f;
    // The dialog's kCameraTranslationFactor brings the eye nearer, its near and far planes kept.
    constexpr float kTranslationFactor = 0.9f;
    return framingCamera(centre, kBoxWidth, kBoxHeight, kBoxDepth, width, height, kStartTurn + turn, zoom.value_or(kTranslationFactor),
                         zoom.has_value() && lens.rises, lens.across);
}

// The box is centred 0.05 above the head joint.
PortraitCamera simViewCamera(const std::array<float, 3>& head, unsigned width, unsigned height, float turn, float away) {
    constexpr float kBoxWidth = 0.3f, kBoxDepth = 0.3f, kBoxHeight = 0.3f, kBoxRaise = 0.05f;
    return framingCamera({head[0], head[1], head[2] + kBoxRaise}, kBoxWidth, kBoxHeight, kBoxDepth, width, height, turn, away);
}

std::string simViewPose(std::uint32_t age) {
    return age == kToddler || age == kBaby ? "p-CAS-clothingPose" : age == kChild ? "c-pose-neutral-stand" : "a-pose-neutral-stand";
}

namespace {

// Each skinned instance's joints, morph weights and eyes for `pose` at its first frame, with the
// rig's joints in `world` as posed.
void poseInstances(const Scene& scene, const Actor& actor, const RigAnimation* pose, const std::vector<Transform>& world, PortraitShot& out) {
    LayeredClip clip;
    clip.animation = pose;
    const std::span<const LayeredClip> clips(&clip, pose != nullptr ? 1 : 0);
    for (const auto& s : actor.skinned) {
        if (s.instance >= scene.instances.size()) {
            continue;
        }
        const int mesh = scene.instances[s.instance].mesh;
        if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
            continue;
        }
        const Mesh& model = scene.meshes[static_cast<std::size_t>(mesh)];
        auto& joints = out.joints.emplace_back(s.instance, std::vector<Transform>{}).second;
        skinMatrices(model, s.nodes, *actor.rig, pose, world, joints);
        if (!model.morphs.empty()) {
            auto& weights = out.morphs.emplace_back(s.instance, std::vector<float>{}).second;
            mixMorphWeights(model, clips, weights);
            holdMorphs(model, actor.heldMorphs, weights);
        }
        if (std::any_of(model.primitives.begin(), model.primitives.end(), [](const Primitive& p) { return !p.eyeUvs.empty(); })) {
            mixEyes(clips, out.eyes.emplace_back(s.instance, std::array<float, 4>{}).second);
        }
    }
}

void swingViewHair(const Rig& rig, float turn, ViewHair& hair, std::vector<Transform>& world) {
    swingHair(rig, Transform::at(0, 0, 0, turn), world, hair.seconds, hair.motion);
    placeHair(rig, hair.motion, false, world);
}

} // namespace

void poseObjectForPicture(const Scene& scene, std::size_t instance, const Rig& rig, const RigAnimation* clip, float atMs,
                          std::span<const cobject::SavedBlend> shapes, PortraitShot& out) {
    const int index = instance < scene.instances.size() ? scene.instances[instance].mesh : -1;
    if (index < 0 || static_cast<std::size_t>(index) >= scene.meshes.size()) {
        return;
    }
    const Mesh& mesh = scene.meshes[static_cast<std::size_t>(index)];
    std::vector<Transform> world;
    poseRig(rig, clip, atMs, world);
    const std::span<const RigAnimation* const> animations(&clip, clip != nullptr ? 1 : 0);
    skinMatrices(mesh, skinNodes(mesh, rig), rig, animations, world, out.joints.emplace_back(instance, std::vector<Transform>{}).second, true);
    if (mesh.morphs.empty()) {
        return;
    }
    auto& weights = out.morphs.emplace_back(instance, std::vector<float>(mesh.morphs.size(), 0.0f)).second;
    for (std::size_t m = 0; m < mesh.morphs.size(); ++m) {
        for (const auto& shape : shapes) {
            if (std::isfinite(shape.weight) && lower(shape.group) == mesh.morphs[m].group && lower(shape.name) == mesh.morphs[m].name) {
                weights[m] = shape.weight;
            }
        }
    }
    LayeredClip playing;
    playing.animation = clip;
    playing.ms = atMs;
    mixMorphWeights(mesh, std::span<const LayeredClip>(&playing, clip != nullptr ? 1 : 0), weights);
}

bool portraitShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, PortraitShot& out) {
    out.joints.clear();
    out.morphs.clear();
    out.eyes.clear();
    if (!actor.rig) {
        return false;
    }
    const int head = actor.rig->find("head");
    std::vector<Transform> world;
    poseRig(*actor.rig, pose, 0, world);
    if (head < 0 || static_cast<std::size_t>(head) >= world.size()) {
        return false;
    }
    const auto& m = world[static_cast<std::size_t>(head)].m;
    out.camera = portraitCamera(actor.place, {m[3], m[7], m[11]}, portraitKind(actor));
    out.lighting = portraitLighting(out.camera);
    poseInstances(scene, actor, pose, world, out);
    return !out.joints.empty();
}

bool simViewShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height, float turn,
                 ViewHair& hair, PortraitShot& out, float away) {
    out.joints.clear();
    out.morphs.clear();
    out.eyes.clear();
    if (!actor.rig) {
        return false;
    }
    const int head = actor.rig->find("head");
    std::vector<Transform> world;
    poseRig(*actor.rig, pose, 0, world);
    if (head < 0 || static_cast<std::size_t>(head) >= world.size()) {
        return false;
    }
    const auto& m = world[static_cast<std::size_t>(head)].m;
    out.camera = simViewCamera({m[3], m[7], m[11]}, width, height, turn, away);
    out.lighting = portraitLighting(out.camera);
    swingViewHair(*actor.rig, turn, hair, world);
    poseInstances(scene, actor, pose, world, out);
    return !out.joints.empty();
}

bool outfitViewShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height, float turn,
                    ViewHair& hair, PortraitShot& out, std::optional<float> zoom, const ViewLens& lens) {
    out.joints.clear();
    out.morphs.clear();
    out.eyes.clear();
    if (!actor.rig) {
        return false;
    }
    std::vector<Transform> world;
    poseRig(*actor.rig, pose, 0, world);
    poseInstances(scene, actor, pose, world, out);
    familyshadow::Box box;
    for (const auto& [instance, joints] : out.joints) {
        const auto& placed = scene.instances[instance];
        if (placed.mesh >= 0 && static_cast<std::size_t>(placed.mesh) < scene.meshes.size()) {
            familyshadow::growByJoints(box, scene.meshes[static_cast<std::size_t>(placed.mesh)], joints, placed.transform);
        }
    }
    if (box.empty()) {
        return false;
    }
    out.camera = outfitViewCamera({(box.low[0] + box.high[0]) / 2, (box.low[1] + box.high[1]) / 2, (box.low[2] + box.high[2]) / 2}, width, height,
                                  turn, zoom, lens);
    out.lighting = portraitLighting(out.camera);
    // The camera is aimed with the hair at rest, so swinging hair never moves the view.
    if (!actor.rig->hair.empty()) {
        swingViewHair(*actor.rig, turn, hair, world);
        out.joints.clear();
        out.morphs.clear();
        out.eyes.clear();
        poseInstances(scene, actor, pose, world, out);
    }
    return true;
}

bool posedForPicture(const Scene& scene, const Actor& actor, const RigAnimation* pose, PortraitShot& out) {
    out.joints.clear();
    out.morphs.clear();
    out.eyes.clear();
    if (!actor.rig) {
        return false;
    }
    std::vector<Transform> world;
    poseRig(*actor.rig, pose, 0, world);
    poseInstances(scene, actor, pose, world, out);
    return !out.joints.empty();
}

} // namespace ts2::scene
