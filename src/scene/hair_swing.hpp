#pragma once

#include "scene/rig.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ts2::scene {

std::vector<HairJoint> hairJoints(const scenegraph::ResourceNode& model);

// A hair's weight hangs a child's 0.6 of an adult's distance from its joint, a toddler's 0.4. Other
// skeletons' hair stays still.
void wearHair(Rig& rig, const std::string& skeleton, std::span<const HairJoint> joints);

// The first call, or one earlier than the last, only notes where the head is.
void swingHair(const Rig& rig, const Transform& place, const std::vector<Transform>& world, double seconds, HairMotion& motion);

bool hairSwings(const HairMotion& motion);

// `still` hangs the hair at rest, for while the clock runs fast.
void placeHair(const Rig& rig, const HairMotion& motion, bool still, std::vector<Transform>& world);

} // namespace ts2::scene
