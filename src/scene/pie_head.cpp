#include "scene/pie_head.hpp"

#include "scene/hair_swing.hpp"
#include "scene/rig_layers.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

constexpr float kMostAcross = 0.78539816f, kMostUp = 0.47123890f;

float eased(float now, float target, float step) {
    return now + (target - now) * std::min(step, 1.0f);
}

std::array<float, 4> turnAbout(std::size_t axis, float radians) {
    std::array<float, 4> q{0, 0, 0, std::cos(radians / 2)};
    q[axis] = std::sin(radians / 2);
    return q;
}

// Takes everything under `node` along.
void setTurn(const Rig& rig, std::size_t node, const HeldJoint& own, const std::array<float, 4>& turn, std::vector<Transform>& world) {
    const int parent = rig.nodes[node].parent;
    const Transform frame = parent >= 0 ? world[static_cast<std::size_t>(parent)] : Transform{};
    const Transform move = frame * Transform::of(own.translation, turn) * world[node].rigidInverse();
    std::vector<bool> under(rig.nodes.size());
    for (std::size_t i = node; i < rig.nodes.size(); ++i) {
        // Every node comes after its parent.
        const int above = rig.nodes[i].parent;
        under[i] = i == node || (above >= 0 && static_cast<std::size_t>(above) < i && under[static_cast<std::size_t>(above)]);
        if (under[i]) {
            world[i] = move * world[i];
        }
    }
}

std::array<float, 2> eyeDirection(const PieHeadTurn& turn, bool pet) {
    constexpr float kAcross = 0.0795677f, kUp = -0.09f;
    return pet ? std::array<float, 2>{-kAcross * turn.eyesAcross, kUp * turn.eyesUp} : std::array<float, 2>{kUp * turn.eyesUp, kAcross * turn.eyesAcross};
}

// Toward the mouse, over a zombie's lean, over the stand pose's turn, in that order.
std::array<float, 4> headTurn(const PieHeadView& view, const PieHeadKind& kind) {
    constexpr std::size_t kX = 0, kY = 1, kZ = 2;
    const auto across = turnAbout(kind.pet ? kZ : kY, view.turn.across);
    const auto up = turnAbout(kX, kind.pet ? view.turn.up : -view.turn.up);
    return turnProduct(turnProduct(across, up), turnProduct(turnAbout(kZ, kind.lean), view.headTurn));
}

} // namespace

void turnPieHead(PieHeadTurn& turn, std::optional<std::array<float, 2>> mouse, double nowMs) {
    turn.eyesAcross = mouse ? std::clamp((*mouse)[0], -1.0f, 1.0f) * kMostAcross : 0.0f;
    turn.eyesUp = mouse ? std::clamp((*mouse)[1], -1.0f, 1.0f) * kMostUp : 0.0f;
    if (mouse && turn.away) {
        turn.returning = true;
    }
    turn.away = !mouse;
    if (!turn.started || (mouse && !turn.returning)) {
        turn.across = turn.eyesAcross;
        turn.up = turn.eyesUp;
    } else {
        // A long time since it last eased counts as one short frame.
        constexpr double kLongestMs = 100, kShortMs = 17;
        constexpr float kShareOfMs = 0.004f;
        const double passed = turn.easedMs ? nowMs - *turn.easedMs : kShortMs;
        const float step = static_cast<float>(passed > kLongestMs ? kShortMs : std::max(passed, 0.0)) * kShareOfMs;
        turn.easedMs = nowMs;
        turn.across = eased(turn.across, turn.eyesAcross, step);
        turn.up = eased(turn.up, turn.eyesUp, step);
    }
    turn.started = true;
    constexpr float kThere = 0.1f;
    if (std::abs(turn.across - turn.eyesAcross) < kThere && std::abs(turn.up - turn.eyesUp) < kThere) {
        turn.returning = false;
    }
}

std::string pieHeadPose(int lifeStage, int species) {
    constexpr int kOldestToddler = 2, kOldestChild = 15, kOldestPuppy = 18;
    constexpr int kLargeDog = 1, kSmallDog = 2, kCat = 3;
    const bool young = lifeStage <= kOldestPuppy;
    switch (species) {
    case kLargeDog: return young ? "w-pose-neutral-stand" : "d-pose-neutral-stand";
    case kSmallDog: return young ? "w-pose-neutral-stand" : "l-pose-neutral-stand";
    case kCat:      return young ? "k-pose-neutral-stand" : "f-pose-neutral-stand";
    default:        break;
    }
    return lifeStage <= kOldestToddler ? "p-CAS-clothingPose" : lifeStage <= kOldestChild ? "c-pose-neutral-stand" : "a-pose-neutral-stand";
}

std::span<const std::string_view> pieHeadFaces(int lifeStage, int stateFlags) {
    static constexpr std::array<std::string_view, 6> kToddler{
        "p-expressions-pieMenu-loop-stayinAlive-A", "p-expressions-pieMenu-loop-stayinAlive-B", "p-expressions-pieMenu-loop-stayinAlive-C",
        "p-expressions-pieMenu-loop-stayinAlive-D", "p-expressions-pieMenu-loop-stayinAlive-E", "p-expressions-pieMenu-loop-stayinAlive-F"};
    static constexpr std::array<std::string_view, 6> kOthers{
        "a-expressions-pieMenu-loop-stayinAlive-A", "a-expressions-pieMenu-loop-stayinAlive-B", "a-expressions-pieMenu-loop-stayinAlive-C",
        "a-expressions-pieMenu-loop-stayinAlive-D", "a-expressions-pieMenu-loop-stayinAlive-E", "a-expressions-pieMenu-loop-stayinAlive-F"};
    static constexpr std::array<std::string_view, 2> kZombie{"a-expressions-pieMenu-loop-zombieA", "a-expressions-pieMenu-loop-zombieB"};
    static constexpr std::array<std::string_view, 2> kVampire{"a-expressions-pieMenu-loop-vampireA", "a-expressions-pieMenu-loop-vampireB"};
    constexpr int kOldestToddler = 2, kZombieFlag = 1, kVampireFlag = 4;
    if (lifeStage <= kOldestToddler) {
        return kToddler;
    }
    if ((stateFlags & kZombieFlag) != 0) {
        return kZombie;
    }
    if ((stateFlags & kVampireFlag) != 0) {
        return kVampire;
    }
    return kOthers;
}

bool wornOnHead(const Rig& rig, int node) {
    return node >= 0 && (node == rig.find("glasses_grip") || node == rig.find("hat_grip"));
}

bool pieFaceDone(const PieHeadView& view) {
    return !view.face || !view.face->animation || (view.hair.seconds - view.faceStart) * 1000 >= view.face->animation->duration;
}

bool pieHeadShot(const Scene& scene, const Actor& actor, const RigAnimation* pose, unsigned width, unsigned height, const PieHeadKind& kind,
                 PieHeadView& view, PortraitShot& out) {
    out.joints.clear();
    out.morphs.clear();
    out.eyes.clear();
    out.worn.clear();
    if (!actor.rig) {
        return false;
    }
    const Rig& rig = *actor.rig;
    const int found = rig.find("head");
    if (found < 0) {
        return false;
    }
    const auto head = static_cast<std::size_t>(found);
    std::vector<Transform> world;
    std::vector<LayeredClip> clips;
    const bool first = view.held.size() != rig.nodes.size();
    if (first) {
        LayeredClip stand;
        stand.animation = pose;
        clips.push_back(stand);
        poseRigLayered(rig, clips, world, &view.held);
        view.head = {world[head].m[3], world[head].m[7], world[head].m[11]};
        view.headTurn = view.held[head].rotation;
    }
    if (view.face) {
        LayeredClip face;
        face.animation = view.face.get();
        face.ms = static_cast<float>((view.hair.seconds - view.faceStart) * 1000);
        face.layer = 1;
        clips.push_back(face);
    }
    poseRigLayered(rig, clips, world, &view.held);
    setTurn(rig, head, view.held[head], headTurn(view, kind), world);
    swingHair(rig, Transform{}, world, view.hair.seconds, view.hair.motion);
    placeHair(rig, view.hair.motion, false, world);

    constexpr float kTimesAsFar = 2;
    out.camera = simViewCamera(view.head, width, height, 0, kTimesAsFar);
    out.lighting = portraitLighting(out.camera);
    const RigAnimation* const moving[] = {pose, view.face.get()};
    for (const auto& s : actor.skinned) {
        const int mesh = s.instance < scene.instances.size() ? scene.instances[s.instance].mesh : -1;
        if (mesh < 0 || static_cast<std::size_t>(mesh) >= scene.meshes.size()) {
            continue;
        }
        const Mesh& model = scene.meshes[static_cast<std::size_t>(mesh)];
        skinMatrices(model, s.nodes, rig, moving, world, out.joints.emplace_back(s.instance, std::vector<Transform>{}).second);
        if (!model.morphs.empty()) {
            auto& weights = view.morphs[s.instance];
            mixMorphWeights(model, clips, weights);
            out.morphs.emplace_back(s.instance, weights);
        }
        if (std::any_of(model.primitives.begin(), model.primitives.end(), [](const Primitive& p) { return !p.eyeUvs.empty(); })) {
            // The eyes follow the mouse, whatever the face does.
            const auto direction = eyeDirection(view.turn, kind.pet);
            out.eyes.emplace_back(s.instance, std::array<float, 4>{direction[0], direction[1], 0, 0});
        }
    }
    for (const auto& h : actor.held) {
        const bool known = h.node >= 0 && static_cast<std::size_t>(h.node) < world.size();
        const int mesh = h.instance < scene.instances.size() ? scene.instances[h.instance].mesh : -1;
        if (!h.joints.empty() && mesh >= 0 && static_cast<std::size_t>(mesh) < scene.meshes.size()) {
            followHolder(scene.meshes[static_cast<std::size_t>(mesh)], h.joints, world,
                         known ? world[static_cast<std::size_t>(h.node)] * h.offset : h.offset,
                         out.joints.emplace_back(h.instance, std::vector<Transform>{}).second);
            continue;
        }
        if (known) {
            out.worn.emplace_back(h.instance, world[static_cast<std::size_t>(h.node)] * h.offset);
        }
    }
    return !out.joints.empty();
}

} // namespace ts2::scene
