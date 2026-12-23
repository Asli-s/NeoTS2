#pragma once

#include "formats/effects.hpp"
#include "scene/particle_emitter.hpp"

#include <array>
#include <vector>

// The motion particle systems and metaparticles have in common. Positions and velocities are in the space their
// particles move in, and `own` is the emitter's place in it.
namespace ts2::scene {

// Whether their values are numbers.
bool playableMotion(const std::vector<effects::Attractor>& attractors);
bool playableMotion(const std::vector<effects::Wave>& waves);
bool playableMotion(const std::vector<effects::PathPoint>& path);

// Where each attractor is now.
void placeAttractors(const std::vector<effects::Attractor>& attractors, const EmitterPlace& own, std::vector<std::array<float, 3>>& points);

// Adds the attractors' pull on a particle to `force`. False when it came too close to one and dies.
bool addPull(const std::vector<effects::Attractor>& attractors, const std::vector<std::array<float, 3>>& points, const std::array<float, 3>& position,
             std::array<float, 3>& force);

// Turns a drawn position about the upright axis through `centre` by `screw` radians per unit of height above it.
void addScrew(float screw, const std::array<float, 3>& centre, std::array<float, 3>& position);
void addWaves(const std::vector<effects::Wave>& waves, float time, const std::array<float, 3>& centre, std::array<float, 3>& position);

// A path's velocity in the space particles move in: unlike a starting velocity, it grows with the emitter.
std::array<float, 3> pathVelocity(const std::array<float, 3>& velocity, const EmitterPlace& own);

// The point `share` of the way along the smooth curve between two points that are `seconds` apart. The curve meets both
// points' positions and velocities.
effects::PathPoint between(const effects::PathPoint& from, const effects::PathPoint& to, float seconds, float share);

// A particle system's path at a time, before the emitter places it. False off its ends, unless it goes on straight there.
bool pathAt(const effects::ParticleBlock& block, float time, effects::PathPoint& out);

struct PathStep {
    float seconds = 0;      // the step's length, which `age` already includes
    float slowest = 0;      // see effects::MetaParticleBlock::pathSpeed
    const float* height = nullptr;  // given, every point is at this height
};

// Moves a pulled particle along the curve from where it is towards the next point of its path, straight on past the last.
void pullAlongPath(const std::vector<effects::PathPoint>& path, const EmitterPlace& own, const PathStep& step, float life, float& age,
                   std::array<float, 3>& position, std::array<float, 3>& velocity);

} // namespace ts2::scene
