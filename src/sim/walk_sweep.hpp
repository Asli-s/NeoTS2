#pragma once

#include "sim/walk_plan.hpp"

#include <cstdint>
#include <optional>

namespace ts2::sim {

// Besides testing each step's place, the game looks ahead along a walking Sim's route for other
// Sims: from the last check to about ten sweep steps past now, both Sims move in straight lines
// between their places at the ends of each sweep step, and the first contact blocks the walk.

// A Sim's place at one moment of a sweep: its centre in tiles and the unit vector of the way it
// walks or faces.
struct SweepPlace {
    float x = 0, y = 0;
    float dx = 0, dy = 0;
};

// How far a Sim reaches along its direction, in tiles from its centre. Only pets have a back.
struct SweepBody {
    bool human = true;
    float front = 0.35f;
    float back = 0;
};

// The body of a species (person data 0xBA: 1 large dog, 2 small dog, 3 cat, anything else human).
SweepBody sweepBody(std::int16_t species);

// How near two humans come before they touch.
inline constexpr float kSweepHumans = 0.283f;
// How near a pet's front or back comes to another Sim, or anyone's front to a pet, before they touch.
inline constexpr float kSweepPetPoints = 0.204f;
// Nothing touches unless the two centres come this near: the walker's front, the other's back and
// the humans' distance.
float sweepReach(const SweepBody& walker, const SweepBody& other);
// The window reaches this many sweep steps past now.
inline constexpr float kSweepSteps = 10.02f;
// The most sweep steps looked at in one check. The window gives about eleven.
inline constexpr int kMaxSweepSteps = 32;

// The length of one sweep step in ms for a walk speed in tiles per second: the time to walk 0.05
// tiles, at least 1 ms. It is 200 ms at 0.01 tiles a second or less.
int sweepStepMs(float tilesPerSecond);

// The walk's top speed in tiles per second.
float walkTopSpeed(const WalkPlan& plan);

// The first share (0 to 1) of a sweep step at which two points moving in straight lines, from p0
// to p1 and from q0 to q1, come within `r` of each other, none when they don't.
std::optional<float> pointsMeet(float p0x, float p0y, float p1x, float p1y, float q0x, float q0y, float q1x, float q1y, float r);

// The first share of a sweep step at which the walker, moving from `from` to `to`, touches another
// Sim moving from `otherFrom` to `otherTo`, none when they don't touch. Between two humans the
// walker's centre and front are tested against the other's centre. With a pet, the centres touch at
// half of the walker's front plus 0.283, and the backs of both count too.
std::optional<float> sweepContact(const SweepPlace& from, const SweepPlace& to, const SweepPlace& otherFrom, const SweepPlace& otherTo,
                                  const SweepBody& walker = {}, const SweepBody& other = {});

} // namespace ts2::sim
