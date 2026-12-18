#include "scene/censor.hpp"

#include "scene/sims.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <string_view>

namespace ts2::scene {

namespace {

struct Box {
    std::array<float, 3> low{std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max()};
    std::array<float, 3> high{std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest()};

    void add(const float* p) {
        for (std::size_t k = 0; k < 3; ++k) {
            low[k] = std::min(low[k], p[k]);
            high[k] = std::max(high[k], p[k]);
        }
    }
    void add(const Box& b) {
        if (!b.empty()) {
            add(b.low.data());
            add(b.high.data());
        }
    }
    [[nodiscard]] bool empty() const { return !(low[0] <= high[0] && low[1] <= high[1] && low[2] <= high[2]); }
    // Keeps the middle, raised by `lift`, and this share of the size each way from it.
    void reshape(float across, float tall, float lift) {
        if (empty()) {
            return;
        }
        const std::array<float, 3> share{across, across, tall};
        for (std::size_t k = 0; k < 3; ++k) {
            const float middle = (low[k] + high[k]) / 2 + (k == 2 ? lift : 0.0f), size = high[k] - low[k];
            low[k] = middle - share[k] * size;
            high[k] = middle + share[k] * size;
        }
    }
};

// The box of a joint's hull in one mesh, in the joint's own space. Only the corners of triangles
// count, as some custom meshes hold a stray point far outside the Sim that no triangle uses.
Box hullBox(const Mesh& mesh, std::size_t entry) {
    Box box;
    for (const Primitive& hull : mesh.pick) {
        if (hull.joints.empty() || hull.joints[0] != entry) {
            continue;
        }
        for (const std::size_t corner : hull.indices) {
            const std::size_t i = corner * 3;
            if (i + 2 >= hull.positions.size()) {
                continue;
            }
            float p[3] = {hull.positions[i], hull.positions[i + 1], hull.positions[i + 2]};
            if (std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2])) {
                mesh.skin[entry].inverseBind.apply(p, true);
                box.add(p);
            }
        }
    }
    return box;
}

// Where a joint of a Sim is, as a box in the world round its hulls in the worn `parts` (kBodyPart...).
Box jointBox(const Scene& scene, const Actor& actor, const ScenePose& pose, std::string_view joint, std::uint32_t parts) {
    Box own;
    std::optional<Transform> place;
    for (const Actor::Skinned& skinned : actor.skinned) {
        if ((skinned.part & parts) == 0 || skinned.instance >= scene.instances.size()) {
            continue;
        }
        const Instance& instance = scene.instances[skinned.instance];
        if (instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
            continue;
        }
        const Mesh& mesh = scene.meshes[static_cast<std::size_t>(instance.mesh)];
        const auto posed = std::find_if(pose.joints.begin(), pose.joints.end(), [&](const auto& j) { return j.first == skinned.instance; });
        if (posed == pose.joints.end()) {
            continue;
        }
        for (std::size_t entry = 0; entry < mesh.skin.size() && entry < posed->second.size(); ++entry) {
            if (mesh.skin[entry].joint != joint) {
                continue;
            }
            const Box box = hullBox(mesh, entry);
            if (box.empty()) {
                continue;
            }
            own.add(box);
            if (!place) {
                const auto placed = std::find_if(pose.places.begin(), pose.places.end(), [&](const auto& p) { return p.first == skinned.instance; });
                place = (placed != pose.places.end() ? placed->second : instance.transform) * posed->second[entry] * mesh.skin[entry].inverseBind.rigidInverse();
            }
        }
    }
    Box world;
    for (int c = 0; place && c < 8; ++c) {
        float corner[3] = {(c & 1) ? own.high[0] : own.low[0], (c & 2) ? own.high[1] : own.low[1], (c & 4) ? own.high[2] : own.low[2]};
        place->apply(corner, true);
        world.add(corner);
    }
    return world;
}

} // namespace

void censorBoxes(const Scene& scene, const Actor& actor, const ScenePose& pose, std::vector<CensorBox>& out) {
    if (actor.censor == 0 || actor.skinned.empty()) {
        return;
    }
    const auto wanted = [&](std::uint16_t flag) { return (actor.censor & (flag | kCensorWhole)) != 0; };
    const bool whole = (actor.censor & kCensorWhole) != 0;
    Box all;
    const auto send = [&](const Box& box) {
        if (!box.empty()) {
            out.push_back({box.low, box.high, actor.skinned[0].instance});
        }
    };
    const auto cover = [&](const Box& box) {
        if (whole) {
            all.add(box);
        } else {
            send(box);
        }
    };
    Box middle;
    if (wanted(kCensorPelvis)) {
        Box pelvis = jointBox(scene, actor, pose, "pelvis", kBodyPart | kBottomPart);
        if (!actor.censorFemale) {
            pelvis.reshape(0.8f, 0.5f, 0);
        }
        middle.add(pelvis);
    }
    if (whole || ((actor.censor & kCensorChest) != 0 && actor.censorFemale)) {
        Box chest = jointBox(scene, actor, pose, "spine1", kBodyPart | kTopPart);
        if (actor.censorFemale) {
            chest.reshape(0.5f, 0.35f, 0.05f);
        }
        middle.add(chest);
    }
    cover(middle);
    if (wanted(kCensorHead)) {
        cover(jointBox(scene, actor, pose, "head", kBodyPart | kHairPart));
    }
    if (wanted(kCensorLeftHand)) {
        cover(jointBox(scene, actor, pose, "l_hand", kBodyPart | kTopPart));
    }
    if (wanted(kCensorRightHand)) {
        cover(jointBox(scene, actor, pose, "r_hand", kBodyPart | kTopPart));
    }
    if (wanted(kCensorLeftFoot)) {
        cover(jointBox(scene, actor, pose, "l_foot", kBodyPart | kBottomPart));
    }
    if (wanted(kCensorRightFoot)) {
        cover(jointBox(scene, actor, pose, "r_foot", kBodyPart | kBottomPart));
    }
    if (whole) {
        send(all);
    }
}

std::vector<CensorBox> censorBoxes(const Scene& scene, const ScenePose& pose) {
    std::vector<CensorBox> out;
    for (const Actor& actor : scene.actors) {
        censorBoxes(scene, actor, pose, out);
    }
    return out;
}

} // namespace ts2::scene
