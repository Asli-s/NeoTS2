#include "scene/look_at.hpp"

#include "scene/limb_ik.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace ts2::scene {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kDegree = kPi / 180;

using Vec = std::array<float, 3>;

Vec sub(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec scaled(const Vec& a, float s) { return {a[0] * s, a[1] * s, a[2] * s}; }
float dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }

// `v` in the space of a world rotation `m` (its transpose applied).
Vec intoRotation(const Transform& m, const Vec& v) {
    return {m.m[0] * v[0] + m.m[4] * v[1] + m.m[8] * v[2], m.m[1] * v[0] + m.m[5] * v[1] + m.m[9] * v[2],
            m.m[2] * v[0] + m.m[6] * v[1] + m.m[10] * v[2]};
}

} // namespace

HeadChain headChain(const Rig& rig) {
    const int head = rig.find("head"), grip = rig.find("head_grip");
    if (head < 0 || grip < 0 || rig.nodes[static_cast<std::size_t>(grip)].parent != head) {
        return {};
    }
    // The game tells a pet's skeleton by its first neck joint.
    return {head, grip, rig.find("neck0") >= 0};
}

SpineChain spineChain(const Rig& rig, const HeadChain& head) {
    SpineChain chain;
    if (head.head < 0 || static_cast<std::size_t>(head.head) >= rig.nodes.size()) {
        return chain;
    }
    const std::string_view first = head.pet ? "neck0" : "spine0";
    // A parent always comes before its child, which ends the walk in a broken file.
    std::array<int, 4> up{};
    std::size_t n = 0;
    for (int i = rig.nodes[static_cast<std::size_t>(head.head)].parent, below = head.head; i >= 0 && i < below;
         below = i, i = rig.nodes[static_cast<std::size_t>(i)].parent) {
        if (n == up.size()) {
            return chain;
        }
        up[n++] = i;
        if (rig.nodes[static_cast<std::size_t>(i)].name == first) {
            for (std::size_t k = 0; k < n; ++k) {
                chain.joints[k] = up[n - 1 - k];
            }
            chain.count = n;
            return chain;
        }
    }
    return chain;
}

bool aimHead(const Rig& rig, const HeadChain& chain, const Vec& target, const Vec& pole, std::vector<Transform>& local,
             const std::vector<Transform>& world) {
    if (chain.head < 0 || chain.grip < 0 || local.size() != rig.nodes.size() || world.size() != rig.nodes.size() ||
        static_cast<std::size_t>(std::max(chain.head, chain.grip)) >= rig.nodes.size()) {
        return false;
    }
    const auto head = static_cast<std::size_t>(chain.head);
    const int parent = rig.nodes[head].parent;
    // The target and pole in the head's parent's frame, from the head.
    const Vec origin{world[head].m[3], world[head].m[7], world[head].m[11]};
    const Transform frame = parent >= 0 ? world[static_cast<std::size_t>(parent)] : Transform{};
    const Vec t = intoRotation(frame, sub(target, origin));
    const Vec p = intoRotation(frame, sub(pole, origin));
    const float d2 = dot(t, t), d = std::sqrt(d2);
    // Only the eye's offset along the head's Y counts, along its Z for a pet.
    const float eye = local[static_cast<std::size_t>(chain.grip)].m[chain.pet ? 11 : 7];
    if (!(d2 - eye * eye > 0)) {
        return false;
    }
    Vec n = cross(p, t);
    const float nl = std::sqrt(dot(n, n));
    if (!(nl > 0)) {
        return false;
    }
    n = scaled(n, 1 / nl);
    Vec u = cross(t, n);
    u = scaled(u, 1 / std::sqrt(dot(u, u)));
    const Vec forward = scaled(t, 1 / d);
    auto& m = local[head].m;
    if (chain.pet) {
        // The head's Z leans toward the target by the eye's offset, so its Y runs from the eye through it.
        const float lean = eye / d, across = std::sqrt(std::max(1 - lean * lean, 0.0f));
        const Vec y{forward[0] * across - u[0] * lean, forward[1] * across - u[1] * lean, forward[2] * across - u[2] * lean};
        const Vec z{u[0] * across + forward[0] * lean, u[1] * across + forward[1] * lean, u[2] * across + forward[2] * lean};
        m = {-n[0], y[0], z[0], m[3], -n[1], y[1], z[1], m[7], -n[2], y[2], z[2], m[11]};
        return true;
    }
    // The head's Y makes the angle with the target whose cosine is eye / d, toward the pole, and its
    // Z then runs from the eye through the target.
    const float c = eye / d;
    const float angle = c > 0 ? std::acos(std::min(c, 1.0f)) : kPi / 2;
    const float s = std::sin(angle), k = std::cos(angle);
    const Vec y{u[0] * s + forward[0] * k, u[1] * s + forward[1] * k, u[2] * s + forward[2] * k};
    const Vec z{forward[0] * s - u[0] * k, forward[1] * s - u[1] * k, forward[2] * s - u[2] * k};
    m = {n[0], y[0], z[0], m[3], n[1], y[1], z[1], m[7], n[2], y[2], z[2], m[11]};
    return true;
}

bool aimHeadPartly(const Rig& rig, const HeadChain& chain, const Reach& reach, const std::array<float, 4>& own, float share,
                   const std::array<float, 4>* added, std::vector<Transform>& local, const std::vector<Transform>& world) {
    const std::size_t h = chain.head >= 0 ? static_cast<std::size_t>(chain.head) : local.size();
    if (h >= local.size()) {
        return false;
    }
    const Transform before = local[h];
    if (!aimHead(rig, chain, reach.target, reach.pole, local, world)) {
        return false;
    }
    if (!std::ranges::all_of(local[h].m, [](float v) { return std::isfinite(v); })) {
        local[h] = before;
        return false;
    }
    if (share < 1 || added != nullptr) {
        auto solved = turnOf(local[h]);
        if (added != nullptr) {
            solved = turnProduct(solved, *added);
        }
        solved = unitTurn(solved, rig.nodes[h].rotation);
        local[h] = Transform::of({before.m[3], before.m[7], before.m[11]}, share < 1 ? turnToward(own, solved, share) : solved);
    }
    return true;
}

std::optional<HeadPlace> headPlace(const Rig& rig, const HeadChain& chain, const std::vector<Transform>& world) {
    if (chain.head < 0 || chain.grip < 0 || static_cast<std::size_t>(chain.head) >= world.size()) {
        return std::nullopt;
    }
    const auto head = static_cast<std::size_t>(chain.head);
    const int neck = rig.nodes[head].parent;
    if (neck < 0) {
        return std::nullopt;
    }
    const Transform& n = world[static_cast<std::size_t>(neck)];
    HeadPlace p;
    p.pet = chain.pet;
    p.neck = turnOf(n);
    p.head = {world[head].m[3], world[head].m[7], world[head].m[11]};
    p.eye = rig.nodes[static_cast<std::size_t>(chain.grip)].translation;
    p.headTurn = turnOf(n.rigidInverse() * world[head]);
    p.headRest = rig.nodes[head].rotation;
    std::size_t top = head;
    for (int i = neck; i >= 0 && static_cast<std::size_t>(i) < top; i = rig.nodes[static_cast<std::size_t>(i)].parent) {
        top = static_cast<std::size_t>(i);
    }
    p.rootTurn = turnOf(world[top]);
    p.root = {world[top].m[3], world[top].m[7], world[top].m[11]};
    return p;
}

} // namespace ts2::scene
