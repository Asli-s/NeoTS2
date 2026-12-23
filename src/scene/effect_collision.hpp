#pragma once

#include "formats/effects.hpp"
#include "scene/particle_emitter.hpp"

#include <array>
#include <functional>
#include <string>
#include <vector>

namespace ts2::scene {

struct Scene;
struct WallInfo;

// `v`, inside `place`, in the space the place is in, and the other way round.
std::array<float, 3> placed(const std::array<float, 3>& v, const EmitterPlace& place);
std::array<float, 3> placedBack(const std::array<float, 3>& v, const EmitterPlace& place);

// A direction in the space around a space turned by `rotation`, as that space sees it.
std::array<float, 3> turnedBack(const std::array<float, 3>& direction, const std::array<float, 9>& rotation);

// Whether a collider's values are numbers.
bool playableCollider(const effects::Collider& collider);

// The floors and walls effects bounce off on a lot, in the lot's own coordinates. Levels count as Instance::level does.
struct EffectSurfaces {
    EmitterPlace place;  // where the lot stands in the world the effects play in
    int lowestLevel = 0, highestLevel = 0;
    std::function<float(int level, float x, float y)> height;  // of the level's floor, also where it has none
    std::function<bool(int level, float x, float y)> hasFloor;
    const std::vector<WallInfo>* walls = nullptr;  // only those that block light stop particles
    // The next place on the lot where rain or hail lands, and where it hits a pool or steam rises from it.
    std::function<std::array<float, 3>()> nextTop, nextPool;
};

// The surfaces of a lot's scene, which must outlive them. They follow its walls and floors as they change, but not
// its place or how many levels it has.
EffectSurfaces effectSurfaces(const Scene& lot);

// Moves a particle of `radius` that flies from `from` to `to`, both on the lot, back to where it touches a floor or a
// ceiling. Gives the surface's normal towards the particle, or false when it touches none.
bool hitFloors(const EffectSurfaces& surfaces, const std::array<float, 3>& from, float radius, std::array<float, 3>& to, std::array<float, 3>& normal);
// The same for walls.
bool hitWalls(const EffectSurfaces& surfaces, const std::array<float, 3>& from, float radius, std::array<float, 3>& to, std::array<float, 3>& normal);

// The height of the floor under a point: the highest one that isn't above it.
float floorUnder(const EffectSurfaces& surfaces, const std::array<float, 3>& at);

// An effect to play where a particle hit something, in the space its particles move in.
struct EffectHit {
    const std::string* effect = nullptr;
    std::array<float, 3> position{};
};

// One particle's step against its block's colliders. `position`, `velocity` and `from` are in the space of
// `parent`, and `own` is the emitter's place in it. `size` is the particle's drawn size.
struct CollisionStep {
    const EmitterPlace& own;
    const EmitterPlace& parent;
    const EffectSurfaces* surfaces = nullptr;  // none: only planes are met
    std::array<float, 3> from{};
    float size = 0;
};

// Bounces a particle off the colliders it hits, in order. `chance` gives a random number from 0 to 1. False when
// the particle dies of a hit.
bool collide(const std::vector<effects::Collider>& colliders, const CollisionStep& step, const std::function<float()>& chance,
             std::array<float, 3>& position, std::array<float, 3>& velocity, std::vector<EffectHit>& hits);

} // namespace ts2::scene
