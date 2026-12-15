#pragma once

#include "orbit.hpp"

#include "formats/saved_camera.hpp"
#include "scene/scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace app {

// Where a lot or neighborhood camera was when the player saved the angle to a key (Ctrl+4 to 9), in
// the world.
struct CameraAngle {
    Vec3 target{0, 0, 0};
    float distance = 30, distanceGoal = 30, yaw = 0, pitchBlend = 0;
    bool freeZoom = false;
    int storey = -1, wallMode = -1;  // what the lot view showed, -1 for none
};

// One for each key, at the key's slot in a saved camera record, so slot 0 is never used.
using CameraAngles = std::array<std::optional<CameraAngle>, ts2::savedcamera::kSlots>;

inline CameraAngle angleOf(const Orbit& orbit) {
    return {orbit.target, orbit.distance, orbit.distanceGoal, orbit.yaw, orbit.pitchBlend, orbit.freeZoom};
}

// Sends the camera back to the angle. It eases there as it does after any move, and stops following a Sim.
inline void returnTo(Orbit& orbit, const CameraAngle& angle) {
    orbit.freeZoom = angle.freeZoom;
    orbit.distanceGoal = std::clamp(angle.distance, orbit.minDistance, orbit.maxDistance);
    orbit.yawGoal = angle.yaw;
    orbit.pitchBlendGoal = angle.pitchBlend;
    orbit.goal = angle.target;
    if (orbit.limitGoal) {
        orbit.limitGoal(*orbit.goal);
    }
    orbit.subject = nullptr;
}

// Puts the camera where it is easing to, at once.
inline void finishMove(Orbit& orbit) {
    orbit.yaw = orbit.yawGoal;
    orbit.pitchBlend = orbit.pitchBlendGoal;
    orbit.zoomTo(orbit.distanceGoal);
    if (orbit.goal) {
        orbit.target = *orbit.goal;
    }
    orbit.previous.reset();
}

// The angle as a lot's camera record keeps it, in the game's lot coordinates, and back. `place` is
// where the lot stands in its neighborhood.
inline ts2::savedcamera::ViewState savedAngle(const CameraAngle& angle, const ts2::scene::Transform& place) {
    ts2::savedcamera::ViewState state;
    float at[3] = {angle.target[0], angle.target[1], angle.target[2]};
    place.rigidInverse().apply(at, true);
    state.target = {at[0], at[1], at[2]};
    state.distance = angle.distance;
    state.zoomingTo = angle.distanceGoal;
    state.yaw = angle.yaw - std::atan2(place.m[4], place.m[0]);
    state.pitchBlend = angle.pitchBlend;
    state.storey = angle.storey;
    state.wallMode = angle.wallMode;
    state.freeZoom = angle.freeZoom;
    return ts2::savedcamera::swappedAxes(state);
}

inline CameraAngle loadedAngle(const ts2::savedcamera::ViewState& saved, const ts2::scene::Transform& place) {
    const auto state = ts2::savedcamera::swappedAxes(saved);
    float at[3] = {state.target[0], state.target[1], state.target[2]};
    place.apply(at, true);
    return {{at[0], at[1], at[2]}, state.distance, state.zoomingTo, state.yaw + std::atan2(place.m[4], place.m[0]), state.pitchBlend,
            state.freeZoom, state.storey, state.wallMode};
}

}  // namespace app
