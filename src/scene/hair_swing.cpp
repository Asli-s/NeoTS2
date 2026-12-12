#include "scene/hair_swing.hpp"

#include "scene/assets.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace ts2::scene {

namespace {

namespace sg = scenegraph;
using Vec = std::array<float, 3>;
using Kind = HairJoint::Kind;

constexpr float kRadians = std::numbers::pi_v<float> / 180.0f;

struct Spring {
    float stiffness, damping;
    float maxPush;
    float maxSpeed;
    float arm;  // tiles, before the skeleton's share
};
Spring springOf(Kind kind) {
    switch (kind) {
    case Kind::Boom: return {25, 5, 22.5f, 3.375f, 0.3f};
    case Kind::Bounce: return {35, 10, 5.5f, 0.825f, 0};
    case Kind::Constraint: break;
    }
    return {25, 5, 11.25f, 1.6875f, 0.2f};
}

Vec cross(const Vec& a, const Vec& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

Vec turned(const std::array<float, 4>& q, Vec v) {
    Transform::of({0, 0, 0}, q).apply(v.data(), false);
    return v;
}

std::array<float, 4> inverseTurn(const std::array<float, 4>& q) { return {-q[0], -q[1], -q[2], q[3]}; }

template <std::size_t N>
bool finite(const std::array<float, N>& v) {
    return std::all_of(v.begin(), v.end(), [](float f) { return std::isfinite(f); });
}

void setDefaultLimits(HairJoint& joint) {
    const auto all = [&](const Vec& most) {
        joint.high = most;
        joint.low = {-most[0], -most[1], -most[2]};
    };
    if (joint.kind == Kind::Boom) {
        all({50 * kRadians, 50 * kRadians, 50 * kRadians});
        return;
    }
    if (joint.kind == Kind::Bounce) {
        all({0.03f, 0.03f, 0.03f});
        return;
    }
    all({20 * kRadians, 4 * kRadians, 20 * kRadians});
    const auto along = [&](const Vec& axis) {
        const Vec a = turned(joint.restTurn, axis);
        return a[0] * joint.restPlace[0] + a[1] * joint.restPlace[1] + a[2] * joint.restPlace[2];
    };
    const float x = along({1, 0, 0}), z = along({0, 0, 1});
    if (std::abs(x) < std::abs(z)) {
        if (z > 0) {
            joint.low[0] = -5 * kRadians;
        } else {
            joint.low[0] = -8 * kRadians;
            joint.high[0] = 2 * kRadians;
        }
    } else if (x > 0) {
        joint.high[2] = 5 * kRadians;
    } else {
        joint.low[2] = -5 * kRadians;
    }
}

// Past three quarters of its limit a swing is shown slowing, and meets the limit at 1.4 times it.
float eased(float swing, float low, float high, float maxSpeed, float& speed) {
    constexpr float kFree = 0.75f, kPastFree = 0.65f, kSpeedLeft = 0.15f;
    const auto slow = [&](float limit) {
        const float free = limit * kFree;
        return free + (1 - kFree) * limit * std::sin((swing - free) * (std::numbers::pi_v<float> / 2) / (kPastFree * limit));
    };
    if (swing > high * kFree) {
        speed = std::min(speed, maxSpeed * kSpeedLeft);
        return high != 0 ? slow(high) : 0;
    }
    if (swing < low * kFree) {
        speed = std::max(speed, -maxSpeed * kSpeedLeft);
        return low != 0 ? slow(low) : 0;
    }
    return swing;
}

void step(const HairJoint& joint, const Spring& spring, const Vec& push, float seconds, HairMotion::Joint& m) {
    constexpr float kTiny = 0.0001f, kOver = 1.4f;
    const auto dropTiny = [](float v) { return std::abs(v) < kTiny ? 0.0f : v; };
    for (std::size_t i = 0; i < 3; ++i) {
        const float a = std::clamp(push[i], -spring.maxPush, spring.maxPush);
        m.speed[i] = dropTiny(std::clamp(m.speed[i] + a * seconds, -spring.maxSpeed, spring.maxSpeed));
        // A broken list's low limit can be above its high one, where the high one wins.
        const float swing = m.swing[i] + m.speed[i] * seconds;
        m.swing[i] = dropTiny(std::min(std::max(swing, joint.low[i] * kOver), joint.high[i] * kOver));
        m.shown[i] = eased(m.swing[i], joint.low[i], joint.high[i], spring.maxSpeed, m.speed[i]);
    }
}

} // namespace

std::vector<HairJoint> hairJoints(const sg::ResourceNode& model) {
    using Type = sg::DataValue::Type;
    constexpr int kHair = 10;  // the only skin type that swings
    std::vector<HairJoint> out;
    for (const auto& node : model.nodes) {
        for (const auto e : node.extensions) {
            const auto* list = e < model.nodes.size() ? model.nodes[e].dataList.get() : nullptr;
            if (list == nullptr || list->name != "tsDynamicsBehavior.s") {
                continue;
            }
            const auto* skin = list->find("DynamicsBehaviorSkinType");
            const auto* kind = list->find("DynamicsBehaviorValue");
            if (skin == nullptr || skin->type != Type::Int || skin->integer != kHair || kind == nullptr || kind->type != Type::Int ||
                kind->integer < 0 || kind->integer > static_cast<int>(Kind::Constraint) || node.name.empty()) {
                continue;
            }
            HairJoint joint;
            joint.name = lower(node.name);
            joint.kind = static_cast<Kind>(kind->integer);
            joint.restPlace = node.translation;
            joint.restTurn = node.rotation;
            if (const auto* t = list->find("DynamicsBehaviorRestTrans"); t && t->type == Type::Vector && t->floats.size() == 3) {
                std::copy(t->floats.begin(), t->floats.end(), joint.restPlace.begin());
            }
            if (const auto* q = list->find("DynamicsBehaviorRestRot"); q && q->type == Type::Rotation && q->floats.size() == 4) {
                std::copy(q->floats.begin(), q->floats.end(), joint.restTurn.begin());
            }
            setDefaultLimits(joint);
            // Low and high of each axis in turn, in degrees, or tiles for a bounce joint.
            for (std::size_t i = 0; i < 6; ++i) {
                const auto* limit = list->find("DynamicsBehaviorLimit" + std::to_string(i));
                if (limit != nullptr && limit->type == Type::Float && limit->floats.size() == 1) {
                    (i % 2 == 0 ? joint.low : joint.high)[i / 2] = limit->floats[0] * (joint.kind == Kind::Bounce ? 1 : kRadians);
                }
            }
            if (finite(joint.restPlace) && finite(joint.restTurn) && finite(joint.low) && finite(joint.high)) {
                out.push_back(std::move(joint));
            }
        }
    }
    return out;
}

void wearHair(Rig& rig, const std::string& skeleton, std::span<const HairJoint> joints) {
    rig.hair.clear();
    const std::string name = lower(skeleton);
    const float share = name == "auskel" || name == "tuskel" ? 1.0f : name == "cuskel" ? 0.6f : name == "puskel" ? 0.4f : 0.0f;
    rig.hairHead = rig.find("head_grip");
    if (share == 0 || rig.hairHead < 0) {
        return;
    }
    for (const auto& j : joints) {
        const int node = rig.find(j.name);
        if (node < 0 || rig.nodes[static_cast<std::size_t>(node)].parent < 0) {
            continue;
        }
        HairJoint worn = j;
        worn.node = node;
        worn.arm = springOf(j.kind).arm * share * rig.stretch;
        rig.hair.push_back(std::move(worn));
    }
}

void swingHair(const Rig& rig, const Transform& place, const std::vector<Transform>& world, double seconds, HairMotion& motion) {
    if (rig.hair.empty() || rig.hairHead < 0 || static_cast<std::size_t>(rig.hairHead) >= world.size() || !std::isfinite(seconds)) {
        return;
    }
    const Transform head = place * world[static_cast<std::size_t>(rig.hairHead)];
    if (!finite(head.m)) {
        return;
    }
    // The game's clock counts whole milliseconds.
    const double now = std::floor(seconds * 1000.0);
    if (!motion.started || now < motion.ms || motion.joints.size() != rig.hair.size()) {
        const std::uint32_t start = motion.start;
        motion = {};
        motion.start = start;
        motion.joints.resize(rig.hair.size());
        motion.started = true;
        motion.ms = now;
        motion.movedMs = now;
        motion.head = head;
        return;
    }
    const float dt = static_cast<float>((now - motion.ms) * 0.001);
    if (!(dt > 0)) {
        return;
    }
    Vec moved{head.m[3] - motion.head.m[3], head.m[7] - motion.head.m[7], head.m[11] - motion.head.m[11]};
    const Transform back = motion.head.rigidInverse();
    back.apply(moved.data(), false);
    auto turn = (back * head).rotation();
    if (turn[3] < 0) {
        turn = {-turn[0], -turn[1], -turn[2], -turn[3]};
    }
    const float sine = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2]);
    const float rate = sine > 0 ? 2 * std::atan2(sine, turn[3]) / (sine * dt) : 0;
    Vec speed, spin, gain, spinGain;
    for (std::size_t i = 0; i < 3; ++i) {
        speed[i] = moved[i] / dt;
        spin[i] = turn[i] * rate;
        gain[i] = (speed[i] - motion.headSpeed[i]) / dt;
        spinGain[i] = (spin[i] - motion.headSpin[i]) / dt;
    }
    motion.ms = now;
    motion.head = head;
    motion.headSpeed = speed;
    motion.headSpin = spin;
    for (std::size_t k = 0; k < rig.hair.size(); ++k) {
        const HairJoint& joint = rig.hair[k];
        const Spring spring = springOf(joint.kind);
        const Vec& t = joint.restPlace;
        const Vec d = turned(joint.restTurn, {0, joint.arm, 0});
        const Vec r{t[0] + d[0], t[1] + d[1], t[2] + d[2]};
        // The pull away from the turning axis counts one and a half times.
        const Vec swung = cross(spinGain, r), away = cross(spin, cross(spin, r));
        Vec push;
        for (std::size_t i = 0; i < 3; ++i) {
            push[i] = -(gain[i] + swung[i] + 1.5f * away[i]);
        }
        const auto toJoint = inverseTurn(joint.restTurn);
        push = turned(toJoint, push);
        constexpr float kAway = -0.0001f;
        Vec follow = spinGain;
        for (std::size_t i = 0; i < 3; ++i) {
            const std::size_t a = (i + 1) % 3, b = (i + 2) % 3;
            if (d[a] * t[a] + d[b] * t[b] > kAway) {
                follow[i] = -follow[i];
            }
        }
        follow = turned(toJoint, follow);
        if (joint.kind != Kind::Bounce) {
            const Vec lever = cross({0, joint.arm, 0}, push);
            for (std::size_t i = 0; i < 3; ++i) {
                push[i] = 8 * lever[i] + follow[i];
            }
        }
        auto& m = motion.joints[k];
        for (std::size_t i = 0; i < 3; ++i) {
            push[i] -= spring.stiffness * m.swing[i] + spring.damping * m.speed[i];
            if (!std::isfinite(push[i])) {
                push[i] = 0;
            }
        }
        step(joint, spring, push, dt, m);
    }
    const auto moves = [](const Vec& v) { return v[0] != 0 || v[1] != 0 || v[2] != 0; };
    if (moves(speed) || moves(spin) || std::any_of(motion.joints.begin(), motion.joints.end(), [&](const auto& j) { return moves(j.speed); })) {
        motion.movedMs = now;
    }
}

bool hairSwings(const HairMotion& motion) {
    // Hair at the end of a swing stands still for a step before it turns back.
    constexpr double kStillMs = 100;
    return motion.started && motion.ms - motion.movedMs < kStillMs;
}

void placeHair(const Rig& rig, const HairMotion& motion, bool still, std::vector<Transform>& world) {
    for (std::size_t k = 0; k < rig.hair.size(); ++k) {
        const HairJoint& joint = rig.hair[k];
        const auto n = static_cast<std::size_t>(joint.node);
        if (joint.node < 0 || n >= rig.nodes.size() || n >= world.size()) {
            continue;
        }
        const auto& node = rig.nodes[n];
        if (node.parent < 0 || static_cast<std::size_t>(node.parent) >= world.size()) {
            continue;
        }
        const Vec swing = still || k >= motion.joints.size() ? Vec{0, 0, 0} : motion.joints[k].shown;
        Vec at = node.translation;
        auto turn = node.rotation;
        if (joint.kind == Kind::Bounce) {
            at = {joint.restPlace[0] + swing[0], joint.restPlace[1] + swing[1], joint.restPlace[2] + swing[2]};
        } else {
            turn = turnProduct(joint.restTurn, eulerRotation(swing[0] / kRadians, swing[1] / kRadians, swing[2] / kRadians));
        }
        world[n] = world[static_cast<std::size_t>(node.parent)] * Transform::of(at, turn);
    }
}

} // namespace ts2::scene
