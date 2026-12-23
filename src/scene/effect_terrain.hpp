#pragma once

#include "scene/particle_emitter.hpp"
#include "scene/scene.hpp"

#include <array>
#include <functional>

namespace ts2::scene {

// The neighborhood's terrain as effects meet it, as the game gives it to them: from 0 to its tiles
// times their size, its height and normal blended bilinearly between the four corners of a tile, and
// the water at the neighborhood's sea level. Places off the terrain take its nearest edge.
EffectTerrain effectTerrain(const PaintedTerrain& terrain);

// A lot's own ground as its effects meet it, with the water at the height of the lot's 0. The lot stands at `place` in
// the world. The ground follows the lot's changes, and the lot must outlive it. Without a height for a lot of no size.
EffectTerrain effectTerrain(const Scene& lot, const EmitterPlace& place = {});

// How a block's particles meet the terrain.
struct TerrainMeeting {
    float bounce = 0;         // not 0: a particle back up from the ground bounces off it by this much
    float avoidHeight = 0;    // ground ahead closer below than this pushes it away
    float avoidStrength = 0;
    float lookAhead = 0;      // how far ahead it looks, in seconds of its flight
    float avoidUpward = 0;    // the share of the push that goes up
    float deathHeight = 0;    // ground ahead closer below than this kills it
    float bounceDeath = 0;    // the chance a bounce kills it
};

// The point ahead a particle looks at: along its flight, a fixed share of its speed when it is slow.
std::array<float, 3> pointAhead(const TerrainMeeting& meeting, const std::array<float, 3>& position, const std::array<float, 3>& velocity);
// The push away from the ground at the point ahead over `seconds`, 0 where there is no ground near. `ahead` is in the
// world, `push` in a space turned by `rotation`. False when the ground is so near that the particle dies.
// BUGFIX: the original doesn't turn the push, nor the slope a particle slides along, when the effect is turned.
bool pushFromGround(const EffectTerrain& terrain, const TerrainMeeting& meeting, const std::array<float, 3>& ahead, float seconds,
                    const std::array<float, 9>& rotation, std::array<float, 3>& push);
// Turns a velocity, in a space turned by `rotation`, that met the ground at `at` in the world: off it when it
// bounces, otherwise along it. `chance` gives a random number from 0 to 1. False when the particle dies of the bounce.
bool meetGround(const EffectTerrain& terrain, const TerrainMeeting& meeting, const std::array<float, 3>& at,
                const std::array<float, 9>& rotation, const std::function<float()>& chance, std::array<float, 3>& velocity);

} // namespace ts2::scene
