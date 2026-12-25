#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace ts2::scene {

// The walls of each room and the floors that stand in a lamp's way (not in the original game, which lets a lamp
// light every wall face of its room it stands in front of, also one round the end of a partition).
struct LightBlockers {
    struct Wall {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // in tiles
    };
    using Walls = std::vector<Wall>;
    std::map<std::pair<std::int16_t, int>, Walls> walls;  // by the room their face looks into and their level

    // How much of a lamp at (lx, ly) a point (px, py) of `room` on `level` sees, 0 to 1. The lamp
    // counts as a small disc, so a shadow's edge is soft. Parts of the disc behind a wall lamp's own
    // wall don't count, so it lights its side only.
    float seen(int level, std::int16_t room, float lx, float ly, float px, float py) const {
        constexpr float kDisc = 0.4f;  // the lamp's radius, in tiles
        const auto found = walls.find({room, level});
        if (found == walls.end() || !std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(px) || !std::isfinite(py)) {
            return 1;
        }
        constexpr float kOffsets[5][2] = {{0, 0}, {kDisc, 0}, {-kDisc, 0}, {0, kDisc}, {0, -kDisc}};
        int parts = 0, clear = 0;
        for (const auto& offset : kOffsets) {
            const bool middle = offset[0] == 0 && offset[1] == 0;
            const float ax = lx + offset[0], ay = ly + offset[1];
            if (!middle && crossed(found->second, lx, ly, ax, ay, kAtLamp, 0)) {
                continue;
            }
            ++parts;
            clear += crossed(found->second, ax, ay, px, py, middle ? kAtLamp : 0.0f, kAtPoint) ? 0 : 1;
        }
        return parts > 0 ? static_cast<float>(clear) / static_cast<float>(parts) : 1.0f;
    }

    // Whether the middle of a lamp in `room` sees a point, past the room's walls on every level.
    // Outdoors nothing is in the way, as the walls of every level face outdoors.
    bool seesInRoom(std::int16_t room, float lx, float ly, float px, float py) const {
        if (room == 0 || !std::isfinite(lx) || !std::isfinite(ly) || !std::isfinite(px) || !std::isfinite(py)) {
            return true;
        }
        for (auto it = walls.lower_bound({room, std::numeric_limits<int>::min()}); it != walls.end() && it->first.first == room; ++it) {
            if (crossed(it->second, lx, ly, px, py, kAtLamp, kAtPoint)) {
                return false;
            }
        }
        return true;
    }

    // The floors of a storey over the ground's: each tile's height row by row, NaN where there is none.
    struct Floors {
        int width = 0, height = 0;
        std::vector<float> heights;
    };
    std::vector<Floors> floors;

    // Whether a floor lies between a lamp and a point. A point just under a floor counts as on it,
    // since the things on a storey reach a little below its floor.
    bool floorBetween(const std::array<float, 3>& lamp, const std::array<float, 3>& point) const {
        constexpr float kUnder = 0.35f;
        const auto finite = [](const std::array<float, 3>& p) { return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]); };
        if (!finite(lamp) || !finite(point)) {
            return false;
        }
        return std::any_of(floors.begin(), floors.end(), [&](const Floors& f) {
            const auto heightAt = [&](float x, float y) {
                const bool inside = x >= 0 && y >= 0 && x < static_cast<float>(f.width) && y < static_cast<float>(f.height);
                const std::size_t tile = inside ? static_cast<std::size_t>(y) * static_cast<std::size_t>(f.width) + static_cast<std::size_t>(x) : f.heights.size();
                return tile < f.heights.size() ? f.heights[tile] : std::numeric_limits<float>::quiet_NaN();
            };
            // A storey's floors are level, so any of them tells how high the way passes through.
            const auto some = std::find_if(f.heights.begin(), f.heights.end(), [](float z) { return std::isfinite(z); });
            if (some == f.heights.end() || (lamp[2] > *some) == (point[2] > *some - kUnder)) {
                return false;
            }
            const float t = std::clamp((*some - lamp[2]) / (point[2] - lamp[2]), 0.0f, 1.0f);
            return std::isfinite(heightAt(lamp[0] + (point[0] - lamp[0]) * t, lamp[1] + (point[1] - lamp[1]) * t));
        });
    }

private:
    static constexpr float kAtLamp = 0.1f;   // tiles, a wall this near the lamp's middle is one it stands in
    static constexpr float kAtPoint = 0.01f;

    // Whether a wall crosses the way from a to b, leaving out `nearA` and `nearB` tiles at the way's ends.
    static bool crossed(const Walls& in, float ax, float ay, float bx, float by, float nearA, float nearB) {
        const float dx = bx - ax, dy = by - ay;
        const float length = std::sqrt(dx * dx + dy * dy);
        if (!(length > nearA + nearB)) {
            return false;
        }
        const float from = nearA / length, to = 1 - nearB / length;
        for (const Wall& w : in) {
            const float ex = w.x1 - w.x0, ey = w.y1 - w.y0;
            const float cross = dx * ey - dy * ex;
            if (std::fabs(cross) < 1e-9f) {
                continue;
            }
            const float t = ((w.x0 - ax) * ey - (w.y0 - ay) * ex) / cross;
            const float u = ((w.x0 - ax) * dy - (w.y0 - ay) * dx) / cross;
            if (t > from && t < to && u >= 0 && u <= 1) {
                return true;
            }
        }
        return false;
    }
};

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
    std::shared_ptr<const LightBlockers> blockers;  // null with lights by type off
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
