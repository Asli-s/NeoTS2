#include "scene/effect_motion.hpp"

#include "scene/effect_collision.hpp"

#include <algorithm>
#include <cmath>

namespace ts2::scene {

namespace {

using Vec3 = std::array<float, 3>;

// Points closer in time than this count as one.
constexpr float kShortestStretch = 1e-6f;

bool finite(const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); }
float length(const Vec3& v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

void moveStraight(Vec3& position, const Vec3& velocity, float seconds) {
    for (std::size_t i = 0; i < 3; ++i) {
        position[i] += velocity[i] * seconds;
    }
}

} // namespace

bool playableMotion(const std::vector<effects::Attractor>& attractors) {
    return std::all_of(attractors.begin(), attractors.end(), [](const effects::Attractor& a) {
        return finite(a.point) && finite(a.direction) && std::isfinite(a.range) && std::isfinite(a.killRadius) &&
               std::all_of(a.strength.values.begin(), a.strength.values.end(), [](float v) { return std::isfinite(v); });
    });
}

bool playableMotion(const std::vector<effects::Wave>& waves) {
    return std::all_of(waves.begin(), waves.end(), [](const effects::Wave& w) { return std::isfinite(w.frequency) && finite(w.phase) && finite(w.amplitude); });
}

bool playableMotion(const std::vector<effects::PathPoint>& path) {
    return std::all_of(path.begin(), path.end(), [](const effects::PathPoint& p) { return finite(p.position) && finite(p.velocity) && std::isfinite(p.time); });
}

void placeAttractors(const std::vector<effects::Attractor>& attractors, const EmitterPlace& own, std::vector<Vec3>& points) {
    points.resize(attractors.size());
    for (std::size_t a = 0; a < attractors.size(); ++a) {
        points[a] = attractors[a].type == 1 ? placed(attractors[a].point, own) : attractors[a].point;
    }
}

bool addPull(const std::vector<effects::Attractor>& attractors, const std::vector<Vec3>& points, const Vec3& position, Vec3& force) {
    for (std::size_t a = 0; a < points.size(); ++a) {
        const effects::Attractor& attractor = attractors[a];
        const Vec3 away{position[0] - points[a][0], position[1] - points[a][1], position[2] - points[a][2]};
        Vec3 towards{-away[0], -away[1], -away[2]};
        if (attractor.type == 2 || attractor.type == 3) {
            // Each axis by itself, so a slanted line or plane is only roughly one, as in the original.
            for (std::size_t i = 0; i < 3; ++i) {
                const float along = attractor.direction[i] * attractor.direction[i];
                towards[i] *= attractor.type == 2 ? 1 - along : along;
            }
        } else if (attractor.type == 4) {
            const float distance = length(away);
            if (distance == 0) {
                // At the very centre any way out will do.
                towards = {1, 0, 0};
            } else {
                const float k = (attractor.direction[0] - distance) / distance;
                towards = {away[0] * k, away[1] * k, away[2] * k};
            }
        }
        const float distance = length(towards);
        if (distance <= 0) {
            if (attractor.killRadius > 0) {
                return false;
            }
            continue;
        }
        if (distance < attractor.killRadius) {
            return false;
        }
        const float share = std::min(distance / attractor.range, 1.0f);
        const float k = (share < 0 ? 0 : attractor.strength.at(share)) / distance;
        for (std::size_t i = 0; i < 3; ++i) {
            force[i] += towards[i] * k;
        }
    }
    return true;
}

void addScrew(float screw, const Vec3& centre, Vec3& position) {
    if (screw == 0) {
        return;
    }
    const float x = position[0] - centre[0], y = position[1] - centre[1];
    const float angle = (position[2] - centre[2]) * screw;
    const float c = std::cos(angle), s = std::sin(angle);
    position[0] = centre[0] + x * c - y * s;
    position[1] = centre[1] + y * c + x * s;
}

void addWaves(const std::vector<effects::Wave>& waves, float time, const Vec3& centre, Vec3& position) {
    const Vec3 from{position[0] - centre[0], position[1] - centre[1], position[2] - centre[2]};
    for (const effects::Wave& wave : waves) {
        const float s = std::sin(time * wave.frequency + wave.phase[0] * from[0] + wave.phase[1] * from[1] + wave.phase[2] * from[2]);
        for (std::size_t i = 0; i < 3; ++i) {
            position[i] += wave.amplitude[i] * s;
        }
    }
}

Vec3 pathVelocity(const Vec3& velocity, const EmitterPlace& own) {
    EmitterPlace turn = own;
    turn.position = {};
    return placed(velocity, turn);
}

effects::PathPoint between(const effects::PathPoint& from, const effects::PathPoint& to, float seconds, float share) {
    const float s = share, s2 = s * s, s3 = s2 * s;
    const float toShare = 3 * s2 - 2 * s3;
    const float fromLean = (s3 - 2 * s2 + s) * seconds, toLean = (s3 - s2) * seconds;
    const float fromLeanRate = 3 * s2 - 4 * s + 1, toLeanRate = 3 * s2 - 2 * s;
    const float shareRate = (6 * s - 6 * s2) / seconds;
    effects::PathPoint out;
    for (std::size_t i = 0; i < 3; ++i) {
        out.position[i] = from.position[i] * (1 - toShare) + to.position[i] * toShare + from.velocity[i] * fromLean + to.velocity[i] * toLean;
        out.velocity[i] = from.velocity[i] * fromLeanRate + to.velocity[i] * toLeanRate + (to.position[i] - from.position[i]) * shareRate;
    }
    out.time = from.time + seconds * share;
    return out;
}

bool pathAt(const effects::ParticleBlock& block, float time, effects::PathPoint& out) {
    const auto& path = block.path;
    if (path.empty()) {
        return false;
    }
    const auto straightFrom = [&](const effects::PathPoint& point) {
        out = point;
        moveStraight(out.position, point.velocity, time - point.time);
        out.time = time;
    };
    if (time < path.front().time) {
        if (block.extendsPathBefore) {
            straightFrom(path.front());
        }
        return block.extendsPathBefore;
    }
    if (time > path.back().time) {
        if (block.extendsPathAfter) {
            straightFrom(path.back());
        }
        return block.extendsPathAfter;
    }
    std::size_t next = 0;
    while (next + 1 < path.size() && path[next].time <= time) {
        ++next;
    }
    if (next == 0) {
        out = path.front();
        return true;
    }
    const effects::PathPoint& from = path[next - 1];
    const float seconds = path[next].time - from.time;
    out = seconds > kShortestStretch ? between(from, path[next], seconds, (time - from.time) / seconds) : from;
    return true;
}

void pullAlongPath(const std::vector<effects::PathPoint>& path, const EmitterPlace& own, const PathStep& step, float life, float& age, Vec3& position,
                   Vec3& velocity) {
    std::size_t next = 0;
    while (next + 1 < path.size() && path[next].time <= age) {
        ++next;
    }
    // Time 0 stands for the end of the particle's life.
    const float end = path.empty() ? -1 : path[next].time == 0 ? life : path[next].time;
    if (end < age) {
        moveStraight(position, velocity, step.seconds);
        return;
    }
    effects::PathPoint to = path[next];
    to.position = placed(to.position, own);
    to.velocity = pathVelocity(to.velocity, own);
    if (step.height) {
        to.position[2] = *step.height;
    }
    float left = end - age + step.seconds;
    if (step.slowest != 0) {
        const float distance = length({position[0] - to.position[0], position[1] - to.position[1], position[2] - to.position[2]});
        if (left * step.slowest < distance) {
            const float sincePoint = age - (next > 0 ? path[next - 1].time : 0);
            left += sincePoint;
            age -= sincePoint;
        }
    }
    if (!(left > kShortestStretch)) {
        return;
    }
    const effects::PathPoint now = between({position, velocity, 0}, to, left, step.seconds / left);
    position = now.position;
    velocity = now.velocity;
}

} // namespace ts2::scene
