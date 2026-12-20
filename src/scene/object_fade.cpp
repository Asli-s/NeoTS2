#include "scene/object_fade.hpp"

#include "scene/family_picture_shadow.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <limits>

namespace ts2::scene::objectfade {

namespace {

using Vec = std::array<float, 3>;

float alongView(const View& view, const Vec& at) {
    float depth = 0;
    for (std::size_t k = 0; k < 3; ++k) {
        depth += (at[k] - view.eye[k]) * view.ahead[k];
    }
    return depth;
}

float length(const Vec& v) {
    return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

Vec halfOf(const propfade::Box& box) {
    return {(box.high[0] - box.low[0]) / 2, (box.high[1] - box.low[1]) / 2, (box.high[2] - box.low[2]) / 2};
}

void join(std::optional<propfade::Box>& into, const propfade::Box& box) {
    if (!into) {
        into = box;
        return;
    }
    for (std::size_t k = 0; k < 3; ++k) {
        into->low[k] = std::min(into->low[k], box.low[k]);
        into->high[k] = std::max(into->high[k], box.high[k]);
    }
}

} // namespace

void SubjectBox::add(const propfade::Box& drawn, bool isSim) {
    constexpr float kFeet = 0.3f, kHead = 0.05f, kSmallest = 0.5f;
    propfade::Box middle = drawn;
    const float height = drawn.high[2] - drawn.low[2];
    middle.low[2] += height * kFeet;
    middle.high[2] -= height * kHead;
    if (isSim || length(halfOf(middle)) >= kSmallest) {
        join(box_, middle);
    }
}

Subject SubjectBox::seenFrom(const View& view, float fov) const {
    constexpr float kShare = 0.6f;
    Subject subject;
    subject.box = box_.value_or(propfade::Box{});
    const Vec half = halfOf(subject.box);
    subject.depth = std::max(0.0f, alongView(view, {subject.box.low[0] + half[0], subject.box.low[1] + half[1], subject.box.low[2] + half[2]}));
    const float across = std::tan(fov / 2) * subject.depth;
    subject.size = across > 0 ? std::min(1.0f, length(half) * kShare / across) : 1.0f;
    return subject;
}

bool mayFade(const View& view, const Subject& subject, const std::array<float, 3>& origin) {
    constexpr float kReach = 4;
    return length({origin[0] - view.eye[0], origin[1] - view.eye[1], origin[2] - view.eye[2]}) < subject.depth + kReach;
}

float alphaBefore(const View& view, const Subject& subject, const std::array<float, 3>& origin, const propfade::Box& box) {
    constexpr float kNearest = 0.1f, kSmallestRadius = 0.5f;
    const Vec half = halfOf(box);
    if (!mayFade(view, subject, origin) || !(half[0] >= 0 && half[1] >= 0 && half[2] >= 0)) {
        return 1;
    }
    const Vec middle{box.low[0] + half[0], box.low[1] + half[1], box.low[2] + half[2]};
    // Right before the camera an object counts as nearer the line of sight than it is, and past the
    // subject as farther from it.
    float depth = alongView(view, middle), stretch = 1;
    if (depth < 1) {
        depth = std::max(depth, kNearest);
        stretch = depth / ((1 - depth) * 5 + 1);
    }
    if (depth > subject.depth) {
        stretch = std::min((depth - subject.depth) * 2 + 1, 4.0f);
        depth = subject.depth;
    }
    Vec onLine{}, away{};
    for (std::size_t k = 0; k < 3; ++k) {
        onLine[k] = view.eye[k] + view.ahead[k] * depth;
        away[k] = middle[k] - onLine[k];
    }
    const float distance = length(away), radius = std::max(depth * subject.size, kSmallestRadius);
    if (!(distance < radius + length(half))) {
        return 1;
    }
    // How far the box's side is from the line of sight, along the way to the box's middle.
    float inside = 1;
    for (std::size_t side = 0; side < 6; ++side) {
        const std::size_t k = side % 3;
        const float fromMiddle = half[k];
        const float fromLine = side < 3 ? onLine[k] - box.low[k] : box.high[k] - onLine[k];
        if (!(fromMiddle > 0)) {
            inside = 0;
            break;
        }
        if (fromLine < 0) {
            inside = std::min(inside, fromMiddle / (fromMiddle - fromLine));
        }
    }
    const float gap = (1 - inside) * distance * stretch;
    if (!(gap < radius)) {
        return 1;
    }
    const float alpha = std::max(0.0f, (gap - radius / 4) / (radius * 3 / 4));
    // An object standing level with the subject or behind it stays solid.
    constexpr float kLevel = 0.1f, kBefore = 0.5f;
    float before = std::numeric_limits<float>::max();
    for (std::size_t k = 0; k < 3; ++k) {
        before = std::min(before, view.ahead[k] < 0 ? box.high[k] - subject.box.low[k] : subject.box.high[k] - box.low[k]);
    }
    if (!(before > kLevel)) {
        return 1;
    }
    return std::max(alpha, 1 - (1 - alpha) * (std::min(before, kBefore) - kLevel) / (kBefore - kLevel));
}

std::optional<propfade::Box> drawnBox(const Scene& scene, const ScenePose& pose, std::size_t index) {
    if (index >= scene.instances.size()) {
        return std::nullopt;
    }
    const Instance& instance = scene.instances[index];
    if (instance.hidden || instance.mesh < 0 || static_cast<std::size_t>(instance.mesh) >= scene.meshes.size()) {
        return std::nullopt;
    }
    const Mesh& mesh = scene.meshes[static_cast<std::size_t>(instance.mesh)];
    const auto isThis = [index](const auto& posed) { return posed.first == index; };
    const auto placed = std::find_if(pose.places.begin(), pose.places.end(), isThis);
    const Transform& place = placed != pose.places.end() ? placed->second : instance.transform;
    const auto joints = std::find_if(pose.joints.begin(), pose.joints.end(), isThis);
    if (joints != pose.joints.end()) {
        familyshadow::Box box;
        familyshadow::growByJoints(box, mesh, joints->second, place);
        if (!box.empty()) {
            return propfade::Box{box.low, box.high};
        }
    }
    return propfade::placedBox(mesh, place);
}

std::optional<propfade::Box> drawnBox(const Scene& scene, const ScenePose& pose, const Actor& sim) {
    std::optional<propfade::Box> all;
    for (const auto& part : sim.skinned) {
        if (const auto box = drawnBox(scene, pose, part.instance)) {
            join(all, *box);
        }
    }
    return all;
}

} // namespace ts2::scene::objectfade
