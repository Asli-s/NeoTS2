// Lot lighting as the game lights it: light maps, walls, rooms, portals and shadows.
#include "test_support.hpp"
#include "../app/lot_view.hpp"
#include "content/lighting_state.hpp"
#include "scene/cutscene_lights.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/incidence_map.hpp"
#include "scene/object_shadow.hpp"
#include "scene/object_shadow_picture.hpp"
#include "scene/sim_shadows.hpp"
#include "scene/storey_cover.hpp"
#include "scene/family_picture_shadow.hpp"
#include "scene/parallel.hpp"
#include "scene/position_box.hpp"
#include "scene/texture_blend.hpp"
#include "scene/view.hpp"

#include <cmath>
#include <limits>
#include <random>

namespace {

void lotViewLeavesOutTheNeighborhoodsOwnMarkers() {
    using namespace ts2::scene;
    Scene hood;
    hood.meshes.resize(2);
    hood.instances.resize(3);
    hood.instances[0].name = "plant";
    hood.instances[0].mesh = 0;
    hood.instances[1].name = "lot highlight";
    hood.instances[1].mesh = 1;
    hood.instances[1].neighborhoodOnly = true;
    hood.instances[2].name = "far plant";
    hood.instances[2].mesh = 0;
    hood.instances[2].transform.m[3] = 1000;
    std::size_t decorations = 0;
    const Scene seen = app::lotInNeighborhood(hood, {}, {}, LotFootprint{}, SkirtArea{0, 0, 20, 20}, &decorations);
    CHECK(decorations == 1);
    CHECK(seen.instances.size() == 1 && seen.instances[0].name == "plant");
}

void lotViewSharesTheNeighborhoodsParts() {
    using namespace ts2::scene;
    Scene hood;
    hood.images.resize(1);
    hood.materials.resize(2);
    hood.materials[1].image = 0;
    hood.materials[1].partlyUnderwater = true;
    hood.meshes.resize(2);
    hood.meshes[1].primitives.resize(1);
    hood.meshes[1].primitives[0].material = 1;
    hood.instances.resize(2);
    hood.instances[0].mesh = hood.instances[1].mesh = 1;
    hood.instances[1].transform.m[3] = 300;
    Scene lot = app::lotInNeighborhood(hood, {}, {}, LotFootprint{}, SkirtArea{0, 0, 20, 20});
    CHECK(app::partsOf(lot) == app::partsOf(hood) && lot.instances.size() == 1);

    const SkirtArea wider{0, 0, 40, 40};
    app::addProps(lot, app::propsToAdd(hood, {}, wider, true), true);
    CHECK(app::partsOf(lot) == app::partsOf(hood));
    CHECK(lot.instances.size() == 3 && lot.instances[2].mesh == 1 && lot.instances[2].litOutdoors);

    app::addProps(lot, app::propsToAdd(hood, {}, wider, false), false);
    CHECK(lot.meshes.size() == 4 && lot.instances.size() == 5 && lot.instances[4].mesh == 3);
    CHECK(lot.meshes[3].primitives[0].material == 3 && lot.materials[3].image == 1 && !lot.materials[3].partlyUnderwater);
}

void lotViewMarginEndsWithTheNeighborhood() {
    using namespace ts2::scene;
    PaintedTerrain terrain;
    terrain.columns = 129;
    terrain.rows = 65;
    terrain.tileSize = 10;
    LotFootprint lot;
    lot.x0 = 300;
    lot.x1 = 330;
    lot.y0 = 200;
    lot.y1 = 220;
    CHECK(app::marginWithin(terrain, lot, 36) == 36);
    CHECK(app::marginWithin(terrain, lot, 95) == 95);
    CHECK(app::marginWithin(terrain, lot, 96) == 95);
    CHECK(app::marginWithin(terrain, lot, 256) == 95);
    const auto cut = lotSkirtArea(terrain, lot, 95), whole = lotSkirtArea(terrain, lot, 256);
    CHECK(cut.x0 == whole.x0 && cut.y0 == whole.y0 && cut.x1 == whole.x1 && cut.y1 == whole.y1);
}

void neighborhoodLightMapLooksUpNormals() {
    // A 4x4 lookup image whose pixel (x, y) is (40 * x + 10, 40 * y + 10, 200).
    ts2::scene::NeighborhoodLight light;
    light.sun = {0.6f, 0, 0.8f};
    light.lookup.width = light.lookup.height = 4;
    for (std::uint8_t y = 0; y < 4; ++y) {
        for (std::uint8_t x = 0; x < 4; ++x) {
            light.lookup.rgba.insert(light.lookup.rgba.end(), {static_cast<std::uint8_t>(40 * x + 10), static_cast<std::uint8_t>(40 * y + 10), 200, 255});
        }
    }
    // Flat ground, 5 x 3 vertices: every texel looks up the middle pixel (2, 2): (90, 90, 200), the
    // 200 rounded up twice as the game does (200 -> 201 -> 202).
    const std::uint32_t cols = 5, rows = 3;
    std::vector<float> heights(cols * rows, 100.0f), normals;
    for (std::size_t i = 0; i < heights.size(); ++i) {
        normals.insert(normals.end(), {0, 0, 1});
    }
    auto map = ts2::scene::neighborhoodLightMap(cols, rows, heights, normals, 10, light);
    CHECK(map.width == 4 && map.height == 2);
    CHECK(map.rgba[0] == 90 && map.rgba[1] == 90 && map.rgba[2] == 202 && map.rgba[3] == 255);
    // A tall ridge on the sunny side (x = 4) shades the ground beside it: its normals lean away
    // from the sun, so they look up another pixel.
    for (std::uint32_t y = 0; y < rows; ++y) {
        heights[y * cols + 4] = 200.0f;
    }
    map = ts2::scene::neighborhoodLightMap(cols, rows, heights, normals, 10, light);
    CHECK(map.rgba[(0 * 4 + 3) * 4] != 90);
}

void largePlantsDarkenTheGroundUnderThem() {
    using ts2::scene::plantShade;
    const auto box = plantShade({10, 20, 30, 40}, 25);
    CHECK(box && box->x0 == 13 && box->y0 == 23 && box->x1 == 27 && box->y1 == 37 && box->height == 25);
    CHECK(!plantShade({10, 20, 22, 32}, 25) && plantShade({10, 20, 22, 40}, 25));
    CHECK(!plantShade({30, 20, 10, 40}, 25) && !plantShade({0, 0, NAN, 40}, 25) && !plantShade({0, 0, 1e30f, 40}, 25));

    ts2::scene::NeighborhoodLight light;
    light.sun = {0.541f, 0.433f, 0.721f};
    light.lookup.width = light.lookup.height = 64;
    for (int i = 0; i < 64 * 64; ++i) {
        const auto toSun = static_cast<std::uint8_t>(i % 64 * 4);
        light.lookup.rgba.insert(light.lookup.rgba.end(), {toSun, toSun, toSun, 255});
    }
    const std::uint32_t side = 6;
    const std::vector<float> heights(side * side, 100.0f);
    std::vector<float> normals;
    for (std::size_t i = 0; i < heights.size(); ++i) {
        normals.insert(normals.end(), {0, 0, 1});
    }
    const auto map = ts2::scene::neighborhoodLightMap(side, side, heights, normals, 10, light, {*box});
    const auto at = [&](std::size_t x, std::size_t y) { return map.rgba[(y * map.width + x) * 4]; };
    CHECK(at(1, 2) < at(4, 4) && at(2, 3) < at(4, 4) && at(0, 2) == at(4, 4) && at(3, 2) == at(4, 4));
}

void blendsInBandsMatchWholeBlends() {
    // Blending a picture in bands, as composites are blended on several cores, gives the same
    // picture as blending it whole, for every blend and band edges that split no pixel evenly.
    using namespace ts2::scene;
    std::mt19937 random(11);
    auto picture = [&] {
        Image image{37, 23, std::vector<std::uint8_t>(37 * 23 * 4)};
        for (auto& v : image.rgba) v = static_cast<std::uint8_t>(random() % 4 == 0 ? 0 : random());
        return image;
    };
    const Image base = picture(), layer = picture(), mask = picture();
    Image whole = base, banded = base;
    textureblend::drawOver(whole, layer);
    textureblend::drawThroughMask(whole, layer, mask, 200);
    textureblend::coverAlpha(whole, layer, &mask, 200);
    textureblend::coverAlpha(whole, layer, nullptr, 255);
    const std::size_t pixels = base.rgba.size() / 4, band = 100;
    forEachIndex((pixels + band - 1) / band, [&](std::size_t b) {
        const textureblend::PixelRange range{b * band, std::min(pixels, (b + 1) * band)};
        textureblend::drawOver(banded, layer, range);
        textureblend::drawThroughMask(banded, layer, mask, 200, range);
        textureblend::coverAlpha(banded, layer, &mask, 200, range);
        textureblend::coverAlpha(banded, layer, nullptr, 255, range);
    });
    CHECK(banded.rgba == whole.rgba);
    // A range past the picture blends nothing.
    Image untouched = base;
    textureblend::drawOver(untouched, layer, {pixels, pixels + 5});
    CHECK(untouched.rgba == base.rgba);
}

void unusedLightSetsAreDropped() {
    using namespace ts2::scene;
    Scene scene;
    for (int i = 0; i < 6; ++i) {
        ObjectLighting set;
        set.ambient = {static_cast<float>(i), 0, 0};
        scene.lightSets.push_back(set);
    }
    scene.instances.resize(4);
    scene.instances[0].lightSet = 4;
    scene.instances[1].partLightSets = {1, 4, -1, 9};
    scene.instances[2].lightSet = 6;  // past the sets: drawn with the daylight
    CHECK(objectlights::dropUnusedLightSets(scene));
    CHECK(scene.lightSets.size() == 2 && scene.lightSets[0].ambient[0] == 1 && scene.lightSets[1].ambient[0] == 4);
    CHECK(scene.instances[0].lightSet == 1 && scene.instances[2].lightSet == -1 && scene.instances[3].lightSet == -1);
    CHECK((scene.instances[1].partLightSets == std::vector<int>{0, 1, -1, -1}));
    CHECK(!objectlights::dropUnusedLightSets(scene));
}

void aFadeGoesOnFromTheLightSeen() {
    using namespace ts2::scene;
    const auto light = [](std::array<float, 3> direction, float color) {
        ObjectLighting::Light l;
        l.direction = direction;
        l.color = {color, color, color};
        return l;
    };
    ObjectLighting day, night, lamps;
    day.ambient = {1, 1, 1};
    day.lights = {light({0, 0, 1}, 1), light({1, 0, 0}, 0.5f)};
    night.lights = {light({0, 0, 1}, 0.2f), light({0, 1, 0}, 0.4f)};
    lamps = night;
    lamps.lights.push_back(light({0, -1, 0}, 0.8f));
    const auto half = objectlights::between(day, night, 0.5f);
    CHECK(half.ambient[0] == 0.5f && half.lights.size() == 3);
    CHECK(std::abs(half.lights[0].color[0] - 0.6f) < 1e-5f && std::abs(half.lights[1].color[0] - 0.25f) < 1e-5f &&
          std::abs(half.lights[2].color[0] - 0.2f) < 1e-5f);
    const auto start = objectlights::between(half, lamps, 0);
    CHECK(start.lights.size() == 4 && start.ambient == half.ambient && start.lights[3].color[0] == 0);
    for (std::size_t i = 0; i < half.lights.size(); ++i) {
        CHECK(start.lights[i] == half.lights[i]);
    }
    const auto end = objectlights::between(half, lamps, 1);
    CHECK(end.lights[0].color == lamps.lights[2].color && end.lights[1].color == lamps.lights[1].color && end.lights[2].color == lamps.lights[0].color &&
          end.lights[3].color[0] == 0);
    CHECK(half.pixelDirectionals == 2 && perPixelLights(half, 8).count == 2 && end.pixelDirectionals == 3);
    Instance shaded;
    shaded.sun = {1, 0.5f};
    CHECK(shaded.sunOn(1, 0) == 0.5f);
    shaded.sunBefore = {0, 1};
    CHECK(shaded.sunOn(0, 0.25f) == 0.25f && shaded.sunOn(0, 1) == 1 && shaded.sunOn(2, 0) == 1);

    const auto lamp = [&](float x, float color, float falloff) {
        auto l = light({0, 0, 1}, color);
        l.point = true;
        l.position = {x, 0, 0};
        l.falloff = falloff;
        return l;
    };
    day.lights = {lamp(1, 1, 2)};
    night.lights = {lamp(1, 0, 4), light({1, 0, 0}, 1)};
    const auto dimming = objectlights::between(day, night, 0.5f);
    CHECK(dimming.lights.size() == 2 && !dimming.lights[0].point && dimming.lights[1].falloff == 3 && dimming.lights[1].color[0] == 0.5f);
    day.lights.clear();
    for (int i = 0; i < 8; ++i) {
        day.lights.push_back(lamp(static_cast<float>(i) / 10, 0.5f, 1));
    }
    day.lights.push_back(lamp(100, 1, 1));
    const auto drawn = objectlights::between(day, day, 0.5f);
    CHECK(drawn.lights.size() == 8 && std::ranges::none_of(drawn.lights, [](const auto& l) { return l.position[0] == 100; }));
}

void thingsFadeIntoTheirNewLights() {
    using namespace ts2::scene;
    const auto ambient = [](float a) {
        ObjectLighting l;
        l.ambient = {a, a, a};
        return l;
    };
    Scene scene;
    scene.lightSets = {ambient(1), ambient(0.5f)};
    scene.instances.resize(5);
    scene.instances[0].lightSet = 0;
    scene.instances[1].lightSet = 0;
    scene.instances[2].lightSet = 1;
    scene.instances[3].partLightSets = {0, -1};
    const auto before = objectlights::lightsNow(scene);
    scene.lightSets.push_back(ambient(0));
    scene.instances[0].lightSet = 2;
    scene.instances[1].lightSet = 2;
    scene.instances[3].partLightSets = {-1, 2};
    objectlights::startFades(scene, before, ambient(0.8f), ambient(0.2f), 100);
    CHECK(scene.lightSetFades.size() == 3 && scene.instances[0].lightSet == scene.instances[1].lightSet);
    CHECK(scene.instances[2].lightSet == 1 && scene.instances[4].lightSet == -1);
    objectlights::dropUnusedLightSets(scene);
    const auto lit = [&](int set) { return scene.lightSets.at(static_cast<std::size_t>(set)).ambient[0]; };
    CHECK(lit(scene.instances[0].lightSet) == 1 && lit(scene.instances[3].partLightSets[0]) == 1 && lit(scene.instances[3].partLightSets[1]) == 0.8f);
    objectlights::fadeTo(scene, 0.5f);
    CHECK(lit(scene.instances[0].lightSet) == 0.5f && lit(scene.instances[2].lightSet) == 0.5f);
    CHECK(std::abs(lit(scene.instances[3].partLightSets[0]) - 0.6f) < 1e-5f && std::abs(lit(scene.instances[3].partLightSets[1]) - 0.4f) < 1e-5f);

    const auto halfway = objectlights::lightsNow(scene);
    objectlights::fadeTo(scene, 1);
    scene.lightSets.push_back(ambient(0.9f));
    scene.instances[0].lightSet = static_cast<int>(scene.lightSets.size()) - 1;
    objectlights::startFades(scene, halfway, ambient(0.5f), ambient(0.2f), 100);
    CHECK(lit(scene.instances[0].lightSet) == 0.5f && lit(scene.instances[1].lightSet) == 0.5f);
    objectlights::fadeTo(scene, 1);
    CHECK(lit(scene.instances[0].lightSet) == 0.9f && lit(scene.instances[1].lightSet) == 0 && scene.lightSetFades.empty() && scene.instances[3].partLightSets[0] == -1);
}

void positionBoxesMatchOneVertexAtATime() {
    // Every length from none to past a few blocks, with stray floats past the last whole vertex,
    // and a not-a-number in some, first or later.
    std::mt19937 random(7);
    std::uniform_real_distribution<float> any(-50.0f, 50.0f);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (std::size_t count = 0; count < 40; ++count) {
        for (int nanAt : {-1, 0, 5, 17}) {
            std::vector<float> positions(count);
            for (auto& v : positions) v = any(random);
            if (nanAt >= 0 && static_cast<std::size_t>(nanAt) < count) positions[static_cast<std::size_t>(nanAt)] = nan;
            std::array<float, 3> low{1, 2, 3}, high{1, 2, 3};
            if (count >= 3) low = high = {positions[0], positions[1], positions[2]};
            auto wantLow = low, wantHigh = high;
            for (std::size_t i = 0; i + 2 < positions.size(); i += 3) {
                for (std::size_t k = 0; k < 3; ++k) {
                    wantLow[k] = std::min(wantLow[k], positions[i + k]);
                    wantHigh[k] = std::max(wantHigh[k], positions[i + k]);
                }
            }
            ts2::scene::growBox(positions, low, high);
            for (std::size_t k = 0; k < 3; ++k) {
                CHECK((std::isnan(low[k]) && std::isnan(wantLow[k])) || low[k] == wantLow[k]);
                CHECK((std::isnan(high[k]) && std::isnan(wantHigh[k])) || high[k] == wantHigh[k]);
            }
        }
    }
}

void objectsGetTheSunTheBuildingsLeaveThem() {
    using namespace ts2::scene;
    // A lot one tile across with a wall's shadow 3 high over its x-low half.
    lotshadow::Grid shadow;
    shadow.width = shadow.height = lotshadow::kSamplesPerTile;
    shadow.shadow.assign(64, -1000);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 4; ++x) shadow.shadow[static_cast<std::size_t>(y * 8 + x)] = 3;
    }
    CHECK(objectsun::at(shadow, 1, {0.2f, 0.5f, 0}) == 0 && objectsun::at(shadow, 1, {0.2f, 0.5f, 2.5f}) == 0.5f);
    CHECK(objectsun::at(shadow, 1, {0.2f, 0.5f, 3.5f}) == 1 && objectsun::at(shadow, 1, {0.8f, 0.5f, 0}) == 1);
    CHECK(objectsun::at(shadow, 1, {-0.1f, 0.5f, 0}) == 1 && objectsun::at(shadow, 1, {0.95f, 0.5f, 0}) == 1 &&
          objectsun::at(shadow, 1, {std::nanf(""), 0.5f, 0}) == 1);

    // A box 0.4 wide standing at x 0.4, its centre at x 0.5 in the sun. As a window, its node at
    // 0.1 behind it is in the shadow. As a fence, the point 0.1 above its top is above the shadow.
    Scene scene;
    Mesh mesh;
    Primitive p;
    p.positions = {-0.1f, -0.1f, 0, 0.3f, 0.1f, 2.5f};
    p.origin = {-0.1f, 0, 0};
    mesh.primitives.push_back(p);
    scene.meshes.push_back(mesh);
    Instance box;
    box.mesh = 0;
    box.part = Part::Object;
    box.transform = Transform::at(0.4f, 0.5f, 0, 0);
    Instance window = box, fence = box, stairs = box;
    window.sunTest = SunTest::NodePosition;
    fence.sunTest = SunTest::AboveBox;
    fence.transform = Transform::at(0.2f, 0.5f, 0.5f, 0);
    stairs.sunTest = SunTest::Never;
    const auto centre = objectsun::testPoints(scene, box);
    CHECK(centre.size() == 1 && std::abs(centre[0][0] - 0.5f) < 1e-5f && std::abs(centre[0][2] - 1.25f) < 1e-5f);
    const auto node = objectsun::testPoints(scene, window);
    CHECK(node.size() == 1 && std::abs(node[0][0] - 0.3f) < 1e-5f && node[0][2] == 0);
    const auto above = objectsun::testPoints(scene, fence);
    CHECK(above.size() == 1 && std::abs(above[0][0] - 0.3f) < 1e-5f && std::abs(above[0][2] - 3.1f) < 1e-5f);
    scene.instances = {box, window, fence, stairs};
    objectsun::shade(scene, shadow, 1);
    CHECK(scene.instances[0].sun == std::vector<float>{1} && scene.instances[1].sun == std::vector<float>{0});
    CHECK(scene.instances[2].sun == std::vector<float>{1} && scene.instances[3].sun.empty());

    // The same for one object wherever it stands now: the box moved into the shadow.
    const auto sunAt = objectsun::thingSun(std::make_shared<const lotshadow::Grid>(shadow), 1);
    Instance moved = box;
    moved.transform = Transform::at(0.0f, 0.5f, 0, 0);
    CHECK(sunAt && sunAt(scene, moved) == std::vector<float>{0} && sunAt(scene, box) == std::vector<float>{1});
    CHECK(sunAt && sunAt(scene, stairs).empty());
    CHECK(!objectsun::thingSun(nullptr, 1));

    CHECK(objectsun::testFor(8) == SunTest::NodePosition && objectsun::testFor(9) == SunTest::NodePosition);
    CHECK(objectsun::testFor(10) == SunTest::Never && objectsun::testFor(11) == SunTest::Never && objectsun::testFor(12) == SunTest::Never);
    CHECK(objectsun::testFor(4) == SunTest::BoxCentre);
}

void objectsInRoomsGetTheirRoomsLights() {
    using namespace ts2::scene;
    roomlight::Lights lights;
    lights.ambient = {0.425f, 0.407f, 0.38f};
    lights.directionals.push_back({{0.615f, 0.587f, 0.55f}, {-0.0f, -1, -0.75f}});
    lights.directionals.push_back({{0.2f, 0.2f, 0.2f}, {-0.0f, -0.0f, -1}});
    lights.directionals.push_back({{0.1f, 0.1f, 0.1f}, {0, 0, 1}});
    const auto set = objectlights::fromRoom(lights);
    // The game's light axes: a side light tilted 30.5 degrees (not the stored 36.9), straight up and down.
    CHECK(set.ambient == lights.ambient && set.lights.size() == 3 && set.lights[0].color == lights.directionals[0].color);
    CHECK(std::abs(set.lights[0].direction[1] - 0.8615f) < 1e-4f && std::abs(set.lights[0].direction[2] - 0.5077f) < 1e-4f);
    CHECK(std::abs(set.lights[1].direction[2] - 1) < 1e-6f && std::abs(set.lights[2].direction[2] + 1) < 1e-6f);

    Scene scene;
    scene.meshes.emplace_back().primitives.emplace_back();
    Instance prop, outdoors, window, sim, wall;
    prop.part = outdoors.part = window.part = sim.part = Part::Object;
    prop.mesh = outdoors.mesh = window.mesh = sim.mesh = wall.mesh = 0;
    prop.transform = Transform::at(1.5f, 1.5f, 3, 0);
    prop.level = 2;  // the ground storey is grid level 1: this stands a storey up, in room 4
    outdoors.transform = Transform::at(5.5f, 1.5f, 0, 0);
    outdoors.level = 1;
    window.transform = sim.transform = wall.transform = prop.transform;
    window.level = sim.level = wall.level = 2;
    window.lightGroup = LightGroup::Portals;
    sim.lightGroup = LightGroup::Sims;
    scene.instances = {prop, outdoors, window, sim, wall};
    std::map<std::int16_t, lotlighting::Room> rooms;
    rooms[4].groups[lotlighting::kObjects] = lights;
    rooms[4].average = {0.375f, 0.354f, 0.333f};
    objectlights::light(scene, rooms, {}, {}, {}, 0.275f, [](int level, float x, float) { return std::int16_t(level == 1 && x < 4 ? 4 : 0); }, 1);
    CHECK(scene.lightSets.size() == 1 && scene.instances[0].lightSet == 0 && scene.instances[1].lightSet == -1);
    CHECK(scene.lightSets[0].textureLight == rooms[4].average);
    CHECK(scene.instances[2].lightSet == -1 && scene.instances[3].lightSet == -1 && scene.instances[4].lightSet == -1);
}

// Things in a room also get the point lights of the windows lighting it, as the game scores them by
// the corners of each part's box: the spill only in front of its plane and within its reach, the
// sun beam (a spot light) only within its cone, nothing from windows lighting other rooms.
void objectsGetTheWindowLightsOfTheirRoom() {
    using namespace ts2::scene;
    Scene scene;
    Mesh mesh;
    mesh.primitives.resize(1);
    mesh.primitives[0].positions = {-0.25f, -0.25f, 0, 0.25f, 0.25f, 0.5f};
    scene.meshes.push_back(mesh);
    Instance thing;
    thing.part = Part::Object;
    thing.mesh = 0;
    thing.level = 1;
    thing.transform = Transform::at(1.5f, 1.5f, 0, 0);
    scene.instances = {thing};
    roomlight::Lights objects;
    objects.ambient = {0.4f, 0.4f, 0.4f};
    objects.directionals.push_back({{0.6f, 0.6f, 0.6f}, {0, 1, -0.75f}});
    std::map<std::int16_t, lotlighting::Room> rooms;
    rooms[4].groups[lotlighting::kObjects] = objects;
    // A window in the wall at x = 0 lighting room 4 (+x).
    lotlighting::PortalLight window;
    window.into = 4;
    window.lightPosition = {0.1f, 1.5f, 1.2f};
    window.spillPoint = {0.1f, 1.5f, 1.5f};
    window.portal.nx = 1;
    window.lights.emplace();
    window.lights->spill = windowlight::Light{{0.6f, 0.6f, 0.45f}, 0.4f};
    window.lights->beam = {{0.7f, 0.68f, 0.47f}, 1.3f};
    window.spot = true;
    window.lightAxis = {0, 0.848f, 0.53f};  // the beam shines along -y: away from the thing
    window.coneAngle = 40 * 3.14159265f / 180;
    window.conePenumbra = 20 * 3.14159265f / 180;
    auto other = window;
    other.into = 5;
    std::vector<lotlighting::PortalLight> portals{window, other};
    const auto roomAt = [](int level, float x, float) { return std::int16_t(level == 0 && x > 0 ? 4 : 0); };
    objectlights::light(scene, rooms, {}, portals, {}, 0.275f, roomAt, 1);
    CHECK(scene.instances[0].lightSet == 0 && scene.lightSets.size() == 1);
    if (scene.lightSets.empty()) return;
    const auto& lights = scene.lightSets[0].lights;
    // The directional first, then the spill: its reach, sqrt((|rgb| / 0.275 - 1) / 0.4) = 2.496.
    CHECK(lights.size() == 2 && !lights[0].point && lights[1].point && !lights[1].spot);
    if (lights.size() == 2) CHECK(std::abs(lights[1].range - 2.4963f) < 1e-3f && lights[1].position == window.lightPosition);
    if (lights.size() == 2) CHECK(lights[0].highlights && !lights[1].highlights);

    // Turned toward the thing, the beam reaches it too. A thing behind the spill's plane gets neither.
    portals[0].lightAxis = {-0.848f, 0, 0.53f};
    objectlights::light(scene, rooms, {}, portals, {}, 0.275f, roomAt, 1);
    CHECK(scene.lightSets.size() == 1 && scene.lightSets[0].lights.size() == 3 && scene.lightSets[0].lights[2].spot);
    if (scene.lightSets.size() == 1 && scene.lightSets[0].lights.size() == 3) {
        CHECK(std::abs(scene.lightSets[0].lights[2].coneOuter - 0.866025f) < 1e-5f);
    }
    portals[0].spillPoint = {1.9f, 1.5f, 1.5f};
    portals[0].lightAxis = {0, 0.848f, 0.53f};
    objectlights::light(scene, rooms, {}, portals, {}, 0.275f, roomAt, 1);
    CHECK(scene.lightSets.size() == 1 && scene.lightSets[0].lights.size() == 1);

    // A ceiling lamp in the room lights it as a point light. Its reach squared, 18.308, is what the
    // game gave the Smiths' ceiling lamps. A lamp in another room lights nothing here.
    objectlights::LampLight lamp;
    lamp.room = 4;
    lamp.position = {2.5f, 1.5f, 2.7f};
    lamp.color = {1.2f, 1.176f, 1.152f};
    lamp.falloff = 0.35f;
    auto elsewhere = lamp;
    elsewhere.room = 5;
    objectlights::light(scene, rooms, {}, portals, {lamp, elsewhere}, 0.275f, roomAt, 1);
    CHECK(scene.lightSets.size() == 1 && scene.lightSets[0].lights.size() == 2);
    if (scene.lightSets.size() == 1 && scene.lightSets[0].lights.size() == 2) {
        const auto& l = scene.lightSets[0].lights[1];
        CHECK(l.point && !l.spot && l.position == lamp.position && std::abs(l.range * l.range - 18.3083f) < 1e-3f);
    }

    // A Sim standing there gets the room's "sim:" lights with the same lamp, a thing its "object:" ones.
    roomlight::Lights sims = objects;
    sims.ambient = {0.66445f, 0.62695f, 0.57278f};
    rooms[4].groups[lotlighting::kSims] = sims;
    const auto lightsAt = objectlights::thingLights(rooms, {}, {}, {lamp}, 0.275f, roomAt);
    const auto simSets = lightsAt(scene.meshes[0], thing.transform, 0, LightGroup::Sims, nullptr);
    const auto thingSets = lightsAt(scene.meshes[0], thing.transform, 0, LightGroup::Props, nullptr);
    CHECK(simSets.size() == 1 && thingSets.size() == 1);
    if (simSets.size() == 1 && thingSets.size() == 1) {
        CHECK(simSets[0].ambient == sims.ambient && thingSets[0].ambient == objects.ambient);
        CHECK(simSets[0].lights.size() == 2 && simSets[0].lights[1].point);
    }
}

// Outdoors is room 0: a thing there picks from the daylight's lights and the lamps and windows
// lighting outdoors, never from a lamp in a room. A thing no outdoor lamp reaches keeps the daylight.
// A Sim outdoors also picks from the daylight's Sim-only lights.
void objectsOutdoorsGetTheOutdoorLampsAndWindows() {
    using namespace ts2::scene;
    Scene scene;
    Mesh mesh;
    mesh.primitives.resize(1);
    mesh.primitives[0].positions = {-0.25f, -0.25f, 0, 0.25f, 0.25f, 0.5f};
    scene.meshes.push_back(mesh);
    Instance near, far;
    near.part = far.part = Part::Object;
    near.mesh = far.mesh = 0;
    near.level = far.level = 1;
    near.transform = Transform::at(1.5f, 1.5f, 0, 0);
    far.transform = Transform::at(30.5f, 1.5f, 0, 0);
    scene.instances = {near, far};
    ObjectLighting outdoor;
    outdoor.ambient = {0.188f, 0.188f, 0.225f};
    outdoor.textureLight = {0.35f, 0.35f, 0.7f};
    outdoor.lights.resize(2);
    outdoor.lights[0].color = {0.158f, 0.158f, 0.465f};
    outdoor.lights[0].sun = true;
    outdoor.lights[1].color = {0.037f, 0.037f, 0.465f};
    outdoor.simLights.resize(1);
    outdoor.simLights[0].color = {0.2f, 0.2f, 0.3f};
    objectlights::LampLight post;  // a deck post lamp
    post.position = {2.5f, 1.5f, 1.2f};
    post.color = {1.5f, 1.47f, 1.44f};
    post.falloff = 0.4f;
    auto inside = post;
    inside.room = 4;
    const auto roomAt = [](int, float, float) { return std::int16_t(0); };
    objectlights::light(scene, {}, outdoor, {}, {post, inside}, 0.275f, roomAt, 1);
    CHECK(scene.lightSets.size() == 1 && scene.instances[0].lightSet == 0 && scene.instances[1].lightSet == -1);
    if (scene.lightSets.size() != 1) return;
    const auto& set = scene.lightSets[0];
    CHECK(set.ambient == outdoor.ambient && set.textureLight == outdoor.textureLight);
    CHECK(set.lights.size() == 3 && set.lights[0].sun && !set.lights[1].point);
    if (set.lights.size() == 3) CHECK(set.lights[2].point && set.lights[2].position == post.position);

    const auto lightsAt = objectlights::thingLights({}, outdoor, {}, {post, inside}, 0.275f, roomAt);
    const auto sim = lightsAt(scene.meshes[0], near.transform, 0, LightGroup::Sims, nullptr);
    CHECK(sim.size() == 1 && lightsAt(scene.meshes[0], far.transform, 0, LightGroup::Sims, nullptr).empty());
    if (sim.size() == 1) CHECK(sim[0].lights.size() == 4 && sim[0].simLights.empty() && sim[0].lights[3].point);
}

void cutsceneLampsLightOnlyTheirThings() {
    using namespace ts2::scene;
    Mesh mesh;
    mesh.primitives.resize(1);
    mesh.primitives[0].positions = {-0.25f, -0.25f, 0, 0.25f, 0.25f, 0.5f};
    const auto at = Transform::at(1.5f, 1.5f, 0, 0);
    const auto roomAt = [](int, float, float) { return std::int16_t(0); };
    objectlights::LampLight post;
    post.position = {2.5f, 1.5f, 1.2f};
    post.color = {1.5f, 1.47f, 1.44f};
    post.falloff = 0.4f;
    ObjectLighting outdoor;
    outdoor.ambient = {0.2f, 0.2f, 0.2f};
    const auto points = [&](const std::vector<objectlights::LampLight>& around, const std::vector<objectlights::LampLight>& own) {
        const auto lightsAt = objectlights::thingLights({}, outdoor, {}, around, 0.275f, roomAt);
        objectlights::SceneLamps more;
        more.lamps = own;
        more.corners.fill({1.5f, 1.5f, 0.2f});
        const auto sets = lightsAt(mesh, at, 0, LightGroup::Sims, &more);
        return sets.empty() ? std::size_t{0} : sets[0].lights.size();
    };
    const auto white = [](float strength) {
        objectlights::LampLight lamp;
        lamp.position = {1.5f, 1.5f, 6};
        lamp.color = {strength, strength, strength};
        lamp.falloff = 0;
        return lamp;
    };
    CHECK(points({}, {}) == 0 && points({}, {white(1)}) == 1 && points({post}, {white(1)}) == 2);
    CHECK(points({}, {white(0.15f)}) == 0 && points({}, {white(0.16f)}) == 1);
    auto elsewhere = white(1);
    elsewhere.room = 4;
    CHECK(points({}, {elsewhere}) == 0);
    CHECK(points({post}, std::vector<objectlights::LampLight>(12, white(1))) == 8);
    auto spot = white(1);
    spot.spot = true;
    spot.axis = {0, 0, 1};
    spot.coneAngle = 0.7f;
    CHECK(points({}, {spot}) == 1);
    spot.axis = {1, 0, 0};
    CHECK(points({}, {spot}) == 0);
}

void aCutscenesClipMovesAndDimsItsLights() {
    using namespace ts2::scene;
    CHECK(cutscenelights::setOf("point1a") == 1 && cutscenelights::setOf("spot2b") == 2 && cutscenelights::setOf("spot3a") == 4);
    CHECK(cutscenelights::setOf("a") == 0 && cutscenelights::setOf("lamp") == 0);
    auto rig = std::make_shared<Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"spot1a", 0, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"point2a", 0, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"point2b", 0, {0, 0, 0}, {0, 0, 0, 1}});
    cutscenelights::LightRig lights;
    lights.rig = rig;
    objectlights::LampLight white;
    white.color = {1, 1, 1};
    lights.lights = {{"spot1a", 1, 1, white}, {"point2a", 2, 2, white}, {"point2b", 3, 2, white}};

    using ts2::anim::ChannelKind;
    const auto channel = [](std::string name, ChannelKind kind, std::vector<float> values) {
        ts2::anim::Channel c;
        c.name = std::move(name);
        c.flags = static_cast<std::uint32_t>(values.size()) << 29 | 15u << 25 | static_cast<std::uint32_t>(kind) << 22 | 0x8000u;
        for (const float v : values) {
            c.components.push_back({{{0, v, 0, 0}}});
        }
        return c;
    };
    auto animation = std::make_shared<ts2::anim::Animation>();
    animation->channels = {channel("spot1a", ChannelKind::Rotation, {90, 0, 0}), channel("spot1a", ChannelKind::Translation, {1, 2, 3}),
                           channel("spot1a", ChannelKind::Rotation, {0, 0, 0})};
    animation->otherTargets.push_back({8, "spot1a", {channel("diffuseScale", ChannelKind::Scalar, {0.5f}), channel("diffuse", ChannelKind::Rotation, {0, 1, 0})}});
    animation->otherTargets.push_back({8, "point2a", {channel("diffuseScale", ChannelKind::Scalar, {2})}});
    const auto clip = bindAnimation(*rig, animation);
    const auto all = cutscenelights::shining(lights, clip, 0, Transform::at(10, 0, 0, 0), 4, 7);
    CHECK(all.size() == 2);
    if (all.size() == 2) {
        CHECK(all[0].room == 4 && all[0].color[0] == 0.5f && all[0].color[1] == 0.5f && all[0].color[2] == 0.5f);
        CHECK(std::abs(all[0].position[0] - 11) < 1e-4f && std::abs(all[0].position[1] - 2) < 1e-4f && std::abs(all[0].position[2] - 3) < 1e-4f);
        CHECK(std::abs(all[0].axis[0]) < 1e-4f && std::abs(all[0].axis[1] + 0.70711f) < 1e-4f && std::abs(all[0].axis[2] - 0.70711f) < 1e-4f);
        CHECK(all[1].color[0] == 2);
    }
    CHECK(cutscenelights::shining(lights, clip, 0, Transform{}, 4, 1).size() == 1 && cutscenelights::shining(lights, clip, 0, Transform{}, 4, 0).empty());
}

// A window's part whose node is in a room gets the room's door and window light with the floor light
// map's texel under the node (times 1.5) as ambient. The part outdoors keeps the daylight.
void doorAndWindowPartsInRoomsGetTheFloorLightUnderThem() {
    using namespace ts2::scene;
    Scene scene;
    Mesh mesh;
    mesh.primitives.resize(3);
    mesh.primitives[0].origin = {0.5f, 1.85f, 0.94f};  // outside the wall at y = 2
    mesh.primitives[1].origin = {0.5f, 2.15f, 0.94f};  // inside
    mesh.primitives[2].origin = {0.5f, 2.15f, 2.29f};  // inside, higher up: the same texel
    scene.meshes.push_back(mesh);
    Instance window;
    window.part = Part::Object;
    window.mesh = 0;
    window.level = 2;
    window.lightGroup = LightGroup::Portals;
    window.sunTest = SunTest::NodePosition;
    scene.instances = {window};
    Image floor{16, 32, std::vector<std::uint8_t>(16 * 32 * 4, 0)};
    const std::size_t texel = (static_cast<std::size_t>(17) * 16 + 4) * 4;  // floor(2.15 * 8), floor(0.5 * 8)
    floor.rgba[texel] = 95;
    floor.rgba[texel + 1] = 93;
    floor.rgba[texel + 2] = 90;
    scene.images = {Image{}, floor};
    scene.lightMaps.emplace();
    scene.lightMaps->floors = {0, 1};
    roomlight::Lights portals;
    portals.ambient = {0.17f, 0.16f, 0.15f};
    portals.lightMapMix = 1;
    portals.lightMapStrength = 3;
    portals.directionals.push_back({{0.044f, 0.042f, 0.039f}, {0, 1, -0.75f}});
    std::map<std::int16_t, lotlighting::Room> rooms;
    rooms[12].groups[lotlighting::kPortals] = portals;
    objectlights::light(scene, rooms, {}, {}, {}, 0.275f, [](int level, float, float y) { return std::int16_t(level == 1 && y > 2 ? 12 : 0); }, 1);
    const auto& parts = scene.instances[0].partLightSets;
    CHECK((parts == std::vector<int>{-1, 0, 0}) && scene.lightSets.size() == 1);
    if (scene.lightSets.empty()) return;
    const auto& set = scene.lightSets[0];
    CHECK(std::abs(set.ambient[0] - 95 * 1.5f / 255) < 1e-6f && std::abs(set.ambient[2] - 90 * 1.5f / 255) < 1e-6f);
    CHECK(set.lights.size() == 1 && set.lights[0].color == portals.directionals[0].color);

    const auto lightsAt = objectlights::openingLights(rooms, {}, {}, {}, 0.275f, [](int level, float, float y) { return std::int16_t(level == 1 && y > 2 ? 12 : 0); });
    const auto placed = lightsAt(scene, scene.instances[0], 1);
    CHECK(placed.size() == 3 && !placed[0] && placed[1] == set && placed[2] == set);

    // The lighting file can mix the room's own ambient in, or take that alone.
    const auto ambientWith = [&](float mix, float strength) {
        rooms[12].groups[lotlighting::kPortals]->lightMapMix = mix;
        rooms[12].groups[lotlighting::kPortals]->lightMapStrength = strength;
        objectlights::light(scene, rooms, {}, {}, {}, 0.275f, [](int level, float, float y) { return std::int16_t(level == 1 && y > 2 ? 12 : 0); }, 1);
        return scene.lightSets.empty() ? -1.0f : scene.lightSets[0].ambient[0];
    };
    CHECK(std::abs(ambientWith(0.5f, 2) - (95 * 0.5f / 255 + 0.085f)) < 1e-6f);
    CHECK(ambientWith(0, 3) == 0.17f);
}

void wallShadowGroupsGoByName() {
    using ts2::scene::isWallShadowGroup;
    CHECK(isWallShadowGroup("wallshadow") && isWallShadowGroup("NorthWallShadow") && isWallShadowGroup("southwallshadow") &&
          isWallShadowGroup("eastwallshadow") && isWallShadowGroup("westwallshadow"));
    CHECK(!isWallShadowGroup("groundshadow") && !isWallShadowGroup("curtainvalue_southwallshadow_alpha") &&
          !isWallShadowGroup("plantficus_leavesshadow_alpha") && !isWallShadowGroup("body"));
}

// A dresser's wall shadow shows with the walls up, when walls run all along it.
void wallShadowsShowAgainstWalls() {
    using namespace ts2::scene;
    LotWalls walls;
    walls.edges = {edgeKey(3, 5, 4, 5, 0), edgeKey(4, 5, 5, 5, 0), edgeKey(3, 5, 3, 6, 0)};
    Mesh dresser;
    auto& south = dresser.primitives.emplace_back();
    // Both groups share one list of vertices, as in the game's furniture.
    const std::vector<float> positions = {-0.9f, -0.4f, 0, 0.9f, -0.4f, 1, -0.95f, -0.35f, 0, -0.95f, 0.4f, 1};
    south.group = "southwallshadow";
    south.positions = positions;
    south.indices = {0, 1, 0, 99, 1, 0};  // one past the end, from a broken file
    auto& west = dresser.primitives.emplace_back();
    west.group = "westwallshadow";
    west.positions = positions;
    west.indices = {2, 3, 2};
    const auto at = [&](float x, float y, float turn, int level) { return wallShadowsAt(dresser, Transform::at(x, y, 0, turn), level, walls); };
    CHECK(at(4, 5.45f, 0, 0) == (objectshadow::kSouthWallShadow | objectshadow::kWestWallShadow));
    CHECK(at(4, 5.45f, 0, 1) == 0);      // another storey
    CHECK(at(5, 5.45f, 0, 0) == 0);      // a wall along half of it
    CHECK(at(4, 4.55f, 3.14159265f, 0) == objectshadow::kSouthWallShadow);  // turned round, on the wall's other side

    Scene scene;
    scene.instances.resize(1);
    scene.instances[0].part = Part::Object;
    scene.instances[0].object = 1;
    scene.instances[0].wallShadows = objectshadow::kSouthWallShadow;
    const auto shown = [&](WallView view, std::uint8_t group) {
        View v;
        v.walls = view;
        const auto flags = visibleInstances(scene, v).front();
        CHECK((flags & kShown) != 0);
        return wallShadowShown(group, flags);
    };
    CHECK(shown(WallView::Up, objectshadow::kSouthWallShadow) && !shown(WallView::Up, objectshadow::kEastWallShadow));
    CHECK(!shown(WallView::Cutaway, objectshadow::kSouthWallShadow) && shown(WallView::Cutaway, objectshadow::kPlainWallShadow));
    CHECK(!shown(WallView::Down, objectshadow::kPlainWallShadow));
}

// A floor grid of one room, every cell linked to its neighbours, lit only by its ambient.
ts2::scene::floorlight::Grid testFloor(int width, int height) {
    ts2::scene::floorlight::Grid g;
    g.width = width;
    g.height = height;
    g.insideAmbient = {0.05f, 0.05f, 0.05f};
    g.cells.resize(static_cast<std::size_t>(4 * width * height));
    g.tiles.assign(static_cast<std::size_t>(width * height), {true, 0});
    for (auto& cell : g.cells) {
        cell.halves[0].valid = true;
        cell.halves[0].room = 1;
        cell.halves[0].links = 0xFF;
    }
    return g;
}

void floorLightSpreadsAndFades() {
    using namespace ts2::scene::floorlight;
    ts2::scene::LightSource lamp;
    lamp.color = {1, 1, 1};
    lamp.room = 1;
    lamp.x1 = lamp.y1 = 0.5f;  // the first half tile only

    auto g = testFloor(1, 1);
    CHECK(light(g, {lamp}, nullptr));
    CHECK(std::abs(floorLight(g, 0, 0) - 1) < 1e-6f);
    CHECK(std::abs(floorLight(g, 1, 0) - (1 / 1.4f + 0.01f)) < 1e-6f);   // one step, falloff 1 x 0.4
    CHECK(std::abs(floorLight(g, 0, 1) - (1 / 1.4f + 0.01f)) < 1e-6f);
    CHECK(std::abs(floorLight(g, 1, 1) - (1 / 1.56f + 0.01f)) < 1e-6f);  // diagonal: 1.4 times the falloff

    // A wall between the first and second tile: no links across it.
    g = testFloor(2, 1);
    for (int y = 0; y < 2; ++y) {
        g.at(1, y)->halves[0].links &= static_cast<std::uint8_t>(~0xE0);  // directions 5, 6, 7 go right
        g.at(2, y)->halves[0].links &= static_cast<std::uint8_t>(~0x0E);  // 1, 2, 3 go left
    }
    CHECK(light(g, {lamp}, nullptr));
    CHECK(floorLight(g, 1, 0) > 0.5f);
    CHECK(floorLight(g, 2, 0) == 0.05f && floorLight(g, 3, 1) == 0.05f);

    // A lamp in another room lights nothing.
    g = testFloor(1, 1);
    ts2::scene::LightSource other = lamp;
    other.room = 2;
    CHECK(light(g, {other}, nullptr));
    CHECK(floorLight(g, 0, 0) == 0.05f);

    // From the level above: a floor between stops it, otherwise it loses half.
    ts2::scene::LightSource above = lamp;
    above.level = 1;
    g = testFloor(1, 1);
    CHECK(light(g, {above}, [](int, int, int) { return true; }));
    CHECK(floorLight(g, 0, 0) == 0.05f);
    CHECK(light(g, {above}, [](int, int, int) { return false; }));
    CHECK(std::abs(floorLight(g, 0, 0) - 0.5f) < 1e-6f);

    // A grid whose cells do not match its size is left alone.
    g = testFloor(1, 1);
    g.cells.pop_back();
    CHECK(light(g, {lamp}, nullptr));
    CHECK(floorLight(g, 0, 0) == 0);
}

// A spot lamp's beam lights only the floor it falls on, brightest straight under it, and isn't spread.
void floorLightFollowsASpotBeam() {
    using namespace ts2::scene::floorlight;
    ts2::scene::LightSource lamp;
    lamp.color = {1, 1, 1};
    lamp.room = 1;
    lamp.spot = true;
    // Two tiles above the middle of a 4 by 1 floor's first tile, aimed straight down, a 60 degree cone.
    lamp.beam.position = {0.5f, 0.5f, 2};
    lamp.beam.direction = {0, 0, -1};
    lamp.beam.coneInner = lamp.beam.coneOuter = std::cos(0.5236f);
    lamp.beam.falloff = 0.25f;
    auto g = testFloor(4, 1);
    CHECK(light(g, {lamp}, nullptr));
    // Under it: 0.05 ambient plus the light at 2.06 tiles, which fills its share of what is left up to full light (a half's centre is a quarter tile off).
    const float d2 = 2 * 0.25f * 0.25f + 4;
    CHECK(std::abs(floorLight(g, 0, 0) - (0.05f + 0.95f * (2 / std::sqrt(d2)) / (1 + 0.25f * d2))) < 1e-5f);
    // Four tiles along is far outside the cone: ambient only, as the beam isn't spread.
    CHECK(floorLight(g, 7, 0) == 0.05f);
    // Aimed up, the floor gets none of it.
    lamp.beam.direction = {0, 0, 1};
    g = testFloor(4, 1);
    CHECK(light(g, {lamp}, nullptr));
    CHECK(floorLight(g, 0, 0) == 0.05f);
    // Nor does a floor in another room.
    lamp.beam.direction = {0, 0, -1};
    lamp.room = 2;
    g = testFloor(4, 1);
    CHECK(light(g, {lamp}, nullptr));
    CHECK(floorLight(g, 0, 0) == 0.05f);
}

// One wall face two tiles long along x, looking toward -y, in room 1.
ts2::scene::walllight::Walls testWall() {
    ts2::scene::walllight::Walls w;
    ts2::scene::walllight::Run run;
    run.room = 1;
    for (int i = 0; i < 2; ++i) {
        ts2::scene::walllight::Segment s;
        s.x0 = static_cast<float>(i);
        s.x1 = static_cast<float>(i + 1);
        run.segments.push_back(s);
    }
    w.runs.push_back(run);
    return w;
}

// A level of plain floor for the grid builder, every tile floored and in room 1.
ts2::scene::lightgrid::LevelInput gridInput(int width, int height) {
    ts2::scene::lightgrid::LevelInput in;
    in.width = width;
    in.height = height;
    in.floor.assign(static_cast<std::size_t>(width * height), 1);
    in.walls.assign(static_cast<std::size_t>(width * height), 0);
    in.roomAt = [](float, float) { return std::int16_t{1}; };
    return in;
}

void lightGridIsBuiltAsTheGame() {
    using namespace ts2::scene;
    // Open floor: each half tile links to every neighbour inside the grid, nothing at the edge.
    auto g = lightgrid::build(gridInput(2, 1));
    CHECK(g.fits());
    CHECK(g.at(0, 0)->halves[0].links == 0x70);  // down, down-right, right
    CHECK(g.at(1, 0)->halves[0].links == 0x7C);
    CHECK(g.at(1, 1)->halves[0].links == 0xC7);
    CHECK(g.at(0, 0)->halves[0].valid && !g.at(0, 0)->halves[1].valid);
    CHECK(g.at(0, 0)->halves[0].room == 1 && !g.at(0, 0)->halves[0].outside);

    // A wall between the two tiles: nothing links across it, and lamp light stays on its side.
    auto in = gridInput(2, 1);
    in.walls[0] = lightgrid::kPlusX;
    in.walls[1] = lightgrid::kMinusX;
    g = lightgrid::build(in);
    for (int y = 0; y < 2; ++y) {
        CHECK((g.at(1, y)->halves[0].links & 0xE0) == 0);
        CHECK((g.at(2, y)->halves[0].links & 0x0E) == 0);
    }
    LightSource lamp;
    lamp.color = {1, 1, 1};
    lamp.room = 1;
    lamp.x1 = lamp.y1 = 0.5f;
    CHECK(floorlight::light(g, {lamp}, nullptr));
    CHECK(g.at(1, 0)->halves[0].light[0] > 0.5f);
    CHECK(g.at(2, 0)->halves[0].light[0] == 0);

    // A diagonal wall along x = y splits the tile: both halves of each quarter take part, each
    // with the room on its side, and nothing links across the wall.
    in = gridInput(1, 1);
    in.walls[0] = lightgrid::kDiagonalXEqualsY;
    in.roomAt = [](float x, float y) { return static_cast<std::int16_t>(y < x ? 2 : 0); };
    g = lightgrid::build(in);
    CHECK(g.tiles[0].diagonal == 2);
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const auto& c = *g.at(x, y);
            CHECK(c.halves[0].valid && c.halves[1].valid);
            CHECK(c.halves[0].room == 2 && !c.halves[0].outside);
            CHECK(c.halves[1].room == 0 && c.halves[1].outside);
        }
    }
    lamp.x0 = 0.5f;
    lamp.x1 = 1;
    lamp.y1 = 0.5f;
    lamp.room = 2;
    g = lightgrid::build(in);
    CHECK(floorlight::light(g, {lamp}, nullptr));
    CHECK(g.at(1, 0)->halves[0].light[0] > 0.5f);
    CHECK(g.at(0, 1)->halves[1].light[0] == 0);

    // Sizes that don't match or are out of range give an empty grid.
    in = gridInput(2, 2);
    in.floor.pop_back();
    CHECK(!lightgrid::build(in).fits());
    CHECK(!lightgrid::build(gridInput(0, 3)).fits());
    CHECK(!lightgrid::build(gridInput(257, 1)).fits());

    // From a lot: an upper tile counts as floor when it or the tile above has floor. Walls come
    // from the room wall graph, with fences and bad points left out.
    ts2::content::Lot lot;
    ts2::array3d::Array3D floors;
    floors.width = 3;
    floors.height = 1;
    floors.levels = 3;
    floors.elementSize = 8;
    floors.elements.assign(3 * 3 * 8, 0);
    floors.elements[(1 * 3 + 0) * 8] = 5;  // level 1, tile 0
    floors.elements[(2 * 3 + 1) * 8 + 6] = 5;  // level 2, tile 1, one quarter
    lot.grids[ts2::content::kFloorGridInstance] = floors;
    ts2::wallgraph::WallGraph graph;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    graph.points = {{1, 1, 0, 1}, {2, 1, 1, 1}, {3, 2, 0, 1}, {4, 2, 1, 1}, {5, nan, 0, 1}, {6, 0.5f, 1, 1}};
    graph.walls = {{1, 1, 0, 2, 0}, {2, 3, 0, 4, 0}, {3, 5, 0, 2, 0}, {4, 6, 0, 1, 0}};
    lot.roomGraph = graph;
    lot.wallCoverings = {{1, 1, 0, 0}, {2, 0x12345678, 0, 0}, {3, 1, 0, 0}, {4, 1, 0, 0}};
    const auto blocks = [](std::uint32_t covering) { return covering < 0x10000; };
    const auto walls = wallruns::wallsOf(lot, blocks);
    const auto ground = lightgrid::fromLot(lot, 0, walls);
    CHECK(ground.floor == std::vector<std::uint8_t>({1, 1, 1}));
    const auto upper = lightgrid::fromLot(lot, 1, walls);
    CHECK(upper.floor == std::vector<std::uint8_t>({1, 1, 0}));
    CHECK(upper.walls == std::vector<std::uint8_t>({lightgrid::kPlusX, lightgrid::kMinusX, 0}));
    CHECK(lightgrid::fromLot(lot, -1, walls).floor.empty());
}

void wallLightFadesAlongAndUp() {
    using namespace ts2::scene::walllight;
    const Pixel p = pack({0.25f, 0.5f, 1.0f});
    CHECK(p.r == 64 && p.g == 128 && p.b == 255 && p.a == 255);

    ts2::scene::LightSource lamp;
    lamp.color = {1, 1, 1};
    lamp.room = 1;
    lamp.x0 = lamp.x1 = 0.25f;
    lamp.y0 = lamp.y1 = -1;  // one tile in front of the first half

    auto w = testWall();
    std::set<int> changed;
    resetToAmbient(w);
    CHECK(lightFromSources(w, {lamp}, nullptr, changed));
    // 1 x (1 / 1.4)^2 at two half-tiles' distance. A step along fades by 1 / 1.4 in fixed point.
    const auto& s0 = w.runs[0].segments[0];
    CHECK(changed.count(0) == 1 && w.runs[0].lamplit);
    CHECK(s0.halves[0][2].r == 131 && s0.halves[0][0].r == 93);
    CHECK(s0.halves[1][2].r == 93 && s0.halves[1][5].r == 66);

    // Behind the face, or in another room: nothing.
    w = testWall();
    changed.clear();
    ts2::scene::LightSource behind = lamp;
    behind.y0 = behind.y1 = 1;
    ts2::scene::LightSource elsewhere = lamp;
    elsewhere.room = 2;
    resetToAmbient(w);
    CHECK(lightFromSources(w, {behind, elsewhere}, nullptr, changed));
    CHECK(changed.empty() && w.runs[0].segments[0].halves[0][2].r == 0);

    // A spot lamp one tile in front, aimed level at the wall: its beam lights the texels it falls on,
    // brightest where it hits squarely, and nothing when it is aimed away.
    w = testWall();
    changed.clear();
    resetToAmbient(w);
    ts2::scene::LightSource spot;
    spot.color = {1, 1, 1};
    spot.room = 1;
    spot.spot = true;
    spot.beam.position = {0.25f, -1, 1.25f};  // level with row 3, in front of the first half
    spot.beam.direction = {0, 1, 0};
    spot.beam.coneInner = spot.beam.coneOuter = std::cos(0.5f);
    spot.beam.falloff = 1;
    CHECK(lightFromSources(w, {spot}, nullptr, changed));
    CHECK(changed.count(0) == 1 && !w.runs[0].lamplit);
    CHECK(w.runs[0].segments[0].halves[0][3].r == 128);  // squarely at one tile: 1 / (1 + 1)
    CHECK(w.runs[0].segments[0].halves[0][3].r > w.runs[0].segments[0].halves[1][3].r);
    CHECK(w.runs[0].segments[1].halves[1][3].r == 0);  // outside the cone
    w = testWall();
    changed.clear();
    resetToAmbient(w);
    spot.beam.direction = {0, -1, 0};
    CHECK(lightFromSources(w, {spot}, nullptr, changed));
    CHECK(changed.empty() && w.runs[0].segments[0].halves[0][3].r == 0);

    // The floor in front lights a dark wall at half its share.
    w = testWall();
    changed.clear();
    resetToAmbient(w);
    lightFromFloor(w, [](float, float, int) { return std::array<float, 3>{0.5f, 0.5f, 0.5f}; }, changed);
    CHECK(changed.count(0) == 1 && w.runs[0].segments[1].halves[1][3].r == 32);  // 0.5 x 0.5 x 0.5

    // A wall linked to itself above (bad data) still finishes.
    w = testWall();
    w.runs[0].segments[0].up = {0, 0};
    changed.clear();
    resetToAmbient(w);
    CHECK(lightFromSources(w, {lamp}, nullptr, changed));
    CHECK(spread(w, changed));
    CHECK(w.runs[0].segments[1].halves[1][2].r > 0);
}

void roomLightMatchesTheGame() {
    using namespace ts2::scene::roomlight;
    // A room with no light gets the unlit colour on its sides and floor (the game's values for such a room).
    std::array<std::array<float, 3>, 6> samples{};
    addUnlitLight(samples, {0.45f, 0.425f, 0.4f}, 0.4f, false);
    CHECK(samples[0][0] == 0.45f && samples[4][2] == 0.4f && samples[5][0] == 0);
    // Without a threshold, only rooms no lamp or window lights get it, all of it.
    std::array<std::array<float, 3>, 6> lit{}, unlit{};
    addUnlitLight(lit, {0.45f, 0.425f, 0.4f}, 0, true);
    addUnlitLight(unlit, {0.45f, 0.425f, 0.4f}, 0, false);
    CHECK(lit[0][0] == 0 && unlit[0][0] == 0.45f);

    Settings object;
    object.overall = 0.5f;
    object.directionalBoost = 4;
    const auto l = lightsFor(samples, object);
    CHECK(l && l->directionals.size() == 2);
    CHECK(std::abs(l->ambient[0] - 0.444375f) < 1e-5f);
    CHECK(std::abs(l->directionals[0].color[0] - 0.3825f) < 1e-5f);  // (0.54 - 0.444375) x 4
    CHECK(l->directionals[0].direction == (std::array<float, 3>{1, 0, -0.75f}));
    CHECK(l->directionals[1].direction == (std::array<float, 3>{-1, 0, -0.75f}));
    CHECK(std::abs(average(samples)[0] - 0.375f) < 1e-6f);

    // Five directional lights, or three, and no ambient.
    std::array<std::array<float, 3>, 6> uneven{};
    const std::array<float, 6> levels{0.1f, 0.4f, 0.2f, 0.3f, 0.5f, 0.6f};
    for (std::size_t i = 0; i < 6; ++i) uneven[i] = {levels[i], levels[i], levels[i]};
    Settings other = object;
    other.type = 0;
    const auto five = lightsFor(uneven, other);
    CHECK(five && five->directionals.size() == 5 && five->ambient[0] == 0);
    CHECK(std::abs(five->directionals[0].color[0] - 0.1875f) < 1e-6f && five->directionals[0].direction[2] == 1);  // (1 + 0.5) x 0.25 x 0.5
    CHECK(std::abs(five->directionals[2].color[0] - 0.54f) < 1e-6f);                                               // (0.4 + 0.5) x 1.2 x 0.5
    CHECK(five->directionals[2].direction == (std::array<float, 3>{-1, 0, -0.75f}));
    other.type = 1;
    const auto three = lightsFor(uneven, other);
    CHECK(three && three->directionals.size() == 3 && three->ambient[0] == 0);
    CHECK(std::abs(three->directionals[0].color[0] - 0.1875f) < 1e-6f && std::abs(three->directionals[1].color[0] - 0.54f) < 1e-6f);
    CHECK(three->directionals[2].direction == (std::array<float, 3>{0, -1, -0.75f}));
    other.type = 9;
    CHECK(!lightsFor(uneven, other));

    // The cross bias scales the brighter direction across the strongest one, here -y (0.48 less the ambient).
    other.type = 4;
    other.crossBias = 0.5f;
    const auto biased = lightsFor(uneven, other);
    CHECK(biased && biased->directionals.size() == 2 && biased->directionals[0].direction[0] == -1);
    CHECK(biased->directionals[1].direction == (std::array<float, 3>{0, -1, -0.75f}) && std::abs(biased->directionals[1].color[0] - 2) < 1e-5f);
    // Two alike across it: the first takes some ambient.
    other.crossBias = 1;
    const auto even = lightsFor(samples, other);
    CHECK(even && std::abs(even->directionals[1].color[0] - 0.54f * 4) < 1e-5f);
    CHECK(even->directionals[1].direction == (std::array<float, 3>{0, 1, -0.75f}));

    // A window facing +x and a little +y feeds those two sides by how much it faces them.
    Samples s;
    s.addFacing(0.8f, 0.6f, {1, 1, 1});
    const auto a = s.averages();
    CHECK(a[kPlusX][0] == 1 && a[kPlusY][0] == 1 && a[kMinusX][0] == 0 && s.weight[kPlusX] == 0.8f);
}

void windowLightMatchesTheGame() {
    using namespace ts2::scene::windowlight;
    // The game's day state of a lot.
    Daylight day;
    day.sunColor = {0.97f, 0.94f, 0.83f};
    day.sunStrength = 2;
    day.sunDirection = {0.54091f, 0.43273f, 0.72122f};
    day.sky = {0.5f, 0.5f, 0.5f};
    day.insidePortals = {0.5f, 1.3f, 0.7f, 1};
    day.insidePortalSpills = {0.9f, 0.4f, 0.8f, 0.9f};

    // Two windows a tile apart on the same wall take 0.2 x (1 - 1/4) of each other's light.
    Portal w;
    w.otherRoom = 1;
    w.nx = -1;
    w.y1 = 1;
    w.size = 1.5f;
    w.tint = {1, 0.99362f, 0.772f};
    w.source.color = {1.25f, 1.25f, 1.25f};
    std::vector<Portal> pair{w, w};
    pair[1].y0 = 1;
    pair[1].y1 = 2;
    suppress(pair, {});
    CHECK(std::abs(pair[0].suppression - 0.85f) < 1e-6f && std::abs(pair[1].suppression - 0.85f) < 1e-6f);

    // Looking out from the outdoors into room 1, against the sun's x.
    const auto l = lightsFor(pair[0], true, day, {0, 0, 0});
    CHECK(l.spill && l.sources.size() == 2);
    const float sun = 0.54091f;  // how much the window faces the sun
    CHECK(std::abs(l.beam.color[0] - 1.94f * 0.5f * 0.85f * 1.5f * sun) < 1e-5f && l.beam.falloff == 1.3f);
    CHECK(std::abs(l.spill->color[2] - 0.5f * 0.772f * 0.9f * 0.85f * 1.5f) < 1e-5f && l.spill->falloff == 0.4f);
    CHECK(std::abs(l.sources[0].color[0] - 1.25f * 1.94f * 0.7f * sun) < 1e-5f);  // the sun beam on floors and walls
    CHECK(std::abs(l.sources[1].color[0] - 1.25f * 0.5f * 0.8f) < 1e-5f && std::abs(l.sources[1].falloff - 0.9f) < 1e-6f);

    // A door lets no sun beam through (doorOrArchDirectMultiplier 0).
    Portal door = pair[0];
    door.doorOrArch = true;
    const auto d = lightsFor(door, true, day, {0, 0, 0});
    CHECK(d.beam.color[0] == 0 && d.sources.size() == 1);

    // Without a skylight line the window takes the sky's light outside it, all of it and no spill.
    // Outside is +x here: the sun's weight is 2 x 0.54091, the sky line faces away, the rest is skylight.
    day.outdoorLights = {{day.sunColor, 2, day.sunDirection}, {{0.8f, 0.8f, 0.73f}, 0.5f, {-0.54091f, -0.43273f, 0.72122f}}};
    const float sunWeight = 2 * sun;
    const float outside = 0.97f * sunWeight + 0.5f * (1 - sunWeight);
    CHECK(std::abs(skyLight(day, {1, 0, 0})[0] - outside) < 1e-5f);
    day.skylight = false;
    const auto n = lightsFor(pair[0], true, day, {0, 0, 0});
    CHECK(!n.spill && std::abs(n.beam.color[0] - outside * 0.5f * 0.85f * 1.5f) < 1e-5f);
    CHECK(std::abs(n.roomColor[0] - outside * 0.85f) < 1e-5f);

    // Below full saturation the sun and skylight lean toward that same sky light.
    day.skylight = true;
    day.saturation = 0.5f;
    const auto h = lightsFor(pair[0], true, day, {0, 0, 0});
    const float share = (sun - 1) * 0.5f + 1;
    CHECK(std::abs(h.beam.color[0] - ((1.94f - outside) * 0.5f + outside) * 0.5f * 0.85f * 1.5f * share) < 1e-5f);
    CHECK(std::abs(h.spill->color[0] - ((0.5f - outside) * 0.5f + outside) * 0.9f * 0.85f * 1.5f) < 1e-5f);
}

void wallRunsAreLaidOutAsTheGame() {
    using namespace ts2::scene;
    // A room two tiles by one, the same on two levels.
    std::vector<wallruns::Wall> walls;
    for (int level = 0; level < 2; ++level) {
        walls.push_back({level, 0, 0, 2, 0});
        walls.push_back({level, 2, 0, 2, 1});
        walls.push_back({level, 2, 1, 0, 1});
        walls.push_back({level, 0, 1, 0, 0});
    }
    const auto roomAt = [](int, float x, float y) { return static_cast<std::int16_t>(x > 0 && x < 2 && y > 0 && y < 1 ? 1 : 0); };
    auto layout = wallruns::build(walls, roomAt, [](int, const wallruns::Key&) { return false; });
    CHECK(layout.complete);
    // Inside and outside of each level, one run per straight side.
    CHECK(layout.runs.size() == 16);
    int inside = 0, segments = 0, linked = 0;
    for (std::size_t r = 0; r < layout.runs.size(); ++r) {
        const auto& run = layout.runs[r];
        inside += run.room == 1;
        for (std::size_t s = 0; s < run.segments.size(); ++s) {
            ++segments;
            const auto& seg = run.segments[s];
            const auto& link = run.level == 0 ? seg.up : seg.down;
            CHECK((run.level == 0 ? seg.down : seg.up).run < 0);
            if (link.run >= 0) {
                ++linked;
                const auto& other = layout.keys[static_cast<std::size_t>(link.run)][static_cast<std::size_t>(link.segment)];
                auto same = layout.keys[r][s];
                same.level = other.level;
                CHECK(other == same && other.level != run.level);
            }
        }
    }
    CHECK(inside == 8 && segments == 24 && linked == 24);
    // The face along y = 0 looking into the room names tile (0, 0) from its -y side, and is walked
    // so that it looks to its right.
    bool found = false;
    for (std::size_t r = 0; r < layout.runs.size(); ++r) {
        for (std::size_t s = 0; s < layout.keys[r].size(); ++s) {
            if (layout.keys[r][s] == wallruns::Key{0, 0, 0, 1, 0}) {
                found = true;
                const auto& seg = layout.runs[r].segments[s];
                CHECK(seg.y0 == 0 && seg.y1 == 0 && seg.x1 < seg.x0 && layout.runs[r].room == 1);
            }
        }
    }
    CHECK(found);
    // Solid floor between the levels: no links.
    layout = wallruns::build(walls, roomAt, [](int, const wallruns::Key&) { return true; });
    for (const auto& run : layout.runs) {
        for (const auto& seg : run.segments) {
            CHECK(seg.up.run < 0 && seg.down.run < 0);
        }
    }

    // A lone diagonal wall: its two faces, one run each, naming the halves of the tile.
    layout = wallruns::build({{0, 0, 0, 1, 1}}, roomAt, nullptr);
    CHECK(layout.runs.size() == 2 && layout.runs[0].diagonal && layout.runs[1].diagonal);
    std::set<int> parts;
    for (const auto& keys : layout.keys) {
        CHECK(keys.size() == 1 && keys[0].side == 0x20);
        parts.insert(keys[0].part);
        CHECK(wallruns::quarters(keys[0]) == (keys[0].part == 1 ? 0xC : 3));
    }
    CHECK(parts == std::set<int>({1, 3}));

    // Bad walls are left out, and too many stop at the limit.
    layout = wallruns::build({{0, -1, 0, 1, 0}, {0, 0, 0, 0, 0}, {0, 0, 0, 2, 1}, {0, 0, 0, 100000, 0}, {1000, 0, 0, 1, 0}}, roomAt, nullptr);
    CHECK(layout.runs.empty());
    std::vector<wallruns::Wall> many;
    for (int y = 0; y < 200; ++y) {
        many.push_back({0, 0, y, 20, y});
    }
    layout = wallruns::build(many, roomAt, nullptr);
    std::size_t faces = 0;
    for (const auto& run : layout.runs) {
        faces += run.segments.size();
    }
    CHECK(!layout.complete && faces <= 4096);

    // The wall light a portal reads: its face's texel in the second half, fourth row, over 255.
    // Outdoors the outside ambient is taken off. Where no face is, it is black.
    layout = wallruns::build({{0, 0, 0, 1, 0}}, [](int, float, float y) { return static_cast<std::int16_t>(y > 0 ? 4 : 0); }, nullptr);
    CHECK(layout.runs.size() == 2);
    for (auto& run : layout.runs) {
        run.segments[0].halves[1][3] = {10, 20, 64, 255};
    }
    const std::size_t roomFace = layout.runs[0].room == 4 ? 0 : 1;
    const auto faceIn = layout.keys[roomFace][0], faceOut = layout.keys[1 - roomFace][0];
    const std::array<float, 3> white{1, 1, 1};
    auto in = wallruns::portalSample(layout.runs, layout, faceIn, true, white, 0.25f);
    CHECK(in[0] == static_cast<float>(64 * static_cast<double>(std::bit_cast<float>(0x3B808081u))) && in[2] == static_cast<float>(10 * static_cast<double>(std::bit_cast<float>(0x3B808081u))));
    auto out = wallruns::portalSample(layout.runs, layout, faceOut, true, white, 0.25f);
    CHECK(std::abs(out[0] - (64.0f / 255 - 0.25f)) < 1e-6f);
    CHECK(wallruns::portalSample(layout.runs, layout, faceOut, false, white, 0.25f) == in);
    auto missing = faceIn;
    missing.x = 40;
    CHECK((wallruns::portalSample(layout.runs, layout, missing, true, white, 0.25f) == std::array<float, 3>{0, 0, 0}));
}

void wallTexelsAndCornersAreFinishedAsTheGame() {
    using namespace ts2::scene;
    using walllight::Pixel;
    // A room two tiles by one on two levels: each loop's runs follow each other round it.
    std::vector<wallruns::Wall> walls;
    for (int level = 0; level < 2; ++level) {
        walls.push_back({level, 0, 0, 2, 0});
        walls.push_back({level, 2, 0, 2, 1});
        walls.push_back({level, 2, 1, 0, 1});
        walls.push_back({level, 0, 1, 0, 0});
    }
    const auto roomAt = [](int, float x, float y) { return static_cast<std::int16_t>(x > 0 && x < 2 && y > 0 && y < 1 ? 1 : 0); };
    auto layout = wallruns::build(walls, roomAt, [](int, const wallruns::Key&) { return false; });
    bool cycles = true;
    for (std::size_t r = 0; r < layout.runs.size(); ++r) {
        const auto& run = layout.runs[r];
        const auto& s = run.segments.front();
        cycles = cycles && run.next >= 0 && layout.runs[static_cast<std::size_t>(run.next)].previous == static_cast<int>(r) &&
                 run.angle == static_cast<float>(std::atan2(static_cast<double>(s.y1) - s.y0, static_cast<double>(s.x1) - s.x0));
    }
    CHECK(cycles);
    // Inside each room the loop turns right four times. The game misses the turn from -pi/2 to pi
    // (its angle test does not wrap), so three corners per level, none outside.
    std::vector<std::vector<lightcorners::Tile>> tiles;
    for (const auto& keys : layout.keys) {
        tiles.emplace_back();
        for (const auto& k : keys) tiles.back().push_back({k.x, k.y, k.level});
    }
    walllight::Walls lit;
    lit.runs = layout.runs;
    CHECK(lightcorners::corners(lit, tiles).size() == 6);
    for (auto& run : lit.runs) run.lamplit = true;
    CHECK(lightcorners::corners(lit, tiles).empty());  // both runs lamp-lit: no corner

    // Texels: each segment's halves with its neighbours' edges, the level above's bottom row on top.
    for (std::size_t r = 0; r < lit.runs.size(); ++r) {
        for (std::size_t s = 0; s < lit.runs[r].segments.size(); ++s) {
            for (std::size_t h = 0; h < 2; ++h) {
                for (std::size_t row = 0; row < 6; ++row) {
                    lit.runs[r].segments[s].halves[h][row] = {static_cast<std::uint8_t>(row), static_cast<std::uint8_t>(h), static_cast<std::uint8_t>(s),
                                                              static_cast<std::uint8_t>(r)};
                }
            }
        }
    }
    walllight::pad(lit);
    bool padded = true;
    int seen = 0;
    for (const auto& run : lit.runs) {
        if (run.level != 0 || run.segments.size() != 2 || run.segments[0].up.run < 0) continue;
        ++seen;
        const auto& first = run.segments[0];
        const auto& second = run.segments[1];
        const auto& aboveRun = lit.runs[static_cast<std::size_t>(first.up.run)];
        const auto at = static_cast<std::size_t>(first.up.segment);
        const auto& above = aboveRun.segments[at];
        const auto& corner = at > 0 ? aboveRun.segments[at - 1].halves[1][5] : above.halves[0][5];
        padded = padded && first.texels[1][3] == first.halves[0][2] && first.texels[3][3] == second.halves[0][2] &&
                 first.texels[0][3] == first.halves[0][2] &&            // no previous segment: its own edge
                 first.texels[1][0] == above.halves[0][5] &&            // the level above's bottom row
                 first.texels[1][7] == first.halves[0][5] &&            // nothing below: its own bottom row
                 first.texels[0][0] == corner;
    }
    CHECK(seen > 0 && padded);

    // A lamp-lit run turning a right angle into an unlit one: its last columns are pulled toward
    // the ambient (texel values from the game's walls on the Caliente lot).
    walllight::Walls corner;
    corner.insideAmbient = {0.00085f, 0.00075f, 0.00075f};
    corner.runs.resize(2);
    corner.runs[0].room = corner.runs[1].room = 4;
    corner.runs[0].lamplit = true;
    corner.runs[0].angle = std::bit_cast<float>(0x40490FDBu);  // pi
    corner.runs[1].angle = std::bit_cast<float>(0x3FC90FDBu);  // pi / 2
    corner.runs[0].next = 1;
    corner.runs[1].previous = 0;
    corner.runs[0].segments.resize(2);
    corner.runs[1].segments.resize(1);
    for (auto& s : corner.runs[0].segments) {
        for (auto& column : s.texels) column.fill({4, 4, 5, 255});
    }
    corner.runs[0].segments[1].texels[3].fill({3, 3, 4, 255});
    const auto untouched = corner.runs[1].segments[0].texels;
    lightcorners::blendWalls(corner);
    const auto& end = corner.runs[0].segments[1].texels;
    const auto& start = corner.runs[0].segments[0].texels;
    CHECK((end[3][3] == Pixel{1, 1, 1, 255}));  // 80%
    CHECK((end[1][3] == Pixel{3, 3, 4, 255}));  // 40%
    CHECK((start[3][3] == Pixel{3, 3, 4, 255}) && (start[2][3] == Pixel{4, 4, 5, 255}) && (end[0][3] == Pixel{4, 4, 5, 255}));
    CHECK(corner.runs[1].segments[0].texels == untouched);

    // Floor cells inside a corner are pulled toward the ambient, the nearest most. The game skips
    // the nearest seven cells without floor but blends the farther ones regardless.
    floorlight::Grid grid;
    grid.width = grid.height = 2;
    grid.cells.resize(16);
    grid.tiles.resize(4);
    for (auto& c : grid.cells) {
        for (auto& h : c.halves) {
            h.valid = true;
            h.light = {1, 1, 1};
        }
    }
    grid.at(3, 3)->halves[0].valid = false;  // nearest cell, no floor: left alone
    grid.at(0, 2)->halves[0].valid = false;  // eighth cell, no floor: blended anyway
    lightcorners::blendFloor(grid, {{1, 1, 0, 1, false}});
    const float w1 = std::bit_cast<float>(0x3F3DBDBEu), w7 = std::bit_cast<float>(0x3DA0A0A1u);
    CHECK(grid.at(3, 3)->halves[0].light[0] == 1);
    CHECK(grid.at(2, 3)->halves[0].light[0] == static_cast<float>(1.0 - w1));
    CHECK(grid.at(0, 2)->halves[0].light[0] == static_cast<float>(1.0 - w7));
    CHECK(grid.at(0, 0)->halves[0].light[0] == 1 && grid.at(2, 3)->halves[1].light[0] == 1);
    // A short run: two by two cells, both halves. Other levels and even directions are left alone.
    lightcorners::blendFloor(grid, {{1, 1, 0, 1, true}, {1, 1, 1, 1, false}, {1, 1, 0, 2, false}});
    CHECK(grid.at(2, 3)->halves[1].light[0] == static_cast<float>(1.0 - std::bit_cast<float>(0x3E909091u)));
    // Far-off or broken corners do nothing.
    const auto before = grid.cells;
    lightcorners::blendFloor(grid, {{std::numeric_limits<int>::max(), 0, 0, 1, false}, {-5, -5, 0, 3, false}});
    bool same = true;
    for (std::size_t i = 0; i < grid.cells.size(); ++i) same = same && grid.cells[i].halves[0].light == before[i].halves[0].light;
    CHECK(same);
}

void lampsGiveTheGamesRecords() {
    using namespace ts2::scene;
    // A ceiling lamp of macro Six in the day state: 1.5 x .7 and falloff 1 x .5, the game's values.
    ts2::content::Lighting::LightAttributes a;
    a.diffusionIntensity = 1.5f;
    a.diffusionColor = std::array<float, 3>{1, 0.86f, 0.75f};
    a.diffusionFloorScale = 0.65f;
    ts2::content::Lighting::Modifier inside{0.8f, 0.7f, 0.35f, 0.5f};
    const auto settings = lamplights::scaled(lamplights::settingsFor(&a), inside, 1);
    CHECK(settings.intensity == 1.05f && settings.falloff == 0.5f && settings.interFloorFalloff == 0.5f);
    CHECK(lamplights::settingsFor(nullptr).intensity == 0);

    lamplights::LotQueries lot;
    lot.highestLevel = 1;
    lot.floorHeight = [](int level, float, float) { return 3.0f * static_cast<float>(level); };
    lot.tileOnLot = [](int x, int y, int level) { return x >= 0 && y >= 0 && x < 20 && y < 20 && level >= 0 && level <= 1; };
    float roomX = -1, roomY = -1;
    lot.roomAt = [&](float x, float y, int level) {
        roomX = x;
        roomY = y;
        return static_cast<std::int16_t>(level + 2);
    };
    // Hanging from the ceiling of level 1, facing +x: its -z points down, so its +y gives the facing.
    lamplights::Placement p;
    p.position = {8.5f, 8.5f, 5.7f};
    p.rotation = {0, 0, -0.70710678f, 0.70710678f};
    const auto s = lamplights::sourceFor(settings, p, lot);
    CHECK(s.has_value());
    if (s) {
        CHECK(s->level == 1 && s->room == 3);
        CHECK(std::abs(s->angle) < 1e-6f);
        CHECK(s->x0 == 8 && s->y0 == 8 && s->x1 == 9 && s->y1 == 9);
        CHECK(std::abs(s->color[0] - 1.05f) < 1e-6f && s->floorIntensity == 0.65f && !s->directional);
        CHECK(roomX == 8.5f && roomY == 8.5f);
    }
    // A window-style light (its area wholly ahead) takes its room in front of it.
    auto ahead = settings;
    ahead.min = {0, 0.2f};
    ahead.max = {0, 2};
    const auto w = lamplights::sourceFor(ahead, p, lot);
    CHECK(w.has_value() && std::abs(roomX - 8.7f) < 1e-5f && std::abs(roomY - 8.5f) < 1e-5f);
    if (w) {
        CHECK(std::abs(w->x0 - 8.7f) < 1e-5f && std::abs(w->x1 - 10.5f) < 1e-5f && w->y0 == 8.5f && w->y1 == 8.5f);
    }
    // No colour, off the lot or nonsense positions: no record.
    auto dark = settings;
    dark.intensity = 0;
    CHECK(!lamplights::sourceFor(dark, p, lot));
    auto off = p;
    off.position = {-3, 4, 1};
    CHECK(!lamplights::sourceFor(settings, off, lot));
    off.position = {std::numeric_limits<float>::quiet_NaN(), 4, 1};
    CHECK(!lamplights::sourceFor(settings, off, lot));
    off.position = {1e30f, 4, 1};
    CHECK(!lamplights::sourceFor(settings, off, lot));

    // The game's turn for each saved facing, to the bit (its sign form included).
    const std::uint32_t turns[8][2] = {{0x3F3504F3, 0x3F3504F3}, {0x3EC3EF16, 0x3F6C835E}, {0, 0x3F800000}, {0x3EC3EF13, 0xBF6C835F},
                                       {0x3F3504F2, 0xBF3504F4}, {0x3F6C835E, 0xBEC3EF18}, {0x3F800000, 0xB33BBD2E}, {0x3F6C835E, 0x3EC3EF15}};
    for (int d = 0; d < 8; ++d) {
        const auto q = lamplights::facingRotation(d);
        CHECK(std::bit_cast<std::uint32_t>(q[2]) == turns[d][0] && std::bit_cast<std::uint32_t>(q[3]) == turns[d][1]);
        CHECK(q[0] == 0 && q[1] == 0);
    }

    // A model's light nodes, placed through the nodes above them, then where the object stands.
    ts2::scenegraph::ResourceNode model;
    model.nodes.resize(3);
    model.nodes[0].kind = ts2::scenegraph::SceneNode::Kind::Root;
    model.nodes[0].children = {1};
    model.nodes[1].kind = ts2::scenegraph::SceneNode::Kind::Transform;
    model.nodes[1].translation = {0, 0, 2};
    model.nodes[1].children = {2, 1, 7};  // itself again and a missing node are ignored
    model.nodes[2].kind = ts2::scenegraph::SceneNode::Kind::LightRef;
    model.nodes[2].name = "lamp_light";
    model.nodes[2].translation = {0, 0.5f, 0};
    const auto lights = lamplights::lightNodes(model, {{3, 4, 0}, lamplights::facingRotation(0)});  // turned a quarter
    CHECK(lights.size() == 1 && lights[0].name == "lamp_light");
    if (!lights.empty()) {
        const auto& at = lights[0].place;
        CHECK(std::abs(at.position[0] - 2.5f) < 1e-5f && std::abs(at.position[1] - 4) < 1e-5f && std::abs(at.position[2] - 2) < 1e-6f);
    }
}

void portalsAreBuiltAsTheGame() {
    using namespace ts2::scene;
    // A wall along x = 2 on the ground floor, with room 1 west of it and room 2 east.
    portalrecords::LotQueries lot;
    lot.lamps.highestLevel = 1;
    lot.lamps.floorHeight = [](int level, float, float) { return 3.0f * static_cast<float>(level); };
    lot.lamps.tileOnLot = [](int x, int y, int level) { return x >= 0 && y >= 0 && x < 8 && y < 8 && level >= 0 && level <= 1; };
    lot.lamps.roomAt = [](float x, float, int) { return static_cast<std::int16_t>(x < 2 ? 1 : 2); };
    lot.inLot = [](float x, float y) { return x >= 0 && y >= 0 && x < 8 && y < 8; };
    lot.wallAt = [](const portalrecords::Edge& e) { return e.x0 == 2 && e.x1 == 2 && e.level == 0; };
    lot.roomInFront = [](const portalrecords::Edge& e) { return static_cast<std::int16_t>(e.y1 > e.y0 ? 2 : 1); };  // normal (dy, -dx)
    lot.roomLit = [](std::int16_t) { return true; };

    // A window light just west of the wall shining east (its -z turned to +x), and one further
    // along the wall, three tiles on.
    portalrecords::PortalObject window;
    window.edge = {2, 0, 0, 2, 1};
    portalrecords::PortalLight light;
    light.place.position = {1.9f, 0.5f, 1.5f};
    light.place.rotation = {0, -0.70710678f, 0, 0.70710678f};
    light.hasLight = true;
    light.intensity = 1.5f;
    light.color = {1, 0.99362f, 0.772f};
    light.falloffRate = 1;
    light.settings.intensity = 1.25f;
    light.settings.min = {0, 0.2f};
    light.settings.max = {0, 2};
    window.lights.push_back(light);
    light.place.position[1] = 3.5f;
    window.lights.push_back(light);
    const auto built = portalrecords::build(window, lot, 0.1f);
    CHECK(built.size() == 2);
    if (built.size() == 2) {
        const auto& b = built[0];
        CHECK(b.room == 1 && b.portal.otherRoom == 2);
        CHECK(b.portal.nx == 1 && b.portal.ny == 0);
        CHECK(b.portal.x0 == 2 && b.portal.x1 == 2 && b.portal.y1 - b.portal.y0 == -1);  // walked with its normal into room 1
        CHECK(b.portal.height == 0 && b.portal.size == 1.5f && b.portal.tint[2] == 0.772f && b.portal.reach == 1);
        CHECK(std::abs(b.spillPoint[0] - 2.1f) < 1e-6f && b.spillPoint[1] == 0.5f && b.spillPoint[2] == 1.5f);
        CHECK(std::abs(b.portal.source.color[0] - 1.25f) < 1e-6f && std::abs(b.portal.source.x0 - 2.1f) < 1e-5f);
        // The second light is moved onto its own tile of the wall.
        CHECK(std::min(built[1].portal.y0, built[1].portal.y1) == 3 && built[1].spillPoint[1] == 3.5f);
    }

    // No light resource: no size, a white tint. A light facing along the wall: no portal.
    window.lights.resize(1);
    window.lights[0].hasLight = false;
    auto plain = portalrecords::build(window, lot, 0.1f);
    CHECK(plain.size() == 1 && plain[0].portal.size == 0 && plain[0].portal.tint[2] == 1);
    window.lights[0].place.rotation = {0.70710678f, 0, 0, 0.70710678f};  // -z turned to +y
    CHECK(portalrecords::build(window, lot, 0.1f).empty());

    // Rooms not lit to 100, no wall at the light's tile, or broken positions: nothing.
    window.lights[0].place.rotation = {0, -0.70710678f, 0, 0.70710678f};
    lot.roomLit = [](std::int16_t room) { return room != 2; };
    CHECK(portalrecords::build(window, lot, 0.1f).empty());
    lot.roomLit = nullptr;
    window.lights[0].place.position = {1.9f, 0.5f, -1};
    CHECK(portalrecords::build(window, lot, 0.1f).empty());
    window.lights[0].place.position = {std::numeric_limits<float>::quiet_NaN(), 0.5f, 1.5f};
    CHECK(portalrecords::build(window, lot, 0.1f).empty());
    window.lights[0].place.position = {1.9f, 1e30f, 1.5f};
    CHECK(portalrecords::build(window, lot, 0.1f).empty());
    lot.wallAt = [](const portalrecords::Edge&) { return false; };
    window.lights[0].place.position = {1.9f, 0.5f, 1.5f};
    CHECK(portalrecords::build(window, lot, 0.1f).empty());
}

void lotLightingIsWorkedOutAsTheGame() {
    using namespace ts2::scene;
    // Settings: inside ambients, colour and thresholds from the state, outside ones always from the
    // global settings. Room settings by group, else the plain name. The last unlit room line wins.
    const auto lighting = ts2::content::readLightingText(
        "set outsideFloorAmbient 0.25\n"
        "set outsideDiffusionAmbientColor (1, 0.5, 1)\n"
        "set insideFloorAmbient 0.5\n"
        "set roomOverallStrength 0.4\n"
        "set object:roomOverallStrength 0.5\n"
        "set portalSuppressionRadius 3\n"
        "lightingState day\n"
        "  skylight (1,1,1) 0.5\n"
        "  light sun (1.5, 1.2, 2) (1, .94, .875) 2\n"
        "  light fill2 (0, 0, 3) (.5, .25, 1) 0.75\n"
        "  control -edith true\n"
        "  diffParam insideFloorAmbient 0.001\n"
        "  diffParam outsideFloorAmbient 0.9\n"
        "  diffParam insideAmbientColor (.85, .75, .75)\n"
        "  diffParam floorThreshold .3\n"
        "  unlitRoomColor (.3, .3, .3) -threshold .3\n"
        "  unlitRoomColor (.45, .425, .4) -threshold .4\n"
        "  modifiers insidePortals 0.5 .7 1.3 1\n"
        "end\n");
    CHECK(!lotlighting::settingsFor(lighting, "night"));
    // Scripts set how strongly lamps shine only where the state says so.
    CHECK(lighting.states.at("day").scriptsSetLamps);
    CHECK(!ts2::content::readLightingText("lightingState CAS\n  control -debugPortals true -edith false\nend\n").states.at("CAS").scriptsSetLamps);
    CHECK(!ts2::content::readLightingText("lightingState CAS\nend\n").states.at("CAS").scriptsSetLamps);
    const auto s = lotlighting::settingsFor(lighting, "day");
    CHECK(s.has_value());
    if (!s) return;
    // The fill2 line lights the ground and windows as the sun, sky and fill1 do.
    CHECK(s->outdoor.lights.size() == 2 && s->outdoor.lights[1].color[1] == 0.25f && s->outdoor.lights[1].strength == 0.75f);
    CHECK(s->day.outdoorLights.size() == 2 && s->day.outdoorLights[1].direction[2] == 1);
    CHECK(s->insideFloorAmbient == 0.001f && s->outsideFloorAmbient == 0.25f && s->outsideColor[1] == 0.5f);
    CHECK(s->insideColor[0] == 0.85f && s->floorThreshold == 0.3f && s->wallThreshold == 0.4f);
    CHECK(s->day.skylight && s->day.sky[0] == 0.5f && std::abs(s->day.sunDirection[2] - 2 / std::sqrt(1.5f * 1.5f + 1.2f * 1.2f + 4)) < 1e-6f);
    CHECK(s->day.insidePortals.practical == 0.5f && s->day.insidePortals.diffusion == 0.7f && s->day.insidePortals.practicalFalloff == 1.3f);
    CHECK(s->groups[lotlighting::kObjects].overall == 0.5f && s->groups[lotlighting::kSims].overall == 0.4f);
    CHECK(s->unlit.color[0] == 0.45f && s->unlit.threshold == 0.4f && s->suppression.radius == 3);

    // A lot two tiles wide, floored, with a lamp over the first tile in room 1. Room 2 has no tiles.
    ts2::content::Lot lot;
    ts2::array3d::Array3D floors;
    floors.width = 2;
    floors.height = 1;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.assign(2 * 8, 0);
    for (std::size_t q = 0; q < 8; ++q) floors.elements[q * 2] = 1;
    lot.grids[ts2::content::kFloorGridInstance] = floors;
    lot.floorPatterns[1] = {"abc", 1};
    lot.roomGraph = ts2::wallgraph::WallGraph{};
    lotlighting::Inputs in;
    in.lot = &lot;
    LightSource lamp;
    lamp.color = {1, 1, 1};
    lamp.room = 1;
    lamp.x0 = 0;
    lamp.y0 = 0;
    lamp.x1 = 1;
    lamp.y1 = 1;
    lamp.floorIntensity = 0.65f;
    in.lamps = {lamp};
    in.roomAt = [](int, float, float) { return std::int16_t{1}; };
    in.quarterRoom = [](int, int, int, int) { return std::int16_t{1}; };
    in.covering = [](bool, const std::string&) { return std::optional<roomsamples::Color>(roomsamples::Color{1, 1, 1}); };
    in.roomCount = 3;
    const auto r = lotlighting::compute(in, *s);
    CHECK(r.complete && r.floors.size() == 1 && r.rooms.size() == 2);
    if (r.floors.size() == 1) {
        const auto& g = r.floors[0];
        CHECK(g.at(0, 0) && g.at(3, 0) && g.at(0, 0)->halves[0].light[0] > g.at(3, 0)->halves[0].light[0]);  // brighter under the lamp
        CHECK(g.at(3, 0) && g.at(3, 0)->halves[0].light[0] > s->insideFloorAmbient * s->insideColor[0]);    // and it spread
    }
    if (r.rooms.count(1) && r.rooms.count(2)) {
        CHECK(r.rooms.at(1).groups[lotlighting::kObjects].has_value());
        // Nothing reaches room 2: the whole unlit room light on its sides and floor, none from above.
        const auto& two = r.rooms.at(2).samples;
        CHECK(two[roomlight::kPlusX] == s->unlit.color && two[roomlight::kFromFloor] == s->unlit.color);
        CHECK((two[roomlight::kFromCeiling] == std::array<float, 3>{0, 0, 0}));
    }
    // Filling a scene's light maps: the floor image gets the texels (the lamp's tile brighter), a
    // map of the wrong size and a missing wall image are left alone.
    Scene scene;
    scene.images.resize(2);
    for (auto& image : scene.images) {
        image.width = 16;
        image.height = 8;
        image.rgba.assign(16 * 8 * 4, 128);
    }
    scene.images[1].width = 8;
    scene.lightMaps.emplace();
    scene.lightMaps->floors = {0, 1};
    lotlightmaps::fill(scene, r, *s);
    const auto& floorMap = scene.images[0].rgba;
    CHECK(floorMap[(3 * 16 + 3) * 4] > floorMap[(3 * 16 + 12) * 4] && floorMap[3] == 255 && scene.images[1].rgba[0] == 128);
    lotlightmaps::fill(scene, lotlighting::Result{}, *s);  // nothing worked out: nothing changes
    CHECK(scene.images[0].rgba == floorMap);
    {
        Scene attic;
        attic.images.resize(1);
        attic.images[0].width = 16;
        attic.images[0].height = 32;
        attic.images[0].rgba.assign(16 * 32 * 4, 0);
        attic.lightMaps.emplace();
        attic.lightMaps->walls = 0;
        const std::array<int, 5> inside{0, 0, 0, 1, 0}, outside{0, 1, 0, 0, 0};
        attic.lightMaps->wallRects = {{inside, {0, 0, 8, 32}}, {outside, {8, 0, 16, 32}}};
        attic.lightMaps->atticFaces = {{inside, 4}, {outside, 4}};
        lotlighting::Result lit;
        for (const bool in1 : {true, false}) {
            walllight::Run run;
            run.room = in1 ? 1 : 0;
            walllight::Segment seg;
            seg.x0 = in1 ? 0.0f : 1.0f;
            seg.x1 = in1 ? 1.0f : 0.0f;
            for (auto& c : seg.texels) c.fill({128, 128, 128, 255});
            run.segments.push_back(seg);
            lit.walls.runs.push_back(run);
        }
        lotlighting::Settings plain = *s;
        plain.outdoor = {};
        plain.outdoor.skylight = {0.25f, 0.25f, 0.25f};
        const auto sky = lightmaptexels::outdoorAdd(plain.outdoor, {0, -1, 0}).r;
        lotlightmaps::fill(attic, lit, plain);
        const auto red = [&](int x, int row) { return attic.images[0].rgba[static_cast<std::size_t>(((31 - row) * 16 + x) * 4)]; };
        CHECK(sky > 0 && red(3, 0) == 64 && red(3, 23) == 64 && red(3, 24) == sky && red(3, 31) == sky);
        CHECK(red(11, 0) == 64 + sky && red(11, 24) < 64 + sky && red(11, 31) > sky);
    }

    // The lamps' light on the ground around the lot: a lamp outdoors lights the skirt beside the lot
    // more than 16 tiles out, and the skirt ground (not the sea) reads it from the lot's place.
    {
        CHECK(lotlighting::aroundMargin(2, 1) == 16 && lotlighting::aroundMargin(250, 10) == 3 && lotlighting::aroundMargin(300, 1) == 0);
        lotlighting::Inputs outdoors = in;
        LightSource porch = lamp;
        porch.room = 0;
        outdoors.lamps = {porch};
        outdoors.roomAt = [](int, float, float) { return std::int16_t{0}; };
        outdoors.quarterRoom = [](int, int, int, int) { return std::int16_t{0}; };
        const auto lit = lotlighting::compute(outdoors, *s);
        Scene around;
        around.images.resize(1);
        around.images[0].width = 16;
        around.images[0].height = 8;
        around.images[0].rgba.assign(16 * 8 * 4, 128);
        around.lightMaps.emplace();
        around.lightMaps->floors = {0};
        lotlightmaps::addSkirtLamps(around);
        CHECK(around.lightMaps->skirtLamps == 1 && around.lightMaps->skirtMargin == 16);
        CHECK(around.images.size() == 2 && around.images[1].width == 272 && around.images[1].height == 264);
        lotlightmaps::fill(around, lit, *s);
        const auto& lamps = around.images[1];
        const auto red = [&](std::size_t x, std::size_t y) { return lamps.rgba[(y * lamps.width + x) * 4]; };
        CHECK(red(124, 132) > red(0, 132) && red(124, 132) > 0);  // half a tile left of the lot, then the far edge
        // Just past the lot's far edge the skirt starts from the lot's own light there, held flat to its edge.
        const auto lotMap = lightmaptexels::floorTexels(lit.floors[0], {0, 0, 0, 255});
        const auto unlitMap = lightmaptexels::floorTexels(lit.aroundUnlit, {0, 0, 0, 255});
        const int edgeShare = lotMap.at(15, 4)->r - unlitMap.at(128 + 15, 132)->r;
        CHECK(edgeShare > 0 && red(143, 132) == edgeShare && std::abs(red(144, 132) - edgeShare) <= edgeShare / 4);
        // A shadow reaching the image's edge stops a texel short of it.
        lotshadow::Grid shaded;
        shaded.width = 272;
        shaded.height = 264;
        shaded.ground.assign(std::size_t{272} * 264, 0.0f);
        shaded.shadow.assign(std::size_t{272} * 264, 10.0f);
        lotlightmaps::Sunlight sunlight;
        sunlight.around = &shaded;
        sunlight.zone = 1;
        const Image& picture = around.images[1];
        lotlightmaps::fill(around, lit, *s, &sunlight);
        const auto sun = [&](std::size_t x, std::size_t y) { return picture.rgba[(y * picture.width + x) * 4 + 3]; };
        CHECK(sun(1, 1) == 0 && sun(270, 262) == 0);
        CHECK(sun(0, 132) == 255 && sun(271, 132) == 255 && sun(136, 0) == 255 && sun(136, 263) == 255);
        Instance skirt;
        skirt.part = Part::Skirt;
        around.instances.push_back(skirt);
        skirt.name = "lot skirt sea";
        around.instances.push_back(skirt);
        lotlightmaps::linkSkirtLamps(around, Transform::at(100, 0, 0, 0));
        const auto& linked = around.instances[0];
        CHECK(linked.lightMap == 1 && linked.skirtLampGain == 1.8f && around.instances[1].lightMap == -1);
        // The lot's corner, at (100, 0) in the scene, is the margin into the image.
        const float u = linked.skirtLampMap[0][0] * 100 + linked.skirtLampMap[0][3];
        const float v = linked.skirtLampMap[1][3];
        CHECK(std::abs(u - 16.0f / 34) < 1e-5f && std::abs(v - 16.0f / 33) < 1e-5f);
    }

    // No lot, or no floors: nothing.
    CHECK(lotlighting::compute(lotlighting::Inputs{}, *s).floors.empty());
    ts2::content::Lot bare;
    in.lot = &bare;
    CHECK(lotlighting::compute(in, *s).rooms.empty());
}

void lotLightingStateFollowsTheClock() {
    using ts2::content::lotLightingState;
    // As shipped: morning and evening off, so 6 am is night and 6 pm day.
    const auto shipped = ts2::content::readLightingText(
        "setb morningEvening false\n"
        "lightingState day\nend\nlightingState night\nend\nlightingState nightNoPortals : night\nend\n"
        "lightingState morning\nend\nlightingState evening\nend\nlightingState Winter\nend\n"
        "lightingState overcast\nend\nlightingState vacationNight\nend\n");
    CHECK(lotLightingState(shipped, 0) == "day");
    CHECK(lotLightingState(shipped, 1) == "day");
    CHECK(lotLightingState(shipped, 2) == "night");
    CHECK(lotLightingState(shipped, 3) == "night");
    // Medium lighting takes the NoPortals state where there is one.
    ts2::content::LightingConditions medium;
    medium.portalLighting = false;
    CHECK(lotLightingState(shipped, 2, medium) == "nightNoPortals");
    CHECK(lotLightingState(shipped, 0, medium) == "day");
    // Seasons: the season or overcast by day (any case), "day" for a season with no state. Nights
    // don't change.
    ts2::content::LightingConditions winter;
    winter.season = 3;
    CHECK(lotLightingState(shipped, 0, winter) == "Winter");
    CHECK(lotLightingState(shipped, 2, winter) == "night");
    winter.overcast = true;
    CHECK(lotLightingState(shipped, 0, winter) == "overcast");
    ts2::content::LightingConditions spring;
    spring.season = 0;
    CHECK(lotLightingState(shipped, 0, spring) == "day");
    ts2::content::LightingConditions away;
    away.neighborhoodType = 7;
    CHECK(lotLightingState(shipped, 2, away) == "vacationNight");
    CHECK(lotLightingState(shipped, 0, away) == "day");
    // The same from a weather record: an overcast sky is sky clarity 1, and a vacation
    // neighborhood's night stays its own under Seasons.
    ts2::weather::Weather weather;
    weather.values[ts2::weather::Weather::kSeason] = 3;
    CHECK(lotLightingState(shipped, 0, ts2::content::lightingConditions(weather, true, 1)) == "Winter");
    CHECK(lotLightingState(shipped, 0, ts2::content::lightingConditions(weather, false, 1)) == "day");
    weather.values[ts2::weather::Weather::kSkyClarity] = 1;
    CHECK(lotLightingState(shipped, 0, ts2::content::lightingConditions(weather, true, 1)) == "overcast");
    CHECK(lotLightingState(shipped, 2, ts2::content::lightingConditions(weather, true, 5)) == "vacationNight");
    CHECK(lotLightingState(shipped, 2, ts2::content::lightingConditions(weather, true, 4)) == "night");
    // The light fades into a state over its "transitionTimes", 2 seconds when it has none.
    const auto fades = ts2::content::readLightingText("lightingState day\ntransitionTimes 3 100\nend\nlightingState night\nend\n");
    CHECK(ts2::content::fadeInSeconds(*ts2::content::findState(fades, "day")) == 3.0);
    CHECK(ts2::content::fadeInSeconds(*ts2::content::findState(fades, "night")) == 2.0);
    // Morning and evening are on when no file sets them.
    const auto both = ts2::content::readLightingText("lightingState day\nend\nlightingState morning\nend\nlightingState evening\nend\n");
    CHECK(lotLightingState(both, 3) == "morning");
    CHECK(lotLightingState(both, 1) == "evening");
    CHECK(lotLightingState(both, 2).empty());
    CHECK(lotLightingState(ts2::content::readLightingText(""), 0).empty());
    // The sky follows the state's part of the day.
    using ts2::content::StateTime;
    CHECK(ts2::content::stateTime("night") == StateTime::Night && ts2::content::stateTime("nightNoPortals") == StateTime::Night);
    const std::string nights = "lightingState night\nenvironment (0.5, 0.5, 1) 0.7\nend\nlightingState vacationNight\nenvironment ";
    CHECK((ts2::content::readLightingText(nights + "(1, 1, 1) .8\nend\n").states.at("vacationNight").environment ==
          std::array<float, 3>{0.5f * 0.7f, 0.5f * 0.7f, 0.7f}));
    CHECK((ts2::content::readLightingText(nights + "(1, 1, 1) .6\nend\n").states.at("vacationNight").environment ==
          std::array<float, 3>{0.6f, 0.6f, 0.6f}));
    CHECK(ts2::content::stateTime("vacationNight") == StateTime::Night && ts2::content::stateTime("NeighborhoodNight") == StateTime::Night);
    CHECK(ts2::content::stateTime("Winter") == StateTime::Day && ts2::content::stateTime("NoPortals") == StateTime::Day);
    CHECK(ts2::content::stateTime("evening") == StateTime::Evening);
    CHECK(ts2::content::lotSkybox(StateTime::Night) == "skymap-generic-night-envcube");
    CHECK(ts2::content::lotSkybox(StateTime::Day) == "skymap-generic-day-highres-envcube");
    CHECK(ts2::content::lotSkybox(StateTime::Morning) == "skymap-generic-night-envcube");
    CHECK(ts2::content::lotSkybox(StateTime::Evening) == "skymap-generic-day-highres-envcube");
    // The environment colour lot imposters take. The game draws them at night with (0.35, 0.35, 0.7).
    const auto night = ts2::content::readLightingText("lightingState night\n   environment (0.5, 0.5, 1) 0.7\nend\nlightingState day\nend\n");
    const auto& env = night.states.at("night").environment;
    CHECK(std::abs(env[0] - 0.35f) < 1e-6f && std::abs(env[1] - 0.35f) < 1e-6f && std::abs(env[2] - 0.7f) < 1e-6f);
    CHECK((night.states.at("day").environment == std::array<float, 3>{1, 1, 1}));
    const auto plain = ts2::content::readLightingText("lightingState day\nlight sun (0, 0, -1) (1, 0.5, 0)\nenvironment (0.5, 0, 1)\nend\n").states.at("day");
    CHECK(plain.lights.contains("sun") && plain.lights.at("sun").strength == 1 && plain.lights.at("sun").color[1] == 0.5f);
    CHECK((plain.environment == std::array<float, 3>{0.5f, 0, 1}));
    // The lot skirt's ground and roads take the material's night colour scales, and back.
    ts2::scene::Scene scene;
    scene.instances.resize(3);
    scene.instances[0].part = ts2::scene::Part::Skirt;
    scene.instances[1].part = ts2::scene::Part::Skirt;
    scene.instances[1].skirtRoad = true;
    scene.instances[2].part = ts2::scene::Part::Object;
    CHECK((ts2::scene::lightLotSkirt(scene, "day").empty()));
    CHECK((ts2::scene::lightLotSkirt(scene, "night") == std::vector<std::size_t>{0, 1}));
    CHECK((scene.instances[0].skirtScale == std::array<float, 3>{0.96f, 0.96f, 0.96f}));
    CHECK((scene.instances[1].skirtScale == std::array<float, 3>{0.83f, 0.83f, 0.94f}));
    CHECK((scene.instances[2].skirtScale == std::array<float, 3>{1, 1, 1}));
    CHECK((ts2::scene::lightLotSkirt(scene, "day").size() == 2 && scene.instances[1].skirtScale[2] == 1));
    // By day each season has its scales, the ground's and the roads', and an overcast sky winter's.
    CHECK((ts2::scene::lightLotSkirt(scene, "Autumn").size() == 2));
    CHECK((scene.instances[0].skirtScale == std::array<float, 3>{1, 0.95f, 0.95f} && scene.instances[1].skirtScale == std::array<float, 3>{0.975f, 0.82f, 0.9f}));
    CHECK((ts2::scene::lightLotSkirt(scene, "Spring").size() == 2 && scene.instances[0].skirtScale == std::array<float, 3>{1, 1, 0.98f}));
    CHECK((ts2::scene::lightLotSkirt(scene, "Winter").size() == 2 && scene.instances[1].skirtScale == std::array<float, 3>{0.81f, 0.85f, 1}));
    CHECK((ts2::scene::lightLotSkirt(scene, "Overcast").empty()));
    CHECK((ts2::scene::lightLotSkirt(scene, "day").size() == 2));
}

void floorsHideTheStoreysBelow() {
    using namespace ts2::scene;
    Scene lot;
    lot.lotSize = {10, 10};
    lot.groundLevel = 1;
    lot.floorHeight = [](int storey, float, float) { return 3.0f * static_cast<float>(storey - 1); };
    lot.hasFloor = [](int level, float x, float) { return level != 2 || x < 5; };
    CHECK(floorBetween(lot, nullptr, {2, -10, 12}, {2, 5, 1}, 1, 2));
    CHECK(!floorBetween(lot, nullptr, {7, -10, 12}, {7, 5, 1}, 1, 2));
    CHECK(!floorBetween(lot, nullptr, {2, -10, 12}, {2, 5, 1}, 1, 1));
    CHECK(floorBetween(lot, nullptr, {2, 5, 12}, {2, 5, 1}, 1, 2));
    CHECK(!floorBetween(lot, nullptr, {2, -10, 3}, {2, 5, 1}, 1, 2));
    CHECK(floorBetween(lot, nullptr, {7, 5, 12}, {7, 5, -2}, 0, 1));
    ts2::array3d::Array3D surface;
    surface.width = surface.height = 10;
    surface.levels = 2;
    surface.elementSize = 4;
    surface.elements.assign(10 * 10 * 2 * 4, 0);
    CHECK(!floorBetween(lot, &surface, {7, 5, 12}, {7, 5, -2}, 0, 1));
    CHECK(!floorBetween(Scene{}, nullptr, {7, 5, 12}, {7, 5, -2}, 0, 1));
}

void drawnWallsAndRoofsAreInTheWay() {
    using namespace ts2::scene;
    Scene lot;
    Primitive upright;
    upright.positions = {0, -1, 0, 0, 1, 0, 0, 1, 2, 0, -1, 2};
    upright.indices = {0, 1, 2, 0, 2, 3};
    lot.meshes.emplace_back().primitives = {upright};
    Instance wall;
    wall.mesh = 0;
    wall.part = Part::Wall;
    wall.transform = Transform::at(5, 0, 0, 0);
    lot.instances.push_back(wall);
    Picker picker;
    const std::array<float, 3> eye{0, 0, 1}, behind{10, 0, 1}, before{4, 0, 1}, over{10, 0, 5};
    const auto between = [&](const std::array<float, 3>& to, std::uint8_t shown) {
        picker.prepare(lot);
        return wallOrRoofBetween(lot, picker, std::vector<std::uint8_t>{shown}, eye, to);
    };
    CHECK(between(behind, 1));
    CHECK(!between(behind, 0));
    CHECK(!between(before, 1));
    CHECK(!between(over, 1));
    lot.instances[0].part = Part::WallHub;
    CHECK(between(behind, 1));
    lot.instances[0].part = Part::Roof;
    CHECK(between(behind, 1));
    CHECK(wallOrRoofBetween(lot, picker, std::vector<std::uint8_t>{1}, behind, eye));
    lot.instances[0].part = Part::Object;
    CHECK(!between(behind, 1));
    lot.instances[0].part = Part::Roof;
    lot.instances[0].neighborHouse = true;
    CHECK(!between(behind, 1));
}

void lotSunShadowIsCastAsTheGame() {
    using namespace ts2::scene;
    // A flat lot four tiles square with one wall along x = 2 (a storey high, to the floor above).
    lotshadow::Inputs in;
    in.width = in.height = 4;
    in.levels = 2;
    in.corner = [](int, int, int level) { return 3.0f * static_cast<float>(level); };
    in.floorAt = [](int, int, int, int) { return false; };
    in.walls = {{0, 2, 0, 2, 4}};
    const float l = std::sqrt(1.5f * 1.5f + 1.2f * 1.2f + 4.0f);
    const std::array<float, 3> sun{1.5f / l, 1.2f / l, 2 / l};
    const auto g = lotshadow::build(in, sun);
    CHECK(g.width == 32 && g.height == 32);
    // The wall's top goes into the column on its side away from the sun (x < 2) ...
    CHECK(g.heights[static_cast<std::size_t>(12 * 32 + 15)] == 3.0f && g.heights[static_cast<std::size_t>(12 * 32 + 16)] == 0.0f);
    // ... and its shadow falls that way, sinking a sixth of a unit a sample (0.125 x 2 / 1.5).
    CHECK(std::abs(g.shadowAt(1.5f, 1.6f) - (3.0f - 0.16667f * 3)) < 0.01f);
    CHECK(g.shadowAt(2.6f, 1.6f) <= 0.0f && g.shadowAt(-1, 0) == -1000.0f);  // the sunny side: no higher than the ground
    // A cone casts its height over the rectangle round it, and nothing over its overhang.
    {
        ts2::roofs::Roof saved;
        saved.type = 7;
        saved.x0 = saved.y0 = 1;
        saved.x1 = saved.y1 = 3;
        saved.slope = 1;
        auto cone = RoundRoof::of(saved, 4, 4);
        cone->base = 3;
        lotshadow::Inputs roofed = in;
        roofed.walls.clear();
        roofed.roofs = std::make_shared<const std::vector<ShadowRoof>>(std::vector<ShadowRoof>{{std::nullopt, std::nullopt, cone}});
        const auto top = lotshadow::heights(roofed, sun);
        const float radius = std::hypot(3.0f, 3.0f) / 2;
        CHECK(std::abs(top.heights[static_cast<std::size_t>(16 * 32 + 16)] - (3 + radius)) < 1e-4f);
        CHECK(std::abs(top.heights[static_cast<std::size_t>(16 * 32 + 8)] - (3 + radius - 1)) < 1e-4f);
        CHECK(top.heights[static_cast<std::size_t>(16 * 32 + 7)] == 0.0f && top.heights[static_cast<std::size_t>(16 * 32 + 24)] == 0.0f);
        const auto moved = lotshadow::heights(lotshadow::around(roofed, 4), sun);
        CHECK(std::abs(moved.heights[static_cast<std::size_t>((32 + 16) * 96 + 32 + 16)] - (3 + radius)) < 1e-4f);
        // A spire's rectangle reaches a tile past the saved one, within the lot.
        saved.type = 9;
        CHECK((RoundRoof::of(saved, 4, 3.5f)->withoutOverhang() == std::array<float, 4>{0, 0, 4, 3.5f}));
    }
    {
        lotshadow::Inputs shaded = in;
        shaded.awnings = {{0, 1, 1}, {1, 3, 0}, {0, 4, 0}, {0, 0, -1}};
        const auto top = lotshadow::heights(shaded, sun);
        const auto sample = [&top](int c, int r) { return top.heights[static_cast<std::size_t>(r * 32 + c)]; };
        CHECK(sample(8, 8) == 1.0f && sample(15, 15) == 1.0f && sample(7, 8) == 0.0f && sample(24, 0) == 4.0f && sample(31, 7) == 4.0f);
        const auto moved = lotshadow::heights(lotshadow::around(shaded, 4), sun);
        CHECK(moved.heights[static_cast<std::size_t>((32 + 8) * 96 + 32 + 8)] == 1.0f);
    }
    // With ground around the lot the same shadow goes on past the lot's edge, and stays the same on the lot.
    const auto wide = lotshadow::build(lotshadow::around(in, 4), sun);
    CHECK(wide.width == 96 && wide.height == 96);
    CHECK(wide.shadowAt(3.9f, 5.6f) > 0.0f && std::abs(wide.shadowAt(5.5f, 5.6f) - g.shadowAt(1.5f, 1.6f)) < 1e-5f);
    CHECK(lotshadow::around(in, 0).width == 0);
    // Another lot's heights laid around a lot (not in the original game): the same lot standing four
    // tiles toward the sun and a unit higher casts its wall's shadow onto an empty lot.
    {
        lotshadow::Inputs empty = in;
        empty.walls.clear();
        const auto caster = std::make_shared<const lotshadow::Grid>(lotshadow::heights(in, sun));
        CHECK(caster->shadow.empty() && caster->heights == g.heights);
        auto merged = lotshadow::heights(lotshadow::around(empty, 4), sun);
        lotshadow::addCasters(merged, 4, {{caster, {1, 0, 0, 4, 0, 1, 0, 0, 0, 0, 1, 1}}});
        CHECK(merged.heights[static_cast<std::size_t>((32 + 12) * 96 + 32 + 32 + 15)] == 4.0f && merged.groundAt(32 + 32 + 15, 32 + 12) == 1.0f);
        lotshadow::sweep(merged, sun);
        const auto own = lotshadow::inner(merged, 4, 0);
        CHECK(own.width == 32 && own.height == 32 && own.shadowAt(3.9f, 1.6f) > 0.5f);
        CHECK(lotshadow::build(empty, sun).shadowAt(3.9f, 1.6f) <= 0.0f);
        const auto some = lotshadow::inner(merged, 4, 2);
        CHECK(some.width == 64 && std::abs(some.shadowAt(5.9f, 3.6f) - own.shadowAt(3.9f, 1.6f)) < 1e-6f);
        // The lot's own samples stay its own, whatever a caster lays there, and a broken caster or
        // one far away changes nothing.
        auto same = lotshadow::heights(lotshadow::around(empty, 4), sun);
        const auto before = same.heights;
        auto broken = std::make_shared<lotshadow::Grid>(*caster);
        broken->heights.resize(3);
        lotshadow::addCasters(same, 4, {{caster, {}}, {broken, {1, 0, 0, 4, 0, 1, 0, 0, 0, 0, 1, 1}}, {caster, {1, 0, 0, 900, 0, 1, 0, 0, 0, 0, 1, 0}}, {nullptr, {}}});
        CHECK(same.heights == before);
        CHECK(lotshadow::inner(merged, 2, 4).width == 0);
        // A caster's bare ground stays out, so ground a unit higher casts no line along its edge.
        CHECK(merged.heights[static_cast<std::size_t>((32 + 12) * 96 + 32 + 32 + 20)] == 0.0f &&
              merged.groundAt(32 + 32 + 20, 32 + 12) == 0.0f);
    }
    // Under the shadow the sun fades over a unit. Above it, all of it.
    CHECK(lotshadow::sunVisible(-1, 1) == 1 && lotshadow::sunVisible(0.25f, 1) == 0.75f && lotshadow::sunVisible(2, 1) == 0);
    // The topmost floor over a quarter is its height, and the ground stays below.
    in.walls.clear();
    in.floorAt = [](int x, int y, int level, int) { return level == 1 && x == 1 && y == 1; };
    const auto upper = lotshadow::build(in, sun);
    CHECK(upper.heights[static_cast<std::size_t>(12 * 32 + 12)] == 3.0f && upper.groundAt(12, 12) == 0.0f && upper.heights[0] == 0.0f);
    // No sun from above, or nothing to shade: no shadow. A broken lot: nothing.
    CHECK(lotshadow::build(in, {0, 0, -1}).shadow[0] == -1000.0f);
    CHECK(lotshadow::build(lotshadow::Inputs{}, sun).width == 0);
    in.width = 100000;
    CHECK(lotshadow::build(in, sun).heights.empty());
    // Elevation between corners, and a storey per level beyond the lot's.
    in.width = 4;
    CHECK(lotshadow::elevation(in, 0.5f, 0.5f, 1) == 3.0f && lotshadow::elevation(in, 0.5f, 0.5f, 3) == 9.0f &&
          lotshadow::elevation(in, 0.5f, 0.5f, -1) == -3.0f);
}

void lightMapTexelsAreWrittenAsTheGame() {
    using namespace ts2::scene;
    using walllight::Pixel;
    // One tile: its left quarters lit 0.25, its right ones 0.75, no links to anything around it.
    auto tile = [](int level) {
        floorlight::Grid g;
        g.level = level;
        g.width = g.height = 1;
        g.cells.resize(4);
        g.tiles.resize(1);
        g.tiles[0].floor = true;
        for (int i = 0; i < 4; ++i) {
            auto& h = g.cells[static_cast<std::size_t>(i)].halves[0];
            h.valid = true;
            const float v = (i & 1) ? 0.75f : 0.25f;
            h.light = {v, v, v};
        }
        return g;
    };
    const Pixel fill{9, 9, 9, 255};
    // Ground level: texel centres at (i + 0.5) / 8, so the edges show each side's own light and the
    // middle blends. A texel's byte is 256 x the light (the shader doubles it again).
    const auto ground = lightmaptexels::floorTexels(tile(0), fill);
    CHECK(ground.width == 8 && ground.height == 8);
    CHECK(ground.at(0, 0) && ground.at(0, 0)->r == 64 && ground.at(7, 7)->r == 192 && ground.at(3, 4)->r == 112 && ground.at(4, 2)->r == 144);
    CHECK(ground.at(7, 0)->a == 255 && ground.at(5, 5)->g == ground.at(5, 5)->b);
    // Upper levels: texels from edge to edge (i / 7).
    const auto upper = lightmaptexels::floorTexels(tile(1), fill);
    CHECK(upper.at(0, 3)->r == 64 && upper.at(7, 3)->r == 192);
    // A tile without floor keeps the fill.
    auto bare = tile(0);
    bare.tiles[0].floor = false;
    CHECK((*lightmaptexels::floorTexels(bare, fill).at(4, 4) == fill));
    CHECK(lightmaptexels::floorTexels(floorlight::Grid{}, fill).texels.empty());

    // Rect sizes by face and height.
    CHECK(lightmaptexels::panelSize(true, 1).width == 4 && lightmaptexels::panelSize(false, 1).height == 8);
    CHECK(lightmaptexels::panelSize(true, 3).height == 24 && lightmaptexels::panelSize(false, 9).height == 32);
    // Walls: a flat 128 grid comes out at half (the game's 0.5 scale) in every rect shape.
    std::array<walllight::Column, 4> flat{};
    for (auto& c : flat) c.fill({128, 128, 128, 255});
    const auto normal = lightmaptexels::panelTexels(flat, {8, 24}, {0, 0, 0}, 0.5f, false, 0.137f);
    auto ramp = flat;
    for (std::size_t c = 0; c < ramp.size(); ++c) {
        ramp[c].fill(walllight::pack({0.2f * static_cast<float>(c), 0, 0}));
    }
    const auto joined = lightmaptexels::panelTexels(ramp, {8, 24}, {0, 0, 0}, 0.5f, false, 0.137f, true);
    CHECK(std::abs((joined[0].r + joined[1].r) / 2.0 - 0.05 * 255) < 1.5);
    CHECK(std::abs((joined[6].r + joined[7].r) / 2.0 - 0.25 * 255) < 1.5);
    const auto small = lightmaptexels::panelTexels(flat, {4, 8}, {0, 0, 0}, 0.5f, false, 0.137f);
    CHECK(normal.size() == 8 * 24 && (normal.front() == Pixel{64, 64, 64, 255}) && (normal.back() == Pixel{64, 64, 64, 255}));
    CHECK(small.size() == 4 * 8 && (small[13] == Pixel{64, 64, 64, 255}));
    // A tall rect fades above the sampled rows (64 x 3883 / 4096). An attic's inside face clears them.
    const auto tall = lightmaptexels::panelTexels(flat, {8, 32}, {0, 0, 0}, 0.5f, false, 0.137f);
    const auto attic = lightmaptexels::panelTexels(flat, {8, 32}, {0, 0, 0}, 0.5f, true, 0.137f);
    CHECK(tall.size() == 8 * 32 && tall[24 * 8].r == 60 && tall[25 * 8].r == 56 && (attic[24 * 8] == Pixel{0, 0, 0, 0}) && attic[23 * 8].r == 64);
    // Faces looking outdoors have the outside ambient taken off first.
    const auto out = lightmaptexels::panelTexels(flat, {8, 24}, {0.25f, 0.25f, 0.25f}, 0.5f, false, 0.137f);
    CHECK(out[50].r == 32);
    // Shapes the game has no rule for give nothing written. Broken sizes give nothing at all.
    CHECK(lightmaptexels::panelTexels(flat, {8, 20}, {0, 0, 0}, 0.5f, false, 0.137f)[0].a == 0);
    CHECK(lightmaptexels::panelTexels(flat, {0, 24}, {0, 0, 0}, 0.5f, false, 0.137f).empty());

    // The unlit room light added to a room's texels: half the colour times its share, as bytes
    // (the game's own add on the Caliente lot: room 7, share 0.63356, gave 36, 34, 32).
    const std::array<float, 3> unlit{0.45f, 0.425f, 0.4f};
    CHECK((lightmaptexels::roomAdd(unlit, 0.633562f) == Pixel{32, 34, 36, 0}));
    CHECK((lightmaptexels::roomAdd(unlit, 0) == Pixel{0, 0, 0, 0}) && lightmaptexels::roomAdd({4, 4, 4}, 1).r == 255);
    auto panel = normal;
    lightmaptexels::addRoomLight(panel, {200, 1, 2, 0});
    CHECK((panel[7] == Pixel{255, 65, 66, 255}));  // saturating, alpha kept
    // On floors each tile takes its room's add. Room 0 (outdoors) takes none.
    auto lit = tile(0);
    for (auto& c : lit.cells) c.halves[0].room = 3;
    auto image = lightmaptexels::floorTexels(lit, fill);
    lightmaptexels::addRoomLight(image, lit, [](std::int16_t room) { return room == 3 ? Pixel{10, 10, 10, 0} : Pixel{}; });
    CHECK(image.at(0, 0)->r == 74 && image.at(7, 7)->r == 202);
    for (auto& c : lit.cells) c.halves[0].room = 0;
    auto outdoors = lightmaptexels::floorTexels(lit, fill);
    lightmaptexels::addRoomLight(outdoors, lit, [](std::int16_t) { return Pixel{10, 10, 10, 0}; });
    CHECK(outdoors.at(0, 0)->r == 64);
    for (const int level : {0, 1}) {
        auto split = tile(level);
        split.tiles[0].diagonal = 1;
        for (auto& c : split.cells) {
            c.halves[0].light = {0.25f, 0.25f, 0.25f};
            c.halves[1] = c.halves[0];
            c.halves[1].light = {0.75f, 0.75f, 0.75f};
            c.halves[0].room = 1;
            c.halves[1].room = 2;
        }
        auto halves = lightmaptexels::floorTexels(split, fill);
        lightmaptexels::addRoomLight(halves, split, [](std::int16_t room) { return room == 1 ? Pixel{10, 10, 10, 0} : Pixel{20, 20, 20, 0}; });
        CHECK(halves.at(2, 1)->r == 64 + 10 && halves.at(6, 5)->r == 192 + 20);
        CHECK(halves.at(3, 4)->r == (level == 0 ? 64 : 192) + 10);
    }

    // Sunlight outdoors, with the day state's lights: the game's sunlit lot ground is 165, 159, 136.
    auto normalized = [](float x, float y, float z) {
        const float l = std::sqrt(x * x + y * y + z * z);
        return std::array<float, 3>{x / l, y / l, z / l};
    };
    lightmaptexels::Outdoor day;
    day.lights = {{{0.97f, 0.94f, 0.83f}, 2, normalized(1.5f, 1.2f, 2)}, {{0.8f, 0.8f, 0.73f}, 0.5f, normalized(-1.5f, -1.2f, 2)},
                  {{1, 0.8f, 0.9f}, 0.5f, normalized(1, 1, -1)}};
    day.skylight = {0.5f, 0.5f, 0.5f};
    CHECK((lightmaptexels::outdoorAdd(day, {0, 0, 1}) == Pixel{136, 159, 165, 0}));
    lightmaptexels::Outdoor none;
    CHECK((lightmaptexels::outdoorAdd(none, {0, 0, 1}) == Pixel{0, 0, 0, 0}));
    // Only tiles outdoors get it.
    auto yard = tile(0);
    for (auto& c : yard.cells) c.halves[0].outside = true;
    yard.cells[0].halves[0].light = {0.25f, 0.25f, 0.25f};
    auto ground2 = lightmaptexels::floorTexels(yard, fill);
    const auto before = *ground2.at(0, 0);
    lightmaptexels::addOutdoorLight(ground2, yard, day);
    CHECK(ground2.at(0, 0)->r == std::min(255, before.r + 165));
    auto indoors = lightmaptexels::floorTexels(tile(0), fill);
    lightmaptexels::addOutdoorLight(indoors, tile(0), day);
    CHECK(indoors.at(0, 0)->r == 64);
}

void indoorLightStaysSafeOnBadData() {
    using namespace ts2::scene;
    // A grid with an absurd size gives no cells instead of overflowing.
    floorlight::Grid huge;
    huge.width = 0x7FFFFFFF;
    huge.height = 1;
    CHECK(!huge.at(0, 0) && !huge.at(-1, 5));

    // Colours round the same whatever the processor's rounding mode (halves to even).
    const int mode = std::fegetround();
    std::fesetround(FE_UPWARD);
    const auto up = walllight::pack({2.5f / 256, 0, 0.5f / 256});
    std::fesetround(mode);
    CHECK(up.r == 2 && up.b == 0);

    // A negative falloff makes light grow as it spreads. Bright colours must not wrap to dark.
    auto w = testWall();
    w.falloffScale = -0.3f;
    LightSource lamp;
    lamp.color = {4, 4, 4};
    lamp.room = 1;
    lamp.x0 = lamp.x1 = 0.25f;
    lamp.y0 = lamp.y1 = -1;
    std::set<int> changed;
    walllight::resetToAmbient(w);
    CHECK(walllight::lightFromSources(w, {lamp}, nullptr, changed));
    CHECK(walllight::spread(w, changed));
    for (const auto& s : w.runs[0].segments) {
        for (const auto& half : s.halves) {
            for (const auto& p : half) {
                CHECK(p.r == 255);
            }
        }
    }

    // Walls stacked over 20 levels, each level two walls and every wall linking up to both
    // walls above: visiting every path would take about 2^20 visits a step. It must finish
    // quickly and still light the walls.
    walllight::Walls stack;
    for (int level = 0; level < 20; ++level) {
        for (int k = 0; k < 2; ++k) {
            walllight::Run run;
            run.level = level;
            run.room = 1;
            for (int i = 0; i < 2; ++i) {
                walllight::Segment s;
                s.x0 = static_cast<float>(2 * k + i);
                s.x1 = s.x0 + 1;
                if (level < 19) {
                    s.up = {2 * (level + 1) + i, 0};
                }
                if (level > 0) {
                    s.down = {2 * (level - 1) + i, 0};
                }
                run.segments.push_back(s);
            }
            stack.runs.push_back(run);
        }
    }
    stack.steps = 1000;
    CHECK(!walllight::light(stack, {lamp}, nullptr, nullptr));  // stopped at its limit, and says so
    CHECK(stack.runs[0].segments[0].halves[0][2].r > 0);
    auto plain = testWall();
    CHECK(walllight::light(plain, {lamp}, nullptr, nullptr));
    for (const int level : {0, 1}) {
        auto under = testWall();
        under.pastStoreys = true;
        under.steps = 0;
        for (auto& run : under.runs) {
            for (auto& s : run.segments) {
                s.underHalfWall = true;
            }
        }
        const auto before = under.runs[0].segments[0].halves[0][2];
        auto over = lamp;
        over.level = under.runs[0].level + level;
        CHECK(walllight::light(under, {over}, nullptr, nullptr));
        CHECK((under.runs[0].segments[0].halves[0][2].r > before.r) == (level == 0));
    }
    walllight::Walls storeys;
    for (int level = 0; level < 3; ++level) {
        walllight::Run run;
        run.level = level;
        run.room = 1;
        walllight::Segment s;
        s.x1 = 1;
        s.up = level < 2 ? walllight::Link{level + 1, 0} : walllight::Link{};
        s.down = level > 0 ? walllight::Link{level - 1, 0} : walllight::Link{};
        for (auto& half : s.halves) {
            half.fill(walllight::pack({level == 1 ? 0.8f : 0.0f, 0, 0}));
        }
        run.segments.push_back(s);
        storeys.runs.push_back(run);
    }
    std::set<int> reached;
    walllight::carryPastStoreys(storeys, [](float, float, int level) { return level == 1; }, reached);
    CHECK(reached == std::set<int>{2});
    const auto& above = storeys.runs[2].segments[0].halves[0];
    CHECK(above[5].r > above[4].r && above[1].r > above[0].r && above[0].r > 0 && above[5].r < storeys.runs[1].segments[0].halves[0][0].r);
    CHECK(storeys.runs[0].segments[0].halves[0][0].r == 0);
    auto floor = testFloor(4, 4);
    CHECK(floorlight::light(floor, {lamp}, nullptr));
}

// The lights a normal-mapped surface lights per pixel, as the game's shader scripts pick them.
void perPixelLightsFollowTheShaderScripts() {
    using Light = ts2::scene::ObjectLighting::Light;
    auto set = [](std::initializer_list<char> kinds) {
        ts2::scene::ObjectLighting l;
        for (const char k : kinds) {
            Light light;
            light.point = k != 'd';
            light.spot = k == 's';
            l.lights.push_back(light);
        }
        return l;
    };
    using V = std::vector<std::size_t>;
    auto perPixel = [](const ts2::scene::ObjectLighting& l, std::size_t usable) {
        const auto chosen = ts2::scene::perPixelLights(l, usable);
        return V(chosen.begin(), chosen.end());
    };
    CHECK(ts2::scene::perPixelLights(set({}), 8).empty());
    CHECK((perPixel(set({'d'}), 8) == V{0}));
    CHECK((perPixel(set({'d', 'd', 'd', 'd', 'd'}), 8) == V{0, 1, 2}));
    CHECK((perPixel(set({'d', 'd', 's', 'p'}), 8) == V{0, 1, 3}));  // points before spots
    CHECK((perPixel(set({'d', 's'}), 8) == V{0, 1}));
    CHECK((perPixel(set({'p', 'p'}), 8) == V{0}));
    CHECK((perPixel(set({'d', 'd', 'd', 'p'}), 8) == V{0, 1, 2}));
    CHECK((perPixel(set({'d', 'p'}), 1) == V{0}));  // only the lights drawn with count
}

// Incidence maps as the game makes them of its light maps: 2 x 2 blocks of a wall light-map
// page and the incidence texels the game made of them (Lighting.txt's scale 100, walls' 0.8).
void cornersBehindCurvedPoolWallsAreBlended() {
    using namespace ts2::scene;
    LightMaps maps;
    LightMaps::CurvedWall curved;
    for (int k = 0; k < 4; ++k) {
        const std::array<int, 5> key{-1, k, 0, k + 1, 0};
        curved.faces[static_cast<std::size_t>(k)] = key;
        maps.wallRects[key] = {k * 4, 0, k * 4 + 4, 2};
    }
    maps.curvedWalls.push_back(curved);
    Image walls{16, 2, std::vector<std::uint8_t>(16 * 2 * 4, 7)};
    const auto red = [&](int x, int y) -> std::uint8_t& { return walls.rgba[static_cast<std::size_t>(y * 16 + x) * 4]; };
    red(3, 0) = 0;
    red(12, 0) = 70;
    red(3, 1) = red(12, 1) = 255;
    const Image untouched = walls;
    lotlightmaps::blendCurvedCorners(maps, walls);
    // Evenly from the wall before the corner to the wall after it, over both walls between them.
    CHECK(red(3, 0) == 0 && red(4, 0) == 0 && red(5, 0) == 10 && red(8, 0) == 40 && red(11, 0) == 70 && red(12, 0) == 70);
    CHECK(red(4, 1) == 255 && red(11, 1) == 255 && red(2, 0) == 7 && red(13, 0) == 7);

    // A corner without all its walls, or with one outside the image, keeps its light.
    walls = untouched;
    maps.wallRects[curved.faces[2]].x1 = 400;
    lotlightmaps::blendCurvedCorners(maps, walls);
    CHECK(walls.rgba == untouched.rgba);
    maps.wallRects.erase(curved.faces[2]);
    lotlightmaps::blendCurvedCorners(maps, walls);
    CHECK(walls.rgba == untouched.rgba);
}

void incidenceMapsFollowTheGame() {
    struct Case {
        std::array<std::array<std::uint8_t, 3>, 4> block;  // upper left, upper right, lower left, lower right
        std::uint8_t r, g, b;
    };
    const Case cases[] = {
        {{{{88, 79, 70}, {89, 79, 70}, {89, 80, 71}, {91, 81, 71}}}, 146, 164, 255},
        {{{{93, 83, 73}, {95, 85, 75}, {95, 84, 75}, {99, 88, 77}}}, 191, 178, 255},
        {{{{87, 76, 68}, {90, 79, 71}, {87, 77, 69}, {92, 81, 72}}}, 206, 156, 255},
    };
    for (const auto& c : cases) {
        ts2::scene::Image map{2, 2, {}};
        for (const auto& t : c.block) {
            map.rgba.insert(map.rgba.end(), {t[0], t[1], t[2], 255});
        }
        const auto incidence = ts2::scene::incidenceMap(map, 100, 0.8f);
        CHECK(incidence.width == 1 && incidence.height == 1);
        CHECK(incidence.rgba == (std::vector<std::uint8_t>{c.r, c.g, c.b, 255}));
    }
    // An even light map: straight out everywhere, half the size. Nothing without a whole block.
    ts2::scene::Image even{6, 4, std::vector<std::uint8_t>(6 * 4 * 4, 90)};
    const auto flat = ts2::scene::incidenceMap(even, 100, 1);
    CHECK(flat.width == 3 && flat.height == 2 && flat.rgba[0] == 128 && flat.rgba[1] == 128 && flat.rgba[2] == 255);
    CHECK(ts2::scene::incidenceMap(ts2::scene::Image{1, 4, std::vector<std::uint8_t>(16, 0)}, 100, 1).rgba.empty());
    CHECK(ts2::scene::incidenceMap(ts2::scene::Image{2, 2, std::vector<std::uint8_t>(3, 0)}, 100, 1).rgba.empty());
    CHECK(ts2::scene::incidenceMap(even, 0, 1).rgba.empty());
}

void roomsAreClosedToTheSunAbove() {
    using namespace ts2::scene;
    lotshadow::Inputs in;
    in.width = in.height = 3;
    in.levels = 3;
    in.corner = [](int, int, int level) { return 3.0f * static_cast<float>(level); };
    const auto rooms = [](int level, float x, float y) -> std::int16_t {
        const bool below = level == 0 && x > 0 && x < 2 && y > 0 && y < 1;
        const bool above = level == 1 && x > 0 && x < 1 && y > 0 && y < 1;
        return below || above ? 1 : 0;
    };
    const auto closed = lotshadow::ceilings(in, rooms, {});
    CHECK(closed.size() == 2 * 4 * 3);
    for (const auto& p : closed) {
        CHECK(p[2] > 5.9f && p[2] < 6 ? p[0] <= 1 : p[2] > 2.9f && p[2] < 3 && p[0] >= 1 && p[0] <= 2);
        CHECK(p[1] >= 0 && p[1] <= 1);
    }
    CHECK(lotshadow::ceilings(in, rooms, [](int x, int) { return x == 1; }).size() == 4 * 3);
    CHECK(lotshadow::ceilings(in, {}, {}).empty());
}

// The ground's normals come from the lot's own triangles only: a flat lot faces straight up to its
// edges, and a slope leans its corners away from the rise.
void groundNormalsUseTheLotsOwnTriangles() {
    using namespace ts2::scene;
    lotshadow::Inputs flat;
    flat.width = 3;
    flat.height = 2;
    flat.levels = 1;
    flat.corner = [](int, int, int) { return 0.0f; };
    const auto up = lotlightmaps::groundNormals(flat);
    CHECK(up.corners.size() == 12);
    for (const auto& p : {std::array<float, 2>{0, 0}, {0.125f, 1.5f}, {2.875f, 1.875f}, {3, 2}}) {
        const auto n = up.at(p[0], p[1]);
        CHECK(n[0] == 0 && n[1] == 0 && n[2] == 1);
    }
    // Rising one a tile along x: every corner leans back along -x by 45 degrees, edges included.
    lotshadow::Inputs ramp = flat;
    ramp.corner = [](int x, int, int) { return static_cast<float>(x); };
    const auto lean = lotlightmaps::groundNormals(ramp);
    for (const auto& n : lean.corners) {
        CHECK(std::abs(n[0] + 0.70710678f) < 1e-5f && std::abs(n[1]) < 1e-5f && std::abs(n[2] - 0.70710678f) < 1e-5f);
    }
    // A corner only one tile's lower triangle touches takes that triangle's normal alone.
    lotshadow::Inputs bump = flat;
    bump.width = bump.height = 1;
    bump.corner = [](int x, int y, int) { return x == 1 && y == 0 ? 1.0f : 0.0f; };
    const auto c = lotlightmaps::groundNormals(bump).corners[1];
    const float s = 1 / std::sqrt(3.0f);
    CHECK(std::abs(c[0] + s) < 1e-5f && std::abs(c[1] - s) < 1e-5f && std::abs(c[2] - s) < 1e-5f);
    // No heights, or a broken size: straight up.
    lotshadow::Inputs none;
    CHECK(lotlightmaps::groundNormals(none).corners.empty() && lotlightmaps::groundNormals(none).at(1, 1)[2] == 1);
    lotshadow::Inputs huge = flat;
    huge.width = 100000;
    CHECK(lotlightmaps::groundNormals(huge).corners.empty());
}

// A lot's ground drawn other than saved (smooth lot skirts) is shaded by its drawn slope, turned
// straight up from 1 under the sea, and a malformed one gives none.
void drawnGroundNormalsFollowTheDrawnSlope() {
    using namespace ts2::scene;
    // Two tiles by one, two points a tile, rising one a tile along x, the sea at 1.
    Scene::DrawnGround ramp{2, 5, 3, {}, 1};
    for (std::uint32_t i = 0; i < 5; ++i) {
        for (std::uint32_t j = 0; j < 3; ++j) {
            ramp.heights.push_back(static_cast<float>(i) / 2);
        }
    }
    const auto normals = lotlightmaps::groundNormals(ramp);
    CHECK(normals.width == 2 && normals.height == 1 && normals.steps == 2 && normals.corners.size() == 15);
    // Above the sea it leans back along -x by 45 degrees.
    const auto dry = normals.at(1.5f, 0.5f);
    CHECK(std::abs(dry[0] + 0.70710678f) < 1e-5f && std::abs(dry[2] - 0.70710678f) < 1e-5f);
    // 1 under the sea it faces straight up, and half way it leans less.
    Scene::DrawnGround deep = ramp;
    deep.sea = 10;
    CHECK(std::abs(lotlightmaps::groundNormals(deep).at(1, 0.5f)[2] - 1) < 1e-5f);
    const auto half = lotlightmaps::underwaterNormal({-0.70710678f, 0, 0.70710678f}, 0.5f);
    CHECK(half[0] < 0 && half[0] > -0.70710678f && std::abs(half[0] * half[0] + half[2] * half[2] - 1) < 1e-5f);
    // Heights that don't fill the grid give none.
    Scene::DrawnGround broken = ramp;
    broken.heights.pop_back();
    CHECK(lotlightmaps::groundNormals(broken).corners.empty());
    CHECK(lotlightmaps::groundNormals(Scene::DrawnGround{}).corners.empty());
    // Its heights blend between its points, and the sun's shadow grid takes them for the ground.
    CHECK(std::abs(lotlightmaps::drawnHeight(ramp, 1.25f, 0.5f) - 1.25f) < 1e-5f && lotlightmaps::drawnHeight(broken, 1, 1) == 0);
    lotshadow::Inputs lot;
    lot.width = 2;
    lot.height = 1;
    lot.levels = 1;
    lot.corner = [](int, int, int) { return 5.0f; };
    lot.drawnGround = [&](float x, float y) { return lotlightmaps::drawnHeight(ramp, x, y); };
    const auto grid = lotshadow::build(lot, {0, 0, -1});
    CHECK(grid.width > 0 && std::abs(grid.groundAt(0, 0) - lotlightmaps::drawnHeight(ramp, 0.5f * lotshadow::kCell, 0.5f * lotshadow::kCell)) < 1e-5f);
}

// A fence casts its shadow from the top of its post model, or its rail's when it has no post.
void fencesCastFromTheirModelsTop() {
    using namespace ts2::scene;
    Scene scene;
    auto add = [&](const std::string& name, std::vector<float> positions) {
        Mesh m;
        m.name = name;
        m.primitives.emplace_back().positions = std::move(positions);
        scene.meshes.push_back(std::move(m));
    };
    add("fenceShortPost", {0, 0, -0.01f, 0, 0, 0.1978f});
    add("fenceShortRail", {0, 0, 0, 1, 0, 0.1686f});
    add("other", {0, 0, 5});
    add("fenceFlowerBoxPost", {0, 0, 1.16f});
    add("fenceFlowerBoxRail", {0, 0, 1.5678f});
    add("fenceBrokenPost", {0, 0, 0.5f, 0, 0, std::numeric_limits<float>::quiet_NaN(), 0, 0, 1e9f});
    CHECK(lotshadow::fenceTop(scene, "fenceshortpost", "fenceShortRail") == 0.1978f);
    CHECK(lotshadow::fenceTop(scene, "", "fenceShortRail") == 0.1686f);
    CHECK(lotshadow::fenceTop(scene, "fenceFlowerBoxPost", "fenceFlowerBoxRail") == 1.16f);
    CHECK(lotshadow::fenceTop(scene, "missing", "fenceShortRail") == 0.0f);
    CHECK(lotshadow::fenceTop(scene, "fenceBrokenPost", "") == 0.5f);
}

void homeRaisesTheWallViewAndEndLowersIt() {
    app::LotView lot;
    app::Orbit orbit;
    const auto press = [&](std::int32_t param) {
        CHECK(lot.command({app::command::kNextWallMode, param}, orbit, false));
        return lot.wallMode();
    };
    lot.setWallMode(0);
    CHECK(press(-1) == 0);
    CHECK(press(1) == 1 && press(1) == 2 && press(1) == 3 && press(1) == 3);
    CHECK(press(-1) == 2);
}

} // namespace

// Lot objects' shadows on High: outdoors a picture from the sun takes the place of the model's
// shadow groups, indoors the groups stay, and object data 0x44 or a door's type change the choice.
void objectShadowsFollowTheGame() {
    using namespace ts2::scene::objectshadow;
    Facts pinball;
    pinball.type = 4;
    pinball.drawable = true;
    pinball.hasShadowGroups = true;
    CHECK(requested(pinball) == Kind::Sun);
    CHECK(resolved(requested(pinball), true, pinball) == Kind::Sun && !showsShadowGroups(Kind::Sun));
    CHECK(resolved(requested(pinball), false, pinball) == Kind::Quad && showsShadowGroups(Kind::Quad));

    Facts groups = pinball;
    groups.data68 = 2;
    CHECK(resolved(requested(groups), false, groups) == Kind::Quad);
    CHECK(resolved(requested(groups), true, groups) == Kind::None);
    Facts wall = groups;
    wall.data13 = 1;
    wall.data8 = 2;
    CHECK(resolved(requested(wall), true, wall) == Kind::Quad);

    Facts none = pinball;
    none.data68 = 1;
    CHECK(requested(none) == Kind::None && !showsShadowGroups(Kind::None));
    CHECK(resolved(requested(none), false, none) == Kind::None && resolved(requested(none), true, none) == Kind::None);
    Facts noneOnWall = wall;
    noneOnWall.data68 = 1;
    CHECK(requested(noneOnWall) == Kind::None);
    // One on top of a fence casts none.
    Facts onFence = pinball;
    onFence.data42 = 0x2000;
    CHECK(requested(onFence) == Kind::None);
    Facts live = pinball;
    live.data68 = 3;
    CHECK(resolved(requested(live), true, live) == Kind::Live);

    Facts door;
    door.type = 8;
    door.hasShadowGroups = true;
    CHECK(resolved(requested(door), true, door) == Kind::Quad);
    Facts noneDoor = door;
    noneDoor.data68 = 1;
    CHECK(requested(noneDoor) == Kind::None);
    door.hasShadowGroups = false;
    door.data68 = 1;
    CHECK(requested(door) == Kind::Model);
    Facts empty;
    empty.type = 4;
    empty.data68 = 1;
    CHECK(requested(empty) == Kind::Model);
    CHECK(isShadowGroup("GroundShadow") && isShadowGroup("westwallshadow") && !isShadowGroup("shadows"));

    // A pinball machine's picture camera matches the game's to 5 decimals.
    ts2::scene::Mesh pinballBox;
    pinballBox.primitives.emplace_back().positions = {-0.49132f, -0.45231f, -0.00479f, 0.49132f, 1.58297f, 2.04161f};
    const auto shot = picture(pinballBox, 0, 0, {-0.5570860f, -0.3713907f, 0.7427813f});
    const float game[12] = {0.34256f, -0.51385f, 0, 0.29049f, 0.303f, 0.202f, 0.32825f, -0.48069f, 0.19756f, 0.13171f, -0.26342f, 0.69444f};
    bool same = shot.has_value() && shot->size == 128;
    for (std::size_t i = 0; same && i < 12; ++i) {
        same = std::abs(shot->camera[i] - game[i]) < 2e-5f;
    }
    CHECK(same);

    // A broken model far bigger than any lot casts none.
    ts2::scene::Mesh huge;
    huge.primitives.emplace_back().positions = {-1e5f, -1e5f, 0, 1e5f, 1e5f, 1e5f};
    CHECK(!picture(huge, 0, 0, {-0.5570860f, -0.3713907f, 0.7427813f}).has_value());

    // The pictures fall only on outdoor floor quarters: a porch takes them, the room behind its wall
    // doesn't. Here a room fills x below 2 on the ground storey, cut along the diagonal of tile (1, 1).
    CHECK(quarterOf(0.1f, 0.5f) == 0 && quarterOf(0.5f, 0.1f) == 1 && quarterOf(0.9f, 0.5f) == 2 && quarterOf(0.5f, 0.9f) == 3);
    ts2::scene::Scene lot;
    lot.meshes.push_back(pinballBox);
    lot.lotSize = {4, 3};
    lot.groundLevel = 1;
    lot.roomAt = [](int storey, float x, float y) -> std::int16_t {
        return storey == 0 && (x < 1 || (x < 2 && y < 1) || (x < 2 && x - 1 < y - 1)) ? 1 : 0;
    };
    auto& plant = lot.instances.emplace_back();
    plant.shadow = Kind::Sun;
    plant.shadowMesh = 0;
    plant.level = 1;
    plant.transform = ts2::scene::Transform::at(3.5f, 1.5f, 0, 0);
    const Layout laid = layout(lot, {-0.5570860f, -0.3713907f, 0.7427813f});
    const auto& floors = laid.floors;
    const bool sized = laid.places.size() == 1 && floors.width == 4 && floors.height == 3 && floors.firstLevel == 1 && floors.levels == 1 &&
                       floors.quarters.size() == 12;
    CHECK(sized);
    if (sized) {
        CHECK(floors.quarters[0] == 0 && floors.quarters[3] == 0x0F && floors.quarters[2] == 0x0F);
        // Tile (1, 1): the quarters below its diagonal (y-low, x-high) are outdoors.
        CHECK(floors.quarters[5] == 0x06);
    }
    // Moved, the plant takes its shadow along on the picture it had. A new model or facing adds a
    // picture after it, and one hidden or taken away lays none.
    plant.transform = ts2::scene::Transform::at(2.5f, 1.5f, 0, 0);
    const Layout moved = laidAgain(lot, laid);
    CHECK(moved.pictures == laid.pictures && moved.places.size() == 1 && moved.places[0].instance == 0);
    CHECK(std::abs(moved.places[0].rect[0] + 1 - laid.places[0].rect[0]) < 1e-4f && moved.places[0].rect[2] == laid.places[0].rect[2]);
    CHECK(moved.floors.quarters == floors.quarters);
    const auto first = lot.instances[0];
    auto turned = first;
    turned.shadowFacing = 1;
    lot.instances.push_back(turned);
    const Layout two = laidAgain(lot, moved);
    CHECK(two.pictures.size() == 2 && two.pictures[0] == laid.pictures[0] && two.places.size() == 2);
    lot.instances[0].hidden = true;
    lot.instances[1].transform.m.fill(0.0f);
    const Layout cleared = laidAgain(lot, two);
    CHECK(cleared.places.empty() && cleared.pictures == two.pictures);
    lot.instances = {first};
    // No rooms known: no mask, and every floor takes the pictures.
    lot.roomAt = nullptr;
    CHECK(layout(lot, {-0.5570860f, -0.3713907f, 0.7427813f}).floors.levels == 0);
}

// The family picture's shadow: each Sim bounded by its joints' boxes in their own frames, the box
// framed as an object's, the Sims' picture sampled at texel corners and blurred, and laid where
// nothing covers the picture in full.
void familyPictureShadowFollowsTheGame() {
    using namespace ts2::scene;
    // Two vertices on joint 0, whose frame sits at x = 1, posed turned an eighth about z.
    Mesh mesh;
    mesh.skin.resize(1);
    mesh.skin[0].inverseBind.m = {1, 0, 0, -1, 0, 1, 0, 0, 0, 0, 1, 0};
    Primitive p;
    p.positions = {1, 0, 0, 2, 1, 1};
    p.joints = {0, 255, 255, 255, 0, 255, 255, 255};
    p.weights = {1, 0, 0, 0, 1, 0, 0, 0};
    mesh.primitives.push_back(p);
    const float c = std::sqrt(0.5f);
    Transform turn;
    turn.m = {c, -c, 0, 1, c, c, 0, 0, 0, 0, 1, 0};
    familyshadow::Box box;
    familyshadow::growByJoints(box, mesh, {turn * mesh.skin[0].inverseBind}, Transform::at(3, 0, 0, 0));
    // The joint's box [0, 1] x [0, 1] x [0, 1] turned about the joint: x from 1 - c to 1 + c.
    CHECK(std::abs(box.low[0] - (4 - c)) < 1e-5f && std::abs(box.high[0] - (4 + c)) < 1e-5f);
    CHECK(std::abs(box.low[1]) < 1e-5f && std::abs(box.high[1] - 2 * c) < 1e-5f && box.low[2] == 0 && box.high[2] == 1);
    // A Sim's mesh turned a quarter on the stage gets the box turned with it.
    familyshadow::Box turned;
    familyshadow::growByJoints(turned, mesh, {mesh.skin[0].inverseBind.rigidInverse() * mesh.skin[0].inverseBind},
                               Transform::at(0, 0, 0, 3.14159265f / 2));
    CHECK(std::abs(turned.low[0] + 1) < 1e-5f && std::abs(turned.high[0]) < 1e-5f && std::abs(turned.low[1] - 1) < 1e-5f);

    // Framed as an object box along the material's light.
    const auto light = familyshadow::camera(box);
    const auto object = objectshadow::boxCamera(box.low, box.high, familyshadow::kToLight);
    CHECK(light && object && *light == *object);
    CHECK(!familyshadow::camera(familyshadow::Box{}));

    // A triangle over the left half of the picture covers the texels whose corners it holds.
    std::array<float, 16> flat{};
    flat[0] = 1;
    flat[5] = 1;
    flat[10] = 1;
    flat[15] = 1;
    const auto half = familyshadow::coverage({-1, -2, 0, 0, -2, 0, 0, 4, 0, -1, -2, 0, -1, 4, 0, 0, 4, 0}, flat);
    CHECK(half.size() == 128 * 128 && half[0] == 1 && half[63] == 1 && half[64] == 1 && half[65] == 0 && half[127 * 128 + 10] == 1);
    // The blur spreads one texel over 5 x 5 and loses none of it.
    std::vector<float> one(128 * 128, 0.0f);
    one[60 * 128 + 60] = 1;
    const auto soft = familyshadow::blurred(one);
    float sum = 0;
    for (float v : soft) {
        sum += v;
    }
    CHECK(std::abs(sum - 1) < 1e-5f && soft[58 * 128 + 58] > 0 && soft[57 * 128 + 60] == 0);

    // Looking straight down on a floor the shadow covers: only the pixels not covered in full darken.
    Image picture;
    picture.width = picture.height = 4;
    picture.rgba.assign(64, 0);
    picture.rgba[0] = 200;
    picture.rgba[3] = 255;
    picture.rgba[4] = 100;
    picture.rgba[7] = 128;
    std::vector<float> full(128 * 128, 1.0f);
    familyshadow::lay(picture, {0, 0, 5}, {0, 0, 0}, {0, 1, 0}, 0.5f, flat, full);
    CHECK(picture.rgba[0] == 200 && picture.rgba[3] == 255);
    CHECK(picture.rgba[4] == 50 && picture.rgba[7] == 192 && picture.rgba[11] == 128 && picture.rgba[8] == 0);
}

void movingShadowsFollowTheirObject() {
    using namespace ts2::scene;
    Mesh box;
    Primitive part;
    part.positions = {-0.5f, -0.5f, 0, 0.5f, 0.5f, 1};
    box.primitives.push_back(part);
    const std::array<float, 3> sun{1, 0, 1};
    const auto here = objectshadow::liveCamera(box, Transform::at(4, 5, 0, 0), {}, 0, sun);
    const auto there = objectshadow::liveCamera(box, Transform::at(6, 5, 2, 0), {1, 0, 0}, 2, sun);
    CHECK(here && there);
    const auto shown = [](const std::array<float, 16>& m, float x, float y, float z, std::size_t r) {
        return m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3];
    };
    for (std::size_t r = 0; r < 3; ++r) {
        CHECK(std::abs(shown(*here, 4.25f, 5.5f, 1, r) - shown(*there, 7.25f, 5.5f, 3, r)) < 1e-4f);
    }
    CHECK(std::abs(shown(*here, 4, 5, 0.5f, 0)) < 1e-4f);
    box.primitives[0].positions = {-0.1f, -0.1f, -2, 0.1f, 0.1f, 0};
    const auto hanging = objectshadow::liveCamera(box, Transform::at(4, 5, 3, 0), {}, 3, sun);
    CHECK(hanging && std::abs(shown(*hanging, 4, 5, 2, 0)) < 1e-4f && std::abs(shown(*hanging, 4, 5, 1, 1)) < 1);
    CHECK(!objectshadow::liveCamera(Mesh{}, Transform::at(4, 5, 0, 0), {}, 0, sun));
    CHECK(objectshadow::inForce(objectshadow::Kind::Live, {}, {true, false, true}) == objectshadow::Kind::None);
}

// Sims' projected shadows: the blur shares 255 between its taps, the colour is the game's by day and
// at night, to the byte, and the picture frames the Sim as the game does.
void simShadowsFollowTheGame() {
    using namespace ts2::scene;
    int sum = 0;
    for (int i = -2; i <= 2; ++i) {
        for (int j = -2; j <= 2; ++j) {
            sum += simshadows::blurWeight(i, j, 2);
        }
    }
    CHECK(sum == 255 && simshadows::blurWeight(-2, -2, 2) == 10 && simshadows::blurWeight(1, 2, 2) == 10 && simshadows::blurWeight(2, -2, 2) == 11);
    CHECK(simshadows::blurWeight(3, 0, 2) == 0);

    windowlight::Daylight day;
    day.sky = {0.5f, 0.5f, 0.5f};
    day.outdoorLights = {{{0.97f, 0.94f, 0.83f}, 2, {0.540914f, 0.432731f, 0.721218f}},
                         {{0.8f, 0.8f, 0.73f}, 0.5f, {-0.540914f, -0.432731f, 0.721218f}},
                         {{1, 0.8f, 0.9f}, 0.5f, {0.57735f, 0.57735f, -0.57735f}}};
    day.outdoorStrength = 0.9f;  // plays no part
    const auto byDay = simshadows::shade(day, 0.73f);
    CHECK(std::lround(byDay[0] * 255) == 0xCB && std::lround(byDay[1] * 255) == 0xC8 && std::lround(byDay[2] * 255) == 0xB6);
    windowlight::Daylight night;
    night.sky = {0.25f * 0.75f, 0.25f * 0.75f, 0.3f * 0.75f};
    const float l = std::sqrt(1.5f * 1.5f + 1 + 4), k = std::sqrt(1.5f * 1.5f + 1 + 1);
    night.outdoorLights = {{{0.45f, 0.45f, 1}, 0.6f, {-1.5f / l, -1 / l, 2 / l}}, {{0.25f, 0.25f, 1}, 0.6f, {1.5f / k, 1 / k, 1 / k}}};
    const auto atNight = simshadows::shade(night, 0.4f);
    CHECK(std::lround(atNight[0] * 255) == 0xDB && std::lround(atNight[1] * 255) == 0xDB && std::lround(atNight[2] * 255) == 0xD4);

    // The night sun (z 0.743): the root in the middle, its up axis scaled 2 / 3.05 and shifted -0.22,
    // as the game's own picture camera. The near end is 8 toward the sun.
    const auto m = simshadows::camera({-1.5f, -1, 2}, {10, 20, 1});
    auto at = [&](float x, float y, float z, int r) { return m[r * 4] * x + m[r * 4 + 1] * y + m[r * 4 + 2] * z + m[r * 4 + 3]; };
    CHECK(std::abs(at(10, 20, 1, 0)) < 1e-5f && std::abs(at(10, 20, 1, 1) + 0.2205f) < 1e-3f && std::abs(at(10, 20, 1, 2) - 8.0f / 9) < 1e-5f);
    CHECK(std::abs(at(10, 20, 2, 1) - at(10, 20, 1, 1) - 0.4387f) < 1e-3f);
    CHECK(std::abs(at(10 - 1.5f * 8 / l, 20 - 8 / l, 1 + 2 * 8 / l, 2)) < 1e-5f);

    // Indoors: the game's quad reaches 0.953 across and 0.596 ahead of its middle (its size short of
    // the 3-texel blur at each edge), and the picture looks straight down, turned with the Sim.
    CHECK(std::abs(simshadows::kQuadWidth / 2 * simshadows::kQuadShown - 0.953f) < 1e-3f);
    CHECK(std::abs(simshadows::kQuadDepth / 2 * simshadows::kQuadShown - 0.596f) < 1e-3f);
    const auto quad = simshadows::indoorQuad({10, 20, 1}, {-2, 0, 0});  // a Sim facing -x
    auto onQuad = [&](float x, float y, int r) { return quad[r * 4] * x + quad[r * 4 + 1] * y + quad[r * 4 + 3]; };
    CHECK(std::abs(onQuad(10 - 0.125f, 20, 0)) < 1e-5f && std::abs(onQuad(10 - 0.125f, 20, 1)) < 1e-5f);
    CHECK(std::abs(onQuad(10 - 0.125f - 0.625f, 20 + 1, 0) - 1) < 1e-5f && std::abs(onQuad(10 - 0.125f - 0.625f, 20 + 1, 1) - 1) < 1e-5f);
    const auto down = simshadows::indoorCamera({10, 20, 1}, {-2, 0, 0});
    auto inPicture = [&](float x, float y, float z, int r) { return down[r * 4] * x + down[r * 4 + 1] * y + down[r * 4 + 2] * z + down[r * 4 + 3]; };
    CHECK(std::abs(inPicture(10 - 0.125f, 20, 1.005f, 0)) < 1e-5f && std::abs(inPicture(10 - 0.125f, 20, 1.005f, 1)) < 1e-5f);
    CHECK(std::abs(inPicture(10 - 0.125f - 0.7f, 20 + 0.7f, 1, 0) - 1) < 1e-5f && std::abs(inPicture(10 - 0.125f - 0.7f, 20 + 0.7f, 1, 1) - 1) < 1e-5f);
    CHECK(std::abs(inPicture(10, 20, 9.005f, 2)) < 1e-5f && std::abs(inPicture(10, 20, 0.005f, 2) - 1) < 1e-5f);
}

void wallsStandInALampsWay() {
    using namespace ts2::scene;
    // Room 3 on the ground storey: a partition along y = 5 from x = 2 to 6, and a wall along x = 0.
    auto blockers = std::make_shared<LightBlockers>();
    const std::pair<std::int16_t, int> room3{std::int16_t{3}, 0};
    blockers->walls[room3] = {{2, 5, 6, 5}, {0, 0, 0, 10}};
    // A lamp below the partition sees its own side, nothing behind the middle of it and part past its end.
    CHECK(blockers->seen(0, 3, 4, 3, 4, 4) == 1);
    CHECK(blockers->seen(0, 3, 4, 3, 4, 7) == 0);
    const float edge = blockers->seen(0, 3, 5.8f, 4.5f, 6.6f, 5.5f);
    CHECK(edge > 0 && edge < 1);
    // Other rooms, other levels and outdoors are not in the way.
    CHECK(blockers->seen(0, 4, 4, 3, 4, 7) == 1 && blockers->seen(1, 3, 4, 3, 4, 7) == 1);
    CHECK(!blockers->seesInRoom(3, 4, 3, 4, 7) && blockers->seesInRoom(3, 4, 3, 4, 4) && blockers->seesInRoom(0, 4, 3, 4, 7));
    const float none = std::nanf("");
    blockers->floors.push_back({3, 2, {none, 3, 3, none, 3, 3}});
    CHECK(blockers->floorBetween({1.5f, 0.5f, 2}, {2.5f, 0.5f, 5}) && blockers->floorBetween({1.5f, 0.5f, 5}, {2.5f, 0.5f, 1}));
    CHECK(!blockers->floorBetween({0.5f, 0.5f, 2}, {0.5f, 1.5f, 5}) && !blockers->floorBetween({1.5f, 0.5f, 5}, {2.5f, 0.5f, 2.9f}));
    CHECK(blockers->floorBetween({1.5f, 0.5f, 2.9f}, {2.5f, 0.5f, 5}) && !blockers->floorBetween({1.5f, 0.5f, 2.9f}, {2.5f, 0.5f, 1}));
    CHECK(!blockers->floorBetween({9, 0.5f, 2}, {9, 0.5f, 5}) && !blockers->floorBetween({1.5f, 0.5f, none}, {2.5f, 0.5f, 5}));
    // A wall lamp on the wall along x = 0 lights the room on its side.
    CHECK(blockers->seen(0, 3, 0.3f, 2, 3, 2) == 1);
    CHECK(blockers->seen(0, 3, 4, 3, std::nanf(""), 7) == 1);

    // The far face of the partition takes no light from the lamp, with the blockers only.
    walllight::Walls walls;
    walllight::Run run;
    run.room = 3;
    for (int i = 0; i < 4; ++i) {
        walllight::Segment s;
        s.x0 = 6.0f - static_cast<float>(i);
        s.x1 = s.x0 - 1;
        s.y0 = s.y1 = 5;
        run.segments.push_back(s);
    }
    walls.runs.push_back(run);
    LightSource lamp;
    lamp.room = 3;
    lamp.x0 = 6.2f;
    lamp.x1 = 7.2f;
    lamp.y0 = 2.5f;
    lamp.y1 = 3.5f;
    lamp.color = {1, 1, 1};
    lamp.wallIntensity = 1;
    lamp.falloff = 0.5f;
    std::set<int> changed;
    CHECK(walllight::lightFromSources(walls, {lamp}, {}, changed) && changed.empty());
    lamp.y0 = 5.5f;
    lamp.y1 = 6.5f;
    lamp.blockers = blockers;
    blockers->walls[room3].push_back({6, 5, 6, 8});
    CHECK(walllight::lightFromSources(walls, {lamp}, {}, changed) && changed.empty());
    lamp.blockers.reset();
    CHECK(walllight::lightFromSources(walls, {lamp}, {}, changed) && changed.size() == 1);
}

std::vector<Test> lightingTests() {
    return {
        {"Rooms are closed to the sun above", roomsAreClosedToTheSunAbove},
        {"Per-pixel lights follow the shader scripts", perPixelLightsFollowTheShaderScripts},
        {"Corners behind curved pool walls are blended", cornersBehindCurvedPoolWallsAreBlended},
        {"Incidence maps follow the game", incidenceMapsFollowTheGame},
        {"Floor light spreads and fades as the game's", floorLightSpreadsAndFades},
        {"Floor light follows a spot lamp's beam", floorLightFollowsASpotBeam},
        {"Floor light grid is built as the game builds it", lightGridIsBuiltAsTheGame},
        {"Wall runs are laid out as the game lays them out", wallRunsAreLaidOutAsTheGame},
        {"Wall texels and corners are finished as the game finishes them", wallTexelsAndCornersAreFinishedAsTheGame},
        {"Lamps give the game's floor and wall light records", lampsGiveTheGamesRecords},
        {"Portals are built as the game builds them", portalsAreBuiltAsTheGame},
        {"Lot lighting is worked out as the game works it out", lotLightingIsWorkedOutAsTheGame},
        {"Lot lighting state follows the clock as in the game", lotLightingStateFollowsTheClock},
        {"Light-map texels are written as the game writes them", lightMapTexelsAreWrittenAsTheGame},
        {"The lot's sun shadow is cast as the game casts it", lotSunShadowIsCastAsTheGame},
        {"Floors hide the storeys below", floorsHideTheStoreysBelow},
        {"Drawn walls and roofs are in the way", drawnWallsAndRoofsAreInTheWay},
        {"Wall light fades along and up the walls as the game's", wallLightFadesAlongAndUp},
        {"Room light matches the game", roomLightMatchesTheGame},
        {"Window light matches the game", windowLightMatchesTheGame},
        {"Indoor light stays safe on bad data", indoorLightStaysSafeOnBadData},
        {"neighborhood light map looks up normals", neighborhoodLightMapLooksUpNormals},
        {"large plants darken the ground under them", largePlantsDarkenTheGroundUnderThem},
        {"lot view leaves out the neighborhood's own markers", lotViewLeavesOutTheNeighborhoodsOwnMarkers},
        {"lot view shares the neighborhood's parts", lotViewSharesTheNeighborhoodsParts},
        {"lot view's margin ends with the neighborhood", lotViewMarginEndsWithTheNeighborhood},
        {"wall shadow groups go by name", wallShadowGroupsGoByName},
        {"wall shadows show against walls", wallShadowsShowAgainstWalls},
        {"position boxes match one vertex at a time", positionBoxesMatchOneVertexAtATime},
        {"unused light sets are dropped", unusedLightSetsAreDropped},
        {"a fade goes on from the light seen", aFadeGoesOnFromTheLightSeen},
        {"things fade into their new lights", thingsFadeIntoTheirNewLights},
        {"blends in bands match whole blends", blendsInBandsMatchWholeBlends},
        {"objects get the sun the buildings leave them", objectsGetTheSunTheBuildingsLeaveThem},
        {"objects in rooms get their room's lights", objectsInRoomsGetTheirRoomsLights},
        {"door and window parts in rooms get the floor light under them", doorAndWindowPartsInRoomsGetTheFloorLightUnderThem},
        {"objects get the window lights of their room", objectsGetTheWindowLightsOfTheirRoom},
        {"objects outdoors get the outdoor lamps and windows", objectsOutdoorsGetTheOutdoorLampsAndWindows},
        {"cutscene lamps light only their things", cutsceneLampsLightOnlyTheirThings},
        {"a cutscene's clip moves and dims its lights", aCutscenesClipMovesAndDimsItsLights},
        {"Sim shadows follow the game", simShadowsFollowTheGame},
        {"moving shadows follow their object", movingShadowsFollowTheirObject},
        {"The family picture's shadow follows the game", familyPictureShadowFollowsTheGame},
        {"object shadows follow the game", objectShadowsFollowTheGame},
        {"ground normals use the lot's own triangles", groundNormalsUseTheLotsOwnTriangles},
        {"drawn ground normals follow the drawn slope", drawnGroundNormalsFollowTheDrawnSlope},
        {"fences cast from their models' top", fencesCastFromTheirModelsTop},
        {"walls stand in a lamp's way when lights follow their type", wallsStandInALampsWay},
        {"Home raises the wall view and End lowers it", homeRaisesTheWallViewAndEndLowersIt},
    };
}
