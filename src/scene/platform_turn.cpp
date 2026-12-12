#include "scene/platform_turn.hpp"

#include "scene/scene.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

namespace ts2::scene {

namespace {

bool sameName(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) {
        return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
    });
}

} // namespace

float platformTurnSpeed(std::string_view clip) {
    constexpr float kSpeed = 3.14159265f / 4000.0f;
    if (sameName(clip, "o-proceduralcasplatformrotateccw")) {
        return kSpeed;
    }
    return sameName(clip, "o-proceduralcasplatformrotatecw") ? -kSpeed : 0.0f;
}

void PlatformTurn::add(float more, double nowMs) {
    constexpr float kWholeTurn = 6.28318531f;
    const float turned = std::remainder(radians + more, kWholeTurn);
    radians = std::isfinite(turned) ? turned : 0.0f;
    untilMs = std::max(untilMs, nowMs);
}

void PlatformTurn::follow(std::string_view clip, double startMs, double lengthMs, float speed, double nowMs) {
    const float turning = platformTurnSpeed(clip);
    if (turning == 0) {
        if (startMs >= untilMs) {
            radians = 0;
        }
        return;
    }
    const double from = std::max(startMs, untilMs), to = std::min(nowMs, startMs + lengthMs);
    if (to > from) {
        add(static_cast<float>((to - from) * turning * speed), to);
    }
}

void turnJoint(const Rig& rig, int node, float radians, std::vector<Transform>& world) {
    if (node < 0 || static_cast<std::size_t>(node) >= rig.nodes.size() || world.size() != rig.nodes.size()) {
        return;
    }
    const Transform joint = world[static_cast<std::size_t>(node)];
    const Transform turn = joint * Transform::at(0, 0, 0, radians) * joint.rigidInverse();
    std::vector<bool> under(rig.nodes.size());
    for (std::size_t i = 0; i < rig.nodes.size(); ++i) {
        // Every node comes after its parent.
        const int parent = rig.nodes[i].parent;
        under[i] = static_cast<int>(i) == node || (parent >= 0 && static_cast<std::size_t>(parent) < i && under[static_cast<std::size_t>(parent)]);
        if (under[i]) {
            world[i] = turn * world[i];
        }
    }
}

} // namespace ts2::scene
