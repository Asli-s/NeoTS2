#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace ts2::scene {

// A light that lights a lot's floors and walls indoors: a lamp, or the sun beam or sky spill
// coming in through a window.
struct LightSource {
    std::array<float, 3> color{0, 0, 0};
    int level = 0;
    std::int16_t room = 0;            // it only lights this room
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // the area it lights evenly, in tiles
    float falloff = 1;                // how fast it fades with distance
    float floorIntensity = 1;
    float wallIntensity = 1;
    float interFloorFalloff = 0.5f;   // lost per floor it shines down through, 1 or more: none passes

    // A window's light shines one way: toward `angle` (radians, around the vertical), more so
    // the higher `directionalMix` (0..1).
    bool directional = false;
    float angle = 0;
    float directionalMix = 0;

    // A spot lamp lighting the floor by its beam (not in the original game, see
    // objectlights::lightsByType): it lights only the floor of its room inside its cone, fading
    // with distance as it fades on things, and isn't spread. Wall faces of its room take it the same way.
    struct Beam {
        std::array<float, 3> position{0, 0, 0};  // x, y in tiles, height above its level's floor
        std::array<float, 3> direction{0, 0, -1};  // the way its light goes, unit length
        float coneInner = 1, coneOuter = 1;       // cosines of half the cone and of half the cone and its penumbra
        float falloff = 1;                        // as on things: 1 / (1 + falloff * distance squared)
        // What its light is multiplied by, so that the floor straight under it gets the lamp's full
        // colour as it does from the game's own spread, however high the lamp hangs.
        float gain = 1;
    };
    bool spot = false;
    Beam beam;
};

// The share of a spot lamp's colour a surface gets from its beam. `toLamp` goes from the surface to
// the lamp (tiles, any length but zero) and `facing` is the cosine of the angle between it and the
// surface's normal.
inline float beamShare(const LightSource::Beam& beam, const std::array<float, 3>& toLamp, float facing) {
    const float d2 = toLamp[0] * toLamp[0] + toLamp[1] * toLamp[1] + toLamp[2] * toLamp[2];
    if (!(d2 > 1e-8f) || !(facing > 0)) {
        return 0;
    }
    const float along = -(toLamp[0] * beam.direction[0] + toLamp[1] * beam.direction[1] + toLamp[2] * beam.direction[2]) / std::sqrt(d2);
    float cone = along >= beam.coneOuter ? 1.0f : 0.0f;
    if (along < beam.coneInner && beam.coneInner > beam.coneOuter) {
        cone = std::clamp((along - beam.coneOuter) / (beam.coneInner - beam.coneOuter), 0.0f, 1.0f);
    }
    // No more than the lamp's full colour, so a wall right beside a high lamp isn't lit past it.
    return std::min(beam.gain * facing * cone / (1 + beam.falloff * d2), 1.0f);
}

} // namespace ts2::scene
