// Building and viewing scenes: lots, Sims, rigs, roofs, walls and views.
#include <numbers>
#include <cstring>
#include "render/math.hpp"
#include "content/covering_catalog.hpp"
#include "formats/dbpf_writer.hpp"
#include "formats/dxt_mips.hpp"
#include "test_support.hpp"

#include "../app/camera_height.hpp"
#include "../app/free_camera.hpp"
#include "../app/object_materials.hpp"
#include "../app/sale_look.hpp"
#include "scene/cas_picture.hpp"
#include "scene/censor.hpp"
#include "scene/composite_blocks.hpp"
#include "scene/rig_layers.hpp"
#include "scene/hair_swing.hpp"
#include "scene/pick.hpp"
#include "scene/pie_head.hpp"
#include "scene/face_sliders.hpp"
#include "scene/pet_coat.hpp"
#include "scene/pet_shape.hpp"
#include "scene/sim_builder.hpp"
#include "scene/neighborhood_scene.hpp"
#include "scene/object_fade.hpp"
#include "scene/prop_fade.hpp"
#include "scene/friend_arc.hpp"
#include "scene/clock_hands.hpp"
#include "scene/create_sim_camera.hpp"
#include "scene/platform_turn.hpp"
#include "scene/edit_history.hpp"
#include "scene/hood_drift.hpp"
#include "scene/car_routes.hpp"
#include "scene/effect_models.hpp"
#include "scene/model_particles.hpp"
#include "scene/pool_ripples.hpp"
#include "scene/pool_water.hpp"
#include "scene/effect_player.hpp"
#include "scene/effect_collision.hpp"
#include "scene/object_effects.hpp"
#include "scene/particle_emitter.hpp"
#include "scene/particle_quads.hpp"
#include "scene/look_at.hpp"
#include "sim/look_at.hpp"
#include "scene/scene_ray.hpp"
#include "scene/terrain_water.hpp"
#include "scene/curved_pool.hpp"
#include "scene/ground_holes.hpp"
#include "scene/lot_parts.hpp"
#include "scene/auto_roof.hpp"
#include "scene/roof_plan.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_scene_builder.hpp"
#include "scene/lot_shadow.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/instance_merge.hpp"
#include "scene/imposter_bake.hpp"
#include "scene/house_light.hpp"
#include "scene/imposter_cache.hpp"
#include "scene/imposter_layout.hpp"
#include "scene/sim_subdivide.hpp"
#include "scene/lit_ground.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <random>

namespace {

// A particle system of one cycle a second that starts its particles still, at the origin, with a life of 10.
ts2::effects::ParticleBlock stillParticles(std::uint64_t flags, float count) {
    ts2::effects::ParticleBlock b;
    b.flags = flags;
    b.life = {10, 10};
    b.delay = {-1, -1};
    b.gap = {-1, -1};
    b.directionLow = b.directionHigh = {0, 0, 1};
    b.count.values = {count};
    b.interval = 1;
    return b;
}

bool near(float a, float b, float within = 1e-4f) { return std::fabs(a - b) <= within; }

// A part playing particle block `index`, facing along the axes.
ts2::effects::Component particlePart(std::int32_t index) {
    ts2::effects::Component c;
    c.type = 1;
    c.index = index;
    c.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    return c;
}

// A file with one effect called `name`, as its levels' records.
void addEffect(ts2::effects::File& file, const std::string& name, ts2::effects::VisualEffect effect) {
    if (effect.level == 0) {
        effect.level = 1;
    }
    file.names[name].push_back(static_cast<std::uint32_t>(file.effects.size()));
    file.effects.push_back(std::move(effect));
}

std::size_t systemsPlaying(const ts2::scene::EffectPlayer& player) {
    std::size_t n = 0;
    player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { n += emitter.running(); });
    return n;
}

namespace pet = ts2::scene::pet;

pet::Group petGroup(std::vector<float> positions, std::vector<std::uint32_t> ids) {
    pet::Group g;
    g.positions = std::move(positions);
    g.ids = std::move(ids);
    return g;
}

void petStepsComeFromTheAgeData() {
    const std::map<std::string, std::string> aged{{"numpsd", "3"},
                                                  {"psd0", "arch:1:0.5"},
                                                  {"psd1", "body;snout;:3:0"},
                                                  {"psd2", "broken"},
                                                  {"coatshapemod", "fur"},
                                                  {"coatshapemodamt", "0.25"}};
    const auto sculpt = pet::readSculpt(aged);
    const auto& steps = sculpt.steps;
    CHECK(steps.size() == 2);
    CHECK(steps[0].kind == pet::Step::Kind::BaseShape && steps[0].target == "arch" && steps[0].amount == 0.5);
    CHECK(steps[1].kind == pet::Step::Kind::Regions && steps[1].target == "body;snout;");
    CHECK(sculpt.coatShape == "fur" && sculpt.coatAmount == 0.25);
    CHECK(pet::readSculpt({{"numpsd", "99999999"}}).steps.empty());
}

void petStepsMayUseSemicolons() {
    const auto steps = pet::readSculpt({{"numpsd", "3"}, {"psd0", "slider;2;-1.000000"}, {"psd1", "no separator"}, {"psd2", "body;snout;"}}).steps;
    CHECK(steps.size() == 1);
    CHECK(!steps.empty() && steps[0].kind == pet::Step::Kind::ModifierAway && steps[0].target == "slider" && steps[0].amount == -1);
}

void petStepsNamingEveryRegionMeanTheWholePart() {
    const auto sculpt = pet::readSculpt({{"numpsd", "4"},
                                         {"psd0", "m:4:1"},
                                         {"psd1", "snout;:3:1"},
                                         {"psd2", "body;brow;eyes;cranium;snout;:3:1"},
                                         {"psd3", "a:1:1"}});
    CHECK(sculpt.steps.size() == 4 && sculpt.steps[1].target == "snout;" && sculpt.steps[2].target.empty());
    CHECK(pet::readSculpt({{"numpsd", "1"}, {"psd0", "brow;eyes;cranium;snout;neck;:3:1"}}).steps.at(0).target == "brow;eyes;cranium;snout;neck;");
    const pet::Part base{petGroup({0, 0, 0}, {1})}, target{petGroup({1, 0, 0}, {1})}, moved{petGroup({0, 5, 0}, {1})};
    pet::PartShapes shapes;
    shapes.regionMasks["snout"] = nullptr;
    shapes.regionMasks["body"] = nullptr;
    shapes.baseShapes["a"].mesh = &target;
    shapes.modifiers["m"] = {{3, 1, 1, {&moved, nullptr}}};
    CHECK(pet::replaySteps(base, sculpt, shapes)[0].positions == target[0].positions);
}

void petCoatPicksLayersByGroupName() {
    CHECK(pet::coatKindOf("face", false) == pet::CoatKind::Head);
    CHECK(pet::coatKindOf("ears", false) == pet::CoatKind::Head);
    CHECK(pet::coatKindOf("tail", false) == pet::CoatKind::Body);
    CHECK(pet::coatKindOf("teethtongue", false) == pet::CoatKind::Body);
    CHECK(pet::coatKindOf("futaillongbrushalpha5", false) == pet::CoatKind::Tail);
    CHECK(pet::coatKindOf("leyes", false) == pet::CoatKind::Body);
    CHECK(pet::coatKindOf("leyes", true) == pet::CoatKind::SecondEye);
    CHECK(pet::coatKindOf("collar", false) == pet::CoatKind::None);
    CHECK(pet::isSeeThrough("bodyfurcards7") && pet::isSeeThrough("dutailbrushalpha3"));
    CHECK(!pet::isSeeThrough("tail") && !pet::isSeeThrough("body"));
}

void petCoatNameListsItsLayers() {
    const pet::CoatLayer under{{"brown", "", {}}, {}, 255}, over{{"red", "", {}}, {"stripes", "", {}}, 48};
    CHECK(pet::compositeName({under, over}) == "_brown_red@48stripes-diffuse");
}

void petBaseShapesPullByIdWithinRegions() {
    const pet::Part base{petGroup({0, 0, 0, 1, 0, 0}, {7, 8})};
    const pet::Part target{petGroup({1, 2, 0, 0, 0, 4}, {8, 7})};
    pet::Group mask = petGroup({0, 0, 0, 0, 0, 0}, {7, 8});
    mask.alpha = {1.0f, 0.5f};
    const pet::Part masks{mask};
    pet::PartShapes shapes;
    shapes.baseShapes["a"].mesh = &target;
    shapes.regionMasks["snout"] = &masks;
    const std::vector<pet::Step> steps{{pet::Step::Kind::Regions, "Snout;", 0}, {pet::Step::Kind::BaseShape, "a", 0.5}};
    const auto out = pet::replaySteps(base, {steps, {}, 0}, shapes);
    CHECK(out[0].positions == std::vector<float>({0, 0, 2, 1, 0.5f, 0}));
    const std::vector<pet::Step> missing{{pet::Step::Kind::Regions, "nomask;", 0}, {pet::Step::Kind::BaseShape, "a", 1}};
    CHECK(pet::replaySteps(base, {missing, {}, 0}, shapes)[0].positions == std::vector<float>({0, 0, 4, 1, 2, 0}));
    shapes.regionMasks["snout"] = nullptr;
    CHECK(pet::replaySteps(base, {steps, {}, 0}, shapes)[0].positions == base[0].positions);
    const pet::Part noMesh;
    shapes.regionMasks["snout"] = &noMesh;
    CHECK(pet::replaySteps(base, {steps, {}, 0}, shapes)[0].positions == std::vector<float>({0, 0, 2, 1, 1, 0}));
    shapes.regionMasks["brow"] = &masks;
    const std::vector<pet::Step> both{{pet::Step::Kind::Regions, "snout;brow;", 0}, {pet::Step::Kind::BaseShape, "a", 0.5}};
    CHECK(pet::replaySteps(base, {both, {}, 0}, shapes)[0].positions == std::vector<float>({0, 0, 2, 1, 0.5f, 0}));
    shapes.modifiers["fur"] = {{3, 1, 1, {&target, nullptr}}};
    CHECK(pet::replaySteps(base, {missing, "fur", 0.5}, shapes)[0].positions == std::vector<float>({0, 0, 6, 1, 3, 0}));
    shapes.baseShapes["a"].mesh = nullptr;
    CHECK(pet::replaySteps(base, {missing, {}, 0}, shapes)[0].positions == base[0].positions);
}

void petModifiersSplitTheirSlider() {
    const pet::Part base{petGroup({0, 0, 0, 1, 1, 1}, {1, 2})};
    const pet::Part down{petGroup({0, 0, -1, 1, 1, 1.00005f}, {1, 2})};
    const pet::Part up{petGroup({0, 0, 2, 1, 1, 1}, {1, 2})};
    pet::PartShapes shapes;
    shapes.modifiers["m"] = {{1, 1, 1, {&down, nullptr}}, {2, 1, 1, {&up, nullptr}}};
    const std::vector<pet::Step> steps{{pet::Step::Kind::Modifier, "m", 0.5}, {pet::Step::Kind::Modifier, "m", -1}};
    const auto out = pet::replaySteps(base, {steps, {}, 0}, shapes);
    CHECK(out[0].positions == std::vector<float>({0, 0, -0.5f, 1, 1, 1}));
    const std::vector<pet::Step> away{{pet::Step::Kind::ModifierAway, "m", 0.5}};
    CHECK(pet::replaySteps(base, {away, {}, 0}, shapes)[0].positions == std::vector<float>({0, 0, 0.5f, 1, 1, 1}));
    shapes.modifiers["m"][0].shape.mesh = &base;
    CHECK(pet::replaySteps(base, {away, {}, 0}, shapes)[0].positions == std::vector<float>({0, 0, -1, 1, 1, 1}));
}

void petSlidersStopAtARecordWithoutAMesh() {
    const pet::Part base{petGroup({0, 0, 0}, {1})}, down{petGroup({0, 0, -1}, {1})}, up{petGroup({0, 0, 2}, {1})};
    const auto moved = [&](const std::vector<pet::ModifierRecord>& records, double amount) {
        pet::PartShapes shapes;
        shapes.modifiers["m"] = records;
        return pet::replaySteps(base, {{{pet::Step::Kind::Modifier, "m", amount}}, {}, 0}, shapes)[0].positions[2];
    };
    const pet::ModifierRecord negative{1, 1, 1, {&down, nullptr}}, positive{2, 1, 1, {&up, nullptr}}, broken{2, 1, 1, {}};
    CHECK(moved({broken, positive}, 1) == 0);
    CHECK(moved({positive}, 1) == -2);
    CHECK(moved({positive, {1, 1, 1, {}}}, 1) == 0);
    CHECK(moved({negative, broken, positive}, -1) == -1);
    CHECK(moved({positive, broken, negative}, 1) == 2);
}

void petPartsMeetAtTheirSeams() {
    pet::Group a = petGroup({0, 0, 0, 2, 0, 0, 0, 1, 0}, {1, 2, 3});
    a.seams = {0, 5, 0};
    a.indices = {0, 1, 2};
    pet::Group b = petGroup({4, 0, 0, 9, 9, 9}, {1, 2});
    b.seams = {5, 6};
    b.indices = {0, 1, 0};
    pet::Part pa{a}, pb{b};
    pet::Part* parts[] = {&pa, &pb};
    pet::glueParts(parts);
    CHECK(pa[0].positions == std::vector<float>({0, 0, 0, 10.0f / 3, 0, 0, 0, 1, 0}));
    CHECK(pb[0].positions == std::vector<float>({10.0f / 3, 0, 0, 9, 9, 9}));
}

void petJointsMoveWithTheirRegion() {
    const pet::Part base{petGroup({0, 0, 0}, {1})}, target{petGroup({1, 0, 0}, {1})};
    const pet::Joints start{{"jaw_grip", {{0, 0, 0}, {0, 0, 0, 1}}}, {"headtarget_surface", {{0, 0, 0}, {0, 0, 0, 1}}}};
    const pet::Joints moved{{"jaw_grip", {{2, 0, 0}, {0, 0, 1, 0}}}, {"headtarget_surface", {{2, 0, 0}, {0, 0, 0, 1}}}};
    pet::PartShapes shapes;
    shapes.regionMasks["snout"] = nullptr;
    shapes.baseShapes["a"] = {&target, &moved};
    pet::Joints joints = start;
    pet::replaySteps(base, {{{pet::Step::Kind::Regions, "snout;", 0}, {pet::Step::Kind::BaseShape, "a", 0.5}}, {}, 0}, shapes, &joints);
    CHECK(joints["jaw_grip"].translation[0] == 1 && joints["headtarget_surface"].translation[0] == 0);
    CHECK(near(joints["jaw_grip"].rotation[2], std::numbers::sqrt2_v<float> / 2) && near(joints["jaw_grip"].rotation[3], std::numbers::sqrt2_v<float> / 2));
    joints = start;
    pet::replaySteps(base, {{{pet::Step::Kind::Regions, "Snout;", 0}, {pet::Step::Kind::BaseShape, "a", 0.5}}, {}, 0}, shapes, &joints);
    CHECK(joints["jaw_grip"].translation[0] == 0);
    CHECK(pet::jointRegion("jaw") == "snout" && pet::jointRegion("l_earbase_trans") == "cranium" && pet::jointRegion("head_grip").empty());
}

void petNormalsAreMeansAtSeams() {
    pet::Group a = petGroup({0, 0, 0, 1, 0, 0, 0, 1, 0}, {1, 2, 3});
    a.seams = {5, 0, 0};
    a.indices = {0, 1, 2};
    pet::Group b = petGroup({0, 0, 0, 0, 1, 0, 0, 0, 1}, {1, 2, 3});
    b.seams = {5, 0, 0};
    b.indices = {0, 1, 2};
    pet::Part pa{a}, pb{b};
    pet::Part* parts[] = {&pa, &pb};
    pet::remakeNormals(parts);
    const float up = pa[0].normals[5], out = pb[0].normals[3];
    CHECK(std::abs(up) == 1 && std::abs(out) == 1);
    CHECK(pa[0].normals[0] == out / 2 && pa[0].normals[1] == 0 && pa[0].normals[2] == up / 2);
    pet::Group plain;
    plain.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    plain.indices = {0, 1, 2};
    pet::Part teeth{plain};
    pet::Part* alone[] = {&teeth};
    pet::remakeNormals(alone);
    CHECK(teeth[0].normals.size() == 9 && std::abs(teeth[0].normals[8]) == 1);
}

void petOverlaysJoinWhereTheyMeet() {
    pet::Group a = petGroup({0, 0, 0, 3, 0, 0}, {}), b = petGroup({6, 0, 0}, {});
    a.normals = {1, 0, 0, 0, 0, 1};
    b.normals = {0, 0, -1};
    a.seams = {0, 5};
    b.seams = {5};
    pet::Part pa{a}, pb{b};
    pet::Part* parts[] = {&pa, &pb};
    pet::joinOverlays(parts);
    CHECK(pa[0].positions == std::vector<float>({0, 0, 0, 4.5f, 0, 0}) && pb[0].positions == std::vector<float>({4.5f, 0, 0}));
    CHECK(pa[0].normals == std::vector<float>({1, 0, 0, 0, 0, 0}));
}

void petOverlaysFollowTheirPart() {
    pet::Group g = petGroup({0, 0, 0, 1, 0, 0}, {1, 2});
    g.normals = {0, 0, 1, 0, 0, 1};
    const pet::Part base{g};
    g.positions = {0, 0, 1, 1, 0, 3};
    g.normals = {1, 0, 0, 0, 1, 0};
    const pet::Part built{g};
    pet::Group cards = petGroup({0, 0, 0, 1, 0, 0, 0.4f, 0, 1}, {});
    cards.normals = {0, 0, 1, 1, 0, 0, 0, 1, 0};
    pet::Group teeth = petGroup({0.4f, 0, 1.1f}, {9});
    teeth.name = "teeth";
    teeth.normals = {0, 0, 1};
    pet::Part baseWithTeeth = base, builtWithTeeth = built;
    baseWithTeeth.push_back(teeth);
    teeth.positions = {9, 9, 9};
    builtWithTeeth.push_back(teeth);
    const auto out = pet::followPart({cards}, baseWithTeeth, builtWithTeeth);
    CHECK(out[0].positions == std::vector<float>({0, 0, 1, 1, 0, 3, 0.4f, 0, 3}));
    CHECK(out[0].normals == std::vector<float>({1, 0, 0, 1, 0, 0, 0, 1, 0}));
    CHECK(pet::followPart({cards}, baseWithTeeth, builtWithTeeth, {}, false)[0].normals == cards.normals);
}

void petOverlayMasksTieSomePoints() {
    pet::Group g = petGroup({0, 0, 0, 1, 0, 0}, {1, 2});
    g.normals = {0, 0, 1, 0, 0, 1};
    const pet::Part base{g};
    g.positions = {0, 0, 1, 1, 0, 3};
    const pet::Part built{g};
    const pet::Part collar{petGroup({0, 0, 0, 0.5f, 0, 0}, {}), petGroup({1, 0, 0}, {})};
    pet::Group mask = petGroup({0, 0, 0, 0.5f, 0, 0}, {});
    mask.alpha = {1.0f, 0.25f};
    auto out = pet::followPart(collar, base, built, {mask});
    CHECK(out[0].positions == std::vector<float>({0, 0, 1, 0.5f, 0, 1}) && out[1].positions == std::vector<float>({1, 0, 1}));
    mask.alpha = {0.5f, 0.25f};
    out = pet::followPart(collar, base, built, {mask});
    CHECK(out[0].positions == pet::followPart(collar, base, built)[0].positions && out[1].positions == std::vector<float>({1, 0, 3}));
}

// A model part shows from its start until it is stopped, where its effect is, tinted by the effect's
// messages times its block's colour and alpha.
void friendArcsSpanTheTwoHomes() {
    const auto arc = ts2::scene::friendArc({0, 0, 10}, {400, 0, 30}, 3);
    const auto& at = arc.positions;
    constexpr std::size_t kAround = 8, kAlong = 32;
    CHECK(arc.material == 3 && at.size() == kAround * kAlong * 3 && arc.normals.size() == at.size() && arc.uvs.size() == kAround * kAlong * 2);
    if (at.size() != kAround * kAlong * 3) {
        return;
    }
    const auto middle = [&](std::size_t ring) {
        std::array<float, 3> sum{};
        for (std::size_t k = 0; k + 1 < kAround; ++k) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                sum[axis] += at[(ring * kAround + k) * 3 + axis] / (kAround - 1);
            }
        }
        return sum;
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 0.01f; };
    const auto first = middle(0), last = middle(kAlong - 1), top = middle(kAlong / 2);
    CHECK(near(first[0], 0) && near(first[1], 0) && near(first[2], 10));
    CHECK(near(last[0], 400) && near(last[1], 0) && near(last[2], 30));
    CHECK(top[2] > 100 && top[2] < 130);
    for (std::size_t i = arc.indices.size() / 2; i + 2 < arc.indices.size(); i += 3) {
        const float *a = &at[arc.indices[i] * 3], *b = &at[arc.indices[i + 1] * 3], *c = &at[arc.indices[i + 2] * 3], *n = &arc.normals[arc.indices[i] * 3];
        const float u[3]{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v[3]{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        CHECK((u[1] * v[2] - u[2] * v[1]) * n[0] + (u[2] * v[0] - u[0] * v[2]) * n[1] + (u[0] * v[1] - u[1] * v[0]) * n[2] > 0);
    }
    CHECK(ts2::scene::friendArc({5, 5, 0}, {5, 5, 9}, 3).indices.empty());
}

void effectModelsShowUntilStopped() {
    using namespace ts2;
    effects::File file;
    file.models.push_back({"boat_cres", 1, {1, 0.5f, 1}, 1});
    effects::Component part;
    part.type = static_cast<std::uint8_t>(effects::BlockType::Model);
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    part.offset = {0, 0, 2};
    effects::VisualEffect boat;
    boat.components = {part};
    addEffect(file, "boat", boat);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("boat");
    scene::EmitterPlace where;
    where.position = {10, 20, 30};
    where.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};  // a quarter turn about z
    effect->place(where);
    const auto shown = [&] {
        std::vector<std::pair<scene::EmitterPlace, std::array<float, 4>>> out;
        player.forEachModel([&](const effects::ModelBlock& b, const scene::EmitterPlace& p, const std::array<float, 4>& c) {
            CHECK(b.model == "boat_cres");
            out.emplace_back(p, c);
        });
        return out;
    };
    CHECK(shown().empty());
    effect->start(false);
    effect->setMessages(0.5f, {1, 1, 0.5f});
    player.update(0.1f, 0.1f);
    auto now = shown();
    CHECK(now.size() == 1);
    CHECK(near(now[0].first.position[0], 10) && near(now[0].first.position[1], 20) && near(now[0].first.position[2], 32));
    CHECK(near(now[0].second[1], 0.5f) && near(now[0].second[2], 0.5f) && near(now[0].second[3], 0.5f));
    const auto q = scene::modelTurn(now[0].first);
    CHECK(near(q[2], std::sqrt(0.5f)) && near(q[3], std::sqrt(0.5f)) && near(q[0], 0) && near(q[1], 0));

    CHECK(scene::modelName("boat_CRES") == "boat" && scene::modelName("boat") == "boat" && scene::modelName("_cres") == "_cres");
    scene::ModelParticles models;
    scene::Scene lot;
    int asked = 0;
    std::vector<scene::ModelParticles::Placed> placed;
    std::vector<std::size_t> added;
    const auto look = [&](const std::string& name) -> std::optional<scene::Instance> {
        ++asked;
        CHECK(name == "boat_cres");
        return scene::Instance{};
    };
    models.place(player, lot, look, placed, added);
    CHECK(asked == 1 && added.size() == 1 && lot.instances.size() == 1 && placed.size() == 1);
    CHECK(placed[0].shown && near(placed[0].transform.m[3], 10) && near(placed[0].transform.m[11], 32));
    CHECK(placed[0].shapeColor && near((*placed[0].shapeColor)[1], 0.5f));
    added.clear();
    effect->setHidden(true);
    models.place(player, lot, look, placed, added);
    CHECK(asked == 1 && added.empty() && placed.size() == 1 && !placed[0].shown);
    effect->setHidden(false);
    effect->stop(false);
    CHECK(shown().empty());
}

void effectDecalsLieOnTheGround() {
    using namespace ts2;
    effects::File file;
    effects::DecalBlock ring;
    ring.texture = "ring";
    ring.life = 0.1f;
    ring.size.values = {1};
    ring.alpha.values = {0.5f};
    ring.colours = {{0, 1, 0}};
    file.decals = {ring, ring, ring};
    file.decals[1].draw = effects::DecalBlock::Draw::Behind;
    file.decals[2].size.values = {1, 2};
    effects::VisualEffect marker;
    for (std::int32_t i = 0; i < 3; ++i) {
        effects::Component part;
        part.type = static_cast<std::uint8_t>(effects::BlockType::Decal);
        part.index = i;
        part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        marker.components.push_back(part);
    }
    addEffect(file, "marker", marker);

    scene::Scene lot;
    constexpr std::uint32_t kPoints = 9;
    scene::Primitive ground;
    for (std::uint32_t i = 0; i < kPoints; ++i) {
        for (std::uint32_t j = 0; j < kPoints; ++j) {
            ground.positions.insert(ground.positions.end(), {static_cast<float>(i), static_cast<float>(j), i == 4 && j == 4 ? -2.0f : 0.0f});
        }
    }
    lot.meshes.resize(2);
    lot.meshes[1].primitives.push_back(ground);
    scene::Instance grid;
    grid.mesh = 1;
    grid.transform = scene::Transform::of({100, 200, 10}, {0, 0, 0, 1});
    lot.instances.push_back(grid);
    auto drawn = std::make_shared<scene::LotGround>();
    drawn->steps = 1;
    drawn->columns = drawn->rows = kPoints;
    drawn->grid = 1;
    lot.lotGround = drawn;
    lot.images.push_back({64, 64, {}});

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("marker");
    auto where = scene::EmitterPlace::at({104, 204, 10});
    where.scale = 2;
    effect->place(where);
    std::vector<scene::ParticleVertex> vertices;
    std::vector<render::ParticleBatch> batches;
    const auto lay = [&] {
        vertices.clear();
        batches.clear();
        scene::appendGroundDecals(player, lot, [](const std::string& name) { return name == "ring" ? 0 : -1; }, vertices, batches);
    };
    lay();
    CHECK(batches.empty());
    effect->start(false);
    player.update(0.1f, 0.1f);
    lay();
    CHECK(batches.size() == 2 && batches[0].vertices == 24 && batches[1].vertices == 24 && vertices.size() == 48);
    CHECK(batches.size() == 2 && batches[0].draw != batches[1].draw);
    float lowest = 100;
    for (const auto& v : vertices) {
        lowest = std::min(lowest, v.position[2]);
        CHECK(near(v.uv[0], (v.position[0] - 104) / 2 + 0.5f) && near(v.uv[1], (v.position[1] - 204) / 2 + 0.5f));
        CHECK(v.colour[0] == 0 && v.colour[1] == 255 && v.colour[3] == 128);
    }
    CHECK(near(lowest, 8));
    effect->place(scene::EmitterPlace::at({900, 900, 0}));
    lay();
    CHECK(batches.empty());
    effect->place(scene::EmitterPlace::at({std::numeric_limits<float>::quiet_NaN(), 204, 0}));
    lay();
    CHECK(batches.empty());
    effect->stop(true);
    lay();
    CHECK(batches.empty());
}

void effectSplashesPushTheWater() {
    using namespace ts2;
    effects::File file;
    file.waters.push_back({0, 2, -0.5f, 0});
    file.waters.push_back({0, 1.5f, -0.4f, 0.5f});
    file.waters.push_back({effects::WaterBlock::kOwnSurface, 0, 0, 0});
    const auto add = [&](const std::string& name, std::int32_t block) {
        effects::Component part;
        part.type = static_cast<std::uint8_t>(effects::BlockType::Water);
        part.index = block;
        part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        part.offset = {0, 2, -0.5f};
        effects::VisualEffect effect;
        effect.components = {part};
        addEffect(file, name, effect);
    };
    add("once", 0);
    add("again", 1);
    add("own", 2);
    add("broken", 9);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    scene::EmitterPlace where;
    where.position = {10, 20, 1};
    where.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};  // a quarter turn about z
    auto once = player.create("once");
    once->place(where);
    player.update(0.1f, 0.1f);
    CHECK(player.splashes().empty());
    // With no interval it splashes once, at its place turned with the effect, and the effect ends.
    once->start(false);
    player.update(0.1f, 0.1f);
    CHECK(player.splashes().size() == 1);
    const auto s = player.splashes().front();
    CHECK(near(s.x, 8) && near(s.y, 20) && s.strength == -0.5f && s.size == 2);
    player.update(0.1f, 0.1f);
    CHECK(player.splashes().empty() && !once->running());

    auto again = player.create("again");
    again->start(false);
    std::size_t count = 0;
    for (int i = 0; i < 9; ++i) {
        player.update(0.25f, 0.25f);
        count += player.splashes().size();
    }
    CHECK(count == 4 && again->running());
    again->stop(false);
    player.update(1, 1);
    CHECK(player.splashes().empty());

    for (const char* name : {"own", "broken"}) {
        auto none = player.create(name);
        none->start(false);
        player.update(0.1f, 0.1f);
        CHECK(player.splashes().empty());
    }
}

void poolRipplesSpreadAndSettle() {
    using namespace ts2::scene;
    // A pool of 4 by 3 tiles at (5, 7).
    std::vector<poolwater::Quarter> quarters;
    for (int x = 5; x < 9; ++x) {
        for (int y = 7; y < 10; ++y) {
            for (int q = 0; q < 4; ++q) {
                quarters.push_back({x, y, q});
            }
        }
    }
    const auto surface = poolwater::surface(quarters, [](float, float) { return 0.125f; });
    PoolRipples ripples(surface.positions);
    CHECK(ripples.vertexCount() * 3 == surface.positions.size() && !ripples.moving() && !ripples.update(1));

    // Two rings: half the push on the middle point and again on the nine around it, at a quarter of the strength.
    ripples.splash(7, 8, -0.5f, 1.5f);
    CHECK(ripples.moving() && near(ripples.height(8, 4), -0.125f) && near(ripples.height(9, 4), -0.0625f) && ripples.height(10, 4) == 0);
    auto positions = surface.positions;
    std::vector<float> normals(positions.size(), 0.0f);
    ripples.apply(positions, normals);
    for (std::size_t i = 0; i < positions.size(); i += 3) {
        const bool middle = positions[i] == 7 && positions[i + 1] == 8, beside = positions[i] == 7.25f && positions[i + 1] == 8;
        if (middle) {
            CHECK(near(positions[i + 2], 0) && near(normals[i], 0) && near(normals[i + 1], 0) && normals[i + 2] == 1);
        } else if (beside) {
            CHECK(near(positions[i + 2], 0.0625f) && near(normals[i], -0.25f) && near(normals[i + 1], 0));
        }
    }

    // One step: 1.75 of the height plus a sixteenth of its neighbors', less the height two steps ago, then damped.
    CHECK(ripples.update(1.0f / 30 + 0.0001f));
    const float next = 1.75f * -0.125f + 0.0625f * 4 * -0.0625f, moved = next * next;
    CHECK(near(ripples.height(8, 4), next * (1 - 0.01f / (moved * 100 + 1))));

    // The rings reach further, the pool's edge stays still, and the water comes to rest.
    float farthest = 0;
    int steps = 0;
    bool edgeStill = true;
    while (ripples.moving() && steps < 3000) {
        CHECK(ripples.update(1.0f / 30 + 0.0001f));
        ++steps;
        farthest = std::max(farthest, std::abs(ripples.height(14, 4)));
        for (int x = 0; x <= 16; ++x) {
            edgeStill = edgeStill && ripples.height(x, 0) == 0 && ripples.height(x, 12) == 0;
        }
    }
    CHECK(farthest > 0.001f && edgeStill && steps > 5 && steps < 3000 && !ripples.moving());
    // The step it stops on still has a surface to write, the resting one.
    ripples.apply(positions, normals);
    CHECK(positions == surface.positions && !ripples.update(1));

    // While no time passes a splash shows once, and settling it gives the resting surface back.
    ripples.splash(7, 8, -0.5f, 1.5f);
    CHECK(ripples.update(0) && !ripples.update(0) && ripples.moving());
    ripples.settle();
    CHECK(ripples.update(0) && !ripples.moving());
    ripples.apply(positions, normals);
    CHECK(positions == surface.positions);

    // Splashes out of reach and broken numbers do nothing.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    ripples.splash(nan, 8, -0.5f, 2);
    ripples.splash(1e30f, 8, -0.5f, 2);
    ripples.splash(7, 8, nan, 2);
    ripples.splash(7, 8, 1e30f, 2);
    ripples.splash(7, 8, -0.5f, 1e9f);
    ripples.splash(7, 8, -0.5f, 0);
    CHECK(!ripples.moving());
    PoolRipples none({});
    none.splash(0, 0, 1, 2);
    CHECK(!none.update(1));
}

// A file whose effect "fleet" holds `count` metaparticles in a 100 wide box, each showing the model of
// effect "boat".
ts2::effects::File fleetFile(std::uint64_t flags, float count) {
    using namespace ts2;
    effects::File file;
    file.models.push_back({"boat_cres", 1, {1, 1, 1}, 1});
    effects::Component model;
    model.type = static_cast<std::uint8_t>(effects::BlockType::Model);
    model.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect boat;
    boat.components = {model};
    addEffect(file, "boat", boat);
    effects::MetaParticleBlock meta;
    meta.flags = effects::MetaParticleBlock::kHoldCount | flags;
    meta.life = {100, 100};
    meta.delay = {-1, -1};
    meta.gap = {-1, -1};
    meta.spawnLow = {-50, -50, 2};
    meta.spawnHigh = {50, 50, 2};
    meta.count.values = {count};
    meta.interval = 1;
    meta.size.values = {1};
    meta.effect = "boat";
    meta.terrain[8] = -15;
    meta.terrain[9] = -10;
    file.metaParticles.push_back(meta);
    effects::Component part;
    part.type = 2;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect fleet;
    fleet.components = {part};
    addEffect(file, "fleet", fleet);
    return file;
}

// Metaparticles that start on the water at a depth sit at the water's level plus the spawn box's height, only
// where the ground lies between the two depths below it.
void metaParticlesStartOnTheWater() {
    using namespace ts2;
    const auto file = fleetFile(0x8000 | 0x10000, 20);
    scene::EffectTerrain terrain;
    terrain.width = terrain.depth = 1000;
    terrain.waterLevel = 300;
    terrain.height = [](float x, float) { return 300 - (x - 450) * 0.25f; };  // 15 deep at x 510, 10 deep at x 490
    terrain.normal = [](float, float) { return std::array<float, 3>{0, 0, 1}; };
    scene::EffectConditions conditions;
    conditions.terrain = &terrain;
    scene::EffectPlayer player(file, 3);
    player.setConditions(conditions);
    player.setDetail(1);
    auto effect = player.create("fleet");
    scene::EmitterPlace where;
    where.position = {500, 500, 300};
    effect->place(where);
    effect->start(false);
    for (int i = 0; i < 20; ++i) {
        player.update(0.05f, 0.05f);
    }
    int boats = 0;
    player.forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) {
        ++boats;
        CHECK(near(p.position[2], 302) && p.position[0] >= 490 - 1e-3f && p.position[0] <= 510 + 1e-3f);
    });
    CHECK(boats > 0);

    // Without a terrain they start where the box puts them.
    scene::EffectPlayer plain(file, 3);
    plain.setDetail(1);
    auto other = plain.create("fleet");
    other->place(where);
    other->start(false);
    plain.update(0.05f, 0.05f);
    int anywhere = 0;
    plain.forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) {
        anywhere += near(p.position[2], 302);
    });
    CHECK(anywhere == 20);
}

// A metaparticle aligned along y turns its effect so y follows its flight. With smoothing it turns about the
// vertical only, a share of the way each update.
void metaParticlesAlignAlongTheirFlight() {
    using namespace ts2;
    for (const float smoothing : {0.0f, 2.0f}) {
        auto file = fleetFile(0, 1);
        auto& meta = file.metaParticles[0];
        meta.alignment = 3;
        meta.alignSmoothing = smoothing;
        meta.directionLow = meta.directionHigh = {1, 0, 0};
        meta.speed = {1, 1};
        scene::EffectPlayer player(file, 3);
        player.setDetail(1);
        auto effect = player.create("fleet");
        effect->start(false);
        player.update(0.05f, 0.05f);
        int boats = 0;
        player.forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) {
            ++boats;
            // y turned onto +x: a quarter turn clockwise about z.
            CHECK(near(p.rotation[1], 1) && near(p.rotation[3], -1) && near(p.rotation[8], 1));
        });
        CHECK(boats == 1);
    }
}

// A metaparticle block's waves move where its particles' effects are drawn, by the seconds it has played.
void metaParticlesBobOnTheirWaves() {
    using namespace ts2;
    auto file = fleetFile(0, 1);
    file.metaParticles[0].spawnLow = file.metaParticles[0].spawnHigh = {0, 0, 0};
    file.metaParticles[0].waves = {{1.2f, {0, 0, 0}, {0, 0.1f, 0.6f}}};
    scene::EffectPlayer player(file, 3);
    player.setDetail(1);
    auto effect = player.create("fleet");
    effect->start(false);
    for (int i = 0; i < 10; ++i) {
        player.update(0.1f, 0.1f);
    }
    int boats = 0;
    player.forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) {
        ++boats;
        const float s = std::sin(1.2f * 1.0f);
        CHECK(near(p.position[0], 0) && near(p.position[1], 0.1f * s, 1e-3f) && near(p.position[2], 0.6f * s, 1e-3f));
    });
    CHECK(boats == 1);
}

void effectsFaceTheCamera() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect facing, turning;
    facing.components = {particlePart(0)};
    facing.flags = effects::VisualEffect::kViewRelative | effects::VisualEffect::kCameraFacing;
    turning.components = {particlePart(0)};
    turning.flags = effects::VisualEffect::kViewRelative;
    addEffect(file, "facing", facing);
    addEffect(file, "turning", turning);

    const auto parentOf = [&](const char* name) {
        scene::EffectPlayer player(file, 1);
        player.setDetail(1);
        player.setCamera({0, -10, 0}, {0, 1, 0}, {0, 0, 1});
        auto effect = player.create(name);
        effect->start(false);
        player.update(0.1f, 0.1f);
        player.update(0.1f, 0.1f);
        // It keeps facing as the camera moves round to +x.
        player.setCamera({10, 0, 0}, {-1, 0, 0}, {0, 0, 1});
        player.update(0.1f, 0.1f);
        scene::EmitterPlace parent;
        player.forEachParticleSystem([&](const auto&, const auto&, const auto& p) { parent = p; });
        return parent;
    };
    // The effect's x points at the camera, z stays up and y goes along the side.
    const auto f = parentOf("facing");
    CHECK(near(f.rotation[0], 1) && near(f.rotation[3], 0) && near(f.rotation[6], 0));
    CHECK(near(f.rotation[2], 0) && near(f.rotation[5], 0) && near(f.rotation[8], 1));
    CHECK(near(f.rotation[4], 1));
    // viewRelative alone turns about the vertical by the camera's heading: looking along -x is half a turn.
    const auto t = parentOf("turning");
    CHECK(near(t.rotation[0], -1) && near(t.rotation[4], -1) && near(t.rotation[8], 1));
}

void attachedEffectsTiltWithTheCamera() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    file.screens.emplace_back();
    effects::VisualEffect lamp;
    effects::Component picture = particlePart(0);
    picture.type = static_cast<std::uint8_t>(effects::BlockType::Screen);
    lamp.components = {picture, particlePart(0)};
    lamp.components[1].offset = {0.5f, 1, 0.2f};
    lamp.flags = effects::VisualEffect::kCameraAttached | effects::VisualEffect::kRigid;
    addEffect(file, "lamp", lamp);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    player.setCamera({10, 20, 5}, {0, 1, 0}, {1, 0, 0});
    auto effect = player.create("lamp");
    effect->start(true);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 1);
    player.forEachParticleSystem([&](const auto&, const auto&, const auto& p) {
        CHECK(near(p.position[0], 10) && near(p.position[1], 20) && near(p.position[2], 5));
        CHECK(near(p.rotation[0], 0) && near(p.rotation[6], -1) && near(p.rotation[2], 1) && near(p.rotation[4], 1));
    });
}

void effectsPickTheirRecordByLevel() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect low, high;
    low.level = 1;
    high.level = 3;
    high.components = {particlePart(0), particlePart(0)};
    low.components = {particlePart(0)};
    addEffect(file, "smoke", low);
    addEffect(file, "smoke", high);
    effects::VisualEffect onlyHigh;
    onlyHigh.level = 3;
    onlyHigh.components = {particlePart(0)};
    addEffect(file, "sparkle", onlyHigh);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    CHECK(player.create("no such effect") == nullptr);
    auto smoke = player.create("SMOKE");  // the game ignores case
    smoke->start(false);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 2);
    player.setLevel(1);
    CHECK(systemsPlaying(player) == 1 && smoke->running());
    // A name with no record at this level is taken, but never plays.
    auto sparkle = player.create("sparkle");
    sparkle->start(false);
    player.update(0.1f, 0.1f);
    CHECK(sparkle && !sparkle->running() && systemsPlaying(player) == 1);
}

void effectPartsFollowDetailAndState() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect e;
    e.stateBits = 0x10;
    auto always = particlePart(0);
    auto near_ = particlePart(0);
    near_.lowestDetail = 3;
    auto snowing = particlePart(0);
    snowing.state = 0x10;
    snowing.stateMask = 0x10;
    e.components = {always, near_, snowing};
    addEffect(file, "e", e);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("e");
    effect->start(false);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 1);
    player.setDetail(3.5f);
    CHECK(systemsPlaying(player) == 2);
    player.setDetail(3.6f);
    player.setState(0x10);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 3);
    // A part no longer allowed finishes first: its one held particle has a life of 10.
    player.setState(0);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 3);
    player.update(11, 11);
    CHECK(systemsPlaying(player) == 2);
}

void effectGroupsPlayOneOfTheirParts() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 2));
    effects::VisualEffect e;
    auto a = particlePart(0);
    a.group = 7;
    a.weight = 0x7FFF;
    auto b = particlePart(1);
    b.group = 7;
    b.weight = 0x7FFF;
    e.components = {a, b};
    addEffect(file, "either", e);

    int firstPicked = 0, secondPicked = 0;
    for (std::uint32_t seed = 1; seed <= 64; ++seed) {
        scene::EffectPlayer player(file, seed * 7919);
        player.setDetail(1);
        auto effect = player.create("either");
        effect->start(false);
        player.update(0.1f, 0.1f);
        CHECK(systemsPlaying(player) == 1);
        player.forEachParticleSystem([&](const auto& block, const auto&, const auto&) { (block.count.values[0] == 1 ? firstPicked : secondPicked)++; });
    }
    CHECK(firstPicked > 8 && secondPicked > 8);
}

void effectsPlacePartsInsideThemselves() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    auto part = particlePart(0);
    part.offset = {1, 0, 0};
    part.scale = 2;
    effects::VisualEffect loose, rigid, detached;
    loose.components = {part};
    rigid.components = {part};
    rigid.flags = effects::VisualEffect::kRigid;
    detached.components = {part};
    detached.flags = effects::VisualEffect::kDetach;
    addEffect(file, "loose", loose);
    addEffect(file, "rigid", rigid);
    addEffect(file, "detached", detached);

    scene::EmitterPlace where;
    where.position = {10, 0, 0};
    where.rotation = {0, -1, 0, 1, 0, 0, 0, 0, 1};  // a quarter turn, so the part's +x goes to +y
    where.scale = 3;

    {
        scene::EffectPlayer player(file, 1);
        player.setDetail(1);
        auto effect = player.create("loose");
        effect->place(where);
        effect->start(false);
        player.update(0.1f, 0.1f);
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto& parent) {
            CHECK(near(emitter.where().position[0], 10) && near(emitter.where().position[1], 3) && near(emitter.where().scale, 6));
            CHECK(near(emitter.where().rotation[1], -1));
            CHECK(near(parent.position[0], 0) && near(parent.scale, 1));
        });
    }
    {
        scene::EffectPlayer player(file, 1);
        player.setDetail(1);
        auto effect = player.create("rigid");
        effect->place(where);
        effect->start(false);
        player.update(0.1f, 0.1f);
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto& parent) {
            CHECK(near(emitter.where().position[0], 1) && near(emitter.where().scale, 2));
            CHECK(near(parent.position[0], 10) && near(parent.scale, 3));
        });
    }
    {
        scene::EffectPlayer player(file, 1);
        player.setDetail(1);
        auto effect = player.create("detached");
        effect->start(false);
        effect->place(where);
        player.update(0.1f, 0.1f);
        scene::EmitterPlace elsewhere;
        elsewhere.position = {-50, 0, 0};
        effect->place(elsewhere);
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { CHECK(near(emitter.where().position[0], 10)); });
    }
}

void effectsEndAsTheirKeywordsSay() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    effects::File file;
    auto once = stillParticles(Block::kBursts, 1);
    once.life = {1, 1};
    once.burstLimit = 1;
    file.particles.push_back(once);
    file.particles.push_back(stillParticles(Block::kHoldCount, 1));
    effects::VisualEffect plain, endless, hard, side;
    plain.components = {particlePart(0)};
    endless.components = {particlePart(0)};
    endless.flags = effects::VisualEffect::kNoAutoStop;
    hard.components = {particlePart(1)};
    hard.flags = effects::VisualEffect::kHardStop;
    auto ignored = particlePart(1);
    ignored.flags = effects::Component::kIgnoreLength;
    side.components = {particlePart(0), ignored};
    addEffect(file, "plain", plain);
    addEffect(file, "endless", endless);
    addEffect(file, "hard", hard);
    addEffect(file, "side", side);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto a = player.create("plain");
    auto b = player.create("endless");
    auto c = player.create("hard");
    auto d = player.create("side");
    a->start(false);
    b->start(false);
    c->start(false);
    d->start(false);
    player.update(0.1f, 0.1f);
    CHECK(a->running() && b->running() && c->running() && d->running());
    player.update(2, 2);
    player.update(0.1f, 0.1f);
    CHECK(!a->running());
    CHECK(b->running());
    // The held particle's part doesn't count, so this ends with the burst, and hard stops take that part too.
    CHECK(!d->running());
    c->stop(false);
    CHECK(!c->running());
    b->stop(false);
    player.update(0.1f, 0.1f);
    CHECK(!b->running());
    // An effect nobody holds any more goes when finished, and one still playing stays.
    const std::size_t before = player.effectCount();
    a.reset();
    player.update(0.1f, 0.1f);
    CHECK(player.effectCount() == before - 1);
}

void effectsPlayOtherEffectsByName() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    effects::File file;
    auto dying = stillParticles(Block::kBursts, 1);
    dying.life = {0.5f, 0.5f};
    dying.burstLimit = 1;
    dying.deathEffect = "puff";
    file.particles.push_back(dying);
    file.particles.push_back(stillParticles(Block::kHoldCount, 1));

    effects::VisualEffect inner, outer, puff, loop;
    inner.components = {particlePart(1)};
    effects::Component named;
    named.name = "inner";
    named.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    named.offset = {0, 0, 5};
    named.sizeByDetail = {2, 2};
    outer.components = {named};
    puff.components = {particlePart(1)};
    effects::Component self;
    self.name = "loop";
    self.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    loop.components = {self};
    effects::VisualEffect dies;
    dies.components = {particlePart(0)};
    addEffect(file, "inner", inner);
    addEffect(file, "outer", outer);
    addEffect(file, "puff", puff);
    addEffect(file, "loop", loop);
    addEffect(file, "dies", dies);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("outer");
    effect->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 1);
    player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto& parent) {
        CHECK(near(emitter.where().position[2], 5) && !emitter.particles().empty() && near(parent.scale, 2));
    });
    effect->stop(true);
    player.update(0.1f, 0.1f);

    // An effect that names itself stops at the nesting limit, over as many frames as it takes.
    auto endless = player.create("loop");
    endless->start(false);
    for (int i = 0; i < 40; ++i) {
        player.update(0.1f, 0.1f);
    }
    CHECK(player.effectCount() < 64);
    endless->stop(true);

    // A particle's death effect plays by itself where the particle died, with nobody holding it.
    auto dying2 = player.create("dies");
    dying2->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    player.update(1, 1);
    bool puffed = false;
    player.forEachParticleSystem([&](const auto& block, const auto& emitter, const auto&) { puffed = puffed || (block.count.values[0] == 1 && emitter.running()); });
    CHECK(puffed);
}

void metaParticlesPlayAnEffectEach() {
    using namespace ts2;
    using Meta = effects::MetaParticleBlock;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect spark;
    spark.components = {particlePart(0)};
    addEffect(file, "spark", spark);

    Meta held;
    held.flags = Meta::kHoldCount;
    held.life = {0.5f, 0.5f};
    held.delay = {-1, -1};
    held.gap = {-1, -1};
    held.directionLow = held.directionHigh = {0, 0, 1};
    held.speed = {2, 2};
    held.spawnLow = held.spawnHigh = {0, 0, 1};
    held.count.values = {3};
    held.interval = 1;
    held.size.values = {2};
    held.effect = "spark";
    file.metaParticles.push_back(held);

    effects::Component part;
    part.type = 2;
    part.index = 0;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    part.offset = {5, 0, 0};
    effects::VisualEffect swarm;
    swarm.components = {part};
    addEffect(file, "swarm", swarm);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("swarm");
    effect->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    int emitters = 0;
    player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) {
        ++emitters;
        // The particle started 1 up, at the part's place, and rises by its speed. The effect takes its size.
        CHECK(near(emitter.where().position[0], 5) && emitter.where().position[2] > 1 && near(emitter.where().scale, 2));
    });
    CHECK(emitters == 3);
    // Hiding the effect hides its particles' effects, and those it makes while hidden.
    const auto showing = [&] {
        int count = 0;
        player.forEachParticleSystem([&](const auto&, const auto&, const auto&) { ++count; });
        return count;
    };
    effect->setHidden(true);
    CHECK(showing() == 0);
    player.update(0.5f, 0.5f);  // the first three die and three more are made
    player.update(0.1f, 0.1f);
    CHECK(showing() == 0);
    effect->setHidden(false);
    CHECK(showing() >= 3);  // the three new ones, and the old ones' effects that are still finishing
    // Each particle lives half a second, so a soft stop ends all of it once their effects finish.
    effect->stop(false);
    for (int i = 0; i < 12; ++i) {
        player.update(1, 1);
    }
    CHECK(!effect->running());
}

void metaParticlesFollowTheirPath() {
    using namespace ts2;
    using Meta = effects::MetaParticleBlock;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect spark;
    spark.components = {particlePart(0)};
    addEffect(file, "spark", spark);

    // Like a speech balloon's: it rises to its place, stays there, and is gone past the path's end.
    Meta balloon;
    balloon.flags = Meta::kBursts | Meta::kFollowsPath;
    balloon.life = {10, 10};
    balloon.delay = {-1, -1};
    balloon.gap = {-1, -1};
    balloon.count.values = {1};
    balloon.interval = 100;
    balloon.burstLimit = 1;
    balloon.size.values = {1};
    balloon.effect = "spark";
    balloon.path = {{{0.2f, 0, 0.15f}, {}, 0}, {{0.2f, 0, 0.35f}, {}, 1}, {{0.2f, 0, 0.35f}, {}, 2}};
    file.metaParticles.push_back(balloon);
    effects::Component part;
    part.type = 2;
    part.index = 0;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect holder;
    holder.components = {part};
    addEffect(file, "balloon", holder);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("balloon");
    scene::EmitterPlace at;
    at.position = {10, 20, 30};
    effect->place(at);
    effect->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    const auto where = [&] {
        std::array<float, 3> found{};
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { found = emitter.where().position; });
        return found;
    };
    player.update(0.4f, 0.4f);  // half way along the first stretch of the path
    player.update(0.1f, 0.1f);  // its effect is made by now
    const auto rising = where();
    CHECK(near(rising[0], 10.2f) && near(rising[1], 20) && rising[2] > 30.15f && rising[2] < 30.35f);
    player.update(1, 1);
    CHECK(near(where()[2], 30.35f));
    // The path comes along when the effect moves.
    at.position = {10, 20, 40};
    effect->place(at);
    player.update(0.1f, 0.1f);
    CHECK(near(where()[2], 40.35f));
    // Past the path's end the particle is gone, so its effect stays where it was left.
    player.update(1, 1);
    at.position = {10, 20, 50};
    effect->place(at);
    player.update(0.1f, 0.1f);
    CHECK(near(where()[2], 40.35f));
}

// A ring road of 24 tiles with a dead end off it: routes step from tile to connected tile, turn back only
// at the dead end, and never pass a tile more than 4 times.
void carsDriveAlongTheRoads() {
    using namespace ts2;
    std::vector<scene::RoadCell> roads;
    for (int i = 0; i <= 6; ++i) {
        roads.push_back({i, 0, static_cast<std::uint8_t>((i > 0 ? 1 : 0) | (i < 6 ? 4 : 0) | (i == 0 || i == 6 ? 2 : 0))});
        roads.push_back({i, 6, static_cast<std::uint8_t>((i > 0 ? 1 : 0) | (i < 6 ? 4 : 0) | (i == 0 || i == 6 ? 8 : 0))});
    }
    for (int i = 1; i < 6; ++i) {
        roads.push_back({0, i, static_cast<std::uint8_t>(i == 3 ? 2 | 8 | 4 : 2 | 8)});
        roads.push_back({6, i, 2 | 8});
    }
    roads.push_back({1, 3, 1});
    const auto routes = scene::carRoutes(roads, 7);
    CHECK(!routes.empty() && routes.size() <= 10);
    std::map<std::array<int, 2>, int> passes;
    for (const auto& route : routes) {
        CHECK(route.size() >= 20 && route.size() <= 220);
        for (std::size_t i = 0; i < route.size(); ++i) {
            ++passes[route[i]];
            if (i > 0) {
                CHECK(std::abs(route[i][0] - route[i - 1][0]) + std::abs(route[i][1] - route[i - 1][1]) == 1);
            }
            if (i > 1 && route[i] == route[i - 2]) {
                CHECK((route[i - 1] == std::array<int, 2>{1, 3}));
            }
        }
    }
    CHECK(std::all_of(passes.begin(), passes.end(), [](const auto& p) { return p.second <= 4; }));
    // Too short a road gets no cars.
    CHECK(scene::carRoutes(std::span(roads).first(5), 7).empty());
    CHECK(scene::carRoutes({}, 7).empty());

    const auto tracks = scene::parseCarTracks("[Admin]\n0x00=9,9\n[AutomataTracks]\n; 0x00=5,5\n0x00=0.00, 0.66, 1.00, 0.66\r\n"
                                              "0x01=0.00, 0.66, 0.33, 1.00\n0x02=0.00, 0.66, 0.66, 0.00\n0x03=0.00, 0.66, 0.5,0.5, 0.00, 0.33\n[Other]\n0x00=1,1\n");
    CHECK(tracks.complete());
    CHECK(tracks.lines[0].size() == 2 && near(tracks.lines[0][0][1], 3.4f) && near(tracks.lines[0][1][0], 10));
    CHECK(!scene::parseCarTracks("[AutomataTracks]\n0x00=1,2,3\n0x09=1,2\n").complete());

    // Heights over two triangles, split from the first corner to the one across.
    const std::vector<float> heights{0, 10, 20, 0, 10, 20, 0, 10, 20};
    const scene::CornerHeights ground{heights, 3};
    CHECK(near(ground.at(5, 12), 5) && near(ground.at(20, 20), 20) && near(ground.at(-1, 0), 0) && near(ground.at(25, 0), 0));
    const std::vector<float> peak{0, 0, 0, 8};
    const scene::CornerHeights corner{peak, 2};
    CHECK(near(corner.at(7.5f, 2.5f), 2) && near(corner.at(2.5f, 7.5f), 2));

    // Driving toward higher x on the right keeps to the lower y side, and on the left to the higher.
    const scene::CarRoute east{{0, 0}, {1, 0}, {2, 0}};
    const auto right = scene::carPath(east, tracks, true, ground), left = scene::carPath(east, tracks, false, ground);
    CHECK(right.size() == 2 && near(right[0][0], 10) && near(right[0][1], 3.4f) && near(right[1][0], 20) && near(right[1][1], 3.4f) && near(right[0][2], 10));
    CHECK(left.size() == 2 && near(left[0][0], 10) && near(left[0][1], 6.6f) && near(left[1][0], 20));
    // A right turn leaves toward lower y, and the next tile's line starts where the last one ended.
    const auto turned = scene::carPath({{0, 1}, {1, 1}, {1, 0}, {1, -1}}, tracks, true, ground);
    CHECK(turned.size() == 3 && near(turned[1][0], 13.3f) && near(turned[1][1], 10) && near(turned[2][1], 0));
    CHECK(near(turned[2][0], 13.4f));
    CHECK(scene::carEffect(3) == "EP2_nhoodRoadPath" && scene::carEffect(7) == "EP6Tropical_nhoodRoadPath" && scene::carEffect(1) == "nhoodRoadPath");
}

// An effect given a path: its particle starts at the first point, drives at the block's speed, and a new
// one starts over when it has reached the last.
void metaParticlesTakeAGivenPath() {
    using namespace ts2;
    using Meta = effects::MetaParticleBlock;
    effects::File file;
    // Short-lived, so the effect of a car that has arrived is soon gone.
    auto still = stillParticles(effects::ParticleBlock::kHoldCount, 1);
    still.life = {0.1f, 0.1f};
    file.particles.push_back(still);
    effects::VisualEffect spark;
    spark.components = {particlePart(0)};
    addEffect(file, "spark", spark);
    Meta car;
    car.flags = Meta::kHoldCount | Meta::kFollowsPath;
    car.life = {2, 2};
    car.delay = {-1, -1};
    car.gap = {-1, -1};
    car.speed = {10, 10};
    car.count.values = {1};
    car.interval = 1;
    car.size.values = {1};
    car.effect = "spark";
    file.metaParticles.push_back(car);
    effects::Component part;
    part.type = 2;
    part.index = 0;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect holder;
    holder.components = {part};
    addEffect(file, "car", holder);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("car");
    effect->setPath({{100, 0, 5}, {150, 0, 5}, {200, 0, 5}});
    effect->start(false);
    float last = 0;
    int restarts = 0;
    for (int i = 0; i < 250; ++i) {  // 25 seconds, the path takes 10
        player.update(0.1f, 0.1f);
        float x = 0;
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { x = std::max(x, emitter.where().position[0]); });
        if (x == 0) {
            continue;
        }
        CHECK(x >= 99.9f && x <= 200.1f);
        if (x < last - 50) {
            ++restarts;
            CHECK(last > 197);
        } else if (last > 0) {
            CHECK(x - last < 1.6f);
        }
        last = x;
    }
    CHECK(restarts == 2);
}

// In a rigid effect, as a thought balloon is, a dead particle's effect keeps its place in the
// effect, so the balloon stays over a bending Sim's head after its rise.
void rigidMetaParticlesKeepTheirDeadParticlesEffects() {
    using namespace ts2;
    using Meta = effects::MetaParticleBlock;
    effects::File file;
    auto still = stillParticles(effects::ParticleBlock::kHoldCount, 1);
    still.life = {100, 100};
    file.particles.push_back(still);
    effects::VisualEffect spark;
    spark.flags = effects::VisualEffect::kRigid;
    spark.components = {particlePart(0)};
    addEffect(file, "spark", spark);
    Meta balloon;
    balloon.flags = Meta::kBursts | Meta::kFollowsPath;
    balloon.life = {1, 1};
    balloon.delay = {-1, -1};
    balloon.gap = {-1, -1};
    balloon.count.values = {1};
    balloon.interval = 100;
    balloon.burstLimit = 1;
    balloon.size.values = {1};
    balloon.effect = "spark";
    balloon.path = {{{0, 0, 0.35f}, {}, 0}, {{0, 0, 0.35f}, {}, 1}};
    file.metaParticles.push_back(balloon);
    effects::Component part;
    part.type = 2;
    part.index = 0;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect holder;
    holder.flags = effects::VisualEffect::kRigid;
    holder.components = {part};
    addEffect(file, "balloon", holder);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("balloon");
    scene::EmitterPlace at;
    at.position = {10, 20, 30};
    effect->place(at);
    effect->start(false);
    const auto drawnHeight = [&] {
        float found = 0;
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto& parent) {
            found = parent.position[2] + emitter.where().position[2];
        });
        return found;
    };
    for (int i = 0; i < 5; ++i) {
        player.update(0.1f, 0.1f);
    }
    CHECK(near(drawnHeight(), 30.35f));
    // Past its one second the particle is gone, and its spark still moves with the effect.
    for (int i = 0; i < 10; ++i) {
        player.update(0.1f, 0.1f);
    }
    at.position = {10, 20, 29};
    effect->place(at);
    player.update(0.1f, 0.1f);
    CHECK(near(drawnHeight(), 29.35f));
}

// Moving a material between scenes renumbers every image it draws with, a cel-shaded one's ramps too.
void eachImageVisitsCelRamps() {
    ts2::scene::Material m;
    m.image = 1;
    m.cel.emplace();
    m.cel->ramp = 2;
    m.cel->edgeRamp = 3;
    m.eachImage([](int& i) { i = i >= 0 ? i + 10 : -1; });
    CHECK(m.image == 11 && m.mask == -1 && m.cel->ramp == 12 && m.cel->edgeRamp == 13 && m.cel->specularRamp == -1);
}

// A model particle draws its shape at the particle, turned about the rotation axis by radians. A
// shape whose material takes the particle's size is sized by the size curve times the emitter's
// scale, kept within -1..1, and any other is drawn at its own size.
void modelParticlesPlaceTheirShape() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    Block block;
    block.flags = Block::kModel;
    block.size.values = {3};
    block.rotation.values = {std::numbers::pi_v<float> / 2};
    block.rotationAxis = {0, 0, 2};
    scene::ParticleEmitter emitter(block, 1);
    scene::EmitterPlace parent;
    parent.position = {10, 20, 30};
    parent.scale = 0.5f;
    scene::Particle p;
    p.life = 4;
    p.age = 1;
    p.position = {2, 0, 0};
    const scene::Transform place = scene::modelParticlePlace(block, emitter, parent, p, true);
    // A quarter turn about z: x goes to y, at 3 x 0.5 kept to 1.
    CHECK(std::abs(place.m[0]) < 1e-5f && std::abs(place.m[4] - 1) < 1e-5f && std::abs(place.m[10] - 1) < 1e-5f);
    parent.scale = 0.25f;
    const scene::Transform smaller = scene::modelParticlePlace(block, emitter, parent, p, true);
    CHECK(std::abs(smaller.m[4] - 0.75f) < 1e-5f);
    const scene::Transform ownSize = scene::modelParticlePlace(block, emitter, parent, p, false);
    CHECK(std::abs(ownSize.m[4] - 1) < 1e-5f && std::abs(ownSize.m[10] - 1) < 1e-5f);
    parent.scale = 0.5f;
    CHECK(std::abs(place.m[3] - 11) < 1e-5f && std::abs(place.m[7] - 20) < 1e-5f && std::abs(place.m[11] - 30) < 1e-5f);
}

void attractorsHoldParticlesInPlace() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    // Like a thought balloon's little circles: a random push, drag, and a steady pull back to their place.
    Block circle = stillParticles(Block::kBursts | Block::kRandomWalk | Block::kAttractor, 1);
    circle.burstLimit = 1;
    circle.life = {40, 40};
    circle.drag = 3;
    circle.walk.retime = {0.55f, 0.65f};
    circle.walk.speed = {0.9f, 1.1f};
    circle.walk.turn = 0.5f;
    effects::Attractor back;
    back.type = 1;
    back.strength.values = {2};
    back.range = 0;
    circle.attractors = {back};
    Block free = circle;
    free.flags &= ~Block::kAttractor;
    free.attractors.clear();

    const auto furthest = [](const Block& block) {
        scene::ParticleEmitter emitter(block, 1);
        scene::EmitterPlace at;
        at.position = {10, 20, 30};
        emitter.place(at);
        emitter.start(false);
        scene::EffectConditions conditions;
        float most = 0;
        for (int i = 0; i < 300; ++i) {
            emitter.update(0.1f, conditions);
            for (const auto& p : emitter.particles()) {
                const float dx = p.position[0] - 10, dy = p.position[1] - 20, dz = p.position[2] - 30;
                most = std::max(most, std::sqrt(dx * dx + dy * dy + dz * dz));
            }
        }
        return most;
    };
    // The pull is twice the push, so a circle stays close and comes back. With no pull it wanders away.
    CHECK(furthest(circle) < 0.5f);
    CHECK(furthest(free) > 1);

    // A strength that runs over the range, the point moving with the emitter, and a kill radius.
    Block fall = stillParticles(Block::kBursts | Block::kAttractor, 1);
    fall.burstLimit = 1;
    fall.life = {40, 40};
    effects::Attractor point;
    point.type = 1;
    point.point = {0, 0, 1};
    point.strength.values = {5};
    point.killRadius = 0.2f;
    fall.attractors = {point};
    scene::ParticleEmitter emitter(fall, 1);
    scene::EmitterPlace at;
    at.scale = 2;
    emitter.place(at);
    emitter.start(false);
    scene::EffectConditions conditions;
    emitter.update(0.1f, conditions);
    CHECK(emitter.particles().size() == 1 && emitter.particles()[0].velocity[2] > 0);
    for (int i = 0; i < 40; ++i) {
        emitter.update(0.1f, conditions);
    }
    CHECK(emitter.particles().empty());
}

void metaParticlesPassOnAPicture() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    // Like a speech balloon: an effect whose metaparticle makes an effect holding an icon from a row of 16.
    effects::File file;
    Block icon = stillParticles(Block::kBursts | Block::kAcceptsPicture, 1);
    icon.burstLimit = 1;
    icon.life = {10, 10};
    icon.texture = "shared01";
    icon.atlasColumns = 16;
    icon.frameCycle = 1;
    Block plain = icon;
    plain.flags &= ~Block::kAcceptsPicture;
    plain.texture = "balloon";
    file.particles = {icon, plain};
    effects::VisualEffect bundle;
    bundle.components = {particlePart(0), particlePart(1)};
    addEffect(file, "bundle", bundle);

    effects::MetaParticleBlock meta;
    meta.flags = effects::MetaParticleBlock::kHoldCount;
    meta.life = {10, 10};
    meta.delay = {-1, -1};
    meta.gap = {-1, -1};
    meta.count.values = {1};
    meta.interval = 1;
    meta.size.values = {1};
    meta.effect = "bundle";
    file.metaParticles = {meta};
    effects::Component metaPart;
    metaPart.type = 2;
    metaPart.index = 0;
    metaPart.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect balloonEffect;
    balloonEffect.components = {metaPart};
    addEffect(file, "balloon", balloonEffect);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    const auto balloon = player.create("balloon");
    CHECK(balloon != nullptr);
    balloon->start(false);
    balloon->setPicture("shared04");
    balloon->setFirstFrame(9);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    int seen = 0;
    player.forEachParticleSystem([&](const Block& block, const scene::ParticleEmitter& emitter, const scene::EmitterPlace&) {
        ++seen;
        CHECK(emitter.texture() == (block.texture == "balloon" ? "balloon" : "shared04"));
        CHECK(emitter.firstFrame() == 9);
        for (const auto& p : emitter.particles()) {
            CHECK(p.firstFrame == 9);
        }
    });
    CHECK(seen == 2);
}

void aHardRestartLeavesNoGap() {
    using namespace ts2;
    effects::File file;
    auto held = stillParticles(effects::ParticleBlock::kHoldCount, 1);
    held.prewarm = 2.5f;
    file.particles.push_back(held);
    effects::VisualEffect glow;
    glow.components = {particlePart(0)};
    addEffect(file, "glow", glow);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    const auto showing = [&] {
        std::size_t n = 0;
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { n += emitter.particles().size(); });
        return n;
    };
    // As a plumbob's script does: a hard start, then later a hard stop and a new hard start between two updates.
    auto first = player.create("glow");
    first->start(true);
    player.update(0.1f, 0.1f);
    CHECK(showing() == 1);
    first->stop(true);
    auto second = player.create("glow");
    second->start(true);
    player.update(0.01f, 0.01f);
    CHECK(showing() == 1);
    // A hard start plays the prewarm, even with no time passing, and a soft start doesn't.
    second->stop(true);
    auto third = player.create("glow");
    third->start(true);
    player.update(0, 0);
    CHECK(showing() == 1);
    third->stop(true);
    auto fourth = player.create("glow");
    fourth->start(false);
    player.update(0, 0);
    CHECK(showing() == 0);
}

void sequencesPlayTheirItemsInTurn() {
    using namespace ts2;
    using Block = effects::ParticleBlock;
    effects::File file;
    file.particles.push_back(stillParticles(Block::kHoldCount, 1));
    file.particles.push_back(stillParticles(Block::kHoldCount, 2));
    effects::VisualEffect first, second;
    first.components = {particlePart(0)};
    second.components = {particlePart(1)};
    addEffect(file, "first", first);
    addEffect(file, "second", second);
    effects::SequenceBlock block;
    block.items = {{{1, 1}, "first"}, {{1, 1}, "second"}};
    block.flags = effects::SequenceBlock::kLetFinish;
    file.sequences.push_back(block);
    effects::Component part;
    part.type = 6;
    part.index = 0;
    part.orientation = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    effects::VisualEffect both;
    both.components = {part};
    addEffect(file, "both", both);

    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    auto effect = player.create("both");
    effect->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    const auto playing = [&](float count) {
        bool found = false;
        player.forEachParticleSystem([&](const auto& b, const auto& emitter, const auto&) { found = found || (b.count.values[0] == count && emitter.running() && !emitter.particles().empty()); });
        return found;
    };
    CHECK(playing(1) && !playing(2));
    player.update(1, 1);  // time's up: the second starts
    player.update(0.1f, 0.1f);
    CHECK(playing(2));
    // After the last item the sequence ends, here at once, its effect with it.
    player.update(1, 1);
    CHECK(!playing(2));
    player.update(0.1f, 0.1f);
    CHECK(!effect->running());
}

// A view's matrix and its inverse undo each other, as ambient occlusion finds places from depth with them.
void matrixInverseUndoesIt() {
    using ts2::render::Mat4;
    Mat4 turn;
    turn.m = {0, -1, 0, 3, 1, 0, 0, -2, 0, 0, 1, 5, 0, 0, 0, 1};
    const Mat4 view = Mat4::perspective(0.8f, 1.6f, 0.5f, 900) * turn;
    const Mat4 one = view * view.inverse();
    for (int i = 0; i < 16; ++i) {
        CHECK(std::abs(one.m[static_cast<std::size_t>(i)] - (i % 5 == 0 ? 1.0f : 0.0f)) < 0.001f);
    }
    // A view square on keeps a depth of 1 at the near plane and 0 at the far one.
    const Mat4 square = Mat4::orthographic(-32, 32, -32, 32, 50, 150);
    CHECK(std::abs(square.m[10] * -50 + square.m[11] - 1) < 0.001f && std::abs(square.m[10] * -150 + square.m[11]) < 0.001f);
    CHECK(std::abs(square.m[0] * 32 + square.m[3] - 1) < 0.001f);
    Mat4 flat;
    flat.m.fill(0);
    CHECK(flat.inverse().m[0] == 1 && flat.inverse().m[1] == 0);
}

// Over the particle target new particles thin out by target / count, and they come back as the count falls.
void particleTargetThinsNewParticles() {
    using namespace ts2;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 8));
    effects::VisualEffect e;
    e.components = {particlePart(0)};
    addEffect(file, "smoke", e);
    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    const auto effect = player.create("smoke");
    effect->start(false);
    player.update(0.1f, 0.1f);
    player.update(0.1f, 0.1f);
    CHECK(player.particleCount() == 8);
    CHECK(near(player.conditions().density, 1));
    player.setParticleTarget(4);
    player.update(0.1f, 0.1f);
    CHECK(near(player.conditions().density, 0.5f));
    player.setParticleTarget(8);
    player.update(0.1f, 0.1f);
    CHECK(near(player.conditions().density, 0.5f));  // 8 * 0.5 is still below the 8 there are
    player.setParticleTarget(100);
    player.update(0.1f, 0.1f);
    CHECK(near(player.conditions().density, 1));
}

// A queue plays one effect at a time, the highest priority next, and drops what has waited too long.
void objectEffectsPlayAQueueInTurn() {
    using namespace ts2;
    using scene::ObjectEffects;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect e;
    e.components = {particlePart(0)};
    for (const char* name : {"first", "low", "high", "late", "cleared"}) {
        addEffect(file, name, e);
    }
    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    ObjectEffects objects(player);
    ObjectEffects::Where where;
    where.state = ObjectEffects::Where::State::Here;
    const auto placeOf = [&](std::int16_t, const std::string&) { return where; };
    const auto ask = [&](const char* name, int priority, std::uint64_t expires) {
        objects.startQueued(5, name, "", 0, false, false, priority, expires, "", 0, placeOf);
    };
    ask("first", 1, 100);
    CHECK(objects.recordCount() == 1);  // nothing queued: it starts at once
    ask("low", 1, 100);
    ask("high", 9, 100);
    ask("late", 5, 10);
    CHECK(objects.recordCount() == 1);
    objects.advanceQueues(50, placeOf);
    CHECK(objects.recordCount() == 1);  // the first plays on

    objects.stop(5, "first", "", 0, true);
    objects.advanceQueues(50, placeOf);
    objects.stop(5, "low", "", 0, true);  // not started yet: nothing to stop
    CHECK(objects.recordCount() == 1);
    objects.stop(5, "high", "", 0, true);
    CHECK(objects.recordCount() == 0);
    objects.advanceQueues(50, placeOf);  // "late" has waited too long, so "low" is next
    CHECK(objects.recordCount() == 1);
    objects.stop(5, "low", "", 0, true);
    CHECK(objects.recordCount() == 0);
    objects.advanceQueues(50, placeOf);

    ask("first", 1, 100);
    CHECK(objects.recordCount() == 1);
    ask("cleared", 1, 100);
    objects.clearQueue(5);
    objects.stop(5, "first", "", 0, true);
    objects.advanceQueues(50, placeOf);
    CHECK(objects.recordCount() == 0);
}

void objectEffectsStartStopAndFollow() {
    using namespace ts2;
    using scene::ObjectEffects;
    effects::File file;
    file.particles.push_back(stillParticles(effects::ParticleBlock::kHoldCount, 1));
    effects::VisualEffect e;
    e.components = {particlePart(0)};
    addEffect(file, "smoke", e);
    addEffect(file, "steam", e);
    scene::EffectPlayer player(file, 1);
    player.setDetail(1);
    ObjectEffects objects(player);

    ObjectEffects::Where where;
    where.state = ObjectEffects::Where::State::Here;
    where.place.position = {1, 2, 3};
    const auto placeOf = [&](std::int16_t, const std::string& bone) {
        if (bone == "nothing") {
            ObjectEffects::Where none;
            none.state = ObjectEffects::Where::State::NoBone;
            return none;
        }
        return where;
    };
    // A bone the object lacks starts nothing, and an unknown name neither.
    objects.start(5, "smoke", "nothing", 0, ObjectEffects::Primitive, false, false, placeOf);
    objects.start(5, "no such effect", "", 0, ObjectEffects::Primitive, false, false, placeOf);
    CHECK(objects.recordCount() == 0);

    objects.start(5, "smoke", "", 0, ObjectEffects::Primitive, false, false, placeOf);
    objects.start(5, "steam", "", 0, ObjectEffects::AnyKind, true, false, placeOf);
    objects.start(6, "smoke", "", 0, ObjectEffects::Primitive, false, false, placeOf);
    CHECK(objects.recordCount() == 3);
    player.update(0.1f, 0.1f);
    CHECK(systemsPlaying(player) == 3);

    // They follow their object.
    where.place.position = {7, 8, 9};
    objects.follow(placeOf);
    player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { CHECK(near(emitter.where().position[0], 7)); });

    // A hidden effect goes on but isn't shown.
    where.hidden = true;
    objects.follow(placeOf);
    int shown = 0;
    player.forEachParticleSystem([&](const auto&, const auto&, const auto&) { ++shown; });
    CHECK(shown == 0);
    where.hidden = false;
    objects.follow(placeOf);

    // Stopping one of a kind leaves those with the keep flag and other objects' alone, and a hard stop forgets them.
    objects.stopAll(5, ObjectEffects::AnyKind, true);
    CHECK(objects.recordCount() == 2);
    objects.stop(5, "steam", "", 0, true);
    CHECK(objects.recordCount() == 1);

    // A gone object's effects end.
    where.state = ObjectEffects::Where::State::Gone;
    objects.follow(placeOf);
    CHECK(objects.recordCount() == 0);

    // Effects on an object still loading wait, unseen.
    where.state = ObjectEffects::Where::State::NotReady;
    objects.start(9, "smoke", "", 0, ObjectEffects::Primitive, false, false, placeOf);
    CHECK(objects.recordCount() == 1);
    objects.follow(placeOf);
    CHECK(objects.recordCount() == 1);
}

void effectPartsScaleByDetail() {
    using namespace ts2;
    effects::File file;
    auto flowing = stillParticles(0, 100);
    file.particles.push_back(flowing);
    auto part = particlePart(0);
    part.lowestDetail = 1;
    part.detailEnd = 5;
    part.rateByDetail = {0, 1};  // none at detail 1, all at detail 5
    part.timeScale = 2;
    effects::VisualEffect e;
    e.components = {part};
    addEffect(file, "e", e);

    auto madeAt = [&](float zoom) {
        scene::EffectPlayer player(file, 1);
        player.setDetail(zoom);
        auto effect = player.create("e");
        effect->start(false);
        player.update(0.5f, 0.5f);
        std::size_t n = 0;
        player.forEachParticleSystem([&](const auto&, const auto& emitter, const auto&) { n += emitter.particles().size(); });
        return n;
    };
    CHECK(madeAt(1) == 0);
    // Detail 3 of the range 1 to 5 is half way: half of 100 a second, for one second of time scaled 2.
    const std::size_t half = madeAt(3);
    CHECK(half >= 48 && half <= 52);
    // Between 3 and 4 it blends towards the next level's rate.
    const std::size_t more = madeAt(3.5f);
    CHECK(more >= 60 && more <= 65);
}

ts2::scene::EffectSurfaces twoStoreys(const std::vector<ts2::scene::WallInfo>& walls) {
    ts2::scene::EffectSurfaces s;
    s.highestLevel = 1;
    s.height = [](int level, float, float) { return level * 3.0f; };
    s.hasFloor = [](int level, float x, float) { return level == 0 || (level == 1 && x < 5); };
    s.walls = &walls;
    return s;
}

ts2::scene::WallInfo wallAlong(std::int16_t x0, std::int16_t y0, std::int16_t x1, std::int16_t y1, int level) {
    ts2::scene::WallInfo w;
    w.tiles = {x0, y0, x1, y1};
    w.level = level;
    return w;
}

using Point = std::array<float, 3>;

bool nearPoint(const Point& a, const Point& b) { return near(a[0], b[0], 1e-3f) && near(a[1], b[1], 1e-3f) && near(a[2], b[2], 1e-3f); }

void particlesStopAtFloorsAndCeilings() {
    using ts2::scene::hitFloors;
    const auto s = twoStoreys({});
    Point to{3, 1, -1}, n{};
    CHECK(hitFloors(s, {1, 1, 1}, 0, to, n) && nearPoint(to, {2, 1, 0}) && n[2] == 1);
    to = {1, 1, 0.05f};
    CHECK(hitFloors(s, {1, 1, 1}, 0.1f, to, n) && near(to[2], 0.1f) && n[2] == 1);
    to = {2, 1, 0.5f};
    CHECK(!hitFloors(s, {1, 1, 1}, 0.1f, to, n) && nearPoint(to, {2, 1, 0.5f}));
    to = {1, 1, 4};
    CHECK(hitFloors(s, {1, 1, 2}, 0.5f, to, n) && near(to[2], 2.5f) && n[2] == -1);
    to = {8, 1, 4};
    CHECK(!hitFloors(s, {8, 1, 2}, 0.5f, to, n));
    to = {1, 1, 2};
    CHECK(hitFloors(s, {1, 1, 4}, 0, to, n) && near(to[2], 3) && n[2] == 1);
    to = {8, 1, 2};
    CHECK(!hitFloors(s, {8, 1, 4}, 0, to, n));
    to = {2, 1, 0.05f};
    CHECK(hitFloors(s, {1, 1, 0.05f}, 0.1f, to, n) && nearPoint(to, {2, 1, 0.1f}));
    CHECK(near(ts2::scene::floorUnder(s, {1, 1, 2.9f}), 0) && near(ts2::scene::floorUnder(s, {1, 1, 3}), 3));
}

void particlesStopAtWalls() {
    using ts2::scene::hitWalls;
    std::vector<ts2::scene::WallInfo> walls{wallAlong(4, 0, 4, 10, 0)};
    const auto s = twoStoreys(walls);
    Point to{5, 3, 2}, n{};
    CHECK(hitWalls(s, {3, 1, 1}, 0, to, n) && nearPoint(to, {3.999f, 2, 1}) && near(n[0], -1));
    to = {3, 1, 1};
    CHECK(hitWalls(s, {5, 1, 1}, 0, to, n) && nearPoint(to, {4.001f, 1, 1}) && near(n[0], 1));
    to = {3.8f, 2, 1.5f};
    CHECK(hitWalls(s, {3, 2, 1}, 0.5f, to, n) && nearPoint(to, {3.499f, 2, 1.5f}));
    to = {3.7f, 2, 1};
    CHECK(hitWalls(s, {3.6f, 2, 1}, 0.5f, to, n) && nearPoint(to, {3.499f, 2, 1}));
    to = {3, 2, 1};
    CHECK(!hitWalls(s, {3.6f, 2, 1}, 0.5f, to, n));
    to = {5, 12, 1};
    CHECK(!hitWalls(s, {3, 12, 1}, 0, to, n));
    to = {5, 1, 4};
    CHECK(!hitWalls(s, {3, 1, 4}, 0, to, n));
    walls[0].blocksLight = false;
    to = {5, 3, 1};
    CHECK(!hitWalls(s, {3, 1, 1}, 0, to, n));
    walls = {wallAlong(0, 0, 4, 4, 0)};
    to = {3, 1, 1};
    CHECK(hitWalls(s, {1, 3, 1}, 0, to, n) && near(n[0], -std::sqrt(0.5f)) && near(n[1], std::sqrt(0.5f)));
}

ts2::effects::Collider floorPlane() {
    ts2::effects::Collider c;
    c.point = {-1, -1, 0};
    c.edgeA = {2, 0, 0};
    c.edgeB = {0, 2, 0};
    c.bounce = 0.5f;
    c.slide = 1;
    c.bounceEffect = "tap";
    c.deathEffect = "gone";
    return c;
}

void particlesBounceOffPlanes() {
    using namespace ts2;
    auto b = stillParticles(effects::ParticleBlock::kHoldCount | 0x8, 1);
    b.size.values = {1};
    b.aspect.values = {1};
    b.directionLow = b.directionHigh = {0, 0, -1};
    b.speed = {2, 2};
    b.spawnLow = b.spawnHigh = {0, 0, 0.1f};
    b.colliders = {floorPlane()};
    const auto after = [&b](float seconds) {
        scene::ParticleEmitter e(b, 1);
        e.start(false);
        e.update(0.001f, {});
        e.update(seconds, {});
        std::pair<std::vector<scene::Particle>, std::vector<std::string>> out{e.particles(), {}};
        for (const auto& hit : e.takeHits()) {
            out.second.push_back(*hit.effect);
        }
        return out;
    };
    const auto bounced = after(1.0f / 15);
    CHECK(bounced.first.size() == 1 && near(bounced.first[0].position[2], 0) && near(bounced.first[0].velocity[2], 1));
    CHECK(bounced.second == std::vector<std::string>{"tap"});
    b.colliders[0].stop = 5;
    CHECK(near(after(1.0f / 15).first[0].velocity[2], 0));
    b.colliders[0].stop = 0;
    b.spawnLow = b.spawnHigh = {2, 0, 0.1f};
    CHECK(near(after(1.0f / 15).first[0].velocity[2], -2));
    b.spawnLow = b.spawnHigh = {0, 0, -0.1f};
    CHECK(near(after(1.0f / 15).first[0].velocity[2], -2));
    b.spawnLow = b.spawnHigh = {0, 0, 0.1f};
    b.colliders[0].deathChance = 1;
    const auto died = after(1.0f / 15);
    CHECK(died.first.empty() && !died.second.empty() && died.second[0] == "gone");
}

void particlesMeetTheLotInTheirParentsSpace() {
    using namespace ts2;
    auto b = stillParticles(effects::ParticleBlock::kHoldCount | 0x8, 1);
    b.life = {100, 100};
    b.size.values = {0};
    b.aspect.values = {1};
    b.directionLow = b.directionHigh = {1, 0, 0};
    b.speed = {1, 1};
    b.gravity = {0, 0, -1};
    effects::Collider c;
    c.kind = effects::Collider::Kind::WallsAndFloors;
    c.slide = 1;
    c.bounceEffect = "tap";
    b.colliders = {c};
    const std::vector<scene::WallInfo> walls{wallAlong(0, 12, 20, 12, 0)};
    auto s = twoStoreys(walls);
    s.place.position = {500, 600, 40};
    s.place.rotation = {0, 1, 0, -1, 0, 0, 0, 0, 1};
    scene::EffectConditions conditions;
    conditions.surfaces = &s;
    scene::EmitterPlace parent;
    parent.position = scene::placed({10, 10, 1}, s.place);
    scene::ParticleEmitter e(b, 1);
    e.place({}, parent);
    e.start(false);
    for (int i = 0; i < 100; ++i) {
        e.update(0.05f, conditions);
    }
    CHECK(e.particles().size() == 1);
    const auto at = scene::placedBack(scene::placed(e.particles()[0].position, parent), s.place);
    CHECK(near(at[0], 10, 1e-3f) && near(at[1], 12, 0.01f) && at[1] < 12 && near(at[2], 0, 0.01f));
    CHECK(!e.takeHits().empty() && e.takeHits().empty());

    b.pin = effects::ParticleBlock::Pin::Floor;
    b.pinOffset = {1, 0, 0.25f};
    b.gravity = {};
    b.speed = {0, 0};
    scene::ParticleEmitter pinned(b, 1);
    pinned.place({}, parent);
    pinned.start(false);
    pinned.update(0.05f, conditions);
    CHECK(nearPoint(scene::placedBack(scene::placed(pinned.particles().at(0).position, parent), s.place), {11, 10, 0.25f}));
}

void metaParticlesBounceOffPlanes() {
    using namespace ts2;
    auto file = fleetFile(0x20, 1);
    auto& meta = file.metaParticles[0];
    meta.spawnLow = meta.spawnHigh = {0, 0, 0.5f};
    meta.directionLow = meta.directionHigh = {0, 0, -1};
    meta.speed = {1, 1};
    meta.colliders = {floorPlane()};
    meta.colliders[0].bounce = 1;
    scene::EffectPlayer player(file, 3);
    player.setDetail(1);
    auto effect = player.create("fleet");
    effect->start(false);
    for (int i = 0; i < 20; ++i) {
        player.update(0.05f, 0.05f);
    }
    int boats = 0;
    player.forEachModel([&](const effects::ModelBlock&, const scene::EmitterPlace& p, const std::array<float, 4>&) {
        ++boats;
        CHECK(p.position[2] > 0.35f && p.position[2] < 0.65f);
    });
    CHECK(boats == 1);
}

void heldParticlesAreReplacedWhenTheyDie() {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(Block::kHoldCount, 1.2f);  // any part of a particle makes a whole one
    b.life = {1, 1};
    ts2::scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(0.5f, {});
    CHECK(e.particles().size() == 2 && near(e.particles()[0].age, 0.5f));
    e.update(0.5f, {});
    CHECK(e.particles().size() == 2 && near(e.particles()[1].age, 0.5f));
    // The density setting has no say.
    ts2::effects::ParticleBlock many = stillParticles(Block::kHoldCount, 50);
    ts2::scene::ParticleEmitter held(many, 1);
    held.start(false);
    ts2::scene::EffectConditions thin;
    thin.density = 0.1f;
    held.update(0.1f, thin);
    CHECK(held.particles().size() == 50);
}

void burstsComeEachCycleAgedByHowLateTheyAre() {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(Block::kBursts, 3);
    b.life = {5, 5};
    b.interval = 2;
    b.burstLimit = 2;
    ts2::scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(0.5f, {});
    CHECK(e.particles().size() == 3 && near(e.particles()[0].age, 0.5f));
    e.update(1.0f, {});
    CHECK(e.particles().size() == 3);
    e.update(0.5f, {});
    CHECK(e.particles().size() == 6 && near(e.particles()[3].age, 0.0f) && near(e.particles()[0].age, 2.0f));
    // The limit reached, it stops itself and ends when the last particle has gone.
    CHECK(e.running());
    e.update(3.0f, {});
    CHECK(e.particles().size() == 3 && e.running());
    e.update(2.0f, {});
    CHECK(e.particles().empty() && !e.running());

    // A burst of up to 20 is always played in full, a larger one follows the density.
    ts2::scene::EffectConditions half;
    half.density = 0.5f;
    auto small = stillParticles(Block::kBursts, 20);
    ts2::scene::ParticleEmitter full(small, 1);
    full.start(false);
    full.update(0.1f, half);
    CHECK(full.particles().size() == 20);
    auto large = stillParticles(Block::kBursts, 21);
    ts2::scene::ParticleEmitter thinned(large, 1);
    thinned.start(false);
    thinned.update(0.1f, half);
    CHECK(thinned.particles().size() == 11);
}

void flowingParticlesFollowTheRateOverACycle() {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(0, 30);
    b.life = {100, 100};
    ts2::scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(0.5f, {});
    CHECK(e.particles().size() >= 14 && e.particles().size() <= 15);
    ts2::scene::EffectConditions half;
    half.density = 0.5f;
    e.update(0.5f, half);
    CHECK(e.particles().size() >= 21 && e.particles().size() <= 23);

    // Once it has played its cycles it stops, unless it holds the last. A step of 1/15 second is a little
    // over that as a float, so the 15th step already ends the cycle, before making its particles.
    auto limited = b;
    limited.burstLimit = 1;
    ts2::scene::ParticleEmitter once(limited, 1);
    once.start(false);
    once.update(3.0f, {});
    CHECK(once.particles().size() >= 27 && once.particles().size() <= 28);
    limited.flags = Block::kSustain;
    ts2::scene::ParticleEmitter kept(limited, 1);
    kept.start(false);
    kept.update(3.0f, {});
    CHECK(kept.particles().size() >= 89 && kept.particles().size() <= 90);

    // New particles spread back along the way the emitter moved, unless it jumped.
    ts2::scene::ParticleEmitter moving(b, 1);
    moving.start(false);
    moving.place({{1, 0, 0, 0, 1, 0, 0, 0, 1}, 1, {0.9f, 0, 0}});
    moving.update(1.0f, {});
    float lowest = 1, highest = 0;
    for (const auto& p : moving.particles()) {
        lowest = std::min(lowest, p.position[0]);
        highest = std::max(highest, p.position[0]);
    }
    CHECK(lowest < 0.1f && highest > 0.8f);
    ts2::scene::ParticleEmitter jumping(b, 1);
    jumping.start(false);
    jumping.place({{1, 0, 0, 0, 1, 0, 0, 0, 1}, 1, {5, 0, 0}});
    jumping.update(1.0f, {});
    CHECK(!jumping.particles().empty() && near(jumping.particles().front().position[0], 5));
}

void particlesMoveAsTheGameMovesThem() {
    using Block = ts2::effects::ParticleBlock;
    // In one step: speed changes by the force and the drag, the position by the mean of the two speeds.
    auto b = stillParticles(Block::kHoldCount, 1);
    b.speed = {3, 3};
    b.gravity = {0, 0, -2};
    ts2::scene::ParticleEmitter fall(b, 1);
    fall.start(false);
    fall.update(1, {});
    CHECK(near(fall.particles()[0].velocity[2], 1) && near(fall.particles()[0].position[2], 2));
    fall.update(1, {});
    CHECK(near(fall.particles()[0].velocity[2], -1) && near(fall.particles()[0].position[2], 2));

    b.gravity = {};
    b.drag = 0.02f;
    ts2::scene::ParticleEmitter slowing(b, 1);
    slowing.start(false);
    slowing.update(1, {});
    CHECK(near(slowing.particles()[0].velocity[2], 2.94f) && near(slowing.particles()[0].position[2], 2.97f));

    // More than 5% of its speed lost in a step: steps of at most 1/15 second, position first.
    b.drag = 0.9f;
    ts2::scene::ParticleEmitter stepping(b, 1);
    stepping.start(false);
    stepping.update(0.1f, {});
    CHECK(near(stepping.particles()[0].position[2], 0.294f) && near(stepping.particles()[0].velocity[2], 2.7354f));
}

void newParticlesStartWhereTheBlockAndPlaceSay() {
    using Block = ts2::effects::ParticleBlock;
    // The place turns, scales and moves the start, and only turns the speed.
    auto b = stillParticles(Block::kHoldCount, 1);
    b.spawnLow = b.spawnHigh = {1, 0, 0};
    b.directionLow = b.directionHigh = {1, 0, 0};
    b.speed = {1, 1};
    ts2::scene::ParticleEmitter e(b, 1);
    e.place({{0, -1, 0, 1, 0, 0, 0, 0, 1}, 2, {10, 0, 0}});
    e.start(false);
    e.update(1e-4f, {});
    const auto& p = e.particles()[0];
    CHECK(near(p.position[0], 10) && near(p.position[1], 2, 1e-3f) && near(p.velocity[1], 1) && near(p.velocity[0], 0));

    // No direction at all flies along x.
    auto still = stillParticles(Block::kHoldCount, 1);
    still.directionLow = still.directionHigh = {0, 0, 0};
    still.speed = {2, 2};
    ts2::scene::ParticleEmitter along(still, 1);
    along.start(false);
    along.update(1e-4f, {});
    CHECK(near(along.particles()[0].velocity[0], 2));

    // A blast pushes away from its centre, on top of the speed.
    still.speed = {0, 0};
    still.spawnLow = still.spawnHigh = {3, 0, 0};
    still.blast = 5;
    ts2::scene::ParticleEmitter blasted(still, 1);
    blasted.start(false);
    blasted.update(1e-4f, {});
    CHECK(near(blasted.particles()[0].velocity[0], 5));

    // A particle flying from where it started heads away from the middle.
    auto outward = stillParticles(Block::kHoldCount | Block::kDirectionIsSpawn, 1);
    outward.spawnLow = outward.spawnHigh = {0, 4, 0};
    outward.speed = {1, 1};
    ts2::scene::ParticleEmitter away(outward, 1);
    away.start(false);
    away.update(1e-4f, {});
    CHECK(near(away.particles()[0].velocity[1], 1));

    // A ball and a torus fill the spawn box.
    auto ball = stillParticles(Block::kHoldCount | Block::kBall, 300);
    ball.spawnLow = {-1, -1, -1};
    ball.spawnHigh = {1, 1, 1};
    ts2::scene::ParticleEmitter inBall(ball, 1);
    inBall.start(false);
    inBall.update(1e-4f, {});
    CHECK(inBall.particles().size() == 300);
    for (const auto& q : inBall.particles()) {
        CHECK(std::hypot(q.position[0], q.position[1], q.position[2]) <= 1.001f);
    }
    auto torus = stillParticles(Block::kHoldCount, 300);
    torus.spawnLow = ball.spawnLow;
    torus.spawnHigh = ball.spawnHigh;
    torus.ring = 0.5f;
    ts2::scene::ParticleEmitter inTorus(torus, 1);
    inTorus.start(false);
    inTorus.update(1e-4f, {});
    for (const auto& q : inTorus.particles()) {
        const float across = std::hypot(q.position[0], q.position[1]);
        CHECK(across >= 0.499f && across <= 1.001f && std::fabs(q.position[2]) <= 0.5f);
    }
}

void particleStopsFollowTheirKind() {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(Block::kHoldCount, 2);
    b.life = {1, 1};
    b.deathEffect = "smoke";
    // Soft: no new ones, the living finish and play their death effect.
    ts2::scene::ParticleEmitter soft(b, 1);
    soft.start(false);
    soft.update(0.1f, {});
    soft.stop(false);
    soft.update(0.1f, {});
    CHECK(soft.running() && soft.particles().size() == 2);
    soft.update(1, {});
    CHECK(!soft.running() && soft.takeDeaths().size() == 2 && soft.takeDeaths().empty());
    // Hard: gone at once, with no death effects.
    ts2::scene::ParticleEmitter hard(b, 1);
    hard.start(false);
    hard.update(0.1f, {});
    hard.stop(true);
    CHECK(!hard.running() && hard.particles().empty() && hard.takeDeaths().empty());
    // A cycle that kills ends the last cycle's particles, death effects and all.
    auto kills = stillParticles(Block::kBursts | Block::kCycleKill, 1);
    kills.deathEffect = "smoke";
    ts2::scene::ParticleEmitter cycles(kills, 1);
    cycles.start(false);
    cycles.update(1, {});
    CHECK(cycles.particles().size() == 1 && cycles.takeDeaths().size() == 1);
}

void particleStartsWaitAndPrewarm() {
    using Block = ts2::effects::ParticleBlock;
    // Prewarm is played by the first update, with emission a little short of it.
    auto b = stillParticles(Block::kHoldCount, 1);
    b.life = {100, 100};
    b.prewarm = 10;
    ts2::scene::ParticleEmitter warm(b, 1);
    warm.start(true);
    warm.update(0.1f, {});
    CHECK(near(warm.particles()[0].age, 9.99f, 1e-3f));
    ts2::scene::ParticleEmitter cold(b, 1);
    cold.start(false);
    cold.update(0.1f, {});
    CHECK(near(cold.particles()[0].age, 0.1f));
    // A start with prewarm doesn't restart a block with a cycle limit.
    auto limited = b;
    limited.burstLimit = 1;
    ts2::scene::ParticleEmitter refused(limited, 1);
    refused.start(true);
    CHECK(!refused.running());

    auto waits = stillParticles(Block::kHoldCount, 1);
    waits.delay = {1, 1};
    ts2::scene::ParticleEmitter later(waits, 1);
    later.start(false);
    later.update(0.5f, {});
    CHECK(later.particles().empty());
    later.update(1, {});
    CHECK(later.particles().size() == 1 && near(later.particles()[0].age, 0.5f));
}

void particleWalkPushesThemAbout() {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(Block::kHoldCount | Block::kRandomWalk, 1);
    b.walk.retime = {100, 100};
    b.walk.speed = {2, 2};
    ts2::scene::ParticleEmitter e(b, 7);
    e.start(false);
    e.update(1, {});
    const auto& v = e.particles()[0].velocity;
    CHECK(near(std::hypot(v[0], v[1], v[2]), 2));
    // A retime of 0 in a broken file doesn't hang.
    b.walk.retime = {0, 0};
    ts2::scene::ParticleEmitter stuck(b, 7);
    stuck.start(false);
    stuck.update(1, {});
    CHECK(stuck.particles().size() == 1);
}

// The six corners of one sprite of a block, with a camera looking along +y with z up.
std::vector<ts2::scene::ParticleVertex> oneSprite(const ts2::effects::ParticleBlock& b, const ts2::scene::EmitterPlace& parent = {}) {
    ts2::scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(1e-5f, {});
    std::vector<ts2::scene::ParticleVertex> out;
    ts2::scene::appendParticleQuads(b, e, parent, {}, out);
    return out;
}

ts2::effects::ParticleBlock spriteBlock(float size, float aspect = 1) {
    using Block = ts2::effects::ParticleBlock;
    auto b = stillParticles(Block::kHoldCount, 1);
    b.size.values = {size};
    b.aspect.values = {aspect};
    b.alpha.values = {1};
    return b;
}

bool cornerIs(const ts2::scene::ParticleVertex& v, float x, float y, float z) {
    return near(v.position[0], x, 1e-3f) && near(v.position[1], y, 1e-3f) && near(v.position[2], z, 1e-3f);
}

void particleSpritesFaceAndSizeAsTheGame() {
    using Block = ts2::effects::ParticleBlock;
    // Size is the height, the aspect narrows the width. The texture's top is at the sprite's top.
    auto sprite = oneSprite(spriteBlock(2, 0.5f));
    CHECK(sprite.size() == 6);
    CHECK(cornerIs(sprite[0], -0.5f, 0, 1) && sprite[0].uv == (std::array<float, 2>{0, 0}));
    CHECK(cornerIs(sprite[1], -0.5f, 0, -1) && sprite[1].uv == (std::array<float, 2>{0, 1}));
    CHECK(cornerIs(sprite[2], 0.5f, 0, -1) && sprite[2].uv == (std::array<float, 2>{1, 1}));
    CHECK(cornerIs(sprite[5], 0.5f, 0, 1) && sprite[5].uv == (std::array<float, 2>{1, 0}));

    // A quarter turn, in full turns: the top goes toward -x. The aspect narrows it first...
    auto turning = spriteBlock(2, 0.5f);
    turning.rotation.values = {0.25f};
    auto turned = oneSprite(turning);
    CHECK(cornerIs(turned[0], -0.5f, 0, -1));
    CHECK(near(turned[5].position[0], turned[0].position[0], 1e-3f) && near(turned[5].position[2] - turned[0].position[2], 2));
    // ...or after, along the turned width.
    turning.flags |= Block::kAspectAfterTurn;
    auto late = oneSprite(turning);
    CHECK(near(std::fabs(late[5].position[2] - late[0].position[2]), 1));

    // Pivots add to the middle, in shares of its size.
    auto moved = spriteBlock(2);
    moved.pivots = {{0.5f, 0, 0}};
    auto pivoted = oneSprite(moved);
    CHECK(cornerIs(pivoted[1], -2, 0, -1));

    // A ground sprite's top runs along the direction particles leave in, flat.
    auto ground = spriteBlock(2);
    ground.alignment = Block::Ground;
    ground.directionLow = ground.directionHigh = {1, 0, 0};
    auto flat = oneSprite(ground);
    CHECK(cornerIs(flat[0], 1, 1, 0) && cornerIs(flat[1], -1, 1, 0));

    // A sprite that stretches runs along its flight, longer past the block's speed.
    auto stretching = spriteBlock(1);
    stretching.directionLow = stretching.directionHigh = {1, 0, 0};
    stretching.speed = {4, 4};
    stretching.stretch = 2;
    auto long1 = oneSprite(stretching);
    CHECK(near(long1[0].position[0] - long1[1].position[0], 2, 1e-3f) && near(long1[0].position[2], long1[1].position[2], 1e-3f));

    // The parent's scale and place carry it.
    auto carried = oneSprite(spriteBlock(2), {{1, 0, 0, 0, 1, 0, 0, 0, 1}, 2, {10, 0, 0}});
    CHECK(cornerIs(carried[1], 8, 0, -2));

    CHECK(ts2::scene::particleDrawLayer(spriteBlock(1)) == 17);
    auto layered = spriteBlock(1);
    layered.layer = 7;
    CHECK(ts2::scene::particleDrawLayer(layered) == 73);
    layered.layer = 3;
    layered.flags |= Block::kDirectLayer;
    CHECK(ts2::scene::particleDrawLayer(layered) == 13);
    layered.layer = 0;
    CHECK(ts2::scene::particleDrawLayer(layered) == 0);
}

void particleSpritesTakeTheirFrameAndColour() {
    // Frames go along a row, then down, and wrap over the cycle from the first frame.
    auto b = spriteBlock(1);
    b.atlasColumns = 4;
    b.atlasRows = 2;
    b.framesPerSecond = 2;
    b.firstFrame = 1;
    ts2::scene::ParticleEmitter e(b, 1);
    e.start(false);
    e.update(2.5f, {});  // frame 2 * 2.5 + 1 = 6: the third of the second row
    std::vector<ts2::scene::ParticleVertex> out;
    ts2::scene::appendParticleQuads(b, e, {}, {}, out);
    CHECK(near(out[0].uv[0], 0.5f) && near(out[0].uv[1], 0.5f) && near(out[2].uv[0], 0.75f) && near(out[2].uv[1], 1));
    b.frameCycle = 3;
    out.clear();
    ts2::scene::appendParticleQuads(b, e, {}, {}, out);
    CHECK(near(out[0].uv[0], 0.75f) && near(out[0].uv[1], 0));  // (6 - 1) % 3 + 1 = 3, the last of the first row

    // Colour blends over the life, in 256ths kept below 256.
    auto colour = spriteBlock(1);
    colour.colours = {{1, 0, 0}, {0, 0, 1}};
    colour.alpha.values = {0.5f};
    ts2::scene::ParticleEmitter c(colour, 1);
    c.start(false);
    c.update(5, {});
    out.clear();
    ts2::scene::appendParticleQuads(colour, c, {}, {}, out);
    CHECK((out[0].colour == std::array<std::uint8_t, 4>{128, 0, 128, 128}));

    // Toward the screen's edge, by a slope and a base from the block.
    auto fading = spriteBlock(2);
    fading.screenEdge = {48, 51, 0, 255};
    auto middle = oneSprite(fading);
    CHECK(middle[0].colour[3] == 255);
    fading.spawnLow = fading.spawnHigh = {5, 0, 0};
    auto outside = oneSprite(fading);
    CHECK(outside[0].colour[3] == 51);
    CHECK(near(outside[0].position[2] - outside[1].position[2], 2));
}

void brokenParticleBlocksStayWithinLimits() {
    using Block = ts2::effects::ParticleBlock;
    auto notNumber = stillParticles(Block::kHoldCount, 1);
    notNumber.life[0] = std::numeric_limits<float>::quiet_NaN();
    ts2::scene::ParticleEmitter none(notNumber, 1);
    none.start(false);
    none.update(1, {});
    CHECK(none.particles().empty());

    auto flood = stillParticles(0, 1e30f);
    ts2::scene::ParticleEmitter flowing(flood, 1);
    flowing.start(false);
    flowing.update(1, {});
    CHECK(flowing.particles().size() <= 10000);

    auto rapid = stillParticles(Block::kBursts, 1);
    rapid.interval = 0;
    rapid.life = {1e6f, 1e6f};
    ts2::scene::ParticleEmitter bursting(rapid, 1);
    bursting.start(false);
    bursting.update(1000, {});
    CHECK(bursting.particles().size() <= 10000);
}

// The Fade Distance's rule, as the game works it out each frame in lot view. Nothing fades while the
// camera is over the lot (its far edges included). From beyond the lot, a prop fades when it is
// nearer than the lot's middle, to (distance squared over Fade Distance squared) to the fourth.
void propsFadeAsTheGameFadesThem() {
    namespace propfade = ts2::scene::propfade;
    const std::array<float, 2> lot{30, 40};
    CHECK(!propfade::reach({0, 0, 15}, lot) && !propfade::reach({30, 40, 15}, lot) && !propfade::reach({12, 20, 15}, lot));
    // South of the lot: only the distance along y to the lot's middle counts.
    const std::array<float, 3> eye{10, -20, 15};
    const auto reach = propfade::reach(eye, lot);
    CHECK(reach && *reach == 1600);
    if (!reach) {
        return;
    }
    const float fade = 50.0f * 50.0f;
    // To the box's middle on both axes (dx -4, dy 9), and the camera 11 above its 4 high top.
    const propfade::Box bush{{5, -12, 0}, {7, -10, 4}};
    const auto a = propfade::alpha(bush, eye, *reach, fade);
    CHECK(a && std::fabs(*a - static_cast<float>(std::pow(218.0 / 2500.0, 4.0))) < 1e-9f);
    // A camera within the box's span on an axis counts nothing along it. Below a tall prop's top
    // its height is left out.
    const propfade::Box tree{{8, -14, 0}, {12, -12, 25}};
    const auto b = propfade::alpha(tree, eye, *reach, fade);
    CHECK(b && std::fabs(*b - static_cast<float>(std::pow(49.0 / 2500.0, 4.0))) < 1e-9f);
    // Nothing fades beyond the lot's middle or the Fade Distance, and a prop below the lot's level
    // is left as it was.
    CHECK(propfade::alpha({{5, 30, 0}, {7, 32, 4}}, eye, *reach, fade) == 1.0f);
    CHECK(propfade::alpha({{5, -12, 0}, {7, -10, 4}}, eye, *reach, 100.0f) == 1.0f);
    CHECK(!propfade::alpha({{5, -12, -3}, {7, -10, -1}}, eye, *reach, fade));
    // The camera inside a prop's box makes it all but invisible.
    CHECK(propfade::alpha({{9, -21, 10}, {11, -19, 16}}, eye, *reach, fade) == 0.0f);
}

// Lot view fades only the plants and decorations taller than 15 or with ground within 3 tiles of
// the lot. These are the game's own trees around a 3 by 3 tile lot at tiles (56, 43): each side of a
// ground rectangle less than 0.07 of a tile short of the next tile line counts as on it.
void onlyPropsNearTheLotFade() {
    namespace propfade = ts2::scene::propfade;
    const std::array<int, 4> lot{56, 43, 59, 46};
    const propfade::Box low{{0, 0, -9}, {1, 1, 1}};
    // Its west side 0.06 short of line 63 starts there, past the area's last line (62).
    CHECK((propfade::groundTiles({629.386f, 403.201f, 637.829f, 410.671f}) == std::array<int, 4>{63, 40, 64, 41}));
    CHECK(!propfade::fadesInLotView(low, propfade::groundTiles({629.386f, 403.201f, 637.829f, 410.671f}), lot));
    CHECK(propfade::fadesInLotView(low, propfade::groundTiles({628.413f, 442.495f, 638.112f, 451.117f}), lot));
    // Its north side reaches line 40, the area's first.
    CHECK(propfade::fadesInLotView(low, propfade::groundTiles({576.221f, 377.921f, 592.808f, 394.323f}), lot));
    CHECK(!propfade::fadesInLotView(low, propfade::groundTiles({591.71f, 499.597f, 599.845f, 507.733f}), lot));
    // A tall one fades wherever it stands.
    CHECK(propfade::fadesInLotView({{0, 0, -9}, {1, 1, 16}}, propfade::groundTiles({0, 0, 10, 10}), lot));
    CHECK(propfade::groundTiles({std::nanf(""), 0, 1e30f, -1e30f})[0] == 0);
}

void theTopOfAnInstanceIsWhereItStands() {
    ts2::scene::Scene scene;
    scene.meshes.resize(2);
    scene.meshes[0].primitives.resize(2);
    scene.meshes[0].primitives[0].positions = {0, 0, -1, 1, 0, 0.5f};
    scene.meshes[0].primitives[1].positions = {0, 2, 1.67f};
    ts2::scene::Instance instance;
    instance.mesh = 0;
    instance.transform = ts2::scene::Transform::at(10, 20, 6, 1.5f);
    const auto top = ts2::scene::topOfInstance(scene, instance);
    CHECK(top && std::abs(*top - 7.67f) < 1e-4f);
    instance.mesh = 1;
    CHECK(!ts2::scene::topOfInstance(scene, instance));
    instance.mesh = 2;
    CHECK(!ts2::scene::topOfInstance(scene, instance));
}

// A neighbor's imposter fades by the same reach, from its distance with the camera's height above
// the lot's level, less the camera's height under its top squared, at any height, curve squared.
void imposterFadeIsSquared() {
    namespace propfade = ts2::scene::propfade;
    const std::array<float, 3> eye{10, -20, 15};
    const float reach = 1600, fade = 50.0f * 50.0f;
    // To the middle on both axes (dx -4, dy 9), the camera 15 up, 10 under the 25 high top: 16 + 81
    // + 225 - 100.
    const propfade::Box house{{5, -12, 0}, {7, -10, 25}};
    const float a = propfade::imposterAlpha(house, eye, reach, fade);
    CHECK(std::fabs(a - static_cast<float>(std::pow(222.0 / 2500.0, 2.0))) < 1e-7f);
    CHECK(propfade::imposterAlpha({{5, 30, 0}, {7, 32, 4}}, eye, reach, fade) == 1.0f);
    // Below the lot's level an imposter still fades.
    CHECK(propfade::imposterAlpha({{5, -12, -3}, {7, -10, -1}}, eye, reach, fade) < 1.0f);
}

// A tree fades by how far in front of the camera it stands, not by its straight distance, and is solid
// from the fade distance on and beside or behind the camera.
void objectsFadeNearTheCamera() {
    namespace objectfade = ts2::scene::objectfade;
    const objectfade::View view{{1, 2, 3}, {0, 1, 0}, 10, 4, false};
    CHECK(std::fabs(objectfade::alphaAt(view, {1, 7, 3}) - 0.0625f) < 1e-6f);
    CHECK(std::fabs(objectfade::alphaAt(view, {-30, 7, 20}) - 0.0625f) < 1e-6f);
    CHECK(objectfade::alphaAt(view, {1, 12, 3}) == 1.0f);
    CHECK(objectfade::alphaAt(view, {1, 2, 3}) == 1.0f);
    CHECK(objectfade::alphaAt(view, {1, -3, 3}) == 1.0f);
    CHECK(objectfade::alphaAt(view, {1, std::nanf(""), 3}) == 1.0f);
    CHECK(objectfade::fadedByte(255, 0.0625f) == 16.0f / 255.0f);
}

// A cutscene's camera looks past what stands between it and the scene's actors: that fades away,
// and what is beside them or behind them stays.
void cutscenesSeePastWhatIsInTheWay() {
    namespace objectfade = ts2::scene::objectfade;
    using ts2::scene::propfade::Box;
    objectfade::View view{{0, 0, 1}, {0, 1, 0}, 1, 2, false, {}};
    objectfade::SubjectBox actors;
    actors.add({{-0.5f, 3.5f, 0}, {0.5f, 4.5f, 2}}, true);
    actors.add({{5, 3.9f, 0}, {5.2f, 4.1f, 0.2f}}, false);  // a small prop doesn't count
    const objectfade::Subject subject = actors.seenFrom(view, 1.0f);
    CHECK(std::fabs(subject.depth - 4) < 1e-5f && std::fabs(subject.box.low[2] - 0.6f) < 1e-5f && std::fabs(subject.box.high[2] - 1.9f) < 1e-5f);
    CHECK(subject.box.high[0] == 0.5f);
    const float half = std::sqrt(0.25f + 0.25f + 0.65f * 0.65f);
    CHECK(std::fabs(subject.size - 0.6f * half / (std::tan(0.5f) * 4)) < 1e-5f);
    const auto alpha = [&](const Box& box) {
        return objectfade::alphaBefore(view, subject, {(box.low[0] + box.high[0]) / 2, (box.low[1] + box.high[1]) / 2, box.low[2]}, box);
    };
    CHECK(alpha({{-0.2f, 1.8f, 0}, {0.2f, 2.2f, 2}}) == 0.0f);          // across the line
    const float radius = 2 * subject.size;  // how wide the view of the actors is halfway to them
    const float beside = (0.3f - radius / 4) / (radius * 3 / 4);
    CHECK(std::fabs(alpha({{-0.7f, 1.8f, 0}, {-0.3f, 2.2f, 2}}) - beside) < 1e-4f);  // just beside it
    // The same with only 0.2 of it before the actors' side, so it stays more solid.
    CHECK(std::fabs(alpha({{0.3f, 1.8f, 0}, {0.7f, 2.2f, 2}}) - (1 - (1 - beside) / 4)) < 1e-4f);
    CHECK(alpha({{-1.0f, 1.8f, 0}, {-0.6f, 2.2f, 2}}) == 1.0f);         // well beside it
    CHECK(alpha({{-0.2f, 4.5f, 0}, {0.2f, 4.9f, 2}}) == 1.0f);          // behind the actors
    CHECK(alpha({{-0.2f, 20, 0}, {0.2f, 21, 2}}) == 1.0f);
    CHECK(alpha({{0, 0, 0}, {-1, -1, -1}}) == 1.0f);                    // no box
    const objectfade::Subject none = objectfade::SubjectBox{}.seenFrom(view, 1.0f);
    CHECK(none.depth == 0 && none.size == 1);
}

// A placed prop's box is its model's box turned and moved, and the box around that.
void placedPropBoxesTurnWithTheProp() {
    ts2::scene::Mesh mesh;
    ts2::scene::Primitive p;
    p.positions = {0, 0, 0, 2, 1, 3};
    mesh.primitives.push_back(p);
    const auto box = ts2::scene::propfade::placedBox(mesh, ts2::scene::Transform::at(10, 0, 0, ts2::scene::kPi / 2));
    CHECK(box.has_value());
    if (box) {
        const std::array<float, 3> low{9, 0, 0}, high{10, 2, 3};
        for (std::size_t k = 0; k < 3; ++k) {
            CHECK(std::fabs(box->low[k] - low[k]) < 1e-5f && std::fabs(box->high[k] - high[k]) < 1e-5f);
        }
    }
    CHECK(!ts2::scene::propfade::placedBox(ts2::scene::Mesh{}, {}));
}

// An attic wall's top is the underside of the roof it closes, below its own top or above it.
void atticWallsReachTheRoofsUnderside() {
    ts2::scene::RoofShape roof;
    roof.eave = 3;
    roof.slope = 1;
    roof.thickness = 0.5f;
    roof.planes.push_back({0, 0, 1, 0});  // rising along x from x = 0
    ts2::scene::WallCeiling ceiling;
    CHECK(ceiling.at(1, 0, 6) == 6);
    ceiling.gables.push_back(&roof);
    CHECK(ceiling.at(1, 0, 6) == 3.5f && ceiling.at(5, 0, 6) == 7.5f);
    // A lower cross gable ending on the same line leaves the wall at the higher roof's underside.
    ts2::scene::RoofShape cross = roof;
    cross.planes = {{4, 0, 1, 0}};  // rising along x from x = 4
    ceiling.gables.push_back(&cross);
    CHECK(ceiling.at(5, 0, 6) == 7.5f);
    std::vector<ts2::scene::ThickWall> walls(3);
    walls[0].q = {0, 0, 1, 0, 3, 6, 3, 6};
    walls[0].points = {1, 2};
    walls[1].q = {1, 0, 2, 0, 3, 6, 3, 6};
    walls[1].points = {2, 3};
    walls[2].q = {1, 0, 1, 1, 3, 6, 3, 6};
    walls[2].points = {2, 4};
    for (auto& w : walls) {
        w.toRoof = true;
        w.ceiling.gables.push_back(&roof);
    }
    const auto hubs = ts2::scene::joinWalls(walls);
    CHECK(hubs.size() == 1 && hubs[0].top == 3.5f && hubs[0].tops.size() == hubs[0].corners.size());
    for (const auto& hub : hubs) {
        for (std::size_t k = 0; k < std::min(hub.tops.size(), hub.corners.size()); ++k) {
            CHECK(std::fabs(hub.tops[k] - std::max(3.0f, roof.height(hub.corners[k][0], hub.corners[k][1]) - roof.thickness)) < 1e-4f);
        }
    }
}

// A custom window lists no material names, so its wall masks are looked up by the names the game
// builds: model, tile offset, storey and face. They read back as the same masks, its group kept.
void wallMaskNamesAreBuiltAsTheGameBuildsThem() {
    const std::string model = "##0x1c050000!window-[meb-10.6.2021-a2b17]";
    CHECK(ts2::scene::wallMaskName(model, {0, 0, 0, "n", {}}) == model + "_0_0_0_n_wallmask");
    CHECK(ts2::scene::wallMaskName("Balkopat", {1, -1, 1, "s", {}}) == "Balkopat_1e_1n_1_s_wallmask");
    CHECK(ts2::scene::wallMaskName("door", {-2, 1, 0, "nw", {}}) == "door_2w_1s_0_nw_wallmask");
    const auto masks = ts2::scene::wallMasks({ts2::scene::wallMaskName("door", {-2, 1, 0, "nw", {}}) + "_txmt"});
    const auto door = masks.find("door");
    CHECK(door != masks.end() && door->second.size() == 1 && door->second[0].east == -2 && door->second[0].south == 1 &&
          door->second[0].face == "nw");
}

void aBoughtDoorsTilesFollowItsFacing() {
    const std::vector<ts2::scene::TileSpot> parts{{10.5f, 19.5f, 2}};
    const auto front = ts2::scene::objectTiles({10.5f, 20.5f, 2}, 2, parts);
    const auto back = ts2::scene::objectTiles({10.5f, 20.5f, 2}, 6, parts);
    CHECK(front.size() == 2 && front[0].east == 0 && front[0].south == 0 && front[1].east == 0 && front[1].level == 0);
    CHECK(back.size() == 2 && std::abs(front[1].south) == 1 && back[1].south == -front[1].south);
    const auto side = ts2::scene::objectTiles({10.5f, 20.5f, 1}, 4, parts);
    CHECK(side.size() == 2 && std::abs(side[1].east) == 1 && side[1].south == 0 && side[1].level == 1);
}

// A gable wall on G001 lot 39 has its own top at 9.75 and the roof's underside rising from 9.58 to
// 10.58 along it: its two pieces split where the underside passes 9.75, so neither sticks out past
// the roof. Tops that stay on one side, or touch it, need no split.
void gableWallsSplitWhereTheRoofCrossesTheirTop() {
    const auto s = ts2::scene::topCrossing(9.58f - 9.75f, 10.58f - 9.75f);
    CHECK(s && std::fabs(*s - 0.17f) < 1e-4f);
    CHECK(!ts2::scene::topCrossing(-1, -0.5f));
    CHECK(!ts2::scene::topCrossing(0.2f, 1));
    CHECK(!ts2::scene::topCrossing(0, 1));
}

// Past the saved storeys, a floor is a storey up from the highest saved one (an attic wall's top over
// a 0.75 foundation is 6.75, so its window's hole lines up with the window).
void heightsPastTheSavedStoreys() {
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = grid->height = 1;
    grid->levels = 2;
    grid->elementSize = 4;
    for (const float h : {0.75f, 3.75f}) {
        std::uint8_t bytes[4];
        std::memcpy(bytes, &h, 4);
        grid->elements.insert(grid->elements.end(), bytes, bytes + 4);
    }
    const ts2::scene::Heights heights(grid);
    CHECK(heights.corner(1, 0, 0) == 3.75f && heights.corner(2, 0, 0) == 6.75f && heights.corner(3, 0, 0) == 9.75f);
}

// A Sim walking over a slope rises smoothly with it: the surface height blends a tile's corners by
// where it stands, as the game's does, instead of taking the tile's average. Past the saved corners
// it keeps the height of those still there.
void aSimRisesSmoothlyOverASlope() {
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = grid->height = 2;
    grid->levels = 1;
    grid->elementSize = 4;
    // Corners (x, y): (0, 0) and (0, 1) at 0, (1, 0) and (1, 1) at 1. Elements go x, then y.
    for (const float h : {0.0f, 0.0f, 1.0f, 1.0f}) {
        std::uint8_t bytes[4];
        std::memcpy(bytes, &h, 4);
        grid->elements.insert(grid->elements.end(), bytes, bytes + 4);
    }
    const ts2::scene::Heights heights(grid);
    CHECK(std::abs(heights.surface(0, 0.25f, 0.5f) - 0.25f) < 1e-6f && std::abs(heights.surface(0, 0.75f, 0.5f) - 0.75f) < 1e-6f);
    CHECK(heights.surface(0, 0.0f, 0.0f) == 0.0f && heights.surface(0, 1.0f, 1.0f) == 1.0f);
    CHECK(std::abs(heights.surface(0, 0.5f, 1.5f) - 0.5f) < 1e-6f);
}

// Transforms: a quarter turn about z takes +x to +y, then the translation applies.
void sceneTransformsTurnAndMove() {
    using ts2::scene::Transform;
    float v[3] = {1, 0, 0};
    Transform::at(10, 20, 3, ts2::scene::kPi / 2).apply(v, true);
    CHECK(std::abs(v[0] - 10) < 1e-5f && std::abs(v[1] - 21) < 1e-5f && std::abs(v[2] - 3) < 1e-5f);
    float d[3] = {1, 0, 0};
    Transform::at(10, 20, 3, ts2::scene::kPi / 2).apply(d, false);
    CHECK(std::abs(d[0]) < 1e-5f && std::abs(d[1] - 1) < 1e-5f);
    // A rotation read back gives the quaternion it was made from, or its negative (the same turn),
    // whichever of its terms is largest, as a carried baby's tilted place needs.
    for (const std::array<float, 4> q : {std::array<float, 4>{0, 0, 0.707107f, 0.707107f}, std::array<float, 4>{-0.706336f, 0.420387f, -0.320927f, 0.4705f},
                                         std::array<float, 4>{1, 0, 0, 0}, std::array<float, 4>{0, 1, 0, 0}, std::array<float, 4>{0, 0, 1, -4.37114e-08f}}) {
        const auto back = Transform::of({1, 2, 3}, q).rotation();
        const float dot = back[0] * q[0] + back[1] * q[1] + back[2] * q[2] + back[3] * q[3];
        CHECK(std::abs(std::abs(dot) - 1.0f) < 1e-4f);
    }
}

// A quad is wound to face the way it's asked to, whatever order its corners come in.
void sceneQuadsFaceTheirNormal() {
    ts2::scene::Primitive p;
    ts2::scene::addQuad(p, {{{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}}}, {0, 0, -1}, {});
    CHECK(p.indices.size() == 6 && p.positions.size() == 18);
    auto at = [&](std::size_t i, std::size_t k) { return p.positions[i * 3 + k]; };
    const float ux = at(1, 0) - at(0, 0), uy = at(1, 1) - at(0, 1), vx = at(2, 0) - at(0, 0), vy = at(2, 1) - at(0, 1);
    CHECK(ux * vy - uy * vx < 0);  // the first triangle's normal points down
}

// A hipped roof over a 2 x 4 rectangle: four sloped faces meeting at a ridge along the long side,
// eaves out by the overhang and the ridge as high as the slope allows.
void sceneHipRoofRisesToItsRidge() {
    ts2::roofs::Roof roof;
    roof.x0 = 0;
    roof.y0 = 0;
    roof.x1 = 2;
    roof.y1 = 4;
    roof.type = 5;
    ts2::scene::Surfaces surfaces;
    ts2::scene::RoofLook look;
    look.top = 0;
    ts2::scene::addRoof(surfaces, roof, 3.0f, 1.0f, look);
    const auto& top = surfaces[0];
    float lowest = 1e9f, highest = -1e9f, minX = 1e9f;
    for (std::size_t i = 0; i < top.positions.size(); i += 3) {
        minX = std::min(minX, top.positions[i]);
        lowest = std::min(lowest, top.positions[i + 2]);
        highest = std::max(highest, top.positions[i + 2]);
    }
    // Grown by half a tile each way: 3 wide, so the ridge is 1.5 above the eaves.
    CHECK(std::abs(minX + 0.5f) < 1e-4f && std::abs(lowest - 3.0f) < 1e-4f && std::abs(highest - 4.5f) < 1e-4f);
    CHECK(top.indices.size() % 3 == 0 && !top.indices.empty());
}

// Greenhouse roofs as the game places their pieces: lot 19 of G001 (14 tiles across a ridge along y,
// eaves at 6) and a roof one tile wide.
void sceneGreenhouseRoofPiecesMatchTheGame() {
    constexpr float kHalfPi = 1.5707963f;
    auto find = [](const std::vector<ts2::scene::GreenhousePiece>& pieces, float x, float y, float z) {
        for (const auto& p : pieces) {
            if (std::abs(p.x - x) < 1e-4f && std::abs(p.y - y) < 1e-4f && std::abs(p.z - z) < 1e-4f) {
                return &p;
            }
        }
        return static_cast<const ts2::scene::GreenhousePiece*>(nullptr);
    };
    ts2::roofs::Roof wide;
    wide.x0 = 8;
    wide.y0 = 22;
    wide.x1 = 22;
    wide.y1 = 6;
    wide.type = ts2::scene::kGreenhouseRoof;
    wide.extra = 25;
    const auto pieces = ts2::scene::greenhousePieces(wide, 6);
    const auto* near = find(pieces, 8.5f, 10.5f, 6);
    const auto* spine = find(pieces, 14.5f, 10.5f, 12);
    const auto* far = find(pieces, 15.5f, 10.5f, 12);
    const auto* farSide = find(pieces, 16.5f, 10.5f, 11);
    CHECK(near && near->model == "greenhouseRoofRepeatWhite" && std::abs(near->angle + kHalfPi) < 1e-4f);
    CHECK(spine && spine->model == "greenhouseRoofSpineEvenWhite" && std::abs(spine->angle + kHalfPi) < 1e-4f);
    CHECK(far && far->model == "greenhouseRoofSpineEvenWhite" && std::abs(far->angle - kHalfPi) < 1e-4f);
    CHECK(farSide && farSide->model == "greenhouseRoofRepeatWhite" && std::abs(farSide->angle - kHalfPi) < 1e-4f);
    // The near end's caps, one tile before the rectangle.
    const auto* capM = find(pieces, 8.5f, 5.5f, 6);
    const auto* spineCapM = find(pieces, 14.5f, 5.5f, 12);
    const auto* spineCap = find(pieces, 15.5f, 5.5f, 12);
    CHECK(capM && capM->model == "greenhouseRoofRepeatCapMWhite");
    CHECK(spineCapM && spineCapM->model == "greenhouseRoofSpineEvenCapMWhite");
    CHECK(spineCap && spineCap->model == "greenhouseRoofSpineEvenCapWhite");

    ts2::roofs::Roof narrow;
    narrow.x0 = 2;
    narrow.y0 = 20;
    narrow.x1 = 3;
    narrow.y1 = 22;
    narrow.type = ts2::scene::kGreenhouseRoof;
    narrow.extra = 25;
    const auto one = ts2::scene::greenhousePieces(narrow, 0);
    CHECK(one.size() == 4);
    const auto* body = find(one, 2.5f, 20.5f, 0);
    const auto* nearCap = find(one, 2.5f, 19.5f, 0);
    const auto* farCap = find(one, 2.5f, 22.5f, 0);
    CHECK(body && body->model == "greenhouseRoofSpineOddWhite" && std::abs(body->angle + kHalfPi) < 1e-4f);
    CHECK(nearCap && nearCap->model == "greenhouseRoofOddCapWhite" && std::abs(nearCap->angle - kHalfPi) < 1e-4f);
    CHECK(farCap && farCap->model == "greenhouseRoofOddCapWhite" && std::abs(farCap->angle - 3 * kHalfPi) < 1e-4f);
}

// How Auto Roof cuts up the tiles it covers, and what it builds on each piece.
void autoRoofsFollowTheGame() {
    using namespace ts2::scene;
    const auto tilesOf = [](const std::vector<std::string>& rows) {
        std::vector<OpenTile> tiles;
        for (std::size_t y = 0; y < rows.size(); ++y) {
            for (std::size_t x = 0; x < rows[y].size(); ++x) {
                if (rows[y][x] == '#') {
                    tiles.push_back({static_cast<std::int32_t>(x), static_cast<std::int32_t>(y), 0xF});
                }
            }
        }
        return tiles;
    };
    using Rects = std::vector<TileRect>;
    CHECK(autoRoofRects({}).empty());
    CHECK((autoRoofRects(tilesOf({"###", "###"})) == Rects{{0, 0, 3, 2}}));
    // An L keeps both its wings, which overlap at the corner.
    CHECK((autoRoofRects(tilesOf({"##..", "##..", "####", "####"})) == Rects{{0, 0, 2, 4}, {0, 2, 4, 4}}));
    // A cross of two long arms keeps both, as each covers tiles of its own.
    CHECK((autoRoofRects(tilesOf({"..#..", "..#..", "#####", "..#..", "..#.."})) == Rects{{0, 2, 5, 3}, {2, 0, 3, 5}}));
    // A long strip is left out when the shorter pieces cover it.
    CHECK((autoRoofRects(tilesOf({"###...", "######", "...###"})) == Rects{{0, 0, 3, 2}, {3, 1, 6, 3}}));
    // A row between two wings starts a piece that goes under both.
    CHECK((autoRoofRects(tilesOf({"#.#", "###"})) == Rects{{0, 0, 1, 2}, {0, 1, 3, 2}, {2, 0, 3, 2}}));
    const TileRect wide{0, 0, 5, 3}, deep{0, 0, 3, 5}, square{0, 0, 4, 4};
    CHECK(autoRoofType(AutoRoof::Hipped, deep) == 5u && autoRoofType(AutoRoof::ShortGabled, wide) == 4u);
    CHECK(autoRoofType(AutoRoof::ShortHippedMix, wide) == 5u && autoRoofType(AutoRoof::ShortHippedMix, square) == 5u);
    CHECK(autoRoofType(AutoRoof::ShortHippedMix, deep) == 4u && autoRoofType(AutoRoof::TallShortMix, deep) == 4u);
    CHECK(autoRoofType(AutoRoof::TallShortMix, wide) == 3u && autoRoofType(AutoRoof::Floor, wide) == 0u);
    CHECK(roofStyleOf(3) == 2u && roofStyleOf(4) == 3u && roofStyleOf(5) == 4u);
    ts2::roofs::Roof roof;
    roof.x0 = 8;
    roof.y0 = 2;
    roof.x1 = 3;
    roof.y1 = 5.5f;
    CHECK(roofCost(roof, 10) == 170 && roofCost(roof, 0) == 0);
}

void imposterPanelsSkipWallsWithoutLength() {
    using namespace ts2::scene;
    ts2::content::Lot lot;
    auto& graph = lot.wallLayers[ts2::content::kWallGraphInstance];
    graph.points = {{1, 5, 5, 0}, {2, 5, 5, 0}, {3, 6, 5, 0}};
    graph.walls = {{1, 1, 0, 3, 0}, {2, 1, 0, 2, 0}};
    const ts2::content::PagodaTuning pagodas;
    const RoofHeights roofs(lot, pagodas);
    const ImposterWallStyles styles = [](std::uint32_t) { return std::optional<ImposterWallStyle>(ImposterWallStyle{}); };
    const auto panels = imposterPanels(lot, roofs, styles);
    CHECK(panels.size() == 2 && panels[0].from == panels[1].to && panels[0].to == panels[1].from);
}

// What the Roof tool builds: the saved type, the edges that need attic walls and the roofs at a point.
void roofPlansFollowTheGame() {
    using namespace ts2::scene;
    CHECK(roofTypeFor(3, 4, 4) == 4u && roofTypeFor(26, 4, 4) == 16u);
    CHECK(roofTypeFor(5, 7, -7) == 6u && roofTypeFor(5, 7, 6) == 5u);  // too narrow for a flat top
    CHECK(!roofTypeFor(6, 4, 4) && !roofTypeFor(32, 4, 4) && !roofTypeFor(99, 4, 4));
    CHECK(roofStyleOf(6) == 5u && roofStyleOf(15) == 23u);
    CHECK(dormerWidth(5) == 0 && dormerWidth(6) == 1 && dormerWidth(8) == 3 && dormerWidth(9) == 1 && dormerWidth(11) == 3 && dormerWidth(12) == 0);
    CHECK(!dormerRoof(4, 10, 20, 1, 0));
    const auto box = [](std::uint32_t style, int turn) {
        const auto roof = dormerRoof(style, 10, 20, 1, turn).value();
        return std::array<float, 4>{roof.x0, roof.y0, roof.x1, roof.y1};
    };
    CHECK((box(6, 0) == std::array<float, 4>{10, 20, 11, 23} && box(6, 1) == std::array<float, 4>{7, 20, 10, 21}));
    CHECK((box(11, 2) == std::array<float, 4>{10, 15, 13, 20} && box(11, 3) == std::array<float, 4>{10, 20, 15, 23}));
    const auto dormer = dormerRoof(10, 10, 20, 1, 0).value();
    CHECK(dormer.type == 5 && dormer.extra == 10 && dormer.level0 == 2 && dormer.level1 == 2 && dormerRoof(8, 0, 0, 0, 0)->type == 4);
    const auto sides = dormerSides(dormer);
    CHECK(sides.size() == 12 && sides.front().level == 1);
    CHECK(sides.front().ax == 10 && sides.front().by == 21 && sides.back().ax == 11 && sides.back().ay == 24 && sides.back().bx == 12);
    // The angle tool's limits: steep for a shed roof at 60 degrees and a gable at 53, and a mansard is fixed.
    using ts2::scene::roofAngleRefusal;
    CHECK(!roofAngleRefusal(1, 59) && roofAngleRefusal(1, 60)->limit == 59);
    CHECK(!roofAngleRefusal(4, 52) && roofAngleRefusal(4, 53)->line == 5u);
    CHECK(!roofAngleRefusal(20, 26) && roofAngleRefusal(20, 25)->line == 4u);
    CHECK(roofAngleRefusal(6, 45)->line == 3u && !roofAngleRefusal(5, 75));
    CHECK(std::abs(ts2::scene::slopeForAngle(5, 45) - 0.5f) < 1e-5f);
    CHECK(std::abs(ts2::scene::slopeForAngle(9, 45) - 1.0f) < 1e-5f);

    ts2::content::Lot lot;
    const ts2::content::PagodaTuning pagodas;
    const auto roof = [](std::uint32_t id, std::uint32_t type, float x0, float y0, float x1, float y1) {
        ts2::roofs::Roof r;
        r.id = id;
        r.type = type;
        r.x0 = x0;
        r.y0 = y0;
        r.x1 = x1;
        r.y1 = y1;
        r.level0 = r.level1 = 1;
        r.slope = 0.5f;
        return r;
    };
    // A hip, with a low gable running from outside it into its slope.
    lot.roofs = {roof(1, 5, 0, 0, 10, 10), roof(2, 4, -4, 4, 3, 6)};
    const RoofHeights roofs(lot, pagodas);
    const auto* hip = roofs.find(1);
    const auto* gable = roofs.find(2);
    CHECK(hip != nullptr && gable != nullptr && roofs.find(3) == nullptr);
    CHECK(roofEnds(*hip).empty() && gable->grid && gable->grid->ridgeAlongX);
    CHECK(roofEnds(*gable).size() == 4);
    // The end under the hip's slope needs no wall, the outer one does.
    const auto open = openRoofEnds(*gable, roofs);
    CHECK(open.size() == 2 && open[0].ax == -4 && open[0].bx == -4 && open[0].level == 1);
    // A single slope is closed on its two sides and its high side.
    const auto slope = roofs.shape(roof(4, 1, 20, 20, 23, 24));
    CHECK(slope && slope->grid && roofEnds(*slope).size() == (slope->grid->high <= 1 ? 10u : 11u));

    CHECK(roofs.covers(5, 5, 1) && !roofs.covers(5, 5, 0) && !roofs.covers(30, 30, 1));
    const float top = roofs.highest(5, 5, 1);
    CHECK(top > 4 && roofs.highest(30, 30, 1) == 0);
    CHECK(roofs.at(5, 5, 1, top) == std::vector<std::uint32_t>{1} && roofs.at(5, 5, 1, top + 1).empty());
    // Diagonal roofs stand on a diamond, here three tiles by one along the diagonals: a gable is closed
    // at the ends of its ridge, a hip nowhere, a single slope on three sides and a hipped shed on its high one.
    const auto ends = [&](std::uint32_t type) { return roofEnds(*roofs.shape(roof(9, type, 40, 40, 44, 42))); };
    const auto has = [](const std::vector<ts2::content::WallSegment>& in, float ax, float ay, float bx, float by) {
        return std::ranges::any_of(in, [&](const auto& s) { return s.ax == ax && s.ay == ay && s.bx == bx && s.by == by && s.level == 1; });
    };
    CHECK(ends(10).size() == 2 && has(ends(10), 40, 40, 41, 39) && has(ends(10), 43, 43, 44, 42));
    CHECK(ends(11).size() == 6 && has(ends(11), 41, 39, 42, 40) && has(ends(11), 40, 40, 41, 41));
    CHECK(ends(12).empty() && ends(13).size() == 5 && ends(14).size() == 3 && ends(20).size() == 2);
    const auto diamond = *roofs.shape(roof(9, 12, 40, 40, 44, 42));
    CHECK(diamond.inGrid(42, 41) && diamond.inGrid(39, 40) && !diamond.inGrid(40, 43));
    CHECK(diamond.overTile(41, 40) && !diamond.overTile(39, 40));
    CHECK(diamond.heightFrom(42, 41, 1) > diamond.heightFrom(40, 40, 1) && diamond.heightFrom(60, 60, 1) < 0);
    CHECK(roofTypeFor(18, 4, 4) == 10u && roofTypeFor(31, 4, 4) == 21u && roofStyleOf(14) == 22u);
    // Round roofs: a cone and a dome rise from half the diagonal round their middle, a spire from an
    // octagon a tile wider each way. All three answer for the rectangle round them.
    const auto round = [&](std::uint32_t type) { return *roofs.shape(roof(9, type, 30, 30, 33, 33)); };
    const float far = 2 * std::sqrt(2.0f);
    const auto rises = [&](std::uint32_t type, float x, float y, float by) {
        return std::abs(round(type).heightFrom(x, y, 1) - round(type).round->base - by) < 1e-4f;
    };
    CHECK(rises(7, 31.5f, 31.5f, far * 0.5f) && rises(7, 32.5f, 31.5f, (far - 1) * 0.5f));
    CHECK(rises(8, 31.5f, 31.5f, far) && rises(8, 33.5f, 31.5f, 2));
    CHECK(rises(9, 31.5f, 31.5f, 3 * std::sqrt(2.0f) * 0.5f) && rises(9, 28.6f, 28.6f, 0));
    CHECK(round(7).inGrid(33.5f, 29.5f) && !round(7).inGrid(33.6f, 30) && round(9).inGrid(34.4f, 31));
    CHECK(round(7).heightFrom(33.4f, 31, 0) < -1 && roofEnds(round(8)).empty() && roofTypeFor(16, 3, 3) == 9u && roofStyleOf(7) == 12u);
    // A greenhouse roof is a gable without eaves at 45 degrees, its ends glass. A square one's ridge
    // runs along y.
    const auto glass = [&](float x0, float y0, float x1, float y1, int level) {
        auto r = roof(10, kGreenhouseRoof, x0, y0, x1, y1);
        r.slope = 1;
        r.level0 = r.level1 = level;
        return r;
    };
    const auto above = [&](const ts2::roofs::Roof& r, float x, float y) {
        const auto s = *roofs.shape(r);
        return s.heightFrom(x, y, r.level0) - roofs.shape(roof(11, 8, 30, 30, 31, 31))->round->base;
    };
    CHECK(std::abs(above(glass(30, 30, 34, 34, 1), 32, 31) - 2.6f) < 1e-4f && std::abs(above(glass(30, 30, 34, 34, 1), 30, 32) - 0.6f) < 1e-4f);
    CHECK(std::abs(above(glass(30, 30, 36, 34, 1), 31, 32) - 2.6f) < 1e-4f && roofEnds(*roofs.shape(glass(30, 30, 36, 34, 1))).empty());
    // It may not overlap another roof, from the storey below to two above, nor another roof it. Edge to
    // edge is fine, but not against a diagonal one's side.
    const auto clash = [&](const ts2::roofs::Roof& made, const ts2::roofs::Roof& there) {
        return overlapsGreenhouse(made, *roofs.shape(made), {*roofs.shape(there)});
    };
    CHECK(clash(glass(30, 30, 34, 34, 1), roof(12, 4, 33, 33, 36, 36)) && !clash(glass(30, 30, 34, 34, 1), roof(12, 4, 34, 30, 38, 34)));
    CHECK(clash(glass(30, 30, 34, 34, 0), roof(12, 4, 33, 33, 36, 36)) && !clash(glass(30, 30, 34, 34, 3), roof(12, 4, 33, 33, 36, 36)));
    CHECK(clash(roof(12, 5, 33, 33, 36, 36), glass(30, 30, 34, 34, 1)) && !clash(roof(12, 5, 33, 33, 36, 36), glass(30, 30, 34, 34, 2)));
    CHECK(!clash(roof(12, 5, 33, 33, 36, 36), roof(13, 4, 30, 30, 34, 34)));
    // A spire's corner strips stand clear of the shingles under them.
    ts2::scene::RoofLook look;
    look.top = 0;
    look.atlas = 1;
    ts2::scene::Surfaces spire;
    CHECK(ts2::scene::addRoundRoof(spire, roof(9, 9, 30, 30, 33, 33), 0, look, 64, 64));
    const auto corner = [](const ts2::scene::Primitive& p, std::size_t i) {
        return std::array<float, 3>{p.positions[i * 3], p.positions[i * 3 + 1], p.positions[i * 3 + 2]};
    };
    const auto& shingles = spire.at(0);
    const auto& strips = spire.at(1);
    int clear = 0, hidden = 0;
    for (std::size_t s = 0; s + 2 < strips.positions.size() / 3; s += 3) {
        const auto a = corner(strips, s), b = corner(strips, s + 1), c = corner(strips, s + 2);
        const float x = (a[0] + b[0] + c[0]) / 3, y = (a[1] + b[1] + c[1]) / 3, z = (a[2] + b[2] + c[2]) / 3;
        for (std::size_t t = 0; t + 2 < shingles.positions.size() / 3; t += 3) {
            const auto d = corner(shingles, t), e = corner(shingles, t + 1), f = corner(shingles, t + 2);
            const float whole = (e[0] - d[0]) * (f[1] - d[1]) - (f[0] - d[0]) * (e[1] - d[1]);
            const float u = ((x - d[0]) * (f[1] - d[1]) - (f[0] - d[0]) * (y - d[1])) / whole;
            const float v = ((e[0] - d[0]) * (y - d[1]) - (x - d[0]) * (e[1] - d[1])) / whole;
            if (u >= 0 && v >= 0 && u + v <= 1) {
                (z > d[2] + u * (e[2] - d[2]) + v * (f[2] - d[2]) + 0.002f ? clear : hidden) += 1;
            }
        }
    }
    CHECK(clear > 0 && hidden == 0);
    // A broken file's roof has no shape.
    CHECK(!roofs.shape(roof(5, 4, 0, 0, 1e9f, 4)));
}

// Roofs on two lots: the pieces each roof's top shows, counted by texture cell, are those the game
// shows.
void sceneGridRoofsMatchTheGame() {
    using namespace ts2::scene;
    auto roof = [](float x0, float y0, float x1, float y1, std::int32_t level) {
        ts2::roofs::Roof r;
        r.level0 = r.level1 = level;
        r.x0 = x0;
        r.y0 = y0;
        r.x1 = x1;
        r.y1 = y1;
        r.type = 4;
        return r;
    };
    const auto main = RoofGrid::of(roof(23, 14, 11, 4, 2), 3.75f);
    const auto left = RoofGrid::of(roof(13, 10, 15, 14, 3), 6.75f);
    const auto right = RoofGrid::of(roof(19, 10, 21, 14, 3), 6.75f);
    CHECK(main && left && right);
    CHECK(main->nx == 27 && main->ny == 23 && main->minX == 10.5f && main->minY == 3.5f);
    CHECK(std::abs(main->z(0, 0, 0) - 3.33f) < 1e-4f && std::abs(main->z(1, 0, 0) - 3.83f) < 1e-4f);
    auto pieces = [](const RoofGrid& g, std::vector<const RoofGrid*> others) {
        Surfaces s;
        RoofLook look;
        look.top = 0;
        addRoofGrid(s, g, others, look);
        std::map<int, int> count;
        const auto& p = s[0];
        for (std::size_t t = 0; t + 2 < p.uvs.size() / 2; t += 3) {
            float u = 1, v = 1;
            for (std::size_t k = 0; k < 3; ++k) {
                u = std::min(u, p.uvs[(t + k) * 2]);
                v = std::min(v, p.uvs[(t + k) * 2 + 1]);
            }
            ++count[static_cast<int>(std::lround(v / 0.2f)) * 20 + static_cast<int>(std::lround(u / 0.2f)) * 2];
        }
        return count;
    };
    CHECK((pieces(*main, {&*left, &*right}) == std::map<int, int>{{4, 104}, {20, 32}, {22, 12}, {60, 884}}));
    CHECK((pieces(*right, {&*main, &*left}) == std::map<int, int>{{4, 28}, {20, 8}, {22, 4}, {26, 4}, {42, 2}, {60, 44}}));

    // The Dreamers' house (Pleasantview): a hipped roof over two hipped sheds that meet each other.
    auto ofType = [&](float x0, float y0, float x1, float y1, std::int32_t level, std::uint32_t type) {
        auto r = roof(x0, y0, x1, y1, level);
        r.type = type;
        return r;
    };
    const auto hip = RoofGrid::of(ofType(23, 18, 16, 5, 3, 5), 6.75f);
    const auto shed1 = RoofGrid::of(ofType(25, 5, 23, 15, 2, 2), 3.75f);
    const auto shed2 = RoofGrid::of(ofType(26, 8, 23, 12, 2, 2), 3.75f);
    CHECK(hip && shed1 && shed2);
    CHECK(hip->nx == 17 && hip->ny == 29 && hip->minX == 15.5f && hip->minY == 4.5f);
    CHECK(shed1->nx == 6 && shed1->ny == 23 && shed1->minX == 23 && shed1->minY == 4.5f);
    CHECK(shed2->nx == 8 && shed2->ny == 11 && shed2->minX == 23 && shed2->minY == 7.5f);
    CHECK((pieces(*hip, {&*shed1, &*shed2}) == std::map<int, int>{{0, 32}, {2, 112}, {4, 40}, {60, 672}, {66, 8}, {82, 32}}));
    CHECK((pieces(*shed1, {&*hip, &*shed2}) ==
           std::map<int, int>{{0, 10}, {2, 32}, {4, 12}, {20, 16}, {22, 8}, {26, 4}, {42, 2}, {60, 72}, {66, 4}, {82, 10}}));
    CHECK((pieces(*shed2, {&*hip, &*shed1}) ==
           std::map<int, int>{{0, 10}, {2, 16}, {4, 2}, {22, 8}, {60, 24}, {62, 16}, {64, 4}, {82, 10}}));

    // One roof of each kind on the ground (Cape Cod, rebuilt): a single slope, a gable across its
    // length, and a flat-topped hip meeting a small hip.
    const auto slope = RoofGrid::of(ofType(10, 1, 8, 3, 0, 1), 0);
    const auto across = RoofGrid::of(ofType(10, 5, 8, 7, 0, 3), 0);
    const auto flat = RoofGrid::of(ofType(10, 19, 1, 12, 0, 6), 0);
    const auto small = RoofGrid::of(ofType(9, 9, 7, 11, 0, 5), 0);
    CHECK(slope && across && flat && small);
    CHECK(slope->nx == 7 && slope->ny == 6 && slope->high == 3 && std::abs(slope->z(0, 0, 0) + 0.38f) < 1e-4f);
    CHECK(!across->ridgeAlongX && flat->cap == 7 && flat->peak == 7);
    CHECK((pieces(*slope, {}) == std::map<int, int>{{4, 12}, {60, 48}}));
    CHECK((pieces(*across, {}) == std::map<int, int>{{4, 24}, {60, 48}}));
    CHECK((pieces(*flat, {&*small}) ==
           std::map<int, int>{{0, 28}, {2, 94}, {4, 16}, {20, 2}, {46, 12}, {60, 418}, {62, 2}, {66, 16}, {82, 28}}));
    CHECK((pieces(*small, {&*flat}) == std::map<int, int>{{0, 10}, {2, 28}, {8, 2}, {24, 4}, {44, 2}, {46, 4}, {60, 12}, {82, 10}}));

    // A cone, a dome and an octagonal spire beside it: triangles per part (top, underside, edge
    // board bands) and how high each rises, as in the game.
    auto round = [&](ts2::roofs::Roof r, float slope) {
        r.slope = slope;
        Surfaces s;
        RoofLook look;
        look.top = look.atlas = 0;
        look.under = 1;
        look.edges = 2;
        look.trim = 3;
        CHECK(addRoundRoof(s, r, 0, look, 40, 40));
        std::vector<std::size_t> count;
        float top = -1e9f;
        for (int m = 0; m < 4; ++m) {
            count.push_back(s[m].indices.size() / 3);
            for (std::size_t i = 2; i < s[m].positions.size(); i += 3) {
                top = std::max(top, s[m].positions[i]);
            }
        }
        return std::pair{count, top};
    };
    const auto [cone, coneTop] = round(ofType(6, 11, 3, 9, 0, 7), 1);
    const auto [dome, domeTop] = round(ofType(25, 19, 24, 18, 0, 8), 0.5f);
    const auto [spire, spireTop] = round(ofType(28, 16, 29, 17, 0, 9), 1);
    CHECK((cone == std::vector<std::size_t>{1248, 48, 96, 96}) && std::abs(coneTop - 2.08f) < 1e-4f);
    CHECK((dome == std::vector<std::size_t>{768, 48, 96, 96}) && std::abs(domeTop - (std::sqrt(2.0f) - 0.42f)) < 1e-4f);
    CHECK((spire == std::vector<std::size_t>{528, 8, 32, 32}) && std::abs(spireTop - (2 * std::sqrt(2.0f) - 0.42f)) < 1e-4f);

    // A broken file's roof that would need millions of rings is left out.
    auto steep = ofType(0, 0, 200, 200, 0, 7);
    steep.slope = 200;
    Surfaces none;
    CHECK(addRoundRoof(none, steep, 0, RoofLook{}, 256, 256) && none.empty());
}

// A corner counts as on a stage when any tile quarter that reaches it is on one, and no other quarter does.
void cornersOnAStageAreThoseItsQuartersReach() {
    using namespace ts2;
    array3d::Array3D regions;
    regions.width = regions.height = 6;
    regions.levels = 1;
    regions.elementSize = 16;
    regions.elements.resize(6 * 6 * 16);
    const auto set = [&](std::size_t quarter, std::int32_t region) {
        std::memcpy(regions.at(0, 2, 3).data() + quarter * sizeof region, &region, sizeof region);
    };
    // Each quarter of tile (2, 3) reaches the two corners at its outer edge: -x, +y, +x, then -y.
    using Corners = std::set<std::pair<int, int>>;
    const std::array<Corners, 4> reached{Corners{{2, 3}, {2, 4}}, Corners{{2, 4}, {3, 4}}, Corners{{3, 3}, {3, 4}}, Corners{{2, 3}, {3, 3}}};
    for (std::size_t q = 0; q < 4; ++q) {
        set(q, 4);
        Corners found;
        for (int x = -1; x <= 7; ++x) {
            for (int y = -1; y <= 7; ++y) {
                if (scene::cornerOnStage(regions, 0, static_cast<float>(x), static_cast<float>(y))) {
                    found.insert({x, y});
                }
            }
        }
        CHECK(found == reached[q]);
        set(q, 3);  // another kind of platform
        CHECK(!scene::cornerOnStage(regions, 0, 2, 3) && !scene::cornerOnStage(regions, 0, 3, 4));
    }
    set(0, 4);
    // A half wall with both ends at that quarter casts its shadow from the stage up. A fence doesn't,
    // and neither does a half wall that leaves the stage.
    constexpr std::uint32_t kFence = 7, kHalfWall = 8;
    content::Lot lot;
    auto& floors = lot.grids[content::kFloorGridInstance];
    floors.width = floors.height = 6;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.resize(6 * 6 * 8);
    lot.grids[content::kPlatformRegionGridInstance] = regions;
    lot.roomGraph.emplace();
    lot.roomGraph->width = lot.roomGraph->height = 6;
    lot.roomGraph->points = {{1, 2, 3, 0}, {2, 2, 4, 0}, {3, 2, 5, 0}};
    lot.roomGraph->walls = {{1, 1, 0, 2, 0}, {2, 2, 0, 3, 0}};
    const auto heightsOf = [&](std::uint32_t covering) {
        lot.wallCoverings = {{1, covering}, {2, covering}};
        std::vector<float> heights;
        for (const auto& w : scene::lotshadow::fromLot(lot, [](std::uint32_t) { return std::optional(1.0f); }, {},
                                                       [](std::uint32_t style) { return style == kHalfWall; }).walls) {
            heights.push_back(w.fenceHeight);
        }
        return heights;
    };
    CHECK(heightsOf(kHalfWall) == std::vector<float>({1.75f, 1.0f}));
    CHECK(heightsOf(kFence) == std::vector<float>({1.0f, 1.0f}));
    CHECK(!scene::cornerOnStage(regions, 1, 2, 3) && !scene::cornerOnStage(regions, -1, 2, 3));
    CHECK(!scene::cornerOnStage(regions, 0, std::nanf(""), 3) && !scene::cornerOnStage(regions, 0, 1e30f, 3));
}

// Where a wall meets a straight run (a T join), the hub has an upright face across each wall's end,
// facing along that wall, its full height. It closes the gap a cut wall leaves in the run.
void wallHubsCloseTheEndsOfCutWalls() {
    using namespace ts2::scene;
    std::vector<ThickWall> walls(3);
    walls[0].q = {0, 0, 1, 0, 0, 3, 0, 3};
    walls[0].points = {1, 2};
    walls[1].q = {1, 0, 2, 0, 0, 3, 0, 3};
    walls[1].points = {2, 3};
    walls[2].q = {1, 0, 1, 1, 0, 3, 0, 3};
    walls[2].points = {2, 4};
    const auto hubs = joinWalls(walls);
    CHECK(hubs.size() == 1);
    if (hubs.size() != 1) {
        return;
    }
    const auto faces = hubEndFaces(hubs[0]);
    CHECK(faces.size() == 3);
    const float h = kWallThickness / 2;
    for (std::size_t k = 0; k < faces.size() && k < hubs[0].walls.size(); ++k) {
        const auto& f = faces[k];
        const auto& q = walls[hubs[0].walls[k]].q;
        // Along the wall, away from the hub.
        const float ax = q.x0 == 1 && q.y0 == 0 ? q.x1 - q.x0 : q.x0 - q.x1;
        const float ay = q.x0 == 1 && q.y0 == 0 ? q.y1 - q.y0 : q.y0 - q.y1;
        const float ex = f[1][0] - f[0][0], ey = f[1][1] - f[0][1];
        CHECK(std::fabs(ey * ax - ex * ay - 2 * h) < 1e-4f);  // facing along the wall, the wall's thickness wide
        CHECK(f[0][2] == 0 && f[1][2] == 0 && f[2][2] == 3 && f[3][2] == 3);
    }
}

// Walls of different sorts keep their own ends at a shared corner, and each sort has its own hubs.
void wallsJoinOnlyTheirOwnSort() {
    using namespace ts2::scene;
    constexpr float h = kWallThickness / 2;
    const auto wall = [](float x0, float y0, float x1, float y1, std::int32_t from, std::int32_t to) {
        ThickWall w;
        w.q = {x0, y0, x1, y1, 0, 3, 0, 3};
        w.points = {from, to};
        return w;
    };
    const auto at = [](const std::array<float, 2>& p, float x, float y) { return std::fabs(p[0] - x) < 1e-5f && std::fabs(p[1] - y) < 1e-5f; };
    // Two walls at a right angle at (1, 0), the second of them of another sort.
    const auto corner = [&](const std::function<void(ThickWall&)>& change) {
        std::vector<ThickWall> walls{wall(0, 0, 1, 0, 1, 2), wall(1, 0, 1, 1, 2, 3)};
        change(walls[1]);
        CHECK(joinWalls(walls).empty());
        return walls;
    };
    const auto mitred = corner([](ThickWall&) {});
    CHECK(mitred[0].joined[1] && mitred[1].joined[0] && at(mitred[0].leftB, 1 + h, -h) && at(mitred[0].rightB, 1 - h, h));
    for (const auto& change : std::vector<std::function<void(ThickWall&)>>{
             [](ThickWall& w) { w.halfWall = true; }, [](ThickWall& w) { w.halfWall = w.onStage = true; },
             [](ThickWall& w) { w.toRoof = true; }, [](ThickWall& w) { w.stageSide = true; }}) {
        const auto square = corner(change);
        CHECK(!square[0].joined[1] && !square[1].joined[0]);
        CHECK(at(square[0].leftB, 1, -h) && at(square[0].rightB, 1, h));
        CHECK(at(square[1].leftA, 1 + h, 0) && at(square[1].rightA, 1 - h, 0));
    }
    // Three half walls make a hub of their own beside a full wall at the same corner. With one of them on a
    // stage, two are left to join.
    std::vector<ThickWall> walls{wall(0, 0, 1, 0, 1, 2), wall(1, 0, 2, 0, 2, 3), wall(1, 0, 1, 1, 2, 4), wall(1, -1, 1, 0, 5, 2)};
    for (std::size_t i = 0; i < 3; ++i) {
        walls[i].halfWall = true;
    }
    const auto hubs = joinWalls(walls);
    CHECK(hubs.size() == 1 && hubs.front().walls.size() == 3 && !walls[3].joined[1]);
    walls[2].onStage = true;
    for (auto& w : walls) {
        w.joined = {};
    }
    CHECK(joinWalls(walls).empty() && walls[0].joined[1] && walls[1].joined[0] && !walls[2].joined[0]);
}

// Cutaway cuts a wall on the storey looked at between two rooms, and one with a room on one side when
// the camera is on its outdoor side, as the game does. Walls down cuts every wall that may be cut.
void sceneCutawayCutsWallsInFrontOfRooms() {
    using namespace ts2::scene;
    WallInfo outer;  // along +x, and its left side, toward -y, is the room
    outer.x1 = 1;
    outer.level = 1;
    outer.roomLeft = true;
    View view;
    view.walls = WallView::Cutaway;
    view.level = 1;
    view.facing = {0, -1};  // looking from outside toward the room
    CHECK(cutDown(outer, view));
    view.facing = {0, 1};  // from inside toward the outdoors: the back wall stays up
    CHECK(!cutDown(outer, view));
    view.facing = {1, 0};  // edge-on
    CHECK(!cutDown(outer, view));
    WallInfo inner = outer;
    inner.roomRight = true;
    CHECK(cutDown(inner, view));
    view.facing = {0, 1};  // between two rooms, whichever way the camera looks
    CHECK(cutDown(inner, view));
    // A cutscene's cutaway cuts only the walls of its actors' rooms: the one between them always, and
    // one to another room only from that room's side.
    WallInfo chosen = inner;
    chosen.rooms = {7, 8};
    chosen.regions = {2, 3};
    Scene house;
    house.walls = {chosen};
    View cutscene = view;
    cutscene.rooms = cutawayRooms(house, {7, 0});
    CHECK(cutscene.rooms == std::vector<std::int32_t>{2} && !cutDown(chosen, cutscene));
    cutscene.facing = {0, -1};
    CHECK(cutDown(chosen, cutscene));
    cutscene.rooms = {2, 3};
    cutscene.facing = {0, 1};
    CHECK(cutDown(chosen, cutscene));
    cutscene.rooms = std::vector<std::int32_t>{};
    CHECK(!cutDown(chosen, cutscene));
    WallInfo outside = outer;
    outside.roomLeft = false;
    CHECK(!cutDown(outside, view));
    // The camera's place decides, not the way it looks: from outside (+y), even looking along the wall.
    view.facing = {1, 0};
    view.eye = std::array<float, 2>{-3, 4};
    CHECK(cutDown(outer, view));
    view.eye = std::array<float, 2>{-3, -4};
    CHECK(!cutDown(outer, view));
    view.eye = std::array<float, 2>{-3, 0};  // on the wall's line
    CHECK(!cutDown(outer, view));
    view.eye.reset();
    view.walls = WallView::Down;
    CHECK(cutDown(outer, view));
    view.level = 2;
    CHECK(!cutDown(outer, view));
    view.level = 1;
    outer.cuttable = false;  // a foundation
    CHECK(!cutDown(outer, view));
    view.walls = WallView::Up;
    CHECK(!cutDown(inner, view));
}

// Cutaway lowers the corners of the walls it cuts down, but not one a standing wall reaches: the front
// wall of a room slopes up to its side walls. It also lowers the walls between the camera and the
// selected Sim.
void sceneCutawaySlopesUpToStandingWalls() {
    using namespace ts2::scene;
    Scene scene;
    auto add = [&](std::int16_t x0, std::int16_t y0, std::int16_t x1, std::int16_t y1) {
        WallInfo w;
        w.x0 = x0;
        w.y0 = y0;
        w.x1 = x1;
        w.y1 = y1;
        w.tiles = {x0, y0, x1, y1};
        w.level = 1;
        w.roomLeft = true;  // the left side faces (dy, -dx)
        scene.walls.push_back(w);
    };
    // A room of 3 by 3 tiles from (10, 10), each wall with the room on its left.
    for (std::int16_t i = 0; i < 3; ++i) {
        add(10 + i, 13, 11 + i, 13);      // 0 to 2, the front
    }
    for (std::int16_t i = 0; i < 3; ++i) {
        add(13, 13 - i, 13, 12 - i);      // 3 to 5, the right side
        add(10, 10 + i, 10, 11 + i);      // 6 to 8 between them, the left side
    }
    for (std::int16_t i = 0; i < 3; ++i) {
        add(13 - i, 10, 12 - i, 10);      // 9 to 11, the back
    }
    numberWallCorners(scene.walls);
    CHECK(scene.walls[0].corners[1] == scene.walls[1].corners[0] && scene.walls[2].corners[1] == scene.walls[3].corners[0]);
    View view;
    view.walls = WallView::Cutaway;
    view.level = 1;
    view.eye = std::array<float, 2>{11.5f, 30};  // in front
    auto ends = loweredWallEnds(scene, view);
    CHECK(ends[0] == 2 && ends[1] == 3 && ends[2] == 1);
    CHECK(std::all_of(ends.begin() + 3, ends.end(), [](std::uint8_t e) { return e == 0; }));
    // A window hides with its wall, but a wide one stays while a wall under any part of it stands at an
    // end. The wall a storey up doesn't hold a tall one.
    auto upstairs = scene.walls[1];
    upstairs.level = 2;
    scene.walls.push_back(upstairs);
    for (const auto& walls : {std::vector<int>{1}, std::vector<int>{1, 2}, std::vector<int>{0, 1}, std::vector<int>{1, 12}}) {
        Instance window;
        window.part = Part::Object;
        window.level = 1;
        window.walls = walls;
        scene.instances.push_back(window);
    }
    const auto windows = [&] {
        std::vector<int> up;
        for (const auto shown : visibleInstances(scene, view)) {
            up.push_back(shown != 0);
        }
        return up;
    };
    CHECK((windows() == std::vector<int>{0, 1, 1, 0}));
    view.walls = WallView::Down;
    CHECK((windows() == std::vector<int>{0, 0, 0, 0}));
    view.walls = WallView::Cutaway;
    scene.walls.pop_back();
    scene.instances.clear();
    // The Sim stands behind the room, so the back wall's middle goes too.
    view.sim = SimInView{1, {11.5f, 9.5f, 0}, {11.5f, 30, 3}};
    ends = loweredWallEnds(scene, view);
    CHECK(ends[9] == 2 && ends[10] == 3 && ends[11] == 1);
    // A camera high above is over the walls before the line gets there.
    view.sim->eye = {11.5f, 30, 300};
    CHECK(loweredWallEnds(scene, view)[10] == 0);
    view.sim->eye = {11.5f, 30, 3};
    view.sim->level = 2;
    CHECK(loweredWallEnds(scene, view)[10] == 0);
    view.sim.reset();
    // Two walls meeting at a corner both seen from outside: the corner goes with them.
    view.eye = std::array<float, 2>{30, 30};
    ends = loweredWallEnds(scene, view);
    CHECK(ends[0] == 2 && ends[2] == 3 && ends[3] == 3 && ends[7] == 1);
    // A fence-like wall that lets light through doesn't hold a corner up.
    view.eye = std::array<float, 2>{11.5f, 30};
    for (const std::size_t side : {3u, 8u}) {
        scene.walls[side].blocksLight = false;
    }
    ends = loweredWallEnds(scene, view);
    CHECK(ends[0] == 3 && ends[2] == 3);
    view.walls = WallView::Down;
    ends = loweredWallEnds(scene, view);
    CHECK(std::all_of(ends.begin(), ends.end(), [](std::uint8_t e) { return e == 3; }));
}

// The walls an object hides with, as the game picks them: a wall lamp (flags 0x404, wall placement 0x4)
// with the wall behind it, a wall phone (not treated as a window) and a ceiling lamp (no wall
// placement) with none.
void objectsTreatedAsWindowsHideWithTheirWalls() {
    using ts2::scene::hidesWithWalls;
    using Points = std::vector<std::array<float, 2>>;
    CHECK((hidesWithWalls(0x404, 0x4) == Points{{0, -0.5f}}));
    CHECK(hidesWithWalls(0x4, 0x4).empty());
    CHECK(hidesWithWalls(0x400, 0).empty());
    CHECK((hidesWithWalls(0x400, 0x1 | 0x8) == Points{{0, 0.5f}, {0.5f, 0}}));
    CHECK(hidesWithWalls(0x400, 0x1000 | 0x4).empty());
}

void doorsAndWindowsStandInTheirWallEdges() {
    using ts2::scene::doorwayEdges;
    using Points = std::vector<std::array<float, 2>>;
    CHECK((doorwayEdges(0x1) == Points{{0, 0.5f}}));
    CHECK((doorwayEdges(0x4) == Points{{0, -0.5f}}));
    CHECK((doorwayEdges(0x2 | 0x8) == Points{{0, 0.5f}, {-0.5f, 0}}));
    CHECK((doorwayEdges(0x1 | 0x8) == Points{{0, 0.5f}}));
    CHECK((doorwayEdges(0x30) == Points{{0, 0}}));
    CHECK((doorwayEdges(0x80) == Points{{0, 0}}));
    CHECK(doorwayEdges(0).empty());
    CHECK(doorwayEdges(0x100).empty());
}

// Where an object's floor height is read, from the heights the game saved. The Rutherfords' arch
// windows (wall placement 0xA4, facing +y and +x) stand outside their foundation, where the tile's far
// corners are 2.25 higher, and the game keeps them at the foundation's 0.75. A painting (0x204, facing
// -x) reads the edge behind it too, and a vase with no wall behind reads its own spot.
void objectsAgainstAWallTakeItsFloorHeight() {
    using ts2::scene::floorPoint;
    const auto near = [](std::array<float, 2> p, float x, float y) { return std::fabs(p[0] - x) < 1e-5f && std::fabs(p[1] - y) < 1e-5f; };
    CHECK(near(floorPoint(3.5f, 15.5f, 2, 0xA4), 3.5f, 15));
    CHECK(near(floorPoint(14.5f, 13.5f, 4, 0xA4), 14, 13.5f));
    CHECK(near(floorPoint(12.5f, 9.5f, 0, 0x204), 13, 9.5f));
    CHECK(near(floorPoint(8.5f, 4.5f, 6, 0x4), 8.5f, 5));
    CHECK(near(floorPoint(13.5f, 8.5f, 2, 0), 13.5f, 8.5f));
    // Off the foundation the storey's corners hold 3, on it 0.75: the edge behind gives 0.75.
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = grid->height = 17;
    grid->levels = 2;
    grid->elementSize = 4;
    grid->elements.assign(static_cast<std::size_t>(17 * 17 * 2) * 4, 0);
    for (std::size_t x = 0; x < 17; ++x) {
        for (std::size_t y = 0; y < 17; ++y) {
            const float h = y <= 15 ? 0.75f : 3.0f;
            std::memcpy(&grid->elements[((17 + x) * 17 + y) * 4], &h, 4);
        }
    }
    const ts2::scene::Heights heights(grid);
    const auto [x, y] = floorPoint(3.5f, 15.5f, 2, 0xA4);
    CHECK(std::fabs(heights.blended(1, x, y) - 0.75f) < 1e-5f);
    CHECK(std::fabs(heights.blended(1, 3.5f, 15.5f) - 1.875f) < 1e-5f);
}

// The height an object was saved at wins over its floor's while it stands where it was saved: the
// Rutherfords' wall shelf 529 hangs 0.4 below the floor height, as it does in the game. A record at
// another spot (held by another object, or moved since) gives none.
void objectsKeepTheirSavedHeight() {
    ts2::content::Lot lot;
    ts2::content::LotObject shelf;
    shelf.id = 529;
    shelf.state.header.location = {8.5f, 12.5f};
    lot.savedPositions[529] = {12.5f, 8.5f, 0.35f};
    CHECK(ts2::scene::savedHeight(lot, shelf) == 0.35f);
    lot.savedPositions[529] = {0, 0, 0.35f};
    CHECK(!ts2::scene::savedHeight(lot, shelf));
    lot.savedPositions.clear();
    CHECK(!ts2::scene::savedHeight(lot, shelf));
}

void saleColoursFollowTheBuildToolsPage() {
    using namespace app;
    CHECK(saleStyle(0, 1, false, true) == 0 && saleStyle(0, 2, false, false) == 0);
    CHECK(saleStyle(0, 0, true, false) == 0 && saleStyle(0, 1, true, false) == 0 && saleStyle(0, 2, true, false) == kSoldOutStyle);
    CHECK(saleStyle(0, 0, true, true) == kNotForSaleStyle && saleStyle(0, 1, true, true) == kForSaleStyle && saleStyle(0, 3, true, true) == kSoldOutStyle);
    CHECK(saleStyle(0, 4, true, true) == 0);
    CHECK(saleStyle(kFadingStyle, 2, true, true) == kFadingStyle && saleStyle(kGhostStyle, 0, true, true) == kNotForSaleStyle);
    CHECK(!saleLook(0, false) && !saleLook(kGhostStyle, true));
    const auto sold = saleLook(kSoldOutStyle, false), rug = saleLook(kForSaleStyle, true), kept = saleLook(kNotForSaleStyle, false);
    CHECK(sold && sold->color[3] == 0.3f && sold->whiteAmbient && !sold->solid && !sold->adds);
    CHECK(rug && rug->adds && !rug->solid && kept && !kept->whiteAmbient && kept->solid && kept->color[0] == 0.3f);
}

// What a view shows: nothing above its storey, roofs with walls up once their eaves' storey is looked at, a wall's
// cut version in place of the full one, and a window gone with the wall it sits in.
void sceneViewsShowStoreysWallsAndRoofs() {
    using namespace ts2::scene;
    Scene scene;
    WallInfo wall;
    wall.x1 = 1;
    wall.level = 1;
    wall.roomLeft = wall.roomRight = true;
    scene.walls = {wall};
    auto add = [&](Part part, int level, bool cut = false, std::vector<int> walls = {}) {
        Instance i;
        i.mesh = 0;
        i.part = part;
        i.level = level;
        i.cut = cut;
        i.loweredEnds = cut ? 3 : 0;
        i.walls = std::move(walls);
        scene.instances.push_back(i);
    };
    add(Part::Other, 0);                   // 0 terrain
    add(Part::Object, 0);                  // 1 in the yard
    add(Part::Floor, 2);                   // 2 upstairs
    add(Part::Roof, 2);                    // 3
    add(Part::Wall, 1, false, {0});        // 4 full
    add(Part::Wall, 1, true, {0});         // 5 cut
    add(Part::Object, 1, false, {0});      // 6 a window in it
    scene.groundLevel = 0;
    CHECK(topLevel(scene) == 2 && groundLevel(scene) == 0);
    View view;
    // The roof's eaves rest on storey 3, so the top built storey shows it off and the storey above on.
    view.level = 2;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 1, 0, 1, 0, 1}));
    view.level = 3;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 1, 1, 1, 0, 1}));
    view.level = 1;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 0, 0, 1, 0, 1}));
    view.walls = WallView::Down;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 0, 0, 0, 1, 0}));
    view.buildMode = true;
    CHECK(visibleInstances(scene, view)[6] == 0);
    for (const int type : {8, 9}) {
        scene.instances[6].shadowFacts.type = type;
        CHECK(visibleInstances(scene, view)[6] == 1);
    }
    view.buildMode = false;
    CHECK(visibleInstances(scene, view)[6] == 0);
    scene.instances[6].shadowFacts.type = 0;
    view.level = 2;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 1, 0, 1, 0, 1}));
    // An awning on the storey looked at goes with the walls down or cut away.
    scene.instances[6].walls.clear();
    scene.instances[6].needsWallsUp = true;
    CHECK(visibleInstances(scene, view)[6] == 1);
    view.level = 1;
    CHECK(visibleInstances(scene, view)[6] == 0);
    view.walls = WallView::Up;
    CHECK(visibleInstances(scene, view)[6] == 1);
    // A half wall's rail there goes only with the walls down.
    scene.instances[6].needsWallsUp = false;
    scene.instances[6].goneWithWallsDown = true;
    CHECK(visibleInstances(scene, view)[6] == 1);
    view.walls = WallView::Cutaway;
    CHECK(visibleInstances(scene, view)[6] == 1);
    view.walls = WallView::Down;
    CHECK(visibleInstances(scene, view)[6] == 0);
    view.level = 2;
    CHECK(visibleInstances(scene, view)[6] == 1);
    scene.instances[6].goneWithWallsDown = false;
    view.walls = WallView::Up;

    // An attic wall a storey above the top one (the Smiths' dormer gables) shows with its storey,
    // the one the roof's eaves rest on, as the roof does.
    WallInfo gable;
    gable.level = 3;
    gable.attic = true;
    scene.walls.push_back(gable);
    add(Part::Wall, 3, false, {1});        // 7
    CHECK(topLevel(scene) == 2);
    view.walls = WallView::Up;
    CHECK(visibleInstances(scene, view)[7] == 0 && visibleInstances(scene, view)[3] == 0);
    view.level = 3;
    CHECK(visibleInstances(scene, view)[7] == 1 && visibleInstances(scene, view)[3] == 1);
    // An imposter or a house next door shows every storey, the attic and its roofs too.
    view.level = everyLevel(scene);
    CHECK(view.level == 4 && visibleInstances(scene, view)[7] == 1 && visibleInstances(scene, view)[3] == 1);

    // A porch roof over the ground floor stays on while the floors above are looked at with the walls
    // up, not in cutaway.
    add(Part::Roof, 1);                    // 8
    view.roofs = true;
    CHECK(visibleInstances(scene, view)[8] == 1 && visibleInstances(scene, view)[3] == 1);
    view.walls = WallView::Cutaway;
    CHECK(visibleInstances(scene, view)[8] == 0 && visibleInstances(scene, view)[3] == 0);
    view.walls = WallView::Up;
    view.level = 1;
    CHECK(visibleInstances(scene, view)[8] == 0);

    // A model a script has hidden stays off in every view, and comes back when the script clears it.
    CHECK(visibleInstances(scene, view)[1] == 1);
    scene.instances[1].hidden = true;
    CHECK(visibleInstances(scene, view)[1] == 0);
    view.level = 2;
    view.walls = WallView::Down;
    CHECK(visibleInstances(scene, view)[1] == 0);
    scene.instances[1].hidden = false;
    CHECK(visibleInstances(scene, view)[1] == 1);
}

// Floors' undersides, as the game shows the Curious brothers' rooftop platforms (floor 5.625, from
// the deck one storey down): with Toggle Ceiling on, seen from a camera 4.25 high but not from 5.77
// or 16.96, and never with the toggle off. The edges above walls show only with the toggle on.
void floorUndersidesShowFromBelowWithToggleCeiling() {
    using namespace ts2::scene;
    Scene scene;
    auto add = [&](Underside underside, int level) {
        Instance i;
        i.mesh = 0;
        i.part = Part::Floor;
        i.level = level;
        i.underside = underside;
        i.floorHeight = 5.625f;
        scene.instances.push_back(i);
    };
    add(Underside::Floor, 2);      // 0 the platforms
    add(Underside::OverWalls, 2);  // 1
    add(Underside::Floor, 1);      // 2 the deck's own
    add(Underside::OverWalls, 1);  // 3
    View view;
    view.level = 1;
    view.eyeHeight = 4.25f;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{0, 0, 1, 0}));
    view.ceilings = true;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{1, 1, 1, 1}));
    view.eyeHeight = 5.77f;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{0, 0, 1, 1}));
    view.eyeHeight = 16.96f;
    CHECK((visibleInstances(scene, view) == std::vector<std::uint8_t>{0, 0, 1, 1}));
}

// A stretched rig scales each joint's rest translation on its bone data's stretch axis by its
// weighted share, keeps rotations, and leaves joints marked unstretched alone. The numbers are the
// adult skeleton's (auskel) and the teen meshes' own copies of it at 0.94.
void stretchedRigScalesJointTranslations() {
    using ts2::scene::Rig;
    Rig rig;
    const auto joint = [&](const char* name, std::array<float, 3> t, int axis, float weight) {
        Rig::Node n;
        n.name = name;
        n.parent = rig.nodes.empty() ? -1 : 0;
        n.translation = t;
        n.stretchAxis = axis;
        n.stretchWeight = weight;
        rig.nodes.push_back(n);
    };
    joint("", {1, 1, 1}, 1, 1);
    joint("spine0", {0, 0.116f, -0.044f}, 1, 1);
    joint("neck", {0, 0.16f, 0}, 1, 0.25f);
    joint("r_clavicle", {-0.02f, 0.0826f, 0.0341f}, 1, 0.7f);
    joint("r_thigh", {-0.066f, -0.11f, 0}, 0, 1);
    joint("root_trans", {0, 0, 1.0122f}, 2, 1);
    joint("pelvis", {0, 0.111f, 0}, Rig::kStretchNone, 1);
    joint("all", {1, 2, 3}, Rig::kStretchAll, 1);
    rig.nodes[1].rotation = {0.1f, 0, 0, 0.995f};
    const auto teen = ts2::scene::stretched(rig, 0.94f);
    const auto near = [&](std::size_t i, std::array<float, 3> want) {
        for (std::size_t k = 0; k < 3; ++k) {
            if (std::fabs(teen.nodes[i].translation[k] - want[k]) > 1e-4f) {
                return false;
            }
        }
        return true;
    };
    CHECK(near(0, {1, 1, 1}));
    CHECK(near(1, {0, 0.109f, -0.044f}) && teen.nodes[1].rotation == rig.nodes[1].rotation);
    CHECK(near(2, {0, 0.1576f, 0}));
    CHECK(near(3, {-0.02f, 0.0791f, 0.0341f}));
    CHECK(near(4, {-0.062f, -0.11f, 0}));
    CHECK(near(5, {0, 0, 0.9515f}));
    CHECK(near(6, {0, 0.111f, 0}));
    CHECK(near(7, {0.94f, 1.88f, 2.82f}));
    CHECK(teen.stretch == 0.94f);
    // Upper arms are unstretched in the skeleton, but a teen human's take the y stretch (0.1316 in game).
    joint("r_upperarm", {0, 0.14f, 0}, Rig::kStretchNone, 1);
    CHECK(std::fabs(ts2::scene::stretched(rig, 0.94f).nodes[8].translation[1] - 0.14f) < 1e-6f);
    Rig teenArms = rig;
    ts2::scene::stretchTeenArms(teenArms);
    CHECK(std::fabs(ts2::scene::stretched(teenArms, 0.94f).nodes[8].translation[1] - 0.1316f) < 1e-6f);
    // Stretching again works from the present stretch, so going back to 1 gives the adult rig.
    const auto back = ts2::scene::stretched(teen, 1.0f);
    CHECK(std::fabs(back.nodes[3].translation[1] - 0.0826f) < 1e-6f && back.stretch == 1.0f);
}

// Clips weigh a mesh's morphs by blend group and name, whatever the case, mixing as on a joint: a
// full upper layer takes the morph whole. A morph no clip weighs keeps its weight.
void clipsWeighMorphs() {
    using ts2::scene::LayeredClip;
    ts2::scene::Mesh mesh;
    mesh.morphs = {{"faceblends", "y_nose"}, {"faceblends", "l_brow"}};
    auto clipWith = [](const std::string& group, const std::string& name, float value) {
        auto a = std::make_shared<ts2::anim::Animation>();
        ts2::anim::Animation::MorphTarget target;
        target.type = ts2::anim::kMorphTargetType;
        target.group = group;
        ts2::anim::Channel c;
        c.name = name;
        c.flags = 0x8000;
        ts2::anim::Curve curve;
        curve.keys.push_back({0, value, 0, 0});
        c.components.push_back(curve);
        target.channels.push_back(c);
        a->morphTargets.push_back(target);
        auto r = std::make_shared<ts2::scene::RigAnimation>();
        r->animation = a;
        return r;
    };
    const auto upper = clipWith("FaceBlends", "Y_Nose", 0.5f), lower = clipWith("*", "y_nose", 1.0f), brow = clipWith("other", "l_brow", 2.0f);
    std::vector<float> weights;
    std::vector<LayeredClip> clips(3);
    clips[0].animation = upper.get();
    clips[0].layer = 2;
    clips[1].animation = lower.get();
    clips[1].layer = 0;
    clips[2].animation = brow.get();
    ts2::scene::mixMorphWeights(mesh, clips, weights);
    CHECK(weights.size() == 2 && weights[0] == 0.5f && weights[1] == 0);
    // Half an upper layer leaves the other half to the one below.
    clips[0].weight = 0.5f;
    ts2::scene::mixMorphWeights(mesh, clips, weights);
    CHECK(std::abs(weights[0] - 0.75f) < 1e-6f);
    ts2::scene::mixMorphWeights(mesh, {}, weights);
    CHECK(std::abs(weights[0] - 0.75f) < 1e-6f);
    const auto closed = clipWith("*", "y_nose", 0.0f);
    std::vector<LayeredClip> opened(2);
    opened[0].animation = lower.get();
    opened[0].keptOnly = true;
    opened[1].animation = closed.get();
    ts2::scene::mixMorphWeights(mesh, opened, weights);
    CHECK(weights[0] == 0);
    ts2::scene::mixMorphWeights(mesh, std::span(opened).first(1), weights);
    CHECK(weights[0] == 1);
    opened[0].animation = closed.get();
    opened[1].animation = lower.get();
    opened[1].layer = -3;
    ts2::scene::mixMorphWeights(mesh, opened, weights);
    CHECK(weights[0] == 0);
    // Bound once per mesh and clip, with the same weights, and again for another mesh at that index.
    ts2::scene::MorphBindings bindings;
    std::vector<float> cached;
    ts2::scene::mixMorphWeights(mesh, clips, cached, &bindings, 0);
    ts2::scene::mixMorphWeights(mesh, clips, cached, &bindings, 0);
    CHECK(bindings.entries.size() == 3 && std::abs(cached[0] - 0.75f) < 1e-6f);
    ts2::scene::Mesh other;
    other.morphs = {{"other", "l_brow"}};
    cached.clear();
    ts2::scene::mixMorphWeights(other, clips, cached, &bindings, 0);
    CHECK(cached.size() == 1 && cached[0] == 2.0f);
    ts2::scene::Mesh face;
    face.morphs = {{"other", "l_brow"}, {"other", "r_brow"}};
    const auto oneBrow = clipWith("other", "l_brow", 0.5f);
    auto browMirrored = *oneBrow;
    browMirrored.mirrored = true;
    std::vector<LayeredClip> one(1);
    for (const auto* clip : {static_cast<const ts2::scene::RigAnimation*>(oneBrow.get()), static_cast<const ts2::scene::RigAnimation*>(&browMirrored)}) {
        one[0].animation = clip;
        cached.clear();
        ts2::scene::mixMorphWeights(face, one, cached, &bindings, 1);
        CHECK(cached[0] == (clip->mirrored ? 0.0f : 0.5f) && cached[1] == (clip->mirrored ? 0.5f : 0.0f));
    }
    // An eye target's channels give the eyes' direction (two values) and each eye's stretch.
    auto eyes = std::make_shared<ts2::anim::Animation>();
    ts2::anim::Animation::MorphTarget target;
    target.type = ts2::anim::kEyeTargetType;
    target.group = "*";
    for (const auto& [name, values] : std::vector<std::pair<std::string, std::vector<float>>>{{"eyedirection", {0.05f, -0.02f}}, {"L_EyeStretch", {0.1f}}}) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = 0x8000;
        for (const float v : values) {
            ts2::anim::Curve curve;
            curve.keys.push_back({0, v, 0, 0});
            c.components.push_back(curve);
        }
        target.channels.push_back(c);
    }
    eyes->morphTargets.push_back(target);
    // A clip's other targets are found by name, the second of one name too.
    eyes->otherTargets = {{10, "viewersGroup", {}}, target};
    CHECK(eyes->otherChannel("*", "L_EyeStretch") == &eyes->otherTargets[1].channels[1]);
    CHECK(eyes->otherChannel("viewersGroup", "fov") == nullptr && eyes->otherChannel("camera", "eyedirection") == nullptr);
    ts2::scene::RigAnimation looking;
    looking.animation = eyes;
    std::vector<LayeredClip> eyeClips(1);
    eyeClips[0].animation = &looking;
    std::array<float, 4> values{0, 0, 0, 0.3f};
    ts2::scene::mixEyes(eyeClips, values);
    CHECK(values[0] == 0.05f && values[1] == -0.02f && values[2] == 0.1f && values[3] == 0.3f);
    eyes->morphTargets[0].channels[1].name = "l_eyestretch";
    auto lookingMirrored = looking;
    lookingMirrored.mirrored = true;
    eyeClips[0].animation = &lookingMirrored;
    values = {0, 0, 0.3f, 0};
    ts2::scene::mixEyes(eyeClips, values);
    CHECK(values[0] == 0.05f && values[1] == 0.02f && values[2] == 0.3f && values[3] == 0.1f);
    eyeClips.push_back(eyeClips[0]);
    eyeClips[0].weight = eyeClips[1].weight = 0.5f;
    eyeClips[1].animation = &looking;
    ts2::scene::mixEyes(eyeClips, values);
    CHECK(values[0] == 0.05f && std::abs(values[1]) < 1e-6f);
    // The morph mixing leaves eye targets alone.
    mesh.morphs = {{"*", "eyedirection"}};
    weights.clear();
    ts2::scene::mixMorphWeights(mesh, eyeClips, weights);
    CHECK(weights.size() == 1 && weights[0] == 0);
}

// A worn part's bone_adjust lists set its joints' rest places, the later entry winning. Entries
// without a name or with values that aren't numbers are left out. Values from the teen body
// tmBodyShorts, as read on a live teen.
void partsAdjustJoints() {
    using ts2::scenegraph::DataValue;
    const auto value = [](const char* name, DataValue::Type type, std::vector<float> floats, std::string text = {}) {
        DataValue v;
        v.name = name;
        v.type = type;
        v.floats = std::move(floats);
        v.text = std::move(text);
        return v;
    };
    const auto entry = [&](const char* tag, std::vector<float> t, std::vector<float> q) {
        DataValue list;
        list.name = "bone_adjust";
        list.type = DataValue::Type::List;
        if (tag) {
            list.items.push_back(value("bone_adjust_bone_tag", DataValue::Type::String, {}, tag));
        }
        list.items.push_back(value("bone_adjust_translation", DataValue::Type::Vector, std::move(t)));
        if (!q.empty()) {
            list.items.push_back(value("bone_adjust_rotation", DataValue::Type::Rotation, std::move(q)));
        }
        return list;
    };
    const std::vector<DataValue> lists = {
        entry("l_shouldertarget_surface", {-0.05716f, 0.07715f, -0.00032f}, {-0.03657f, 0.06857f, -0.68218f, 0.72705f}),
        entry("neck_grip", {0, -0.0011f, 0.07657f}, {}),
        entry(nullptr, {1, 1, 1}, {}),
        entry("neck_grip", {0, 0, std::nanf("")}, {}),
        entry("no_such_joint", {1, 1, 1}, {}),
    };
    const auto adjusts = ts2::scene::jointAdjusts(lists);
    CHECK(adjusts.size() == 3);
    ts2::scene::Rig rig;
    rig.nodes.push_back({"l_shouldertarget_surface", -1, {-0.034f, 0.077f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"neck_grip", 0, {0, 0, 0.07f}, {0.1f, 0, 0, 0.995f}});
    ts2::scene::adjustJoints(rig, adjusts);
    CHECK((rig.nodes[0].translation == std::array<float, 3>{-0.05716f, 0.07715f, -0.00032f}));
    CHECK(rig.nodes[0].rotation[3] == 0.72705f);
    // An entry with no rotation keeps the joint's own.
    CHECK(rig.nodes[1].translation[2] == 0.07657f && rig.nodes[1].rotation[0] == 0.1f);
    const std::vector<ts2::scene::JointAdjust> later = {{"neck_grip", std::array<float, 3>{0, 0, 0.08f}, std::nullopt}};
    ts2::scene::adjustJoints(rig, later);
    CHECK(rig.nodes[1].translation[2] == 0.08f);
    // Parts apply by part bit whatever their order in the look: a bottom's hip target wins over a
    // top's. A joint the new parts don't name keeps what earlier parts gave it.
    rig.nodes.push_back({"l_hiptarget_surface", 0, {0, 0, 0}, {0, 0, 0, 1}});
    ts2::scene::SimLook look;
    look.parts.resize(2);
    look.parts[0].part = ts2::scene::kBottomPart;
    look.parts[0].jointAdjusts = {{"l_hiptarget_surface", std::array<float, 3>{0.107f, 0, 0}, std::nullopt}};
    look.parts[1].part = ts2::scene::kTopPart;
    look.parts[1].jointAdjusts = {{"l_hiptarget_surface", std::array<float, 3>{0.2f, 0, 0}, std::nullopt}};
    ts2::scene::wearPartJoints(rig, look);
    CHECK(rig.nodes[2].translation[0] == 0.107f && rig.nodes[1].translation[2] == 0.08f);
}

void bodyShapesMoveTheTargetsHandsRestOn() {
    using ts2::scenegraph::DataValue;
    using ts2::scenegraph::SceneNode;
    const auto list = [](const char* name, const char* morph, int skinType, std::vector<float> place, std::vector<float> turn) {
        DataValue out;
        out.name = name;
        out.type = DataValue::Type::List;
        out.items.resize(4);
        out.items[0].name = "IKTargetMorphName";
        out.items[0].type = DataValue::Type::String;
        out.items[0].text = morph;
        out.items[1].name = "IKTargetMorphSkinType";
        out.items[1].integer = skinType;
        out.items[2].name = "IKTargetMorphBoneTranslation";
        out.items[2].type = DataValue::Type::Vector;
        out.items[2].floats = std::move(place);
        out.items[3].name = "IKTargetMorphBoneRotation";
        out.items[3].type = DataValue::Type::Rotation;
        out.items[3].floats = std::move(turn);
        return std::make_shared<const DataValue>(std::move(out));
    };
    const auto model = [&](float place) {
        ts2::scenegraph::ResourceNode m;
        m.nodes.resize(7);
        m.nodes[0].name = "BellyTarget_surface";
        m.nodes[0].extensions = {2, 3, 4, 99};
        m.nodes[1].name = "l_hiptarget_surface";
        m.nodes[1].extensions = {5, 6};
        m.nodes[2].dataList = list("IKTargetMorphBase", "", 7, {0, place, 0}, {0, 0, 1, 0});
        m.nodes[3].dataList = list("IKTargetMorphDelta", "_fat", 7, {0, 0.02f, 0.04f}, {0, 0, 0, 1});
        m.nodes[4].dataList = list("IKTargetMorphDelta", "_pregnant", 7, {0, 0.04f, 0.08f}, {0, 0, 0, 1});
        m.nodes[5].dataList = list("IKTargetMorphBase", "", 8, {place, 0, 0}, {0, 0, 0, 1});
        m.nodes[6].dataList = list("IKTargetMorphDelta", "_fat", 8, {0.01f, 0, 0}, {0, 0, 0, 1});
        return m;
    };
    const auto top = ts2::scene::targetMorphs(model(0.1f)), bottom = ts2::scene::targetMorphs(model(0.2f));
    CHECK(top.size() == 2 && top[0].deltas.size() == 2 && top[0].skinType == 7 && top[1].skinType == 8);
    auto broken = model(0.1f);
    broken.nodes[2].dataList = list("IKTargetMorphBase", "", 7, {0, std::nanf(""), 0}, {0, 0, 1, 0});
    CHECK(ts2::scene::targetMorphs(broken).size() == 1);

    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"pelvis", -1, {0, 0, 1}, {0, 0, 0, 1}});
    rig->nodes.push_back({"bellytarget_surface", 0, {0, 0.5f, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"l_hiptarget_surface", 0, {0.5f, 0, 0}, {0, 0, 0, 1}});
    ts2::scene::SimLook look;
    look.parts.resize(3);
    look.parts[0].part = ts2::scene::kBottomPart;
    look.parts[0].targetMorphs = bottom;
    look.parts[1].part = ts2::scene::kTopPart;
    look.parts[1].targetMorphs = top;
    look.parts[2].part = ts2::scene::kHairPart;
    look.parts[2].targetMorphs = ts2::scene::targetMorphs(model(0.9f));
    ts2::scene::wearPartJoints(*rig, look);
    ts2::scene::Actor actor;
    actor.rig = rig;
    const auto belly = [&] { return actor.rig->nodes[1].translation; };
    const auto near = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::fabs(a[0] - b[0]) < 1e-6f && std::fabs(a[1] - b[1]) < 1e-6f && std::fabs(a[2] - b[2]) < 1e-6f;
    };
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(2, 1));
    CHECK(actor.rig == rig && belly()[1] == 0.5f);
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(25, 0));
    CHECK(near(belly(), {0, 0.1f, 0}) && actor.rig->nodes[1].rotation[2] == 1);
    CHECK(near(actor.rig->nodes[2].translation, {0.2f, 0, 0}) && rig->nodes[1].translation[1] == 0.5f);
    const auto slim = actor.rig;
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(25, 0));
    CHECK(actor.rig == slim);
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(25, 2));
    CHECK(near(belly(), {0, 0.06f, 0.08f}));
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(25, 1 | 4));
    CHECK(near(belly(), {0, 0.06f, 0.08f}) && near(actor.rig->nodes[2].translation, {0.21f, 0, 0}));
    ts2::scene::shapeActor(actor, ts2::scene::bodyShapes(60, 2));
    CHECK(near(belly(), {0, 0.1f, 0}));

    ts2::scene::wearTargetMorphs(*rig, ts2::scene::kBodyPart, ts2::scene::targetMorphs(model(0.3f)));
    CHECK(rig->targetMorphs.size() == 2 && rig->targetMorphs[0].place[0] + rig->targetMorphs[0].place[1] == 0.3f &&
          rig->targetMorphs[1].place[0] + rig->targetMorphs[1].place[1] == 0.3f);
}

// A joint's animation turn (its bone data rotation) comes before the angles an animation gives it.
// Keys crossing 180 degrees: the turn goes the short way between frames (through 180, not 0).
void channelTurnsTakeTheShortWay() {
    ts2::anim::Channel c;
    c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Rotation) << 22 | 0x8000;
    c.components.resize(3);
    c.components[0].keys = {{0, 178, 0, 0}, {33, -176, 0, 0}};
    c.components[1].keys = {{0, 0, 0, 0}};
    c.components[2].keys = {{0, 0, 0, 0}};
    const auto mid = ts2::scene::channelTurn(c, 16.5f);
    CHECK(std::fabs(std::fabs(mid[0]) - 1.0f) < 1e-3f);
    const auto start = ts2::scene::channelTurn(c, 0), expected = ts2::scene::eulerRotation(178, 0, 0);
    CHECK(std::fabs(start[0] - expected[0]) < 1e-5f && std::fabs(start[3] - expected[3]) < 1e-5f);
}

void animatedRotationTurnsFirst() {
    ts2::scene::Rig::Node plain, turned;
    turned.animationTurn = {0.70710678f, 0, 0, 0.70710678f};  // 90 degrees about x
    const auto close = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        return std::fabs(a[0] - b[0]) < 1e-5f && std::fabs(a[1] - b[1]) < 1e-5f && std::fabs(a[2] - b[2]) < 1e-5f &&
               std::fabs(a[3] - b[3]) < 1e-5f;
    };
    CHECK(close(ts2::scene::animatedRotation(plain, 0, 90, 0), ts2::scene::eulerRotation(0, 90, 0)));
    CHECK(close(ts2::scene::animatedRotation(turned, 0, 0, 0), turned.animationTurn));
    // 90 about y, then 90 about x in front: (x, y, z, w) = (0.5, 0.5, 0.5, 0.5).
    CHECK(close(ts2::scene::animatedRotation(turned, 0, 90, 0), {0.5f, 0.5f, 0.5f, 0.5f}));
}

// A mirrored clip moves the joint on the other side ("l_" and "r_" swapped) and reflects each value
// across that joint's mirror axis: the turn keeps its part about the axis, the place is negated along it.
void mirroredClipsPlayOnTheOtherSide() {
    CHECK(ts2::scene::mirroredJointName("l_hand") == "r_hand");
    CHECK(ts2::scene::mirroredJointName("r_thigh") == "l_thigh");
    CHECK(ts2::scene::mirroredJointName("L_hand") == "L_hand");
    CHECK(ts2::scene::mirroredJointName("spine0") == "spine0");
    CHECK(ts2::scene::mirroredJointName("l") == "l");
    const std::array<float, 4> q{0.1f, 0.2f, 0.3f, 0.927f};
    CHECK((ts2::scene::mirroredTurn(q, 1) == std::array<float, 4>{-0.1f, 0.2f, -0.3f, 0.927f}));
    CHECK((ts2::scene::mirroredTurn(q, -1) == q));
    CHECK((ts2::scene::mirroredPlace({1, 2, 3}, 2) == std::array<float, 3>{1, 2, -3}));
    CHECK((ts2::scene::mirroredPlace({1, 2, 3}, 5) == std::array<float, 3>{1, 2, 3}));

    ts2::scene::Rig rig;
    rig.nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"l_arm", 0, {1, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"r_arm", 0, {-1, 0, 0}, {0, 0, 0, 1}});
    rig.nodes[2].mirrorAxis = 0;
    auto a = std::make_shared<ts2::anim::Animation>();
    a->duration = 1000;
    ts2::anim::Channel c;
    c.name = "l_arm";
    c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
    c.components.resize(3);
    c.components[0].keys.push_back({0, 2});
    c.components[1].keys.push_back({0, 3});
    c.components[2].keys.push_back({0, 4});
    a->channels.push_back(c);
    const auto plain = ts2::scene::bindAnimation(rig, a);
    const auto mirrored = ts2::scene::bindAnimation(rig, a, true);
    CHECK(plain.translation[1] == 0 && plain.translation[2] == -1);
    CHECK(mirrored.translation[1] == -1 && mirrored.translation[2] == 0);
    std::vector<ts2::scene::Transform> world;
    ts2::scene::poseRig(rig, &mirrored, 0, world);
    CHECK(world[2].m[3] == -2.0f && world[2].m[7] == 3.0f && world[2].m[11] == 4.0f);
    CHECK(world[1].m[3] == 1.0f);
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&mirrored, 0, 1, 0}}, world);
    CHECK(world[2].m[3] == -2.0f && world[2].m[7] == 3.0f);
}

void orientedHeadsKeepTheirDirection() {
    using Turn = std::array<float, 4>;
    ts2::scene::Rig rig;
    rig.nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"head_orient", 0, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"neck", 0, {0, 0, 1}, {0, 0, 0, 1}});
    rig.nodes.push_back({"head_fk", 2, {0, 0, 1}, {0, 0, 0, 1}});
    rig.nodes.push_back({"head", 2, {0, 0, 1}, {0, 0, 0, 1}});
    const auto channel = [](const char* name, ts2::anim::ChannelKind kind, std::vector<float> values, std::uint32_t flags = 0) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = static_cast<std::uint32_t>(kind) << 22 | 15u << 25 | 0x8000 | flags;
        c.components.resize(values.size());
        for (std::size_t i = 0; i < values.size(); ++i) {
            c.components[i].keys.push_back({0, values[i]});
        }
        return c;
    };
    using ts2::anim::ChannelKind;
    const auto clip = [&](float weight, std::uint32_t headFlags) {
        auto a = std::make_shared<ts2::anim::Animation>();
        a->duration = 1000;
        a->channels = {channel("head_orient", ChannelKind::Rotation, {0, 0, 70}), channel("head_orient", ChannelKind::Scalar, {weight}),
                       channel("neck", ChannelKind::Rotation, {40, 0, 0}), channel("head_fk", ChannelKind::Rotation, {0, 25, 0}),
                       channel("head", ChannelKind::Rotation, {0, 0, 5}, headFlags)};
        return a;
    };
    const auto headTurn = [&](const ts2::scene::RigAnimation& bound, bool layered) {
        std::vector<ts2::scene::Transform> world;
        if (layered) {
            ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&bound, 0, 1, 0}}, world);
        } else {
            ts2::scene::poseRig(rig, &bound, 0, world);
        }
        return world[4].m;
    };
    const auto turned = [](const Turn& turn) { return ts2::scene::Transform::of({0, 0, 0}, turn).m; };
    const auto sameTurn = [](const std::array<float, 12>& a, const std::array<float, 12>& b) {
        for (const std::size_t i : {0u, 1u, 2u, 4u, 5u, 6u, 8u, 9u, 10u}) {
            if (std::fabs(a[i] - b[i]) > 1e-4f) {
                return false;
            }
        }
        return true;
    };
    constexpr std::uint32_t kConstant = 0x10000;
    const Turn neck = ts2::scene::eulerRotation(40, 0, 0), direction = ts2::scene::eulerRotation(0, 0, 70);
    for (const std::uint32_t flags : {0u, kConstant}) {
        const auto whole = ts2::scene::bindAnimation(rig, clip(1, flags));
        const auto none = ts2::scene::bindAnimation(rig, clip(0, flags));
        CHECK(whole.rotation[4] == 3 && whole.rotation[3] == -1);
        for (const bool layered : {false, true}) {
            CHECK(sameTurn(headTurn(whole, layered), turned(direction)));
            CHECK(sameTurn(headTurn(none, layered), turned(ts2::scene::turnProduct(neck, ts2::scene::eulerRotation(0, 25, 0)))));
        }
    }

    auto plain = std::make_shared<ts2::anim::Animation>();
    plain->channels = {channel("head", ChannelKind::Rotation, {0, 0, 5}, kConstant)};
    CHECK(ts2::scene::bindAnimation(rig, plain).rotation[4] == -1);
    plain->channels[0].flags &= ~kConstant;
    CHECK(ts2::scene::bindAnimation(rig, plain).rotation[4] == 0);
}

// A locomotion clip plays from its own heading: joints with a turn axis (the root and the limb
// controls) are turned about it, the rest follow as children. Joints without one are left alone.
void clipsTurnToTheirOwnHeading() {
    constexpr float kQuarter = 1.5707963f;
    const auto near = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
        return std::fabs(a[0] - b[0]) < 1e-5f && std::fabs(a[1] - b[1]) < 1e-5f && std::fabs(a[2] - b[2]) < 1e-5f;
    };
    CHECK(near(ts2::scene::turnedPlace({1, 0, 5}, 2, kQuarter), {0, 1, 5}));
    CHECK(near(ts2::scene::turnedPlace({1, 2, 3}, -1, kQuarter), {1, 2, 3}));
    const auto q = ts2::scene::turnedTurn({0, 0, 0, 1}, 2, kQuarter);
    CHECK(std::fabs(q[2] - 0.7071068f) < 1e-5f && std::fabs(q[3] - 0.7071068f) < 1e-5f);

    ts2::scene::Rig rig;
    rig.nodes.push_back({"root_trans", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"arm", 0, {1, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"loose", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes[0].turnAxis = 2;
    auto a = std::make_shared<ts2::anim::Animation>();
    a->duration = 1000;
    for (const char* name : {"root_trans", "loose"}) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
        c.components.resize(3);
        c.components[0].keys.push_back({0, 2});
        c.components[1].keys.push_back({0, 0});
        c.components[2].keys.push_back({0, 0});
        a->channels.push_back(c);
    }
    const auto bound = ts2::scene::bindAnimation(rig, a);
    std::vector<ts2::scene::Transform> world;
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&bound, 0, 1, 0, 0, kQuarter}}, world);
    CHECK(std::fabs(world[0].m[3]) < 1e-5f && std::fabs(world[0].m[7] - 2) < 1e-5f);
    CHECK(std::fabs(world[2].m[3] - 2) < 1e-5f && std::fabs(world[2].m[7]) < 1e-5f);
}

// A look's body turn is shared out over spine0 to the neck, first among each joint's added turns.
void looksTurnTheSpineFirstAmongAddedTurns() {
    ts2::scene::Rig rig;
    rig.nodes.push_back({"auskel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    const char* names[] = {"spine0", "spine1", "spine2", "neck", "head"};
    for (int i = 0; i < 5; ++i) {
        rig.nodes.push_back({names[i], i, {0, 0.1f, 0}, {0, 0, 0, 1}});
    }
    rig.nodes.push_back({"head_grip", 5, {0, 0.1f, 0}, {0, 0, 0, 1}});
    auto a = std::make_shared<ts2::anim::Animation>();
    a->duration = 1000;
    for (int i = 0; i < 4; ++i) {
        ts2::anim::Channel c;
        c.name = names[i];
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Rotation) << 22 | 0x8000;
        c.components.resize(3);
        for (auto& k : c.components) {
            k.keys.push_back({0, 0});
        }
        a->channels.push_back(c);
    }
    // A clip of its own adding a 30 degree turn about X to spine1.
    auto b = std::make_shared<ts2::anim::Animation>();
    b->duration = 1000;
    ts2::anim::Channel added;
    added.name = "spine1";
    added.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Rotation) << 22;
    added.components.resize(3);
    added.components[0].keys.push_back({0, 30});
    added.components[1].keys.push_back({0, 0});
    added.components[2].keys.push_back({0, 0});
    b->channels.push_back(added);
    const auto bound = ts2::scene::bindAnimation(rig, a), adding = ts2::scene::bindAnimation(rig, b);
    const std::function<std::optional<ts2::scene::HeadLook>(const ts2::scene::HeadPlace&)> look =
        [](const ts2::scene::HeadPlace&) { return ts2::scene::HeadLook{1, {0, 0.6f, 1}, {0, 2, 0}, 0.5f}; };
    std::vector<ts2::scene::Transform> world;
    std::vector<ts2::scene::HeldJoint> held(rig.nodes.size());
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&bound, 0, 1, 0}, {&adding, 0, 1, 1}}, world, &held, &look);
    const auto aboutY = [](float angle) { return std::array<float, 4>{0, std::sin(angle / 2), 0, std::cos(angle / 2)}; };
    const auto near = [](const std::array<float, 4>& x, const std::array<float, 4>& y) {
        float d = 0;
        for (int k = 0; k < 4; ++k) {
            d = std::max(d, std::abs(x[k] - y[k]));
        }
        return d < 1e-4f;
    };
    CHECK(near(held[1].rotation, aboutY(0.5f * 0.2f)));
    CHECK(near(held[3].rotation, aboutY(0.5f * 0.05f)));
    CHECK(near(held[4].rotation, aboutY(0.5f * 0.1f)));
    const float h = 15 * 3.14159265f / 180;
    const std::array<float, 4> x{std::sin(h), 0, 0, std::cos(h)};
    CHECK(near(held[2].rotation, ts2::scene::turnProduct(aboutY(0.5f * 0.08f), x)));
}

void looksKeepTheHeadsAddedTurns() {
    ts2::scene::Rig rig;
    rig.nodes.push_back({"auskel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    const char* names[] = {"spine0", "spine1", "spine2", "neck", "head"};
    for (int i = 0; i < 5; ++i) {
        rig.nodes.push_back({names[i], i, {0, 0.1f, 0}, {0, 0, 0, 1}});
    }
    rig.nodes.push_back({"head_grip", 5, {0, 0.1f, 0}, {0, 0, 0, 1}});
    const auto turning = [&](float degrees, std::uint32_t mode) {
        auto a = std::make_shared<ts2::anim::Animation>();
        a->duration = 1000;
        ts2::anim::Channel c;
        c.name = "head";
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Rotation) << 22 | mode;
        c.components.resize(3);
        c.components[0].keys.push_back({0, degrees});
        c.components[1].keys.push_back({0, 0});
        c.components[2].keys.push_back({0, 0});
        a->channels.push_back(c);
        return ts2::scene::bindAnimation(rig, a);
    };
    const auto still = turning(0, 0x8000), adding = turning(30, 0);
    const std::function<std::optional<ts2::scene::HeadLook>(const ts2::scene::HeadPlace&)> look =
        [](const ts2::scene::HeadPlace&) { return ts2::scene::HeadLook{1, {0.5f, 0.6f, 1}, {0, 2, 0}, 0}; };
    const auto headTurn = [&](const std::vector<ts2::scene::LayeredClip>& clips) {
        std::vector<ts2::scene::Transform> world;
        std::vector<ts2::scene::HeldJoint> held(rig.nodes.size());
        ts2::scene::poseRigLayered(rig, clips, world, &held, &look);
        return held[5].rotation;
    };
    const auto near = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        const float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        return std::abs(std::abs(dot) - 1) < 1e-4f;
    };
    const float h = 15 * 3.14159265f / 180;
    const std::array<float, 4> x{std::sin(h), 0, 0, std::cos(h)};
    const auto alone = headTurn({});
    CHECK(!near(alone, {0, 0, 0, 1}));
    CHECK(near(headTurn({{&adding, 0, 1, 1}}), ts2::scene::turnProduct(alone, x)));
    const auto mixed = headTurn({{&still, 0, 1, 0}});
    CHECK(near(headTurn({{&still, 0, 1, 0}, {&adding, 0, 1, 1}}), ts2::scene::turnProduct(mixed, x)));
}

// Layered posing as the game mixes: per joint the highest layer moving it takes it, the layer below
// gets what that leaves, clips of one layer are averaged by weight, and joints no clip moves rest.
void layeredClipsMixLikeTheGame() {
    ts2::scene::Rig rig;
    rig.nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"arm", 0, {1, 0, 0}, {0, 0, 0, 1}});
    // A clip that moves only the arm, to x = value.
    const auto armAt = [&](float x) {
        auto a = std::make_shared<ts2::anim::Animation>();
        a->duration = 1000;
        ts2::anim::Channel c;
        c.name = "arm";
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
        c.components.resize(3);
        c.components[0].keys.push_back({0, x});
        c.components[1].keys.push_back({0, 0});
        c.components[2].keys.push_back({0, 0});
        a->channels.push_back(c);
        return ts2::scene::bindAnimation(rig, a);
    };
    const auto low = armAt(2), high = armAt(4), other = armAt(6);
    std::vector<ts2::scene::Transform> world;
    const auto armX = [&](std::vector<ts2::scene::LayeredClip> clips) {
        ts2::scene::poseRigLayered(rig, clips, world);
        return world[1].m[3];
    };
    CHECK(armX({}) == 1.0f);
    // A held pose: the starting pose (below layer 0) counts only at first. Then a joint no clip moves
    // keeps where it last was.
    {
        std::vector<ts2::scene::HeldJoint> held;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&low, 0, 1, -1}}, world, &held);
        CHECK(world[1].m[3] == 2.0f && held.size() == 2);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&low, 0, 1, -1}, {&high, 0, 1, 0}}, world, &held);
        CHECK(world[1].m[3] == 4.0f);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&low, 0, 1, -1}}, world, &held);
        CHECK(world[1].m[3] == 4.0f);
    }
    CHECK(armX({{&low, 0, 1, 0}, {&high, 0, 1, 1}}) == 4.0f);
    CHECK(std::fabs(armX({{&low, 0, 1, 0}, {&high, 0, 0.25f, 1}}) - 2.5f) < 1e-5f);
    // An overlay layer's clips count by their weights, and share the layer by them when they weigh
    // 1 or more together. Layer 0 averages its clips.
    CHECK(std::fabs(armX({{&high, 0, 1, 1, 0}, {&other, 0, 0.25f, 1, 2}}) - 4.4f) < 1e-5f);
    CHECK(armX({{&other, 0, 1, 1, 2}, {&high, 0, 1, 1, 0}}) == 5.0f);
    CHECK(std::fabs(armX({{&high, 0, 1, 0, 0}, {&other, 0, 1, 0, 2}}) - 5.0f) < 1e-5f);
    CHECK(armX({{&low, 0, 1, 0}, {&high, 0, 0.0005f, 1}}) == 2.0f);
    // A clip fading out under a newer one fading in gives way only to it: the two sum to 1. Alone it
    // fades out to the layer below.
    CHECK(std::fabs(armX({{&other, 0, 0.75f, 1, 0}, {&high, 0, 0.25f, 1, 2}}) - 5.5f) < 1e-5f);
    CHECK(std::fabs(armX({{&other, 0, 0.5f, 1, 0}, {&low, 0, 1, -1}}) - 4.0f) < 1e-5f);

    // The same turn saved as 150 and as -210 degrees (opposite quaternions) mixes to that turn.
    const auto armTurned = [&](float degrees) {
        auto a = std::make_shared<ts2::anim::Animation>();
        a->duration = 1000;
        ts2::anim::Channel c;
        c.name = "arm";
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Rotation) << 22 | 0x8000;
        c.components.resize(3);
        c.components[0].keys.push_back({0, degrees});
        c.components[1].keys.push_back({0, 0});
        c.components[2].keys.push_back({0, 0});
        a->channels.push_back(c);
        return ts2::scene::bindAnimation(rig, a);
    };
    const auto turnedOneWay = armTurned(150), turnedOtherWay = armTurned(-210);
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&turnedOneWay, 0, 0.5f, 0}, {&turnedOtherWay, 0, 0.5f, 0}}, world);
    CHECK(std::fabs(world[1].m[5] - std::cos(150 * 3.14159265f / 180)) < 1e-4f);

    // Channels without flag bit 15 are added, weighted, on top of the mix. On their own they move nothing.
    const auto additive = [](ts2::scene::RigAnimation a) {
        auto copy = std::make_shared<ts2::anim::Animation>(*a.animation);
        copy->channels[0].flags &= ~0x8000u;
        a.animation = copy;
        return a;
    };
    const auto shift = additive(armAt(0.5f));
    CHECK(armX({{&shift, 0, 1, 1}}) == 1.0f);
    CHECK(std::fabs(armX({{&low, 0, 1, 0}, {&shift, 0, 0.5f, 1}}) - 2.25f) < 1e-5f);
    // An added turn of 90 degrees at half weight turns the joint 45 degrees.
    const auto quarter = additive(armTurned(90)), still = armTurned(0), quarter90 = armTurned(90);
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&still, 0, 1, 0}, {&quarter, 0, 0.5f, 1}}, world);
    CHECK(std::fabs(world[1].m[5] - std::cos(45 * 3.14159265f / 180)) < 1e-4f);
    // The joint's animation turn goes into averaged turns only: an added turn of 0 degrees on a joint
    // with one leaves the mix as it is.
    auto withTurn = rig;
    withTurn.nodes[1].animationTurn = {0.70710678f, 0, 0, 0.70710678f};
    const auto nothing = additive(armTurned(0));
    std::vector<ts2::scene::Transform> alone, added;
    ts2::scene::poseRigLayered(withTurn, std::vector<ts2::scene::LayeredClip>{{&still, 0, 1, 0}}, alone);
    ts2::scene::poseRigLayered(withTurn, std::vector<ts2::scene::LayeredClip>{{&still, 0, 1, 0}, {&nothing, 0, 1, 1}}, added);
    CHECK(std::fabs(alone[1].m[5] - added[1].m[5]) < 1e-5f && std::fabs(alone[1].m[6] - added[1].m[6]) < 1e-5f);
    // An added turn goes after the mixed one, in the joint's own frame.
    auto sideways = additive(armTurned(0));
    {
        auto copy = std::make_shared<ts2::anim::Animation>(*sideways.animation);
        copy->channels[0].components[1].keys = {{0, 90}};
        sideways.animation = copy;
    }
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&quarter90, 0, 1, 0}, {&sideways, 0, 1, 1}}, world);
    const auto expected = ts2::scene::turnProduct(ts2::scene::channelTurn(quarter90.animation->channels[0], 0),
                                                  ts2::scene::channelTurn(sideways.animation->channels[0], 0));
    const auto made = ts2::scene::Transform::of({0, 0, 0}, expected);
    CHECK(std::fabs(world[1].m[0] - made.m[0]) < 1e-4f && std::fabs(world[1].m[5] - made.m[5]) < 1e-4f && std::fabs(world[1].m[2] - made.m[2]) < 1e-4f);
}

void groundIsOpenWhereItHasNoSurface() {
    // One tile, its x-low quarter without a surface (a pool's edge), and a second level all surface.
    ts2::array3d::Array3D surface;
    surface.width = surface.height = 1;
    surface.levels = 2;
    surface.elementSize = 4;
    surface.elements = {0, 1, 1, 1, 1, 1, 1, 1};
    CHECK(ts2::scene::surfaceOpen(surface, 0, 0.1f, 0.5f) && !ts2::scene::surfaceOpen(surface, 0, 0.9f, 0.5f));
    CHECK(!ts2::scene::surfaceOpen(surface, 0, 0.5f, 0.1f) && !ts2::scene::surfaceOpen(surface, 1, 0.1f, 0.5f));
    CHECK(!ts2::scene::surfaceOpen(surface, 0, -1, 0.5f) && !ts2::scene::surfaceOpen(surface, 5, 0.1f, 0.5f) &&
          !ts2::scene::surfaceOpen(surface, 0, std::nanf(""), 0.5f));
    CHECK(ts2::scene::surfaceQuarterOpen(surface, 0, 0, 0, 0) && !ts2::scene::surfaceQuarterOpen(surface, 0, 0, 0, 1));
    CHECK(!ts2::scene::surfaceQuarterOpen(surface, 1, 0, 0, 0) && !ts2::scene::surfaceQuarterOpen(surface, 0, 1, 0, 0));
    CHECK(!ts2::scene::surfaceQuarterOpen(surface, 0, 0, 0, 4) && !ts2::scene::surfaceQuarterOpen(surface, 5, 0, 0, 0));
    // A quarter shows no floor without a pattern, and where its surface is open.
    ts2::content::Lot lot;
    CHECK(ts2::scene::floorQuarterEmpty(lot, 0, 0, 0, 0));
    auto& floor = lot.grids[ts2::content::kFloorGridInstance];
    floor.width = floor.height = floor.levels = 1;
    floor.elementSize = 8;
    floor.elements = {7, 0, 7, 0, 0, 0, 7, 0};
    CHECK(!ts2::scene::floorQuarterEmpty(lot, 0, 0, 0, 0) && ts2::scene::floorQuarterEmpty(lot, 0, 0, 0, 2));
    lot.grids[ts2::content::kSurfaceGridInstance] = surface;
    CHECK(ts2::scene::floorQuarterEmpty(lot, 0, 0, 0, 0) && !ts2::scene::floorQuarterEmpty(lot, 0, 0, 0, 1));
}

// A counter top saved with a sink's hole keeps it whatever material a script gives that group.
void savedCutoutStaysOnItsGroup() {
    using ts2::scene::withSavedCutout;
    const std::vector<ts2::scenegraph::MaterialOverride> saved{{"top_clean-cutout-sink-mask", "Counter_Top"}, {"wood", "frame"}};
    CHECK(withSavedCutout("top_dirty", "counter_top", saved) == "top_dirty-cutout-sink-mask");
    // A material already cut takes the group's own mask.
    CHECK(withSavedCutout("top_dirty-CUTOUT-old", "counter_top", saved) == "top_dirty-cutout-sink-mask");
    CHECK(withSavedCutout("oak", "frame", saved) == "oak");
    CHECK(withSavedCutout("oak", "legs", saved) == "oak");
    CHECK(withSavedCutout("oak", "", saved) == "oak");
    CHECK(withSavedCutout("oak", "counter_top", {}) == "oak");
}

// The ponds' water as the game builds it on the Capps' lot: alpha 62 on a dry rim corner and 74 over
// a corner 2.7 deep (Terrain.ini's curve). A centre takes the depth of its corners' averages.
void pondWaterFollowsTheGamesCurve() {
    using namespace ts2::scene::terrainwater;
    const AlphaCurve curve = readAlphaCurve("[WaterRenderParameters]\r\nAlphaVsDepthCurve= .25,62,  10,110\r\n;AlphaVsDepthCurve= 0,128,  0.5,255\r\n");
    CHECK(curve.points.size() == 2 && curve.alpha(-1) == 62 && curve.alpha(20) == 110);
    CHECK(std::fabs(curve.alpha(2.7f) - 74.06f) < 0.01f);
    CHECK(readAlphaCurve("AlphaVsDepthCurve= 1,2, 0,5").points.empty());   // depths falling
    CHECK(readAlphaCurve("AlphaVsDepthCurve= 1,2, 3").points.empty());     // half a point
    CHECK(readAlphaCurve("AlphaVsDepthCurve= 1,x").points.empty());
    CHECK(readAlphaCurve(";AlphaVsDepthCurve= 1,2").points.empty());

    // Three by three corners: the middle one dug 3 under the water at 1.2, the rest dry at 1.5.
    ts2::terrain::Array2D water;
    water.width = water.height = 3;
    water.elementSize = 4;
    water.elements.resize(3 * 3 * 4);
    const float level = 1.2f;
    for (std::size_t i = 0; i < 9; ++i) std::memcpy(&water.elements[i * 4], &level, 4);
    const auto mesh = build(water, [](int x, int y) { return x == 1 && y == 1 ? -1.5f : 1.5f; }, curve);
    // All four tiles touch the wet corner: 9 corners and 4 centres, 16 triangles.
    CHECK(mesh.alphas.size() == 13 && mesh.indices.size() == 48);
    auto alphaAt = [&](float x, float y) {
        for (std::size_t i = 0; i < mesh.alphas.size(); ++i) {
            if (mesh.positions[i * 3] == x && mesh.positions[i * 3 + 1] == y) return std::lround(mesh.alphas[i] * 255);
        }
        return -1L;
    };
    CHECK(alphaAt(1, 1) == 74 && alphaAt(0, 0) == 62 && alphaAt(0.5f, 0.5f) == 62);  // 0.45 deep at the centre
    CHECK(mesh.positions[2] == level && mesh.uvs[0] == mesh.positions[0]);
    // With a dry corner's lower height the drawn surface bends down to it, the level around doesn't.
    auto bent = water;
    const float low = 0.2f;
    std::memcpy(&bent.elements[0], &low, 4);
    const auto bed = [](int x, int y) { return x == 1 && y == 1 ? -1.5f : 1.5f; };
    CHECK(std::fabs(*drawnHeightAt(bent, 0.5f, 0.5f) - 0.95f) < 1e-5f && *drawnHeightAt(bent, 2, 2) == level && !drawnHeightAt(bent, 3, 0));
    CHECK(*levelAround(bent, bed, 0.5f, 0.5f) == level && !levelAround(bent, [](int, int) { return 2.0f; }, 0.5f, 0.5f));
    // A dry lot has none, and nor does a broken grid.
    CHECK(build(water, [](int, int) { return 2.0f; }, curve).indices.empty());
    water.elementSize = 1;
    CHECK(build(water, [](int, int) { return -2.0f; }, curve).indices.empty());
}

void frozenPondsShowTheirIce() {
    using namespace ts2::scene;
    Scene scene;
    for (const char* name : {kPondWaterName, "pool water", kPondIceName}) {
        scene.instances.emplace_back().name = name;
    }
    scene.instances[2].hidden = true;
    CHECK(freezePonds(scene, false).empty());
    CHECK((freezePonds(scene, true) == std::vector<std::size_t>{0, 2}));
    CHECK(scene.instances[0].hidden && !scene.instances[1].hidden && !scene.instances[2].hidden);
    CHECK((freezePonds(scene, false) == std::vector<std::size_t>{0, 2}) && !scene.instances[0].hidden && scene.instances[2].hidden);
    // Without Seasons there is no ice to show.
    scene.instances.pop_back();
    CHECK(freezePonds(scene, true).empty() && !scene.instances[0].hidden);
}

void floatingObjectsReadTheWaterByHalfTiles() {
    using namespace ts2::scene::terrainwater;
    // Corners (0, 0) 0, (1, 0) 1, (0, 1) 2 and (1, 1) 4.
    ts2::terrain::Array2D water;
    water.width = water.height = 2;
    water.elementSize = 4;
    water.elements.resize(2 * 2 * 4);
    const float corners[4] = {0, 1, 2, 4};
    std::memcpy(water.elements.data(), corners, sizeof(corners));
    auto near = [](std::optional<float> h, float want) { return h && std::fabs(*h - want) < 1e-5f; };
    CHECK(near(heightAt(water, 0.5f, 0.5f), 2));       // a centre: the diagonal's average
    CHECK(near(heightAt(water, 0.25f, 0.75f), 2.0f));  // the half with (0, 1): 0 + 0.25 * 2 + 0.75 * 2
    CHECK(near(heightAt(water, 0.75f, 0.25f), 1.5f));  // the half with (1, 0): 0 + 0.75 * 1 + 0.25 * 3
    CHECK(near(heightAt(water, 1, 1), 4));              // the far corner reads the last tile
    CHECK(!heightAt(water, 1.5f, 0) && !heightAt(water, -0.1f, 0));
}

// A pile's hole takes the ground where its mask is solid, turned with the pile, and filling it puts the
// ground back as it was.
void dirtPilesOpenTheGroundOverThem() {
    using namespace ts2::scene;
    CHECK(dirtPileMask(1) == nullptr && dirtPileMask(5) == nullptr && dirtPileMask(3) != nullptr);
    constexpr std::uint32_t kSteps = 4, kSide = 3 * kSteps + 1;
    Scene scene;
    Primitive ground;
    for (std::uint32_t i = 0; i < kSide; ++i) {
        for (std::uint32_t j = 0; j < kSide; ++j) {
            const float x = static_cast<float>(i) / kSteps, y = static_cast<float>(j) / kSteps;
            ground.positions.insert(ground.positions.end(), {x, y, x});
            ground.normals.insert(ground.normals.end(), {0, 0, 1});
            ground.uvs.insert(ground.uvs.end(), {x, y});
            if (i + 1 < kSide && j + 1 < kSide) {
                const std::uint32_t a = i * kSide + j, b = a + kSide;
                ground.indices.insert(ground.indices.end(), {a, b, b + 1, a, b + 1, a + 1});
            }
        }
    }
    Mesh mesh;
    mesh.primitives.push_back(ground);
    scene.meshes.push_back(mesh);
    auto kept = std::make_shared<LotGround>();
    kept->meshes = {0};
    kept->steps = kSteps;
    kept->columns = kept->rows = kSide;
    scene.lotGround = kept;
    CHECK(cutGroundHoles(scene, {}).empty());

    // Solid in the half of its tile at the pile's high x.
    Image mask;
    mask.width = mask.height = 64;
    for (std::uint32_t n = 0; n < 64 * 64; ++n) {
        mask.rgba.insert(mask.rgba.end(), {0, 0, 0, static_cast<std::uint8_t>(n % 64 >= 32 ? 255 : 0)});
    }
    const auto drawn = [&] {  // the area drawn, and the part of it in the tile's half at high y
        const auto& p = scene.meshes[0].primitives[0];
        std::array<float, 2> area{};
        for (std::size_t t = 0; t + 2 < p.indices.size(); t += 3) {
            const float *a = &p.positions[p.indices[t] * 3], *b = &p.positions[p.indices[t + 1] * 3], *c = &p.positions[p.indices[t + 2] * 3];
            const float size = ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) / 2;
            const float x = (a[0] + b[0] + c[0]) / 3, y = (a[1] + b[1] + c[1]) / 3;
            area[0] += size;
            area[1] += x > 1 && x < 2 && y > 1.5f && y < 2 ? size : 0;
        }
        return area;
    };
    const auto quarterTurn = Transform::at(1.5f, 1.5f, 0, 1.5707964f);
    CHECK(cutGroundHoles(scene, {{&mask, quarterTurn.rigidInverse()}}) == std::vector<std::size_t>{0});
    // The outline runs up to half a step outside a mask that is solid to its tile's edge.
    CHECK(std::abs(drawn()[0] - 8.5f) < 0.05f && drawn()[1] < 0.03f);
    const auto& cut = scene.meshes[0].primitives[0];
    CHECK(cut.positions.size() == (std::size_t{kSide} * kSide + scene.lotGround->between.size()) * 3 && cut.uvs.size() * 3 == cut.positions.size() * 2);
    for (std::size_t n = 0; n + 2 < cut.positions.size(); n += 3) {
        CHECK(std::abs(cut.positions[n + 2] - cut.positions[n]) < 1e-4f);
    }
    const Image broken;
    CHECK(!cutGroundHoles(scene, {{&broken, {}}, {nullptr, {}}}).empty());
    CHECK(scene.meshes[0].primitives[0].indices == ground.indices && scene.meshes[0].primitives[0].positions == ground.positions);
    CHECK(!scene.lotGround->uncut && cutGroundHoles(scene, {}).empty());
}

// A curved pool corner as G001 Lot 19 saves it (id 11, x 26, y 9, direction 0): its quarter circle
// is about (25, 8), the models turn three eighth-turns past half, and the curved wall takes the
// pattern of the pool wall from (25, 10) to (26, 10). The other directions follow the game's table.
void curvedPoolCornersFollowTheGame() {
    using namespace ts2::scene;
    std::vector<std::uint8_t> bytes(64, 0);
    for (const std::uint32_t v : {0x916DA14Du, 1u, 2u, 11u, 26u, 9u, 0u, 12u, 3u, 3u, 3u}) {
        for (int k = 0; k < 4; ++k) {
            bytes.push_back(static_cast<std::uint8_t>(v >> (8 * k)));
        }
    }
    const auto corners = ts2::content::curvedPoolCorners(bytes);  // direction 3 is not drawn
    CHECK(corners.size() == 1 && corners[0].x == 26 && corners[0].y == 9 && corners[0].direction == 0);
    CHECK(ts2::content::curvedPoolCorners(std::vector<std::uint8_t>(10, 0)).empty());
    const auto& c = corners[0];
    CHECK((curvedpool::centre(c) == curvedpool::Point{25, 8}));
    CHECK(curvedpool::patternWall(c) == (std::array<float, 4>{25, 10, 26, 10}));
    CHECK(std::fabs(curvedpool::turn(c) - 3 * kPi / 2) < 1e-6f);
    CHECK((curvedpool::centre({26, 9, 2}) == curvedpool::Point{27, 8} && curvedpool::centre({26, 9, 4}) == curvedpool::Point{27, 10} &&
           curvedpool::centre({26, 9, 6}) == curvedpool::Point{25, 10}));
    CHECK((curvedpool::patternWall({26, 9, 2}) == std::array<float, 4>{25, 8, 25, 9} &&
           curvedpool::patternWall({26, 9, 4}) == std::array<float, 4>{27, 8, 26, 8} &&
           curvedpool::patternWall({26, 9, 6}) == std::array<float, 4>{27, 10, 27, 9}));
    CHECK((curvedpool::turn({26, 9, 2}) == 0.0f));
    for (const int direction : {0, 2, 4, 6}) {
        // The walls behind a curve follow on from one another, each with the pool on its right.
        const auto walls = curvedpool::wallsBehind({26, 9, direction});
        const auto middle = curvedpool::centre({26, 9, direction});
        for (std::size_t k = 0; k < 4; ++k) {
            const auto& w = walls[k];
            CHECK((w[2] - w[0]) * (middle[1] - w[1]) - (w[3] - w[1]) * (middle[0] - w[0]) < 0);
            CHECK(k == 0 || (walls[k - 1][2] == w[0] && walls[k - 1][3] == w[1]));
        }
    }
    // Points of the curved wall's model: its two ends and its middle.
    CHECK(std::fabs(curvedpool::alongWall(-0.925f, -1)) < 0.01f && std::fabs(curvedpool::alongWall(1, 0.925f) - 1) < 0.01f);
    CHECK(std::fabs(curvedpool::alongWall(-0.353f, 0.364f) - 0.5f) < 0.01f);
    // Of the 2 by 2 block, only the corner outside the circle is left: 4 - pi square tiles.
    float left = 0;
    const curvedpool::Polygon block{{25, 8}, {27, 8}, {27, 10}, {25, 10}};
    for (const auto& piece : curvedpool::outside(block, corners)) {
        for (std::size_t k = 1; k + 1 < piece.size(); ++k) {
            const auto &a = piece[0], &b = piece[k], &d = piece[k + 1];
            left += std::fabs((b[0] - a[0]) * (d[1] - a[1]) - (d[0] - a[0]) * (b[1] - a[1])) / 2;
        }
    }
    CHECK(std::fabs(left - (4 - kPi)) < 0.01f);
    // A tile away from the corner is kept whole.
    const curvedpool::Polygon away{{20, 8}, {21, 8}, {21, 9}, {20, 9}};
    const auto whole = curvedpool::outside(away, corners);
    CHECK(whole.size() == 1 && whole[0].size() == 4);
    CHECK((curvedpool::byTile(corners).size() == 4 && curvedpool::byTile(corners).contains({25, 8})));
}

// G001 Lot 19's sun on the pool floor: one pattern on tiles (24, 7), (24, 8), (25, 7) and (25, 8), saved
// with turns 1, 2, 8 and 4. Its texture holds a quarter of the sun with the middle at its (1, 1)
// corner, so each tile must put that corner at the tiles' shared point (25, 8).
void floorTurnsLayTheSunWhole() {
    using ts2::scene::floorTurnSteps;
    using ts2::scene::turnedFloorPoint;
    CHECK(floorTurnSteps(1) == 0 && floorTurnSteps(2) == 3 && floorTurnSteps(4) == 2 && floorTurnSteps(8) == 1 && floorTurnSteps(0) == 0);
    const struct {
        float x, y;
        int nibble;
    } tiles[] = {{24, 7, 1}, {24, 8, 2}, {25, 7, 8}, {25, 8, 4}};
    for (const auto& t : tiles) {
        const auto p = turnedFloorPoint({25, 8}, {t.x + 0.5f, t.y + 0.5f}, floorTurnSteps(t.nibble));
        // The texture point's place in its tile: the far corner (1, 1) in both of the texture's axes.
        CHECK(std::fabs(p[0] - (t.x + 1)) < 1e-6f && std::fabs(p[1] - (t.y + 1)) < 1e-6f);
    }
}

void poolWaterHasTheGamesDepthLayers() {
    using namespace ts2::scene;
    // A one-tile pool: open ground over a floor on the level below.
    ts2::content::Lot lot;
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = -1;
    ts2::array3d::Array3D floors, surface;
    floors.width = floors.height = surface.width = surface.height = 1;
    floors.levels = surface.levels = 2;
    floors.elementSize = 8;
    surface.elementSize = 4;
    floors.elements = {1, 0, 1, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    surface.elements = {1, 1, 1, 1, 0, 0, 0, 0};
    lot.grids.emplace(ts2::content::kFloorGridInstance, floors);
    lot.grids.emplace(ts2::content::kSurfaceGridInstance, surface);
    CHECK(poolwater::waterQuarters(lot).size() == 4);
    lot.grids.at(ts2::content::kSurfaceGridInstance).elements[4] = 1;  // ground over one quarter
    CHECK(poolwater::waterQuarters(lot).size() == 3);
    lot.curvedPools.push_back({1, 1, 0});  // the tile is a curved corner's: water under its floor too
    CHECK(poolwater::waterQuarters(lot).size() == 4);

    // A pool three tiles square, level ground: 0.75, 1.5, 2.25 down. Clear on the wall, faint beside it.
    std::vector<poolwater::Quarter> quarters;
    for (int x = 0; x < 3; ++x) {
        for (int y = 0; y < 3; ++y) {
            for (int q = 0; q < 4; ++q) {
                quarters.push_back({x, y, q});
            }
        }
    }
    const auto layers = poolwater::depthLayers(quarters, [](float, float) { return 0.0f; });
    CHECK(layers[0].opacity == 0.2f && layers[1].opacity == 0.2f && layers[2].opacity == 0.5f);
    CHECK(layers[0].indices.size() == 36 * 3 && layers[0].alphas.size() == 16 + 9);
    auto alphaAt = [&](const poolwater::Layer& l, float x, float y) {
        for (std::size_t i = 0; i < l.alphas.size(); ++i) {
            if (l.positions[i * 3] == x && l.positions[i * 3 + 1] == y) return l.alphas[i];
        }
        return -1.0f;
    };
    CHECK(alphaAt(layers[2], 0, 0) == 0.0f && alphaAt(layers[2], 0.5f, 0.5f) == 0.09f);
    CHECK(alphaAt(layers[2], 1.5f, 1.5f) == 0.27f && alphaAt(layers[2], 1, 1) == 0.27f);
    CHECK(layers[0].positions[2] == -0.75f && layers[2].positions[2] == -2.25f);
}

// The surface: per quarter 8 triangles on 9 points, shared points once. The water lies 2.75 above the
// level below the ground: with the ground at 0.375, the water is at 0.125.
void poolWaterHasTheGamesSurface() {
    namespace poolwater = ts2::scene::poolwater;
    CHECK(poolwater::surfaceHeight(-2.625f) == 0.125f);
    const auto one = poolwater::surface({{0, 0, 0}}, [](float, float) { return 0.5f; });
    CHECK(one.positions.size() == 9 * 3 && one.indices.size() == 24);
    // The outer edge (x = 0, from y 1 to 0) in four steps, the centre, and every point at the water's height.
    auto has = [&](float x, float y) {
        for (std::size_t i = 0; i < one.positions.size(); i += 3) {
            if (one.positions[i] == x && one.positions[i + 1] == y && one.positions[i + 2] == 0.5f) return true;
        }
        return false;
    };
    CHECK(has(0, 1) && has(0, 0.75f) && has(0, 0.5f) && has(0, 0.25f) && has(0, 0) && has(0.5f, 0.5f) && has(0.25f, 0.5f));
    // The first triangle turns counter-clockwise seen from above.
    auto at = [&](std::uint32_t i) { return std::array<float, 2>{one.positions[i * 3], one.positions[i * 3 + 1]}; };
    const auto a = at(one.indices[0]), b = at(one.indices[1]), c = at(one.indices[2]);
    CHECK((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) > 0);
    // A whole tile shares its corners and the centre between its quarters.
    std::vector<poolwater::Quarter> tile{{0, 0, 0}, {0, 0, 1}, {0, 0, 2}, {0, 0, 3}};
    CHECK(poolwater::surface(tile, [](float, float) { return 0.0f; }).positions.size() < 4 * 9 * 3);
}

// The packs are found in both installation layouts: the Ultimate Collection's folders named after
// their packs, and the Legacy Collection's EP1-EP9 and SP1-SP8 (where Mansion & Garden is EP9).
// The skin drawn under clothes is the Sim's own skin outfit, as the game shows it: its bare
// top under a body outfit, its bare bottom under a top and bottom. Nothing when it has none.
void skinUnderClothesNames() {
    ts2::scene::SimLook look;
    CHECK(ts2::scene::skinUnderClothes(look).empty());
    look.skinTop = "emtopnaked_nude_s5";
    look.skinBottom = "cubottomnaked_nude_s1";
    CHECK(ts2::scene::skinUnderClothes(look) == "emtopnaked_nude_s5");
    CHECK(ts2::scene::skinUnderClothes(look, true) == "cubottomnaked_nude_s1");
}

// A joint the animation doesn't move is posed with the mesh's own rest place for it, under its posed
// parent. Long hair turns its hair joints further than the skeleton does.
void unanimatedJointsKeepTheMeshRest() {
    using ts2::scene::Transform;
    ts2::scene::Rig rig;
    rig.nodes.push_back({"head", -1, {0, 0, 1}, {0, 0, 0, 1}});
    rig.nodes.push_back({"f_hair", 0, {0, 0, 0}, {0.70710678f, 0, 0, 0.70710678f}});  // a quarter turn about x
    std::vector<Transform> world;
    ts2::scene::poseRig(rig, nullptr, 0, world);
    ts2::scene::Mesh mesh;
    mesh.skin.push_back({"f_hair", Transform{}, Transform{}, Transform::of({0, 0, 0}, {1, 0, 0, 0})});  // a half turn
    mesh.skin.push_back({"f_hair", Transform{}, Transform{}, std::nullopt});
    std::vector<Transform> out;
    ts2::scene::skinMatrices(mesh, {1, 1}, rig, nullptr, world, out);
    CHECK(out.size() == 2);
    float own[3] = {0, 1, 0}, skeleton[3] = {0, 1, 0};
    out[0].apply(own, true);
    out[1].apply(skeleton, true);
    CHECK(std::abs(own[1] + 1) < 1e-5f && std::abs(own[2] - 1) < 1e-5f);
    CHECK(std::abs(skeleton[1]) < 1e-5f && std::abs(skeleton[2] - 2) < 1e-5f);
}

void addedPrimitivesStayStill() {
    using ts2::scene::Transform;
    ts2::scene::Rig rig;
    rig.nodes.push_back({"pipe_rot", -1, {0, 0, 1}, {0, 0, 0, 1}});
    std::vector<Transform> world;
    ts2::scene::poseRig(rig, nullptr, 0, world);
    ts2::scene::Primitive snow;
    snow.positions = {0, 0, 0, 1, 0, 0};
    ts2::scene::Mesh mesh;
    CHECK(ts2::scene::addStillPrimitives(mesh, {snow}));
    CHECK(mesh.skin.empty() && mesh.primitives.size() == 1 && mesh.primitives[0].joints.empty());
    mesh.skin.push_back({"pipe_rot", Transform{}, Transform{}, std::nullopt});
    CHECK(ts2::scene::addStillPrimitives(mesh, {snow}));
    CHECK(mesh.skin.size() == 2 && mesh.primitives.size() == 2);
    CHECK((mesh.primitives[1].joints == std::vector<std::uint8_t>{1, 255, 255, 255, 1, 255, 255, 255}));
    CHECK((mesh.primitives[1].weights == std::vector<float>{1, 0, 0, 0, 1, 0, 0, 0}));
    std::vector<Transform> out;
    ts2::scene::skinMatrices(mesh, ts2::scene::skinNodes(mesh, rig), rig, nullptr, world, out);
    CHECK(out.size() == 2 && out[0].m != Transform{}.m && out[1].m == Transform{}.m);
    mesh.skin.resize(255);
    CHECK(!ts2::scene::addStillPrimitives(mesh, {snow}) && mesh.primitives.size() == 2);
}

ts2::scenegraph::ResourceNode hairModel(int kind, std::optional<float> limit0 = std::nullopt) {
    using ts2::scenegraph::DataValue;
    DataValue list;
    list.type = DataValue::Type::List;
    list.name = "tsDynamicsBehavior.s";
    const auto number = [&](const char* name, int v) {
        auto& d = list.items.emplace_back();
        d.type = DataValue::Type::Int;
        d.name = name;
        d.integer = v;
    };
    number("DynamicsBehaviorSkinType", 10);
    number("DynamicsBehaviorValue", kind);
    if (limit0) {
        auto& d = list.items.emplace_back();
        d.type = DataValue::Type::Float;
        d.name = "DynamicsBehaviorLimit0";
        d.floats = {*limit0};
    }
    ts2::scenegraph::ResourceNode model;
    model.nodes.resize(2);
    model.nodes[0].name = "b_hair";
    model.nodes[0].translation = {0, 0.06f, -0.1f};
    model.nodes[0].rotation = {-0.70710678f, 0, 0, 0.70710678f};
    model.nodes[0].extensions = {1};
    model.nodes[1].kind = ts2::scenegraph::SceneNode::Kind::DataList;
    model.nodes[1].dataList = std::make_shared<DataValue>(std::move(list));
    return model;
}

void hairJointsComeFromTheirLists() {
    using Kind = ts2::scene::HairJoint::Kind;
    const float degree = std::numbers::pi_v<float> / 180.0f;
    const auto joints = ts2::scene::hairJoints(hairModel(2));
    CHECK(joints.size() == 1 && joints[0].name == "b_hair" && joints[0].kind == Kind::Constraint);
    CHECK(std::abs(joints[0].high[1] - 4 * degree) < 1e-5f && std::abs(joints[0].high[2] - 20 * degree) < 1e-5f);
    CHECK(std::abs(joints[0].low[0] + 5 * degree) < 1e-5f && std::abs(joints[0].high[0] - 20 * degree) < 1e-5f);
    CHECK(std::abs(ts2::scene::hairJoints(hairModel(2, -30.0f))[0].low[0] + 30 * degree) < 1e-5f);
    CHECK(ts2::scene::hairJoints(hairModel(1, -0.01f))[0].low[0] == -0.01f);
    CHECK(ts2::scene::hairJoints(hairModel(-1)).empty() && ts2::scene::hairJoints(hairModel(7)).empty());
    CHECK(ts2::scene::hairJoints(hairModel(0, std::numeric_limits<float>::quiet_NaN())).empty());
}

// Hair swings within its limits, settles, and hangs at rest while the clock runs fast.
void hairSwingsWithTheHead() {
    using ts2::scene::Transform;
    ts2::scene::Rig rig;
    rig.nodes.push_back({"head_grip", -1, {0, 0, 1.6f}, {0, 0, 0, 1}});
    rig.nodes.push_back({"b_hair", 0, {0, 0.06f, -0.1f}, {-0.70710678f, 0, 0, 0.70710678f}});
    const auto joints = ts2::scene::hairJoints(hairModel(2));
    ts2::scene::Rig dog = rig;
    ts2::scene::wearHair(dog, "duskel", joints);
    CHECK(dog.hair.empty());
    ts2::scene::wearHair(rig, "cuSkel", joints);
    CHECK(rig.hair.size() == 1 && rig.hair[0].node == 1 && std::abs(rig.hair[0].arm - 0.12f) < 1e-6f);
    std::vector<Transform> world;
    ts2::scene::poseRig(rig, nullptr, 0, world);
    const auto rest = world[1].m;
    ts2::scene::HairMotion motion;
    float most = 0;
    for (int i = 0; i <= 300; ++i) {
        const float t = static_cast<float>(i) / 50.0f;
        ts2::scene::swingHair(rig, Transform::of({std::min(t, 1.0f) * 3, 0, 0}, {0, 0, 0, 1}), world, t, motion);
        for (std::size_t k = 0; k < 3; ++k) {
            const float s = motion.joints[0].shown[k];
            CHECK(s >= joints[0].low[k] - 1e-5f && s <= joints[0].high[k] + 1e-5f);
            most = std::max(most, std::abs(s));
        }
        if (i == 5) {
            CHECK(ts2::scene::hairSwings(motion));
            auto drawn = world;
            ts2::scene::placeHair(rig, motion, true, drawn);
            CHECK(std::abs(drawn[1].m[6] - rest[6]) < 1e-5f);
            ts2::scene::placeHair(rig, motion, false, drawn);
            CHECK(drawn[1].m != rest);
        }
    }
    CHECK(most > 0.01f);
    CHECK(std::abs(motion.joints[0].shown[0]) < 0.001f && std::abs(motion.joints[0].shown[2]) < 0.001f);
    CHECK(!ts2::scene::hairSwings(motion));
    ts2::scene::swingHair(rig, Transform::at(3, 0, 0, 0.2f), world, 6.016, motion);
    CHECK(ts2::scene::hairSwings(motion) && motion.joints[0].swing != (std::array<float, 3>{0, 0, 0}));
    int steps = 0;
    for (; ts2::scene::hairSwings(motion) && steps < 1000; ++steps) {
        ts2::scene::swingHair(rig, Transform::at(3, 0, 0, 0.2f), world, 6.016 + (steps + 1) * 0.016, motion);
    }
    CHECK(steps < 1000 && std::abs(motion.joints[0].shown[0]) < 0.01f);
    ts2::scene::swingHair(rig, Transform{}, world, 0.5, motion);
    CHECK(motion.ms == 500 && motion.joints[0].swing[0] == 0);
}

// The head in the pie menu follows the mouse at once, eases to look straight ahead when the mouse leaves
// the menu, and eases to it again when it comes back.
void pieHeadFollowsTheMouse() {
    constexpr float degree = 0.0174532925f;
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
    ts2::scene::PieHeadTurn turn;
    ts2::scene::turnPieHead(turn, std::array<float, 2>{0.5f, -3.0f}, 1000);
    CHECK(near(turn.across, 22.5f * degree) && near(turn.up, -27 * degree));
    ts2::scene::turnPieHead(turn, std::array<float, 2>{-1.0f, 1.0f}, 1016);
    CHECK(near(turn.across, -45 * degree) && near(turn.up, 27 * degree));
    // Away: the eyes look ahead at once, the head gives up 0.004 of the rest for each millisecond.
    ts2::scene::turnPieHead(turn, std::nullopt, 1032);
    const float after = -45 * degree * (1 - 17 * 0.004f);
    CHECK(turn.eyesAcross == 0 && near(turn.across, after));
    ts2::scene::turnPieHead(turn, std::nullopt, 1042);
    CHECK(near(turn.across, after * (1 - 10 * 0.004f)));
    for (int i = 0; i < 200; ++i) {
        ts2::scene::turnPieHead(turn, std::nullopt, 1042 + 16 * (i + 1));
    }
    CHECK(near(turn.across, 0) && near(turn.up, 0));
    // Back: it eases until it is within 0.1 radians of the mouse both ways, then follows at once.
    ts2::scene::turnPieHead(turn, std::array<float, 2>{1.0f, 0.0f}, 4300);
    CHECK(turn.returning && near(turn.across, 45 * degree * 58 * 0.004f));
    for (int i = 0; i < 60 && turn.returning; ++i) {
        ts2::scene::turnPieHead(turn, std::array<float, 2>{1.0f, 0.0f}, 4300 + 16 * (i + 1));
    }
    CHECK(!turn.returning && turn.across > 45 * degree - 0.1f);
    ts2::scene::turnPieHead(turn, std::array<float, 2>{0.9f, 0.0f}, 6000);
    CHECK(near(turn.across, 40.5f * degree));
}

void pieHeadPicksItsPoseAndFaces() {
    CHECK(ts2::scene::pieHeadPose(2, 0) == "p-CAS-clothingPose" && ts2::scene::pieHeadPose(3, 0) == "c-pose-neutral-stand");
    CHECK(ts2::scene::pieHeadPose(16, 0) == "a-pose-neutral-stand" && ts2::scene::pieHeadPose(32, 3) == "f-pose-neutral-stand");
    // A toddler's faces win over a zombie's, and those over a vampire's.
    CHECK(ts2::scene::pieHeadFaces(2, 1).size() == 6 && ts2::scene::pieHeadFaces(32, 0).size() == 6);
    CHECK(ts2::scene::pieHeadFaces(32, 5)[0].ends_with("zombieA") && ts2::scene::pieHeadFaces(32, 4)[1].ends_with("vampireB"));
}

// The head turns on its neck, over how its pose has it, and takes what hangs under it along.
void pieHeadShotTurnsTheHead() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"neck", -1, {0, 0, 1.5f}, {0, 0, 0, 1}});
    rig->nodes.push_back({"head", 0, {0, 0, 0.1f}, {0, 0, 0, 1}});
    rig->nodes.push_back({"b_hair", 1, {0, 0.1f, 0}, {0, 0, 0, 1}});
    ts2::scene::Scene scene;
    ts2::scene::Mesh mesh;
    mesh.skin.resize(3);
    scene.meshes.push_back(mesh);
    scene.instances.emplace_back().mesh = 0;
    ts2::scene::Actor actor;
    actor.rig = rig;
    actor.skinned.push_back({0, {0, 1, 2}, ts2::scene::kHairPart});
    ts2::scene::PieHeadView view;
    ts2::scene::turnPieHead(view.turn, std::array<float, 2>{1, 0}, 0);
    ts2::scene::PortraitShot shot;
    CHECK(ts2::scene::pieHeadShot(scene, actor, nullptr, 250, 370, {}, view, shot));
    CHECK(shot.joints.size() == 1 && shot.joints[0].second.size() == 3);
    // 45 degrees about y: the neck stays, the head turns where it is.
    const auto& head = shot.joints[0].second[1].m;
    CHECK(std::abs(shot.joints[0].second[0].m[0] - 1) < 1e-5f);
    CHECK(std::abs(head[0] - 0.70710678f) < 1e-5f && std::abs(head[2] - 0.70710678f) < 1e-5f && std::abs(head[11] - 1.6f) < 1e-5f);
    CHECK(std::abs(shot.joints[0].second[2].m[7] - 0.1f) < 1e-5f);
    rig->nodes.push_back({"glasses_grip", 1, {0, 0.1f, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"r_hand_grip", 0, {0, 0, 0}, {0, 0, 0, 1}});
    CHECK(ts2::scene::wornOnHead(*rig, 3) && !ts2::scene::wornOnHead(*rig, 4) && !ts2::scene::wornOnHead(*rig, -1));
    actor.held.push_back({7, 3, ts2::scene::Transform::at(0, 0, 0.1f, 0)});
    ts2::scene::PieHeadView worn;
    ts2::scene::turnPieHead(worn.turn, std::array<float, 2>{1, 0}, 0);
    CHECK(ts2::scene::pieHeadShot(scene, actor, nullptr, 250, 370, {}, worn, shot));
    CHECK(shot.worn.size() == 1 && shot.worn[0].first == 7);
    const auto& glasses = shot.worn[0].second.m;
    CHECK(std::abs(glasses[3] - 0.070710678f) < 1e-5f && std::abs(glasses[7] - 0.1f) < 1e-5f && std::abs(glasses[11] - 1.670710678f) < 1e-5f);
    actor.held.clear();
    // The camera stands twice as far off as the appearance editor's.
    const auto editor = ts2::scene::simViewCamera({0, 0, 1.6f}, 250, 370);
    CHECK(std::abs(shot.camera.eye[1] - 2 * editor.eye[1]) < 1e-4f);
    // A zombie leans its head, and a rig without a head has nothing to show.
    CHECK(ts2::scene::pieHeadShot(scene, actor, nullptr, 250, 370, {false, -0.25f}, view, shot));
    CHECK(shot.worn.empty());
    CHECK(std::abs(shot.joints[0].second[1].m[4] + 0.2474f) < 1e-3f);
    rig->nodes[1].name = "spine";
    CHECK(!ts2::scene::pieHeadShot(scene, actor, nullptr, 250, 370, {}, view, shot));
}

// The head turns so that the eye (head_grip, up the head's Y) looks along the head's Z through the
// target, its X square to the target and the pole, whatever its parent's turn.
void headAimsItsEyeAtTheTarget() {
    using ts2::scene::Transform;
    ts2::scene::Rig rig;
    rig.nodes.push_back({"neck", -1, {0, 0, 1.5f}, {0, 0, 0.70710678f, 0.70710678f}});  // a quarter turn about z
    rig.nodes.push_back({"head", 0, {0, 0, 0.1f}, {0, 0, 0, 1}});
    rig.nodes.push_back({"head_grip", 1, {0, 0.075f, 0}, {0, 0, 0, 1}});
    const auto chain = ts2::scene::headChain(rig);
    CHECK(chain.head == 1 && chain.grip == 2);
    std::vector<Transform> local(3), world(3);
    for (std::size_t i = 0; i < 3; ++i) {
        local[i] = Transform::of(rig.nodes[i].translation, rig.nodes[i].rotation);
    }
    ts2::scene::placeRig(rig, local, world);
    const std::array<float, 3> target{1, 2, 1.7f}, pole{0, 0, 2.6f};
    CHECK(ts2::scene::aimHead(rig, chain, target, pole, local, world));
    ts2::scene::placeRig(rig, local, world);
    const auto& h = world[1].m;
    const auto& g = world[2].m;
    // From the eye along the head's Z to the target.
    const float to[3] = {target[0] - g[3], target[1] - g[7], target[2] - g[11]};
    const float along = to[0] * h[2] + to[1] * h[6] + to[2] * h[10];
    CHECK(along > 0);
    CHECK(std::abs(to[0] - along * h[2]) < 1e-4f && std::abs(to[1] - along * h[6]) < 1e-4f && std::abs(to[2] - along * h[10]) < 1e-4f);
    // X square to the head-target and head-pole lines.
    const float t[3] = {target[0] - h[3], target[1] - h[7], target[2] - h[11]}, p[3] = {pole[0] - h[3], pole[1] - h[7], pole[2] - h[11]};
    CHECK(std::abs(t[0] * h[0] + t[1] * h[4] + t[2] * h[8]) < 1e-4f && std::abs(p[0] * h[0] + p[1] * h[4] + p[2] * h[8]) < 1e-4f);
    // Y leans to the pole.
    CHECK(p[0] * h[1] + p[1] * h[5] + p[2] * h[9] > 0);
    // Too close to the eye: nothing to do.
    CHECK(!ts2::scene::aimHead(rig, chain, {h[3], h[7] + 0.01f, h[11]}, pole, local, world));
}

void petHeadsAimTheirNose() {
    using ts2::scene::Transform;
    for (const float eye : {0.075f, -0.075f}) {
        ts2::scene::Rig rig;
        rig.nodes.push_back({"spine2", -1, {0, 0, 0.4f}, {0, 0, 0.70710678f, 0.70710678f}});
        rig.nodes.push_back({"neck0", 0, {0, 0.1f, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"neck1", 1, {0, 0.1f, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"head", 2, {0, 0.1f, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"head_grip", 3, {0, 0.05f, eye}, {0, 0, 0, 1}});
        const auto chain = ts2::scene::headChain(rig);
        CHECK(chain.pet && chain.head == 3 && chain.grip == 4);
        const auto neck = ts2::scene::spineChain(rig, chain);
        CHECK(neck.count == 2 && neck.joints[0] == 1 && neck.joints[1] == 2);
        rig.nodes[4].translation[1] = 0;
        std::vector<Transform> local(5), world(5);
        for (std::size_t i = 0; i < 5; ++i) {
            local[i] = Transform::of(rig.nodes[i].translation, rig.nodes[i].rotation);
        }
        ts2::scene::placeRig(rig, local, world);
        const std::array<float, 3> target{-1.5f, 0.6f, 0.9f}, pole{-0.3f, 0, 1.4f};
        CHECK(ts2::scene::aimHead(rig, chain, target, pole, local, world));
        ts2::scene::placeRig(rig, local, world);
        const auto& h = world[3].m;
        const auto& g = world[4].m;
        const float to[3] = {target[0] - g[3], target[1] - g[7], target[2] - g[11]};
        const float along = to[0] * h[1] + to[1] * h[5] + to[2] * h[9];
        CHECK(along > 0);
        CHECK(std::abs(to[0] - along * h[1]) < 1e-4f && std::abs(to[1] - along * h[5]) < 1e-4f && std::abs(to[2] - along * h[9]) < 1e-4f);
        const float p[3] = {pole[0] - h[3], pole[1] - h[7], pole[2] - h[11]};
        CHECK(p[0] * h[2] + p[1] * h[6] + p[2] * h[10] > 0);
        const float across = h[0] * (h[5] * h[10] - h[6] * h[9]) - h[1] * (h[4] * h[10] - h[6] * h[8]) + h[2] * (h[4] * h[9] - h[5] * h[8]);
        CHECK(std::abs(across - 1) < 1e-4f);
    }
}

// A look's direction as angles, forward +Z and up +Y, clamped to the head's cone.
void lookAnglesClampToTheCone() {
    constexpr float degree = 3.14159265f / 180;
    auto a = ts2::sim::lookAngles({1, 0, 1});
    CHECK(std::abs(a.yaw - 45 * degree) < 1e-5f && std::abs(a.pitch) < 1e-6f);
    CHECK(!ts2::sim::clampLook(a));
    a = ts2::sim::lookAngles({0, -2, 1});  // well down
    CHECK(a.pitch > 36 * degree && ts2::sim::clampLook(a) && std::abs(a.pitch - 36 * degree) < 1e-6f);
    a = ts2::sim::lookAngles({-1, 1, -1});  // behind, up and to the other side
    CHECK(ts2::sim::clampLook(a) && std::abs(a.yaw + 70 * degree) < 1e-6f && a.pitch < 0);
    a = ts2::sim::lookAngles({-1, 1, 0}, true);
    CHECK(std::abs(a.yaw - 45 * degree) < 1e-5f && std::abs(a.pitch) < 1e-6f);
    a = ts2::sim::lookAngles({0, 1, -1}, true);
    CHECK(std::abs(a.pitch - 45 * degree) < 1e-5f && std::abs(a.yaw) < 1e-6f);
}

void aLookStartsOnlyInsideTheCone() {
    constexpr float degree = 3.14159265f / 180;
    ts2::sim::LookPose p;
    p.head = {1, 2, 3};
    const auto towards = [&](float yaw, float up) {
        p.target = {1 + std::sin(yaw * degree), 2 + up, 3 + std::cos(yaw * degree)};
        return ts2::sim::insideLookCone(p);
    };
    CHECK(towards(0, 0) && towards(69, 0) && towards(-69, 0) && !towards(71, 0) && !towards(180, 0));
    CHECK(towards(0, 1) && !towards(0, 1.5f) && !towards(0, -1));
    p.headRest = {0, std::sin(20 * degree), 0, std::cos(20 * degree)};
    CHECK(towards(100, 0) && !towards(-40, 0));
    p.neck = {0, std::sin(-20 * degree), 0, std::cos(-20 * degree)};
    CHECK(towards(69, 0) && !towards(100, 0));
}

namespace look {

using ts2::sim::LookController;
constexpr float degree = 3.14159265f / 180;

// A look turning at 80 degrees a second, held `holdMs` (negative: forever).
ts2::sim::LookRequest request(int id, double start, float holdMs) {
    ts2::sim::LookRequest r;
    r.id = id;
    r.startMs = start;
    r.towards = r.away = 80 * degree;
    r.remainingMs = holdMs;
    r.forever = holdMs < 0;
    return r;
}
// A target 1 m away, `yawDegrees` toward +X from straight ahead (+Z).
ts2::sim::LookPose pose(float yawDegrees) {
    ts2::sim::LookPose p;
    p.target = {std::sin(yawDegrees * degree), 0, std::cos(yawDegrees * degree)};
    p.rootTurn = {0, 0.70710678f, 0.70710678f, 0};
    return p;
}
// When each state came, stepping 33 ms frames up to `untilMs`.
std::vector<LookController::Change> run(LookController& c, const ts2::sim::LookPose& p, double fromMs, double untilMs,
                                        std::vector<float>* weights = nullptr) {
    std::vector<LookController::Change> changes;
    for (double now = fromMs; now <= untilMs; now += 33) {
        c.update(now, p, changes);
        if (weights != nullptr) {
            weights->push_back(c.current() ? c.current()->weightAt(now) : 0.0f);
        }
    }
    return changes;
}

} // namespace look

// A look turns the head over about 30 degrees' worth of time at its speed whatever its size under
// 30 degrees, the head IK coming in over half of it. It holds for its duration, then turns back as
// the IK goes out, and is done.
void lookTurnsHoldsAndTurnsBack() {
    using namespace look;
    LookController c;
    c.begin(request(1, 0, 1500));
    std::vector<float> weights;
    const auto changes = run(c, pose(20), 0, 3000, &weights);
    CHECK(changes.size() == 4);
    CHECK(changes[0].state == ts2::sim::kLookTurningTo && changes[0].atMs == 0);
    CHECK(changes[1].state == ts2::sim::kLookHolding && changes[1].atMs > 350 && changes[1].atMs < 480);
    CHECK(changes[2].state == ts2::sim::kLookTimeUp);
    CHECK(changes[2].atMs - changes[1].atMs > 1450 && changes[2].atMs - changes[1].atMs < 1560);
    CHECK(changes[3].state == ts2::sim::kLookDone && changes[3].atMs - changes[2].atMs > 330 && changes[3].atMs - changes[2].atMs < 450);
    CHECK(c.current() == nullptr);
    // In by 187.5 ms: 0.001 at the start, about 0.35 at 66 ms, whole from 198 ms.
    CHECK(std::abs(weights[2] - (0.001f + 0.999f * 66 / 187.5f)) < 0.01f && weights[6] == 1);
    // The target lies along the look at the target's distance, the pole a metre up the head from the eye.
    LookController held;
    held.begin(request(2, 0, -1));
    run(held, pose(20), 0, 1000);
    const auto t = held.target(), p = pose(20).target;
    CHECK(std::abs(t[0] - p[0]) < 1e-3f && std::abs(t[1] - p[1]) < 1e-3f && std::abs(t[2] - p[2]) < 1e-3f);
    CHECK(std::abs(held.pole()[1] - 1) < 1e-5f);
}

// A look "including Spine" turns the upper body 10 degrees less than the head looks, and settles.
// Without the flag the body stays straight.
void looksIncludingTheSpineTurnTheBody() {
    using namespace look;
    const auto drawn = [](const LookController& c, float yawDegrees) {
        auto p = pose(yawDegrees);
        const float half = 0.5f * c.spineYaw() * (0.2f + 0.08f + 0.05f + 0.1f);
        p.neck = {0, std::sin(half), 0, std::cos(half)};
        return p;
    };
    const auto settle = [&](LookController& c, float yawDegrees, bool* slow) {
        std::vector<LookController::Change> changes;
        float last = 0;
        for (double now = 0; now <= 3000; now += 33) {
            c.update(now, drawn(c, yawDegrees), changes);
            if (slow != nullptr) {
                *slow = *slow && std::abs(c.spineYaw() - last) <= 33 * 80 * degree * 0.001f + 1e-5f;
            }
            last = c.spineYaw();
        }
    };
    auto r = request(1, 0, -1);
    r.spine = true;
    LookController c;
    c.begin(r);
    std::vector<LookController::Change> changes;
    c.update(0, pose(40), changes);
    CHECK(c.spineYaw() == 0);  // not on the look's first update
    bool slow = true;
    settle(c, 40, &slow);
    CHECK(slow);
    CHECK(std::abs(c.spineYaw() - 30 * degree) < 0.1f * degree);
    // Close to straight ahead, the dead zone turns the body the other way.
    LookController ahead;
    ahead.begin(r);
    settle(ahead, 5, nullptr);
    CHECK(std::abs(ahead.spineYaw() + 5 * degree) < 0.1f * degree);
    r.spine = false;
    LookController plain;
    plain.begin(r);
    settle(plain, 40, nullptr);
    CHECK(plain.spineYaw() == 0);
}

void petLooksTurnTheirNeck() {
    using namespace look;
    const auto held = [](float yawDegrees, float up, bool spine) {
        auto r = request(1, 0, -1);
        r.spine = spine;
        LookController c;
        c.begin(r);
        std::vector<LookController::Change> changes;
        ts2::sim::LookPose p;
        p.pet = true;
        p.target = {-std::sin(yawDegrees * degree), std::cos(yawDegrees * degree), up};
        for (double now = 0; now <= 3000; now += 33) {
            const float half = 0.5f * c.spineYaw() * (0.2f + 0.08f);
            p.neck = {0, 0, std::sin(half), std::cos(half)};
            c.update(now, p, changes);
        }
        CHECK(c.current() != nullptr && c.current()->state == ts2::sim::kLookHolding);
        const auto t = c.target();
        CHECK(std::abs(t[0] - p.target[0]) < 1e-3f && std::abs(t[1] - p.target[1]) < 1e-3f && std::abs(t[2] - p.target[2]) < 1e-3f);
        CHECK(std::abs(c.pole()[2] - 1) < 1e-5f);
        return c.spineYaw() / degree;
    };
    CHECK(std::abs(held(40, 0.3f, true) - 30) < 0.1f);
    CHECK(std::abs(held(-40, -0.3f, true) + 30) < 0.1f);
    CHECK(held(5, 0, true) == 0 && held(-5, 0, true) == 0);
    CHECK(held(40, 0.3f, false) == 0);
}

void hurriedLooksTurnFasterAndHoldLonger() {
    using namespace look;
    auto r = request(1, 0, 1500);
    LookController fixed;
    fixed.begin(r);
    run(fixed, pose(20), 0, 33);
    fixed.hurry(3);
    CHECK(fixed.current() != nullptr && fixed.current()->towards == r.towards && fixed.current()->remainingMs == 1500);
    r.hurryRate = 1;
    LookController c;
    c.begin(r);
    run(c, pose(20), 0, 33);
    c.hurry(3);
    c.hurry(3);
    CHECK(c.current() != nullptr && std::abs(c.current()->towards - 3 * r.towards) < 1e-4f && std::abs(c.current()->away - 3 * r.away) < 1e-4f);
    CHECK(c.current() != nullptr && c.current()->remainingMs == 4500);
}

// A newer look cancels the one followed, STOP turns the head back, and a target outside the cone
// ends the look once the head reaches the cone's edge.
void looksAreReplacedStoppedAndEndAtTheCone() {
    using namespace look;
    LookController c;
    c.begin(request(1, 0, -1));
    run(c, pose(20), 0, 600);
    c.begin(request(2, 610, -1));
    auto changes = run(c, pose(-20), 610, 620);
    CHECK(changes.size() >= 2 && changes[0].request == 1 && changes[0].state == ts2::sim::kLookCancelled);
    CHECK(changes[1].request == 2 && changes[1].state == ts2::sim::kLookTurningTo);
    c.stop(700, 80 * degree);
    changes = run(c, pose(-20), 709, 2000);
    CHECK(!changes.empty() && changes[0].request == 2 && changes[0].state == ts2::sim::kLookEndedEarly);
    CHECK(changes.back().state == ts2::sim::kLookCancelled && c.current() == nullptr);
    LookController behind;
    behind.begin(request(3, 0, -1));
    changes = run(behind, pose(120), 0, 3000);
    CHECK(changes.size() >= 3 && changes[1].state == ts2::sim::kLookEndedEarly);
}

// A Sim's censorship flags pick the boxes its blocks cover, taken from its joints' hulls where they are posed.
void censorFlagsPickTheBoxes() {
    using ts2::scene::Transform;
    ts2::scene::Scene scene;
    const auto wear = [&](std::uint32_t part, std::initializer_list<const char*> joints) {
        auto& mesh = scene.meshes.emplace_back();
        for (const char* joint : joints) {
            auto& hull = mesh.pick.emplace_back();
            // Two corners of a box one unit each way round the joint, which rests ten units up.
            // The last point is in no triangle, as in some custom meshes, and doesn't count.
            hull.positions = {-1, -1, 9, 1, 1, 11, 900, 0, 10};
            hull.indices = {0, 1, 1};
            hull.joints.assign(12, static_cast<std::uint8_t>(mesh.skin.size()));
            mesh.skin.push_back({joint, Transform::at(0, 0, -10, 0), Transform{}, {}});
        }
        scene.instances.emplace_back().mesh = static_cast<int>(scene.meshes.size()) - 1;
        scene.actors[0].skinned.push_back({scene.instances.size() - 1, {}, part});
        return scene.instances.size() - 1;
    };
    scene.actors.emplace_back();
    const auto body = wear(ts2::scene::kBodyPart, {"pelvis", "spine1", "head", "l_hand", "r_foot"});
    ts2::scene::ScenePose pose;
    // Posed, the joints stand at these places, and the Sim a hundred units along x.
    const auto posed = [](float x, float z) { return Transform::at(x, 0, z, 0) * Transform::at(0, 0, -10, 0); };
    pose.joints.push_back({body, {posed(0, 20), posed(0, 30), posed(0, 40), posed(5, 25), posed(0, 10)}});
    pose.places.push_back({body, Transform::at(100, 0, 0, 0)});
    auto& sim = scene.actors[0];
    const auto is = [](const ts2::scene::CensorBox& b, std::array<float, 3> low, std::array<float, 3> high) {
        bool same = true;
        for (std::size_t k = 0; k < 3; ++k) {
            same = same && std::abs(b.low[k] - low[k]) < 1e-3f && std::abs(b.high[k] - high[k]) < 1e-3f;
        }
        return same;
    };
    CHECK(ts2::scene::censorBoxes(scene, pose).empty());
    // A male Sim's hips: wider than the hull and as tall. His chest is never covered.
    sim.censor = ts2::scene::kCensorPelvis | ts2::scene::kCensorChest;
    auto boxes = ts2::scene::censorBoxes(scene, pose);
    CHECK(boxes.size() == 1 && boxes[0].instance == body && is(boxes[0], {98.4f, -1.6f, 19}, {101.6f, 1.6f, 21}));
    // A female Sim's hips and chest share a box.
    sim.censorFemale = true;
    boxes = ts2::scene::censorBoxes(scene, pose);
    CHECK(boxes.size() == 1 && is(boxes[0], {99, -1, 19}, {101, 1, 30.75f}));
    sim.censor = ts2::scene::kCensorChest;
    boxes = ts2::scene::censorBoxes(scene, pose);
    CHECK(boxes.size() == 1 && is(boxes[0], {99, -1, 29.35f}, {101, 1, 30.75f}));
    // The head, the hands and the feet have a box each. This Sim has no right hand to cover.
    sim.censor = ts2::scene::kCensorHead | ts2::scene::kCensorLeftHand | ts2::scene::kCensorRightHand | ts2::scene::kCensorRightFoot;
    boxes = ts2::scene::censorBoxes(scene, pose);
    CHECK(boxes.size() == 3 && is(boxes[0], {99, -1, 39}, {101, 1, 41}) && is(boxes[1], {104, -1, 24}, {106, 1, 26}));
    // The last flag covers all of it in one box.
    sim.censor = ts2::scene::kCensorWhole;
    boxes = ts2::scene::censorBoxes(scene, pose);
    CHECK(boxes.size() == 1 && is(boxes[0], {99, -1, 9}, {106, 1, 41}));
    // A part that isn't posed has no box.
    pose.joints.clear();
    CHECK(ts2::scene::censorBoxes(scene, pose).empty());
}

// A lot object's actor poses every joint from its own model's rig, which holds the joints as the
// lot saved them: its instance gets those joints and the actor's place, and no rig nodes.
void objectActorsPoseEveryJointFromTheirRig() {
    using ts2::scene::Transform;
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 1}, {0, 0, 0, 1}});
    rig->nodes.push_back({"door", 0, {0, 0, 0}, {0.70710678f, 0, 0, 0.70710678f}});  // a quarter turn about x
    ts2::scene::Scene scene;
    auto& mesh = scene.meshes.emplace_back();
    mesh.skin.push_back({"door", Transform{}, Transform{}, Transform::of({0, 0, 0}, {1, 0, 0, 0})});  // the model's own rest
    scene.instances.emplace_back().mesh = 0;
    auto& actor = scene.objectActors.emplace_back();
    actor.object = 5;
    actor.rig = rig;
    actor.skinned.push_back({0, {1}});
    actor.place = Transform::at(1, 2, 3, 0);
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(pose.joints.size() == 1 && pose.joints[0].first == 0 && pose.joints[0].second.size() == 1);
    CHECK(pose.places.size() == 1 && pose.places[0].second.m == actor.place.m);
    CHECK(pose.nodes.empty() && pose.held.contains(5));
    float p[3] = {0, 1, 0};
    pose.joints[0].second[0].apply(p, true);
    CHECK(std::abs(p[1]) < 1e-5f && std::abs(p[2] - 2) < 1e-5f);
}

void savedSimsStartInTheirSavedPose() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"auskel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"root_trans", 0, {0, 0, 1}, {0, 0, 0, 1}});
    rig->nodes.push_back({"spine0", 1, {0, 0, 0.5f}, {0, 0, 0, 1}});
    ts2::scene::Scene scene;
    auto& sim = scene.actors.emplace_back();
    sim.object = 6;
    sim.rig = rig;
    sim.clips.emplace_back().layer = -1;
    sim.savedJoints = {{"Root_Trans", {-0.5f, -1, 0.75f}, {0, 0, 0, 1}}, {"spine0", {std::nanf(""), 0, 0}, {0, 0, 0, 1}}, {"other", {9, 9, 9}, {0, 0, 0, 1}}};
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    ts2::scene::poseActors(scene, 1, pose);
    CHECK(pose.nodes.size() == 1 && pose.nodes[0].second.size() == 3);
    float p[3] = {0, 0, 0};
    pose.nodes.at(0).second.at(2).apply(p, true);
    CHECK(std::abs(p[0] + 0.5f) < 1e-5f && std::abs(p[1] + 1) < 1e-5f && std::abs(p[2] - 1.25f) < 1e-5f);
}

void savedTeensKeepTheirBodyStretch() {
    ts2::scene::Rig plain;
    plain.nodes.push_back({"auskel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    plain.nodes.push_back({"root_trans", 0, {0, 0, 1}, {0, 0, 0, 1}});
    plain.nodes.push_back({"l_calf", 1, {0, 0.5f, 0}, {0, 0, 0, 1}});
    plain.nodes.push_back({"l_foot", 2, {0, 0.4f, 0}, {0, 0, 0, 1}});
    plain.nodes[1].stretchAxis = 2;
    const auto rig = std::make_shared<ts2::scene::Rig>(ts2::scene::stretched(plain, 0.94f));
    for (const float written : {1.0f, 0.94f}) {
        ts2::scene::Scene scene;
        auto& sim = scene.actors.emplace_back();
        sim.object = 6;
        sim.rig = rig;
        sim.clips.emplace_back().layer = -1;
        for (const auto& node : plain.nodes) {
            sim.savedJoints.push_back({node.name, ts2::scene::stretchedPlace(node, node.translation, 1, written), node.rotation});
        }
        ts2::scene::ScenePose pose;
        ts2::scene::poseActors(scene, 0, pose);
        CHECK(pose.nodes.size() == 1 && pose.nodes[0].second.size() == 4);
        float p[3] = {0, 0, 0};
        pose.nodes.at(0).second.at(3).apply(p, true);
        CHECK(std::abs(p[1] - 0.9f * 0.94f) < 1e-5f && std::abs(p[2] - 0.94f) < 1e-5f);
    }
}

void agedSimsLeaveTheirYoungerBonesBehind() {
    const auto body = [](float leg) {
        ts2::scene::Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"root_trans", 0, {0, 0, 1}, {0, 0, 0, 1}});
        rig.nodes.push_back({"l_calf", 1, {0, leg, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"l_foot", 2, {0, leg, 0}, {0, 0, 0, 1}});
        return std::make_shared<const ts2::scene::Rig>(std::move(rig));
    };
    const auto child = body(0.3f), grown = body(0.5f);
    const auto legs = [](const ts2::scene::ScenePose& pose) {
        float p[3] = {0, 0, 0};
        pose.nodes.at(0).second.at(3).apply(p, true);
        return p[1];
    };
    ts2::scene::Scene scene;
    auto& sim = scene.actors.emplace_back();
    sim.object = 6;
    sim.clips.emplace_back().layer = -1;
    for (const auto& node : child->nodes) {
        sim.savedJoints.push_back({node.name, node.translation, node.rotation});
    }
    sim.rig = child;
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(std::abs(legs(pose) - 0.6f) < 1e-5f);
    sim.rig = grown;
    ts2::scene::poseActors(scene, 1, pose);
    ts2::scene::poseActors(scene, 2, pose);
    CHECK(std::abs(legs(pose) - 1.0f) < 1e-5f);
    ts2::scene::ScenePose loaded;
    ts2::scene::poseActors(scene, 0, loaded);
    CHECK(std::abs(legs(loaded) - 1.0f) < 1e-5f);
}

void loadedPosesCountOnlyOnce() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"root_trans", 0, {0, 0, 1}, {0, 0, 0, 1}});
    ts2::scene::Scene scene;
    auto& sim = scene.actors.emplace_back();
    sim.object = 6;
    sim.rig = rig;
    sim.clips.emplace_back().layer = -1;
    sim.savedJoints = {{"root_trans", {0, 0.05f, 1}, {0, 0, 0, 1}}};
    const auto side = [](const ts2::scene::ScenePose& pose) {
        float p[3] = {0, 0, 0};
        pose.nodes.at(0).second.at(1).apply(p, true);
        return p[1];
    };
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(std::abs(side(pose) - 0.05f) < 1e-5f);
    auto changed = std::make_shared<ts2::scene::Rig>(*rig);
    changed->nodes.push_back({"grip", 1, {0, 0, 0.1f}, {0, 0, 0, 1}});
    sim.rig = changed;
    ts2::scene::poseActors(scene, 1, pose);
    CHECK(std::abs(side(pose)) < 1e-5f);
}

// What hangs in a lot object's slot goes to the slot's bone as the object is posed, from where the
// object is drawn: food in a bowl in a Sim's hand, under the joint that lifts the bowl.
void objectsHangFromTheirContainersPosedSlotBone() {
    using ts2::scene::Transform;
    auto bowlRig = std::make_shared<ts2::scene::Rig>();
    bowlRig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    bowlRig->nodes.push_back({"bowl_trans", 0, {0, 0, 0.5f}, {0, 0, 0, 1}});
    bowlRig->nodes.push_back({"slot_bowl_0", 1, {0, 0, 0.1f}, {0, 0, 0, 1}});
    ts2::scene::Scene scene;
    scene.instances.resize(2);
    auto& bowl = scene.objectActors.emplace_back();
    bowl.object = 7;
    bowl.rig = bowlRig;
    bowl.skinned.push_back({0, {}});
    bowl.place = Transform::at(1, 2, 3, 0);
    bowl.held.push_back({1, 2, {}});
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    const auto placeOf = [&](std::size_t instance) {
        std::optional<Transform> found;
        for (const auto& [i, place] : pose.places) {
            if (i == instance) {
                CHECK(!found);
                found = place;
            }
        }
        return found;
    };
    const auto food = placeOf(1);
    CHECK(food && std::abs(food->m[3] - 1) < 1e-5f && std::abs(food->m[7] - 2) < 1e-5f && std::abs(food->m[11] - 3.6f) < 1e-5f);
    auto simRig = std::make_shared<ts2::scene::Rig>();
    simRig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    simRig->nodes.push_back({"r_hand_grip", 0, {0.25f, 0, 1}, {0, 0, 0, 1}});
    auto& sim = scene.actors.emplace_back();
    sim.object = 1;
    sim.rig = simRig;
    sim.place = Transform::at(5, 0, 0, 0);
    sim.held.push_back({0, 1, {}});
    ts2::scene::poseActors(scene, 0, pose);
    const auto inHand = placeOf(1);
    CHECK(inHand && std::abs(inHand->m[3] - 5.25f) < 1e-5f && std::abs(inHand->m[7]) < 1e-5f && std::abs(inHand->m[11] - 1.6f) < 1e-5f);
}

// A carried Sim hangs at the bone of its carrier's slot as the carrier is posed in the same call,
// even when it comes first in the scene. Carriers that carry each other still get posed.
void carriedSimsHangAtTheCarriersSlotBone() {
    using ts2::scene::Transform;
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"r_hand_grip", 0, {0.25f, 0, 1}, {0, 0, 0, 1}});
    ts2::scene::Scene scene;
    auto& carried = scene.actors.emplace_back();
    carried.object = 2;
    carried.rig = rig;
    carried.carrier = 1;
    carried.carrierSlot = 0;
    carried.place = Transform::at(9, 9, 0, 0);
    auto& carrier = scene.actors.emplace_back();
    carrier.object = 1;
    carrier.rig = rig;
    carrier.slotNodes = {1};
    carrier.place = Transform::at(5, 0, 0, 0);
    ts2::scene::ScenePose pose;
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(pose.carried.size() == 1 && pose.carried.contains(2));
    const Transform& at = pose.carried.at(2);
    CHECK(std::abs(at.m[3] - 5.25f) < 1e-5f && std::abs(at.m[7]) < 1e-5f && std::abs(at.m[11] - 1) < 1e-5f);
    CHECK(pose.drawnAt.at(2).m == at.m && pose.drawnAt.at(1).m == carrier.place.m);
    scene.actors[0].carrierOffset = ts2::scene::slotOffset(20, 10, 50, 270);
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(std::abs(pose.carried.at(2).m[3] - 5.25f) < 1e-5f);
    const Transform& moved = pose.drawnAt.at(2);
    CHECK(std::abs(moved.m[3] - 5.45f) < 1e-5f && std::abs(moved.m[7] - 0.1f) < 1e-5f && std::abs(moved.m[11] - 1.5f) < 1e-5f);
    CHECK(std::abs(moved.m[1] - 1) < 1e-5f && std::abs(moved.m[4] + 1) < 1e-5f);
    scene.actors[1].carrier = 2;
    ts2::scene::poseActors(scene, 0, pose);
    CHECK(pose.nodes.size() == 2);
}

// A Sim with no clips takes no eye or morph values from the clips of the Sim posed before it, nor
// from a lot shown before, whose clips are gone.
void simsWithoutClipsKeepTheirOwnEyes() {
    using ts2::scene::Transform;
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    ts2::scene::ScenePose pose;
    const auto face = [](ts2::scene::Scene& scene) {
        auto& mesh = scene.meshes.emplace_back();
        mesh.primitives.emplace_back().eyeUvs = {0, 0};
        mesh.morphs = {{"*", "y_nose"}};
        scene.instances.emplace_back().mesh = static_cast<int>(scene.meshes.size() - 1);
    };
    {
        auto looking = std::make_shared<ts2::anim::Animation>();
        ts2::anim::Animation::MorphTarget eyes;
        eyes.type = ts2::anim::kEyeTargetType;
        eyes.group = "*";
        ts2::anim::Animation::MorphTarget nose;
        nose.type = ts2::anim::kMorphTargetType;
        nose.group = "*";
        for (const auto& [target, name] : {std::pair{&eyes, "eyedirection"}, std::pair{&nose, "y_nose"}}) {
            ts2::anim::Channel c;
            c.name = name;
            c.flags = 0x8000;
            ts2::anim::Curve curve;
            curve.keys.push_back({0, 0.5f, 0, 0});
            c.components.assign(2, curve);
            target->channels.push_back(c);
        }
        looking->morphTargets = {eyes, nose};
        auto clip = std::make_shared<ts2::scene::RigAnimation>();
        clip->animation = looking;
        ts2::scene::Scene first;
        face(first);
        face(first);
        auto& withClip = first.actors.emplace_back();
        withClip.object = 1;
        withClip.rig = rig;
        withClip.skinned.push_back({0, {}});
        withClip.clips.push_back({clip});
        withClip.clips.back().fadeIn = false;
        auto& without = first.actors.emplace_back();
        without.object = 2;
        without.rig = rig;
        without.skinned.push_back({1, {}});
        ts2::scene::poseActors(first, 1, pose);
        CHECK(pose.eyes.at(0)[0] == 0.5f && pose.morphs.at(0)[0] == 0.5f);
        CHECK(pose.eyes.at(1)[0] == 0 && pose.morphs.at(1)[0] == 0);
    }
    // The next lot's first Sim has no clips, and the last lot's clip is freed.
    ts2::scene::Scene second;
    face(second);
    auto& without = second.actors.emplace_back();
    without.object = 3;
    without.rig = rig;
    without.skinned.push_back({0, {}});
    pose = {};
    ts2::scene::poseActors(second, 0, pose);
    CHECK(pose.eyes.at(0)[0] == 0 && pose.morphs.at(0)[0] == 0);
}

// A clip played at a negative speed runs from its end back to its start (a chat's talk-to-idle
// transition plays its idle-to-talk clip backwards), on its own and among layered clips.
void backwardClipsPlayFromTheirEnd() {
    using ts2::scene::Transform;
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    auto clip = std::make_shared<ts2::anim::Animation>();
    clip->duration = 1000;
    ts2::anim::Channel move;
    move.name = "root";
    move.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
    move.components.resize(3);
    move.components[0].keys = {{0, 0, 1, 1}, {1000, 1, 1, 1}};  // x from 0 to 1 over the second
    move.components[1].keys = move.components[2].keys = {{0, 0, 0, 0}};
    clip->channels.push_back(move);
    const auto bound = std::make_shared<const ts2::scene::RigAnimation>(ts2::scene::bindAnimation(*rig, clip));
    for (const bool layered : {false, true}) {
        ts2::scene::Scene scene;
        auto& actor = scene.actors.emplace_back();
        actor.rig = rig;
        if (layered) {
            auto& c = actor.clips.emplace_back();
            c.animation = bound;
            c.speed = -1;
            c.fadeIn = c.fadeOut = false;
        } else {
            actor.animation = bound;
            actor.speed = -1;
            actor.loop = false;
        }
        ts2::scene::ScenePose pose;
        ts2::scene::poseActors(scene, 0.25, pose);
        CHECK(pose.nodes.size() == 1 && std::abs(pose.nodes[0].second[0].m[3] - 0.75f) < 1e-3f);
    }
}

// A clip that has only just started poses the joints it alone moves in full, as the game's fade in
// starts at a weight that counts: a plumbob switched to another Sim while paused drops at once
// instead of keeping the raised pose it was last posed in.
void aClipJustStartedPosesItsJointsInFull() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    auto clip = std::make_shared<ts2::anim::Animation>();
    clip->duration = 1000;
    ts2::anim::Channel move;
    move.name = "root";
    move.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
    move.components.resize(3);
    move.components[0].keys = move.components[1].keys = move.components[2].keys = {{0, 0, 0, 0}};
    clip->channels.push_back(move);
    ts2::scene::Scene scene;
    auto& actor = scene.objectActors.emplace_back();
    actor.object = 1;
    actor.rig = rig;
    auto& c = actor.clips.emplace_back();
    c.animation = std::make_shared<const ts2::scene::RigAnimation>(ts2::scene::bindAnimation(*rig, clip));
    c.start = 2;
    ts2::scene::ScenePose pose;
    pose.held[1] = {ts2::scene::HeldJoint{{0, 0, 0.68f}, {0, 0, 0, 1}}};  // raised as last posed
    ts2::scene::poseActors(scene, 2, pose);
    CHECK(pose.objectNodes.contains(1) && std::abs(pose.objectNodes.at(1)[0].m[11]) < 1e-5f);
}

// A clip at a hundredth of the weight barely shows beside one at full weight, but shows in full alone.
void aLightClipShowsInFullOnlyAlone() {
    auto rig = std::make_shared<ts2::scene::Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    const auto holdingAt = [&](float x) {
        auto clip = std::make_shared<ts2::anim::Animation>();
        clip->duration = 1000;
        ts2::anim::Channel move;
        move.name = "root";
        move.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
        move.components.resize(3);
        move.components[0].keys = {{0, x, 0, 0}};
        move.components[1].keys = move.components[2].keys = {{0, 0, 0, 0}};
        clip->channels.push_back(move);
        return std::make_shared<const ts2::scene::RigAnimation>(ts2::scene::bindAnimation(*rig, clip));
    };
    ts2::scene::Scene scene;
    auto& actor = scene.objectActors.emplace_back();
    actor.object = 1;
    actor.rig = rig;
    actor.clips.resize(2);
    actor.clips[0].animation = holdingAt(0);
    actor.clips[0].end = 1;
    actor.clips[0].fadeIn = actor.clips[0].fadeOut = false;
    actor.clips[1].animation = holdingAt(1);
    actor.clips[1].weight = 0.01f;
    actor.clips[1].end = 2;
    const auto xAt = [&](double seconds) {
        ts2::scene::ScenePose pose;
        pose.held[1] = {ts2::scene::HeldJoint{{5, 0, 0}, {0, 0, 0, 1}}};
        ts2::scene::poseActors(scene, seconds, pose);
        return pose.objectNodes.contains(1) ? pose.objectNodes.at(1)[0].m[3] : -1.0f;
    };
    CHECK(std::abs(xAt(0.5) - 0.01f / 1.01f) < 1e-4f);
    actor.clips.erase(actor.clips.begin());
    CHECK(std::abs(xAt(0) - 1) < 1e-4f && std::abs(xAt(1) - 1) < 1e-4f && std::abs(xAt(1.999) - 1) < 1e-4f);
}

void roomSamplesAreGatheredAsTheGame() {
    using namespace ts2::scene;
    // The game's name hashes and thumbnail average.
    CHECK(ts2::content::nameHash32("TEST") == 0xCC743053u && ts2::content::nameHash24("test") == 0xF86ED0u);
    const std::vector<std::uint8_t> pixels{255, 0, 0, 255, 0, 255, 0, 0, 0, 0, 255, 255};  // the green one is transparent
    const auto avg = ts2::content::averageColor(pixels);
    CHECK(std::abs(avg[0] - 0.5f) < 1e-6f && avg[1] == 0 && std::abs(avg[2] - 0.5f) < 1e-6f);
    CHECK((ts2::content::averageColor({}) == std::array<float, 3>{0, 0, 0}));
    ts2::content::CoveringColors none{std::filesystem::path{}};
    CHECK(!none.color(ts2::content::CoveringKind::Floor, "abc"));
    CHECK(!none.picture(ts2::content::CoveringKind::Wall, "abc", 64));
    // Build mode files a covering's picture under its GUID as 8 lower-case hex digits.
    CHECK(ts2::content::coveringPictureName(0x0CC13DCA) == "0cc13dca" && ts2::content::coveringPictureName(7) == "00000007");
    // A drawn covering picture: clear outside pixels 10 to 118, the texture inside, a wall's three
    // times across.
    {
        ts2::tga::Pixels halves{2, 1, {255, 0, 0, 255, 0, 0, 255, 255}};  // red left, blue right
        const auto px = [](const ts2::tga::Pixels& p, std::uint32_t x, std::uint32_t y) {
            const std::size_t at = (std::size_t{y} * p.width + x) * 4;
            return std::array<int, 4>{p.rgba[at], p.rgba[at + 1], p.rgba[at + 2], p.rgba[at + 3]};
        };
        const auto floor = ts2::content::coveringThumbnail(halves, ts2::content::CoveringKind::Floor);
        CHECK(floor.width == 128 && floor.height == 128);
        CHECK((px(floor, 9, 60) == std::array<int, 4>{0, 0, 0, 0}) && (px(floor, 119, 60) == std::array<int, 4>{0, 0, 0, 0}));
        CHECK((px(floor, 10, 10) == std::array<int, 4>{255, 0, 0, 255}) && (px(floor, 118, 118) == std::array<int, 4>{0, 0, 255, 255}));
        const auto wall = ts2::content::coveringThumbnail(halves, ts2::content::CoveringKind::Wall);
        CHECK((px(wall, 10, 60) == std::array<int, 4>{255, 0, 0, 255}) && (px(wall, 40, 60) == std::array<int, 4>{0, 0, 255, 255}) &&
              (px(wall, 50, 60) == std::array<int, 4>{255, 0, 0, 255}));
        // A drawn picture kept in the cache reads back, and an earlier read sees the file changed.
        const std::filesystem::path file = std::filesystem::temp_directory_path() / "neots2-covering-cache-test.package";
        {
            std::ofstream out(file, std::ios::binary);
            ts2::dbpf::PackageWriter writer(out);
            const std::vector<std::uint8_t> other{1, 2, 3};
            writer.add({0x10, 0xFFFFFFFF, 1, 7}, other, false, 0);
            writer.finish(0);
        }
        ts2::content::CoveringColors before{file}, cache{file};
        CHECK(!cache.picture(ts2::content::CoveringKind::Floor, "0cc13dca", 512) && !before.changedOnDisk());
        CHECK(cache.store(ts2::content::CoveringKind::Floor, "0cc13dca", floor));
        CHECK(!cache.awningPicture(16, 512) && cache.storeAwning(16, floor) && cache.awningPicture(16, 512));
        CHECK(!cache.groundPaintPicture("lottexture-a", 512) && cache.storeGroundPaint("lottexture-a", floor) && cache.groundPaintPicture("LotTexture-A", 512));
        CHECK(!cache.dormerPicture(3, 512) && cache.storeDormer(3, floor) && cache.dormerPicture(3, 512));
        const auto kept = cache.picture(ts2::content::CoveringKind::Floor, "0cc13dca", 512);
        CHECK(kept && kept->width == 128 && kept->height == 128 && px(*kept, 5, 5)[3] == 0 && px(*kept, 60, 60)[3] == 255);
        CHECK(!cache.picture(ts2::content::CoveringKind::Wall, "0cc13dca", 512) && before.changedOnDisk() && !cache.changedOnDisk());
        std::error_code ec;
        std::filesystem::remove(file, ec);
    }

    // A lot two tiles wide with one floor covering, a wall between the tiles, and a portal.
    ts2::content::Lot lot;
    ts2::array3d::Array3D floors;
    floors.width = 2;
    floors.height = 1;
    floors.levels = 1;
    floors.elementSize = 8;
    floors.elements.assign(2 * 8, 0);
    for (std::size_t q = 0; q < 4; ++q) floors.elements[q * 2] = 1;  // tile 0 floored, tile 1 bare
    lot.grids[ts2::content::kFloorGridInstance] = floors;
    lot.floorPatterns[1] = {"abc", 1};
    lot.wallPatterns[2] = {"def", 1};
    ts2::wallgraph::WallGraph graph;
    graph.points = {{1, 1, 0, 0}, {2, 1, 1, 0}};
    graph.walls = {{7, 1, 0, 2, 0}, {8, 2, 0, 1, 0}};  // the same wall twice: counted once
    lot.roomGraph = graph;
    lot.wallCoverings = {{7, 1, 2, 2}};
    roomsamples::LotInputs in;
    in.quarterRoom = [](int, int x, int, int) { return static_cast<std::int16_t>(x == 0 ? 1 : 2); };
    in.faceRoom = [](const wallruns::Key& k) { return static_cast<std::int16_t>(k.side == 8 ? 1 : 2); };
    in.covering = [](bool floor, const std::string&) -> std::optional<roomsamples::Color> {
        if (floor) return roomsamples::Color{1, 1, 1};
        return std::nullopt;  // the wall's covering has no thumbnail: grey
    };
    in.floorLight = [](int, float, float) { return roomsamples::Color{0.8f, 0.8f, 0.8f}; };
    in.wallLight = [](const wallruns::Key&) { return roomsamples::Color{0.4f, 0.4f, 0.4f}; };
    const auto rooms = roomsamples::gather(lot, in, {{2, 1, 0, {0.2f, 0.2f, 0.2f}}, {0, 1, 0, {9, 9, 9}}}, roomsamples::Settings{});
    CHECK(rooms.count(1) && rooms.count(2));
    if (rooms.count(1) && rooms.count(2)) {
        const auto& one = rooms.at(1);
        CHECK(one.weight[roomlight::kFromFloor] == 4 && one.weight[roomlight::kFromCeiling] == 4);
        CHECK(std::abs(one.sum[roomlight::kFromFloor][0] - 4 * 0.2f) < 1e-6f);  // white floor x 0.25 x 0.8
        // The wall face looking into room 1 (-x) shows its grey covering half lit: 0.2 x 0.75.
        CHECK(one.weight[roomlight::kMinusX] == 1 && std::abs(one.sum[roomlight::kMinusX][0] - 0.15f) < 1e-6f);
        const auto& two = rooms.at(2);
        CHECK(two.weight[roomlight::kFromFloor] == 0);  // its tile is bare
        CHECK(two.weight[roomlight::kPlusX] == 2);       // the wall face and the portal
        CHECK(std::abs(two.sum[roomlight::kPlusX][0] - (0.15f + 0.15f)) < 1e-6f);
    }
    // Broken wall points and missing inputs are left out.
    lot.roomGraph->points[0].x = std::numeric_limits<float>::quiet_NaN();
    CHECK(roomsamples::gather(lot, in, {}, roomsamples::Settings{}).at(1).weight[roomlight::kMinusX] == 0);
    CHECK(roomsamples::gather(lot, roomsamples::LotInputs{}, {}, roomsamples::Settings{}).empty());
}

void portableMathMatchesTheLibrary() {
    using namespace ts2::scene::portable;
    // Within a few units in the last place of a double of the C library, over many values.
    auto close = [](double a, double b) { return std::abs(a - b) <= 4e-16 * std::max(1.0, std::abs(b)); };
    bool sinesOk = true, powersOk = true;
    for (int i = -20000; i <= 20000; ++i) {
        const double x = i * 0.000731;  // about -14.6 to 14.6
        sinesOk = sinesOk && close(sine(x), std::sin(x)) && close(cosine(x), std::cos(x));
    }
    for (int i = 1; i <= 400; ++i) {
        for (int j = 0; j <= 100; ++j) {
            const double x = i / 400.0, y = 1 + j * 0.37;
            const double want = std::pow(x, y);
            // The error grows with |y log x| (here up to 600). What the lighting uses is the
            // value rounded to float, which must be the same.
            powersOk = powersOk && std::abs(power(x, y) - want) <= 1e-13 * want &&
                       static_cast<float>(power(x, y)) == static_cast<float>(want);
        }
    }
    CHECK(sinesOk && powersOk);
    CHECK(sine(0) == 0 && cosine(0) == 1 && power(0.5, 2) == 0.25 && power(2, 0) == 1);
    CHECK(std::isnan(sine(std::numeric_limits<double>::infinity())) && std::isnan(power(-1, 2)) && std::isnan(ts2::scene::portable::log(-1)));
    CHECK(ts2::scene::portable::exp(1000) == std::numeric_limits<double>::infinity() && ts2::scene::portable::exp(-1000) == 0 && power(0, 2) == 0);
}

// The picker finds the nearest triangle among shown instances, skips Sims and broken indices. The
// hover light pulses between 0.08 and 0.1 once a second.
void pickerFindsTheNearestShownTriangle() {
    using namespace ts2::scene;
    Scene scene;
    Mesh square;
    Primitive p;
    p.positions = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    p.indices = {0, 1, 2, 0, 2, 3, 0, 1, 99};  // the last triangle points past the vertices
    square.primitives.push_back(p);
    scene.meshes.push_back(square);
    for (const float z : {0.0f, 2.0f, 4.0f}) {
        Instance i;
        i.mesh = 0;
        i.part = Part::Object;
        i.transform = Transform::at(0, 0, z, 0);
        i.object = static_cast<std::uint32_t>(z) + 1;
        scene.instances.push_back(i);
    }
    Actor sim;
    sim.skinned.push_back({2, {}});
    scene.actors.push_back(sim);
    Picker picker;
    picker.prepare(scene);
    const std::array<float, 3> eye{0.5f, 0.5f, 10}, down{0, 0, -1};
    auto hit = picker.pick(scene, {}, eye, down);
    CHECK(hit && hit->instance == 1 && std::abs(hit->distance - 8) < 1e-5f);  // the Sim at z 4 is left out
    const std::vector<std::uint8_t> shown{1, 0, 1};
    hit = picker.pick(scene, shown, eye, down);
    CHECK(hit && hit->instance == 0);
    CHECK(!picker.pick(scene, {}, {5, 5, 10}, down));
    // An instance added later, and one moved away, are found where they are now.
    Instance added = scene.instances[0];
    added.transform = Transform::at(0, 0, 6, 0);
    scene.instances.push_back(added);
    picker.update(scene, 3);
    hit = picker.pick(scene, {}, eye, down);
    CHECK(hit && hit->instance == 3 && std::abs(hit->distance - 4) < 1e-5f);
    scene.instances[3].transform = Transform::at(5, 5, 6, 0);
    picker.update(scene, 3);
    hit = picker.pick(scene, {}, eye, down);
    CHECK(hit && hit->instance == 1);
    Instance sea = scene.instances[0];
    sea.transform = Transform::at(0, 0, 8, 0);
    for (const char* name : {kLotSeaName, kLotSeaDepthName}) {
        sea.name = name;
        scene.instances.push_back(sea);
        picker.update(scene, scene.instances.size() - 1);
    }
    hit = picker.pick(scene, {}, eye, down);
    CHECK(hit && hit->instance == 1);
    // A turn and a move undone.
    const Transform t = Transform::at(1, 2, 3, 0.7f);
    const Transform back = t.rigidInverse() * t;
    const Transform identity;
    for (std::size_t k = 0; k < 12; ++k) {
        CHECK(std::abs(back.m[k] - identity.m[k]) < 1e-5f);
    }
    CHECK(std::abs(hoverAmbient(0.0) - 0.08f) < 1e-6f && std::abs(hoverAmbient(2.5) - 0.1f) < 1e-6f);
}

// A mesh with pick meshes is hit only by them, as the game tests a model's bounding mesh: a lamp's
// glow drawn around it doesn't take the click. One whose models have none can't be clicked.
void pickerTestsBoundingMeshes() {
    using namespace ts2::scene;
    Scene scene;
    Mesh lamp;
    Primitive glow;
    glow.positions = {-2, -2, 0, 2, -2, 0, 2, 2, 0, -2, 2, 0};
    glow.indices = {0, 1, 2, 0, 2, 3};
    lamp.primitives.push_back(glow);
    Primitive bounds;
    bounds.positions = {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0.5f, 0.5f, 0};
    bounds.indices = {0, 1, 2};
    lamp.pick.push_back(bounds);
    lamp.pickRead = true;
    scene.meshes.push_back(lamp);
    Mesh shadow = lamp;
    shadow.pick.clear();
    scene.meshes.push_back(shadow);
    Instance i;
    i.mesh = 0;
    i.part = Part::Object;
    i.object = 7;
    scene.instances.push_back(i);
    Picker picker;
    picker.prepare(scene);
    const std::array<float, 3> down{0, 0, -1};
    CHECK(!picker.pick(scene, {}, {1.5f, 1.5f, 10}, down));
    const auto hit = picker.pick(scene, {}, {0.3f, -0.3f, 10}, down);
    CHECK(hit && hit->object == 7);
    scene.instances[0].mesh = 1;
    picker.prepare(scene);
    CHECK(!picker.pick(scene, {}, {0.3f, -0.3f, 10}, down));
}

// With a pose, a Sim is hit by its skinned triangles where the pose puts them, not at rest, and
// the hit names the Sim. A hidden Sim and one without joints in the pose are not hit.
void pickerHitsPosedSims() {
    using namespace ts2::scene;
    Scene scene;
    Mesh body;
    Primitive p;
    p.positions = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
    p.indices = {0, 1, 2, 0, 2, 3};
    p.joints.assign(16, 255);
    p.weights.assign(16, 0);
    for (std::size_t v = 0; v < 4; ++v) {
        p.joints[v * 4] = 0;
        p.weights[v * 4] = 1;
    }
    body.primitives.push_back(p);
    scene.meshes.push_back(body);
    Instance i;
    i.mesh = 0;
    i.transform = Transform::at(0, 0, 1, 0);
    scene.instances.push_back(i);
    Actor sim;
    sim.object = 42;
    sim.skinned.push_back({0, {}});
    scene.actors.push_back(sim);
    Picker picker;
    picker.prepare(scene);
    ScenePose pose;
    pose.joints.emplace_back(0, std::vector<Transform>{Transform::at(10, 0, 0, 0)});  // the joint moves it 10 along x
    pose.places.emplace_back(0, Transform::at(0, 0, 3, 0));
    const std::array<float, 3> down{0, 0, -1};
    CHECK(!picker.pick(scene, {}, {0, 0, 10}, down));  // a Sim isn't hit without a pose
    CHECK(!picker.pick(scene, {}, {0, 0, 10}, down, &pose));  // nor where it rests
    auto hit = picker.pick(scene, {}, {10, 0, 10}, down, &pose);
    CHECK(hit && hit->instance == 0 && hit->object == 42 && std::abs(hit->distance - 7) < 1e-5f);
    const std::vector<std::uint8_t> hidden{0};
    CHECK(!picker.pick(scene, hidden, {10, 0, 10}, down, &pose));
    ScenePose unposed;
    unposed.places = pose.places;
    CHECK(!picker.pick(scene, {}, {10, 0, 10}, down, &unposed));
}

// The box a posed Sim is first checked against never leaves out a triangle the pose puts under the
// ray: not when its weights add up to less than 1 (pulled toward the model's origin), and not when
// they add up to more (a broken file, tested in full).
void pickerBoxKeepsEveryPosedHit() {
    using namespace ts2::scene;
    const auto sceneWith = [](float weight0, float weight1) {
        Scene scene;
        Mesh body;
        Primitive p;
        p.positions = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
        p.indices = {0, 1, 2, 0, 2, 3};
        p.joints.assign(16, 255);
        p.weights.assign(16, 0);
        for (std::size_t v = 0; v < 4; ++v) {
            p.joints[v * 4] = 0;
            p.weights[v * 4] = weight0;
            p.joints[v * 4 + 1] = 1;
            p.weights[v * 4 + 1] = weight1;
        }
        body.primitives.push_back(p);
        scene.meshes.push_back(body);
        Instance i;
        i.mesh = 0;
        scene.instances.push_back(i);
        Actor sim;
        sim.object = 42;
        sim.skinned.push_back({0, {}});
        scene.actors.push_back(sim);
        return scene;
    };
    ScenePose pose;
    pose.joints.emplace_back(0, std::vector<Transform>{Transform::at(10, 0, 0, 0), Transform{}});
    pose.places.emplace_back(0, Transform::at(0, 0, 3, 0));
    const std::array<float, 3> down{0, 0, -1};
    // Half weight on the moved joint only: the quad sits at x 4.5 to 5.5, between the origin and the joint.
    const Scene half = sceneWith(0.5f, 0);
    Picker picker;
    picker.prepare(half);
    for (int twice = 0; twice < 2; ++twice) {  // the second pick uses the kept box
        const auto hit = picker.pick(half, {}, {5, 0, 10}, down, &pose);
        CHECK(hit && hit->object == 42 && std::abs(hit->distance - 7) < 1e-5f);
        CHECK(!picker.pick(half, {}, {30, 0, 10}, down, &pose));
    }
    // Whole weight on both joints: the quad is twice its size at x 8 to 12, beyond either joint's box.
    const Scene doubled = sceneWith(1, 1);
    picker.prepare(doubled);
    const auto hit = picker.pick(doubled, {}, {11.5f, 1.5f, 10}, down, &pose);
    CHECK(hit && hit->object == 42 && std::abs(hit->distance - 7) < 1e-5f);
}

// A portrait's UI pose by age and gender, and its camera in front of the head (as the game drew
// five Sims: 1.4506 ahead and 0.05 above the head joint, 20 degrees, looking straight back).
void portraitPoseAndCamera() {
    using namespace ts2::scene;
    CHECK(portraitPose({.age = 8, .gender = 2}, 3) == "a-UIPose-M03");
    CHECK(portraitPose({.age = 4, .gender = 1}, 8) == "a-UIPose-F08");
    CHECK(portraitPose({.age = 2, .gender = 1}, 1) == "c-UIPose-F01");
    CHECK(portraitPose({.age = 1, .gender = 2}, 5) == "p-UIPose-M05");
    CHECK(portraitPose({.age = 0x20, .gender = 1}, 9) == "p-UIPose-F08");
    CHECK(portraitPose({.age = 8, .gender = 2}, 0) == "a-UIPose-M01");
    CHECK(portraitPose({.age = 8, .gender = 1, .lifeStates = 0x04}, 7) == "a-UIPose-FVampire05");
    CHECK(portraitPose({.age = 8, .gender = 2, .lifeStates = 0x01}, 7) == "a-UIPose-Mzombie03");
    CHECK(portraitPose({.age = 16, .gender = 2, .lifeStates = 0x40}, 2) == "a-UIPose-MWerewolf02");
    CHECK(portraitPose({.age = 8, .species = kDogSpecies}, 9) == "d-UIPose-pose4");
    CHECK(portraitPose({.age = 8, .species = kSmallDogSpecies}, 9) == "l-UIPose-pose3");
    CHECK(portraitPose({.age = 16, .species = kCatSpecies}, 9) == "f-UIPose-pose5");
    CHECK(portraitPose({.age = 0x20, .species = kDogSpecies}, 9) == "w-UIPose-pose1");
    CHECK(portraitPose({.age = 0x20, .species = kCatSpecies}, 9) == "k-UIPose-pose1");
    CHECK(hateLetterPose(1) == "a-hateLetterPose-01" && hateLetterPose(3) == "a-hateLetterPose-02");
    const auto dog = portraitCamera(Transform{}, {0, 0.3f, 0.6f}, {.age = 8, .species = kDogSpecies});
    CHECK(std::abs(dog.eye[1] - 2.0106f) < 1e-3f && dog.eye[2] == 0.6f && std::abs(dog.nearPlane - 0.8565f) < 1e-3f);
    const auto kitten = portraitCamera(Transform{}, {0, 0, 0}, {.age = 0x20, .species = kCatSpecies});
    CHECK(std::abs(kitten.eye[1] - 0.9424f) < 1e-3f);
    const auto c = portraitCamera(Transform{}, {-0.0088f, 0.0132f, 1.6752f});
    CHECK(std::abs(c.eye[0] + 0.0088f) < 1e-5f && std::abs(c.eye[1] - 1.4638f) < 1e-4f && std::abs(c.eye[2] - 1.7252f) < 1e-4f);
    CHECK(std::abs(c.target[1] - 0.4638f) < 1e-4f && std::abs(c.target[2] - c.eye[2]) < 1e-6f);
    CHECK(std::abs(c.fovY - 0.3490659f) < 1e-6f && c.nearPlane > 0.68f && c.farPlane < 1.75f);
    // A Sim turned a quarter at (3, 4, 0): the camera stays 1.4506 from it, at head height + 0.05.
    const auto t = portraitCamera(Transform::at(3, 4, 0, 1.5707963f), {0, 0, 1.6f});
    CHECK(std::abs(t.eye[2] - 1.65f) < 1e-4f && std::abs(std::hypot(t.eye[0] - 3, t.eye[1] - 4) - 1.4506f) < 1e-4f);
    CHECK(std::abs(std::hypot(t.target[0] - 3, t.target[1] - 4) - 0.4506f) < 1e-4f);
    // Five lights fixed to the camera: the key comes from the Sim's front left, above.
    const auto lit = portraitLighting(c);
    CHECK(lit.lights.size() == 5 && lit.ambient == (std::array<float, 3>{0, 0, 0}));
    CHECK(std::abs(lit.thumbnailScale - 0.4f) < 1e-6f);  // lit as the game lights family thumbnails
    CHECK(std::abs(lit.lights[0].direction[0] - 0.43493f) < 1e-4f && std::abs(lit.lights[0].direction[1] - 0.79454f) < 1e-4f &&
          std::abs(lit.lights[0].direction[2] - 0.42373f) < 1e-4f && std::abs(lit.lights[0].color[0] - 1.6452f) < 1e-6f);
    CHECK(std::abs(lit.lights[1].direction[2] + 1) < 1e-4f);
    // A Sim lying on its back the other way round (a baby in someone's arms): the camera's up is the
    // Sim's up, so the picture isn't upside down, and the lights turn with it.
    const auto rolled = portraitCamera(Transform::of({0, 0, 1}, {0, 1, 0, 0}), {0, 0, 1.6f});
    CHECK(std::abs(rolled.up[2] + 1) < 1e-5f);
    const auto rolledLit = portraitLighting(rolled);
    CHECK(std::abs(rolledLit.lights[1].direction[2] - 1) < 1e-4f);
}

// A portrait takes its pose's face as well as its joints: the morph weights of each face part that
// has morphs (a smile's mouth corners) and the eye values of each part with eyes. Parts without
// either get none.
void portraitsTakeTheirPosesFace() {
    using namespace ts2::scene;
    auto rig = std::make_shared<Rig>();
    rig->nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig->nodes.push_back({"head", 0, {0, 0, 1.6f}, {0, 0, 0, 1}});
    Scene scene;
    auto& face = scene.meshes.emplace_back();
    face.skin.push_back({"head", Transform{}, Transform{}, Transform{}});
    face.morphs = {{"faceblends", "l_ycorner"}, {"faceblends", "y_nose"}};
    face.primitives.emplace_back().eyeUvs = {0, 0};
    auto& body = scene.meshes.emplace_back();
    body.skin.push_back({"root", Transform{}, Transform{}, Transform{}});
    scene.instances.emplace_back().mesh = 0;
    scene.instances.emplace_back().mesh = 1;
    Actor actor;
    actor.rig = rig;
    actor.skinned.push_back({0, {1}});
    actor.skinned.push_back({1, {0}});
    auto a = std::make_shared<ts2::anim::Animation>();
    const auto target = [&](std::uint16_t type, const std::string& group, const std::string& name, std::vector<float> values) {
        ts2::anim::Animation::MorphTarget t;
        t.type = type;
        t.group = group;
        ts2::anim::Channel c;
        c.name = name;
        c.flags = 0x8000;
        for (const float v : values) {
            ts2::anim::Curve curve;
            curve.keys.push_back({0, v, 0, 0});
            c.components.push_back(curve);
        }
        t.channels.push_back(c);
        a->morphTargets.push_back(t);
    };
    target(ts2::anim::kMorphTargetType, "faceblends", "l_ycorner", {0.933f});
    target(ts2::anim::kEyeTargetType, "*", "eyedirection", {0.05f, -0.02f});
    const RigAnimation pose = bindAnimation(*rig, a);
    PortraitShot shot;
    CHECK(portraitShot(scene, actor, &pose, shot));
    CHECK(shot.joints.size() == 2);
    CHECK(shot.morphs.size() == 1 && shot.morphs[0].first == 0 && shot.morphs[0].second.size() == 2);
    CHECK(std::abs(shot.morphs[0].second[0] - 0.933f) < 1e-6f && shot.morphs[0].second[1] == 0);
    CHECK(shot.eyes.size() == 1 && shot.eyes[0].first == 0 && shot.eyes[0].second[0] == 0.05f && shot.eyes[0].second[1] == -0.02f);
    // At rest the face is still and the eyes look ahead.
    CHECK(portraitShot(scene, actor, nullptr, shot));
    CHECK(shot.morphs.size() == 1 && shot.morphs[0].second == (std::vector<float>{0, 0}));
    CHECK(shot.eyes.size() == 1 && shot.eyes[0].second == (std::array<float, 4>{0, 0, 0, 0}));
    scene.meshes[1].morphs = {{"topmorphs", "fattop"}, {"topmorphs", "pregtop"}};
    actor.heldMorphs = {{"topmorphs", "fattop", 1.0f}, {"topmorphs", "pregtop", 0.5f}};
    CHECK(posedForPicture(scene, actor, &pose, shot) && shot.morphs.size() == 2);
    CHECK(std::abs(shot.morphs[0].second[0] - 0.933f) < 1e-6f && shot.morphs[1].second == (std::vector<float>{1.0f, 0.5f}));
}

void photoBoothPosesAreNamed() {
    using ts2::scene::BoothMood;
    using ts2::scene::photoBoothPose;
    CHECK(photoBoothPose(BoothMood::Normal, 1, 3, false, false) == "a-photoBooth-pose-normal-01");
    CHECK(photoBoothPose(BoothMood::Normal, 2, 3, false, true) == "a-photoBooth-pose-vampire-02");
    CHECK(photoBoothPose(BoothMood::Goofy, 4, 3, false, true) == "a-photoBooth-pose-goofy-04");
    CHECK(photoBoothPose(BoothMood::Normal, 3, 1, true, false) == "c2c-photoBooth-pose-normal-03-simA");
    CHECK(photoBoothPose(BoothMood::Romantic, 4, 2, false, true) == "a2a-photoBooth-pose-romantic-04-simB");
}

void compositeLayersBlendAsTheGame() {
    using namespace ts2::scene::textureblend;
    CHECK(weight(0) == 0 && weight(127) == 127 && weight(128) == 129 && weight(255) == 256);
    CHECK(blend(10, 200, 256) == 200 && blend(10, 200, 0) == 10);
    CHECK(blend(0, 255, 129) == 128 && blend(255, 0, 129) == 127 && blend(100, 101, 128) == 101);
    ts2::scene::Image under{1, 1, {200, 100, 0, 255}}, layer{1, 1, {0, 50, 255, 128}};
    drawOver(under, layer);
    CHECK(under.rgba[0] == 99 && under.rgba[1] == 75 && under.rgba[2] == 128 && under.rgba[3] == 255);
}

// A composite stays DXT1 blocks as the game keeps them: blocks no layer blends into keep their bytes,
// a four-colour DXT1 layer block replaces the composite's, and a DXT3 or DXT5 colour half is turned
// round so it shows its own colours. Layers the game doesn't draw unmasked (24-bit) change nothing.
void compositeBlocksFollowTheGame() {
    using ts2::scene::StoredLevel;
    const std::vector<std::uint8_t> base{0x00, 0xF8, 0x1F, 0x00, 0x1B, 0xE4, 0x1B, 0xE4};  // red over blue, four colours
    ts2::scene::BlockComposite c;
    CHECK(c.start(StoredLevel{4, 4, 4, base}));
    CHECK(c.dxt1() == base);
    c.draw(StoredLevel{4, 4, 2, std::vector<std::uint8_t>(48, 0x80)});
    CHECK(c.dxt1() == base);
    // An all-transparent three-colour block leaves the composite alone, a four-colour one replaces it.
    c.draw(StoredLevel{4, 4, 4, {0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}});
    CHECK(c.dxt1() == base);
    const std::vector<std::uint8_t> green{0xE0, 0x07, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    c.draw(StoredLevel{4, 4, 4, green});
    CHECK(c.dxt1() == green);
    // A DXT5 skin with its smaller colour first.
    const std::vector<std::uint8_t> dxt5{0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0x1F, 0x00, 0x00, 0xF8, 0x1B, 0xE4, 0x1B, 0xE4};
    ts2::scene::BlockComposite skin;
    CHECK(skin.start(StoredLevel{4, 4, 8, dxt5}));
    const auto turned = skin.dxt1();
    CHECK(turned.size() == 8 && turned[0] == 0x00 && turned[1] == 0xF8 && turned[2] == 0x1F && turned[3] == 0x00);
    CHECK(ts2::scenegraph::decodeRgba(turned, 4, 4, 4) == ts2::scenegraph::decodeRgba(dxt5, 4, 4, 8));
    // A black mask block hides the layer, a 32-bit base is compressed again.
    ts2::scene::BlockComposite masked;
    CHECK(masked.start(StoredLevel{4, 4, 4, base}));
    masked.drawThroughMask(StoredLevel{4, 4, 4, green}, StoredLevel{4, 4, 4, std::vector<std::uint8_t>(8, 0)}, 255);
    CHECK(masked.dxt1() == base);
    std::vector<std::uint8_t> red;
    for (int i = 0; i < 16; ++i) {
        red.insert(red.end(), {0x00, 0x00, 0xFF, 0xFF});
    }
    ts2::scene::BlockComposite raw;
    CHECK(raw.start(StoredLevel{4, 4, 1, red}));
    const auto pixels = ts2::scenegraph::decodeRgba(raw.dxt1(), 4, 4, 4);
    CHECK(pixels[0] == 255 && pixels[1] == 0 && pixels[2] == 0 && pixels[3] == 255 && pixels[60] == 255);
    CHECK(!raw.start(StoredLevel{6, 4, 1, red}));
    std::vector<std::uint8_t> half(64, 0x80);
    half[3] = 0;
    half[7] = 0xFF;
    raw.start(StoredLevel{4, 4, 1, red});
    raw.cutByAlpha(StoredLevel{4, 4, 1, half});
    const auto cut = raw.rgba();
    CHECK(cut.size() == 64 && cut[0] == 255 && cut[2] == 0 && cut[3] == 0 && cut[7] == 255 && cut[11] == 128);
    raw.cutByAlpha(StoredLevel{4, 4, 8, dxt5});
    CHECK(raw.rgba() == cut);
}

// A masked layer (a pet's coat patch) covers by its mask's green channel, scaled by its amount below
// 255, and a layer pixel that is all zero is left out.
void compositeMaskedLayersBlendAsTheGame() {
    using namespace ts2::scene::textureblend;
    CHECK(maskWeight(255, 255) == 256 && maskWeight(128, 255) == 129 && maskWeight(0, 200) == 0);
    CHECK(maskWeight(255, 132) == 132 && maskWeight(128, 128) == 64);
    ts2::scene::Image under{2, 1, {200, 100, 0, 255, 200, 100, 0, 255}};
    const ts2::scene::Image layer{2, 1, {0, 50, 255, 255, 0, 0, 0, 0}};
    const ts2::scene::Image mask{2, 1, {0, 255, 0, 0, 0, 255, 0, 0}};
    drawThroughMask(under, layer, mask, 255);
    CHECK(under.rgba == (std::vector<std::uint8_t>{0, 50, 255, 255, 200, 100, 0, 255}));
    // Half the mask at full amount covers half.
    ts2::scene::Image half{1, 1, {0, 0, 0, 255}};
    drawThroughMask(half, ts2::scene::Image{1, 1, {200, 200, 200, 255}}, ts2::scene::Image{1, 1, {0, 128, 0, 0}}, 255);
    CHECK(half.rgba[0] == 101 && half.rgba[3] == 255);
}

// For soft skin light, the alpha keeps how much of the skin under clothes still shows: each layer
// over it takes off as much as it covers of the colour.
void smoothingFollowsMovedVertices() {
    ts2::scene::Primitive p;
    // An octahedron, closed so every vertex is smoothed.
    p.positions = {1, 0, 0, -1, 0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 1, 0, 0, -1};
    p.normals = p.positions;
    p.indices = {0, 2, 4, 2, 1, 4, 1, 3, 4, 3, 0, 4, 2, 0, 5, 1, 2, 5, 3, 1, 5, 0, 3, 5};
    const auto follow = ts2::scene::smoothFollow(p);
    CHECK(follow != nullptr);
    if (!follow) {
        return;
    }
    auto moved = p;
    std::vector<float> moves(p.positions.size(), 0.0f);
    moves[4 * 3 + 2] = 0.3f;
    moves[0] = -0.1f;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        moved.positions[i] += moves[i];
    }
    moved.normals[4 * 3] = 0.3f;
    const auto movedNormals = moved.normals;
    auto smoothed = p;
    ts2::scene::smoothSubdivide(smoothed);
    ts2::scene::smoothSubdivide(moved);
    CHECK(ts2::scene::smoothedVertices(*follow) * 3 == smoothed.positions.size());
    auto positions = smoothed.positions;
    auto normals = smoothed.normals;
    CHECK(ts2::scene::followSmoothing(*follow, moves, movedNormals, positions, normals));
    bool same = positions.size() == moved.positions.size();
    for (std::size_t i = 0; same && i < positions.size(); ++i) {
        same = std::fabs(positions[i] - moved.positions[i]) < 1e-5f;
    }
    CHECK(same);
}

// Smoothing splits each triangle in four, keeps a flat surface flat and its border where it was,
// and gives new vertices the middle of their edge's texture coordinates and merged joint weights.
void smoothingKeepsFlatSurfacesAndBorders() {
    ts2::scene::Primitive p;
    // Two triangles making a square in the ground plane, facing up.
    p.positions = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    p.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    p.uvs = {0, 0, 1, 0, 1, 1, 0, 1};
    p.joints = {1, 255, 255, 255, 2, 255, 255, 255, 2, 255, 255, 255, 1, 255, 255, 255};
    p.weights = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    p.indices = {0, 1, 2, 0, 2, 3};
    ts2::scene::smoothSubdivide(p);
    CHECK(p.indices.size() == 24 && p.positions.size() == 9 * 3);
    bool flat = true, border = true;
    for (std::size_t i = 0; i < p.positions.size() / 3; ++i) {
        flat = flat && p.positions[i * 3 + 2] == 0 && p.normals[i * 3 + 2] > 0.999f;
    }
    // The corners lie on the border and stay put.
    for (std::size_t i = 0; i < 4; ++i) {
        border = border && p.positions[i * 3] == (i == 1 || i == 2 ? 1 : 0) && p.positions[i * 3 + 1] == (i >= 2 ? 1 : 0);
    }
    CHECK(flat && border);
    // The middle of the first edge (corner 0 to corner 1) is the first new vertex.
    CHECK(p.positions[12] == 0.5f && p.positions[13] == 0 && p.uvs[8] == 0.5f && p.uvs[9] == 0);
    CHECK(p.joints[16] != 255 && p.joints[17] != 255 && p.weights[16] == 0.5f && p.weights[17] == 0.5f);

    // A morph lifting the whole square lifts every vertex of the smoothed one as far, and one lifting
    // a corner only lifts the new vertices beside it.
    using P = ts2::scene::Primitive;
    ts2::scene::Primitive m;
    m.positions = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    m.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    m.indices = {0, 1, 2, 0, 2, 3};
    m.morphs.assign(4 * P::kMorphStreams, P::kNoMorph);
    m.positionDeltas.assign(4 * P::kMorphStreams * 3, 0.0f);
    m.normalDeltas.assign(4 * P::kMorphStreams * 3, 0.0f);
    for (std::size_t v = 0; v < 4; ++v) {
        m.morphs[v * P::kMorphStreams] = 0;
        m.positionDeltas[v * P::kMorphStreams * 3 + 2] = 0.5f;
    }
    m.morphs[2 * P::kMorphStreams + 1] = 1;
    m.positionDeltas[(2 * P::kMorphStreams + 1) * 3 + 2] = 0.25f;
    ts2::scene::smoothSubdivide(m);
    const std::size_t vertices = m.positions.size() / 3;
    bool lifted = m.morphs.size() == vertices * P::kMorphStreams, corner = true;
    for (std::size_t v = 0; v < vertices; ++v) {
        float whole = 0, one = 0;
        for (std::size_t s = 0; s < P::kMorphStreams; ++s) {
            const std::size_t slot = v * P::kMorphStreams + s;
            (m.morphs[slot] == 0 ? whole : m.morphs[slot] == 1 ? one : whole) += m.morphs[slot] == P::kNoMorph ? 0.0f : m.positionDeltas[slot * 3 + 2];
        }
        lifted = lifted && std::fabs(whole - 0.5f) < 1e-5f;
        // Corner 2 is (1, 1): only vertices within half a side of it move with it.
        const bool near = std::fabs(m.positions[v * 3] - 1) < 0.6f && std::fabs(m.positions[v * 3 + 1] - 1) < 0.6f;
        corner = corner && (near ? one > 0 : one == 0);
    }
    CHECK(lifted && corner);
}

// A hard edge the mesh splits along, its normals far apart, stays straight.
// Two tiles of ground lit evenly, half of it bright and half dark, and a storey above with floor on
// the first tile only.
void litGroundHoldsTheLightSentUp() {
    using namespace ts2::scene;
    Scene scene;
    for (int level = 0; level < 2; ++level) {
        Image image;
        image.width = 16;
        image.height = 8;
        image.rgba.assign(16 * 8 * 4, 255);
        for (std::size_t y = 0; y < 8; ++y) {
            for (std::size_t x = 0; x < 16; ++x) {
                const std::uint8_t v = x < 8 ? 255 : 51;  // light 2 and 0.4
                for (std::size_t k = 0; k < 3; ++k) {
                    image.rgba[(y * 16 + x) * 4 + k] = v;
                }
            }
        }
        scene.images.push_back(image);
    }
    scene.lightMaps = LightMaps{};
    scene.lightMaps->floors = {0, 1};
    litground::Inputs in;
    in.floorColor = [](int level, int x, int, int) -> std::optional<litground::Color> {
        if (level == 1 && x > 0) {
            return std::nullopt;
        }
        return litground::Color{0.5f, 0.25f, 0.1f};
    };
    in.corner = [](int level, int, int) { return 3.0f * static_cast<float>(level); };
    const LitGround lit = litground::build(scene, in);
    CHECK(lit.width == 4 && lit.height == 2 && lit.levels == 2 && lit.texels.size() == 16 && lit.rest.size() == 16);
    // Indoors (nothing said to be outdoors) none of it is the sun's.
    CHECK(lit.texels[0][0] == 0.0f && lit.texels[0][1] == 0.0f);
    const auto& first = lit.rest[0];
    const auto& last = lit.rest[3];
    // The ground's colour times its light, blurred toward the dark tile but still brighter.
    CHECK(first[0] > last[0] && first[0] < 1.0f && last[0] > 0.2f);
    CHECK(std::fabs(first[1] / first[0] - 0.5f) < 1e-3f && std::fabs(first[2] / first[0] - 0.2f) < 1e-3f);
    CHECK(lit.texels[0][3] == 0.0f);
    // Upstairs: floor at its height over the first tile, none past it.
    CHECK(lit.texels[8][3] == 3.0f && lit.texels[9][3] == 3.0f);
    CHECK(lit.texels[10][3] == LitGround::kNone && lit.texels[11][3] == LitGround::kNone);
    // Its first tile takes no light from the tile without floor.
    CHECK(std::fabs(lit.rest[9][0] - 0.5f * 2.0f) < 1e-3f);
    // Outdoors in full sun (an alpha of 255), the sun's part is its light on flat ground.
    in.outdoors = [](int, int, int, int) { return true; };
    in.sunOnFlat = {1.2f, 1.2f, 1.2f};
    const LitGround sunny = litground::build(scene, in);
    CHECK(std::fabs(sunny.texels[9][0] - 0.5f * 1.2f) < 1e-3f && std::fabs(sunny.rest[9][0] - 0.5f * 0.8f) < 1e-3f);
    // A wall along x from (1, 1) to (2, 1) on the ground storey (grid level 1), with its left face (looking
    // toward -y) red and lit by 1 and its right face's covering unknown.
    Image atlas;
    atlas.width = 16;
    atlas.height = 24;
    atlas.rgba.assign(16 * 24 * 4, 128);
    scene.lightMaps->walls = static_cast<int>(scene.images.size());
    scene.images.push_back(atlas);
    scene.lightMaps->wallRects[{0, 1, 1, 2, 1}] = {0, 0, 8, 24};
    scene.lightMaps->wallRects[{0, 2, 1, 1, 1}] = {8, 0, 16, 24};
    auto walls = std::make_shared<LotWalls>();
    ThickWall wall{};
    wall.q = {1, 1, 2, 1, 0, 3, 0, 3};
    wall.level = 1;
    wall.leftCovering = "red";
    walls->walls.push_back(wall);
    scene.lotWalls = walls;
    in.groundGridLevel = 1;
    in.wallColor = [](const std::string& material) -> std::optional<litground::Color> {
        return material == "red" ? std::optional<litground::Color>(litground::Color{1, 0, 0}) : std::nullopt;
    };
    const LitGround walled = litground::build(scene, in);
    // Three edges across by two along, twice (along x, then along y), for each of the two storeys.
    CHECK(walled.walls.size() == 3 * 2 * 2 * 2 * LitGround::kWallTexels);
    const std::size_t at = (1 * 3 + 1) * LitGround::kWallTexels;
    CHECK(walled.walls[at][0] == 0.0f && walled.walls[at][1] == 3.0f && walled.walls[at][2] == 1.0f);
    CHECK(std::fabs(walled.walls[at + 2][0] - 128 * 2 / 255.0f) < 1e-3f && walled.walls[at + 2][1] == 0.0f);
    CHECK(walled.walls[at + 1][0] == 0.0f && walled.walls[0][2] == 0.0f);
    // A red object's triangle lying flat a storey up over the first tile, in white ambient light: the
    // grid's cell there sends more red than the floor's average light up, and the same down where no
    // surface faces, and is as solid as the part of the triangle in it.
    {
        Scene objects = scene;
        Material red;
        red.color = {1, 0, 0, 1};
        objects.materials.push_back(red);
        Mesh mesh;
        Primitive tri;
        tri.material = 0;
        // A second, small one set into the wall along y = 1 (whose cells reach a quarter tile each way).
        tri.positions = {0.1f, 0.1f, 1.0f, 0.9f, 0.1f, 1.0f, 0.1f, 0.9f, 1.0f, 1.1f, 0.8f, 1.2f, 1.4f, 0.8f, 1.2f, 1.1f, 0.95f, 1.2f};
        tri.indices = {0, 1, 2, 3, 4, 5};
        mesh.primitives.push_back(tri);
        objects.meshes.push_back(mesh);
        Instance thing;
        thing.mesh = 0;
        thing.part = Part::Object;
        objects.instances.push_back(thing);
        ObjectLighting white;
        white.ambient = {1, 1, 1};
        objects.objectLighting = white;
        LitGround withObjects = walled;
        litground::addObjects(withObjects, objects, Transform{});
        CHECK(withObjects.grid != nullptr);
        const auto& g = *withObjects.grid;
        CHECK(g.nx == 4 && g.ny == 2 && g.levels > 1 && g.origin[2] == -0.5f);
        // The cell from z 1 to 1.5 (the fourth up), toward +z then -z.
        const std::size_t cell = (static_cast<std::size_t>(3) * 2 * 4) * 6;
        CHECK(g.cells.size() > cell + 5);
        // The triangle crosses four cells, 0.16 square tiles of it in this one of 0.25.
        const std::uint32_t solid = g.cells[cell + 4] >> 24;
        CHECK((g.cells[cell + 4] & 255) > 128 && ((g.cells[cell + 4] >> 8) & 255) < 128 && solid > 120 && solid < 210);
        CHECK(g.cells[cell + 5] == g.cells[cell + 4]);
        // The wall's cell there stays the wall's: solid, sending nothing.
        const std::size_t inWall = ((static_cast<std::size_t>(3) * 2 + 1) * 4 + 2) * 6 + 4;
        CHECK(g.cells.size() > inWall && g.cells[inWall] == 0xFF808080u);
        // The floor is solid under itself and sends nothing (128 in each colour).
        CHECK((g.cells[4] & 0xFFFFFF) == 0x808080 && (g.cells[4] >> 24) == 255);
    }
    // A Sim's mesh with sixteen vertices on its one joint, around (1, 1, 1) a tenth of a tile away,
    // white in white ambient light over no floor: one ball there, sending white each way (1, packed as
    // 128 + 255 / 4).
    {
        Scene sims;
        sims.litGround = std::make_shared<LitGround>();
        Mesh body;
        body.skin.push_back({});
        Primitive skin;
        for (int i = 0; i < 16; ++i) {
            const float a = static_cast<float>(i) * 0.3926991f;
            skin.positions.insert(skin.positions.end(), {1 + 0.1f * std::cos(a), 1 + 0.1f * std::sin(a), 1});
            skin.joints.insert(skin.joints.end(), {0, 0, 0, 0});
            skin.weights.insert(skin.weights.end(), {1, 0, 0, 0});
        }
        body.primitives.push_back(skin);
        sims.meshes.push_back(body);
        Instance sim;
        sim.mesh = 0;
        sim.part = Part::Object;
        sim.lightGroup = LightGroup::Sims;
        sims.instances.push_back(sim);
        ObjectLighting white;
        white.ambient = {1, 1, 1};
        sims.objectLighting = white;
        ScenePose pose;
        pose.joints.push_back({0, {Transform{}}});
        pose.places.push_back({0, Transform{}});
        std::vector<std::array<float, 4>> balls;
        litground::simBalls(sims, pose, balls);
        CHECK(balls.size() == 3);
        if (balls.size() == 3) {
            CHECK(std::fabs(balls[0][0] - 1) < 1e-4f && std::fabs(balls[0][1] - 1) < 1e-4f && std::fabs(balls[0][2] - 1) < 1e-4f);
            CHECK(std::fabs(balls[0][3] - 0.1f) < 1e-3f);
            std::uint32_t up = 0;
            std::memcpy(&up, &balls[2][0], sizeof(up));
            CHECK(up == (191u | (191u << 8) | (191u << 16)));
        }
    }
    // Two rooms side by side on the ground storey, red on the first tile and blue on the second: the
    // floor beside their wall keeps only its own room's colour, in its light and in its average (the
    // colour paled as the room's light pales it, so red's has as much green as blue).
    {
        litground::Inputs rooms;
        rooms.corner = [](int, int, int) { return 0.0f; };
        rooms.floorColor = [](int, int x, int, int) -> std::optional<litground::Color> {
            return x < 1 ? litground::Color{1, 0, 0} : litground::Color{0, 0, 1};
        };
        rooms.outdoors = [](int, int, int, int) { return false; };
        rooms.room = [](int, int x, int, int) { return x < 1 ? 1 : 2; };
        const LitGround split = litground::build(scene, rooms);
        // The last texel of the red room, beside the wall.
        const std::size_t red = 1, blue = 2;
        CHECK(split.rest[red][2] == 0.0f && split.rest[red][0] > 0.0f && std::fabs(split.average[red][1] - split.average[red][2]) < 1e-5f);
        CHECK(split.rest[blue][0] == 0.0f && split.rest[blue][2] > 0.0f && std::fabs(split.average[blue][0] - split.average[blue][1]) < 1e-5f);
    }
    // Nothing without light maps.
    CHECK(litground::build(Scene{}, in).levels == 0);
}

void smoothingKeepsTouchingSurfacesTogether() {
    const auto pyramids = [](float apart) {
        ts2::scene::Primitive p;
        for (const float up : {-1.0f, 1.0f}) {
            const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
            p.positions.insert(p.positions.end(), {0, 0, up * apart / 2});
            p.normals.insert(p.normals.end(), {0, 0, -up});
            for (const auto& [x, y] : {std::pair{1.0f, 0.0f}, {0.0f, 1.0f}, {-1.0f, 0.0f}, {0.0f, -1.0f}}) {
                p.positions.insert(p.positions.end(), {x * 0.1f, y * 0.1f, up * (apart / 2 + 0.05f)});
                p.normals.insert(p.normals.end(), {0, 0, -up});
            }
            for (std::uint32_t i = 0; i < 4; ++i) {
                p.indices.insert(p.indices.end(), {first, first + 1 + i, first + 1 + (i + 1) % 4});
            }
        }
        ts2::scene::smoothSubdivide(p);
        return p.positions[5 * 3 + 2] - p.positions[2];
    };
    CHECK(std::fabs(pyramids(0.002f) - 0.002f) < 1e-6f);
    CHECK(pyramids(0.02f) > 0.03f);
}

void smoothingKeepsHardEdgesSharp() {
    ts2::scene::Primitive p;
    // Two faces of a box meeting at a right angle along x, each with its own copy of the shared edge.
    p.positions = {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 1, 0, -1};
    p.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, -1, 0, 0, -1, 0, 0, -1, 0};
    p.indices = {0, 1, 2, 3, 5, 4};
    ts2::scene::smoothSubdivide(p);
    // Every new vertex on the shared edge lies on it, at its middle.
    bool straight = false;
    for (std::size_t i = 6; i < p.positions.size() / 3; ++i) {
        if (p.positions[i * 3] == 0.5f && p.positions[i * 3 + 1] == 0 && p.positions[i * 3 + 2] == 0) {
            straight = true;
        }
    }
    CHECK(straight && p.indices.size() == 24);
    // Without normals there is nothing to smooth by.
    ts2::scene::Primitive bare;
    bare.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    bare.indices = {0, 1, 2};
    ts2::scene::smoothSubdivide(bare);
    CHECK(bare.indices.size() == 3);
}

// The alien skin is the fifth of the game's skin colours, in any letter case.
void theAlienSkinIsTheFifthSkinColour() {
    CHECK(ts2::scene::alienSkin("6baf064a-85ad-4e37-8d81-a987e9f8da46"));
    CHECK(ts2::scene::alienSkin("6BAF064A-85AD-4E37-8D81-A987E9F8DA46"));
    CHECK(!ts2::scene::alienSkin("00000001-0000-0000-0000-000000000000") && !ts2::scene::alienSkin(""));
}

void compositeAlphaKeepsHowMuchSkinShows() {
    using namespace ts2::scene::textureblend;
    ts2::scene::Image skin{3, 1, {200, 100, 0, 255, 200, 100, 0, 255, 200, 100, 0, 255}};
    const ts2::scene::Image shirt{3, 1, {0, 0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 128}};
    coverAlpha(skin, shirt, nullptr, 255);
    CHECK(skin.rgba[3] == 0 && skin.rgba[7] == 255 && skin.rgba[11] == 127);
    // Through a mask, by the mask's green and the amount, and an all-zero layer pixel covers nothing.
    ts2::scene::Image masked{2, 1, {0, 0, 0, 255, 0, 0, 0, 255}};
    const ts2::scene::Image mask{2, 1, {0, 255, 0, 0, 0, 255, 0, 0}};
    coverAlpha(masked, ts2::scene::Image{2, 1, {9, 9, 9, 255, 0, 0, 0, 0}}, &mask, 255);
    CHECK(masked.rgba[3] == 0 && masked.rgba[7] == 255);
}

void compositeLayersUseTheMipLevelOfTheirSize() {
    using ts2::scene::compositeLayerLevel;
    using Sizes = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    const auto levels = [](std::uint32_t w, std::uint32_t h, std::size_t count) {
        Sizes out;
        for (std::size_t i = 0; i < count; ++i, w = std::max(1u, w / 2), h = std::max(1u, h / 2)) {
            out.emplace_back(w, h);
        }
        return out;
    };
    CHECK(compositeLayerLevel(levels(256, 256, 9), 256, 256) == std::size_t{0});
    CHECK(compositeLayerLevel(levels(1024, 1024, 11), 256, 256) == std::size_t{2});
    CHECK(compositeLayerLevel(levels(512, 256, 10), 128, 64) == std::size_t{2});
    // A texture without the level is shrunk from the nearest one: a skin stored at 1024 alone gives
    // a 512 layer, and a 1024 with two levels gives 256 from its 512.
    CHECK(compositeLayerLevel(levels(1024, 1024, 1), 512, 512) == std::size_t{0});
    CHECK(compositeLayerLevel(levels(1024, 1024, 2), 256, 256) == std::size_t{1});
    // Width and height are halved together, so the sides must reach the wanted ones together.
    CHECK(!compositeLayerLevel(levels(512, 256, 10), 256, 256));
    // Never stretched up.
    CHECK(!compositeLayerLevel(levels(256, 256, 9), 512, 512));
    // Only powers of two are shrunk, any size matches itself, and nothing comes of no levels.
    CHECK(!compositeLayerLevel(Sizes{{300, 300}}, 150, 150));
    CHECK(compositeLayerLevel(Sizes{{300, 200}}, 300, 200) == std::size_t{0});
    CHECK(!compositeLayerLevel(Sizes{}, 0, 0));
    // Shrinking is the game's triangle filter: halving takes 1/16, 7/16, 7/16, 1/16 of four pixels
    // along each side, and 1/2 of the outer one at an edge.
    const auto taps = ts2::scene::triangleTaps(8, 4);
    CHECK(taps.size() == 8 && taps[0].size() == 1 && taps[0][0].index == 0 && taps[0][0].share == 0.5f);
    CHECK(taps[1].size() == 2 && taps[1][0].share == 0.4375f && taps[1][1].index == 1 && taps[1][1].share == 0.0625f);
    CHECK(taps[7].size() == 1 && taps[7][0].index == 3 && taps[7][0].share == 0.5f);
    const auto quarter = ts2::scene::triangleTaps(16, 4);
    CHECK(quarter[3].size() == 2 && quarter[3][0].share == 0.21875f && quarter[3][1].share == 0.03125f && quarter[5][0].share == 0.25f);
    // A white pixel among black ones in a 4 x 1 row halves into 7/16 and 1/16 of white.
    const ts2::scene::Image row{4, 1, {0, 0, 0, 255, 255, 255, 255, 255, 0, 0, 0, 255, 0, 0, 0, 255}};
    const auto halved = ts2::scene::triangleShrink(row, 2, 1);
    CHECK(halved.width == 2 && halved.height == 1 && halved.rgba[0] == 112 && halved.rgba[4] == 16 && halved.rgba[3] == 255);
}

void clicksFindTheNearestImposter() {
    const auto wall = [](std::uint32_t lot, float y) {
        ts2::scene::PaintedTerrain::ImposterPart part;
        part.lot = lot;
        for (const auto& [x, z] : {std::pair{0.0f, 0.0f}, std::pair{10.0f, 0.0f}, std::pair{0.0f, 10.0f}}) {
            part.vertices.insert(part.vertices.end(), {x, y, z, 0, 0, 0, 0});
        }
        part.indices = {0, 1, 2};
        return part;
    };
    std::vector<ts2::scene::PaintedTerrain::ImposterPart> parts{wall(7, 30), wall(9, 20)};
    const std::array<float, 3> eye{2, 0, 2}, ahead{0, 1, 0};
    const auto hit = ts2::scene::imposterHit(parts, eye, ahead);
    CHECK((hit && hit->lot == 9 && hit->distance == 20));
    CHECK((!ts2::scene::imposterHit(parts, {8, 0, 8}, ahead)));
    CHECK((!ts2::scene::imposterHit(parts, eye, {0, -1, 0})));
    parts[1].indices = {0, 1, 200};
    const auto behind = ts2::scene::imposterHit(parts, eye, ahead);
    CHECK((behind && behind->lot == 7));
}

void hillsStandInFront() {
    ts2::scene::PaintedTerrain terrain;
    terrain.columns = terrain.rows = 11;
    terrain.heights.assign(121, 0.0f);
    for (std::size_t x = 0; x < 11; ++x) {
        terrain.heights[5 * 11 + x] = 20;
    }
    const std::array<float, 3> eye{52, 3, 8}, ahead{0, 1, 0};
    CHECK((ts2::scene::groundInFront(terrain, eye, ahead, 90, {})));
    CHECK((!ts2::scene::groundInFront(terrain, eye, ahead, 30, {})));
    CHECK((!ts2::scene::groundInFront(terrain, {52, 3, 21}, ahead, 90, {})));
    CHECK((ts2::scene::groundInFront(terrain, {52, 200, 8}, {0, -1, 0}, 190, {})));
    CHECK((ts2::scene::groundInFront(terrain, {3, 3, 8}, {0.6f, 0.8f, 0}, 100, {})));
    const std::vector<std::array<float, 4>> lots{{40, 40, 60, 60}};
    CHECK((!ts2::scene::groundInFront(terrain, eye, ahead, 90, lots)));
    terrain.heights.resize(50);
    CHECK((!ts2::scene::groundInFront(terrain, eye, ahead, 90, {})));
}

} // namespace

// Change Material's changes reach a lot object's primitives by mesh group (all of them for the whole
// model). "_null" hides them, a material the lot already has is reused and unchanged objects are skipped.
void objectMaterialsFollowChanges() {
    const auto empty = std::filesystem::temp_directory_path() / ("neots2-materials-test-" + std::to_string(std::random_device{}()));
    std::filesystem::create_directories(empty);
    {
        ts2::scene::Assets assets(empty);
        app::ObjectMaterials materials(assets);
        ts2::scene::Scene scene;
        scene.materials.resize(3);
        scene.materials[0].name = "frame_wood";
        scene.materials[1].name = "screen_off";
        scene.materials[2].name = "Screen_On";
        ts2::scene::Mesh mesh;
        mesh.primitives.resize(3);
        mesh.primitives[0] = {.material = 0, .group = "frame"};
        mesh.primitives[1] = {.material = 1, .group = "screen"};
        mesh.primitives[2] = {.material = 1, .group = "screen"};
        scene.meshes.push_back(mesh);
        scene.instances.resize(1);
        scene.instances[0].mesh = 0;
        ts2::sim::World world;
        auto& tv = world.create(kObjectGroup, typed(kFridgeGuid));
        scene.placedObjects.push_back({.object = static_cast<std::uint32_t>(tv.id), .instance = 0});

        materials.update(world, scene);
        CHECK(materials.changed().empty());
        tv.materialChanges = {{"Screen", "screen_on"}};
        ++tv.materialVersion;
        materials.update(world, scene);
        CHECK(materials.changed().size() == 1 && materials.changed()[0].first == 0);
        CHECK((materials.changed()[0].second == std::vector<int>{0, 2, 2}));
        CHECK(scene.materials.size() == 3);
        materials.update(world, scene);
        CHECK(materials.changed().empty());

        tv.materialChanges = {{"", "screen_off"}, {"frame", "tv_null"}, {"screen", "missing"}};
        ++tv.materialVersion;
        materials.update(world, scene);
        CHECK((materials.changed()[0].second == std::vector<int>{ts2::scene::kHiddenMaterial, 1, 1}));
    }
    std::filesystem::remove_all(empty);
}

void sceneRaysMeetPickMeshes() {
    using ts2::scene::SceneRays;
    using ts2::scene::Part;
    auto upright = [](float height) {
        ts2::scene::Primitive p;
        p.positions = {0, -1, 0, 0, 1, 0, 0, 1, height, 0, -1, height};
        p.indices = {0, 1, 2, 0, 2, 3};
        return p;
    };
    ts2::scene::Mesh source, tall, low, sim;
    source.primitives = {upright(1)};
    source.pickRead = true;
    tall.primitives = {upright(2)};
    tall.pickRead = true;
    tall.pick = {upright(0.2f)};
    low.primitives = {upright(0.2f)};
    low.pickRead = true;
    low.pick = {upright(2)};
    sim.primitives = {upright(0.2f)};
    sim.pickRead = true;
    sim.pick = {upright(2)};
    sim.pick[0].joints.assign(16, 255);
    sim.pick[0].weights.assign(16, 0.0f);
    for (std::size_t v = 0; v < 4; ++v) {
        sim.pick[0].joints[v * 4] = 0;
        sim.pick[0].weights[v * 4] = 1;
    }
    ts2::scene::Scene scene;
    scene.meshes = {source, tall, low, sim};
    const std::pair<int, Part> placed[] = {{0, Part::Object}, {1, Part::Object}, {2, Part::Object}, {3, Part::Object}, {1, Part::Wall}, {0, Part::Object}};
    for (std::size_t i = 0; i < std::size(placed); ++i) {
        ts2::scene::Instance instance;
        instance.mesh = placed[i].first;
        instance.part = placed[i].second;
        instance.object = instance.part == Part::Object ? static_cast<std::uint32_t>(10 + i) : 0;
        instance.transform = ts2::scene::Transform::at(static_cast<float>(i), 0, 0, 0);
        scene.instances.push_back(instance);
        if (instance.object != 0) {
            scene.placedObjects.push_back({.object = instance.object, .instance = i});
        }
    }
    ts2::scene::ScenePose pose;
    pose.joints.emplace_back(3, std::vector<ts2::scene::Transform>{ts2::scene::Transform{}});
    SceneRays rays(scene);
    const auto met = [&] {
        std::vector<std::uint32_t> objects;
        for (const auto& hit : rays.trace({10, 0, 0}, SceneRays::Point{15, 0, 0}, pose, {}).hits) {
            objects.push_back(hit.object);
        }
        return objects;
    };
    CHECK((met() == std::vector<std::uint32_t>{12, 13, 0}));
    pose.joints[0].second[0] = ts2::scene::Transform::at(0, 0, 5, 0);
    CHECK((met() == std::vector<std::uint32_t>{12, 0}));
}

// Rays through a scene as drawn: from three quarters up one object's model to another's, meeting
// the start's own model, a wall between (unless hidden) and the target, nearest first.
// The game's neighborhood drift chain, as in effects.package: "nhoodcam" waits 3 s in its sequence,
// then plays "nhoodCamMotion", a metaparticle whose particles play "nhood_cameramotion", whose
// camera block sways the yaw from 0 to 10 degrees over 600 s and sends its position as the goal.
ts2::effects::File driftEffects() {
    using namespace ts2::effects;
    File f;
    auto effect = [&f](const std::string& name, BlockType type) {
        VisualEffect e;
        e.level = 1;
        Component c;
        c.type = static_cast<std::uint8_t>(type);
        e.components.push_back(c);
        f.names[name] = {static_cast<std::uint32_t>(f.effects.size())};
        f.effects.push_back(e);
    };
    effect("nhoodcam", BlockType::Sequence);
    effect("nhoodcammotion", BlockType::MetaParticles);
    effect("nhood_cameramotion", BlockType::Camera);
    SequenceBlock sequence;
    sequence.items = {{{3, 3}, ""}, {{5000, 5000}, "nhoodCamMotion"}};
    f.sequences.push_back(sequence);
    MetaParticleBlock particles;
    particles.life = {5000, 5000};
    particles.damping = 0.9f;
    particles.wander[0] = {{0.05f, 0.15f}, {2.9f, 3.1f}, 0.1f, 0, 0};
    particles.wander[1] = {{0.025f, 0.075f}, {1.9f, 2.1f}, 0.1f, 0, 0};
    particles.effect = "nhood_cameramotion";
    f.metaParticles.push_back(particles);
    CameraBlock camera;
    camera.flags = 0x1860;
    camera.length = 600;
    camera.curves[5].values = {0, 10};
    f.cameras.push_back(camera);
    return f;
}

// The podium turns an eighth of a turn a second while its clip plays. A drag stays until another clip.
void createSimPlatformTurns() {
    constexpr float kEighth = 3.14159265f / 4, kEndless = ts2::scene::kPlatformTurnLength;
    const std::string left = "o-ProceduralCASPlatformRotateCCW", right = "o-proceduralcasplatformrotatecw", reset = "o-caspodiumarea-podiumreset";
    ts2::scene::PlatformTurn turn;
    turn.follow(left, 1000, kEndless, 1, 1500);
    turn.follow(left, 1000, kEndless, 1, 2000);
    CHECK(std::fabs(turn.radians - kEighth) < 1e-4f);
    turn.follow(left, 1000, 2000, 1, 3100);
    CHECK(std::fabs(turn.radians - 2 * kEighth) < 1e-4f);
    turn.follow(right, 4000, kEndless, 1, 5000);
    CHECK(std::fabs(turn.radians - kEighth) < 1e-4f);
    turn.add(0.5f, 5500);
    turn.follow(reset, 3500, 0, 1, 6000);
    CHECK(std::fabs(turn.radians - kEighth - 0.5f) < 1e-4f);
    turn.follow(reset, 7000, 0, 1, 7000);
    CHECK(turn.radians == 0);

    ts2::scene::Rig rig;
    rig.nodes.resize(3);
    rig.nodes[1].parent = rig.nodes[2].parent = 0;
    rig.nodes[2].parent = 1;
    std::vector<ts2::scene::Transform> world{{}, ts2::scene::Transform::at(2, 1, 0, 0.3f), ts2::scene::Transform::at(3, 1, 0, 0)};
    ts2::scene::turnJoint(rig, 1, 2 * kEighth, world);
    CHECK(world[0].m == ts2::scene::Transform{}.m);
    CHECK(std::fabs(world[1].m[3] - 2) < 1e-5f && std::fabs(world[1].m[7] - 1) < 1e-5f);
    CHECK(std::fabs(world[2].m[3] - 2) < 1e-5f && std::fabs(world[2].m[7] - 2) < 1e-5f);
    ts2::scene::turnJoint(rig, 5, 1, world);
    CHECK(std::fabs(world[2].m[3] - 2) < 1e-5f);
}

void clockHandsShowTheTime() {
    using ts2::scene::clockClipMs;
    CHECK(ts2::scene::isClockClip("o-proceduralClockKeepTime") && !ts2::scene::isClockClip("o-proceduralclock"));
    ts2::scene::Rig rig;
    rig.nodes.push_back({"root", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"hourhand_rot", 0, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"minute_rot", 0, {0, 0, 0}, {0, 0, 0, 1}});
    const auto clip = ts2::scene::bindAnimation(rig, ts2::scene::makeClockClip("o-proceduralclockkeeptime"));
    CHECK(clip.rotation[1] >= 0 && clip.rotation[2] >= 0);
    const auto shows = [&](int hour, int minute, float hourDegrees, float minuteDegrees) {
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRig(rig, &clip, clockClipMs(hour, minute), world);
        const auto at = [&](std::size_t node, float degrees) {
            const auto want = ts2::scene::Transform::of({0, 0, 0}, ts2::scene::eulerRotation(0, -degrees, 0)).m;
            const auto& m = world[node].m;
            return std::fabs(m[0] - want[0]) < 1e-3f && std::fabs(m[2] - want[2]) < 1e-3f && std::fabs(m[8] - want[8]) < 1e-3f;
        };
        return at(1, hourDegrees) && at(2, minuteDegrees);
    };
    CHECK(shows(9, 0, 0, 0));
    CHECK(shows(3, 15, 180, 90));
    CHECK(shows(8, 59, -30, 354));
    CHECK(shows(0, 0, 90, 0));
    CHECK(shows(23, 59, 60, 354));
    CHECK(clockClipMs(-1, 75) == clockClipMs(0, 59) && clockClipMs(30, 0) == clockClipMs(23, 0));
}

void createSimCameraGoesFromViewToView() {
    const auto config = [](const char* name, const char* speed) {
        return ts2::camera::parse(std::string("camera \"") + name + "\" CreateASim\nfov 54\nclip 0.1 500\nsetparam interpolatespeedto " + speed +
                                  "\nsetparam interpolatespeedfrom " + speed + "\n")[0];
    };
    const std::array<float, 9> straight{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const std::array<float, 9> left{0, -1, 0, 1, 0, 0, 0, 0, 1};  // a quarter turn about z
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-4f; };

    ts2::scene::CreateSimCamera camera;
    CHECK(!camera.view());
    CHECK(camera.go(config("A", "0.1"), {0, 0, 1}, straight) && !camera.moving());
    CHECK(near(camera.view()->forward()[1], 1) && near(camera.view()->up()[2], 1));

    CHECK(camera.go(config("B", "0.1"), {10, 0, 1}, left) && camera.moving());
    CHECK(near(camera.view()->eye[0], 0));
    camera.step(2500);  // 2500 * 0.02 * 0.1 / 10 = half the way, where the easing is at its middle
    CHECK(near(camera.view()->eye[0], 5) && near(camera.view()->forward()[0], -std::sqrt(0.5f)));
    CHECK(camera.go(config("B", "0.1"), {10, 0, 1}, left) && near(camera.view()->eye[0], 5));
    camera.step(2500);
    CHECK(!camera.moving() && near(camera.view()->eye[0], 10) && near(camera.view()->forward()[0], -1));

    CHECK(camera.go(config("C", "0"), {50, 0, 1}, straight) && !camera.moving() && camera.view()->eye[0] == 50);
    CHECK(camera.go(config("A", "0.1"), {0, 0, 1}, straight) && !camera.moving() && camera.view()->eye[0] == 0);

    CHECK(!camera.go(config("D", "0.1"), {NAN, 0, 1}, straight) && !camera.go(config("D", "0.1"), {1, 0, 1}, {}));
    ts2::camera::Config noFov = config("D", "0.1");
    noFov.fov.reset();
    CHECK(!camera.go(noFov, {1, 0, 1}, straight) && camera.view()->eye[0] == 0);
}

void faceSlidersFollowTheGame() {
    using namespace ts2::scene;
    // The track spreads each side over its own limit, and the value comes back from the position.
    CHECK(sliderPosition(1.5f, -1.5f, 1.5f) == 100 && sliderPosition(-0.75f, -1.5f, 1.5f) == -50 && sliderPosition(9, -1.5f, 1.5f) == 100);
    CHECK(std::abs(sliderValue(-50, -1.5f, 1.5f) + 0.75f) < 1e-6f && sliderValue(100, -1.5f, 1.5f) == 1.5f && sliderValue(0, -1.5f, 1.5f) == 0);
    CHECK(snappedPosition(9) == 0 && snappedPosition(-9) == 0 && snappedPosition(10) == 10);
    FaceSlider brow;
    brow.negativeScale = 0.5f;
    brow.positiveScale = 0.25f;
    CHECK(sliderEffect(-1, brow) == -0.5f && sliderEffect(2, brow) == 0.5f);

    // One drag is one step, and a preset sets every slider back to 0.
    std::vector<FaceStep> steps;
    addSliderStep(steps, "a", 0.3f);
    addSliderStep(steps, "a", 0.2f);
    addSliderStep(steps, "b", 0.1f);
    CHECK(steps.size() == 2 && std::abs(sliderValueOf(steps, "a") - 0.5f) < 1e-6f);
    addPresetStep(steps, "p", "brow", 1);
    CHECK(sliderValueOf(steps, "a") == 0 && presetWeightOf(steps, "p") == 1);
    addPresetStep(steps, "p", "brow", 0.5f);
    CHECK(steps.size() == 3 && steps.back().weight == 1);
    addSliderStep(steps, "a", -0.4f);
    CHECK(std::abs(sliderValueOf(steps, "a") + 0.4f) < 1e-6f && presetWeightOf(steps, "p") == 0);

    // A part shows the families its name list names, where each first comes, in the record of the
    // Sim's age and gender, and leaves out a family the list doesn't name.
    OutfitCatalog catalog;
    const auto slider = [](const char* name, const char* family, std::uint32_t age) {
        FaceSlider s;
        s.name = name;
        s.family = family;
        s.age = age;
        s.gender = 3;
        return s;
    };
    catalog.faceSliders = {slider("In Out", "f0", 0xF8), slider("Up", "f1", 0xE1), slider("Up", "f1", 0xF8), slider("Thick", "f2", 0xF8)};
    CatalogBins bins;
    bins.nameLists["modifiers_1brow"] = {"Thick", "Thick", "Up", "Up", "Missing"};
    const auto shown = partSliders(bins, catalog, "modifiers_1brow", 0x08, 2);
    CHECK(shown.size() == 2 && shown[0]->family == "f2" && shown[1] == &catalog.faceSliders[2]);
    CHECK(partSliders(bins, catalog, "modifiers_0face", 0x08, 2).empty());
    catalog.faceSliders[3].key = {5, 6, 7, 0};
    bins.nameListGroups["modifiers_1brow"] = 2;
    bins.texts[{8, 9}] = {"Brow Thickness"};
    bins.packages.push_back({{{5, 6, 7, 0}, {1, 3, 3, 0}, 0, std::nullopt, {0, 8, 9, 0}, 2}, {{5, 6, 7, 0}, {1, 2, 3, 0}, 0, std::nullopt, {0, 8, 9, 0}, 1}});
    CHECK((partSliderTips(bins, "modifiers_1brow", catalog.faceSliders[3]) == std::array<std::string, 2>{"Brow Thickness", "Brow Thickness"}));
    SliderTips oneSided;
    oneSided.add(1, "Large");
    CHECK((oneSided.tips() == std::array<std::string, 2>{"", "Large"}));
    const auto preset = [](std::uint32_t instance, const char* family, std::uint32_t gender) {
        CatalogPart p;
        p.key = {0x8C93E35C, 0x10, instance, 0};
        p.family = family;
        p.age = 0x08;
        p.gender = gender;
        return p;
    };
    catalog.faceTemplates = {preset(1, "p1", 2), preset(2, "p2", 2), preset(3, "p2", 2), preset(4, "p3", 1)};
    bins.nameListGroups["archetypes_1brows"] = 0x7F;
    bins.collections = {{{0x6C4F359D, 0x7F, 0x55, 0}, collectionKind("archetype"), 0, 32}};
    const ts2::scenegraph::Link bin{0x6C4F359D, 0x7F, 0x55, 0};
    bins.packages = {{{{0x8C93E35C, 0x10, 1, 0}, bin, 2, std::nullopt},
                      {{0x8C93E35C, 0x10, 3, 0}, bin, 0, std::nullopt},
                      {{0x8C93E35C, 0x10, 2, 0}, bin, 1, std::nullopt},
                      {{0x8C93E35C, 0x10, 4, 0}, bin, 3, std::nullopt}}};
    const auto presets = partPresets(bins, catalog, "archetypes_1brows", 0x08, 2);
    CHECK(presets.size() == 2 && presets[0] == &catalog.faceTemplates[2] && presets[1]->family == "p1");
    CHECK(partPresets(bins, catalog, "archetypes_2eyes", 0x08, 2).empty());
}

void createSimCameraZooms() {
    const auto config = [](const char* name) {
        return ts2::camera::parse(std::string("camera \"") + name +
                                  "\" CreateASim\nfov 54\nclip 0.1 500\nsetparam interpolatespeedto 0.1\nsetparam interpolatespeedfrom 0.1\n"
                                  "setparam minzoom 0\nsetparam maxzoom 2\nsetparam keyboardzoomspeed 0.05\nsetparam zoomelevation -90\n")[0];
    };
    const std::array<float, 9> straight{1, 0, 0, 0, 1, 0, 0, 0, 1};
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-4f; };
    ts2::scene::CreateSimCamera camera;
    camera.zoom(1);
    CHECK(camera.go(config("A"), {0, 0, 1}, straight));
    camera.step(100);  // 0.9 of a unit, straight up at this elevation
    CHECK(near(camera.view()->eye[2], 1.9f) && near(camera.view()->eye[1], 0));
    camera.step(1000);
    CHECK(near(camera.view()->eye[2], 3));
    camera.zoom(-1);
    camera.step(5000);
    CHECK(near(camera.view()->eye[2], 1));
    camera.zoom(1);
    camera.step(1000);
    CHECK(camera.go(config("B"), {10, 0, 1}, straight) && near(camera.view()->eye[2], 3));
    camera.step(5000);
    CHECK(!camera.moving() && near(camera.view()->eye[2], 1) && near(camera.view()->eye[0], 10));
    // The wheel moves the zoom a unit a notch (the default sensitivity), within the range.
    // The view glides there.
    camera.zoom(0);
    camera.wheel(1.5f);
    camera.step(10);
    CHECK(camera.view()->eye[2] > 1.2f && camera.view()->eye[2] < 2.4f);
    camera.step(1000);
    CHECK(near(camera.view()->eye[2], 2.5f));
    camera.wheel(5);
    camera.step(1000);
    CHECK(near(camera.view()->eye[2], 3));
    camera.wheel(-10);
    camera.step(1000);
    CHECK(near(camera.view()->eye[2], 1));
}

void editsUndoAndRedo() {
    ts2::scene::EditHistory<int> history;
    history.push(1, ~0u);
    CHECK(!history.canUndo() && !history.undo());
    history.push(2, 2);
    history.push(3, 4);
    auto step = history.undo();
    CHECK(step && step->state == 2 && step->changed == 4);
    step = history.undo();
    CHECK(step && step->state == 1 && step->changed == 2 && !history.canUndo());
    step = history.redo();
    CHECK(step && step->state == 2 && step->changed == 2 && history.canRedo());
    history.push(9, 8);
    CHECK(!history.canRedo() && history.undo()->state == 2);
    history.push(9, 8);
    step = history.takeBack();
    CHECK(step && step->state == 2 && step->changed == 8 && !history.canRedo());
    for (int i = 0; i < 300; ++i) {
        history.push(i, 1);
    }
    int steps = 0;
    while (history.undo()) {
        ++steps;
    }
    CHECK(steps == 99);
}

void effectCameraNameIsTheCamerasOwn() {
    ts2::effects::File f;
    f.cameras.emplace_back().name = "CAS_Family";
    ts2::effects::VisualEffect effect;
    effect.level = 1;
    auto& part = effect.components.emplace_back();
    part.type = static_cast<std::uint8_t>(ts2::effects::BlockType::Camera);
    part.index = 0;
    f.names["cascam_family_effect"] = {0};
    f.effects.push_back(effect);
    CHECK(ts2::scene::effectCameraName(f, "CASCam_Family_Effect") == "CAS_Family");
    CHECK(ts2::scene::effectCameraName(f, "smoke").empty());
    f.effects[0].components[0].index = 9;  // a broken file's camera past the end
    CHECK(ts2::scene::effectCameraName(f, "CASCam_Family_Effect").empty());
}

// Steps a drift `seconds` long at 120 steps a second, keeping the last step that asked for anything.
ts2::scene::HoodDrift::Step runDrift(ts2::scene::HoodDrift& drift, const std::array<float, 3>& target, float seconds, bool* folded = nullptr) {
    ts2::scene::HoodDrift::Step last;
    for (int i = 0; i < static_cast<int>(seconds * 120); ++i) {
        const auto step = drift.step(target, 1.0f / 120);
        if (folded && step.foldSway) {
            *folded = true;
        }
        if (step.goal || step.sway) {
            last = step;
        }
    }
    return last;
}

// It starts on the 31st resting step, where the camera looks, and moves nothing until the
// sequence's 3 s wait is over. Then the particle starts on the base and the sway is folded once.
void hoodDriftStartsAfterRestAndWait() {
    auto drift = ts2::scene::HoodDrift::load(driftEffects(), 7);
    CHECK(drift);
    const std::array<float, 3> target{500, 600, 312.5f};
    for (int i = 0; i < 30; ++i) {
        const auto step = drift->step(target, 1.0f / 120);
        CHECK(!step.goal && !step.sway && !step.foldSway);
    }
    CHECK(!drift->running());
    drift->step(target, 1.0f / 120);
    CHECK(drift->running());
    bool folded = false;
    CHECK(!runDrift(*drift, target, 2.9f, &folded).goal && !folded);
    const auto first = runDrift(*drift, target, 0.2f, &folded);
    CHECK(folded && first.goal && first.sway);
    CHECK(first.goal && (*first.goal)[2] == 312.5f && std::abs((*first.goal)[0] - 500) < 1 && std::abs((*first.goal)[1] - 600) < 1);
    folded = false;
    runDrift(*drift, target, 1, &folded);
    CHECK(!folded);
    // The rest is time, not steps: two long steps start it as surely as 31 short ones.
    auto slow = ts2::scene::HoodDrift::load(driftEffects(), 7);
    CHECK(slow);
    slow->step(target, 0.2f);
    CHECK(!slow->running());
    slow->step(target, 0.2f);
    CHECK(slow->running());
}

// Mouse or keys end it at once, and the next one waits 30 resting steps again and starts from
// where the camera looks then.
void hoodDriftInterruptRestartsFromTheCamera() {
    auto drift = ts2::scene::HoodDrift::load(driftEffects(), 7);
    CHECK(drift);
    runDrift(*drift, {0, 0, 0}, 5);
    drift->interrupt();
    CHECK(!drift->running());
    const std::array<float, 3> moved{900, 100, 312.5f};
    for (int i = 0; i < 30; ++i) {
        CHECK(!drift->step(moved, 1.0f / 120).goal);
    }
    const auto step = runDrift(*drift, moved, 3.2f);
    CHECK(step.goal && std::abs((*step.goal)[0] - 900) < 2 && std::abs((*step.goal)[1] - 100) < 2);
}

// A lot's new imposter takes the place of its old one. The other lots keep their texture numbers, so
// nothing else needs uploading again, and the old textures are let go.
void replacingAnImposterKeepsTheOthersNumbers() {
    using namespace ts2::scene;
    const Image picture{2, 2, std::vector<std::uint8_t>(16, 255), {}, 0, {}};
    const auto lotWith = [&](PaintedTerrain& terrain, std::uint32_t lot, std::uint32_t texture, int lightMap) {
        PaintedTerrain::ImposterPart part;
        part.lot = lot;
        part.texture = texture;
        part.lightMap = lightMap;
        terrain.imposters.push_back(part);
    };
    PaintedTerrain terrain;
    for (int i = 0; i < 3; ++i) {
        terrain.imposterTextures.push_back(picture);
    }
    lotWith(terrain, 1, 0, 1);
    lotWith(terrain, 2, 2, -1);
    const SharedImages heldElsewhere = terrain.imposterTextures;
    PaintedTerrain with;
    with.imposterTextures.push_back(picture);
    with.imposterTextures.push_back(picture);
    lotWith(with, 1, 0, 1);
    replaceImposter(terrain, 1, std::move(with));
    CHECK(terrain.imposters.size() == 2 && terrain.imposterTextures.size() == 5);
    CHECK(terrain.imposters[0].lot == 2 && terrain.imposters[0].texture == 2);
    CHECK(terrain.imposters[1].lot == 1 && terrain.imposters[1].texture == 3 && terrain.imposters[1].lightMap == 4);
    CHECK(terrain.imposterTextures[0].width == 1 && terrain.imposterTextures[1].width == 1);
    CHECK(terrain.imposterTextures[2].width == 2 && terrain.imposterTextures[3].width == 2 && terrain.imposterTextures[4].width == 2);
    // A scene holding the same images keeps its own.
    CHECK(heldElsewhere.size() == 3 && heldElsewhere[0].width == 2);
}

// A lot's imposter is drawn again square on to each of its rectangles: a wall from 5 tiles in front
// of the side its texture faces, seeing half a tile either way, and a floor slice from the top
// camera's height onto its slab. The quads are a fence and a pool floor cell of the Smiths' lot.
void imposterShotsFollowTheGameLayout() {
    using namespace ts2::scene;
    using Kind = PaintedTerrain::ImposterPart::Kind;
    LotImposter imposter;
    LotImposter::Part fence;
    fence.kind = Kind::Wall;
    fence.texture = "walls_12";
    // Both sides of one fence, each with its own rectangle.
    fence.vertices = {29, 40, 0, 0.0078125f, 0.1328125f, 0, 0,       17, 40, 0, 0.7578125f, 0.1328125f, 0, 0,
                      17, 40, 1.11174f, 0.7578125f, 0.0078125f, 0, 0, 29, 40, 1.11174f, 0.0078125f, 0.0078125f, 0, 0,
                      17, 40, 0, 0.0078125f, 0.2734375f, 0, 0,       29, 40, 0, 0.7578125f, 0.2734375f, 0, 0,
                      29, 40, 1.11174f, 0.7578125f, 0.1484375f, 0, 0, 17, 40, 1.11174f, 0.0078125f, 0.1484375f, 0, 0};
    fence.indices = {0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7};
    LotImposter::Part slice;
    slice.kind = Kind::Slice;
    slice.texture = "slices_0";
    slice.vertices = {12, 12, -2.625f, 0.0078125f, 0.0703125f, 0, 0, 16, 12, -2.625f, 0.0703125f, 0.0703125f, 0, 0,
                      16, 16, -2.625f, 0.0703125f, 0.0078125f, 0, 0, 12, 16, -2.625f, 0.0078125f, 0.0078125f, 0, 0};
    slice.indices = {0, 1, 2, 0, 2, 3};
    imposter.parts = {fence, slice};

    const auto heights = imposterSliceHeights(imposter);
    CHECK(heights.size() == 1 && heights[0] == -2.625f);
    const auto shots = imposterShots(imposter, {-2.625f, -2.375f});
    CHECK(shots.size() == 3);
    if (shots.size() != 3) {
        return;
    }
    const auto close = [](float a, float b) { return std::abs(a - b) < 1e-3f; };
    // The outer side faces away from the lot (+y), the inner side into it.
    CHECK(shots[0].layer == ImposterShot::Layer::Walls && close(shots[0].eye[1], 45) && close(shots[0].target[0], 23));
    CHECK(close(shots[0].rect[2], 0.7578125f) && close(shots[0].rect[3], 0.1328125f));
    CHECK(close(shots[0].orthographic[1], 6) && close(shots[0].orthographic[3], 0.55587f) && close(shots[0].up[2], 1));
    CHECK(close(shots[0].nearPlane, 4.5f) && close(shots[0].farPlane, 5.5f));
    CHECK(close(shots[1].eye[1], 35));
    // The slice's slab reaches 0.5 down and half the way up to the next height.
    CHECK(shots[2].layer == ImposterShot::Layer::Floors && close(shots[2].eye[0], 14) && close(shots[2].eye[2], 100));
    CHECK(close(shots[2].orthographic[1], 2) && close(shots[2].up[1], 1));
    CHECK(close(shots[2].nearPlane, 100 - (-2.625f + 0.125f)) && close(shots[2].farPlane, 100 - (-2.625f - 0.5f)));
}

// High imposter pictures come back from the cache only for the lot package they were made from, and
// a broken file gives none.
void imposterCacheKeepsPicturesForTheirPackage() {
    namespace fs = std::filesystem;
    using namespace ts2::scene;
    const fs::path root = fs::temp_directory_path() / ("neots2-imposter-cache-test-" + std::to_string(std::random_device{}()));
    const fs::path file = imposterCacheFile(root, fs::path("N002_Lot10.package"));
    CHECK(file.filename() == "N002_Lot10.neoimposter");
    Image page{8, 4, std::vector<std::uint8_t>(8 * 4 * 4, 0)};
    for (std::size_t i = 0; i < page.rgba.size(); i += 4) {
        page.rgba[i] = 200;
        page.rgba[i + 3] = 255;
    }
    DrawnImposter drawn;
    drawn.pictures = compressedImposterPictures({{"walls_0", page}});
    const auto& pictures = drawn.pictures;
    CHECK(pictures.at("walls_0").blockFormat == 8 && pictures.at("walls_0").blockLevels.at(0).size() == 2 * 16 && pictures.at("walls_0").rgba.empty());
    const ImposterCacheKey key{1234, 5678, 35};
    CHECK(writeImposterCache(file, key, drawn));
    const auto read = readImposterCache(file, key);
    CHECK(read && !read->layout && read->pictures.size() == 1 && read->pictures.at("walls_0").width == 8 &&
          read->pictures.at("walls_0").blockLevels == pictures.at("walls_0").blockLevels);
    // Made from another state of the package.
    CHECK(!readImposterCache(file, {1234, 5679}));
    // Cut short.
    fs::resize_file(file, fs::file_size(file) - 1);
    CHECK(!readImposterCache(file, key));
    // With a layout of its own.
    LotImposter::Part wall;
    wall.texture = "walls_0";
    wall.vertices.assign(21, 0.5f);
    wall.indices = {0, 1, 2};
    drawn.layout.emplace().parts = {wall};
    drawn.objects = {{"stairsLOD90", {{"wood_brownLOD90", "woodLOD90"}}, Transform::at(3, 4, 5, 1)}};
    CHECK(writeImposterCache(file, key, drawn));
    const auto laidOut = readImposterCache(file, key);
    CHECK(laidOut && laidOut->layout && laidOut->layout->parts.size() == 1 && laidOut->layout->parts[0].texture == "walls_0" &&
          laidOut->layout->parts[0].vertices == wall.vertices && laidOut->layout->parts[0].indices == wall.indices);
    CHECK(laidOut && laidOut->objects.size() == 1 && laidOut->objects[0].model == "stairsLOD90" && laidOut->objects[0].place.m == drawn.objects[0].place.m &&
          laidOut->objects[0].overrides.size() == 1 && laidOut->objects[0].overrides[0].group == "woodLOD90");
    // A corner that isn't there.
    drawn.layout->parts[0].indices = {0, 1, 3};
    CHECK(writeImposterCache(file, key, drawn) && !readImposterCache(file, key));
    // Asking for a huge picture.
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out.write("NEOIMPST", 8);
        const std::uint32_t version = 9, count = 1;
        out.write(reinterpret_cast<const char*>(&version), 4);
        out.write(reinterpret_cast<const char*>(&key.packageSize), 8);
        out.write(reinterpret_cast<const char*>(&key.packageTime), 8);
        out.write(reinterpret_cast<const char*>(&key.season), 4);
        out.write(reinterpret_cast<const char*>(&count), 4);
        const std::uint8_t length = 1;
        const std::uint32_t side = 0x10000, format = 8, size = 0xFFFFFFFF;
        out.write(reinterpret_cast<const char*>(&length), 1);
        out.write("t", 1);
        for (const std::uint32_t v : {side, side, format, size}) {
            out.write(reinterpret_cast<const char*>(&v), 4);
        }
    }
    CHECK(!readImposterCache(file, key));
    std::error_code error;
    fs::remove_all(root, error);
}

void houseLightComesBackOnlyForWhatItWasMadeFrom() {
    namespace fs = std::filesystem;
    using namespace ts2::scene;
    Scene house;
    house.images.resize(4);
    house.instances.resize(3);
    house.instances[0].lightMap = 3;
    house.instances[0].incidenceMap = 1;
    house.instances[1].lightMap = 3;
    house.instances[2].lightMap = 9;
    CHECK((houseLightImages(house) == std::vector<int>{1, 3}));

    HouseLight light;
    light.maps.push_back(Image{4, 2, std::vector<std::uint8_t>(32, 7)});
    for (std::size_t i = 0; i < 8; ++i) {
        light.maps[0].rgba[i] = static_cast<std::uint8_t>(i * 31);
    }
    Image blocks{8, 4};
    blocks.blockFormat = kDxt5;
    blocks.blockLevels = {std::vector<std::uint8_t>(32, 1), std::vector<std::uint8_t>(16, 2)};
    light.maps.push_back(blocks);
    light.margin = 1;
    light.width = 3;
    light.height = 2;
    light.sun = {0, 50, 100, 150, 200, 255};
    const auto same = [&](const std::optional<HouseLight>& read) {
        return read && read->maps.size() == 2 && read->maps[0].rgba == light.maps[0].rgba && read->maps[0].width == 4 && read->maps[1].blockLevels == blocks.blockLevels &&
               read->maps[1].blockFormat == kDxt5 && read->margin == 1 && read->width == 3 && read->height == 2 && read->sun == light.sun;
    };
    const auto bytes = writeHouseLight(light, "lot 10 night");
    CHECK(same(readHouseLight(bytes, "lot 10 night")));
    CHECK(!readHouseLight(bytes, "lot 10 day") && !readHouseLight(bytes, "lot 10 nigh") && !readHouseLight(bytes, ""));
    for (std::size_t n = 0; n < bytes.size(); ++n) {
        CHECK(!readHouseLight(std::span(bytes).first(n), "lot 10 night"));
    }
    HouseLight wrong = light;
    wrong.sun.pop_back();
    CHECK(writeHouseLight(wrong, "x").empty() && writeHouseLight(light, "").empty());

    const fs::path root = fs::temp_directory_path() / ("neots2-house-light-test-" + std::to_string(std::random_device{}()));
    const fs::path night = houseLightFile(root / "N002", fs::path("N002_Lot10.package"), "night/..\\x", 35);
    CHECK(night.filename() == "N002_Lot10.nightx.35.neolight");
    const fs::path day = houseLightFile(root / "N002", fs::path("N002_Lot10.package"), "day", 35);
    CHECK(saveHouseLight(night, light, "n") && saveHouseLight(day, light, "d"));
    CHECK(same(loadHouseLight(night, "n")) && !loadHouseLight(night, "d") && !loadHouseLight(root / "none.neolight", "n"));
    CHECK(houseLightKept(night, "n") && !houseLightKept(night, "d") && !houseLightKept(root / "none.neolight", "n"));
    const auto now = fs::file_time_type::clock::now();
    fs::last_write_time(night, now - std::chrono::hours(2));
    fs::last_write_time(day, now - std::chrono::hours(1));
    CHECK(loadHouseLight(night, "n"));
    trimHouseLight(root, fs::file_size(night) * 2);
    CHECK(fs::exists(night) && fs::exists(day));
    trimHouseLight(root, fs::file_size(night) + 1);
    CHECK(fs::exists(night) && !fs::exists(day));
    std::error_code error;
    fs::remove_all(root, error);
}

void imposterTexturesArePackedLikeTheGames() {
    using namespace ts2::scene;
    RectPacker packer(128);
    const auto first = packer.add(100, 20), second = packer.add(100, 20), third = packer.add(28, 128);
    CHECK(first && second && *first == (std::array<int, 2>{0, 0}));
    CHECK(second && ((*second)[1] == 20 || (*second)[0] == 100));
    CHECK(!packer.add(129, 1) && !RectPacker(128).add(1, 129));
    RectPacker full(16);
    CHECK(full.add(16, 16) && !full.add(1, 1));
    (void)third;
}

// A cut's picture gives a square of 4 by 4 tiles for each place it shows something, seen from both sides.
void imposterSlicesCoverOnlyWhatShows() {
    using namespace ts2::scene;
    ImposterCut empty{1, {kImposterSide, kImposterSide, std::vector<std::uint8_t>(kImposterSide * kImposterSide * 4, 0)}};
    CHECK(imposterSlices({empty}).empty());
    ImposterCut cut = empty;
    cut.height = 3;
    // The bottom left tile, 2 texels a side.
    cut.picture.rgba[(std::size_t{kImposterSide - 1} * kImposterSide) * 4 + 3] = 255;
    const auto parts = imposterSlices({empty, cut});
    CHECK(parts.size() == 1);
    if (parts.size() != 1) {
        return;
    }
    CHECK(parts[0].kind == PaintedTerrain::ImposterPart::Kind::Slice && parts[0].indices.size() == 12);
    float most = 0;
    for (std::size_t v = 0; v + 6 < parts[0].vertices.size(); v += 7) {
        most = std::max({most, parts[0].vertices[v], parts[0].vertices[v + 1]});
        CHECK(parts[0].vertices[v + 2] == 3);
    }
    CHECK(most == 4);
    const auto shots = imposterCutShots({1, 3});
    CHECK(shots.size() == 2 && shots[1].layer == ImposterShot::Layer::Floors && std::abs(shots[1].farPlane - (100 - 2.5f)) < 1e-3f);
}

// The imposter layers take the parts of a lot as the game tags them.
void imposterLayersTakeTheGamesParts() {
    using namespace ts2::scene;
    using L = ImposterShot::Layer;
    Instance terrain;
    Instance groundFloor;
    groundFloor.part = Part::Floor;
    groundFloor.level = 1;
    Instance stage = groundFloor;
    stage.onStage = true;
    Instance pool = groundFloor;
    pool.poolWater = true;
    Instance upstairs = groundFloor;
    upstairs.level = 2;
    Instance ceiling = upstairs;
    ceiling.underside = Underside::Floor;
    Instance door;
    door.part = Part::Object;
    door.objectType = 8;
    Instance stairs = door;
    stairs.objectType = 10;
    Instance sim = door;
    sim.objectType = 0;
    sim.lightGroup = LightGroup::Sims;
    CHECK(inImposterLayer(terrain, L::Ground, 1) && inImposterLayer(groundFloor, L::Ground, 1));
    CHECK(!inImposterLayer(groundFloor, L::Floors, 1) && inImposterLayer(stage, L::Floors, 1) && !inImposterLayer(stage, L::Ground, 1));
    CHECK(inImposterLayer(pool, L::Ground, 1) && !inImposterLayer(pool, L::Floors, 1) && inImposterLayer(upstairs, L::Floors, 1));
    CHECK(!inImposterLayer(ceiling, L::Floors, 1) && !inImposterLayer(ceiling, L::Ground, 1));
    CHECK(inImposterLayer(door, L::Walls, 1) && !inImposterLayer(stairs, L::Walls, 1) && !inImposterLayer(sim, L::Walls, 1));
    Instance driveway = door;
    driveway.objectType = kRugType;
    driveway.level = 1;
    CHECK(inImposterLayer(driveway, L::Ground, 1) && !inImposterLayer(driveway, L::Floors, 1) && !inImposterLayer(driveway, L::Walls, 1));
    driveway.level = 2;
    CHECK(!inImposterLayer(driveway, L::Ground, 1) && inImposterLayer(driveway, L::Floors, 1) && !inImposterLayer(driveway, L::Walls, 1));
    door.hidden = true;
    CHECK(!inImposterLayer(door, L::Walls, 1));
}

// Imposter textures are filled from their shots averaged down, wall rectangles padded by their
// repeated edges, and the terrain and its light map faded over 4 rings at the lot's edge for every
// 128 texels, the light map doubled from the lot's.
void imposterPagesFinishAsTheGamesDo() {
    using namespace ts2::scene;
    ImposterPages pages(256);
    ImposterShot wall;
    wall.layer = ImposterShot::Layer::Walls;
    wall.texture = "walls_0";
    wall.rect = {16 / 256.0f, 16 / 256.0f, 20 / 256.0f, 18 / 256.0f};
    // 4 x 2 texels drawn at 2x: each texel averages a 2 x 2 block of 0 and 200.
    Image picture{8, 4, {}};
    for (unsigned i = 0; i < 8 * 4; ++i) {
        const std::uint8_t v = (i % 2) ? 200 : 0;
        picture.rgba.insert(picture.rgba.end(), {v, v, v, 255});
    }
    pages.put(wall, picture, 2);
    pages.put(wall, Image{3, 3, std::vector<std::uint8_t>(36, 9)}, 2);  // the wrong size, left out
    ImposterShot terrain;
    terrain.layer = ImposterShot::Layer::Ground;
    terrain.texture = "terrain";
    terrain.rect = {0, 0, 1, 1};
    pages.put(terrain, Image{512, 512, std::vector<std::uint8_t>(512 * 512 * 4, 255)}, 2);
    // A lot light map 8 texels a tile, 8 by 8 tiles, all 100.
    const Image lotLight{64, 64, std::vector<std::uint8_t>(64 * 64 * 4, 100)};
    auto done = pages.finish(&lotLight, 10, 20);
    const auto at = [&](const std::string& name, int x, int y, int c) {
        return int(done[name].rgba[(std::size_t(y) * 256 + std::size_t(x)) * 4 + std::size_t(c)]);
    };
    CHECK(at("walls_0", 16, 16, 0) == 100 && at("walls_0", 19, 17, 3) == 255);
    // Padded by 2 texels at 256, corners too, and no further.
    CHECK(at("walls_0", 14, 14, 0) == 100 && at("walls_0", 21, 19, 3) == 255 && at("walls_0", 13, 16, 3) == 0);
    // The lot is 40 by 80 texels at the bottom left. Its outer ring is clear, then 1/8, 2/8 and on.
    CHECK(at("terrain", 0, 255, 3) == 0 && at("terrain", 1, 200, 3) == 32 && at("terrain", 7, 200, 3) == 223);
    CHECK(at("terrain", 8, 200, 3) == 255 && at("terrain", 20, 176, 3) == 0 && at("terrain", 20, 175, 3) == 255);
    CHECK(at("terrain", 20, 254, 3) == 32);
    // The light map is the lot's doubled where the lot's covers, and clear beside the lot.
    CHECK(at("terrainLmap", 12, 240, 0) == 200 && at("terrainLmap", 41, 250, 3) == 0 && at("terrainLmap", 0, 250, 0) == 0);
}

// A rug lies on the floor under it, lit by that floor's light map from the lot's position, and a
// stage quarter lifts it. Laid again after a move, it writes over its own mesh and keeps its material.
void rugsLieOnTheFloorLight() {
    using namespace ts2::scene;
    Scene scene;
    scene.groundLevel = 0;
    scene.floorHeight = [](int, float x, float) { return x * 0.5f; };
    scene.stageQuarter = [](int, int x, int y, std::size_t quarter) { return x == 3 && y == 2 && quarter == 3; };
    scene.lightMaps.emplace();
    Image map;
    map.width = 8 * 10;
    map.height = 8 * 20;
    scene.images.push_back(map);
    scene.lightMaps->floors = {0};
    Material own;
    own.name = "rug texture";
    own.unlit = true;
    scene.materials = {own, Material{}};
    Mesh texinfo;
    texinfo.name = "rugtexinfo";
    Primitive p;
    p.material = 1;
    // One tile's low-y quarter, around the object's origin at a tile centre.
    p.positions = {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0, 0};
    p.uvs = {0, 0, 1, 0, 0.5f, 0.5f};
    p.indices = {0, 1, 2};
    texinfo.primitives.push_back(p);
    Mesh ownMesh;
    ownMesh.primitives.push_back(p);
    ownMesh.primitives[0].material = 0;
    scene.meshes = {texinfo, ownMesh};
    scene.meshes[0].recipe = std::make_shared<const ModelRecipe>();
    Instance rug;
    rug.mesh = 1;
    CHECK(layRug(scene, rug, 0, 0, 1, Transform::at(2.5f, 2.5f, 0, 0), false));
    CHECK(scene.meshes[0].recipe && !scene.meshes[2].recipe);
    CHECK(rug.mesh == 2 && rug.lightMap == 0 && rug.lightMapOnly && std::abs(rug.lightMapGain - 1.6f) < 1e-6f);
    const Primitive& laid = scene.meshes[2].primitives[0];
    const Material& m = scene.materials[static_cast<std::size_t>(laid.material)];
    CHECK(m.name == "rug texture rug" && m.alpha == AlphaMode::Blend && !m.unlit && m.layer == -2 && m.clamp);
    // The vertex at (2, 2): the floor's height there, over its light map at x / 10 and y / 20.
    CHECK(std::abs(laid.positions[2] - (1.0f + 2 * kFloorLift)) < 1e-5f);
    CHECK(std::abs(laid.lightUvs[0] - 0.2f) < 1e-6f && std::abs(laid.lightUvs[1] - 0.1f) < 1e-6f);
    CHECK(scene.meshes[2].pickRead && scene.meshes[2].pick.size() == 1 && scene.meshes[2].pick[0].material == -1);
    // Moved one tile along x onto a stage quarter: the same mesh, raised, the material found again.
    const std::size_t materials = scene.materials.size();
    CHECK(layRug(scene, rug, 0, 0, 1, Transform::at(3.5f, 2.5f, 0, 0), true));
    const Primitive& moved = scene.meshes[2].primitives[0];
    CHECK(rug.mesh == 2 && scene.meshes.size() == 3 && scene.materials.size() == materials);
    CHECK(std::abs(moved.positions[2] - (1.5f + 2 * kFloorLift + kStageHeight)) < 1e-5f);
    CHECK(std::abs(moved.lightUvs[0] - 0.3f) < 1e-6f);
    Instance held = rug;
    liftRug(held, 1);
    CHECK(held.mesh == 1 && held.lightMap == -1 && held.incidenceMap == -1 && !held.lightMapOnly && held.lightMapGain == Instance{}.lightMapGain);
    // A rug in its own colour takes no light from the room.
    Instance dance;
    dance.mesh = 1;
    CHECK(layRug(scene, dance, 0, 0, 1, Transform::at(2.5f, 2.5f, 0, 0), false, true));
    const Material& shown = scene.materials[static_cast<std::size_t>(scene.meshes[static_cast<std::size_t>(dance.mesh)].primitives[0].material)];
    CHECK(dance.lightMap == -1 && shown.unlit && shown.alpha == AlphaMode::Blend && shown.layer == -2 && shown.neverWritesDepth);
    ts2::objd::ObjectDefinition definition;
    definition.fields.resize(ts2::objd::kMaxFields, 0);
    definition.fields[ts2::objd::field::kType] = kRugType;
    definition.fields[ts2::objd::field::kRugColor] = 1;
    CHECK(!showsOwnColor(definition));
    definition.fields[ts2::objd::field::kRugColor] = 3;
    CHECK(showsOwnColor(definition));
    // A level with no floor light map leaves the rug as it is.
    rug.level = 1;
    CHECK(!layRug(scene, rug, 0, 0, 1, Transform::at(2.5f, 2.5f, 0, 0), true) && rug.mesh == 2);
}

// The sway follows the camera block's curve over its 600 s, in radians, and then holds.
// Instances drawn alike join into one per square, placed as they were. Blended surfaces and
// instances lit by another light set keep apart.
void alikeInstancesJoin() {
    using namespace ts2::scene;
    Scene scene;
    scene.materials.resize(2);
    scene.materials[1].alpha = AlphaMode::Blend;
    Mesh mesh;
    Primitive solid;
    solid.material = 0;
    solid.positions = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    solid.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
    solid.indices = {0, 1, 2};
    Primitive glass = solid;
    glass.material = 1;
    mesh.primitives = {solid, glass};
    scene.meshes.push_back(mesh);
    for (const auto& [x, set] : {std::pair{1.0f, -1}, std::pair{2.0f, -1}, std::pair{40.0f, -1}, std::pair{3.0f, 5}}) {
        Instance i;
        i.mesh = 0;
        i.transform = Transform::at(x, 0, 0, 0);
        i.lightSet = set;
        scene.instances.push_back(i);
    }
    CHECK(mergeAlike(scene, 16) == 4);
    // The four glass parts stay, and three joined instances: two near the origin, the far one, the other light.
    CHECK(scene.instances.size() == 7);
    std::size_t joined = 0;
    for (const Instance& i : scene.instances) {
        CHECK(i.mesh >= 0 && static_cast<std::size_t>(i.mesh) < scene.meshes.size());
        if (i.mesh < 0 || static_cast<std::size_t>(i.mesh) >= scene.meshes.size()) {
            continue;
        }
        const Mesh& m = scene.meshes[static_cast<std::size_t>(i.mesh)];
        CHECK(m.primitives.size() == 1);
        if (m.primitives.empty() || m.primitives[0].material != 0) {
            continue;
        }
        ++joined;
        const Primitive& p = m.primitives[0];
        if (p.positions.size() == 18) {
            CHECK(i.lightSet == -1 && i.transform.m[3] == 0);
            CHECK(p.positions[0] == 1 && p.positions[3] == 2 && p.positions[9] == 2 && p.positions[12] == 3);
            CHECK((p.indices == std::vector<std::uint32_t>{0, 1, 2, 3, 4, 5}) && p.normals.size() == 18);
        } else {
            CHECK(p.positions.size() == 9 && (i.lightSet == 5 || p.positions[0] == 40));
        }
    }
    CHECK(joined == 3);
    // The original mesh is no longer placed, so it is gone.
    CHECK(scene.meshes.size() == 7);

    Scene withSims;
    withSims.meshes.push_back(mesh);
    withSims.materials.resize(2);
    withSims.instances.resize(2);
    withSims.instances[0].mesh = withSims.instances[1].mesh = 0;
    withSims.actors.emplace_back();
    CHECK(mergeAlike(withSims, 16) == 0 && withSims.instances.size() == 2);
}

void hoodDriftSwaysAlongItsCurve() {
    auto drift = ts2::scene::HoodDrift::load(driftEffects(), 7);
    CHECK(drift);
    const auto half = runDrift(*drift, {0, 0, 0}, 3.26f + 300);
    CHECK(half.sway && std::abs(*half.sway - 5 * 3.14159265f / 180) < 0.002f);
    const auto end = runDrift(*drift, {0, 0, 0}, 400);
    CHECK(end.sway && std::abs(*end.sway - 10 * 3.14159265f / 180) < 1e-5f);
}

// The particle wanders flat, no faster than its pulls allow against the damping, and the same
// seed always gives the same path while another seed gives another.
void hoodDriftWandersWithinItsPulls() {
    auto a = ts2::scene::HoodDrift::load(driftEffects(), 7);
    auto b = ts2::scene::HoodDrift::load(driftEffects(), 7);
    auto c = ts2::scene::HoodDrift::load(driftEffects(), 8);
    CHECK(a && b && c);
    const std::array<float, 3> target{0, 0, 312.5f};
    const auto pa = runDrift(*a, target, 23.26f), pb = runDrift(*b, target, 23.26f), pc = runDrift(*c, target, 23.26f);
    CHECK(pa.goal && pb.goal && pc.goal);
    if (pa.goal && pb.goal && pc.goal) {
        CHECK(*pa.goal == *pb.goal && *pa.goal != *pc.goal);
        const float moved = std::hypot((*pa.goal)[0], (*pa.goal)[1]);
        CHECK(moved > 1 && moved <= 20 * (3.1f + 2.1f) / 0.9f && (*pa.goal)[2] == 312.5f);
    }
}

// A chain with values the drift can't use, or with a part missing, gives no drift.
void hoodDriftRefusesUnusableEffects() {
    CHECK(ts2::scene::HoodDrift::load(ts2::effects::File{}, 1) == std::nullopt);
    auto damped = driftEffects();
    damped.metaParticles[0].damping = 20;
    CHECK(!ts2::scene::HoodDrift::load(damped, 1));
    auto endless = driftEffects();
    endless.metaParticles[0].life[1] = std::numeric_limits<float>::infinity();
    CHECK(!ts2::scene::HoodDrift::load(endless, 1));
    auto broken = driftEffects();
    broken.cameras[0].curves[5].values[1] = std::numeric_limits<float>::quiet_NaN();
    CHECK(!ts2::scene::HoodDrift::load(broken, 1));
    auto timeless = driftEffects();
    timeless.cameras[0].length = 0;
    CHECK(!ts2::scene::HoodDrift::load(timeless, 1));
    auto missing = driftEffects();
    missing.effects[1].components[0].index = 3;
    CHECK(!ts2::scene::HoodDrift::load(missing, 1));
}

void pixelsDrawnFromBlocksAreFreed() {
    using ts2::scene::Image;
    ts2::scene::Scene scene;
    Image dxt{4, 4, std::vector<std::uint8_t>(64, 1)};
    dxt.blockFormat = ts2::scene::kDxt1;
    dxt.blockLevels = {std::vector<std::uint8_t>(8, 2), std::vector<std::uint8_t>(8, 2), std::vector<std::uint8_t>(8, 2)};
    Image odd = dxt;  // 6 x 6 is not whole blocks, so the GPU draws its pixels
    odd.width = odd.height = 6;
    odd.rgba.assign(144, 1);
    Image plain{4, 4, std::vector<std::uint8_t>(64, 3)};
    Image cut = dxt;  // levels stopping before 1 x 1 aren't drawn from
    cut.blockLevels.resize(1);
    scene.images = {dxt, odd, plain, cut};
    CHECK(ts2::scene::dropPixelsDrawnFromBlocks(scene) == 64);
    CHECK(scene.images[0].rgba.empty() && scene.images[0].blockLevels.size() == 3 && scene.images[0].width == 4);
    CHECK(scene.images[1].rgba.size() == 144);
    CHECK(scene.images[2].rgba.size() == 64);
    CHECK(scene.images[3].rgba.size() == 64);
    CHECK(ts2::scene::dropPixelsDrawnFromBlocks(scene) == 0);
    // Only the images in the range given go, so ones not uploaded yet keep theirs.
    scene.images = {dxt, dxt, dxt};
    CHECK(ts2::scene::dropPixelsDrawnFromBlocks(scene, 1, 2) == 64);
    CHECK(scene.images[0].rgba.size() == 64 && scene.images[1].rgba.empty() && scene.images[2].rgba.size() == 64);
    CHECK(ts2::scene::dropPixelsDrawnFromBlocks(scene, 2, 9) == 64);
}

// Far houses leave out their largest texture levels, but never below the smallest side kept, and only
// when every level kept is there.
void largestLevelsAreLeftOut() {
    using ts2::scene::Image;
    const auto blocks = [](std::uint32_t side) {
        Image image{side, side, {}};
        image.blockFormat = ts2::scene::kDxt1;
        for (std::uint32_t s = side;; s /= 2) {
            const std::size_t across = std::max(1u, s / 4);
            image.blockLevels.emplace_back(across * across * 8, static_cast<std::uint8_t>(s & 0xFF));
            if (s == 1) {
                break;
            }
        }
        return image;
    };
    Image big = blocks(256);
    CHECK(ts2::scene::leaveOutLargestLevels(big, 3) == 2);
    CHECK(big.width == 64 && big.height == 64 && big.blockLevels.size() == 7 && big.blockLevels[0].size() == 16 * 16 * 8);
    CHECK(ts2::scene::drawnFromBlocks(big));
    Image small = blocks(64);
    CHECK(ts2::scene::leaveOutLargestLevels(small, 2) == 0 && small.width == 64);
    Image cut = blocks(256);
    cut.blockLevels.resize(1);  // levels missing: kept whole
    CHECK(ts2::scene::leaveOutLargestLevels(cut, 2) == 0 && cut.width == 256);
    Image pixels{128, 128, std::vector<std::uint8_t>(128 * 128 * 4, 1)};
    for (std::uint32_t s = 64; s >= 1; s /= 2) {
        pixels.smallerLevels.emplace_back(std::size_t{s} * s * 4, static_cast<std::uint8_t>(s));
    }
    CHECK(ts2::scene::leaveOutLargestLevels(pixels, 2) == 1);
    CHECK(pixels.width == 64 && pixels.rgba.size() == 64 * 64 * 4 && pixels.rgba[0] == 64 && pixels.smallerLevels.size() == 6);
    Image made{128, 128, std::vector<std::uint8_t>(128 * 128 * 4, 1)};  // the renderer makes its levels
    CHECK(ts2::scene::leaveOutLargestLevels(made, 1) == 0 && made.width == 128);
    Image broken = pixels;
    broken.width = broken.height = 128;
    broken.rgba.assign(128 * 128 * 4, 1);
    broken.smallerLevels[0].resize(5);  // a level of the wrong size
    CHECK(ts2::scene::leaveOutLargestLevels(broken, 1) == 0 && broken.width == 128);
}

// A house's light map, three tiles by one at 8 texels a tile, compressed to DXT5 with all its levels.
void lightMapsAreCompressedWithLevels() {
    using ts2::scene::Image;
    std::vector<std::uint8_t> rgba;
    for (int i = 0; i < 24 * 8; ++i) {
        rgba.insert(rgba.end(), {255, 0, 255, 128});
    }
    Image light{24, 8, rgba};
    CHECK(ts2::scene::compressWithLevels(light));
    CHECK(light.blockFormat == ts2::scene::kDxt5 && ts2::scene::drawnFromBlocks(light) && light.rgba == rgba);
    // 24 x 8, 12 x 4, 6 x 2, 3 x 1 and 1 x 1, in whole blocks of 16 bytes.
    const std::vector<std::size_t> sizes{6 * 2 * 16, 3 * 16, 2 * 16, 16, 16};
    CHECK(light.blockLevels.size() == sizes.size());
    for (std::size_t i = 0; i < sizes.size() && i < light.blockLevels.size(); ++i) {
        CHECK(light.blockLevels[i].size() == sizes[i]);
    }
    for (std::uint32_t level = 0; level < light.blockLevels.size(); ++level) {
        const std::uint32_t w = std::max(1u, 24u >> level), h = std::max(1u, 8u >> level);
        const auto texels = ts2::dxtmips::decode(light.blockLevels[level], (w + 3) / 4 * 4, (h + 3) / 4 * 4, ts2::scene::kDxt5);
        CHECK(!texels.empty() && std::all_of(texels.begin(), texels.end(), [](std::uint32_t t) { return t == 0x80FF00FFu; }));
    }
    CHECK(!ts2::scene::compressWithLevels(light));  // already compressed
    Image ragged{6, 4, std::vector<std::uint8_t>(6 * 4 * 4, 9)};
    CHECK(!ts2::scene::compressWithLevels(ragged) && ragged.blockLevels.empty());
    Image shortPixels{8, 8, std::vector<std::uint8_t>(10, 9)};
    CHECK(!ts2::scene::compressWithLevels(shortPixels));
}

// A paint over one corner of a 3 x 1 strip of ground keeps only the points it draws.
void unusedPointsAreDropped() {
    ts2::scene::Primitive paint;
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 2; ++y) {
            paint.positions.insert(paint.positions.end(), {float(x), float(y), 0});
            paint.normals.insert(paint.normals.end(), {0, 0, 1});
            paint.uvs.insert(paint.uvs.end(), {float(x) / 20, float(y) / 20});
            paint.lightUvs.insert(paint.lightUvs.end(), {float(x) / 3, float(y)});
            paint.alphas.push_back(float(x * 2 + y) / 10);
        }
    }
    paint.indices = {4, 6, 7, 4, 7, 5};  // the cell from x 2 to 3
    CHECK(ts2::scene::dropUnusedPoints(paint));
    CHECK(paint.positions.size() == 12 && paint.normals.size() == 12 && paint.uvs.size() == 8 && paint.lightUvs.size() == 8 && paint.alphas.size() == 4);
    CHECK((paint.indices == std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3}));
    // Point 4 (x 2, y 0) is first now, point 7 (x 3, y 1) third, each with its own values.
    CHECK(paint.positions[0] == 2 && paint.positions[1] == 0 && paint.alphas[0] == 0.4f);
    CHECK(paint.positions[6] == 3 && paint.positions[7] == 1 && paint.alphas[2] == 0.7f && paint.lightUvs[4] == 1);
    CHECK(!ts2::scene::dropUnusedPoints(paint));  // every point is used now
    ts2::scene::Primitive broken = paint;
    broken.indices.push_back(9);  // names a point it doesn't have
    CHECK(!ts2::scene::dropUnusedPoints(broken) && broken.positions.size() == 12);
    ts2::scene::Primitive skinned = paint;
    skinned.positions.insert(skinned.positions.end(), {5, 5, 5});
    skinned.joints = {0, 0};
    CHECK(!ts2::scene::dropUnusedPoints(skinned));
}

void freeCameraFinishesItsMove() {
    app::FreeCamera camera(ts2::camera::Config{});
    app::FreeCamera::Angle angle;
    angle.at = {10, 20, 30};
    angle.turn = {0.8f, 0, 0, 0.6f};
    camera.key(ts2::platform::Key::W, true);
    camera.returnTo(angle);
    CHECK(camera.angle().at != angle.at);
    camera.finishMove();
    CHECK(camera.angle().at == angle.at && camera.angle().turn == angle.turn);
    CHECK(camera.move == (app::Vec3{0, 0, 0}) && camera.camera().eye == angle.at);
}

void freeCameraAnglesInLotCoordinates() {
    const auto place = ts2::scene::Transform::at(100, 200, 5, 0.7f);
    const auto quarter = app::turnedAboutUp({1, 0, 0, 0}, -std::numbers::pi_v<float> / 2);
    float at[3] = {3, 4, 2};
    place.apply(at, true);
    app::FreeCamera::Angle angle{{at[0], at[1], at[2]}, app::turnedAboutUp(quarter, 0.7f), 5, 1, 2};
    const auto saved = app::savedFreeAngle(angle, place);
    CHECK(std::abs(saved.position[0] - 4) < 1e-4f && std::abs(saved.position[1] - 3) < 1e-4f && std::abs(saved.position[2] - 2) < 1e-4f);
    CHECK(std::abs(std::abs(saved.turn[3]) - 1) < 1e-5f);
    CHECK(saved.fovStep == 5 && saved.storey == 1 && saved.wallMode == 2);

    angle.turn = app::turnedAboutUp({0.9f, -0.435889894f, 0, 0}, 2.1f);
    const auto back = app::loadedFreeAngle(app::savedFreeAngle(angle, place), place);
    float alike = 0;
    for (std::size_t k = 0; k < 4; ++k) {
        alike += back.turn[k] * angle.turn[k];
    }
    CHECK(std::abs(std::abs(alike) - 1) < 1e-5f);
    CHECK(std::abs(back.at[0] - at[0]) < 1e-3f && std::abs(back.at[1] - at[1]) < 1e-3f && back.fovIndex == 5 && back.storey == 1);
}

void cameraFindsRaisedGround() {
    ts2::scene::Scene scene;
    ts2::scene::Primitive ground;
    ground.positions = {0, 0, 1, 20, 0, 1, 20, 20, 1, 0, 20, 1};
    ground.indices = {0, 1, 2, 0, 2, 3};
    ts2::scene::Mesh mesh;
    mesh.primitives.push_back(ground);
    scene.meshes.push_back(mesh);
    ts2::scene::Instance placed;
    placed.name = "terrain";
    placed.mesh = 0;
    scene.instances.push_back(placed);

    app::CameraHeight height;
    const auto at = [&](float x, float y) {
        std::array<float, 4> corners{-200, -200, -200, -200};
        unsigned counter = 0;
        return height.groundBelow(scene, {}, {}, x, y, corners, counter, 0.5f, 0.5f);
    };
    CHECK(std::abs(at(3.2f, 15.7f) - 1) < 0.001f);
    CHECK(std::abs(at(15.7f, 3.2f) - 1) < 0.001f);
    for (std::size_t v = 2; v < 12; v += 3) {
        scene.meshes[0].primitives[0].positions[v] = 5;
    }
    height.surfacesChanged();
    CHECK(std::abs(at(3.2f, 15.7f) - 5) < 0.001f);
    CHECK(std::abs(at(15.7f, 3.2f) - 5) < 0.001f);
    scene.meshes[0].primitives[0].positions = {-700, -700, 7, 700, -700, 7, 700, 700, 7, -700, 700, 7};
    height.surfacesChanged();
    CHECK(std::abs(at(3.2f, 15.7f) - 7) < 0.001f);
    CHECK(std::abs(at(-650, 640) - 7) < 0.001f);
}

// A scene's images used by its instances, through their materials or as light maps, and no others.
void usedImagesAreFound() {
    ts2::scene::Scene scene;
    scene.images.resize(7);
    ts2::scene::Material sofa;
    sofa.image = 0;
    sofa.normalMap = 1;
    ts2::scene::Material unused;
    unused.image = 2;
    scene.materials = {sofa, unused};
    ts2::scene::Primitive p;
    p.material = 0;
    ts2::scene::Mesh mesh;
    mesh.primitives = {p};
    scene.meshes = {mesh, mesh};
    scene.meshes[1].primitives[0].material = 1;  // no instance draws this mesh
    ts2::scene::Instance instance;
    instance.mesh = 0;
    instance.lightMap = 3;
    instance.incidenceMap = 4;
    ts2::scene::Instance broken;
    broken.mesh = 9;  // names no mesh
    broken.lightMap = 70;
    scene.instances = {instance, broken};
    CHECK((ts2::scene::imagesUsed(scene) == std::vector<bool>{true, true, false, true, true, false, false}));
    scene.instances[0].detailMesh = 1;
    CHECK((ts2::scene::imagesUsed(scene) == std::vector<bool>{true, true, true, true, true, false, false}));
}

void sceneRaysMeetWhatIsDrawn() {
    using ts2::scene::SceneRays;
    auto upright = [](float halfWidth, float height) {  // a quad in the x = 0 plane
        ts2::scene::Mesh mesh;
        ts2::scene::Primitive p;
        p.positions = {0, -halfWidth, 0, 0, halfWidth, 0, 0, halfWidth, height, 0, -halfWidth, height};
        p.indices = {0, 1, 2, 0, 2, 3};
        mesh.primitives.push_back(p);
        return mesh;
    };
    ts2::scene::Scene scene;
    scene.meshes = {upright(0.1f, 0.2f), upright(1, 2), upright(1, 3)};
    auto place = [&](int mesh, float x, ts2::scene::Part part, std::uint32_t object) {
        ts2::scene::Instance instance;
        instance.mesh = mesh;
        instance.transform = ts2::scene::Transform::at(x, 0, 0, 0);
        instance.part = part;
        instance.object = object;
        scene.instances.push_back(instance);
        if (object != 0) {
            scene.placedObjects.push_back({.object = object, .instance = scene.instances.size() - 1});
        }
    };
    place(0, 0, ts2::scene::Part::Object, 10);
    place(1, 4, ts2::scene::Part::Object, 20);
    place(2, 2, ts2::scene::Part::Wall, 0);
    SceneRays rays(scene);
    const ts2::scene::ScenePose pose;
    auto r = rays.trace({10, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {});
    CHECK(r.hits.size() == 3 && !r.slotMissing && !r.objectMissing);
    CHECK(r.hits.size() == 3 && r.hits[0].object == 10 && r.hits[0].t < 1e-4f);
    CHECK(r.hits.size() == 3 && r.hits[1].kind == SceneRays::Hit::Kind::Wall && std::abs(r.hits[1].t - 0.5f) < 1e-4f);
    CHECK(r.hits.size() == 3 && r.hits[2].object == 20 && std::abs(r.hits[2].t - 1) < 1e-4f);
    r = rays.trace({10, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {1, 1, 0});  // the wall hidden
    CHECK(r.hits.size() == 2 && r.hits[1].object == 20);
    CHECK(rays.trace({10, 3, 0}, SceneRays::Point{20, 0, 0}, pose, {}).slotMissing);
    CHECK(rays.trace({99, 0, 0}, std::nullopt, pose, {}).objectMissing);
    r = rays.trace({10, 0, 0}, std::nullopt, pose, {});  // ahead: along +y, beside the others
    CHECK(r.hits.empty());
    // An object with no model is a point where it stands, and nothing to meet.
    place(-1, 1, ts2::scene::Part::Object, 30);
    r = rays.trace({30, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {});
    CHECK(r.hits.size() == 2 && !r.objectMissing);
    CHECK(r.hits.size() == 2 && r.hits[0].kind == SceneRays::Hit::Kind::Wall && std::abs(r.hits[0].t - 1.0f / 3) < 1e-4f);
    CHECK(rays.trace({20, 0, 0}, SceneRays::Point{30, 0, 0}, pose, {}).hits.size() == 2);
    place(2, 3, ts2::scene::Part::Floor, 0);
    scene.instances.back().level = 2;
    r = rays.trace({30, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {});
    CHECK(r.hits.size() == 3 && r.hits[1].kind == SceneRays::Hit::Kind::Floor && r.hits[1].level == 2 && std::abs(r.hits[1].point[0] - 3) < 1e-4f);
    scene.instances.back().poolWater = true;
    CHECK(rays.trace({30, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {}).hits.size() == 2);
    scene.instances.back().poolWater = false;
    scene.instances.back().name = "pond water";
    CHECK(rays.trace({30, 0, 0}, SceneRays::Point{20, 0, 0}, pose, {}).hits.size() == 2);
    for (const int kind : {1, 2}) {
        bool slotMissing = false, objectMissing = false;
        CHECK(!rays.locate({20, kind, 0}, pose, slotMissing, objectMissing) && slotMissing && !objectMissing);
        CHECK(rays.trace({20, kind, 0}, std::nullopt, pose, {}).slotMissing);
    }
    bool slotMissing = false, objectMissing = false;
    CHECK(rays.locate({20, 0, 0}, pose, slotMissing, objectMissing) && !slotMissing);
    const auto placedPoint = rays.locate({20, 1, 0, ts2::scene::Transform::at(0.5f, 0, 1, 0)}, pose, slotMissing, objectMissing);
    CHECK(placedPoint && !slotMissing && std::abs(placedPoint->m[3] - 4.5f) < 1e-4f && std::abs(placedPoint->m[11] - 1) < 1e-4f);
}

// The tiles the plumbob over a lot is centred on: the lot's tiles less the row along each road side,
// turned with the lot. Pleasantview's lots 11, 68, 49, 16, 18 and 36, whose plumbob centres the game
// draws at x0 + x1 and y0 + y1 times 5.
void effectTilesLeaveOutTheRoadRow() {
    struct Case {
        std::uint32_t x, y;
        std::uint8_t width, depth, facing, ownFacing, roadSides;
        std::int64_t xs, ys;
    };
    const Case cases[] = {{67, 56, 4, 3, 2, 2, 0x04, 137, 115}, {67, 62, 4, 4, 2, 2, 0x04, 137, 128}, {75, 57, 4, 3, 2, 2, 0x04, 153, 117},
                          {78, 51, 3, 2, 0, 2, 0x04, 160, 104}, {78, 54, 3, 2, 0, 2, 0x04, 160, 110}, {84, 66, 3, 3, 0, 0, 0x03, 172, 134}};
    for (const auto& c : cases) {
        ts2::nhood::LotDescription lot;
        lot.x = c.x;
        lot.y = c.y;
        lot.width = c.width;
        lot.depth = c.depth;
        lot.facing = c.facing;
        lot.ownFacing = c.ownFacing;
        lot.roadSides = c.roadSides;
        const auto r = ts2::scene::effectTiles(lot);
        CHECK(r[0] + r[2] == c.xs && r[1] + r[3] == c.ys);
    }
}

// A neighbor's own ground stops where the neighborhood draws the road.
void neighborGroundStopsAtItsRoads() {
    ts2::scene::LotFootprint lot;
    lot.x0 = 670;
    lot.y0 = 560;
    lot.x1 = 700;
    lot.y1 = 600;
    lot.highlightTiles = {67, 57, 69, 60};
    CHECK((ts2::scene::groundBesideRoads(lot) == std::array<float, 4>{670, 570, 690, 600}));
    lot.highlightTiles = {67, 60, 70, 60};
    CHECK((ts2::scene::groundBesideRoads(lot) == std::array<float, 4>{670, 560, 700, 600}));
}

// The outline round a lot a household can move into: corners, then the sides between them, or two
// short pieces on a lot one tile wide.
static void lotOutlinesRunRoundTheLot() {
    using enum ts2::scene::OutlinePiece;
    using Tiles = std::vector<ts2::scene::OutlineTile>;
    ts2::scene::LotFootprint lot;
    lot.highlightTiles = {1, 2, 4, 5};
    CHECK(ts2::scene::lotOutlineTiles(lot) ==
          (Tiles{{1, 2, Corner1}, {1, 4, Corner4}, {3, 4, Corner3}, {3, 2, Corner2}, {1, 3, Edge4}, {2, 4, Edge3}, {3, 3, Edge2}, {2, 2, Edge1}}));
    lot.highlightTiles = {1, 2, 3, 3};
    CHECK(ts2::scene::lotOutlineTiles(lot) == (Tiles{{1, 2, Short4}, {2, 2, Short2}}));
    lot.highlightTiles = {1, 2, 2, 4};
    CHECK(ts2::scene::lotOutlineTiles(lot) == (Tiles{{1, 2, Short1}, {1, 3, Short3}}));
    lot.highlightTiles = {1, 2, 1, 4};
    CHECK(ts2::scene::lotOutlineTiles(lot).empty());

    ts2::scene::PaintedTerrain ground;
    ground.columns = ground.rows = 5;
    ground.heights.assign(25, 10.0f);
    ground.normals.assign(75, 0.0f);
    std::array<ts2::scene::Primitive, ts2::scene::kOutlinePieces> pieces;
    lot.highlightTiles = {1, 1, 3, 3};
    ts2::scene::addLotOutline(ground, lot, pieces);
    const auto& corner = pieces[static_cast<std::size_t>(Corner3)];
    CHECK(corner.positions.size() == 12 && corner.positions[0] == 20 && corner.positions[1] == 20 && corner.positions[2] == 11.5f && corner.indices.size() == 6);
    // A lot past the terrain's edge has none.
    lot.highlightTiles = {3, 3, 5, 5};
    ts2::scene::addLotOutline(ground, lot, pieces);
    CHECK(corner.positions.size() == 12);
}

// The body flags (person data 0x51) shape a Sim past the toddler years, a pregnancy only an adult.
static void bodyFlagsShapeSims() {
    using ts2::scene::bodyShapes;
    const auto weight = [](const std::vector<ts2::cobject::SavedBlend>& shapes, const char* name) {
        const auto it = std::ranges::find(shapes, name, &ts2::cobject::SavedBlend::name);
        return it != shapes.end() ? it->weight : -1.0f;  // -1 when not listed
    };
    for (const int flags : {0, 8 | 16}) {
        for (const char* name : {"fattop", "fatbot", "pregtop", "pregbot"}) {
            CHECK(weight(bodyShapes(19, flags), name) == 0);
        }
    }
    CHECK(weight(bodyShapes(3, 1), "fattop") == 1 && weight(bodyShapes(3, 1), "fatbot") == 1 && bodyShapes(2, 1).empty());
    CHECK(weight(bodyShapes(19, 2), "pregtop") == 1 && weight(bodyShapes(50, 4), "pregbot") == 0.5f);
    CHECK(weight(bodyShapes(30, 2 | 4), "pregtop") == 1);
    CHECK(weight(bodyShapes(18, 2), "pregtop") == -1 && weight(bodyShapes(51, 2), "pregtop") == -1);
}

static void hoodCameraKeepsAboveHills() {
    using ts2::scene::tooNearHoodGround;
    // A 2 by 2 tile neighborhood, flat at 0 but for a hill of 300 at the far corner.
    std::vector<float> corners(9, 0.0f);
    corners[8] = 300;
    CHECK(!tooNearHoodGround(corners, 2, 2, {5, 5, 50}));
    CHECK(tooNearHoodGround(corners, 2, 2, {5, 5, 49}));
    // Over the second tile the hill's corner counts, and off the map the edge corners do.
    CHECK(tooNearHoodGround(corners, 2, 2, {15, 15, 349}) && !tooNearHoodGround(corners, 2, 2, {15, 15, 351}));
    CHECK(tooNearHoodGround(corners, 2, 2, {900, 900, 349}) && !tooNearHoodGround(corners, 2, 2, {-900, -900, 51}));
    // Heights are held between -200 and 10000.
    corners[8] = 1e6f;
    CHECK(tooNearHoodGround(corners, 2, 2, {15, 15, 10049}) && !tooNearHoodGround(corners, 2, 2, {15, 15, 10051}));
    CHECK(!tooNearHoodGround(std::vector<float>(4, 0.0f), 2, 2, {5, 5, 0}));
}

std::vector<Test> sceneTests() {
    return {
        {"lot outlines run round the lot", lotOutlinesRunRoundTheLot},
        {"body flags shape Sims", bodyFlagsShapeSims},
        {"the neighborhood camera keeps above hills", hoodCameraKeepsAboveHills},
        {"composite layers use the mip level of their size", compositeLayersUseTheMipLevelOfTheirSize},
        {"composite masked layers blend as the game", compositeMaskedLayersBlendAsTheGame},
        {"composite alpha keeps how much skin shows", compositeAlphaKeepsHowMuchSkinShows},
        {"the alien skin is the fifth skin colour", theAlienSkinIsTheFifthSkinColour},
        {"smoothing keeps flat surfaces and borders", smoothingKeepsFlatSurfacesAndBorders},
        {"smoothing follows moved vertices", smoothingFollowsMovedVertices},
        {"smoothing keeps hard edges sharp", smoothingKeepsHardEdgesSharp},
        {"smoothing keeps touching surfaces together", smoothingKeepsTouchingSurfacesTogether},
        {"lit ground holds the light sent up", litGroundHoldsTheLightSentUp},
        {"composite blocks follow the game", compositeBlocksFollowTheGame},
        {"composite layers blend as the game", compositeLayersBlendAsTheGame},
        {"Stretched rig scales joint translations", stretchedRigScalesJointTranslations},
        {"Worn parts adjust joints", partsAdjustJoints},
        {"body shapes move the targets hands rest on", bodyShapesMoveTheTargetsHandsRestOn},
        {"Clips weigh morphs", clipsWeighMorphs},
        {"Layered clips mix like the game", layeredClipsMixLikeTheGame},
        {"Mirrored clips play on the other side", mirroredClipsPlayOnTheOtherSide},
        {"Oriented heads keep their direction", orientedHeadsKeepTheirDirection},
        {"Clips turn to their own heading", clipsTurnToTheirOwnHeading},
        {"Skin under clothes is named as the game names it", skinUnderClothesNames},
        {"Room samples are gathered as the game gathers them", roomSamplesAreGatheredAsTheGame},
        {"Portable maths matches the C library", portableMathMatchesTheLibrary},
        {"Joints the animation leaves keep the mesh's own rest", unanimatedJointsKeepTheMeshRest},
        {"added primitives stay still", addedPrimitivesStayStill},
        {"Hair joints come from their lists", hairJointsComeFromTheirLists},
        {"Hair swings with the head", hairSwingsWithTheHead},
        {"The pie menu head follows the mouse", pieHeadFollowsTheMouse},
        {"The pie menu head picks its pose and faces", pieHeadPicksItsPoseAndFaces},
        {"The pie menu head turns on its neck", pieHeadShotTurnsTheHead},
        {"A head aims its eye at the target", headAimsItsEyeAtTheTarget},
        {"A pet's head aims its nose at the target", petHeadsAimTheirNose},
        {"Pets' looks turn their neck", petLooksTurnTheirNeck},
        {"Look angles clamp to the head's cone", lookAnglesClampToTheCone},
        {"A look starts only inside the cone", aLookStartsOnlyInsideTheCone},
        {"A look turns, holds and turns back", lookTurnsHoldsAndTurnsBack},
        {"Looks including the spine turn the body", looksIncludingTheSpineTurnTheBody},
        {"Looks turn the spine first among added turns", looksTurnTheSpineFirstAmongAddedTurns},
        {"Looks keep the head's added turns", looksKeepTheHeadsAddedTurns},
        {"Hurried looks turn faster and hold longer", hurriedLooksTurnFasterAndHoldLonger},
        {"Looks are replaced, stopped and end at the cone", looksAreReplacedStoppedAndEndAtTheCone},
        {"A lot object's actor poses every joint from its own rig", objectActorsPoseEveryJointFromTheirRig},
        {"saved Sims start in their saved pose", savedSimsStartInTheirSavedPose},
        {"saved teens keep their body stretch", savedTeensKeepTheirBodyStretch},
        {"aged Sims leave their younger bones behind", agedSimsLeaveTheirYoungerBonesBehind},
        {"loaded poses count only once", loadedPosesCountOnlyOnce},
        {"Censorship flags pick the boxes to cover", censorFlagsPickTheBoxes},
        {"Backward clips play from their end", backwardClipsPlayFromTheirEnd},
        {"A clip just started poses its joints in full", aClipJustStartedPosesItsJointsInFull},
        {"A light clip shows in full only alone", aLightClipShowsInFullOnlyAlone},
        {"Carried Sims hang at the carrier's slot bone", carriedSimsHangAtTheCarriersSlotBone},
        {"Objects hang from their container's posed slot bone", objectsHangFromTheirContainersPosedSlotBone},
        {"Sims without clips keep their own eyes", simsWithoutClipsKeepTheirOwnEyes},
        {"scene transforms turn and move", sceneTransformsTurnAndMove},
        {"scene quads face their normal", sceneQuadsFaceTheirNormal},
        {"scene hip roof rises to its ridge", sceneHipRoofRisesToItsRidge},
        {"scene greenhouse roof pieces match the game", sceneGreenhouseRoofPiecesMatchTheGame},
        {"roof plans follow the game", roofPlansFollowTheGame},
        {"roof plans follow the game", autoRoofsFollowTheGame},
        {"imposter panels skip walls without length", imposterPanelsSkipWallsWithoutLength},
        {"scene grid roofs match the game", sceneGridRoofsMatchTheGame},
        {"scene cutaway cuts walls in front of rooms", sceneCutawayCutsWallsInFrontOfRooms},
        {"scene cutaway slopes up to standing walls", sceneCutawaySlopesUpToStandingWalls},
        {"corners on a stage are those its quarters reach", cornersOnAStageAreThoseItsQuartersReach},
        {"wall hubs close the ends of cut walls", wallHubsCloseTheEndsOfCutWalls},
        {"walls join only their own sort", wallsJoinOnlyTheirOwnSort},
        {"objects treated as windows hide with their walls", objectsTreatedAsWindowsHideWithTheirWalls},
        {"doors and windows stand in their wall edges", doorsAndWindowsStandInTheirWallEdges},
        {"objects against a wall take its floor height", objectsAgainstAWallTakeItsFloorHeight},
        {"objects keep their saved height", objectsKeepTheirSavedHeight},
        {"gable walls split where the roof crosses their top", gableWallsSplitWhereTheRoofCrossesTheirTop},
        {"wall mask names are built as the game builds them", wallMaskNamesAreBuiltAsTheGameBuildsThem},
        {"a bought door's tiles follow its facing", aBoughtDoorsTilesFollowItsFacing},
        {"scene views show storeys, walls and roofs", sceneViewsShowStoreysWallsAndRoofs},
        {"sale colours follow the build tools page", saleColoursFollowTheBuildToolsPage},
        {"floor undersides show from below with Toggle Ceiling", floorUndersidesShowFromBelowWithToggleCeiling},
        {"a saved cutout stays on its mesh group", savedCutoutStaysOnItsGroup},
        {"ground is open where it has no surface", groundIsOpenWhereItHasNoSurface},
        {"effect tiles leave out the road row", effectTilesLeaveOutTheRoadRow},
        {"a neighbor's ground stops at its roads", neighborGroundStopsAtItsRoads},
        {"pool water has the game's depth layers", poolWaterHasTheGamesDepthLayers},
        {"pond water follows the game's curve", pondWaterFollowsTheGamesCurve},
        {"frozen ponds show their ice", frozenPondsShowTheirIce},
        {"floating objects read the water by half tiles", floatingObjectsReadTheWaterByHalfTiles},
        {"pool water has the game's surface", poolWaterHasTheGamesSurface},
        {"curved pool corners follow the game", curvedPoolCornersFollowTheGame},
        {"dirt piles open the ground over them", dirtPilesOpenTheGroundOverThem},
        {"floor turns lay the sun whole", floorTurnsLayTheSunWhole},
        {"attic walls reach the roof's underside", atticWallsReachTheRoofsUnderside},
        {"heights past the saved storeys", heightsPastTheSavedStoreys},
        {"a Sim rises smoothly over a slope", aSimRisesSmoothlyOverASlope},
        {"held particles are replaced when they die", heldParticlesAreReplacedWhenTheyDie},
        {"bursts come each cycle, aged by how late they are", burstsComeEachCycleAgedByHowLateTheyAre},
        {"flowing particles follow the rate over a cycle", flowingParticlesFollowTheRateOverACycle},
        {"particles move as the game moves them", particlesMoveAsTheGameMovesThem},
        {"new particles start where the block and place say", newParticlesStartWhereTheBlockAndPlaceSay},
        {"particle stops follow their kind", particleStopsFollowTheirKind},
        {"particle starts wait and prewarm", particleStartsWaitAndPrewarm},
        {"particle walk pushes them about", particleWalkPushesThemAbout},
        {"effect models show until stopped", effectModelsShowUntilStopped},
        {"effect decals lie on the ground", effectDecalsLieOnTheGround},
        {"effect splashes push the water", effectSplashesPushTheWater},
        {"pool ripples spread and settle", poolRipplesSpreadAndSettle},
        {"metaparticles start on the water", metaParticlesStartOnTheWater},
        {"particles stop at floors and ceilings", particlesStopAtFloorsAndCeilings},
        {"particles stop at walls", particlesStopAtWalls},
        {"particles bounce off planes", particlesBounceOffPlanes},
        {"particles meet the lot in their parent's space", particlesMeetTheLotInTheirParentsSpace},
        {"metaparticles bounce off planes", metaParticlesBounceOffPlanes},
        {"metaparticles align along their flight", metaParticlesAlignAlongTheirFlight},
        {"metaparticles bob on their waves", metaParticlesBobOnTheirWaves},
        {"effects face the camera", effectsFaceTheCamera},
        {"attached effects tilt with the camera", attachedEffectsTiltWithTheCamera},
        {"effects pick their record by level", effectsPickTheirRecordByLevel},
        {"effect parts follow detail and state", effectPartsFollowDetailAndState},
        {"effect groups play one of their parts", effectGroupsPlayOneOfTheirParts},
        {"effects place parts inside themselves", effectsPlacePartsInsideThemselves},
        {"effects end as their keywords say", effectsEndAsTheirKeywordsSay},
        {"effects play other effects by name", effectsPlayOtherEffectsByName},
        {"effect parts scale by detail", effectPartsScaleByDetail},
        {"object effects start, stop and follow", objectEffectsStartStopAndFollow},
        {"metaparticles play an effect each", metaParticlesPlayAnEffectEach},
        {"metaparticles follow their path", metaParticlesFollowTheirPath},
        {"metaparticles take a given path", metaParticlesTakeAGivenPath},
        {"cars drive along the roads", carsDriveAlongTheRoads},
        {"rigid metaparticles keep their dead particles' effects", rigidMetaParticlesKeepTheirDeadParticlesEffects},
        {"a hard restart leaves no gap", aHardRestartLeavesNoGap},
        {"metaparticles pass on a picture", metaParticlesPassOnAPicture},
        {"object effects play a queue in turn", objectEffectsPlayAQueueInTurn},
        {"a particle target thins new particles", particleTargetThinsNewParticles},
        {"a matrix's inverse undoes it", matrixInverseUndoesIt},
        {"attractors hold particles in place", attractorsHoldParticlesInPlace},
        {"model particles place their shape", modelParticlesPlaceTheirShape},
        {"a material's images include its cel ramps", eachImageVisitsCelRamps},
        {"sequences play their items in turn", sequencesPlayTheirItemsInTurn},
        {"particle sprites face and size as the game", particleSpritesFaceAndSizeAsTheGame},
        {"particle sprites take their frame and colour", particleSpritesTakeTheirFrameAndColour},
        {"broken particle blocks stay within limits", brokenParticleBlocksStayWithinLimits},
        {"props fade as the game fades them", propsFadeAsTheGameFadesThem},
        {"objects fade near the camera", objectsFadeNearTheCamera},
        {"cutscenes see past what is in the way", cutscenesSeePastWhatIsInTheWay},
        {"placed prop boxes turn with the prop", placedPropBoxesTurnWithTheProp},
        {"the top of an instance is where it stands", theTopOfAnInstanceIsWhereItStands},
        {"imposter fade is squared", imposterFadeIsSquared},
        {"only props near the lot fade", onlyPropsNearTheLotFade},
        {"picker finds the nearest shown triangle", pickerFindsTheNearestShownTriangle},
        {"picker tests bounding meshes", pickerTestsBoundingMeshes},
        {"picker hits posed Sims", pickerHitsPosedSims},
        {"picker box keeps every posed hit", pickerBoxKeepsEveryPosedHit},
        {"portrait pose and camera", portraitPoseAndCamera},
        {"portraits take their pose's face", portraitsTakeTheirPosesFace},
        {"photo booth poses are named", photoBoothPosesAreNamed},
        {"animated rotation turns first", animatedRotationTurnsFirst},
        {"channel turns take the short way", channelTurnsTakeTheShortWay},
        {"object materials follow Change Material", objectMaterialsFollowChanges},
        {"scene rays meet what is drawn", sceneRaysMeetWhatIsDrawn},
        {"scene rays meet pick meshes", sceneRaysMeetPickMeshes},
        {"Create a Sim camera goes from view to view", createSimCameraGoesFromViewToView},
        {"Create a Sim camera zooms", createSimCameraZooms},
        {"face sliders follow the game", faceSlidersFollowTheGame},
        {"Create a Sim platform turns", createSimPlatformTurns},
        {"Clock hands show the time", clockHandsShowTheTime},
        {"edits undo and redo", editsUndoAndRedo},
        {"an effect's camera name is its camera's own", effectCameraNameIsTheCamerasOwn},
        {"neighborhood drift starts after rest and wait", hoodDriftStartsAfterRestAndWait},
        {"neighborhood drift restarts from the camera", hoodDriftInterruptRestartsFromTheCamera},
        {"instances drawn alike join", alikeInstancesJoin},
        {"rugs lie on the floor's light", rugsLieOnTheFloorLight},
        {"imposter shots follow the game layout", imposterShotsFollowTheGameLayout},
        {"replacing an imposter keeps the others' numbers", replacingAnImposterKeepsTheOthersNumbers},
        {"imposter layers take the game's parts", imposterLayersTakeTheGamesParts},
        {"imposter pages finish as the game's do", imposterPagesFinishAsTheGamesDo},
        {"imposter cache keeps pictures for their package", imposterCacheKeepsPicturesForTheirPackage},
        {"house light comes back only for what it was made from", houseLightComesBackOnlyForWhatItWasMadeFrom},
        {"imposter textures are packed like the game's", imposterTexturesArePackedLikeTheGames},
        {"imposter slices cover only what shows", imposterSlicesCoverOnlyWhatShows},
        {"neighborhood drift sways along its curve", hoodDriftSwaysAlongItsCurve},
        {"neighborhood drift wanders within its pulls", hoodDriftWandersWithinItsPulls},
        {"neighborhood drift refuses unusable effects", hoodDriftRefusesUnusableEffects},
        {"pixels drawn from DXT levels are freed after upload", pixelsDrawnFromBlocksAreFreed},
        {"far houses leave out their largest texture levels", largestLevelsAreLeftOut},
        {"house light maps are compressed with all their levels", lightMapsAreCompressedWithLevels},
        {"a primitive drops the points it doesn't draw", unusedPointsAreDropped},
        {"friend arcs span the two homes", friendArcsSpanTheTwoHomes},
        {"a click finds the nearest neighbor's imposter", clicksFindTheNearestImposter},
        {"hills stand in front of the neighbors", hillsStandInFront},
        {"pet steps come from the age data", petStepsComeFromTheAgeData},
        {"pet steps may use semicolons", petStepsMayUseSemicolons},
        {"pet steps naming every region mean the whole part", petStepsNamingEveryRegionMeanTheWholePart},
        {"pet base shapes pull by id within regions", petBaseShapesPullByIdWithinRegions},
        {"pet coat picks layers by group name", petCoatPicksLayersByGroupName},
        {"pet coat name lists its layers", petCoatNameListsItsLayers},
        {"pet modifiers split their slider", petModifiersSplitTheirSlider},
        {"pet parts meet at their seams", petPartsMeetAtTheirSeams},
        {"pet joints move with their region", petJointsMoveWithTheirRegion},
        {"pet normals are means at seams", petNormalsAreMeansAtSeams},
        {"pet overlays follow their part", petOverlaysFollowTheirPart},
        {"pet overlay masks tie some points", petOverlayMasksTieSomePoints},
        {"pet sliders stop at a record without a mesh", petSlidersStopAtARecordWithoutAMesh},
        {"pet overlays join where they meet", petOverlaysJoinWhereTheyMeet},
        {"a scene finds the images its instances draw with", usedImagesAreFound},
        {"the lot camera finds ground raised in Build mode", cameraFindsRaisedGround},
        {"the free camera finishes its move at once", freeCameraFinishesItsMove},
        {"free camera angles are saved in the lot's coordinates", freeCameraAnglesInLotCoordinates},
    };
}
