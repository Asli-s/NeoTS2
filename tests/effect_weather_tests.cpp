#include "test_support.hpp"

#include "content/lot.hpp"
#include "formats/weather.hpp"
#include "scene/effect_collision.hpp"
#include "scene/effect_player.hpp"
#include "scene/season_look.hpp"
#include "sim/footsteps.hpp"
#include "sim/outside_grid.hpp"
#include "sim/world.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace {

using namespace ts2;
using Vec3 = std::array<float, 3>;
using Particles = effects::ParticleBlock;
using Weather = weather::Weather;

bool near(const Vec3& a, const Vec3& b, float within = 1e-3f) {
    return std::fabs(a[0] - b[0]) <= within && std::fabs(a[1] - b[1]) <= within && std::fabs(a[2] - b[2]) <= within;
}

effects::Curve flat(float value) {
    effects::Curve out;
    out.values = {value};
    return out;
}

Particles still() {
    Particles b;
    b.flags = Particles::kHoldCount;
    b.life = {100, 100};
    b.delay = b.gap = {-1, -1};
    b.count = flat(1);
    b.size = flat(1);
    b.interval = 1;
    return b;
}

void weatherSetsEffectState() {
    Weather w;
    CHECK(scene::weatherEffectState(w, true) == 0x2000);
    w.values[Weather::kSeason] = 3;
    w.values[Weather::kPrecipitationType] = 1;
    w.values[Weather::kPrecipitationIntensity] = 2;
    w.values[Weather::kSkyClarity] = 1;
    w.values[Weather::kAccumulationLevel] = 2;
    w.values[Weather::kAccumulationType] = 1;
    CHECK(scene::weatherEffectState(w, true) == (0x8000 | 0x10 | 0x100 | 0x400 | 0x20000 | 0x40000));
    CHECK(scene::weatherEffectState(w, false) == 0x2000);
    w.values.fill(std::numeric_limits<std::int32_t>::max());
    CHECK(scene::weatherEffectState(w, true) == 0);
    w.values.fill(std::numeric_limits<std::int32_t>::min());
    CHECK(scene::weatherEffectState(w, true) == 0);
}

array3d::Array3D grid(std::uint32_t width, std::uint32_t height, std::uint32_t levels, std::uint32_t elementSize) {
    array3d::Array3D out;
    out.width = width;
    out.height = height;
    out.levels = levels;
    out.elementSize = elementSize;
    out.elements.assign(std::size_t{width} * height * levels * elementSize, std::uint8_t{0});
    return out;
}

content::Lot deckLot() {
    content::Lot lot;
    auto heights = grid(5, 5, 3, 4), surface = grid(4, 4, 3, 4), floors = grid(4, 4, 3, 8);
    for (std::size_t level = 0; level < 3; ++level) {
        const float h = static_cast<float>(level) * 3;
        for (std::size_t corner = 0; corner < 25; ++corner) {
            std::memcpy(heights.elements.data() + (level * 25 + corner) * 4, &h, 4);
        }
    }
    std::fill(surface.elements.begin(), surface.elements.end(), std::uint8_t{1});
    std::fill_n(floors.elements.begin() + 16 * 8, 8, std::uint8_t{1});
    lot.grids.emplace(content::kFloorHeightGridInstance, heights);
    lot.grids.emplace(content::kSurfaceGridInstance, surface);
    lot.grids.emplace(content::kFloorGridInstance, floors);
    return lot;
}

void rainLandsOnTop() {
    content::Lot lot = deckLot();
    auto spots = sim::landingSpots(lot, [](float x, float) { return x < 0 ? -1.0f : -2.0f; }, 7);
    CHECK(spots.tops.size() == 20000 && spots.pools.empty());
    int deck = 0, ground = 0, around = 0;
    bool right = true;
    for (const auto& spot : spots.tops) {
        const auto [x, y, z] = spot.at;
        right = right && x >= -25 && x < 29 && y >= -25 && y < 29 && !spot.roof;
        if (x < 0 || y < 0 || x >= 4 || y >= 4) {
            ++around;
            right = right && z == (x < 0 ? -1.0f : -2.0f);
        } else if (x < 1 && y < 1) {
            ++deck;
            right = right && z == 3 && spot.level == 1;
        } else {
            ++ground;
            right = right && z == 0 && spot.level == 0;
        }
    }
    CHECK(right && deck > 0 && ground > deck && around > ground);

    spots.tops = {{{1, 1, 3}, 1, false}, {{2, 2, 5}, 0, true}};
    CHECK(near(spots.top(1, true), {1, 1, 3}) && near(spots.top(1, true), {2, 2, 5}));
    CHECK(spots.top(0, false)[2] < -9000 && spots.top(1, false)[2] < -9000);
    CHECK(spots.pool()[2] < -9000 && sim::LandingSpots{}.top(0, true)[2] < -9000);

    lot.roofs.push_back({1, 0, 0, 2, 2, 1, 2, 3, 0});
    const auto roofed = sim::landingSpots(lot, {}, 7);
    CHECK(std::ranges::any_of(roofed.tops, [](const auto& s) { return s.roof && s.at[2] > 5; }));
    CHECK(std::ranges::all_of(roofed.tops, [](const auto& s) { return std::isfinite(s.at[2]); }));
    CHECK(sim::landingSpots({}, {}, 0).tops.empty());
}

void steamRisesFromPools() {
    content::Lot lot = deckLot();
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = -1;
    auto pools = grid(4, 4, 3, 16);
    const std::int32_t water = 3;
    for (std::size_t q = 0; q < 4; ++q) {
        std::memcpy(pools.elements.data() + (4 * 2 + 1) * 16 + q * 4, &water, 4);
    }
    lot.grids.emplace(0x14, pools);
    auto spots = sim::landingSpots(lot, {}, 3);
    CHECK(spots.pools.size() == 1000);
    int seen = 0;
    bool right = true;
    for (std::size_t i = 0; i < 1000; ++i) {
        const auto at = spots.pool();
        if (at[2] > -9000) {
            ++seen;
            right = right && at[0] >= 2 && at[0] < 3 && at[1] >= 1 && at[1] < 2 && at[2] == 2.75f;
        }
    }
    CHECK(right && seen > 100 && seen < 1000);
}

void cameraUnderADeckIsInside() {
    const content::Lot lot = deckLot();
    const sim::OutsideGrid outside(lot, {});
    CHECK(!sim::cameraOutside(lot, outside, {0.5f, 0.5f, 1}));
    CHECK(sim::cameraOutside(lot, outside, {0.5f, 0.5f, 4}));
    CHECK(sim::cameraOutside(lot, outside, {2.5f, 2.5f, 1}) && sim::cameraOutside(lot, outside, {90, 90, 40}));
    CHECK(!sim::cameraOutside(lot, outside, {-9, -9, 1}));
    CHECK(sim::cameraOutside(lot, {}, {0, 0, 0}));
    sim::cameraOutside(lot, outside, {std::nanf(""), std::nanf(""), std::nanf("")});
}

Vec3 onlyParticle(const scene::EffectPlayer& player) {
    Vec3 out{-1000, 0, 0};
    player.forEachParticleSystem([&](const Particles&, const scene::ParticleEmitter& e, const scene::EmitterPlace& parent) {
        if (!e.particles().empty()) {
            const Vec3& p = e.particles()[0].position;
            const auto& r = parent.rotation;
            for (std::size_t i = 0; i < 3; ++i) {
                out[i] = parent.position[i] + parent.scale * (r[3 * i] * p[0] + r[3 * i + 1] * p[1] + r[3 * i + 2] * p[2]);
            }
        }
    });
    return out;
}

void effectsHangOnTheCamera() {
    using effects::VisualEffect;
    effects::File file;
    Particles b = still();
    b.spawnLow = b.spawnHigh = {0, 2, 1};
    file.particles.push_back(b);
    effects::Component part;
    part.type = static_cast<std::uint8_t>(effects::BlockType::Particles);
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect effect;
    effect.level = 1;
    effect.components = {part};
    effect.flags = VisualEffect::kCameraAttached | VisualEffect::kApplyCursor | VisualEffect::kRigid | VisualEffect::kOrientZPole;
    file.names["rain"].push_back(0);
    file.effects.push_back(effect);

    scene::EffectPlayer player{file, 1};
    player.setDetail(1);
    const float d = std::sqrt(0.5f);
    player.setCamera({10, 20, 5}, {d, 0, -d}, {d, 0, d});
    const auto rain = player.create("rain");
    rain->start(false);
    player.update(0.1f, 0.1f);
    CHECK(near(onlyParticle(player), {12, 20, 6}));
    player.setCamera({0, 0, 5}, {0, 1, 0}, {0, 0, 1});
    player.update(0.1f, 0.1f);
    CHECK(near(onlyParticle(player), {0, 2, 6}));
}

void splashesTakeTheNextPlace() {
    scene::EffectSurfaces surfaces;
    surfaces.place.position = {100, 0, 0};
    surfaces.nextTop = [] { return Vec3{1, 2, 3}; };
    surfaces.nextPool = [] { return Vec3{4, 5, 6}; };
    scene::EffectConditions conditions;
    conditions.surfaces = &surfaces;
    Particles b = still();
    b.spawnLow = b.spawnHigh = {50, 50, 50};
    b.pinOffset = {0, 0, 0.5f};
    const auto lands = [&](Particles::Pin pin) {
        b.pin = pin;
        scene::ParticleEmitter e(b, 1);
        e.start(false);
        e.update(0.01f, conditions);
        return e.particles().at(0).position;
    };
    CHECK(near(lands(Particles::Pin::Tops), {101, 2, 3.5f}) && near(lands(Particles::Pin::Pools), {104, 5, 6.5f}));
    surfaces.nextTop = {};
    CHECK(near(lands(Particles::Pin::Tops), {50, 50, 50}));
}

void stepsLeaveEffects() {
    sim::World world;
    world.setOutside(sim::OutsideGrid(deckLot(), {}));
    world.setWeatherRegions(sim::RoomMap(grid(4, 4, 1, 8), 0));
    auto& now = world.weather().values;
    sim::SimObject walker;
    walker.definition = typed(0x51515151, sim::kPersonType);
    walker.data.fill(0);
    walker.personData.fill(0);
    walker.level = 1;
    walker.x = walker.y = 5 * 32768;
    const auto step = [&](const char* sound, bool right = false) {
        const auto found = sim::stepEffect(world, walker, sound, right);
        return found ? found->name + " " + found->bone : std::string();
    };
    walker.personData[0x3A] = 27;
    CHECK(step("foot_step").empty());
    now[Weather::kAccumulationType] = 1;
    now[Weather::kAccumulationLevel] = 1;
    CHECK(step("foot_step").empty());
    now[Weather::kAccumulationLevel] = 2;
    CHECK(step("foot_step") == "ep5_walksnowadultleft l_foot" && step("foot_run", true) == "ep5_runsnowadultright r_foot");
    CHECK(step("my_foot_slide_1") == "ep5_walksnowadultleft l_foot" && step("foot_steps").empty() && step("").empty());
    walker.data[0x22] = 4;
    CHECK(step("foot_step").empty());
    walker.data[0x22] = 2;
    walker.personData[0x3A] = 2;
    CHECK(step("foot_step") == "ep5_walksnowtoddlerleft neck");
    walker.personData[0x3A] = 16;
    now[Weather::kAccumulationType] = 2;
    CHECK(step("foot_step") == "ep5_walkrainteenleft l_foot");
    walker.personData[0x3A] = 60;
    walker.personData[0xBA] = 1;
    CHECK(step("foot_step").empty());
    now[Weather::kAccumulationType] = 1;
    CHECK(step("foot_step") == "ep5_routesnowlargedog neck0");
    walker.personData[0xBA] = 3;
    CHECK(step("foot_step").empty());
    walker.personData[0xBA] = 0;
    walker.x = walker.y = 32768;
    CHECK(step("foot_step").empty());
}

} // namespace

std::vector<Test> effectWeatherTests() {
    return {
        {"the weather sets the effects' state", weatherSetsEffectState},
        {"rain lands on what lies on top", rainLandsOnTop},
        {"steam rises from pools", steamRisesFromPools},
        {"the camera under a deck is inside", cameraUnderADeckIsInside},
        {"effects hang on the camera", effectsHangOnTheCamera},
        {"splashes take the next place", splashesTakeTheNextPlace},
        {"steps leave effects in deep snow", stepsLeaveEffects},
    };
}
