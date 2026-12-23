#include "test_support.hpp"

#include "scene/effect_collision.hpp"
#include "scene/effect_motion.hpp"
#include "scene/effect_player.hpp"
#include "scene/effect_terrain.hpp"
#include "scene/scene.hpp"
#include "scene/model_particles.hpp"
#include "scene/particle_quads.hpp"

#include <array>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace ts2;
using Vec3 = std::array<float, 3>;
using Particles = effects::ParticleBlock;
using Meta = effects::MetaParticleBlock;

bool near(float a, float b, float within = 1e-4f) { return std::fabs(a - b) <= within; }
bool near(const Vec3& a, const Vec3& b, float within = 1e-3f) { return near(a[0], b[0], within) && near(a[1], b[1], within) && near(a[2], b[2], within); }

effects::Curve flat(float value) {
    effects::Curve out;
    out.values = {value};
    return out;
}

template <typename Block>
Block oneFlying(std::uint64_t flags, const Vec3& direction, float speed) {
    Block b;
    b.flags = Block::kHoldCount | flags;
    b.life = {100, 100};
    b.delay = b.gap = {-1, -1};
    b.directionLow = b.directionHigh = direction;
    b.speed = {speed, speed};
    b.count = flat(1);
    b.size = flat(1);
    b.interval = 1;
    return b;
}

void addEffect(effects::File& file, const std::string& name, effects::VisualEffect effect) {
    effect.level = 1;
    file.names[name].push_back(static_cast<std::uint32_t>(file.effects.size()));
    file.effects.push_back(std::move(effect));
}

effects::VisualEffect effectOf(effects::BlockType type) {
    effects::Component part;
    part.type = static_cast<std::uint8_t>(type);
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect effect;
    effect.components = {part};
    return effect;
}

struct Flight {
    effects::File file;
    std::unique_ptr<scene::EffectPlayer> player;
    std::shared_ptr<scene::PlayingEffect> effect;

    explicit Flight(Meta block, const scene::EmitterPlace& at = {}, const scene::EffectTerrain* terrain = nullptr) {
        file.models.push_back({"boat_cres", 1, {1, 1, 1}, 1});
        addEffect(file, "boat", effectOf(effects::BlockType::Model));
        block.effect = "boat";
        file.metaParticles.push_back(block);
        addEffect(file, "fleet", effectOf(effects::BlockType::MetaParticles));
        player = std::make_unique<scene::EffectPlayer>(file, 3);
        scene::EffectConditions conditions;
        conditions.terrain = terrain;
        player->setConditions(conditions);
        player->setDetail(1);
        effect = player->create("fleet");
        effect->place(at);
        effect->start(false);
        player->update(1e-5f, 1e-5f);
    }

    void run(float seconds, float step = 1.0f / 30) {
        for (; seconds > 1e-5f; seconds -= step) {
            player->update(std::min(step, seconds), std::min(step, seconds));
        }
    }

    std::vector<scene::EmitterPlace> boats() const {
        std::vector<scene::EmitterPlace> out;
        player->forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) { out.push_back(p); });
        return out;
    }
};

scene::EmitterPlace movedAndTurned() {
    scene::EmitterPlace at;
    at.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};
    at.scale = 2;
    at.position = {10, 20, 30};
    return at;
}

void metaParticlesArePulled() {
    Meta b = oneFlying<Meta>(Meta::kAttractor, {0, 0, 1}, 0);
    b.attractors = {{1, {0, 0, 5}, flat(2), 1, -1}};
    Flight free(b);
    free.run(1);
    CHECK(free.boats().size() == 1 && free.boats()[0].position[2] > 0.8f && free.boats()[0].position[2] < 1.2f);

    scene::EmitterPlace at;
    at.position = {100, 0, 0};
    Flight along(b, at);
    along.run(1);
    CHECK(near(along.boats()[0].position[0], 100) && along.boats()[0].position[2] > 0.8f);

    b.attractors[0].killRadius = 4.9f;
    const std::vector<Vec3> points{{0, 0, 5}};
    Vec3 force{};
    CHECK(scene::addPull(b.attractors, points, {0, 0, 0}, force) && near(force[2], 2));
    CHECK(!scene::addPull(b.attractors, points, {0, 0, 0.2f}, force));
}

void attractorsPullByTheirType() {
    const Vec3 at{3, 4, 0};
    const auto pull = [&](std::uint8_t type) {
        const std::vector<effects::Attractor> one{{type, {0, 0, 0}, flat(1), 1, -1}};
        std::vector<Vec3> points;
        scene::placeAttractors(one, movedAndTurned(), points);
        CHECK(near(points[0], type == 1 ? Vec3{10, 20, 30} : Vec3{}));
        Vec3 force{};
        CHECK(scene::addPull(one, {{0, 0, 0}}, at, force));
        return force;
    };
    CHECK(near(pull(1), {-0.6f, -0.8f, 0}));
    CHECK(near(pull(2), {0, -1, 0}));
    CHECK(near(pull(3), {-1, 0, 0}));
    CHECK(near(pull(4), {-0.6f, -0.8f, 0}));
}

void metaParticlesTurnAlongTheirFlight() {
    const auto rotation = [](std::uint8_t alignment, const Vec3& direction) {
        Meta b = oneFlying<Meta>(0, direction, 1);
        b.alignment = alignment;
        Flight f(b);
        f.run(0.1f);
        return f.boats().at(0).rotation;
    };
    const auto column = [](const std::array<float, 9>& r, std::size_t i) { return Vec3{r[i], r[3 + i], r[6 + i]}; };
    const float half = std::numbers::sqrt2_v<float> / 2;
    const auto x = rotation(2, {0, 1, 1});
    CHECK(near(column(x, 0), {0, half, half}) && near(column(x, 1), {-1, 0, 0}) && near(column(x, 2), {0, -half, half}));
    const auto up = rotation(2, {0, 0, 1});
    CHECK(near(column(up, 0), {0, 0, 1}) && near(column(up, 1), {1, 0, 0}) && near(column(up, 2), {0, 1, 0}));
    const auto z = rotation(4, {0, 0, 1});
    CHECK(near(column(z, 0), {1, 0, 0}) && near(column(z, 1), {0, 1, 0}) && near(column(z, 2), {0, 0, 1}));
    const auto across = rotation(4, {1, 0, 0});
    CHECK(near(column(across, 0), {0, 0, -1}) && near(column(across, 1), {0, 1, 0}) && near(column(across, 2), {1, 0, 0}));
    Meta still = oneFlying<Meta>(0, {0, 0, 1}, 0);
    still.alignment = 4;
    Flight rest(still);
    rest.run(0.1f);
    CHECK((rest.boats().at(0).rotation == std::array<float, 9>{1, 0, 0, 0, 1, 0, 0, 0, 1}));
}

void metaParticlesStartInABallAndAhead() {
    Meta b = oneFlying<Meta>(Meta::kBall, {0, 0, 1}, 0);
    b.count = flat(200);
    b.spawnLow = {-2, -1, 0};
    b.spawnHigh = {2, 1, 2};
    Flight ball(b);
    ball.run(0.1f);
    const auto boats = ball.boats();
    CHECK(boats.size() == 200);
    for (const auto& boat : boats) {
        const float x = boat.position[0] / 2, y = boat.position[1], z = boat.position[2] - 1;
        CHECK(x * x + y * y + z * z <= 1.0001f);
    }
    Meta ahead = oneFlying<Meta>(Meta::kHeadStart, {0, 1, 0}, 4);
    ahead.size = flat(3);
    Flight started(ahead);
    CHECK(near(started.boats().at(0).position, {0, 1.5f, 0}));
}

void metaParticlesScrewUpwards() {
    Meta b = oneFlying<Meta>(0, {0, 0, 1}, 1);
    b.spawnLow = b.spawnHigh = {2, 0, 0};
    b.screw = std::numbers::pi_v<float> / 2;
    scene::EmitterPlace at;
    at.position = {5, 5, 5};
    Flight f(b, at);
    f.run(1);
    CHECK(near(f.boats().at(0).position, {5, 7, 6}, 2e-2f));
}

void metaParticlesArePulledAlongAPath() {
    Meta b = oneFlying<Meta>(Meta::kPulledAlongPath, {0, 0, 1}, 0);
    b.path = {{{0, 0, 0}, {1, 0, 0}, 0}, {{2, 0, 0}, {1, 0, 0}, 2}};
    Flight f(b, movedAndTurned());
    f.run(1);
    CHECK(near(f.boats().at(0).position[0], 10) && f.boats().at(0).position[1] > 21 && f.boats().at(0).position[1] < 23);
    f.run(1);
    CHECK(near(f.boats().at(0).position, {10, 24, 30}, 5e-2f));
    f.run(1);
    CHECK(near(f.boats().at(0).position, {10, 26, 30}, 1e-1f));

    b.flags |= 0x8000;
    scene::EffectTerrain sea;
    sea.width = sea.depth = 1000;
    sea.waterLevel = 34;
    sea.height = [](float, float) { return 0.0f; };
    sea.normal = [](float, float) { return Vec3{0, 0, 1}; };
    Flight afloat(b, movedAndTurned(), &sea);
    afloat.run(2);
    CHECK(near(afloat.boats().at(0).position[2], 34, 5e-2f));
}

void pathsWaitForSlowParticles() {
    const std::vector<effects::PathPoint> path{{{0, 0, 0}, {}, 0}, {{10, 0, 0}, {}, 1}};
    float age = 0.5f;
    Vec3 position{}, velocity{};
    scene::pullAlongPath(path, {}, {0.05f, 1}, 100, age, position, velocity);
    CHECK(age == 0 && position[0] > 0 && position[0] < 0.2f);
    age = 0.5f;
    position = velocity = {};
    scene::pullAlongPath(path, {}, {0.05f, 100}, 100, age, position, velocity);
    CHECK(age == 0.5f && position[0] > 0);
    age = 3;
    position = {};
    velocity = {1, 2, 3};
    scene::pullAlongPath(path, {}, {0.5f}, 100, age, position, velocity);
    CHECK(near(position, {0.5f, 1, 1.5f}));
    scene::pullAlongPath({}, {}, {0.5f}, 100, age, position, velocity);
    CHECK(near(position, {1, 2, 3}));
}

void particlesFlyAlongPaths() {
    const auto flown = [](std::uint64_t flags, float seconds, const scene::EmitterPlace& at) {
        Particles b = oneFlying<Particles>(flags, {0, 0, 1}, 7);
        b.spawnLow = b.spawnHigh = {0, 0, 5};
        b.path = {{{1, 0, 0}, {1, 0, 0}, 0}, {{3, 0, 0}, {1, 0, 0}, 2}};
        scene::ParticleEmitter e(b, 1);
        e.place(at);
        e.start(false);
        for (int i = 0; i < 100; ++i) {
            e.update(seconds / 100, {});
        }
        return e.particles().at(0);
    };
    CHECK(near(flown(Particles::kRigidPath | Particles::kFromPathStart, 1, movedAndTurned()).position, {10, 24, 30}));
    CHECK(near(flown(Particles::kRigidPath, 1, {}).position, {1, 0, 5}));
    CHECK(near(flown(Particles::kRigidPath, 1, movedAndTurned()).position, {10, 22, 40}));
    CHECK(near(flown(Particles::kPulledAlongPath | Particles::kFromPathStart, 1, {}).position, {2, 0, 0}, 1e-2f));
    CHECK(near(flown(Particles::kPulledAlongPath, 1, {}).position, {1, 0, 5}, 1e-2f));
    CHECK(near(flown(Particles::kPulledAlongPath, 1, {}).velocity, {1, 0, 0}, 1e-2f));
    CHECK(near(flown(Particles::kRigidPath | Particles::kFromPathStart, 3, {}).position, {3, 0, 0}, 5e-2f));
}

scene::Particle afterASecondOver(const scene::EffectTerrain& ground, Particles b, const scene::EmitterPlace& at = {}) {
    scene::ParticleEmitter e(b, 1);
    scene::EffectConditions conditions;
    conditions.terrain = &ground;
    e.place({}, at);
    e.start(false);
    for (int i = 0; i < 100; ++i) {
        e.update(0.01f, conditions);
    }
    return e.particles().empty() ? scene::Particle{} : e.particles()[0];
}

scene::EffectTerrain slope(float rise) {
    scene::EffectTerrain out;
    out.width = out.depth = 100;
    out.height = [rise](float x, float) { return x * rise; };
    const float length = std::sqrt(rise * rise + 1);
    out.normal = [rise, length](float, float) { return Vec3{-rise / length, 0, 1 / length}; };
    return out;
}

void particlesMeetTheGround() {
    const scene::EffectTerrain level = slope(0), hill = slope(1);
    Particles b = oneFlying<Particles>(Particles::kMeetsGround, {0, 0, -1}, 4);
    b.spawnLow = b.spawnHigh = {10, 10, 2};
    CHECK(near(afterASecondOver(level, b).position, {10, 10, 0}));

    b.terrain[0] = 0.5f;
    const scene::Particle bounced = afterASecondOver(level, b);
    CHECK(near(bounced.velocity, {0, 0, 2}) && near(bounced.position[2], 1, 5e-2f));
    b.terrain[6] = 1;
    CHECK(afterASecondOver(level, b).velocity[2] <= 0);

    b.terrain = {};
    b.spawnLow = b.spawnHigh = {10, 10, 12};
    const Vec3 slid = afterASecondOver(hill, b).velocity;
    CHECK(near(slid, {-2, 0, -2}, 1e-2f));

    b.spawnLow = b.spawnHigh = {-10, 10, 2};
    CHECK(near(afterASecondOver(level, b).position, {-10, 10, -2}));
    b.flags |= Particles::kDiesOffTerrain;
    CHECK(afterASecondOver(level, b).life == 0);
}

void particlesLieOnTheGround() {
    const scene::EffectTerrain hill = slope(1);
    Particles b = oneFlying<Particles>(Particles::kMeetsGround | Particles::kLiesOnGround, {0, 1, 0}, 4);
    b.spawnLow = b.spawnHigh = {10, 10, 30};
    CHECK(near(afterASecondOver(hill, b).position, {10, 14, 10}));
    scene::EmitterPlace turned;
    turned.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};
    turned.position = {50, 10, 0};
    b.directionLow = b.directionHigh = {0, -1, 0};
    CHECK(near(afterASecondOver(hill, b, turned).velocity, {0, -2, 2}, 1e-2f));
}

void particlesAvoidTheGround() {
    const scene::EffectTerrain level = slope(0);
    Particles b = oneFlying<Particles>(Particles::kAvoidsGround, {1, 0, 0}, 4);
    b.spawnLow = b.spawnHigh = {10, 10, 2};
    b.terrain = {0, 3, 1, 1, 2, -1, 0};
    const scene::Particle pushed = afterASecondOver(level, b);
    CHECK(pushed.velocity[2] > 0.5f && pushed.position[2] > 2.2f && near(pushed.velocity[0], 4));
    b.terrain[5] = 2.5f;
    CHECK(afterASecondOver(level, b).life == 0);
}

void lotGroundForEffects() {
    scene::Scene lot;
    CHECK(!scene::effectTerrain(lot).height);
    lot.lotSize = {10, 20};
    lot.floorHeight = [](int, float x, float y) { return x * 0.5f - y * 0.25f; };
    const scene::EffectTerrain ground = scene::effectTerrain(lot);
    CHECK(ground.width == 10 && ground.depth == 20 && ground.waterLevel == 0);
    CHECK(near(ground.height(3.5f, 7.25f), 1.75f - 1.8125f) && near(ground.height(50, -3), 5));
    const float length = std::sqrt(0.25f + 0.0625f + 1);
    const Vec3 expected{-0.5f / length, 0.25f / length, 1 / length};
    CHECK(near(ground.normal(3.5f, 7.25f), expected) && near(ground.normal(0, 0), expected) && near(ground.normal(10, 20), expected));
    scene::EmitterPlace corner;
    corner.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};
    corner.position = {100, 200, 30};
    const scene::EffectTerrain moved = scene::effectTerrain(lot, corner);
    CHECK(moved.waterLevel == 30 && near(moved.height(100 - 7.25f, 200 + 3.5f), 30 + 1.75f - 1.8125f));
    CHECK(near(moved.normal(100 - 7.25f, 200 + 3.5f), {-expected[1], expected[0], expected[2]}));
    CHECK(moved.holds(81, 209) && !moved.holds(101, 201) && !moved.holds(3, 7) && !moved.holds(99, 211));
    lot.floorHeight = [](int, float x, float y) { return x == 5 && y == 5 ? 1.0f : 0.0f; };
    const Vec3 left = ground.normal(4.5f, 5), right = ground.normal(5.5f, 5);
    CHECK(near(ground.normal(5, 5), {0, 0, 1}) && left[0] < 0 && near(left, {-right[0], right[1], right[2]}));
}

void pathsGoOnStraight() {
    Particles b;
    effects::PathPoint at;
    CHECK(!scene::pathAt(b, 0, at));
    b.path = {{{1, 0, 0}, {1, 0, 0}, 1}, {{3, 0, 0}, {0, 2, 0}, 2}};
    CHECK(!scene::pathAt(b, 0.5f, at) && !scene::pathAt(b, 3, at));
    CHECK(scene::pathAt(b, 1, at) && near(at.position, {1, 0, 0}) && scene::pathAt(b, 2, at) && near(at.position, {3, 0, 0}));
    b.extendsPathBefore = b.extendsPathAfter = true;
    CHECK(scene::pathAt(b, 0.5f, at) && near(at.position, {0.5f, 0, 0}));
    CHECK(scene::pathAt(b, 3, at) && near(at.position, {3, 2, 0}));
    b.path[1].time = 1;
    CHECK(scene::pathAt(b, 1, at) && std::isfinite(at.position[0]));
}

void particlesTakeAHeadStart() {
    Particles b = oneFlying<Particles>(Particles::kHeadStart, {0, 0, 1}, 4);
    b.size = flat(3);
    b.stretch = 2;
    scene::EffectConditions conditions;
    const auto start = [&] {
        scene::ParticleEmitter e(b, 1);
        e.start(false);
        e.update(1e-5f, conditions);
        return e.particles().at(0).position[2];
    };
    CHECK(near(start(), 0, 1e-3f));
    conditions.hasCamera = true;
    conditions.cameraRight = {1, 0, 0};
    conditions.cameraUp = {0, 0, 1};
    CHECK(near(start(), 3, 1e-3f));
    conditions.cameraUp = {0, 1, 0};
    CHECK(near(start(), 0, 1e-3f));
    b.stretch = 0;
    CHECK(near(start(), 0, 1e-3f));
}

Vec3 spriteMiddle(const Particles& b, float seconds) {
    scene::ParticleEmitter e(b, 1);
    e.start(false);
    for (int i = 0; i < 10; ++i) {
        e.update(seconds / 10, {});
    }
    std::vector<scene::ParticleVertex> corners;
    scene::appendParticleQuads(b, e, {}, {}, corners);
    Vec3 low = corners.at(0).position, high = low;
    for (const auto& corner : corners) {
        for (std::size_t i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], corner.position[i]);
            high[i] = std::max(high[i], corner.position[i]);
        }
    }
    return {(low[0] + high[0]) / 2, (low[1] + high[1]) / 2, (low[2] + high[2]) / 2};
}

void spritesScrewWaveAndSpiral() {
    Particles b = oneFlying<Particles>(0, {0, 0, 1}, 1);
    b.aspect = b.alpha = flat(1);
    b.spawnLow = b.spawnHigh = {2, 0, 0};
    b.screw = std::numbers::pi_v<float> / 2;
    CHECK(near(spriteMiddle(b, 1), {0, 2, 1}, 1e-2f));
    b.screw = 0;
    b.waves = {{std::numbers::pi_v<float> / 2, {0, 0, 0}, {0, 0.5f, 0}}};
    CHECK(near(spriteMiddle(b, 1), {2, 0.5f, 1}, 1e-2f));
    b.waves.clear();
    b.screw = 1;
    b.spiral.radius = flat(3);
    b.spiral.mostRadius = 2;
    CHECK(near(spriteMiddle(b, 1), {4, 0, 1}, 1e-2f));
    b.spiral.turn = flat(0.25f);
    CHECK(near(spriteMiddle(b, 1), {2, 2, 1}, 1e-2f));
    b.speed = {0.5f, 0.5f};
    b.spiral.radiusBySpeed = Particles::Spiral::BySpeed::Times;
    CHECK(near(spriteMiddle(b, 1), {2, 1.5f, 0.5f}, 1e-2f));
}

void shapesLineUpWithTheirFlight() {
    Particles b;
    b.flags = Particles::kModel;
    b.size = flat(1);
    scene::ParticleEmitter emitter(b, 1);
    scene::Particle p;
    p.life = 1;
    const auto axis = [&](std::uint8_t alignment, const Vec3& velocity, std::size_t column) {
        b.alignment = alignment;
        p.velocity = velocity;
        const auto place = scene::modelParticlePlace(b, emitter, {}, p, false);
        return Vec3{place.m[column], place.m[4 + column], place.m[8 + column]};
    };
    const float half = std::numbers::sqrt2_v<float> / 2;
    const Vec3 climb{0, 3, 3};
    CHECK(near(axis(Particles::FlightX, climb, 0), {0, half, half}));
    CHECK(near(axis(Particles::FlightY, climb, 1), {0, half, half}));
    CHECK(near(axis(Particles::FlightZ, climb, 2), {0, half, half}));
    CHECK(near(axis(Particles::LevelX, climb, 0), {0, 1, 0}) && near(axis(Particles::LevelX, climb, 2), {0, 0, 1}));
    CHECK(near(axis(Particles::LevelY, {5, 0, 1}, 1), {1, 0, 0}));
    CHECK(near(axis(Particles::LevelBackY, {5, 0, 1}, 1), {-1, 0, 0}));
    CHECK(near(axis(Particles::FlightX, {-1, 0, 0}, 0), {-1, 0, 0}) && near(axis(Particles::FlightX, {-1, 0, 0}, 2), {0, 0, 1}));
    CHECK(near(axis(Particles::FlightX, {0, 0, 2}, 0), {0, 0, 1}));
    CHECK(near(axis(Particles::FlightX, {0, 0, 0}, 0), {1, 0, 0}));
    p.facing = {0, 1, 0};
    CHECK(near(axis(Particles::LevelX, {0, 0, 0}, 0), {1, 0, 0}));
    b.flags |= Particles::kNoSpeed;
    CHECK(near(axis(Particles::LevelX, {0, 0, 0}, 0), {0, 1, 0}));

    b.rotationAxis = {0, 0, 1};
    b.rotation = b.secondRotation = flat(std::numbers::pi_v<float> / 2);
    b.secondAxis = {1, 0, 0};
    CHECK(near(axis(Particles::Camera, {}, 0), {0, 1, 0}));
    b.rotationAxes = 2;
    CHECK(near(axis(Particles::Camera, {}, 0), {0, 0, 1}));
    b.rotationAxes = 0;
    CHECK(near(axis(Particles::Camera, {}, 0), {1, 0, 0}));
}

void brokenMotionMakesNothing() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Particles b = oneFlying<Particles>(Particles::kRigidPath, {0, 0, 1}, 1);
    b.path = {{{nan, 0, 0}, {}, 0}};
    scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(0.1f, {});
    CHECK(e.particles().empty());
    Meta m = oneFlying<Meta>(Meta::kPulledAlongPath | Meta::kAttractor, {0, 0, 1}, 1);
    Flight empty(m);
    empty.run(1);
    CHECK(near(empty.boats().at(0).position, {0, 0, 1}, 1e-2f));
    m.attractors = {{1, {0, 0, nan}, flat(1), 1, -1}};
    Flight none(m);
    none.run(0.1f);
    CHECK(none.boats().empty());
}

struct SoundLog final : scene::EffectSoundOutput {
    std::vector<std::string> said;
    std::uint32_t next = 1;
    bool loaded = true;
    bool ready() const override { return loaded; }
    std::uint32_t start(std::uint32_t track, const Vec3& at) override {
        said.push_back("start " + std::to_string(track) + " at " + std::to_string(static_cast<int>(at[0])));
        return next++;
    }
    void move(std::uint32_t id, const Vec3& at) override { said.push_back("move " + std::to_string(id) + " to " + std::to_string(static_cast<int>(at[0]))); }
    void stop(std::uint32_t id, bool hard) override { said.push_back((hard ? "cut " : "end ") + std::to_string(id)); }
};

void testEffectSounds() {
    effects::File file;
    file.sounds.push_back({42, 0.5f, 0});
    addEffect(file, "buzz", effectOf(effects::BlockType::Sound));
    SoundLog log;
    scene::EffectPlayer player{file, 1};
    player.setDetail(1);
    player.setSoundOutput(&log);
    auto effect = player.create("buzz");
    effect->start(false);
    scene::EmitterPlace place;
    place.position = {3, 0, 0};
    effect->place(place);
    CHECK(log.said.empty());
    player.update(0.1f, 0.1f);
    CHECK((log.said == std::vector<std::string>{"start 42 at 3"}));
    place.position = {5, 0, 0};
    effect->place(place);
    player.update(0.4f, 0.4f);
    CHECK(log.said.size() == 1);
    player.update(0.2f, 0.2f);
    player.update(0.2f, 0.2f);
    CHECK(log.said.size() == 2 && log.said.back() == "move 1 to 5");
    effect->start(false);
    player.update(0.1f, 0.1f);
    CHECK(log.said.size() == 2 && effect->running());
    effect->stop(false);
    player.update(0.1f, 0.1f);
    CHECK(log.said.size() == 3 && log.said.back() == "end 1");
    effect->start(false);
    player.update(0.1f, 0.1f);
    effect->stop(true);
    CHECK(log.said.size() == 5 && log.said.back() == "cut 2");
}

void testEffectSoundsWaitAndResume() {
    effects::File file;
    file.sounds.push_back({9, 0, 1.0f});
    addEffect(file, "fountain", effectOf(effects::BlockType::Sound));
    SoundLog log;
    log.loaded = false;
    scene::EffectPlayer player{file, 1};
    player.setDetail(1);
    player.setSoundOutput(&log);
    player.create("fountain")->start(false);
    player.update(5, 5);
    CHECK(log.said.empty() && player.effectCount() == 1);
    log.loaded = true;
    player.update(0.1f, 0.1f);
    CHECK(log.said.size() == 1);
    player.suspendSounds();
    CHECK(log.said.size() == 2 && log.said.back() == "cut 1");
    player.update(0.1f, 0.1f);
    CHECK(log.said.size() == 3 && log.said.back().starts_with("start 9"));
}

void testEffectSoundLength() {
    effects::File file;
    file.sounds.push_back({7, 0, 1.0f});
    addEffect(file, "siren", effectOf(effects::BlockType::Sound));
    SoundLog log;
    {
        scene::EffectPlayer player{file, 1};
        player.setDetail(1);
        player.setSoundOutput(&log);
        player.create("siren")->start(false);
        player.update(0.6f, 0.6f);
        player.update(0.3f, 0.3f);
        CHECK(log.said.size() == 1);
        player.update(0.3f, 0.3f);
        CHECK(log.said.size() == 2 && log.said.back() == "cut 1" && player.effectCount() == 0);
        player.create("siren")->start(false);
        player.update(0.1f, 0.1f);
    }
    CHECK(log.said.size() == 4 && log.said.back() == "cut 2");
    scene::EffectPlayer silent{file, 1};
    silent.setDetail(1);
    silent.create("siren")->start(false);
    silent.update(2, 2);
    CHECK(silent.effectCount() == 0);
}

} // namespace

std::vector<Test> effectMotionTests() {
    return {
        {"metaparticles are pulled", metaParticlesArePulled},
        {"attractors pull by their type", attractorsPullByTheirType},
        {"metaparticles turn along their flight", metaParticlesTurnAlongTheirFlight},
        {"metaparticles start in a ball and ahead", metaParticlesStartInABallAndAhead},
        {"metaparticles screw upwards", metaParticlesScrewUpwards},
        {"metaparticles are pulled along a path", metaParticlesArePulledAlongAPath},
        {"paths wait for slow particles", pathsWaitForSlowParticles},
        {"particles fly along paths", particlesFlyAlongPaths},
        {"particles meet the ground", particlesMeetTheGround},
        {"particles lie on the ground", particlesLieOnTheGround},
        {"particles avoid the ground", particlesAvoidTheGround},
        {"a lot's ground for effects", lotGroundForEffects},
        {"paths go on straight", pathsGoOnStraight},
        {"particles take a head start", particlesTakeAHeadStart},
        {"sprites screw, wave and spiral", spritesScrewWaveAndSpiral},
        {"shapes line up with their flight", shapesLineUpWithTheirFlight},
        {"broken motion makes nothing", brokenMotionMakesNothing},
        {"effects play sounds", testEffectSounds},
        {"effect sounds wait and resume", testEffectSoundsWaitAndResume},
        {"effect sounds have a length", testEffectSoundLength},
    };
}
