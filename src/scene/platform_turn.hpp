#pragma once

#include "scene/rig.hpp"

#include <string_view>
#include <vector>

namespace ts2::scene {

// Create a Sim's podium turns by two clips the game makes itself ("o-proceduralcasplatformrotateccw"
// and "...cw"). The files of those names are placeholders for another skeleton.

constexpr std::string_view kPlatformJoint = "platform_rot";
// Milliseconds, so such a clip lasts until the scripts stop it.
constexpr float kPlatformTurnLength = 2147483392.0f;

// Radians a millisecond, counterclockwise from above. 0 for any other clip.
float platformTurnSpeed(std::string_view clip);

struct PlatformTurn {
    float radians = 0;
    double untilMs = 0;

    void add(float more, double nowMs);
    // A turning clip turns on from where the platform stands, and any other clip started since sets
    // the joint anew.
    void follow(std::string_view clip, double startMs, double lengthMs, float speed, double nowMs);
};

void turnJoint(const Rig& rig, int node, float radians, std::vector<Transform>& world);

} // namespace ts2::scene
