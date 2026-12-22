#include "scene/effect_collision.hpp"

#include "scene/scene.hpp"

#include <algorithm>
#include <cmath>
#include <optional>

namespace ts2::scene {

namespace {

using Vec3 = std::array<float, 3>;
using effects::Collider;

constexpr float kFloorReach = 0.01f;  // a point this far below a floor still counts as on it
constexpr float kOffWall = 0.001f;    // how much further than its radius a wall keeps a particle away
constexpr float kLeastApproach = -1e-5f;

// Particles that hit something in one update of one emitter, so a broken file can't start effects without end.
constexpr std::size_t kMostHits = 1000;

float dot(const Vec3& a, const Vec3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec3 minus(const Vec3& a, const Vec3& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec3 along(const Vec3& a, const Vec3& b, float t) { return {a[0] + b[0] * t, a[1] + b[1] * t, a[2] + b[2] * t}; }

Vec3 turned(const Vec3& v, const std::array<float, 9>& r) {
    return {r[0] * v[0] + r[1] * v[1] + r[2] * v[2], r[3] * v[0] + r[4] * v[1] + r[5] * v[2], r[6] * v[0] + r[7] * v[1] + r[8] * v[2]};
}

Vec3 turnedBack(const Vec3& v, const std::array<float, 9>& r) {
    return {r[0] * v[0] + r[3] * v[1] + r[6] * v[2], r[1] * v[0] + r[4] * v[1] + r[7] * v[2], r[2] * v[0] + r[5] * v[1] + r[8] * v[2]};
}

int levelOf(const EffectSurfaces& s, const Vec3& at) {
    for (int level = s.highestLevel; level >= s.lowestLevel; --level) {
        if (s.height(level, at[0], at[1]) < at[2] + kFloorReach) {
            return level;
        }
    }
    return s.lowestLevel;
}

// A particle flying `up` or down past the floor at `level` there, as seen from its start. It stops with its edge on
// the floor, or stays where it started when it touched the floor already.
bool passFloor(const EffectSurfaces& s, const Vec3& from, float radius, int level, bool up, Vec3& to) {
    const float side = up ? -1.0f : 1.0f;
    const float height = s.height(level, from[0], from[1]);
    const float limit = height + side * radius;
    const float start = up ? std::min(from[2], height) : std::max(from[2], height);
    const bool touching = (start - limit) * side <= 0;
    if ((!touching && (to[2] - limit) * side > 0) || !s.hasFloor(level, from[0], from[1])) {
        return false;
    }
    if (touching) {
        to = from;
    } else if (to[2] != limit) {
        to = along(from, minus(to, from), (limit - start) / (to[2] - start));
    }
    to[2] = limit;
    return true;
}

// Whether a particle at `to` reaches into the floor under it or the ceiling over it.
bool restOn(const EffectSurfaces& s, float radius, bool ceiling, Vec3& to) {
    const int level = levelOf(s, to) + (ceiling ? 1 : 0);
    const float height = s.height(level, to[0], to[1]);
    const float side = ceiling ? -1.0f : 1.0f;
    if ((to[2] - side * radius - height) * side > 0 || !s.hasFloor(level, to[0], to[1])) {
        return false;
    }
    to[2] = height + side * radius;
    return true;
}

// A wall seen along itself: how far along it a point is, and how far to its left.
struct WallFrame {
    explicit WallFrame(const WallInfo& w) : start{static_cast<float>(w.tiles[0]), static_cast<float>(w.tiles[1]), 0} {
        const float dx = static_cast<float>(w.tiles[2]) - start[0], dy = static_cast<float>(w.tiles[3]) - start[1];
        length = std::sqrt(dx * dx + dy * dy);
        if (length > 0) {
            way = {dx / length, dy / length};
        }
    }
    std::array<float, 2> of(const Vec3& at) const {
        const float x = at[0] - start[0], y = at[1] - start[1];
        return {x * way[0] + y * way[1], y * way[0] - x * way[1]};
    }
    Vec3 left(float side) const { return {-way[1] * side, way[0] * side, 0}; }
    // The point `share` along the wall and `off` from it along `normal`, at a height.
    Vec3 beside(float share, const Vec3& normal, float off, float z) const {
        return {start[0] + way[0] * share + normal[0] * off, start[1] + way[1] * share + normal[1] * off, z};
    }

    Vec3 start;
    std::array<float, 2> way{};
    float length = 0;
};

struct WallTouch {
    WallFrame wall;
    float share = 0;  // along the wall
    Vec3 normal{};
};

// The first wall on a level that passes `test`, of those that come within `reach` of the box from `a` to `b`.
template <typename Test>
std::optional<WallTouch> firstWall(const EffectSurfaces& s, int level, const Vec3& a, const Vec3& b, float reach, const Test& test) {
    if (!s.walls) {
        return std::nullopt;
    }
    reach += 0.01f;  // room for rounding
    const float lowX = std::min(a[0], b[0]) - reach, highX = std::max(a[0], b[0]) + reach;
    const float lowY = std::min(a[1], b[1]) - reach, highY = std::max(a[1], b[1]) + reach;
    for (const WallInfo& w : *s.walls) {
        const auto [x0, y0, x1, y1] = w.tiles;
        if (w.level != level || !w.blocksLight || std::max(x0, x1) < lowX || std::min(x0, x1) > highX || std::max(y0, y1) < lowY ||
            std::min(y0, y1) > highY) {
            continue;
        }
        WallTouch touch{WallFrame(w)};
        if (touch.wall.length > 0 && test(touch)) {
            return touch;
        }
    }
    return std::nullopt;
}

// The first wall within `radius` of a point on its level.
std::optional<WallTouch> wallBeside(const EffectSurfaces& s, const Vec3& at, float radius) {
    return firstWall(s, levelOf(s, at), at, at, radius, [&](WallTouch& touch) {
        const auto [x, y] = touch.wall.of(at);
        touch.share = x;
        touch.normal = touch.wall.left(y > 0 ? 1.0f : -1.0f);
        return x >= 0 && x <= touch.wall.length && std::abs(y) <= radius;
    });
}

// The first wall on a point's level that the way to another point crosses.
std::optional<WallTouch> wallBetween(const EffectSurfaces& s, const Vec3& from, const Vec3& to) {
    return firstWall(s, levelOf(s, from), from, to, 0, [&](WallTouch& touch) {
        const auto [x0, y0] = touch.wall.of(from);
        const auto [x1, y1] = touch.wall.of(to);
        if (std::min(y0, y1) > 0 || std::max(y0, y1) < 0) {
            return false;
        }
        const auto on = [&](float x) { return x >= 0 && x <= touch.wall.length; };
        touch.share = y0 != y1 ? x0 + (x1 - x0) * y0 / (y0 - y1) : (on(x0) ? x0 : x1);
        touch.normal = touch.wall.left(y0 > 0 ? 1.0f : -1.0f);
        return on(touch.share);
    });
}

// Whether a point in a plane lies inside a four cornered shape in it, seen along the axis the plane faces most.
bool insideShape(const std::array<Vec3, 4>& corners, const Vec3& normal, const Vec3& at) {
    std::size_t away = 0;
    for (std::size_t i = 1; i < 3; ++i) {
        if (std::abs(normal[i]) > std::abs(normal[away])) {
            away = i;
        }
    }
    const std::size_t u = (away + 1) % 3, v = (away + 2) % 3;
    bool inside = false;
    for (std::size_t i = 0, j = 3; i < 4; j = i++) {
        const Vec3 &a = corners[i], &b = corners[j];
        if ((a[v] > at[v]) != (b[v] > at[v]) && at[u] < a[u] + (b[u] - a[u]) * (at[v] - a[v]) / (b[v] - a[v])) {
            inside = !inside;
        }
    }
    return inside;
}

// A plane stops only what flies against its normal, and moves with the emitter.
bool hitPlane(const Collider& c, const EmitterPlace& own, const Vec3& from, float radius, Vec3& to, Vec3& normal) {
    const Vec3 &a = c.edgeA, &b = c.edgeB;
    const Vec3 across{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
    const float area = std::sqrt(dot(across, across));
    if (!(area > 0)) {
        return false;
    }
    const Vec3 facing = turned({across[0] / area, across[1] / area, across[2] / area}, own.rotation);
    const Vec3 move = minus(to, from);
    const float approach = dot(move, facing);
    if (!(approach < kLeastApproach)) {
        return false;
    }
    const std::array<Vec3, 4> corners{placed(c.point, own), placed(along(c.point, a, 1), own), placed(along(along(c.point, a, 1), b, 1), own),
                                      placed(along(c.point, b, 1), own)};
    const float above = dot(facing, minus(from, corners[0]));
    const float t = (radius - above) / approach;
    // One already behind the plane passes.
    if (t > 1 || (t < 0 && above < 0)) {
        return false;
    }
    const Vec3 middle = along(from, move, t);
    if (!insideShape(corners, facing, along(middle, facing, -radius))) {
        return false;
    }
    to = middle;
    normal = facing;
    return true;
}

bool hitCollider(const Collider& c, const CollisionStep& step, Vec3& position, Vec3& normal) {
    const float radius = step.size * c.radius;
    if (c.kind == Collider::Kind::Plane) {
        return hitPlane(c, step.own, step.from, radius, position, normal);
    }
    if (!step.surfaces) {
        return false;
    }
    const EffectSurfaces& s = *step.surfaces;
    const Vec3 from = placedBack(placed(step.from, step.parent), s.place);
    Vec3 to = placedBack(placed(position, step.parent), s.place);
    const float half = radius * 0.5f;
    bool hit = false;
    switch (c.kind) {
    case Collider::Kind::Floors: hit = hitFloors(s, from, half, to, normal); break;
    case Collider::Kind::Walls: hit = hitWalls(s, from, half, to, normal); break;
    case Collider::Kind::WallsAndFloors:
        // BUGFIX: on a lot the game counts a hit only when a floor and a wall are both hit in the same step, so
        // leaves and thrown food fell through floors. Create a Sim counts either one, as here. After a floor the
        // wall is still tried, or what rolls along a floor would pass through walls.
        hit = hitFloors(s, from, half, to, normal);
        hit = hitWalls(s, from, half, to, normal) || hit;
        break;
    case Collider::Kind::Plane: break;
    }
    if (hit) {
        position = placedBack(placed(to, s.place), step.parent);
        normal = turnedBack(turned(normal, s.place.rotation), step.parent.rotation);
    }
    return hit;
}

} // namespace

Vec3 placed(const Vec3& v, const EmitterPlace& place) { return along(place.position, turned(v, place.rotation), place.scale); }

Vec3 placedBack(const Vec3& v, const EmitterPlace& place) {
    const Vec3 out = turnedBack(minus(v, place.position), place.rotation);
    const float k = place.scale != 0 ? 1 / place.scale : 0;
    return {out[0] * k, out[1] * k, out[2] * k};
}

bool playableCollider(const Collider& c) {
    const auto finite = [](const Vec3& v) { return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]); };
    return finite(c.point) && finite(c.edgeA) && finite(c.edgeB) && finite({c.bounce, c.slide, c.stop}) && std::isfinite(c.radius) &&
           std::isfinite(c.deathChance);
}

EffectSurfaces effectSurfaces(const Scene& lot) {
    EffectSurfaces out;
    out.highestLevel = std::max(lot.boundsTopLevel, lot.groundLevel);
    constexpr float kFarthest = 1e6f;  // keeps a broken effect's places within whole tile numbers
    out.height = [&lot](int level, float x, float y) {
        return lot.floorHeight && std::abs(x) < kFarthest && std::abs(y) < kFarthest ? lot.floorHeight(level - lot.groundLevel + 1, x, y) : 0.0f;
    };
    out.hasFloor = [&lot](int level, float x, float y) { return lot.hasFloor && lot.hasFloor(level, x, y); };
    out.walls = &lot.walls;
    return out;
}

float floorUnder(const EffectSurfaces& surfaces, const Vec3& at) { return surfaces.height(levelOf(surfaces, at), at[0], at[1]); }

bool hitFloors(const EffectSurfaces& s, const Vec3& from, float radius, Vec3& to, Vec3& normal) {
    const bool up = to[2] > from[2], down = to[2] < from[2];
    const Vec3 onFloor{0, 0, 1}, onCeiling{0, 0, -1};
    if (up || down) {
        if (passFloor(s, from, radius, levelOf(s, from) + (up ? 1 : 0), up, to)) {
            normal = up ? onCeiling : onFloor;
            return true;
        }
        if (restOn(s, radius, down, to)) {
            normal = down ? onCeiling : onFloor;
            return true;
        }
        return false;
    }
    if (restOn(s, radius, false, to)) {
        normal = onFloor;
        return true;
    }
    if (restOn(s, radius, true, to)) {
        normal = onCeiling;
        return true;
    }
    return false;
}

bool hitWalls(const EffectSurfaces& s, const Vec3& from, float radius, Vec3& to, Vec3& normal) {
    float z = from[2];
    std::optional<WallTouch> touch;
    if (radius > 0) {
        touch = wallBeside(s, from, radius);
        // One that flies away from the wall beside it isn't held back.
        if (touch && dot(minus(to, from), touch->normal) > 0) {
            touch.reset();
        }
    }
    if (!touch) {
        touch = wallBetween(s, from, to);
    }
    if (!touch && radius > 0) {
        touch = wallBeside(s, to, radius);
        z = to[2];
    }
    if (!touch) {
        return false;
    }
    normal = touch->normal;
    to = touch->wall.beside(touch->share, normal, radius + kOffWall, z);
    return true;
}

bool collide(const std::vector<Collider>& colliders, const CollisionStep& step, const std::function<float()>& chance, Vec3& position,
             Vec3& velocity, std::vector<EffectHit>& hits) {
    const auto play = [&](const std::string& effect) {
        if (!effect.empty() && hits.size() < kMostHits) {
            hits.push_back({&effect, position});
        }
    };
    for (const Collider& c : colliders) {
        Vec3 normal{};
        if (!hitCollider(c, step, position, normal)) {
            continue;
        }
        if (c.deathChance != 0 && (c.deathChance == 1 || chance() <= c.deathChance)) {
            play(c.deathEffect);
            return false;
        }
        play(c.bounceEffect);
        float into = dot(velocity, normal);
        if (!(into < 0)) {
            continue;
        }
        if (c.stop != 0) {
            const float squared = dot(velocity, velocity);
            if (squared <= c.stop) {
                velocity = {};
                continue;
            }
            const float k = std::sqrt(1 - c.stop / squared);
            for (float& v : velocity) {
                v *= k;
            }
            into *= k;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            const float straight = normal[i] * into;
            velocity[i] -= (velocity[i] - straight) * (1 - c.slide) + straight * (1 + c.bounce);
        }
    }
    return true;
}

} // namespace ts2::scene
