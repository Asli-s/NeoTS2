// Asset loading and model building, from hand-made packages (see test_resources.hpp).
#include "test_support.hpp"
#include "test_resources.hpp"

#include "content/downloads.hpp"
#include "content/install.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/dxt_mips.hpp"
#include "formats/texture_float.hpp"
#include "formats/objd.hpp"
#include "formats/propset.hpp"
#include "formats/rcol.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "paths/languages.hpp"
#include "scene/object_shadow_picture.hpp"
#include "scene/rig.hpp"
#include "scene/animation_library.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/business_outfit.hpp"
#include "scene/builder.hpp"
#include "content/lighting_state.hpp"
#include "content/lighting.hpp"
#include "scene/cas_picture.hpp"
#include "scene/buy_collections.hpp"
#include "scene/collection_edit.hpp"
#include "scene/catalog_bins.hpp"
#include "scene/face_blend.hpp"
#include "scene/game_sort.hpp"
#include "scene/imposters.hpp"
#include "scene/model_detail.hpp"
#include "scene/newborn_face.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/beach_sea_bed.hpp"
#include "scene/lot_parts.hpp"
#include "scene/lot_scene.hpp"
#include "scene/lot_skirt.hpp"
#include "scene/edited_sim.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/outfit_hair.hpp"
#include "scene/outfit_properties.hpp"
#include "scene/overlay_fit.hpp"
#include "scene/lot_snow.hpp"
#include "scene/roof_snow.hpp"
#include "scene/season_look.hpp"
#include "scene/pet_breeds.hpp"
#include "scene/pet_parts.hpp"
#include "scene/sim_heads.hpp"
#include "scene/sims.hpp"
#include "scene/lighter_mesh.hpp"
#include "scene/neighborhood_decals.hpp"
#include "scene/tree_detail.hpp"
#include "scene/tree_shape.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <numbers>

namespace {

namespace sg = ts2::scenegraph;

// The hand-made resources read back through the readers the game's files go through.
void handMadeResourcesReadBack() {
    const auto resources = testres::squareModel("square");
    const auto bytes = testres::package(resources);
    ts2::dbpf::Package package(bytes);
    CHECK(package.entries().size() == resources.size());
    auto read = [&](const sg::Link& key) {
        for (const auto& e : package.entries()) {
            if (e.key.type == key.type && e.key.group == key.group && e.key.instance == key.instance && e.key.instanceHigh == key.instanceHigh) {
                return package.read(e);
            }
        }
        return std::vector<std::uint8_t>{};
    };
    const auto shape = sg::parseShape(read(resources[1].key));
    CHECK(shape.geometryNodes.size() == 1 && shape.geometryNodes[0] == "square_tslocator_gmnd");
    CHECK(shape.parts.size() == 1 && shape.parts[0].group == "square" && shape.parts[0].material == "square_material");
    const auto node = sg::parseContainer(read(resources[2].key));
    CHECK(node.links.size() == 1 && node.links[0].type == testres::kGmdc);
    const auto mesh = sg::parseMesh(read(resources[3].key));
    CHECK(mesh.version == 4 && mesh.groups.size() == 1 && mesh.groups[0].indices.size() == 6);
    CHECK(mesh.links.size() == 1 && sg::vertexFloats(mesh, mesh.links[0], sg::kPositions).size() == 12);
    CHECK(sg::vertexFloats(mesh, mesh.links[0], sg::kTextureCoordinates).size() == 8);
    const auto material = sg::parseMaterial(read(resources[4].key));
    CHECK(material.type == "StandardMaterial" && material.properties.at("stdMatBaseTextureName") == "square_texture");
    const auto image = sg::parseImage(read(resources[5].key));
    CHECK(image.width == 2 && image.height == 2 && image.format == 1 && image.mips.size() == 1);
    const auto rgba = sg::decodeRgba(image.mips[0].data, 2, 2, image.format);
    CHECK(rgba.size() == 16 && rgba[0] == 255 && rgba[1] == 0 && rgba[5] == 255 && rgba[10] == 255 && rgba[12] == 255);
}

void effectsPlayAtAModelsShapeToo() {
    ts2::rcol::ResourceNode top;
    top.header = {"cResourceNode", 0xE519C933, 7};
    top.root = 1;
    top.name = {{"cSGResource", 0, 2}, "ride_cres"};
    top.tree.header = {"cCompositionTreeNode", 0, 11};
    top.tree.graph.header = {"cObjectGraphNode", 0, 4};
    top.tree.graph.name = "ride_cres";
    top.tree.children = {{1, 0, 1}};
    ts2::rcol::ShapeRef shape;
    shape.node.header = {"cShapeRefNode", 0x65245517, 21};
    shape.node.renderable = {"cRenderableNode", 0, 5};
    shape.node.bounded = {"cBoundedNode", 0, 5};
    shape.node.transform.header = {"cTransformNode", 0, 7};
    shape.node.transform.tree.header = {"cCompositionTreeNode", 0, 11};
    shape.node.transform.tree.graph.header = {"cObjectGraphNode", 0, 4};
    shape.node.transform.tree.graph.name = "ride";
    shape.node.transform.translation = {1, 2, 3};
    shape.node.groups = {"Practical"};
    ts2::rcol::Resource model;
    model.blocks = {top, shape};
    model.blockTypes = {0xE519C933, 0x65245517};
    ts2::rcol::DataList effects;
    effects.header = {"cDataListExtension", 0x6A836D56, 1};
    effects.extension = {"cExtension", 0, 3};
    effects.value.type = 7;
    effects.value.name = "EffectsList";
    for (const char* slot : {"Ride", "not there"}) {
        ts2::rcol::Value item;
        item.type = 6;
        item.name = slot;
        item.text = "carousel";
        effects.value.items.push_back(item);
    }
    model.blocks.push_back(effects);
    model.blockTypes.push_back(0x6A836D56);
    const auto root = testres::gameFolder("neots2-effect-slots-test", {{testres::keyOf(0xE519C933, "ride_cres"), ts2::rcol::write(model)}});
    {
        ts2::scene::Assets assets(root);
        const auto slots = ts2::scene::effectSlots(assets, "ride");
        CHECK(slots.size() == 1 && slots[0].effect == "carousel" && (slots[0].offset == std::array<float, 3>{1, 2, 3}));
        CHECK(ts2::scene::hasEffectsList(assets, "ride") && !ts2::scene::hasEffectsList(assets, "other"));
    }
    std::filesystem::remove_all(root);
}

void effectCubesFollowTheirDecorations() {
    using namespace ts2::scene;
    Scene scene;
    scene.instances.resize(2);
    scene.instances[0].transform = Transform::at(1, 2, 3, 0);
    EffectCubes cubes;
    cubes.setMesh(-1);
    CHECK(!cubes.mark(scene, 0, true) && scene.instances.size() == 2);
    cubes.setMesh(5);
    CHECK(!cubes.mark(scene, 1, false) && !cubes.mark(scene, 9, true));
    CHECK(cubes.mark(scene, 0, true) == std::optional<std::size_t>(2));
    CHECK(scene.instances.size() == 3 && scene.instances[2].mesh == 5 && scene.instances[2].transform.m == scene.instances[0].transform.m);
    CHECK(scene.instances[2].hidden && scene.instances[2].neighborhoodOnly && !scene.instances[2].ground);
    CHECK(cubes.follow(scene).empty());
    scene.instances[0].transform = Transform::at(4, 5, 6, 1);
    CHECK(cubes.follow(scene) == std::vector<std::size_t>{2} && scene.instances[2].transform.m == scene.instances[0].transform.m);
    scene.instances[0].shapeColor = std::array<float, 4>{1, 0, 0, 1};
    CHECK(cubes.follow(scene) == std::vector<std::size_t>{2} && scene.instances[2].shapeColor == scene.instances[0].shapeColor);
    CHECK(cubes.follow(scene).empty());
    const auto shown = [&](std::uint8_t decoration) {
        std::vector<std::uint8_t> all{decoration, 1, 0};
        cubes.show(all);
        return all[2];
    };
    CHECK(shown(1) == 1 && shown(0) == 0);
    CHECK(cubes.decorationOf(2) == std::optional<std::size_t>(0) && !cubes.decorationOf(0) && !cubes.decorationOf(7));
    CHECK(!cubes.mark(scene, 0, false) && shown(1) == 0 && !cubes.decorationOf(2));
    CHECK(!cubes.mark(scene, 0, true) && shown(1) == 1 && scene.instances.size() == 3);
}

void clipsFollowTheirOwnRig() {
    const auto root = testres::gameFolder("neots2-rig-clips-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        ts2::scene::AnimationLibrary library(assets);
        const std::string turn = "o-proceduralcasplatformrotateccw";
        const auto kept = std::make_shared<ts2::scene::Rig>();
        kept->nodes.resize(2);
        const auto keptClip = library.bound(kept, turn);
        for (std::size_t joints = 1; joints <= 32; ++joints) {
            const std::shared_ptr<ts2::scene::Rig> rig(new ts2::scene::Rig);
            rig->nodes.resize(joints);
            const auto clip = library.bound(rig, turn);
            CHECK(clip && clip->rotation.size() == joints);
            CHECK(library.bound(rig, turn) == clip);
        }
        CHECK(keptClip && library.bound(kept, turn) == keptClip);
        CHECK(library.bound(kept, "no such clip") == nullptr);
        CHECK(library.bound(nullptr, turn) == nullptr);
    }
    std::filesystem::remove_all(root);
}

// Textures and other scenegraph resources are found by name in the game folder's model packages.
void assetsFindResourcesByName() {
    const auto root = testres::gameFolder("neots2-assets-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        const auto texture = assets.texture("square_texture");
        CHECK(texture && texture->width == 2 && texture->height == 2);
        CHECK(texture && texture->rgba.size() == 16 && texture->rgba[0] == 255 && texture->rgba[4] == 0 && texture->rgba[5] == 255);
        const auto size = assets.textureSize("square_texture");
        CHECK(size && size->first == 2 && size->second == 2);
        CHECK(assets.byName(testres::kCres, "square_cres").has_value());
        CHECK(assets.byName(testres::kCres, "SQUARE_CRES").has_value());  // names are found in any case
        CHECK(!assets.byName(testres::kCres, "other_cres").has_value());
        // A group named with one or two hashes is taken as written. What follows the first '!' is the name.
        CHECK(assets.byName(testres::kCres, "#0x1C0532FA!square_cres").has_value());
        CHECK(assets.byName(testres::kCres, "##0x1C0532FA!square_cres").has_value());
        CHECK(!assets.byName(testres::kCres, "##0x5F000000!square_cres").has_value());
        CHECK(!assets.byName(testres::kCres, "##0x1C0532FA!##0x1C0532FA!square_cres").has_value());
        CHECK(!assets.texture("missing").has_value());
        CHECK(!assets.warnings.empty());
    }
    std::filesystem::remove_all(root);
}

void fencePiecesAreSplitAnewAfterARedraw() {
    const auto root = testres::gameFolder("neots2-fence-parts-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int glass = builder.model("square", {});
        CHECK(glass == 0 && !builder.scene().meshes.empty());
        auto& primitives = builder.scene().meshes[0].primitives;
        primitives.push_back(primitives.front());
        primitives.back().group = "glass_togglewalls";
        const auto split = builder.fenceParts(glass);
        CHECK(split.always == 1 && split.wallsShown == 2);

        builder.scene().meshes.clear();
        builder.forgetModels();
        const int plain = builder.model("square", {});
        const auto whole = builder.fenceParts(plain);
        CHECK(plain == 0 && whole.always == 0 && whole.wallsShown == -1);
    }
    std::filesystem::remove_all(root);
}

// A DXT texture drawn unchanged keeps the file's levels, largest first and down to 1 x 1, beside its
// decoded pixels. One whose levels stop early keeps only its largest, and makeBlockLevels gives it
// the game's smaller ones in place of the stored ones. A plain texture or a raw one keeps none.
void assetsKeepDxtLevelsAsStored() {
    std::vector<std::vector<std::uint8_t>> levels;
    for (std::uint32_t side = 8; side >= 1; side /= 2) {
        levels.push_back(std::vector<std::uint8_t>(sg::textureBytes(side, side, 4), static_cast<std::uint8_t>(side)));
    }
    auto resources = testres::squareModel("square");
    resources.push_back({testres::keyOf(testres::kTxtr, "dxt_txtr"), testres::blockTexture("dxt_txtr", 8, 8, 4, levels)});
    resources.push_back({testres::keyOf(testres::kTxtr, "short_txtr"), testres::blockTexture("short_txtr", 8, 8, 4, {levels[0], levels[1]})});
    const auto root = testres::gameFolder("neots2-dxt-test", resources);
    {
        ts2::scene::Assets assets(root);
        const auto stored = assets.textureAsStored("dxt");
        CHECK(stored && stored->blockFormat == 4 && stored->blockLevels == levels && stored->rgba.size() == 8 * 8 * 4);
        const auto plain = assets.texture("dxt");
        CHECK(plain && plain->blockLevels.empty() && plain->rgba == stored->rgba);
        const auto cut = assets.textureAsStored("short");
        CHECK(cut && cut->blockFormat == 4 && cut->blockLevels.size() == 1 && cut->blockLevels[0] == levels[0]);
        CHECK(cut && !ts2::scene::drawnFromBlocks(*cut));
        ts2::scene::Scene scene;
        scene.images.push_back(*cut);
        scene.images.push_back(*stored);
        ts2::scene::makeBlockLevels(scene);
        const auto made = ts2::dxtmips::smallerLevels(levels[0], 8, 8, 4);
        const auto& done = scene.images[0].blockLevels;
        CHECK(done.size() == 4 && done[0] == levels[0] && std::equal(made.begin(), made.end(), done.begin() + 1) && done[1] != levels[1]);
        CHECK(ts2::scene::drawnFromBlocks(scene.images[0]) && scene.images[1].blockLevels == levels);
        const auto raw = assets.textureAsStored("square_texture");
        CHECK(raw && raw->blockFormat == 0 && raw->blockLevels.empty());

        const auto bare = assets.textureAsStored("dxt", false);
        CHECK(bare && bare->width == 8 && bare->height == 8 && bare->rgba.empty() && bare->blockFormat == 4 && bare->blockLevels == levels);
        const auto cutBare = assets.textureAsStored("short", false);
        CHECK(cutBare && cutBare->rgba == cut->rgba && cutBare->blockLevels == cut->blockLevels);
        const auto rawBare = assets.textureAsStored("square_texture", false);
        CHECK(rawBare && rawBare->rgba == raw->rgba);

        ts2::scene::SceneBuilder builder(assets);
        builder.setKeepPixels(false);
        builder.setDrawnImages({{"short", {16, 4}}});
        const int drawn = builder.image("SHORT"), read = builder.image("dxt");
        CHECK(drawn == 0 && read == 1 && builder.image("short") == drawn);
        const auto& images = builder.scene().images;
        CHECK(images.size() == 2 && images[0].width == 16 && images[0].height == 4 && images[0].rgba.empty() && images[0].blockLevels.empty());
        CHECK(images[1].rgba.empty() && images[1].blockLevels == levels);
        const auto* pixels = builder.imageWithPixels(read);
        CHECK(pixels != nullptr && pixels->rgba == stored->rgba && pixels == builder.imageWithPixels(read));
        CHECK(builder.imageWithPixels(drawn) != nullptr && builder.imageWithPixels(drawn)->rgba == cut->rgba && builder.imageWithPixels(7) == nullptr);
        CHECK((builder.imageKeys() == std::vector<std::string>{"short", "dxt"}));
    }
    std::filesystem::remove_all(root);
}

// A DXT layer with no level of the composite's size is read as the game reads DXT, shrunk and
// compressed again in its format. Its colour blocks put the smaller colour first, which the game's
// reading takes as three colours and black (drawing would take four colours).
void aShrunkDxtLayerIsCompressedAgain() {
    const std::vector<std::uint8_t> block{0x20, 0xC0, 0x24, 0x49, 0x92, 0xB6, 0x6D, 0xDB,
                                          0x10, 0x00, 0x20, 0x80, 0xE4, 0xE4, 0x1B, 0x1B};
    std::vector<std::uint8_t> level;
    for (int i = 0; i < 4; ++i) {
        level.insert(level.end(), block.begin(), block.end());
    }
    auto resources = testres::squareModel("square");
    resources.push_back({testres::keyOf(testres::kTxtr, "layer_txtr"), testres::blockTexture("layer_txtr", 8, 8, 8, {level})});
    const auto root = testres::gameFolder("neots2-dxt-shrink-test", resources);
    {
        ts2::scene::Assets assets(root);
        const auto shrunk = assets.texture("layer", 4, 4);
        const auto floats = ts2::scene::triangleShrink(ts2::texfloat::readImage(level, 8, 8, ts2::texfloat::kDxt5), 8, 8, 4, 4);
        const auto again = sg::decodeRgba(ts2::texfloat::writeImage(floats, 4, 4, ts2::texfloat::kDxt5), 4, 4, 8);
        CHECK(shrunk && shrunk->width == 4 && shrunk->height == 4 && shrunk->rgba == again);
        const auto drawn = assets.texture("layer");
        CHECK(drawn && ts2::scene::triangleShrink(*drawn, 4, 4).rgba != again);
    }
    std::filesystem::remove_all(root);
}

// A custom neighborhood bridge: its NeighborhoodBuildingMaterial and NeighborhoodGlowMaterial show by
// day or at night by their
// showOnDay and takes the texture its texMaterial names, found through its own texture list in its
// group. Its deck names a road texture under its own group that only a replacement in the game's
// group 0x1C0532FA holds, and the game finds it there.
void neighborhoodBuildingMaterialsShowByDayOrNight() {
    const std::vector<std::uint8_t> pixels{255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
    auto resources = testres::squareModel("plain");
    auto night = testres::keyOf(testres::kTxtr, "bridge-night_txtr");
    night.group = 0x1C050000;
    resources.push_back({night, testres::texture("bridge-night_txtr", 2, 2, pixels)});
    resources.push_back({testres::keyOf(testres::kTxtr, "road_txtr"), testres::texture("road_txtr", 2, 2, pixels)});
    resources.push_back({testres::keyOf(testres::kTxmt, "structure_night_txmt"),
                         testres::material("structure_night_txmt", "NeighborhoodBuildingMaterial",
                                           {{"stdMatBaseTextureName", "##0x1C050000!bridge-night_txtr"},
                                            {"texMaterial", "bridge-night"},
                                            {"showOnDay", "false"}},
                                           {"##0x1C050000!bridge-night"})});
    resources.push_back({testres::keyOf(testres::kTxmt, "structure_day_txmt"),
                         testres::material("structure_day_txmt", "NeighborhoodBuildingMaterial",
                                           {{"texMaterial", "bridge-night"}, {"showOnDay", "true"}})});
    resources.push_back({testres::keyOf(testres::kTxmt, "glow_txmt"),
                         testres::material("glow_txmt", "NeighborhoodGlowMaterial",
                                           {{"texMaterial", "bridge-night"}, {"showOnDay", "false"}, {"stdMatAlphaBlendMode", "additive"}},
                                           {"##0x1C050000!bridge-night"})});
    resources.push_back({testres::keyOf(testres::kTxmt, "windows_glow_txmt"),
                         testres::material("windows_glow_txmt", "NeighborhoodGlowMaterial",
                                           {{"texMaterial", "bridge-night"}, {"showOnDay", "false"}, {"stdMatAlphaBlendMode", "none"}},
                                           {"##0x1C050000!bridge-night"})});
    resources.push_back({testres::keyOf(testres::kTxmt, "deck_txmt"),
                         testres::material("deck_txmt", "StandardMaterial",
                                           {{"stdMatBaseTextureName", "##0x1C050000!road"}, {"stdMatBaseTextureEnabled", "true"}})});
    const auto root = testres::gameFolder("neots2-hood-building-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        using Shown = ts2::scene::Material::Shown;
        const auto& materials = builder.scene().materials;
        const int atNight = builder.material("structure_night");
        CHECK(atNight >= 0 && materials[static_cast<std::size_t>(atNight)].shown == Shown::AtNight &&
              materials[static_cast<std::size_t>(atNight)].bareAtNight && materials[static_cast<std::size_t>(atNight)].image >= 0);
        // Without its group in its texture list, the plain name finds nothing in the game's group.
        const int byDay = builder.material("structure_day");
        CHECK(byDay >= 0 && materials[static_cast<std::size_t>(byDay)].shown == Shown::ByDay && materials[static_cast<std::size_t>(byDay)].image < 0);
        // Custom glows take the same rule, kept additive as their files ask. One whose file asks for
        // no blending is still cut by its texture's alpha.
        const int glow = builder.material("glow");
        CHECK(glow >= 0 && materials[static_cast<std::size_t>(glow)].shown == Shown::AtNight &&
              materials[static_cast<std::size_t>(glow)].alpha == ts2::scene::AlphaMode::Add && materials[static_cast<std::size_t>(glow)].image >= 0);
        const int windows = builder.material("windows_glow");
        CHECK(windows >= 0 && materials[static_cast<std::size_t>(windows)].alpha == ts2::scene::AlphaMode::Blend);
        const int deck = builder.material("deck");
        CHECK(deck >= 0 && materials[static_cast<std::size_t>(deck)].shown == Shown::Always && materials[static_cast<std::size_t>(deck)].image >= 0);
        CHECK(assets.textureByName("##0x1C050000!road").has_value());
        CHECK(!assets.textureByName("##0x1C050000!nothing").has_value());
        CHECK(!assets.textureByName("bridge-night").has_value());
    }
    std::filesystem::remove_all(root);
}

void movingTexturesAndObjectWaterAreRead() {
    auto resources = testres::squareModel("plain");
    const std::vector<std::uint8_t> pixels(16, 255);
    resources.push_back({testres::keyOf(testres::kTxtr, "belt_txtr"), testres::texture("belt_txtr", 2, 2, pixels)});
    const auto add = [&](const std::string& name, const std::string& type, std::vector<std::pair<std::string, std::string>> properties) {
        properties.insert(properties.begin(), {{"stdMatBaseTextureName", "belt"}, {"stdMatBaseTextureEnabled", "true"}});
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"), testres::material(name + "_txmt", type, properties)});
    };
    const std::string tf = "stdMatTextureCoordTfAnim";
    add("treads", "StandardMaterial",
        {{"stdMatTextureCoordAnimMode", "transform"}, {tf + "TransSpeed", "12"}, {tf + "TransStart", "0,1"}, {tf + "TransEnd", "0,0"}, {tf + "TransWaveform", "sawtooth"},
         {tf + "ScaleStartEnd", "0,3"}});
    add("still", "StandardMaterial", {{"stdMatTextureCoordAnimMode", "transform"}, {tf + "TransSpeed", "0"}, {tf + "RotSpeed", "nan"}});
    add("off", "StandardMaterial", {{tf + "TransSpeed", "12"}});
    add("bath", "WaterAnimatingTextures", {{"stdMatAlphaBlendMode", "none"}, {"stdMatLayer", "1"}, {"stdMatAlphaMultiplier", "0.5"}});
    const auto root = testres::gameFolder("neots2-moving-texture-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto read = [&](const std::string& name) { return builder.scene().materials.at(static_cast<std::size_t>(builder.material(name))); };
        const auto treads = read("treads").textureMotion;
        using Wave = ts2::scene::TextureMotion::Wave;
        CHECK(treads.has_value());
        if (treads) {
            CHECK(treads->slide.speed == 12 && treads->slide.wave == Wave::Sawtooth && treads->slide.from[1] == 1 && treads->slide.to[1] == 0);
            CHECK(treads->turn.speed == 0 && treads->turn.wave == Wave::Triangle && treads->turn.to[0] == 1);
            CHECK(treads->scale.from[0] == 0.001f && treads->scale.to[1] == 3 && treads->origin[0] == 0.5f);
        }
        CHECK(!read("still").textureMotion && !read("off").textureMotion);
        const auto bath = read("bath");
        CHECK(bath.alpha == ts2::scene::AlphaMode::Blend && bath.layer == 6 && bath.color[3] == 1);
    }
    std::filesystem::remove_all(root);
}

void wallsReadTheirLightFromTheFloorUp() {
    auto resources = testres::squareModel("mod");
    resources.push_back({testres::keyOf(testres::kTxmt, "brick_txmt"), testres::material("brick_txmt", "StandardMaterial", {})});
    const auto root = testres::gameFolder("neots2-wall-light-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int brick = builder.material("brick");
        using ts2::scene::ThickWall;
        const std::array<std::optional<ts2::scene::LightRect>, 2> rects{ts2::scene::LightRect{0, 0, 1, 1}, ts2::scene::LightRect{0, 0, 1, 1}};
        const auto lightAt = [&](const ThickWall& wall, float cut, bool top) {
            std::vector<ThickWall> walls{wall};
            ts2::scene::joinWalls(walls);
            ts2::scene::Surfaces surfaces;
            ts2::scene::addThickWall(builder, surfaces, walls.front(), 1000, cut, &rects);
            const auto& p = surfaces[brick];
            CHECK(p.lightUvs.size() * 3 == p.positions.size() * 2 && !p.lightUvs.empty());
            float z = top ? -100.0f : 100.0f, light = -1;
            for (std::size_t i = 0; i < p.lightUvs.size() / 2; ++i) {
                if (const float at = p.positions[i * 3 + 2]; top ? at > z : at < z) {
                    z = at;
                    light = p.lightUvs[i * 2 + 1];
                }
            }
            return light;
        };
        const auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        ThickWall w;
        w.q = {0, 0, 1, 0, 0, 3, 0, 3};
        w.points = {1, 2};
        w.left = w.right = "brick";
        CHECK(near(lightAt(w, 0, false), 1) && near(lightAt(w, 0, true), 0) && ts2::scene::lightMetres(w) == 3);
        CHECK(near(lightAt(w, 0.2f, false), 1) && near(lightAt(w, 0.2f, true), 0));
        w.foundation = true;
        w.q = {0, 0, 1, 0, 0, 0.75f, 0, 0.75f};
        CHECK(near(lightAt(w, 0, false), 1) && near(lightAt(w, 0, true), 0.25f) && ts2::scene::lightMetres(w) == 1);
        w.q = {0, 0, 1, 0, 0, 0.75f, -0.5f, 0.75f};
        CHECK(near(lightAt(w, 0, false), 1) && near(lightAt(w, 0, true), 0.375f) && ts2::scene::lightMetres(w) == 2);
        w.foundation = false;
        w.toRoof = w.coveringFromBottom = true;
        w.q = {0, 0, 1, 0, 0, 3.5f, 0, 3.5f};
        CHECK(near(lightAt(w, 0, true), 0.125f) && ts2::scene::lightMetres(w) == 4 && ts2::scene::metresHigh(w) == 4);
        w.q = {0, 0, 1, 0, 0, 5.5f, 0, 5.5f};
        CHECK(near(lightAt(w, 0, true), 1 - 5.5f / 6) && ts2::scene::lightMetres(w) == 4 && ts2::scene::metresHigh(w) == 6);
        w.q = {0, 0, 1, 0, 0, 3, 0, 3};
        CHECK(near(lightAt(w, 0, true), 0) && ts2::scene::lightMetres(w) == 3);
    }
    std::filesystem::remove_all(root);
}

// A wall whose floor is higher at its middle bends there: its sides, their paint and its top.
void diagonalWallsFollowTheGroundAtTheirMiddle() {
    auto resources = testres::squareModel("mod");
    resources.push_back({testres::keyOf(testres::kTxmt, "brick_txmt"), testres::material("brick_txmt", "StandardMaterial", {})});
    const auto root = testres::gameFolder("neots2-wall-middle-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int brick = builder.material("brick");
        CHECK(brick >= 0);
        constexpr int kTop = 1000;
        std::vector<ts2::scene::ThickWall> walls(1);
        auto& w = walls.front();
        w.q = {0, 0, 1, 1, 0, 3, 0, 3};
        w.points = {1, 2};
        w.left = w.right = "brick";
        w.bottomRise = 0.25f;
        ts2::scene::joinWalls(walls);
        // The lowest and highest points over the wall's middle, and how many vertices lie there.
        const auto middle = [&](int material, float cut) {
            ts2::scene::Surfaces surfaces;
            ts2::scene::addThickWall(builder, surfaces, w, kTop, cut);
            std::array<float, 3> found{100, -100, 0};
            const auto& p = surfaces[material];
            for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
                if (std::fabs(p.positions[i] + p.positions[i + 1] - 1) < 1e-4f) {
                    const float z = p.positions[i + 2];
                    found = {std::min(found[0], z), std::max(found[1], z), found[2] + 1};
                    if (material == brick && cut == 0) {
                        CHECK(std::fabs(p.uvs[i / 3 * 2 + 1] - (3 - z) / 3) < 1e-4f);
                    }
                }
            }
            return found;
        };
        const auto near = [](const std::array<float, 3>& found, float low, float high) {
            return found[2] > 0 && std::fabs(found[0] - low) < 1e-4f && std::fabs(found[1] - high) < 1e-4f;
        };
        CHECK(near(middle(brick, 0), 0.25f, 3));
        CHECK(near(middle(kTop, 0), 3, 3));
        // Cut down, its top follows the floor.
        CHECK(near(middle(brick, 0.2f), 0.25f, 0.45f));
        CHECK(near(middle(kTop, 0.2f), 0.45f, 0.45f));
        // With one end lowered it stands at full height at the other, and is cut down from its middle on.
        const auto topAtX = [&](int loweredEnds, float from, float to) {
            ts2::scene::Surfaces surfaces;
            ts2::scene::addThickWall(builder, surfaces, w, kTop, 0.2f, nullptr, loweredEnds);
            const auto& at = surfaces[brick].positions;
            float top = -100;
            for (std::size_t i = 0; i + 2 < at.size(); i += 3) {
                if (at[i] >= from && at[i] <= to) {
                    top = std::max(top, at[i + 2]);
                }
            }
            return top;
        };
        CHECK(std::fabs(topAtX(1, 0.9f, 2) - 3) < 1e-4f && topAtX(1, -1, 0.4f) < 0.5f);
        CHECK(std::fabs(topAtX(2, -1, 0.1f) - 3) < 1e-4f && topAtX(2, 0.6f, 2) < 0.5f);
        w.bottomRise = 0;
        CHECK(middle(brick, 0)[2] == 0);
    }
    std::filesystem::remove_all(root);
}

// A custom mesh is often kept in another group than its bare name leads to. A part's reference list
// gives its key, and that finds it.
void aModelIsFoundAtItsKey() {
    auto resources = testres::squareModel("mod");
    resources[0].key.group = 0x1C050000;
    const sg::Link at = resources[0].key;
    const auto root = testres::gameFolder("neots2-model-key-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        CHECK(builder.model("mod", {}) < 0);
        CHECK(builder.model("mod", {}, nullptr, &at) >= 0);
        CHECK(builder.skinnedModel("mod", {}, nullptr, &at) >= 0);
    }
    std::filesystem::remove_all(root);
}

// An NPC kept in the object packages, such as the Therapist, has its face material filed under its
// object's group with high instance 0. Its face shape names the material, and the name finds it.
void aNameFindsAnObjectGroupResourceWithoutHighInstance() {
    constexpr std::uint32_t kGroup = 0x7F32FC43;
    auto key = testres::keyOf(testres::kTxmt, "face_txmt");
    key.group = kGroup;
    key.instanceHigh = 0;
    const auto root = testres::gameFolder("neots2-object-group-name-test", {});
    testres::writeFile(root / "base" / "TSData" / "Res" / "Objects" / "objects.package",
                       testres::package({{key, testres::material("face_txmt", "SimSkin", {})}}));
    {
        ts2::scene::Assets assets(root);
        CHECK(!assets.byName(testres::kTxmt, "face_txmt").has_value());
        assets.useCharacterGroup(kGroup);
        CHECK(assets.byName(testres::kTxmt, "face_txmt").has_value());
        CHECK(!assets.byName(testres::kTxmt, "other_txmt").has_value());
    }
    // An Assets made where a removed one was starts without the group in use there.
    std::optional<ts2::scene::Assets> place;
    place.emplace(root);
    place->useCharacterGroup(kGroup);
    CHECK(place->byName(testres::kTxmt, "face_txmt").has_value());
    place.reset();
    place.emplace(root);
    CHECK(!place->byName(testres::kTxmt, "face_txmt").has_value());
    place.reset();
    std::filesystem::remove_all(root);
}

// A part set may name a group its shape leaves out, and that group is drawn. A group nothing names is not.
void aPartSetDrawsAGroupItsShapeLeavesOut() {
    auto resources = testres::squareModel("strands");
    // The shape lists another group than the mesh's "square".
    for (auto& r : resources) {
        if (r.key.type == testres::kShpe) {
            r.data = testres::shape("strands_shpe", "strands_tslocator_gmnd", "other", "strands_material");
        }
    }
    const auto root = testres::gameFolder("neots2-part-group-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        CHECK(builder.model("strands", {}) < 0);
        CHECK(builder.model("strands", {{"strands_material", "square"}}) >= 0);
    }
    std::filesystem::remove_all(root);
}

// A group whose shape gives it a Null "_null" material is left out of the model, as a skill meter's
// tube is until its script sets the skill's materials. The same model given a material for that
// group, as a lot object drawn again with its script's materials is, builds it.
void aNullGroupIsBuiltWithAScriptMaterial() {
    auto resources = testres::squareModel("meter");
    for (auto& r : resources) {
        if (r.key.type == testres::kShpe) {
            r.data = testres::shape("meter_shpe", "meter_tslocator_gmnd", "square", "meter_null");
        }
    }
    resources.push_back({testres::keyOf(testres::kTxmt, "meter_null_txmt"), testres::material("meter_null_txmt", "Null", {})});
    const auto root = testres::gameFolder("neots2-null-group-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto primitives = [&](int mesh) { return mesh < 0 ? std::size_t{0} : builder.scene().meshes[static_cast<std::size_t>(mesh)].primitives.size(); };
        CHECK(primitives(builder.model("meter", {})) == 0);
        CHECK(primitives(builder.model("meter", {{"meter_material", "square"}})) == 1);
    }
    std::filesystem::remove_all(root);
}

void onlyTheNullTypeHidesAGroup() {
    auto resources = testres::squareModel("lamp");
    const auto add = [&](const std::string& name, const char* type) {
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"), testres::material(name + "_txmt", type, {{"stdMatDiffCoef", "0.4,0.4,0.4,0"}})});
    };
    add("solid_null", "StandardMaterial");
    add("clear_null", "DiffuseAlphaMaterial");
    add("off", "Null");
    add("scalp_null", "SimSkin");
    const auto root = testres::gameFolder("neots2-null-type-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto drawn = [&](const char* material) { return builder.model("lamp", {{material, "square"}}) >= 0; };
        CHECK(drawn("solid_null") && drawn("clear_null") && !drawn("off") && !drawn("scalp_null") && !drawn("missing_null") && !drawn("guoboff"));
        CHECK(!builder.drawsNothing("Solid_Null") && builder.drawsNothing("OFF") && builder.drawsNothing("missing_null") && builder.drawsNothing("GUOBOff") && !builder.drawsNothing("missing"));
        const auto& clear = builder.scene().materials[static_cast<std::size_t>(builder.material("clear_null"))];
        CHECK(clear.alpha == ts2::scene::AlphaMode::Blend && clear.color[3] == 0);
    }
    std::filesystem::remove_all(root);
}

// No hair's strands are typed SimHair in the files. The game draws a hair part's SimStandardMaterial
// as SimHair: before other blended surfaces, writing depth. Its SimSkin scalp stays as it is.
void aHairPartDrawsItsStrandsAsSimHair() {
    const auto root = testres::gameFolder(
        "neots2-hair-material-test",
        {{testres::keyOf(testres::kTxmt, "strands_txmt"), testres::material("strands_txmt", "SimStandardMaterial", {{"stdMatAlphaBlendMode", "blend"}})},
         {testres::keyOf(testres::kTxmt, "scalp_txmt"), testres::material("scalp_txmt", "SimSkin", {{"stdMatAlphaBlendMode", "blend"}})}});
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int plain = builder.material("strands");
        const int hair = builder.material("strands", true);
        const int scalp = builder.material("scalp", true);
        CHECK(plain >= 0 && hair >= 0 && scalp >= 0 && plain != hair);
        CHECK(scalp == builder.material("scalp"));
        CHECK(builder.material("nothing", true) == -1);
        if (plain >= 0 && hair >= 0 && scalp >= 0) {
            const auto& materials = builder.scene().materials;
            CHECK(materials[static_cast<std::size_t>(plain)].layer == 17 && !materials[static_cast<std::size_t>(plain)].blendedHair);
            CHECK(materials[static_cast<std::size_t>(hair)].layer == 3 && materials[static_cast<std::size_t>(hair)].blendedHair);
            CHECK(materials[static_cast<std::size_t>(scalp)].layer == 17 && !materials[static_cast<std::size_t>(scalp)].blendedHair);
        }
    }
    std::filesystem::remove_all(root);
}

// A pet's collar and fur are blended with hair's flag. Both write depth, so the fur behind the collar can't cover it.
void aCollarAndFurAreDrawnAsHair() {
    const auto root = testres::gameFolder(
        "neots2-collar-material-test",
        {{testres::keyOf(testres::kTxmt, "collar_txmt"),
          testres::material("collar_txmt", "SimStandardMaterial", {{"simHairFlag", "true"}, {"stdMatAlphaBlendMode", "blend"}})},
         {testres::keyOf(testres::kTxmt, "fur_txmt"), testres::material("fur_txmt", "SimSkin", {{"simHairFlag", "true"}, {"stdMatAlphaBlendMode", "blend"}})},
         {testres::keyOf(testres::kTxmt, "solid_txmt"), testres::material("solid_txmt", "SimSkin", {{"simHairFlag", "true"}, {"stdMatAlphaBlendMode", "none"}})},
         {testres::keyOf(testres::kTxmt, "table_txmt"),
          testres::material("table_txmt", "StandardMaterial", {{"simHairFlag", "true"}, {"stdMatAlphaBlendMode", "blend"}})}});
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto drawn = [&](const char* name, int layer, bool asHair) {
            const int m = builder.material(name);
            if (m < 0) {
                return false;
            }
            const auto& made = builder.scene().materials[static_cast<std::size_t>(m)];
            return made.layer == layer && made.blendedHair == asHair;
        };
        CHECK(drawn("collar", 3, true));
        CHECK(drawn("fur", 3, true));
        CHECK(drawn("solid", 0, false));
        CHECK(drawn("table", 17, false));
    }
    std::filesystem::remove_all(root);
}

// A wall cut by a door's mask keeps its covering's texture as it is (shared with the uncut wall) and
// takes the mask as its own texture, as the game's walls do. A mask whose material has
// tsMirrorWallMask 1 runs the other way across the face, as the Rutherfords' diagonal door's se masks.
void aWallMaskStaysItsOwnTexture() {
    std::vector<testres::Resource> resources;
    for (const std::string name : {"plain", "door_mask"}) {
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"),
                             testres::material(name + "_txmt", "StandardMaterial",
                                               {{"stdMatBaseTextureName", name + "_tex"}, {"stdMatBaseTextureEnabled", "true"}})});
    }
    resources.push_back({testres::keyOf(testres::kTxmt, "door_mask_se_txmt"),
                         testres::material("door_mask_se_txmt", "StandardMaterial",
                                           {{"stdMatBaseTextureName", "door_mask_tex"}, {"tsMirrorWallMask", "1"}})});
    resources.push_back({testres::keyOf(testres::kTxtr, "plain_tex_txtr"), testres::texture("plain_tex_txtr", 1, 1, {200, 100, 50, 255})});
    resources.push_back({testres::keyOf(testres::kTxtr, "door_mask_tex_txtr"),
                         testres::texture("door_mask_tex_txtr", 2, 1, {0, 0, 0, 0, 255, 255, 255, 255})});
    const auto root = testres::gameFolder("neots2-wall-mask-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int cut = builder.maskedMaterial("plain", "door_mask_se");
        const int other = builder.maskedMaterial("plain", "door_mask");
        CHECK(cut >= 0 && other >= 0 && cut != other);
        CHECK(builder.maskedMaterial("plain", "nothing") == -1);
        if (cut >= 0 && other >= 0) {
            const auto& m = builder.scene().materials[static_cast<std::size_t>(cut)];
            const auto& n = builder.scene().materials[static_cast<std::size_t>(other)];
            const int plain = m.image;
            CHECK(plain >= 0 && n.image == plain && m.mask >= 0 && m.mask != plain && n.mask == m.mask);
            CHECK(m.maskMirrored && !n.maskMirrored);
            CHECK(m.alpha == ts2::scene::AlphaMode::Opaque);
            const auto& base = builder.scene().images[static_cast<std::size_t>(plain)];
            CHECK(base.width == 1 && base.rgba.size() == 4 && base.rgba[3] == 255);
            if (m.mask >= 0) {
                const auto& mask = builder.scene().images[static_cast<std::size_t>(m.mask)];
                CHECK(mask.width == 2 && mask.rgba.size() == 8 && mask.rgba[3] == 0 && mask.rgba[7] == 255);
            }
        }
    }
    std::filesystem::remove_all(root);
}

// A wall cut down higher than usual, for deep snow, fills the foot of a hidden window's hole. A doorway
// stays open, and so does what shows at the usual height. A sloping top is cut by the opening it crosses.
void wallsCutDownInSnowFillWindowHoles() {
    constexpr std::uint32_t kColumns = 16, kRows = 30;  // rows of a tenth of a tile
    const auto mask = [](std::uint32_t holeEnd) {
        std::vector<std::uint8_t> rgba;
        for (std::uint32_t row = 0; row < kRows; ++row) {
            for (std::uint32_t column = 0; column < kColumns; ++column) {
                rgba.insert(rgba.end(), {255, 255, 255, static_cast<std::uint8_t>(row >= 5 && row < holeEnd ? 0 : 255)});
            }
        }
        return rgba;
    };
    std::vector<testres::Resource> resources;
    for (const std::string name : {"plain", "window_mask", "door_mask"}) {
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"),
                             testres::material(name + "_txmt", "StandardMaterial",
                                               {{"stdMatBaseTextureName", name + "_tex"}, {"stdMatBaseTextureEnabled", "true"}})});
    }
    resources.push_back({testres::keyOf(testres::kTxtr, "plain_tex_txtr"), testres::texture("plain_tex_txtr", 1, 1, {200, 100, 50, 255})});
    resources.push_back({testres::keyOf(testres::kTxtr, "window_mask_tex_txtr"), testres::texture("window_mask_tex_txtr", kColumns, kRows, mask(27))});
    resources.push_back({testres::keyOf(testres::kTxtr, "door_mask_tex_txtr"), testres::texture("door_mask_tex_txtr", kColumns, kRows, mask(kRows))});
    const auto root = testres::gameFolder("neots2-snow-window-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        // How much of a sloping wall's top shows between two heights, along the wall.
        const auto topBetween = [&](const std::string& name, int loweredEnds, float low, float high) {
            std::vector<ts2::scene::ThickWall> walls(1);
            auto& w = walls.front();
            w.q = {0, 0, 1, 0, 0, 3, 0, 3};
            w.left = w.right = w.leftCovering = w.rightCovering = "plain";
            if (!name.empty()) {
                w.leftMask = w.rightMask = name;
                w.left = w.right = builder.scene().materials[static_cast<std::size_t>(builder.maskedMaterial("plain", name))].name;
            }
            ts2::scene::joinWalls(walls);
            ts2::scene::Surfaces surfaces;
            ts2::scene::addThickWall(builder, surfaces, w, 1000, ts2::scene::kCutWallHeight, nullptr, loweredEnds);
            const auto& top = surfaces[1000];
            float shown = 0;
            for (std::size_t i = 0; i + 8 < top.positions.size(); i += 9) {
                const float* p = &top.positions[i];
                const float middle = (p[2] + p[5] + p[8]) / 3;
                if (top.normals[i + 2] > 0.5f && middle > low && middle < high) {
                    shown += std::max({p[0], p[3], p[6]}) - std::min({p[0], p[3], p[6]});
                }
            }
            return shown;
        };
        // The window's opening goes from 0.3 to 2.5 up, and a slope's top shows only above and below it.
        for (const int end : {1, 2}) {
            CHECK(topBetween("", end, 0.5f, 2.3f) > 0);
            CHECK(topBetween("window_mask", end, 0.5f, 2.3f) == 0);
            CHECK(topBetween("window_mask", end, 2.5f, 3) > 0);
            CHECK(topBetween("window_mask", end, 0.1f, 0.3f) > 0);
            CHECK(topBetween("door_mask", end, 0.1f, 2.3f) == 0);
        }
        // Whether the wall's sides show the mask's holes.
        const auto showsHoles = [&](const std::string& name, float cutHeight, int loweredEnds) {
            const int masked = builder.maskedMaterial("plain", name);
            CHECK(masked >= 0);
            std::vector<ts2::scene::ThickWall> walls(1);
            auto& w = walls.front();
            w.q = {0, 0, 1, 0, 0, 3, 0, 3};
            w.leftCovering = w.rightCovering = "plain";
            w.leftMask = w.rightMask = name;
            w.left = w.right = builder.scene().materials[static_cast<std::size_t>(masked)].name;
            ts2::scene::joinWalls(walls);
            ts2::scene::Surfaces surfaces;
            ts2::scene::addThickWall(builder, surfaces, w, 1000, cutHeight, nullptr, loweredEnds);
            const bool whole = !surfaces[builder.material("plain")].positions.empty();
            const bool holed = !surfaces[masked].positions.empty();
            CHECK(whole != holed);
            return holed;
        };
        using ts2::scene::kCutWallHeight, ts2::scene::kCutWallHeightInSnow;
        CHECK(!showsHoles("window_mask", kCutWallHeightInSnow, 3));
        CHECK(showsHoles("window_mask", kCutWallHeightInSnow, 1));  // its window still stands
        CHECK(showsHoles("window_mask", kCutWallHeight, 3));
        CHECK(showsHoles("door_mask", kCutWallHeightInSnow, 3));
    }
    std::filesystem::remove_all(root);
}

// A terrain paint names its texture and its "_detail" texture as they are, for the shader to lay
// one over the other as the game's lot terrain does.
void terrainKeepsItsDetailTexture() {
    std::vector<testres::Resource> resources;
    resources.push_back({testres::keyOf(testres::kTxtr, "grass_txtr"), testres::texture("grass_txtr", 1, 1, {10, 200, 10, 0})});
    resources.push_back({testres::keyOf(testres::kTxtr, "grass_detail_txtr"), testres::texture("grass_detail_txtr", 1, 1, {0, 0, 0, 128})});
    resources.push_back({testres::keyOf(testres::kTxtr, "sand_txtr"), testres::texture("sand_txtr", 1, 1, {200, 200, 100, 255})});
    const auto root = testres::gameFolder("neots2-terrain-detail-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int grass = builder.terrainMaterial("grass", 5, 0.9f, true);
        const int sand = builder.terrainMaterial("sand", 5, 0.9f, false);
        CHECK(grass >= 0 && sand >= 0 && builder.terrainMaterial("nothing", 5, 0.9f, false) == -1);
        if (grass >= 0 && sand >= 0) {
            const auto& g = builder.scene().materials[static_cast<std::size_t>(grass)];
            const auto& s = builder.scene().materials[static_cast<std::size_t>(sand)];
            CHECK(g.terrain && g.image >= 0 && g.detail >= 0 && g.detail != g.image && g.detailRepeats == 5);
            CHECK(g.alpha == ts2::scene::AlphaMode::Layer && g.color[0] == 0.9f);
            CHECK(s.terrain && s.detail == -1 && s.alpha == ts2::scene::AlphaMode::Opaque);
            if (g.image >= 0) {
                const auto& image = builder.scene().images[static_cast<std::size_t>(g.image)];
                CHECK(image.width == 1 && image.rgba.size() == 4 && image.rgba[1] == 200);
            }
        }
    }
    std::filesystem::remove_all(root);
}

// A character file names its own models with the group of the game session that saved it (0x6F...).
// Those names find the file's own resources while it is in use, and nothing once it is released or
// for a Sim kept in an object group. A Sim copied from a template names a group no file has, which
// finds the file's own resources too.
void characterFilesFindTheirSessionGroupNames() {
    const auto root = testres::gameFolder("neots2-character-group-test", {});
    auto own = testres::squareModel("face");
    for (auto& r : own) {
        r.key.group = 0xFFFFFFFF;
    }
    const auto file = root / "N001_User00001.package";
    testres::writeFile(file, testres::package(own));
    {
        ts2::scene::Assets assets(root);
        const std::string name = "#0x6f000fbf!face_cres";
        CHECK(!assets.byName(testres::kCres, name).has_value());
        {
            const ts2::scene::Assets::CharacterInUse inUse(assets, file);
            CHECK(assets.byName(testres::kCres, name).has_value());
            CHECK(assets.byName(testres::kCres, "#0x7f3c3025!face_cres").has_value());
        }
        CHECK(!assets.byName(testres::kCres, "#0x7f3c3025!face_cres").has_value());
        CHECK(!assets.byName(testres::kCres, name).has_value());
        {
            const ts2::scene::Assets::CharacterInUse inUse(assets, 0x7F000001u);
            CHECK(!assets.byName(testres::kCres, name).has_value());
            CHECK(!assets.byName(testres::kCres, "#0x7f3c3025!face_cres").has_value());
        }
    }
    std::filesystem::remove_all(root);
}

// A file may store a resource without the high instance its link gives it (Bella Goth's face).
void aResourceWithoutHighInstanceIsFound() {
    auto resources = testres::squareModel("face");
    for (auto& r : resources) {
        if (r.key.type == testres::kShpe || r.key.type == testres::kTxmt) {
            r.key.instanceHigh = 0;
        }
    }
    const auto root = testres::gameFolder("neots2-no-high-instance-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("face", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& scene = builder.scene();
            const auto& primitives = scene.meshes[static_cast<std::size_t>(model)].primitives;
            CHECK(primitives.size() == 1 && primitives[0].material >= 0 &&
                  scene.materials[static_cast<std::size_t>(primitives[0].material)].image >= 0);
        }
        sg::Link other = resources[1].key;
        other.instance += 1;
        CHECK(!assets.byKey(other).has_value());
    }
    std::filesystem::remove_all(root);
}

// Create a Sim's files can give their own models the same names.
void ownModelsOfTwoFilesStayApart() {
    std::vector<testres::Resource> shared;
    for (const char* shape : {"one", "two"}) {
        auto parts = testres::squareModel(shape);
        shared.insert(shared.end(), parts.begin() + 1, parts.end());
    }
    const auto root = testres::gameFolder("neots2-own-link-test", shared);
    sg::Link link = testres::keyOf(testres::kCres, "face_cres");
    link.group = 0xFFFFFFFF;
    const auto first = root / "N001_User00001.package", second = root / "N001_User00002.package";
    testres::writeFile(first, testres::package({{link, testres::resourceNode("one_shpe")}}));
    testres::writeFile(second, testres::package({{link, testres::resourceNode("two_shpe")}}));
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        CHECK(assets.ownLink(link).group == 0xFFFFFFFF);
        const auto build = [&](const std::filesystem::path& file, sg::Link& at) {
            const ts2::scene::Assets::CharacterInUse inUse(assets, file);
            at = assets.ownLink(link);
            return builder.model("face", {}, nullptr, &at);
        };
        sg::Link a, b;
        const int firstModel = build(first, a);
        const int secondModel = build(second, b);
        CHECK(a.group != 0xFFFFFFFF && b.group != 0xFFFFFFFF && a.group != b.group);
        CHECK(firstModel >= 0 && secondModel >= 0 && firstModel != secondModel);
        CHECK(assets.byKey(a).has_value() && assets.byKey(b).has_value());
    }
    std::filesystem::remove_all(root);
}

// The answers a Sim's looks gave stay once their reader moves onto other assets, as the answers the
// lot's load scripts got carry on into play. Here the character file changes in between, so only a
// kept answer is still 1.
void outfitAnswersStayOnOtherAssets() {
    const auto root = testres::gameFolder("neots2-outfit-answers-test", {});
    const auto file = root / "N001_User00001.package";
    const auto writeCharacter = [&](bool bodyOptions) {
        std::vector<ts2::propset::Property> age{{ts2::propset::kUintType, "species", 2, {}, {}}};
        if (bodyOptions) {
            age.push_back({ts2::propset::kUintType, "petbodyoption0", 1, {}, {}});
        }
        const std::vector<std::uint8_t> emptyList{0xEF, 0xBE, 0xAD, 0xDE, 2, 0, 0, 0, 0, 0, 0, 0};
        testres::writeFile(file, testres::package({{{0xAC598EAC, 0xFFFFFFFF, 1, 0}, ts2::propset::writeBinary(age)},
                                                   {{0xAC506764, 0xFFFFFFFF, 1, 0}, emptyList}}));
    };
    constexpr std::uint16_t kEveryday = 1, kOtherSpecies = 10;
    writeCharacter(true);
    {
        ts2::scene::Assets loading(root);
        ts2::scene::OutfitProperties asked(loading);
        CHECK(asked.get(file, kEveryday, kOtherSpecies) == 1);
        writeCharacter(false);
        ts2::scene::Assets playing(root);
        CHECK(ts2::scene::OutfitProperties(playing).get(file, kEveryday, kOtherSpecies) == 0);
        ts2::scene::OutfitProperties kept = std::move(asked);
        kept.useAssets(playing);
        CHECK(kept.get(file, kEveryday, kOtherSpecies) == 1);
    }
    std::filesystem::remove_all(root);
}

// The composite a group of part `i`, override `j` got, empty for none.
std::string groupMaterial(const std::map<std::pair<std::size_t, std::size_t>, std::string>& composites, std::size_t i, std::size_t j) {
    const auto it = composites.find({i, j});
    return it != composites.end() ? it->second : std::string();
}

// Clothes are drawn over the skin as the game builds them: groups by subset name, a bottom's taken
// as the top's, each name one composite of the skin under it, a PlantSim's plant skin, then its own
// SimSkin materials. A group with no texture leaves its layer out, so it shows the skin, and a group
// that isn't SimSkin keeps its material. A hair's scalp follows the same rule.
void clothesAreDrawnOverTheSkinByGroup() {
    std::vector<testres::Resource> resources;
    const std::vector<std::uint8_t> pixel{255, 255, 255, 255};
    for (const std::string name : {"skin", "plant", "cloth", "pants", "glass"}) {
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"),
                             testres::material(name + "_txmt", name == "glass" ? "StandardMaterial" : "SimSkin",
                                               {{"stdMatBaseTextureName", name + "_tex"}, {"stdMatBaseTextureEnabled", "true"}})});
        resources.push_back({testres::keyOf(testres::kTxtr, name + "_tex_txtr"), testres::texture(name + "_tex_txtr", 1, 1, pixel)});
    }
    resources.push_back({testres::keyOf(testres::kTxmt, "bare_txmt"), testres::material("bare_txmt", "SimSkin", {})});
    const auto root = testres::gameFolder("neots2-clothes-composite-test", resources);
    {
        using ts2::scene::SimPart;
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        ts2::scene::SimLook look;
        look.skinSets[ts2::scene::kBottomPart] = {{"skin", "bottom"}};
        SimPart top, bottom;
        top.part = ts2::scene::kTopPart;
        top.overrides = {{"cloth", "noblend"}, {"bare", "top"}};
        bottom.part = ts2::scene::kBottomPart;
        bottom.overrides = {{"pants", "bottom"}, {"glass", "lens"}};
        look.parts = {top, bottom};
        auto composites = ts2::scene::clothesComposites(builder, assets, look);
        CHECK(composites.size() == 3);
        CHECK(groupMaterial(composites, 0, 0) == "_skin_cloth");
        // The shirt's untextured group and the pants share one composite: the skin, then the pants.
        CHECK(groupMaterial(composites, 0, 1) == "_skin_bare_pants" && groupMaterial(composites, 1, 0) == "_skin_bare_pants");
        CHECK(groupMaterial(composites, 1, 1).empty());
        const int material = builder.material("_skin_bare_pants");
        CHECK(material >= 0 && builder.scene().materials[static_cast<std::size_t>(material)].image >= 0);
        // A PlantSim's plant skin lies between the skin and the clothes.
        look.plantBodySets = {{{"plant", ""}}};
        composites = ts2::scene::clothesComposites(builder, assets, look);
        CHECK(groupMaterial(composites, 0, 0) == "_skin_plant_cloth");
        // A look without its skin sets takes its single skin material, a body its body skin.
        ts2::scene::SimLook body;
        body.skinBody = "skin";
        SimPart outfit;
        outfit.part = ts2::scene::kBodyPart;
        outfit.overrides = {{"bare", "body"}};
        body.parts = {outfit};
        CHECK(groupMaterial(ts2::scene::clothesComposites(builder, assets, body), 0, 0) == "_skin_bare");
        // A group the skin set has no material for takes the default skin set's, asked for once.
        ts2::scene::SimLook sets;
        sets.skinSets[ts2::scene::kBottomPart] = {{"skin", "bottom"}, {"skin", "top"}};
        SimPart shirt;
        shirt.part = ts2::scene::kTopPart;
        shirt.overrides = {{"cloth", "chest"}, {"bare", "arms"}};
        sets.parts = {shirt};
        int asked = 0;
        const auto fallback = [&] {
            ++asked;
            return std::vector<ts2::scenegraph::MaterialOverride>{{"plant", "chest"}, {"skin", "legs"}};
        };
        const auto withDefault = ts2::scene::clothesComposites(builder, assets, sets, fallback);
        CHECK(groupMaterial(withDefault, 0, 0) == "_plant_cloth" && groupMaterial(withDefault, 0, 1).empty() && asked == 1);
        // A hair's scalp lies over the bald head and plant head by the same rule. A custom scalp
        // with no texture shows the bald head's skin, and a scalp that isn't SimSkin keeps its material.
        look.skinHair = "skin";
        look.plantHead = "plant";
        CHECK(ts2::scene::hairOverScalp(builder, assets, look, "cloth") == "_skin_plant_cloth");
        CHECK(ts2::scene::hairOverScalp(builder, assets, look, "bare") == "_skin_plant_bare");
        const int scalp = builder.material("_skin_plant_bare");
        CHECK(scalp >= 0 && builder.scene().materials[static_cast<std::size_t>(scalp)].image >= 0);
        CHECK(ts2::scene::hairOverScalp(builder, assets, look, "glass") == "glass");
        ts2::scene::SimLook bare;
        const auto head = [] { return std::vector<ts2::scenegraph::MaterialOverride>{{"skin", "hair"}}; };
        CHECK(ts2::scene::hairOverScalp(builder, assets, bare, "bare", head) == "_skin_bare");
        CHECK(ts2::scene::hairOverScalp(builder, assets, bare, "bare") == "bare");
    }
    std::filesystem::remove_all(root);
}

void facesWithoutTheirSkinTakeAStandIn() {
    const auto pixel = [](std::uint8_t red, std::uint8_t alpha) { return std::vector<std::uint8_t>{red, 0, 0, alpha}; };
    std::vector<testres::Resource> resources{
        {testres::keyOf(testres::kTxtr, "eyes_txtr"), testres::texture("eyes_txtr", 1, 1, pixel(255, 0))},
        {testres::keyOf(testres::kTxtr, "medium_txtr"), testres::texture("medium_txtr", 1, 1, pixel(100, 255))},
        {testres::keyOf(testres::kTxtr, "own_txtr"), testres::texture("own_txtr", 1, 1, pixel(50, 255))}};
    const auto face = [&](const std::string& name, const std::string& skin) {
        resources.push_back({testres::keyOf(testres::kTxmt, name + "_txmt"),
                             testres::material(name + "_txmt", "SimSkin",
                                               {{"numTexturesToComposite", "2"}, {"baseTexture0", skin}, {"baseTexture1", "eyes"},
                                                {"stdMatBaseTextureName", skin}, {"stdMatBaseTextureEnabled", "true"}})});
    };
    face("sound", "own");
    face("broken", "removed");
    face("lost", "removed");
    face("hurt", "damaged");
    resources.push_back({testres::keyOf(testres::kTxtr, "damaged_txtr"), {1, 2, 3, 4}});
    face("made", "removed");
    const auto root = testres::gameFolder("neots2-face-stand-in-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto red = [&](int material) {
            const int image = material >= 0 ? builder.scene().materials[static_cast<std::size_t>(material)].image : -1;
            const auto* pixels = builder.imageWithPixels(image);
            return pixels != nullptr ? static_cast<int>(pixels->rgba[0]) : -1;
        };
        int asked = 0;
        builder.setFaceStandIn([&] {
            ++asked;
            return std::string("medium");
        });
        CHECK(red(builder.material("sound")) == 50 && asked == 0);
        CHECK(red(builder.material("broken")) == 100 && asked == 1);
        CHECK(red(builder.material("hurt")) == 100);
        CHECK(red(builder.layeredMaterial("made_eyes", "made", {}, {"eyes"})) == 100);
        builder.setFaceStandIn([] { return std::string("removed too"); });
        CHECK(red(builder.material("lost")) == -1);
    }
    std::filesystem::remove_all(root);
}

// A human outfit is dressed as the game dresses it: a body when the category has one, a top and
// bottom when it has both. A part set that can't be found is replaced by the catalog's default part
// (flags 4), a missing list takes the bare skin outfit's, and a top and bottom are worn only together.
// A list whose parts all leave out the outfit's category is also replaced by the default part.
void outfitsFallBackToDefaultParts() {
    using namespace ts2::scene;
    namespace ps = ts2::propset;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, k3idr = 0xAC506764, kGroup = 0x2C17B74A;
    std::vector<testres::Resource> models, skins;
    // Part `instance` with model `model`: its property set and reference list.
    const auto part = [&](std::uint32_t instance, const std::string& model, std::uint32_t parts, std::uint32_t category, std::uint32_t flags) {
        for (auto& r : testres::squareModel(model)) {
            models.push_back(std::move(r));
        }
        const std::vector<ps::Property> props{{ps::kUintType, "age", 4, {}, {}},           {ps::kUintType, "gender", 2, {}, {}},
                                              {ps::kUintType, "species", 1, {}, {}},       {ps::kUintType, "outfit", parts, {}, {}},
                                              {ps::kUintType, "category", category, {}, {}}, {ps::kUintType, "flags", flags, {}, {}},
                                              {ps::kUintType, "resourcekeyidx", 0, {}, {}}, {ps::kUintType, "numoverrides", 0, {}, {}}};
        skins.push_back({{kGzps, kGroup, instance, 0}, ps::writeBinary(props)});
        const auto cres = testres::keyOf(0xE519C933, model + "_cres");
        std::vector<std::uint8_t> refs;
        for (const std::uint32_t w : {0xDEADBEEFu, 2u, 1u, cres.type, cres.group, cres.instance, cres.instanceHigh}) {
            for (int b = 0; b < 4; ++b) {
                refs.push_back(static_cast<std::uint8_t>(w >> (8 * b)));
            }
        }
        skins.push_back({{k3idr, kGroup, instance, 0}, refs});
        return sg::Link{kGzps, kGroup, instance, 0};
    };
    constexpr std::uint32_t kPajamas = 0x10, kSkin = 0x80;
    const sg::Link hair = part(1, "hair", kHairPart, kPajamas, 0);
    const sg::Link top = part(2, "top", kTopPart, kPajamas, 0);
    const sg::Link body = part(3, "defaultbody", kBodyPart, kPajamas, 4);
    const sg::Link bareBottom = part(4, "barebottom", kBottomPart, kSkin, 0);
    const sg::Link everydayBody = part(5, "everydaybody", kBodyPart, 1, 0);
    const sg::Link deleted{kGzps, kGroup, 99, 0};
    const auto root = testres::gameFolder("neots2-default-parts-test", models);
    testres::writeFile(root / "base" / "TSData" / "Res" / "Catalog" / "Skins" / "Skins.package", testres::package(skins));
    {
        Assets assets(root);
        const auto dressed = [&](const std::map<std::uint32_t, std::vector<sg::Link>>& lists) {
            AgeData data;
            data.properties = {{"age", "4"}, {"gender", "2"}, {"species", "1"}, {"activecat", "16"}};
            data.lists = lists;
            data.lists[kPajamas << 16 | kHairPart] = {hair};
            std::vector<sg::Link> worn;
            for (const auto& p : simLook(assets, data, kPajamas).parts) {
                worn.push_back(p.modelKey.value_or(sg::Link{}));
            }
            return worn;
        };
        const auto modelOf = [](const std::string& model) { return testres::keyOf(0xE519C933, model + "_cres"); };
        const auto sameModels = [&](const std::vector<sg::Link>& worn, const std::vector<std::string>& models) {
            if (worn.size() != models.size()) {
                return false;
            }
            for (std::size_t i = 0; i < worn.size(); ++i) {
                if (worn[i].instance != modelOf(models[i]).instance) {
                    return false;
                }
            }
            return true;
        };
        // A deleted top finds no default top, so neither top nor bottom is worn, and no body either.
        CHECK(sameModels(dressed({{kPajamas << 16 | kTopPart, {deleted}}, {kPajamas << 16 | kBottomPart, {deleted}}}), {"hair"}));
        // A deleted body is replaced by the default body.
        CHECK(sameModels(dressed({{kPajamas << 16 | kBodyPart, {deleted}}}), {"hair", "defaultbody"}));
        // An everyday body on the pajama list isn't put on, so the default body is worn in its place.
        CHECK(sameModels(dressed({{kPajamas << 16 | kBodyPart, {everydayBody}}}), {"hair", "defaultbody"}));
        // A missing bottom list takes the bare skin's bottom, and an empty one wears no bottom.
        CHECK(sameModels(dressed({{kPajamas << 16 | kTopPart, {top}}, {kSkin << 16 | kBottomPart, {bareBottom}}}), {"hair", "top", "barebottom"}));
        CHECK(sameModels(dressed({{kPajamas << 16 | kTopPart, {top}}, {kPajamas << 16 | kBottomPart, {}}, {kSkin << 16 | kBottomPart, {bareBottom}}}),
                         {"hair", "top"}));
    }
    std::filesystem::remove_all(root);
}

void theLanguagesTexturesWin() {
    const auto root = testres::gameFolder("neots2-language-textures", {});
    const auto base = root / "base/TSData/Res", pack = root / "ep7/TSData/Res";
    const auto colour = [](const std::string& name, std::uint8_t red) {
        return testres::Resource{testres::keyOf(testres::kTxtr, name + "_txtr"), testres::texture(name + "_txtr", 1, 1, {red, 0, 0, 255})};
    };
    testres::writeFile(pack / "Objects/objects.package", testres::package({}));
    testres::writeFile(base / "Sims3D/Textures.package", testres::package({colour("sign", 10), colour("label", 10), colour("other", 10)}));
    testres::writeFile(pack / "3D/Objects.package", testres::package({colour("sign", 20)}));
    testres::writeFile(base / "Locale/French/Sims3D/Objects.package", testres::package({colour("sign", 30), colour("label", 30)}));
    testres::writeFile(base / "Locale/French/Sims3D/Deep/unread.package", testres::package({colour("other", 40)}));
    testres::writeFile(base / "Locale/French/3D/unread.package", testres::package({colour("other", 40)}));
    testres::writeFile(base / "Locale/German/Sims3D/unread.package", testres::package({colour("other", 40)}));
    testres::writeFile(pack / "Locale/French/3D/Objects.package", testres::package({colour("label", 50)}));
    testres::writeFile(pack / "Locale/French/3D/broken.package", {'x'});
    const auto reds = [&] {
        ts2::scene::Assets assets(root);
        std::vector<int> out;
        for (const char* name : {"sign", "label", "other"}) {
            const auto image = assets.texture(name);
            out.push_back(image && !image->rgba.empty() ? image->rgba[0] : -1);
        }
        return out;
    };
    const std::uint8_t before = ts2::str::textLanguage();
    ts2::str::setTextLanguage(1);
    const auto english = reds();
    ts2::str::setTextLanguage(3);
    const auto french = reds();
    ts2::str::setTextLanguage(before);
    CHECK((english == std::vector<int>{20, 10, 10}));
    CHECK((french == std::vector<int>{30, 50, 10}));
    std::filesystem::remove_all(root);
}

void theLanguagesFacesAreRead() {
    constexpr std::uint32_t kAgeData = 0xAC598EAC;
    const auto root = testres::gameFolder("neots2-language-faces", {});
    const auto res = root / "base/TSData/Res";
    const auto face = [](std::uint32_t group, int age) {
        const std::string xml = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cGZPropertySetString>\n"
                                "  <AnyUint32 key=\"age\" type=\"0xeb61e4f7\">" + std::to_string(age) + "</AnyUint32>\n</cGZPropertySetString>\n";
        return testres::Resource{{kAgeData, group, 1, 0}, std::vector<std::uint8_t>(xml.begin(), xml.end())};
    };
    testres::writeFile(res / "Catalog/Bins/globalcatbin.bundle.package", testres::package({face(0x7F000001, 4), face(0x7F000002, 4)}));
    testres::writeFile(res / "Locale/Japanese/Bins/Japanese Bin.bundle.package", testres::package({face(0x7F000002, 8), face(0x7F000003, 8)}));
    const auto ages = [&] {
        std::map<std::uint32_t, std::uint32_t> out;
        const auto bins = ts2::scene::readCatalogBins(ts2::scene::catalogBinPackages(ts2::content::findProducts(root)));
        for (const auto& t : bins.templates) {
            CHECK(out.emplace(t.ageData.group, t.age).second);
        }
        return out;
    };
    const std::uint8_t before = ts2::str::textLanguage();
    ts2::str::setTextLanguage(1);
    const auto english = ages();
    ts2::str::setTextLanguage(ts2::paths::languageNamed("Japanese"));
    const auto japanese = ages();
    ts2::str::setTextLanguage(before);
    CHECK((english == std::map<std::uint32_t, std::uint32_t>{{0x7F000001, 4}, {0x7F000002, 4}}));
    CHECK((japanese == std::map<std::uint32_t, std::uint32_t>{{0x7F000001, 4}, {0x7F000002, 8}, {0x7F000003, 8}}));
    std::filesystem::remove_all(root);
}

void aMissingTextureIsLoggedOnce() {
    const auto named = [](const std::string& name, const char* texture, const char* enabled) {
        return testres::Resource{testres::keyOf(testres::kTxmt, name + "_txmt"),
                                 testres::material(name + "_txmt", "StandardMaterial",
                                                   {{"stdMatBaseTextureName", texture}, {"stdMatBaseTextureEnabled", enabled}})};
    };
    const auto root = testres::gameFolder("neots2-missing-texture", {named("first", "neots2-lost", "true"), named("second", "neots2-Lost", "true"),
                                                                     named("off", "neots2-unused", "false"), named("bare", "", "true")});
    const auto logged = [](const std::string& text) {
        const auto lines = ts2::diag::recentLines();
        return std::count_if(lines.begin(), lines.end(), [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto unnamed = logged("texture  of material");
        for (const char* name : {"first", "second", "off", "bare"}) {
            CHECK(builder.material(name) >= 0);
        }
        CHECK(logged("texture neots2-lost of material first is missing") == 1);
        CHECK(logged("material second") == 0 && logged("neots2-unused") == 0 && logged("texture  of material") == unnamed);
    }
    std::filesystem::remove_all(root);
}

void aNewbornsFaceNeedsNotEveryParentMesh() {
    using namespace ts2::scene;
    namespace ps = ts2::propset;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, kNeutral = 0x6C93B566, k3idr = 0xAC506764, kFaceInfo = 0x46414345, kGroup = 0x2C17B74A;
    const std::vector<float> plain{0, 0, 0, 1, 0, 0, 0, 1, 0}, custom{0, 0, 5, 1, 0, 5, 0, 1, 5};
    std::vector<testres::Resource> models, skins;
    const auto face = [&](const std::string& name, const std::vector<float>& positions) {
        for (const std::string& level : {std::string(), std::string("LOD15")}) {
            const std::string stem = name + level + "_untagged";
            models.push_back({testres::keyOf(testres::kGmdc, stem + "_gmdc"), testres::mesh(stem + "_gmdc", "face", positions, {0, 0, 1, 0, 0, 1}, {0, 1, 2})});
            models.push_back({testres::keyOf(testres::kGmnd, stem + "_gmnd"), testres::geometryNode(stem + "_gmdc")});
            models.push_back({testres::keyOf(testres::kShpe, stem + "_shpe"), testres::shape(stem + "_shpe", stem + "_gmnd", "face", "skin")});
        }
    };
    face("plain", plain);
    face("custom", custom);
    const auto record = [&](std::uint32_t type, std::uint32_t instance, const std::string& model, const std::string& tone, std::uint32_t flags) {
        std::vector<ps::Property> props{{ps::kUintType, "age", 0x3F, {}, {}},    {ps::kUintType, "gender", 3, {}, {}},
                                        {ps::kUintType, "species", 1, {}, {}},   {ps::kUintType, "outfit", 2, {}, {}},
                                        {ps::kUintType, "category", 0x80, {}, {}}, {ps::kUintType, "flags", flags, {}, {}},
                                        {ps::kUintType, "shapekeyidx", 0, {}, {}}};
        if (!tone.empty()) {
            props.push_back({ps::kStringType, "skintone", 0, tone, {}});
        }
        skins.push_back({{type, kGroup, instance, 0}, ps::writeBinary(props)});
        const std::vector<sg::Link> refs{testres::keyOf(testres::kShpe, model + "_untagged_shpe")};
        skins.push_back({{k3idr, kGroup, instance, 0}, ts2::reflist::write(refs)});
    };
    const auto tone = [](char digit) { return std::string("0000000") + digit + "-0000-0000-0000-000000000000"; };
    record(kGzps, 1, "custom", tone('9'), 0);
    record(kGzps, 2, "plain", tone('2'), 8);
    record(kGzps, 3, "plain", tone('4'), 8);
    record(kNeutral, 4, "plain", "", 0);
    skins.push_back({{kFaceInfo, kGroup, 1, 0}, std::vector<std::uint8_t>(12, 0)});
    const auto root = testres::gameFolder("neots2-newborn-face-test", models);
    testres::writeFile(root / "base" / "TSData" / "Res" / "Catalog" / "Skins" / "Skins.package", testres::package(skins));
    {
        Assets assets(root);
        const auto partFor = [&](char digit) {
            const auto part = baseFacePart(assets, 8, 2, tone(digit));
            return part ? part->instance : 0u;
        };
        CHECK(partFor('9') == 1 && partFor('4') == 2 && partFor('7') == 2);

        const auto made = madeFaceShape(assets, {}, "", tone('9'));
        CHECK(made && made->meshes.size() == 24);
        if (made) {
            auto lacking = *made;
            std::erase_if(lacking.meshes, [](const auto& m) { return m.age == 5; });
            const auto shape = newbornFaceShape(assets, *made, lacking, {}, tone('9'));
            CHECK(shape && shape->meshes.size() == 24 && shape->find(5, 0, 0) != nullptr && shape->find(5, 0, 0)->points.size() == 3);
            const auto vertices = newbornFaceVertices(assets, *made, lacking, {}, tone('9'), 5, 0, false);
            CHECK(vertices && vertices->positions == plain);
            auto turned = *made;
            for (auto& m : turned.meshes) {
                m.points[1].offset = {0.5f, 0, 0};
                std::swap(m.points[0], m.points[1]);
            }
            const auto shaped = shapedFaceVertices(assets, turned, tone('9'), 3, 0, false);
            CHECK(shaped && shaped->positions == std::vector<float>({0, 0, 0, 1.5f, 0, 0, 0, 1, 0}));
            const auto far = farFaceMesh(assets, tone('9'), 3, 0, shapedFaceVertices(assets, turned, tone('9'), 3, 0, true));
            CHECK(far && sg::vertexFloats(*far, far->links[0], sg::kPositions) == std::vector<float>({0, 0, 0, 1.5f, 0, 0, 0, 1, 0}));
            const auto bare = farFaceMesh(assets, tone('9'), 3, 0, std::nullopt);
            CHECK(bare && sg::vertexFloats(*bare, bare->links[0], sg::kPositions) == plain);
            CHECK(!newbornFaceEdit(assets, nullptr, "baby", *made, turned, {{"mouth", false}}).coarse);
            const auto baby = newbornFaceEdit(assets, nullptr, "baby", *made, turned, {{"mouth", false}}, 2, tone('9')).coarse();
            CHECK(baby && sg::vertexFloats(*baby, baby->links[0], sg::kPositions) == plain);
            for (auto& m : turned.meshes) m.points.pop_back();
            const auto shorter = shapedFaceVertices(assets, turned, tone('9'), 3, 0, false);
            CHECK(shorter && shorter->positions == std::vector<float>({0, 0, 0, 1.5f, 0, 0, 0, 1, 0}));
        }
    }
    std::filesystem::remove_all(root);
}

void aPartsMaterialIsFoundInItsRecordsGroup() {
    using namespace ts2::scene;
    constexpr std::uint32_t kTxmt = 0x49596978, kCustom = 0x1C050000;
    const auto named = [](const char* written, std::uint32_t group) { return overrideName(written, {kTxmt, group, 1, 2}); };
    CHECK(named("hat_TXMT", sg::kScenegraphGroup) == "hat");
    CHECK(named("hat_txmt", 0) == "hat");
    CHECK(named("hat_txmt", kCustom) == "#0x1c050000!hat");
    CHECK(named("#0x5f000001!hat_txmt", kCustom) == "#0x1c050000!hat");
    CHECK(named("#0x5f000001!hat_txmt", sg::kScenegraphGroup) == "hat");
    CHECK(named("##0x5f000001!hat_txmt", kCustom) == "##0x5f000001!hat");
    CHECK(named("#0x7f000001!face_txmt", 0xFFFFFFFF) == "#0x7f000001!face");
    CHECK(named("", kCustom) == "#0x1c050000!");

    auto key = testres::keyOf(kTxmt, "hat_txmt");
    key.group = kCustom;
    const auto root = testres::gameFolder("neots2-part-material-group-test", {{key, testres::material("hat_txmt", "StandardMaterial", {})}});
    {
        Assets assets(root);
        CHECK(!assets.byName(kTxmt, "hat_txmt"));
        CHECK(assets.byName(kTxmt, overrideName("hat_txmt", key) + "_txmt").has_value());
    }
    std::filesystem::remove_all(root);
}

// In its work outfit a Sim with no face there keeps its everyday face, not the one the bare skin
// outfit has, and in any other outfit it takes the bare skin outfit's.
void aWorkOutfitKeepsTheSimsOwnFace() {
    using namespace ts2::scene;
    namespace ps = ts2::propset;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, k3idr = 0xAC506764, kGroup = 0x2C17B74A, kFormal = 0x20, kSkin = 0x80;
    std::vector<testres::Resource> models, skins;
    const auto face = [&](std::uint32_t instance, const std::string& model) {
        for (auto& r : testres::squareModel(model)) {
            models.push_back(std::move(r));
        }
        const std::vector<ps::Property> props{{ps::kUintType, "age", 4, {}, {}},      {ps::kUintType, "gender", 2, {}, {}},
                                              {ps::kUintType, "species", 1, {}, {}},  {ps::kUintType, "outfit", kFacePart, {}, {}},
                                              {ps::kUintType, "category", 0xFFFF, {}, {}}, {ps::kUintType, "flags", 0, {}, {}},
                                              {ps::kUintType, "resourcekeyidx", 0, {}, {}}, {ps::kUintType, "numoverrides", 0, {}, {}}};
        skins.push_back({{kGzps, kGroup, instance, 0}, ps::writeBinary(props)});
        const auto cres = testres::keyOf(0xE519C933, model + "_cres");
        const std::vector<sg::Link> refs{{cres.type, cres.group, cres.instance, cres.instanceHigh}};
        skins.push_back({{k3idr, kGroup, instance, 0}, ts2::reflist::write(refs)});
        return sg::Link{kGzps, kGroup, instance, 0};
    };
    const sg::Link own = face(1, "ownface"), plain = face(2, "plainface");
    const auto root = testres::gameFolder("neots2-work-face-test", models);
    testres::writeFile(root / "base" / "TSData" / "Res" / "Catalog" / "Skins" / "Skins.package", testres::package(skins));
    {
        Assets assets(root);
        const auto faceIn = [&](std::uint32_t category) {
            AgeData data;
            data.properties = {{"age", "4"}, {"gender", "2"}, {"species", "1"}};
            data.lists = {{1u << 16 | kFacePart, {own}}, {kSkin << 16 | kFacePart, {plain}}};
            for (const auto& p : simLook(assets, data, category).parts) {
                if (p.modelKey) {
                    return p.modelKey->instance;
                }
            }
            return 0u;
        };
        CHECK(faceIn(kWorkOutfit) == testres::keyOf(0xE519C933, "ownface_cres").instance);
        CHECK(faceIn(kFormal) == testres::keyOf(0xE519C933, "plainface_cres").instance);
    }
    std::filesystem::remove_all(root);
}

void petOverlaysComeInTheCoatsColour() {
    namespace ps = ts2::propset;
    namespace pet = ts2::scene::pet;
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kTextureOverlay = 0x2C1FD8A1, k3idr = 0xAC506764, kGroup = 0x2C17B74A;
    const auto number = [](const char* name, std::uint32_t value) { return ps::Property{ps::kUintType, name, value, {}, {}}; };
    const auto text = [](const char* name, const std::string& value) { return ps::Property{ps::kStringType, name, 0, value, {}}; };
    auto models = testres::squareModel("puff");
    models.push_back({testres::keyOf(testres::kTxmt, "dyed_txmt"), testres::material("dyed_txmt", "StandardMaterial", {})});
    std::vector<testres::Resource> skins;
    const auto coat = [&](std::uint32_t instance, const std::string& family, std::uint32_t colour) {
        skins.push_back({{kTextureOverlay, kGroup, instance, 0},
                         ps::writeBinary({number("species", 2), text("family", family), number("coatcolor", colour)})});
    };
    const auto puff = [&](std::uint32_t instance, const std::string& family, std::optional<std::uint32_t> colour, std::uint32_t subtype) {
        std::vector<ps::Property> props{number("age", 24),        number("gender", 3),      number("species", 2),      number("parts", 8),
                                        number("subtype", subtype), text("family", family), number("shapekeyidx", 0), number("numoverrides", 1),
                                        number("override0resourcekeyidx", 1), text("override0subset", "square")};
        if (colour) {
            props.push_back(number("coatcolor", *colour));
        }
        auto dyed = testres::keyOf(testres::kTxmt, "dyed_txmt");
        dyed.group = 0x5F000000;
        const std::vector<sg::Link> refs{testres::keyOf(testres::kShpe, "puff_shpe"), dyed};
        skins.push_back({{kMeshOverlay, kGroup, instance, 0}, ps::writeBinary(props)});
        skins.push_back({{k3idr, kGroup, instance, 0}, ts2::reflist::write(refs)});
    };
    coat(1, "red", 5);
    coat(2, "own", 77);
    puff(10, "coloured", 9, 0);
    puff(11, "coloured", 3, 0);
    puff(12, "coloured", 5, 0);
    puff(13, "mixed", std::nullopt, 5);
    puff(14, "mixed", 5, 5);
    const auto root = testres::gameFolder("neots2-pet-overlay-test", models);
    testres::writeFile(root / "base" / "TSData" / "Res" / "Catalog" / "Skins" / "Skins.package", testres::package(skins));
    {
        ts2::scene::Assets assets(root);
        const auto worn = [&](const std::string& family, const std::string& coatFamily) {
            const auto found = pet::loadOverlays(assets, {{"numpbd", "1"}, {"pbd0", family}, {"coattex0", coatFamily}}, {8, 1, 2});
            return found.size() == 1 ? found[0].record.instance : 0u;
        };
        CHECK(worn("coloured", "red") == 12 && worn("coloured", "own") == 11 && worn("coloured", "") == 11);
        CHECK(worn("mixed", "red") == 14 && worn("mixed", "own") == 13 && worn("mixed", "") == 13);
        const auto found = pet::loadOverlays(assets, {{"numpbd", "1"}, {"pbd0", "coloured"}, {"numpacc", "1"}, {"pacc0", "mixed"}}, {8, 1, 2});
        CHECK(found.size() == 2);
        if (found.size() == 2) {
            CHECK(found[0].takesNormals && !found[1].takesNormals && found[0].mask.empty());
            CHECK(!found[0].mesh.empty() && found[0].mesh[0].material == "dyed");
        }
        auto dyed = testres::keyOf(testres::kTxmt, "dyed_txmt");
        dyed.group = 0x5F000000;
        CHECK(!ts2::scene::overrideMaterial(assets, {0xEBCF3E27, kGroup, 10, 0}, dyed).has_value());
        CHECK(ts2::scene::overrideMaterial(assets, {kMeshOverlay, kGroup, 10, 0}, dyed).has_value());
        CHECK(dyed.group == sg::kScenegraphGroup);
        std::string problem;
        CHECK(ts2::scene::meshOverlayCatalog(assets, {kMeshOverlay, kGroup, 10, 0}, problem).has_value());
    }
    std::filesystem::remove_all(root);
}

// A business outfit is made from the outfit the Sim wears now: its clothes, the everyday hair, the
// hair colour and whom it suits. Put on, it gives that hair in the wearer's lists.
void businessOutfitsAreMadeAndPutOn() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const std::string tone = "00000002-0000-0000-0000-000000000000";
    AgeData sim;
    sim.properties = {{"age", "8"}, {"gender", "1"}, {"species", "1"}, {"haircolor", tone}, {"stretch", "1"}};
    sim.lists = {{0x10001, {key(1)}}, {0x10002, {key(2)}}, {0x10008, {key(3)}}, {0x4000004, {key(4)}}, {0x4000010, {key(5)}}};

    // From the everyday outfit its face goes along, and the work outfit's top and bottom go.
    AgeData planned = businessOutfitStart(sim, 1, nullptr);
    CHECK(planned.lists.at(0x4000002) == sim.lists.at(0x10002) && planned.lists.at(0x4000008) == sim.lists.at(0x10008));
    CHECK(!planned.lists.contains(0x4000004) && !planned.lists.contains(0x4000010));
    // A Sim in its work outfit starts from the hair and clothes of the business outfit it has.
    AgeData uniform;
    uniform.lists = {{0x4000001, {key(6)}}, {0x4000008, {key(7)}}};
    const AgeData worn = businessOutfitStart(sim, kWorkOutfit, &uniform);
    CHECK(worn.lists.at(0x4000001).front() == key(6) && worn.lists.at(0x4000008).front() == key(7));
    CHECK(!worn.lists.contains(0x4000004));
    CHECK(businessOutfitStart(sim, kWorkOutfit, nullptr).lists == sim.lists);

    planned.lists[0x4000001] = {key(8)};
    const auto outfit = businessOutfit(planned);
    CHECK(outfit.made && outfit.properties.at("validparts") == "934" && outfit.properties.at("activecat") == "1024");
    CHECK(outfit.properties.at("listcnt") == "2" && outfit.properties.at("lk0") == "67108865" && outfit.properties.at("lk1") == "67108872");
    CHECK(outfit.references.size() == 3 && outfit.references[1] == key(1) && outfit.references[2] == key(3));  // the everyday hair
    CHECK(businessOutfitSuits(outfit, 8, 1, 1) && !businessOutfitSuits(outfit, 8, 2, 1) && !businessOutfitSuits(outfit, 4, 1, 1));
    CHECK(businessOutfitSuits({}, 4, 2, 1));

    // Its hair goes on in the wearer's own work outfit only, as the outfit has it for no other.
    OutfitCatalog catalog;
    AgeData wearer;
    wearer.properties = {{"age", "8"}, {"gender", "1"}, {"species", "1"}, {"haircolor", "00000001-0000-0000-0000-000000000000"}};
    wearer.lists = {{0x10001, {key(20)}}, {0x10002, {key(21)}}};
    AgeData made;
    made.properties = outfit.properties;
    made.lists = {{0x4000001, {key(1)}}, {0x4000008, {key(3)}}};
    CHECK(putOn(wearer, made, catalog).empty());
    CHECK(wearer.properties.at("haircolor") == tone && wearer.lists.at(0x4000008).front() == key(3));
    CHECK(wearer.lists.at(0x4000001).front() == key(1) && wearer.lists.at(0x10001).front() == key(20));
    CHECK(wearer.lists.at(0x10002).front() == key(21) && !wearer.lists.contains(0x4000002));
}

// The default skin is the first skin part the catalog lists in tone 2 (medium) for the Sim's age, a
// young adult's asked as an adult's, among full bodies, then bottoms, then tops.
void theDefaultSkinIsTheFirstMediumSkinPart() {
    using namespace ts2::scene;
    const auto part = [](std::uint32_t instance, std::uint32_t parts, std::uint32_t age, const char* tone) {
        CatalogPart p;
        p.key = {0xEBCF3E27, 0x2C17B74A, instance, 0};
        p.age = age;
        p.gender = 1;
        p.parts = parts;
        p.category = 0x80;
        p.skinTone = catalogGuid(tone);
        p.hairTone = catalogGuid("");
        return p;
    };
    const char* medium = "00000002-0000-0000-0000-000000000000";
    OutfitCatalog catalog;
    catalog.parts = {part(1, kTopPart, kAdultAge, medium), part(2, kBottomPart, kAdultAge, "00000003-0000-0000-0000-000000000000"),
                     part(3, kBottomPart, kAdultAge, medium), part(4, kBodyPart, kTeenAge, medium)};
    const auto* adult = defaultSkinPart(catalog, kYoungAdultAge, 1, 1);
    CHECK(adult && adult->key.instance == 3);
    const auto* teen = defaultSkinPart(catalog, kTeenAge, 1, 1);
    CHECK(teen && teen->key.instance == 4);
    CHECK(!defaultSkinPart(catalog, kElderAge, 1, 1) && !defaultSkinPart(catalog, kAdultAge, 2, 1));
    catalog.parts.push_back(part(5, kHairPart, kAdultAge, medium));
    const auto* head = defaultSkinPart(catalog, kYoungAdultAge, 1, 1, {kHairPart});
    CHECK(head && head->key.instance == 5);
}

// A Sim wears the last of its outfit list's hairs, tops, bottoms and bodies, and every face and
// accessory.
void simsWearTheLastHairTopBottomAndBody() {
    using namespace ts2::scene;
    CHECK(wearsLastEntryOnly(kHairPart, 1) && wearsLastEntryOnly(kTopPart, 1) && wearsLastEntryOnly(kBodyPart, 1) &&
          wearsLastEntryOnly(kBottomPart, 1));
    CHECK(!wearsLastEntryOnly(kBodyPart, 2) && !wearsLastEntryOnly(kFacePart, 1) && !wearsLastEntryOnly(0x20, 1));
}

// The skin catalog lists parts per part bit in key order and keeps only those that match.
void catalogQueriesMatchAsTheGames() {
    using namespace ts2::scene;
    const auto part = [](std::uint32_t instance, std::uint32_t high, std::uint32_t parts, std::uint32_t category, const char* skin) {
        CatalogPart p;
        p.key = {0xEBCF3E27, 0x2C17B74A, instance, high};
        p.age = 0x08;
        p.gender = 1;
        p.parts = parts;
        p.category = category;
        p.skinTone = catalogGuid(skin);
        p.hairTone = catalogGuid("");
        return p;
    };
    OutfitCatalog catalog;
    // Sorted as the game sorts keys: the high instance before the instance.
    catalog.parts = {part(2, 0, 4, 0, ""), part(9, 0, 4 | 8, 1, "00000002-0000-0000-0000-000000000000"),
                     part(1, 1, 4, 8, ""), part(3, 1, 8, 0, "{00000003-0000-0000-0000-000000000000}")};
    const auto keys = [](const std::vector<const CatalogPart*>& found) {
        std::vector<std::uint32_t> out;
        for (const auto* p : found) {
            out.push_back(p->key.instance);
        }
        return out;
    };
    PartQuery q;
    q.age = 0x08;
    q.gender = 1;
    q.species = 1;
    q.part = 4;
    CHECK((keys(findParts(catalog, q)) == std::vector<std::uint32_t>{2, 9, 1}));
    q.category = 1;
    CHECK((keys(findParts(catalog, q)) == std::vector<std::uint32_t>{2, 9}));
    q.part = 4 | 8;
    q.category = 0;
    q.skinTone = "00000003-0000-0000-0000-000000000000";
    CHECK((keys(findParts(catalog, q)) == std::vector<std::uint32_t>{2, 1, 3}));
    q.skinTone.reset();
    CHECK((keys(findParts(catalog, q)) == std::vector<std::uint32_t>{2, 9, 1, 9, 3}));
    q.gender = 2;
    CHECK(findParts(catalog, q).empty());
}

// The appearance editor's OK gives each outfit with a hair its version of the hair picked: the hair
// itself when made for that outfit, else one of its family, else the first shown hair of the Sim's
// colour made for that outfit, as the game gave a teen's maternity and try-on outfits.
void outfitsWearTheirVersionOfAPickedHair() {
    using namespace ts2::scene;
    const std::string brown = "00000002-0000-0000-0000-000000000000", custom = "6baf064a-85ad-4e37-8d81-a987e9f8da46";
    const auto hair = [](std::uint32_t instance, std::uint32_t category, std::uint32_t flags, const std::string& tone, const char* family) {
        CatalogPart p;
        p.key = {0xEBCF3E27, 0x2C17B74A, instance, 0};
        p.age = 4;
        p.gender = 2;
        p.parts = 1;
        p.category = category;
        p.flags = flags;
        p.hairTone = catalogGuid(tone);
        p.family = catalogGuid(family);
        return p;
    };
    OutfitCatalog catalog;
    catalog.parts = {hair(1, 0x100, 9, brown, "f2"),       // hidden
                     hair(2, 0x100, 0, brown, "f2"),       // first shown with maternity
                     hair(3, 0x020, 0, brown, "f1"),       // the picked hair's formal version
                     hair(4, 0x100, 0, brown, "f3"),
                     hair(5, 0x001, 0, brown, "f1"),       // the picked hair, everyday only
                     hair(6, 0x001, 0, custom, "f4")};     // a hair of a colour the game doesn't ship
    AgeData data;
    data.properties = {{"age", "4"}, {"gender", "2"}, {"haircolor", brown}};
    const ts2::scenegraph::Link picked = catalog.parts[4].key;
    const auto pick = [&](const ts2::scenegraph::Link& h, std::uint32_t category) {
        const auto got = outfitHair(catalog, data, h, category, brown, true);
        return got ? got->instance : 0u;
    };
    CHECK(pick(picked, 0x001) == 5);
    CHECK(pick(picked, 0x020) == 3);
    CHECK(pick(picked, 0x100) == 2);
    CHECK(pick(picked, 0x400) == 0);
    CHECK(pick(catalog.parts[5].key, 0x001) == 6);
    // Without custom colours the custom hair isn't kept, and the first shown brown everyday hair takes its place.
    const auto keptOut = outfitHair(catalog, data, catalog.parts[5].key, 0x001, brown, false);
    CHECK(keptOut && keptOut->instance == 5);
    // A Sim with no hair colour is offered hairs of every colour.
    const auto anyTone = outfitHair(catalog, data, catalog.parts[1].key, 0x020, "00000000-0000-0000-0000-000000000000", false);
    CHECK(anyTone && anyTone->instance == 3);
    // Only outfits that have a hair slot change, and the scalp keeps its own.
    data.lists[(0x001 << 16) | 1] = {catalog.parts[3].key};
    data.lists[(0x100 << 16) | 1] = {catalog.parts[3].key};
    data.lists[(0x080 << 16) | 1] = {catalog.parts[0].key};
    HairSlots slots = hairSlots(data);
    CHECK(slots[0] && slots[7] && slots[8] && !slots[5]);
    for (auto& s : slots) {
        if (s) {
            s = picked;
        }
    }
    wearHairs(data, catalog, slots, brown);
    CHECK(data.lists.at((0x001 << 16) | 1).front().instance == 5);
    CHECK(data.lists.at((0x100 << 16) | 1).front().instance == 2);
    CHECK(data.lists.at((0x080 << 16) | 1).front().instance == 1);
    CHECK(!data.lists.contains((0x020 << 16) | 1));
    // A hair the catalog doesn't hold, such as removed custom content, leaves the outfit's hair alone.
    const ts2::scenegraph::Link removed{0xEBCF3E27, 0x2C17B74A, 99, 0};
    data.lists[(0x200 << 16) | 1] = {removed};
    HairSlots gone{};
    gone[9] = removed;
    wearHairs(data, catalog, gone, brown);
    CHECK(data.lists.at((0x200 << 16) | 1).front().instance == 99);
    CHECK(isStockHairTone(brown) && !isStockHairTone(custom) && !isStockHairTone("00000006-0000-0000-0000-000000000000"));
}

void savedFacesTakeAHairToneTheirAgeHas() {
    using namespace ts2::scene;
    const std::string black = "00000001-0000-0000-0000-000000000000", blond = "00000003-0000-0000-0000-000000000000",
                      grey = "00000005-0000-0000-0000-000000000000", dyed = "00000006-0000-0000-0000-000000000000";
    const auto tone = [](std::uint32_t instance, const std::string& family, const std::string& age, const std::string& flags) {
        const std::map<std::string, std::string> p{{"family", family}, {"age", age}, {"gender", "3"}, {"species", "1"}, {"flags", flags}};
        return catalogPart({0x8C1580B5, 1, instance, 0}, p);
    };
    const std::vector<CatalogPart> tones{tone(1, dyed, "47", "1"), tone(2, blond, "47", "0"), tone(3, black, "47", "0"), tone(4, grey, "16", "0")};
    CHECK(savedFaceHairTone(tones, black, blond, kAdultAge, 1) == black);
    CHECK(savedFaceHairTone(tones, grey, black, kAdultAge, 1) == black);
    CHECK(savedFaceHairTone(tones, grey, grey, kAdultAge, 1) == blond && savedFaceHairTone(tones, dyed, dyed, kTeenAge, 2) == blond);
    CHECK(savedFaceHairTone(tones, black, black, kElderAge, 1) == grey);
    CHECK(savedFaceHairTone({}, dyed, dyed, kAdultAge, 1) == dyed);
}

void downloadedHairColoursColourTheFaceByTheirProxy() {
    using namespace ts2::scene;
    const std::string black = "00000001-0000-0000-0000-000000000000", blond = "00000003-0000-0000-0000-000000000000",
                      grey = "00000005-0000-0000-0000-000000000000", dyed = "00000006-0000-0000-0000-000000000000",
                      download = "6baf064a-85ad-4e37-8d81-a987e9f8da46", noProxy = "7baf064a-85ad-4e37-8d81-a987e9f8da46";
    const auto tone = [](std::uint32_t instance, std::map<std::string, std::string> p) { return catalogPart({0x8C1580B5, 1, instance, 0}, p); };
    OutfitCatalog catalog;
    catalog.hairTones = {tone(1, {{"family", black}}), tone(2, {{"family", blond}}), tone(3, {{"family", download}, {"proxy", blond}}),
                         tone(4, {{"family", noProxy}})};
    const auto& tones = catalog.hairTones;
    CHECK(facialHairTone(tones, black, kAdultAge) == black && facialHairTone(tones, dyed, kTeenAge) == dyed);
    CHECK(facialHairTone(tones, download, kAdultAge) == blond && facialHairTone(tones, download, kBabyAge) == blond);
    CHECK(facialHairTone(tones, noProxy, kAdultAge) == noProxy && facialHairTone(tones, "", kAdultAge).empty());
    CHECK(facialHairTone(tones, download, kElderAge) == grey && facialHairTone(tones, black, kElderAge) == grey);

    CHECK(isCustomHair(tones, download, kAdultAge) && !isCustomHair(tones, noProxy, kAdultAge) && !isCustomHair(tones, blond, kAdultAge));
    CHECK(!isCustomHair(tones, grey, kAdultAge) && !isCustomHair(tones, grey, kElderAge) && isCustomHair(tones, blond, kElderAge));
    CHECK(isCustomHair(tones, dyed, kAdultAge) && isDyedHair(dyed) && !isDyedHair(download));
    CHECK(!isCustomHair(tones, "", kAdultAge) && !isCustomHair(tones, catalogGuid(""), kElderAge));

    const auto brow = [](std::uint32_t instance, const char* family, const std::string& hairTone) {
        return catalogPart({0x2C1FD8A1, 1, instance, 0}, {{"age", "8"}, {"gender", "3"}, {"subtype", "1"}, {"family", family}, {"hairtone", hairTone}});
    };
    catalog.faceOverlays = {brow(1, "aa", black), brow(2, "aa", blond), brow(3, "bb", black), brow(4, "bb", download)};
    const auto worn = [&](const std::string& hairTone) {
        const auto keys = faceOverlayKeys(catalog, {"aa", "bb"}, kAdultAge, 1, 1, {"", hairTone});
        return keys.size() == 2 ? std::pair(keys[0].instance, keys[1].instance) : std::pair(0u, 0u);
    };
    CHECK(worn(black) == std::pair(1u, 3u) && worn(blond) == std::pair(2u, 3u));
    CHECK(worn(download) == std::pair(2u, 4u) && worn(noProxy) == std::pair(1u, 3u));
}

void overlaysSuitTheSkinTone() {
    using namespace ts2::scene;
    const std::string light = "00000001-0000-0000-0000-000000000000", dark = "00000003-0000-0000-0000-000000000000",
                      black = "00000001-0000-0000-0000-000000000000", red = "00000004-0000-0000-0000-000000000000";
    const auto overlay = [](std::uint32_t instance, const char* family, const std::string& skin, const std::string& hair) {
        return catalogPart({0x2C1FD8A1, 1, instance, 0}, {{"age", "8"}, {"gender", "3"}, {"family", family}, {"skintone", skin}, {"hairtone", hair}});
    };
    OutfitCatalog catalog;
    catalog.faceOverlays = {overlay(1, "aa", light, ""), overlay(2, "aa", dark, ""), overlay(3, "bb", light, ""),
                            overlay(4, "cc", light, black), overlay(5, "cc", dark, black), overlay(6, "dd", "", "")};
    const auto worn = [&](const std::string& skin) {
        std::vector<std::uint32_t> found;
        for (const auto& key : faceOverlayKeys(catalog, {"aa", "bb", "cc", "dd"}, kAdultAge, 1, 1, {skin, red})) {
            found.push_back(key.instance);
        }
        return found;
    };
    CHECK((worn(light) == std::vector<std::uint32_t>{1, 3, 4, 6}));
    CHECK((worn(dark) == std::vector<std::uint32_t>{2, 5, 6}));
    CHECK((worn("") == std::vector<std::uint32_t>{1, 3, 4, 6}));

    std::vector<const CatalogPart*> binned;
    for (const auto& part : catalog.faceOverlays) {
        binned.push_back(&part);
    }
    OverlayQuery query;
    query.age = kAdultAge;
    query.gender = 1;
    CHECK(builderOverlays(binned, query).size() == 6);
    query.skinTone = dark;
    const auto offered = builderOverlays(binned, query);
    CHECK(offered.size() == 3 && offered[0]->key.instance == 2 && offered[1]->key.instance == 5 && offered[2]->key.instance == 6);
    query.hairTone = red;
    CHECK(builderOverlays(binned, query).size() == 2);
}

// Old everyday hairs and one-gender faces are worn with outerwear too, as the game reads them.
void oldEverydayHairsAndFacesFitOuterwear() {
    using ts2::scene::partCategories;
    CHECK(partCategories({{"category", "1"}, {"outfit", "1"}}) == 0x1001);
    CHECK(partCategories({{"category", "1"}, {"outfit", "1"}, {"version", "5"}}) == 0x1);
    CHECK(partCategories({{"category", "3"}, {"outfit", "2"}, {"gender", "1"}, {"version", "5"}}) == 0x1003);
    CHECK(partCategories({{"category", "1"}, {"outfit", "2"}, {"gender", "3"}}) == 0x1);
    CHECK(partCategories({{"category", "8"}, {"outfit", "1"}}) == 0x8);
    CHECK(partCategories({{"category", "1"}, {"outfit", "4"}}) == 0x1);
}

void firstVersionPartsKnowNoYoungAdults() {
    using ts2::scene::partAges;
    CHECK(partAges({{"age", "12"}}) == 0x4C);
    CHECK(partAges({{"age", "31"}, {"version", "1"}}) == 0x5F);
    CHECK(partAges({{"age", "98"}, {"version", "1"}}) == 0x22);
    CHECK(partAges({{"age", "72"}}) == 0x08);
    CHECK(partAges({{"age", "72"}, {"version", "2"}}) == 0x48);
    CHECK(partAges({{"age", "12"}, {"version", "6"}}) == 0x0C);
    CHECK(partAges({{"age", "226"}, {"version", "6"}}) == 0x62);
}

// A part's product comes from the newest copy with a "product" field, else the oldest package.
void partProductsComeFromTheirCopies() {
    using ts2::scene::PartCopy;
    using ts2::scene::partProduct;
    CHECK(partProduct({{1, std::nullopt}, {2, 1}}) == 1);
    CHECK(partProduct({{1, std::nullopt}, {2, std::nullopt}}) == 1);
    CHECK(partProduct({{2, std::nullopt}}) == 2);
    CHECK(partProduct({{4, 4}, {15, 1}, {1, std::nullopt}}) == 1);
    CHECK(partProduct({{4, 4}, {1, std::nullopt}}) == 4);
    CHECK(partProduct({}) == 0xFFFF);
}

// The game's sort leaves equal items in its own order, which the catalog bins' order depends on.
void gameSortLeavesTiesAsTheGame() {
    std::vector<std::pair<int, int>> v;
    for (int i = 0; i < 40; ++i) {
        v.emplace_back((i * 7) % 5, i);
    }
    ts2::scene::gameSort(v, [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<int> order;
    for (const auto& item : v) {
        order.push_back(item.second);
    }
    CHECK((order == std::vector<int>{35, 30, 25, 20, 15, 10, 0, 5, 38, 8, 33, 13, 28, 23, 18, 3, 36, 31, 1, 26,
                                     21, 6, 11, 16, 39, 9, 34, 14, 29, 4, 24, 19, 27, 12, 32, 2, 17, 7, 37, 22}));
    std::vector<std::pair<int, int>> same;
    for (int i = 0; i < 40; ++i) {
        same.emplace_back(3, i);
    }
    ts2::scene::gameSort(same, [](const auto& a, const auto& b) { return a.first < b.first; });
    CHECK(same.front().second == 20 && same[19].second == 39 && same[20].second == 0 && same.back().second == 19);
}

// Only parts a clothing bin lists are offered, newest product first, then by bin, then by sort index.
void binnedPartsFollowTheGamesOrder() {
    using namespace ts2::scene;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, kColl = 0x6C4F359D;
    OutfitCatalog catalog;
    for (std::uint32_t i = 1; i <= 6; ++i) {
        CatalogPart p;
        p.key = {kGzps, 1, i, 0};
        p.age = 4;
        p.gender = 2;
        p.parts = 1;
        p.category = 1;
        p.product = i <= 2 ? 1 : 4;
        p.hairTone = catalogGuid(i == 3 ? "00000002-0000-0000-0000-000000000000" : "00000003-0000-0000-0000-000000000000");
        catalog.parts.push_back(p);
    }
    catalog.parts[1].flags = 1;
    CatalogBins bins;
    bins.collections = {{{kColl, 7, 2, 0}, kClothingKind, 0, 50}, {{kColl, 7, 1, 0}, kClothingKind, 0, 47},
                        {{kColl, 7, 3, 0}, kClothingKind, 1, 10}, {{kColl, 7, 4, 0}, collectionKind("genetics"), 0, 1}};
    const sg::Link a{kColl, 7, 1, 0}, b{kColl, 7, 2, 0}, flagged{kColl, 7, 3, 0}, genetics{kColl, 7, 4, 0};
    bins.packages = {{{{kGzps, 1, 1, 0}, b, 5}, {{kGzps, 1, 2, 0}, b, 1}, {{kGzps, 1, 3, 0}, b, 9},
                      {{kGzps, 1, 4, 0}, b, 2}, {{kGzps, 1, 5, 0}, a, 8}, {{kGzps, 1, 6, 0}, flagged, 0},
                      {{kGzps, 1, 6, 0}, genetics, 0}, {{kGzps, 1, 9, 0}, a, 0}}};
    CHECK(collectionKind("clothing") == kClothingKind && collectionKind("specialoutfit") == kSpecialOutfitKind);
    CHECK(collectionKind("nothing") == 0);
    const auto ranked = rankedCollections(bins);
    CHECK(ranked.size() == 12 && ranked.back().key.instance == 2 && ranked[ranked.size() - 2].key.instance == 1);
    const auto keys = [](const std::vector<const CatalogPart*>& parts) {
        std::vector<std::uint32_t> out;
        for (const auto* p : parts) {
            out.push_back(p->key.instance);
        }
        return out;
    };
    const auto binned = binnedParts(bins, catalog, kClothingKind);
    CHECK((keys(binned) == std::vector<std::uint32_t>{5, 4, 3, 2, 1}));
    BuilderQuery q;
    q.age = 4;
    q.gender = 2;
    q.parts = 1;
    q.category = 1;
    q.hairTone = "00000003-0000-0000-0000-000000000000";
    CHECK((keys(builderParts(binned, q)) == std::vector<std::uint32_t>{5, 4, 1}));
    q.leftOutFlags = 0;
    q.hairTone.reset();
    CHECK((keys(builderParts(binned, q)) == std::vector<std::uint32_t>{5, 4, 3, 2, 1}));
}

void listsLeaveCustomContentOutWhenItIsOff() {
    using namespace ts2::scene;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, kXtol = 0x2C1FD8A1;
    const std::string maker = "12345678-0000-0000-0000-000000000000";
    const auto part = [&](std::uint32_t type, std::uint32_t instance, const std::string& creator) {
        return catalogPart({type, 1, instance, 0}, {{"age", "8"}, {"gender", "3"}, {"species", "1"}, {"outfit", "8"}, {"parts", "8"}, {"category", "1"}, {"product", "1"}, {"creator", creator}});
    };
    OutfitCatalog catalog;
    catalog.parts = {part(kGzps, 1, ""), part(kGzps, 2, maker)};
    catalog.faceOverlays = {part(kXtol, 3, ""), part(kXtol, 4, maker)};
    const std::vector<const CatalogPart*> clothes{&catalog.parts[0], &catalog.parts[1]}, overlays{&catalog.faceOverlays[0], &catalog.faceOverlays[1]};
    BuilderQuery clothing;
    clothing.age = 8;
    clothing.gender = 3;
    clothing.parts = 8;
    clothing.category = 1;
    OverlayQuery makeup;
    makeup.age = 8;
    makeup.gender = 3;
    const std::vector<sg::Link> wardrobe{catalog.parts[0].key, catalog.parts[1].key};
    for (const bool allowed : {true, false}) {
        ts2::content::allowCustomContent(allowed);
        const std::size_t shown = allowed ? 2 : 1;
        const auto found = builderParts(clothes, clothing);
        const auto faces = builderOverlays(overlays, makeup);
        CHECK(found.size() == shown && found[0] == clothes[0]);
        CHECK(faces.size() == shown && faces[0] == overlays[0]);
        CHECK(wardrobeOutfitCount(catalog, wardrobe, 8, 1, 1) == shown);
    }
    ts2::content::allowCustomContent(true);
}

// A special outfit collection gives the parts and face overlays filed under it that fit the Sim: age,
// gender and species share a bit, parts share a bit with the allowed parts, and a named skin tone is
// the Sim's. Hidden parts count, and any other kind of collection gives nothing.
void specialOutfitCollectionsFitTheSim() {
    using namespace ts2::scene;
    constexpr std::uint32_t kXtol = 0x2C1FD8A1, kGzps = 0xEBCF3E27, kColl = 0x6C4F359D;
    const std::string tone1 = "00000001-0000-0000-0000-000000000000", tone2 = "00000002-0000-0000-0000-000000000000";
    OutfitCatalog catalog;
    catalog.parts = {catalogPart({kGzps, 1, 1, 0}, {{"age", "8"}, {"gender", "3"}, {"parts", "1"}, {"flags", "1"}}),
                     catalogPart({kGzps, 1, 2, 0}, {{"age", "4"}, {"gender", "3"}, {"parts", "1"}}),
                     catalogPart({kGzps, 1, 3, 0}, {{"age", "8"}, {"gender", "3"}, {"parts", "4"}}),
                     catalogPart({kGzps, 1, 4, 0}, {{"age", "8"}, {"gender", "3"}, {"species", "2"}})};
    catalog.faceOverlays = {catalogPart({kXtol, 1, 5, 0}, {{"age", "8"}, {"gender", "3"}, {"skintone", tone1}}),
                            catalogPart({kXtol, 1, 6, 0}, {{"age", "8"}, {"gender", "3"}, {"skintone", tone2}})};
    CatalogBins bins;
    bins.collections = {{{kColl, 7, 1, 0}, kSpecialOutfitKind, 0, 1}, {{kColl, 7, 2, 0}, kClothingKind, 0, 1}};
    const sg::Link special{kColl, 7, 1, 0}, clothing{kColl, 7, 2, 0};
    bins.packages = {{{{kGzps, 1, 1, 0}, special, 0}, {{kGzps, 1, 2, 0}, special, 1}, {{kGzps, 1, 3, 0}, special, 2},
                      {{kGzps, 1, 4, 0}, special, 3}, {{kXtol, 1, 5, 0}, special, 4}, {{kXtol, 1, 6, 0}, special, 5},
                      {{kGzps, 1, 1, 0}, special, 6}, {{kGzps, 1, 1, 0}, clothing, 0}}};
    SpecialOutfitSim sim;
    sim.age = 8;
    sim.gender = 2;
    sim.allowedParts = 1;
    sim.skinTone = tone1;
    std::vector<std::uint32_t> keys;
    for (const auto* p : specialOutfitParts(bins, catalog, special, sim)) {
        keys.push_back(p->key.instance);
    }
    CHECK((keys == std::vector<std::uint32_t>{1, 5}));
    CHECK(specialOutfitParts(bins, catalog, clothing, sim).empty());
}

void vampirePartsFitTheSim() {
    using namespace ts2::scene;
    constexpr std::uint32_t kGzps = 0xEBCF3E27;
    const std::string family(kVampireFamily);
    const auto part = [&](std::uint32_t id, const char* age, const char* parts, const char* category, const std::string& of) {
        return catalogPart({kGzps, 1, id, 0}, {{"age", age}, {"gender", "3"}, {"parts", parts}, {"category", category}, {"family", of}});
    };
    OutfitCatalog catalog;
    catalog.parts = {part(1, "8", "1", "2304", family), part(2, "8", "8", "2048", family), part(3, "8", "8", "2048", family),
                     part(4, "4", "8", "2048", family), part(5, "8", "8", "2048", "13ae91e7")};
    SpecialOutfitSim sim;
    sim.age = 8;
    sim.gender = 1;
    const auto found = creatureParts(catalog, kVampireFamily, sim);
    CHECK(found.size() == 2 && found[0]->key.instance == 2 && found[1]->key.instance == 1);
    sim.age = 16;
    CHECK(creatureParts(catalog, kVampireFamily, sim).empty());
}

// An adult man's bare lower half goes with his top's fitness, which the game's own catalog gets wrong
// for the heavy ones.
void bareBottomsFollowTheFitness() {
    using namespace ts2::scene;
    const sg::Link normal{0xEBCF3E27, 0x2C17B74A, 0x6C1EFA41, 0}, fit{0xEBCF3E27, 0x2C17B74A, 0xAC1EFA39, 0}, heavy{0xEBCF3E27, 0x2C17B74A, 0x6C1EFA3D, 0};
    CHECK(matchingBareBottom(heavy, 1).instance == fit.instance && matchingBareBottom(normal, 2).instance == heavy.instance);
    CHECK(matchingBareBottom(fit, 1).instance == fit.instance && matchingBareBottom(fit, 7).instance == fit.instance);
    const sg::Link other{0xEBCF3E27, 0x2C17B74A, 0x2C1EF8AA, 0}, custom{0xEBCF3E27, 1, 0x6C1EFA3D, 0};
    CHECK(matchingBareBottom(other, 2).instance == other.instance && matchingBareBottom(custom, 1).instance == custom.instance);
    CHECK(catalogPart(heavy, {{"fitness", "1"}}).fitness == 2 && catalogPart(fit, {{"fitness", "1"}}).fitness == 1);
}

std::vector<std::uint32_t> itemIds(const ts2::scene::BuyCollection& c) {
    std::vector<std::uint32_t> ids;
    for (const auto& item : c.items) {
        ids.push_back(item.id);
    }
    return ids;
}

void collectionsListTheirItems() {
    namespace ps = ts2::propset;
    using namespace ts2::scene;
    constexpr std::uint32_t kLocal = 0xFFFFFFFF, kColl = 0x6C4F359D, kIndex = 0x0C560F39, k3idr = 0xAC506764, kText = 0x53545223, kPicture = 0x856DDBAC;
    const auto root = std::filesystem::temp_directory_path() / "neots2-collections-test";
    std::filesystem::remove_all(root);
    const auto number = [](const char* name, std::uint32_t v) { return ps::Property{ps::kUintType, name, v, {}, {}}; };
    const auto text = [](const char* name, const char* v) { return ps::Property{ps::kStringType, name, 0, v, {}}; };
    const auto names = [](const std::string& name) {
        testres::Bytes b;
        b.out.resize(64);
        b.u16(0xFFFD);
        b.u16(1);
        b.u8(1);
        b.bytes({name.begin(), name.end()});
        b.u8(0);
        b.u8(0);
        return b.out;
    };
    testres::Bytes icon;
    icon.bytes({0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 1, 0, 32, 0x28, 10, 20, 30, 255});
    const std::uint32_t group = ts2::hash::groupId("mine");
    const auto file = [&](std::uint32_t instance, std::uint32_t type, std::uint32_t objectGroup, std::uint32_t object, std::uint32_t place) {
        return std::vector<testres::Resource>{
            {{kIndex, kLocal, instance, 0}, ps::writeBinary({number("objectidx", 0), number("binidx", 1), number("sortindex", place)})},
            {{k3idr, kLocal, instance, 0}, ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{type, objectGroup, object, 0}, {kColl, instance % 2 != 0 ? kLocal : group, 9, 0}})}};
    };
    std::vector<testres::Resource> mine{
        {{kColl, kLocal, 9, 0}, ps::writeBinary({text("type", "lotcollection"), number("flags", 18), number("sortindex", 4),
                                                 number("iconidx", 0), number("stringsetidx", 1), number("stringindex", 0)})},
        {{k3idr, kLocal, 9, 0}, ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{kPicture, kLocal, 1, 0}, {kText, group, 1, 0}})},
        {{kText, kLocal, 1, 0}, names("Mine")},
        {{kPicture, kLocal, 1, 0}, icon.out}};
    for (const auto& item : {file(1, 0xE9DA450E, 2, coveringHash(0xAB12), 7), file(2, 0x69DA3F9F, 0, 0x1234, 3),
                             file(3, 0xE9DA450E, 1, coveringHash(0x5), 5), file(4, 0xE9DA450E, 3, 1, 1), file(5, 0x11111111, 0, 1, 2)}) {
        mine.insert(mine.end(), item.begin(), item.end());
    }
    testres::writeFile(root / "Mine.package", testres::package(mine));
    const auto plain = [&](const char* name, const char* type, std::uint32_t flags, std::uint32_t place) {
        testres::writeFile(root / name, testres::package({{{kColl, kLocal, 9, 0}, ps::writeBinary({text("type", type), number("flags", flags),
                                                                                                   number("sortindex", place)})}}));
    };
    plain("community.package", "communitylotcollection", 2, 0xFFFFFFFE);
    plain("home.package", "collection", 0, 1);
    plain("hidden.package", "collection", 6, 0);
    plain("unshown.package", "communitylotcollection", 0, 0);
    const auto foreign = [&](std::uint32_t instance, const char* package, std::uint32_t object) {
        return std::vector<testres::Resource>{
            {{kIndex, kLocal, instance, 0}, ps::writeBinary({number("objectidx", 0), number("binidx", 1), number("sortindex", 1)})},
            {{k3idr, kLocal, instance, 0}, ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{0x69DA3F9F, 0, object, 0}, {kColl, ts2::hash::groupId(package), 9, 0}})}};
    };
    auto apart = foreign(1, "mine", 0x77);
    for (const auto& r : foreign(2, "home", 0x78)) {
        apart.push_back(r);
    }
    testres::writeFile(root / "apart.package", testres::package(apart));
    testres::writeFile(root / "broken.package", {1, 2, 3});

    const auto read = readBuyCollections(root);
    CHECK(read.size() == 5);
    const auto homes = shownCollections(read, {}, false), community = shownCollections(read, {}, true);
    CHECK(homes.size() == 2 && community.size() == 2);
    if (homes.size() != 2 || community.size() != 2) {
        return;
    }
    CHECK(read[homes[0]].collection.kind == kHomeCollection && homes[1] == community[1]);
    CHECK(read[community[0]].collection.kind == kCommunityCollection && read[community[0]].collection.sortIndex == -2);
    const auto& own = read[homes[1]];
    auto shared = read[homes[0]];
    CHECK(itemIds(shared) == std::vector<std::uint32_t>{0x78} && shared.items[0].elsewhere == root / "apart.package");
    addCollectionItem(shared, CollectionItem::Kind::Object, 0x79);
    CHECK(moveCollectionItem(shared, 1, CollectionMove::Earlier) == 0);
    const auto again = readBuyCollections(root);
    const auto found = std::ranges::find(again, shared.package, &BuyCollection::package);
    CHECK(found != again.end() && itemIds(*found) == std::vector<std::uint32_t>({0x79, 0x78}));
    removeCollectionItem(shared, 1);
    CHECK(shared.items.size() == 1);
    CHECK(own.name == "Mine" && own.icon && own.icon->width == 1 && own.icon->rgba == std::vector<std::uint8_t>({30, 20, 10, 255}));
    CHECK(own.items.size() == 3);
    if (own.items.size() == 3) {
        using Kind = CollectionItem::Kind;
        CHECK(own.items[0].kind == Kind::Object && own.items[0].id == 0x1234);
        CHECK(own.items[1].kind == Kind::Floor && own.items[1].id == ts2::hash::crc32("5"));
        CHECK(own.items[2].kind == Kind::Wall && own.items[2].id == ts2::hash::crc32("ab12"));
    }
    CHECK(readBuyCollections(root / "none").empty());
    std::filesystem::remove_all(root);
}

void collectionsAreMadeAndChanged() {
    using namespace ts2::scene;
    using Kind = CollectionItem::Kind;
    using Ids = std::vector<std::uint32_t>;
    const auto root = std::filesystem::temp_directory_path() / "neots2-collection-edit-test";
    std::filesystem::remove_all(root);
    const ts2::tga::Pixels icon{2, 2, {1, 2, 3, 255, 4, 5, 6, 0, 7, 8, 9, 128, 10, 11, 12, 255}}, other{1, 1, {9, 8, 7, 255}};

    CHECK(nextSortIndex({}, {}, kHomeCollection) == 0);
    auto made = makeCollection(root, "Garden \xC3\xA9", icon, kHomeCollection, 3);
    CHECK(made.package.filename().string().starts_with("0x") && made.package.extension() == ".package");
    addCollectionItem(made, Kind::Object, 0x1234);
    addCollectionItem(made, Kind::Wall, 0x55);
    addCollectionItem(made, Kind::Floor, 0x55);
    addCollectionItem(made, Kind::Object, 0x1234);
    CHECK(made.items.size() == 3 && holds(made, Kind::Wall, 0x55) && !holds(made, Kind::Object, 0x55));

    auto read = readBuyCollections(root);
    CHECK(read.size() == 1);
    if (read.size() != 1) {
        return;
    }
    const auto same = [&] {
        const auto back = readBuyCollections(root);
        const auto& a = read.front();
        return back.size() == 1 && back[0].name == a.name && back[0].icon && back[0].icon->rgba == a.icon->rgba && itemIds(back[0]) == itemIds(a) &&
               back[0].collection.kind == a.collection.kind && back[0].collection.sortIndex == a.collection.sortIndex &&
               back[0].collection.key.group == a.collection.key.group && back[0].package == a.package;
    };
    CHECK(read[0].name == "Garden \xC3\xA9" && read[0].icon && read[0].icon->rgba == icon.rgba && read[0].collection.sortIndex == 3);
    CHECK(read[0].collection.flags == 0x12 && read[0].collection.key.group == made.collection.key.group && itemIds(read[0]) == itemIds(made));
    CHECK(shownCollections(read, {}, false).size() == 1 && shownCollections(read, {}, true).empty());
    CHECK(nextSortIndex(read, {}, kHomeCollection) == 4 && nextSortIndex(read, {}, kCommunityCollection) == 0);

    auto& c = read.front();
    changeCollection(c, {"Pool", other, kHomeCollection | kCommunityCollection, -2});
    CHECK(c.name == "Pool" && c.collection.sortIndex == -2 && same());
    CHECK(shownCollections(read, {}, true).size() == 1);

    addCollectionItem(c, Kind::Object, 7);
    CHECK(itemIds(c) == (Ids{0x1234, 0x55, 0x55, 7}));
    CHECK(moveCollectionItem(c, 3, CollectionMove::ToFront) == 0 && itemIds(c) == (Ids{7, 0x1234, 0x55, 0x55}) && same());
    CHECK(moveCollectionItem(c, 0, CollectionMove::Later) == 1 && itemIds(c) == (Ids{0x1234, 7, 0x55, 0x55}) && same());
    CHECK(moveCollectionItem(c, 2, CollectionMove::Earlier) == 1 && itemIds(c) == (Ids{0x1234, 0x55, 7, 0x55}) && same());
    CHECK(moveCollectionItem(c, 0, CollectionMove::ToBack) == 3 && itemIds(c) == (Ids{0x55, 7, 0x55, 0x1234}) && same());
    CHECK(moveCollectionItem(c, 0, CollectionMove::Earlier) == 0 && moveCollectionItem(c, 3, CollectionMove::Later) == 3);
    removeCollectionItem(c, 1);
    removeCollectionItem(c, 9);
    CHECK(itemIds(c) == (Ids{0x55, 0x55, 0x1234}) && same());

    for (int i = 0; i < 3; ++i) {
        (void)makeCollection(root, std::string(1, static_cast<char>('a' + i)), icon, kCommunityCollection, 5);
    }
    auto all = readBuyCollections(root);
    auto order = organizedCollections(all, {});
    const auto names = [&](const std::vector<BuyCollection>& from, const std::vector<std::size_t>& places) {
        std::string s;
        for (const std::size_t p : places) {
            s += from[p].name.substr(0, 1);
        }
        return s;
    };
    const auto kept = [&] {
        const auto back = readBuyCollections(root);
        return names(back, rankedPlaces(back, {})) == names(all, order);
    };
    CHECK(order.size() == 4 && kept());
    const std::string start = names(all, order);
    const auto turned = [&](std::string places) {
        std::ranges::transform(places, places.begin(), [&](char c) { return start[static_cast<std::size_t>(c - '0')]; });
        return places;
    };
    CHECK(moveCollection(all, order, 0, CollectionMove::Later) == 1 && names(all, order) == turned("1023") && kept());
    CHECK(moveCollection(all, order, 3, CollectionMove::ToFront) == 0 && names(all, order) == turned("3102") && kept());
    CHECK(moveCollection(all, order, 0, CollectionMove::ToBack) == 3 && names(all, order) == turned("1023") && kept());
    CHECK(moveCollection(all, order, 0, CollectionMove::Earlier) == 0);

    deleteCollection(c);
    CHECK(readBuyCollections(root).size() == 3);
    const auto throws = [](const auto& run) {
        try {
            run();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    CollectionChange renamed;
    renamed.name = "x";
    CHECK(throws([&] { deleteCollection(c); }) && throws([&] { changeCollection(c, renamed); }) && c.name == "Pool");
    CHECK(throws([&] { (void)makeCollection(root, "x", {}, kHomeCollection, 0); }));
    CHECK(throws([&] { (void)makeCollection(root, "x", icon, 0x8, 0); }));
    std::filesystem::remove_all(root);
}

void createSimCollectionsListWhatTheyHold() {
    using namespace ts2::scene;
    using ts2::scenegraph::Link;
    constexpr std::uint32_t kPart = 0xEBCF3E27, kAgeData = 0xAC598EAC;
    const auto root = std::filesystem::temp_directory_path() / "neots2-cas-collection-test";
    std::filesystem::remove_all(root);
    const ts2::tga::Pixels icon{1, 1, {9, 8, 7, 255}};

    CHECK(comesBefore({0, 5, 1}, {18, 0, 0}) && !comesBefore({18, 0, 0}, {0, 5, 1}));
    CHECK(comesBefore({18, 5, 1}, {1, 0, 0}) && comesBefore({1, 5, 1}, {0xFFFF, 0, 0}) && !comesBefore({0xFFFF, 0, 0}, {1, 5, 1}));
    CHECK(comesBefore({1, 0, 9}, {1, 1, 0}) && comesBefore({1, 0, 1}, {1, 0, 2}) && comesBefore({0, 0, 2}, {0, 0, 1}));

    OutfitCatalog catalog;
    for (std::uint32_t i = 1; i <= 4; ++i) {
        catalog.parts.push_back(catalogPart({kPart, 0x2C000000 + i, i, 0}, {}));
        catalog.parts.back().product = i == 1 ? 1 : i == 2 ? 18 : 0;
    }
    auto clothes = makeCollection(root, "Clothes", icon, kClothingKind, 0);
    for (std::uint32_t i = 1; i <= 4; ++i) {
        addCollectionItem(clothes, Link{kPart, 0x2C000000 + i, i, 0});
    }
    addCollectionItem(clothes, Link{kPart, 0x2C000001, 1, 0});
    addCollectionItem(clothes, Link{kPart, 5, 5, 0});
    CHECK(clothes.items.size() == 5 && holds(clothes, Link{kPart, 0x2C000003, 3, 0}) && !holds(clothes, Link{kPart, 0x2C000001, 3, 0}));
    CHECK(!holds(clothes, CollectionItem::Kind::Object, 0));

    CatalogBins bins;
    bins.templates.push_back({{kAgeData, 7, 1, 0}, 8, 2, 1, "00000002-0000-0000-0000-000000000000", {}, false, 1});
    bins.templates.push_back({{kAgeData, 8, 1, 0}, 8, 3, 1, "", {}, true, 0});
    bins.templates.push_back({{kAgeData, 9, 1, 0}, 16, 2, 1, "", {}, false, 1});
    auto sims = makeCollection(root, "Sims", icon, kGameSimKind, 4);
    for (const auto& t : bins.templates) {
        addCollectionItem(sims, t.ageData);
    }
    auto pets = makeCollection(root, "Pets", icon, kBreedCollectionKind, 0);
    std::vector<ts2::scene::pet::Breed> breeds(3);
    for (std::uint32_t i = 0; i < 3; ++i) {
        breeds[i].group = 0x7F000001;
        breeds[i].id = i;
        breeds[i].product = i == 0 ? 5 : 0;
    }
    addCollectionItem(pets, ts2::scene::pet::breedKey(breeds[0]));
    addCollectionItem(pets, ts2::scene::pet::breedKey(breeds[2]));

    const auto read = readBuyCollections(root);
    CHECK(read.size() == 3);
    const auto only = [&](std::uint32_t kind) {
        const auto places = shownCollectionsOf(kind, read, {});
        return places.size() == 1 ? read[places[0]] : BuyCollection{};
    };
    CHECK(shownCollections(read, {}, false).empty() && nextSortIndex(read, {}, kGameSimKind) == 5);
    const auto clothesOrder = [&] {
        std::string order;
        for (const auto* part : collectionClothes(catalog, only(kClothingKind))) {
            order += std::to_string(part->key.instance);
        }
        return order;
    };
    CHECK(clothesOrder() == "4321");
    catalog.parts[0].creator = "0000aaaa000000000000000000000001";
    CHECK(clothesOrder() == "4312");
    const std::string player = "0000aaaa-0000-0000-0000-000000000001", nobody = "00000000-0000-0000-0000-000000000000";
    CHECK(ageDataProduct({{"creatorid", player}, {"product", "7"}}) == 0u && ageDataProduct({{"creatorid", player}, {"age", "8"}}) == 0u);
    CHECK(ageDataProduct({{"creatorid", nobody}, {"product", "7"}}) == 7u && !ageDataProduct({{"creatorid", nobody}, {"age", "8"}}));
    SimTemplate head;
    CHECK(markedProduct(head) == 0xFFFF);
    head.downloaded = true;
    CHECK(markedProduct(head) == 0);
    head.product = 7;
    CHECK(markedProduct(head) == 7);
    const std::string tone = "00000001-0000-0000-0000-000000000000";
    const auto every = collectionTemplates(bins, only(kGameSimKind), 8, 2, nullptr);
    CHECK(every.size() == 2 && every[0].ageData.group == 8);
    CHECK(collectionTemplates(bins, only(kGameSimKind), 8, 2, &tone).size() == 1 && collectionTemplates(bins, only(kGameSimKind), 8, 1, nullptr).size() == 1);
    const auto held = ts2::scene::pet::collectionBreeds(breeds, only(kBreedCollectionKind));
    CHECK(held.size() == 2 && held[0].id == 2 && held[1].id == 0);

    removeCollectionItem(clothes, 0);
    CHECK(clothes.items.size() == 4);
    clothes.collection.flags |= 0x20;
    removeCollectionItem(clothes, 0);
    CHECK(clothes.items.size() == 4);
    std::filesystem::remove_all(root);
}

void removedItemsLeaveSharedReferenceLists() {
    using namespace ts2::scene;
    namespace ps = ts2::propset;
    constexpr std::uint32_t kLocal = 0xFFFFFFFF, kColl = 0x6C4F359D, kIndex = 0x0C560F39, k3idr = 0xAC506764;
    const auto number = [](const char* name, std::uint32_t v) { return ps::Property{ps::kUintType, name, v, {}, {}}; };
    const auto links = [](std::uint32_t object) {
        return ts2::reflist::write(std::vector<ts2::scenegraph::Link>{{0x69DA3F9F, 0, object, 0}, {kColl, kLocal, 9, 0}});
    };
    const auto entry = ps::writeBinary({number("objectidx", 0), number("binidx", 1)});
    const auto root = std::filesystem::temp_directory_path() / "neots2-shared-list-test";
    std::filesystem::remove_all(root);
    const auto file = root / "Mine.package";
    testres::writeFile(file, testres::package({{{kColl, kLocal, 9, 0}, ps::writeBinary({{ps::kStringType, "type", 0, "collection", {}}})},
                                               {{kIndex, kLocal, 9, 0}, entry},
                                               {{k3idr, kLocal, 9, 0}, links(1)},
                                               {{kIndex, kLocal, 2, 0}, entry},
                                               {{k3idr, kLocal, 2, 0}, links(2)}}));
    auto read = readBuyCollections(root);
    CHECK(read.size() == 1 && read[0].items.size() == 2);
    if (read.size() == 1 && read[0].items.size() == 2) {
        removeCollectionItem(read[0], 0);
        removeCollectionItem(read[0], 0);
        ts2::dbpf::Package package(file);
        CHECK(package.entries().size() == 2);
        CHECK(std::ranges::any_of(package.entries(), [](const auto& e) { return e.key.type == k3idr && e.key.instance == 9; }));
    }
    std::filesystem::remove_all(root);
}

void outfitPartsNameTheirKeysInFields() {
    using namespace ts2::scene;
    using Properties = std::map<std::string, std::string>;
    constexpr std::uint32_t kGzps = 0xEBCF3E27, kLocal = 0xFFFFFFFF, kCres = 0xE519C933;
    const auto root = testres::gameFolder("neots2-direct-keys-test", {});
    {
        Assets assets(root);
        const sg::Link set{kGzps, 0x2C17B74A, 1, 0}, own{kGzps, kLocal, 1, 0};
        const std::vector<sg::Link> links{{kCres, 1, 10, 0}, {kCres, 1, 11, 0}};
        const auto is = [](const std::optional<sg::Link>& key, std::uint32_t group, std::uint32_t instance) {
            return key && key->group == group && key->instance == instance;
        };
        const Properties listed{{"resourcekeyidx", "1"}, {"shapekeyidx", "2"}};
        CHECK(is(partKey(assets, set, listed, links, "resource"), 1, 11));
        CHECK(!partKey(assets, set, listed, links, "shape"));
        const Properties fields{{"resourcerestypeid", "-451294925"}, {"resourcegroupid", "7"}, {"resourceid", "-2"}, {"resourcekeyidx", "1"},
                                {"shaperestypeid", "5"}, {"shapegroupid", "4294967295"}, {"shapeid", "3"},
                                {"override0resourcerestypeid", "5"}, {"override0resourcegroupid", "8"}, {"override0resourceid", "4"},
                                {"override1resourcerestypeid", "5"}, {"override1resourcegroupid", "8"}, {"override1resourceid", "4"},
                                {"override1resourcekeyidx", "0"}};
        const auto model = partKey(assets, set, fields, links, "resource");
        CHECK(is(model, 7, 0xFFFFFFFE) && model->type == kCres);
        CHECK(is(partKey(assets, own, fields, {}, "shape"), kLocal, 3));
        CHECK(is(partKey(assets, set, fields, links, "override0resource"), 8, 4));
        CHECK(is(partKey(assets, set, fields, links, "override1resource"), 1, 10));
        CHECK(is(partKey(assets, set, fields, {}, "override1resource"), 8, 4));
    }
    std::filesystem::remove_all(root);
}

// The cosmetics bins list face overlays, and the overlay search keeps those of the Sim's age and
// gender, not hidden, of its hair colour or of none.
void cosmeticsBinsListFaceOverlays() {
    using namespace ts2::scene;
    constexpr std::uint32_t kXmol = 0x0C1FE246, kXtol = 0x2C1FD8A1, kGzps = 0xEBCF3E27, kColl = 0x6C4F359D;
    OutfitCatalog catalog;
    const auto overlay = [](std::uint32_t type, std::uint32_t instance, std::map<std::string, std::string> p) {
        return catalogPart({type, 1, instance, 0}, std::move(p));
    };
    catalog.faceOverlays = {overlay(kXmol, 1, {{"age", "8"}, {"gender", "2"}, {"subtype", "0"}, {"bin", "2"}, {"hairtone", "3"}}),
                            overlay(kXmol, 2, {{"age", "8"}, {"gender", "2"}, {"subtype", "0"}, {"bin", "1"}, {"hairtone", "4"}}),
                            overlay(kXtol, 3, {{"age", "8"}, {"gender", "3"}, {"subtype", "2"}, {"flags", "1"}}),
                            overlay(kXtol, 4, {{"age", "8"}, {"gender", "1"}, {"subtype", "6"}})};
    catalog.parts = {catalogPart({kGzps, 1, 5, 0}, {{"age", "8"}, {"gender", "3"}})};
    CatalogBins bins;
    bins.collections = {{{kColl, 7, 1, 0}, collectionKind("cosmetics"), 0, 1}};
    const sg::Link bin{kColl, 7, 1, 0};
    bins.packages = {{{{kXmol, 1, 1, 0}, bin, 0}, {{kXmol, 1, 2, 0}, bin, 1}, {{kXtol, 1, 3, 0}, bin, 2},
                      {{kXtol, 1, 4, 0}, bin, 3}, {{kGzps, 1, 5, 0}, bin, 4}}};
    CHECK(collectionKind("cosmetics") == kCosmeticsKind);
    // Older binary indexes write their object's and bin's keys out instead of naming them by index.
    const auto old = binaryIndexEntry({{"objectrestypeid", "740284577"}, {"objectgroupid", "739751754"}, {"objectid", "3"},
                                       {"binrestypeid", "1817130397"}, {"bingroupid", "7"}, {"binid", "1"}, {"sortindex", "-2"}},
                                      {});
    CHECK(old && old->object.type == kXtol && old->object.instance == 3 && old->bin.type == kColl && old->bin.group == 7 && old->sortIndex == -2);
    CHECK(old && !old->icon);
    const auto ownBin = binaryIndexEntry({{"objectid", "3"}, {"binrestypeid", "1817130397"}, {"bingroupid", "4294967295"}, {"binid", "1"}}, {}, 42);
    CHECK(ownBin && ownBin->bin.group == 42 && ownBin->object.group == 0);
    const auto indexed = binaryIndexEntry({{"objectidx", "1"}, {"binidx", "0"}, {"iconidx", "2"}}, {bin, {kXmol, 1, 2, 0}, {0x856DDBAC, 0x499DB772, 9, 0}});
    CHECK(indexed && indexed->object.instance == 2 && indexed->bin.instance == 1 && indexed->icon && indexed->icon->instance == 9);
    CHECK(!binaryIndexEntry({{"objectidx", "2"}, {"binidx", "0"}}, {bin}));
    const auto binned = binnedParts(bins, catalog, kCosmeticsKind);
    CHECK(binned.size() == 4 && binned[0]->bin == 2 && binned[3]->subtype == 6);
    OverlayQuery q;
    q.age = 8;
    q.gender = 2;
    q.hairTone = "3";
    const auto found = builderOverlays(binned, q);
    CHECK(found.size() == 1 && found[0]->key.instance == 1);
    q.gender = 1;
    q.hairTone.reset();
    const auto female = builderOverlays(binned, q);
    CHECK(female.size() == 1 && female[0]->key.instance == 4);

    // Two collections whose names differ only in case: the one with the lower sort index is looked at,
    // though its key comes after the other's. A jewelry counter finds its collection so.
    bins.collections = {{{kColl, 7, 1, 0}, kCosmeticsKind, 0, 61, "ep6 - non vacation"}, {{kColl, 7, 2, 0}, kCosmeticsKind, 0, 55, "EP6 - Non Vacation"}};
    const sg::Link second{kColl, 7, 2, 0};
    bins.packages = {{{{kXmol, 1, 1, 0}, bin, 0}, {{kXtol, 1, 4, 0}, second, 8}, {{kXmol, 1, 2, 0}, second, 3}}};
    const auto named = namedCollectionOverlays(bins, catalog, "ep6 - non vacation");
    CHECK(named.size() == 2 && named[0]->key.instance == 2 && named[1]->key.instance == 4);
    CHECK(namedCollectionOverlays(bins, catalog, "ep6").empty());
    const auto keyed = collectionOverlays(bins, catalog, second);
    CHECK(keyed.size() == 2 && keyed[0]->key.instance == 2 && keyed[1]->key.instance == 4);
    CHECK(collectionOverlays(bins, catalog, {kColl, 7, 3, 0}).empty());
    CHECK(overlayPictureShot(8, 0x33) == "face_earring_right_square" && overlayPictureShot(8, 0x3C) == "hand_right_square");
    CHECK(overlayPictureShot(1, 3) == "face_brow_square" && overlayPictureShot(8, 0x37) == "face_fullFace_cropH");
}

// A teen ages as the game ages one: its hair becomes the adult hair of its family, its own adult
// face is put on, the bare skin outfit and new clothes come from the catalog, and an outfit the
// new age has nothing for keeps the old lists.
void teensAgeIntoAdults() {
    using namespace ts2::scene;
    namespace sg = ts2::scenegraph;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto part = [&](std::uint32_t instance, std::map<std::string, std::string> p) { return catalogPart(key(instance), std::move(p)); };
    OutfitCatalog catalog;
    catalog.parts = {part(1, {{"age", "8"}, {"gender", "2"}, {"outfit", "1"}, {"category", "1"}, {"family", "aaaa"}, {"hairtone", "3"}}),
                     part(2, {{"age", "4"}, {"gender", "2"}, {"outfit", "1"}, {"category", "1"}, {"family", "aaaa"}, {"hairtone", "3"}}),
                     part(3, {{"age", "8"}, {"gender", "2"}, {"outfit", "4"}, {"category", "128"}}),
                     part(4, {{"age", "8"}, {"gender", "2"}, {"outfit", "8"}, {"category", "1"}, {"flags", "4"}}),
                     part(5, {{"age", "16"}, {"gender", "2"}, {"outfit", "1"}, {"category", "1"}, {"family", "aaaa"}, {"hairtone", "5"}})};
    catalog.skinTones = {catalogPart({0x4C158081, 1, 1, 0}, {{"age", "127"}, {"gender", "3"}, {"family", "bbbb"}})};
    const std::vector<CatalogPart> own = {catalogPart({0xEBCF3E27, 0xFFFFFFFF, 2, 0}, {{"age", "8"}, {"gender", "2"}, {"outfit", "2"}})};
    AgeData teen;
    teen.properties = {{"age", "4"}, {"gender", "2"}, {"species", "1"}, {"skincolor", "bbbb"}, {"haircolor", "3"}, {"stretch", "0.94"}};
    teen.lists[0x10001] = {key(2)};
    teen.lists[0x10002] = {{0xEBCF3E27, 0xFFFFFFFF, 1, 0}};
    teen.lists[0x4000001] = {key(2)};
    teen.lists[0x4000008] = {key(9)};
    OutfitRandom random(1);
    const auto adult = ageUp(teen, 8, own, catalog, random);
    CHECK(adult.has_value());
    if (!adult) {
        return;
    }
    CHECK(adult->properties.at("age") == "8" && adult->properties.at("stretch") == "1");
    CHECK(adult->lists.at(0x10001).front().instance == 1);
    CHECK(adult->lists.at(0x10002).front().instance == 2 && adult->lists.at(0x10002).front().group == 0xFFFFFFFF);
    CHECK(adult->lists.at(0x800004).front().instance == 3);
    CHECK(adult->lists.at(0x10008).front().instance == 4 && !adult->lists.contains(0x10004));
    // Outerwear-less hair and an outfit left out of the fill keep the teen's lists.
    CHECK(adult->lists.at(0x4000001).front().instance == 2 && adult->lists.at(0x4000008).front().instance == 9);
    const auto elder = ageUp(*adult, 0x10, own, catalog, random);
    CHECK(elder && elder->properties.at("haircolor") == "00000005-0000-0000-0000-000000000000" &&
          elder->lists.at(0x10001).front().instance == 5);
}

void babiesGrowHair() {
    using namespace ts2::scene;
    namespace sg = ts2::scenegraph;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto hair = [&](std::uint32_t instance, const char* tone, const char* flags) {
        return catalogPart(key(instance), {{"age", "1"}, {"gender", "3"}, {"outfit", "1"}, {"category", "9"}, {"hairtone", tone}, {"flags", flags}});
    };
    OutfitCatalog catalog;
    catalog.parts = {hair(1, "3", "2"), hair(2, "4", "0"), hair(3, "3", "0")};
    const std::vector<CatalogPart> own = {catalogPart({0xEBCF3E27, 0xFFFFFFFF, 2, 0}, {{"age", "1"}, {"gender", "2"}, {"outfit", "2"}})};
    AgeData baby;
    baby.properties = {{"age", "32"}, {"gender", "2"}, {"species", "1"}, {"haircolor", "3"}};
    baby.lists[0x800001] = {key(9)};
    OutfitRandom random(1);
    const auto toddler = ageUp(baby, 1, own, catalog, random);
    CHECK(toddler.has_value());
    if (!toddler) {
        return;
    }
    for (const std::uint32_t category : {0x1u, 0x8u, 0x40u, 0x1000u}) {
        const auto worn = toddler->lists.find(category << 16 | 1);
        CHECK(worn != toddler->lists.end() && worn->second.size() == 1 && worn->second.front().instance == 3);
    }
    CHECK(!toddler->lists.contains(0x20001) && toddler->lists.at(0x10002).front().instance == 2 && toddler->properties.at("age") == "1");
}

void puppiesGrowUp() {
    using namespace ts2::scene;
    const auto own = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0xFFFFFFFF, instance, 0}; };
    const auto part = [&](std::uint32_t instance, const char* age, const char* parts, const char* gender = "2") {
        return catalogPart(own(instance), {{"age", age}, {"gender", gender}, {"parts", parts}, {"species", "2"}, {"version", "6"}});
    };
    const std::vector<CatalogPart> parts{part(1, "32", "2"), part(2, "32", "8"), part(3, "32", "128"), part(4, "8", "2"), part(5, "8", "2"),
                                         part(6, "8", "8"),  part(7, "8", "1024"), part(8, "8", "2", "1"), part(9, "16", "2")};
    AgeData puppy;
    puppy.properties = {{"age", "32"}, {"gender", "2"}, {"species", "2"}, {"allowedparts", "170"}, {"stretch", "1"}, {"skeletonkeyidx", "2"}, {"coatlayers", "3"}};
    for (const std::uint32_t category : {0x1u, 0x80u}) {
        puppy.lists[category << 16 | 0x2] = {own(1)};
        puppy.lists[category << 16 | 0x8] = {own(2)};
        puppy.lists[category << 16 | 0x80] = {own(3)};
    }
    OutfitCatalog catalog;
    OutfitRandom random(1);
    const auto dog = ageUp(puppy, 8, parts, catalog, random);
    CHECK(dog.has_value());
    if (!dog) {
        return;
    }
    CHECK(dog->properties.at("age") == "8" && dog->properties.at("coatlayers") == "3" && !dog->properties.contains("skeletonkeyidx"));
    CHECK(dog->skeleton && dog->skeleton->instance == 0xFF464BED && dog->skeleton->group == 0x1C0532FA);
    const auto instances = [&](std::uint32_t key) {
        std::vector<std::uint32_t> out;
        if (const auto it = dog->lists.find(key); it != dog->lists.end()) {
            for (const auto& link : it->second) {
                out.push_back(link.instance);
            }
        }
        return out;
    };
    CHECK(instances(0x10002) == std::vector<std::uint32_t>({4, 5}) && instances(0x10008) == std::vector<std::uint32_t>({6}));
    CHECK(instances(0x10080) == std::vector<std::uint32_t>({3}) && instances(0x10400).empty());
    CHECK(instances(0x800002) == std::vector<std::uint32_t>({1}));
    CHECK(!ageUp(puppy, 4, parts, catalog, random));
    CHECK(skeletonOf(8, 4) == "luskel" && skeletonOf(32, 8) == "kuskel" && skeletonOf(16, 8) == "fuskel" && skeletonOf(2, 1) == "cuskel" && skeletonOf(64, 1) == "auskel");
}

// A made Sim keeps clothes and hair for every age, grey only as an elder.
void editedSimsKeepClothesForEveryAge() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return sg::Link{type, 0x2C17B74A, instance, 0}; };
    const std::string black = "00000001-0000-0000-0000-000000000000", grey = "00000005-0000-0000-0000-000000000000";
    const std::string dark = "00000003-0000-0000-0000-000000000000", light = "00000002-0000-0000-0000-000000000000";
    const auto gzps = [&](std::uint32_t instance, const char* age, const char* outfit, std::string tone = {}) {
        std::map<std::string, std::string> p{{"age", age}, {"gender", "3"}, {"outfit", outfit}, {"category", "1"}};
        if (!tone.empty()) {
            p["hairtone"] = std::move(tone);
            p["family"] = "aaaa";
        }
        return catalogPart(key(0xEBCF3E27, instance), std::move(p));
    };
    OutfitCatalog catalog;
    catalog.parts = {gzps(1, "8", "1", black), gzps(2, "16", "1", grey), gzps(3, "8", "8"), gzps(4, "16", "8"),
                     gzps(5, "4", "1", black), gzps(6, "4", "8"),        gzps(7, "8", "8")};
    catalog.skinTones = {catalogPart(key(0x4C158081, 1), {{"age", "127"}, {"gender", "3"}, {"family", dark}})};
    catalog.hairTones = {catalogPart(key(0x8C1580B5, 1), {{"age", "111"}, {"gender", "3"}, {"family", black}}),
                         catalogPart(key(0x8C1580B5, 2), {{"age", "16"}, {"gender", "3"}, {"family", grey}})};
    catalog.faceOverlays = {catalogPart(key(0x2C1FD8A1, 1), {{"age", "8"}, {"gender", "3"}, {"subtype", "1"}, {"family", "b"}, {"hairtone", black}}),
                            catalogPart(key(0x2C1FD8A1, 2), {{"age", "16"}, {"gender", "3"}, {"subtype", "1"}, {"family", "b"}, {"hairtone", grey}})};
    OutfitRandom random(1);
    auto sim = EditedSim::made(8, 2, {4, 8, 0x10}, catalog, random);
    const auto worn = [&](std::uint32_t list) {
        const auto look = sim.look(catalog);
        const auto it = look.data.lists.find(list);
        return it == look.data.lists.end() || it->second.empty() ? 0u : it->second.front().instance;
    };
    const std::uint32_t body = worn(0x10008);
    CHECK(catalogGuid(sim.skin()) == catalogGuid(dark) && catalogGuid(sim.hairColour()) == catalogGuid(black) && worn(0x10001) == 1 && (body == 3 || body == 7));
    CHECK(sim.setAge(0x10, catalog) && !sim.setAge(0x10, catalog) && !sim.setAge(2, catalog));
    CHECK(worn(0x10001) == 2 && worn(0x10008) == 4 && sim.look(catalog).data.properties.at("haircolor") == grey);
    CHECK(sim.look(catalog).faceOverlays == std::vector<sg::Link>{key(0x2C1FD8A1, 2)});
    CHECK(sim.setAge(8, catalog) && worn(0x10001) == 1 && worn(0x10008) == body);
    CHECK(catalogGuid(sim.look(catalog).data.properties.at("haircolor")) == catalogGuid(black));
    CHECK(sim.setGender(1, catalog) && worn(0x10001) == 1 && sim.setSkin(light, catalog) && sim.skin() == light);
}

// Picked jewelry goes along to the ages that have a version of it. One taken off stays on at an age it
// was worn at before.
void editedSimsWearJewelry() {
    using namespace ts2::scene;
    constexpr std::uint32_t kEveryday = 0x01, kFormal = 0x20, kEarring = 0x32, kChild = 4, kAdult = 8, kElder = 0x10;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return sg::Link{type, 0x2C17B74A, instance, 0}; };
    const auto jewel = [&](std::uint32_t instance) { return key(0x0C1FE246, instance); };
    const auto piece = [&](std::uint32_t instance, const char* age, const char* family, const char* flags = "8") {
        return catalogPart(jewel(instance), {{"age", age}, {"gender", "3"}, {"subtype", "8"}, {"bin", "50"}, {"category", "4991"}, {"family", family}, {"flags", flags}});
    };
    OutfitCatalog catalog;
    catalog.faceOverlays = {piece(1, "8", "aa"), piece(2, "16", "aa", "9"), piece(3, "16", "aa"), piece(4, "8", "bb")};
    for (auto& part : catalog.faceOverlays) {
        part.bin = kEarring;
        part.subtype = 8;
    }
    CHECK(jewelryFor(catalog, jewel(1), kEveryday, kAdult, 1) == jewel(1));
    CHECK(jewelryFor(catalog, jewel(1), kEveryday, kElder, 1) == jewel(3));
    CHECK(!jewelryFor(catalog, jewel(1), kEveryday, kChild, 1) && !jewelryFor(catalog, jewel(9), kEveryday, kAdult, 1));

    OutfitRandom random(1);
    auto sim = EditedSim::made(kAdult, 2, {kChild, kAdult, kElder}, catalog, random);
    sim.wearJewelry(kJewelryOutfits, kEarring, jewel(1), catalog);
    sim.wearJewelry(kFormal, kEarring, jewel(4), catalog);
    CHECK(sim.jewelry().at(kEveryday) == std::vector({jewel(1)}) && sim.jewelry().at(kFormal) == std::vector({jewel(4)}));
    CHECK(sim.look(catalog).data.lists.at(kFormal << 16 | 0x20) == std::vector({jewel(4)}));
    const auto before = sim;
    CHECK(sim.setAge(kElder, catalog) && sim.jewelry().at(kEveryday) == std::vector({jewel(3)}) && !sim.jewelry().contains(kFormal));
    CHECK(sim.setAge(kChild, catalog) && sim.jewelry().empty());
    sim.wearJewelry(kJewelryOutfits, kEarring, std::nullopt, catalog);
    CHECK(sim.setAge(kElder, catalog) && sim.jewelry().at(kEveryday) == std::vector({jewel(3)}));
    // Drawing new clothes leaves it on, and the other gender has its own.
    sim.randomize(EditedSim::kClothes | EditedSim::kHairs, catalog, random);
    CHECK(sim.jewelry().contains(kEveryday) && sim.setGender(1, catalog) && sim.jewelry().empty());
    CHECK(before.jewelry().size() == 10);
}

// A top takes the body's place, with the first bottom offered when none is worn, and a body both.
void editedSimsWearClothesAsTheClothesPage() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto gzps = [&](std::uint32_t instance, const char* outfit, const char* flags = "0") {
        return catalogPart(key(instance), {{"age", "8"}, {"gender", "3"}, {"species", "1"}, {"outfit", outfit}, {"category", "1"}, {"flags", flags}});
    };
    OutfitCatalog catalog;
    catalog.parts = {gzps(1, "16"), gzps(3, "8"), gzps(10, "4"), gzps(11, "16", "8"), gzps(12, "16"), gzps(13, "16")};
    const std::vector<const CatalogPart*> binned{&catalog.parts[1], &catalog.parts[2], &catalog.parts[3], &catalog.parts[5], &catalog.parts[4]};
    OutfitRandom random(1);
    auto sim = EditedSim::made(8, 2, {8}, catalog, random);
    sim.wearClothing(key(3), 1, 8, binned);
    CHECK(sim.clothes(1, 8) == std::vector<sg::Link>{key(3)} && sim.clothes(1, 4).empty() && sim.clothes(1, 16).empty());
    CHECK(sim.wearClothing(key(10), 1, 4, binned) && !sim.wearClothing(key(10), 1, 4, binned));
    CHECK(sim.clothes(1, 4) == std::vector<sg::Link>{key(10)} && sim.clothes(1, 16) == std::vector<sg::Link>{key(13)} &&
          sim.clothes(1, 8).empty());
    CHECK(sim.wearClothing(key(12), 1, 16, binned) && sim.clothes(1, 4) == std::vector<sg::Link>{key(10)});
    CHECK(sim.wearClothing(key(3), 1, 8, binned) && sim.clothes(1, 4).empty() && sim.clothes(1, 16).empty());
    CHECK(!sim.wearClothing(key(3), 1, 2, binned));
}

void editedSimsLoseDeletedParts() {
    using namespace ts2::scene;
    constexpr std::uint32_t kEyes = 3, kLipstick = 2;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return sg::Link{type, 0x2C17B74A, instance, 0}; };
    const std::string black = "00000001-0000-0000-0000-000000000000", brown = "00000002-0000-0000-0000-000000000000";
    const std::string custom = "12345678-0000-0000-0000-000000000000";
    const auto gzps = [&](std::uint32_t instance, const char* age, const char* outfit, const std::string& tone = {}, std::uint32_t download = 0) {
        std::map<std::string, std::string> p{{"age", age}, {"gender", "3"}, {"outfit", outfit}, {"category", "0"}, {"species", "1"}};
        if (!tone.empty()) {
            p["hairtone"] = tone;
        }
        auto part = catalogPart(key(0xEBCF3E27, instance), p);
        part.download = download;
        return part;
    };
    const auto overlay = [&](std::uint32_t instance, std::uint32_t subtype, const std::string& family, std::uint32_t download) {
        auto part = catalogPart(key(0x2C1FD8A1, instance), {{"age", "127"}, {"gender", "3"}, {"family", family}});
        part.subtype = subtype;
        part.download = download;
        return part;
    };
    OutfitCatalog catalog;
    catalog.downloads = {"hair.package", "clothes.package", "face.package"};
    catalog.parts = {gzps(1, "24", "1", black), gzps(2, "24", "1", brown), gzps(3, "24", "1", brown, 1), gzps(4, "24", "8"), gzps(5, "24", "8", {}, 2)};
    auto skin = catalogPart(key(0x4C158081, 1), {{"age", "127"}, {"gender", "3"}, {"family", custom}});
    skin.download = 3;
    catalog.skinTones = {skin};
    catalog.faceOverlays = {overlay(1, kEyes, "aaaa", 3), overlay(2, kLipstick, "bbbb", 3), overlay(3, kLipstick, "cccc", 0)};
    const auto binned = [&] {
        std::vector<const CatalogPart*> parts;
        for (const auto& p : catalog.parts) {
            parts.push_back(&p);
        }
        return parts;
    };
    OutfitRandom random(1);
    auto sim = EditedSim::made(8, 2, {8, 0x10}, catalog, random);
    HairSlots hairs;
    hairs.fill(key(0xEBCF3E27, 3));
    sim.setHairs(brown, hairs, catalog);
    sim.wearClothing(key(0xEBCF3E27, 5), 1, 8, binned());
    sim.setSkin(custom, catalog);
    sim.setEyeColour(catalogGuid("aaaa"), {catalogGuid("aaaa"), catalogGuid("bbbb"), catalogGuid("cccc")});
    auto other = sim;
    hairs.fill(key(0xEBCF3E27, 2));
    other.setHairs(brown, hairs, catalog);

    auto gone = dropDownload(catalog, "hair.package");
    CHECK(gone.size() == 1 && catalog.parts.size() == 4 && dropDownload(catalog, "none.package").empty());
    CHECK(!other.dropParts(gone, catalog, binned()) && other.hairColour() == brown);
    CHECK(sim.dropParts(gone, catalog, binned()) && sim.hairColour() == black && sim.hairSlots()[0] == key(0xEBCF3E27, 1));
    CHECK(sim.look(catalog).data.lists.at(0x10001) == std::vector{key(0xEBCF3E27, 1)});

    gone = dropDownload(catalog, "clothes.package");
    CHECK(sim.dropParts(gone, catalog, binned()) && sim.clothes(1, 8) == std::vector{key(0xEBCF3E27, 4)} && !sim.dropParts(gone, catalog, binned()));

    gone = dropDownload(catalog, "face.package");
    CHECK(gone.size() == 3 && sim.dropParts(gone, catalog, binned()));
    CHECK(catalogGuid(sim.skin()) == catalogGuid(brown) && sim.eyeColour() == "e43f33603a0847558b83a0d37a6c424b");
    CHECK((sim.faceOverlays() == std::vector{sim.eyeColour(), catalogGuid("cccc")}));
}

// The head bin lists "gamesim" templates of the Sim's age, gender and tone, by collection, then sort
// index. A tone matches with or without dashes.
void headBinListsFittingTemplates() {
    using namespace ts2::scene;
    const auto aged = [](std::uint32_t group) { return sg::Link{0xAC598EAC, group, 1, 0}; };
    const auto collection = [](std::uint32_t instance) { return sg::Link{0x6C4F359D, 0x7F000000, instance, 0}; };
    const std::string tone = "00000004-0000-0000-0000-000000000000", other = "00000001-0000-0000-0000-000000000000";
    CatalogBins bins;
    bins.collections = {{collection(1), kGameSimKind, 0, 2}, {collection(2), 0x200, 0, 1}, {collection(3), kGameSimKind, 0, 1}};
    bins.templates = {{aged(10), 8, 2, 1, tone, {}}, {aged(11), 8, 2, 1, tone, {}}, {aged(12), 8, 2, 1, other, {}},
                      {aged(13), 8, 1, 1, tone, {}}, {aged(14), 8, 2, 1, tone, {}}, {aged(15), 8, 2, 1, tone, {}}};
    bins.packages = {{{aged(10), collection(1), 9, {}}, {aged(11), collection(1), 2, {}}, {aged(12), collection(1), 1, {}},
                      {aged(13), collection(1), 3, {}}, {aged(14), collection(2), 0, {}}, {aged(15), collection(3), 50, {}}}};
    std::vector<std::uint32_t> groups;
    for (const auto& t : headBinTemplates(bins, 8, 2, tone)) {
        groups.push_back(t.ageData.group);
    }
    CHECK((groups == std::vector<std::uint32_t>{15, 11, 10}));
    CHECK(headBinTemplates(bins, 4, 2, tone).empty());
    CHECK(headBinTemplates(bins, 8, 2, "00000004000000000000000000000000").size() == 3);
    bins.collections[2].flags = 13;
    CHECK(headBinTemplates(bins, 8, 2, tone).size() == 2);
    bins.templates[2].skinTone.clear();
    CHECK(headBinTemplates(bins, 8, 2, tone).size() == 3 && headBinTemplates(bins, 0x40, 2, tone).empty());
    bins.templates[0].age = 0x40;
    CHECK(headBinTemplates(bins, 0x40, 2, tone).size() == 1);
}

// An elder keeps its own hair colour when the head's is grey, and a random face drops the face shape.
void editedSimsTakeAHead() {
    using namespace ts2::scene;
    OutfitCatalog catalog;
    OutfitRandom random(1);
    auto sim = EditedSim::made(8, 2, {8, 0x10}, catalog, random);
    SimHead head;
    head.name = "7ffaf15e";
    head.faceShape = std::make_shared<const ts2::faceshape::FaceShape>();
    head.overlays = {"32dee745-b6ce-419f-9e86-ae93802d2682"};
    head.eyes = "32dee745-b6ce-419f-9e86-ae93802d2682";
    head.hairColour = "00000005-0000-0000-0000-000000000000";
    head.hairs[0] = sg::Link{0xEBCF3E27, 0x2C17B74A, 0x2CEF5E9F, 0};
    CHECK(sim.useHead(head, catalog) && !sim.useHead(head, catalog));
    CHECK(sim.headName() == "7ffaf15e" && sim.faceOverlays() == head.overlays && sim.hairColour() == head.hairColour);
    const MadeLook look = sim.look(catalog);
    CHECK(look.faceShape == head.faceShape && look.faceShapeName == "7ffaf15e" && look.faceFamily.empty());
    sim.setHairs("00000001-0000-0000-0000-000000000000", sim.hairSlots(), catalog);
    sim.setAge(0x10, catalog);
    SimHead other = head;
    other.name = "7f9b9875";
    CHECK(sim.useHead(other, catalog) && sim.hairColour() == "00000001-0000-0000-0000-000000000000");
    sim.randomize(EditedSim::kFace, catalog, random);
    CHECK(sim.headName().empty() && !sim.look(catalog).faceShape);
}

void binSimsGiveTheirBuild() {
    using ts2::scene::givenBuild;
    CHECK(givenBuild(0xFFFF, 0) == false && givenBuild(0xFFFF, 1) == false && givenBuild(0x40, 2) == true);
    CHECK(!givenBuild(0, 2) && !givenBuild(0xFFBF, 2));
}

// The working copy drops a body list beside a top or bottom (Johnny Smith's bath outfit) and keeps a
// body worn alone.
void workingCopiesDropABodyBesideSeparates() {
    using namespace ts2::scene;
    const sg::Link top{0xEBCF3E27, 0x2C17B74A, 1, 0}, bottom{0xEBCF3E27, 0x2C17B74A, 2, 0}, body{0xEBCF3E27, 0x2C17B74A, 3, 0};
    AgeData data;
    data.lists[0x800004] = {top};
    data.lists[0x800008] = {bottom};
    data.lists[0x800010] = {bottom};
    data.lists[0x10008] = {body};
    data.lists[0x80008] = {body};
    data.lists[0x80004] = {};
    const AgeData copy = workingCopy(data);
    CHECK(!copy.lists.contains(0x800008) && copy.lists.contains(0x800004) && copy.lists.contains(0x800010));
    CHECK(copy.lists.contains(0x10008) && copy.lists.contains(0x80008));
}

// A bus driver made by Make New Character: a skin of its own, hair and eyebrows of the drawn hair
// colour, eyes, a face template and the bare skin outfit from the catalog, and the uniform's body
// in place of the drawn everyday clothes. Glasses of flag 8 are never drawn.
void madeSimsWearTheirUniform() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return sg::Link{type, 0x2C17B74A, instance, 0}; };
    const auto gzps = [&](std::uint32_t instance, std::map<std::string, std::string> p) {
        return catalogPart(key(0xEBCF3E27, instance), std::move(p));
    };
    OutfitCatalog catalog;
    // The hair has no category, so it fits every outfit the hair spread fills.
    catalog.parts = {gzps(1, {{"age", "8"}, {"gender", "2"}, {"outfit", "1"}, {"hairtone", "cccc"}}),
                     gzps(3, {{"age", "8"}, {"gender", "2"}, {"outfit", "2"}, {"category", "128"}}),
                     gzps(4, {{"age", "8"}, {"gender", "2"}, {"outfit", "8"}, {"category", "1"}})};
    catalog.skinTones = {catalogPart(key(0x4C158081, 1), {{"age", "127"}, {"gender", "3"}, {"family", "bbbb"}})};
    catalog.hairTones = {catalogPart(key(0x8C1580B5, 1), {{"age", "127"}, {"gender", "3"}, {"family", "cccc"}})};
    catalog.faceOverlays = {catalogPart(key(0x2C1FD8A1, 1), {{"age", "8"}, {"gender", "3"}, {"subtype", "1"}, {"hairtone", "cccc"}}),
                            catalogPart(key(0x2C1FD8A1, 2), {{"age", "8"}, {"gender", "3"}, {"subtype", "3"}, {"family", "eeee"}}),
                            catalogPart(key(0x2C1FD8A1, 3), {{"age", "8"}, {"gender", "3"}, {"subtype", "5"}, {"flags", "8"}})};
    catalog.faceTemplates = {catalogPart(key(0x8C93E35C, 1), {{"age", "8"}, {"gender", "2"}, {"family", "ffff"}})};
    AgeData uniform;
    uniform.properties = {{"age", "8"}, {"gender", "2"}, {"species", "1"}, {"validparts", "992"}};
    uniform.lists[0x10008] = {key(0xEBCF3E27, 9)};
    OutfitRandom random(1);
    const auto made = makeLook({8, 2, 2}, {uniform}, catalog, random);
    const auto& d = made.data;
    CHECK(d.properties.at("skincolor") == "00000002-0000-0000-0000-000000000000");
    CHECK(d.properties.at("haircolor") == "cccc" && d.properties.at("eyecolor") == "eeee");
    CHECK(d.lists.at(0x10001).front().instance == 1 && d.lists.at(0x800002).front().instance == 3);
    CHECK(d.lists.at(0x10008).size() == 1 && d.lists.at(0x10008).front().instance == 9);
    CHECK(made.faceFamily == "ffff" && made.problems.empty());
    CHECK(made.faceOverlays.size() == 2 && made.faceOverlays[0].instance == 1 && made.faceOverlays[1].instance == 2);
}

// The Gypsy Matchmaker's outfit (lock 0x3E4) puts its hair on, as in the game's file for her: the
// outfit's hair where its categories fit, its family's other hair in the outfits it keeps hats out
// of, and no hair for the bare skin, PlantSim or leaf outfits from the spread.
void madeSimsTakeTheirOutfitsHair() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t type, std::uint32_t instance) { return sg::Link{type, 0x2C17B74A, instance, 0}; };
    const auto gzps = [&](std::uint32_t instance, std::map<std::string, std::string> p) {
        return catalogPart(key(0xEBCF3E27, instance), std::move(p));
    };
    OutfitCatalog catalog;
    catalog.parts = {gzps(0x55, {{"age", "16"}, {"gender", "1"}, {"outfit", "1"}, {"category", "39"}, {"flags", "11"}, {"version", "2"},
                                 {"family", "0acee78a"}, {"hairtone", "5"}}),
                     gzps(0x9C, {{"age", "16"}, {"gender", "1"}, {"outfit", "1"}, {"category", "856"}, {"flags", "9"},
                                 {"family", "0acee78a"}, {"hairtone", "5"}})};
    catalog.hairTones = {catalogPart(key(0x8C1580B5, 1), {{"age", "127"}, {"gender", "3"}, {"family", "5"}})};
    AgeData outfit;
    outfit.properties = {{"age", "16"}, {"gender", "1"}, {"species", "1"}, {"validparts", "996"}};
    outfit.lists[0x10001] = {key(0xEBCF3E27, 0x55)};
    OutfitRandom random(1);
    const auto made = makeLook({0x10, 1, 1}, {outfit}, catalog, random);
    const auto hair = [&](std::uint32_t category) {
        const auto it = made.data.lists.find(category << 16 | 1);
        return it == made.data.lists.end() || it->second.empty() ? 0u : it->second.front().instance;
    };
    CHECK(hair(1) == 0x55 && hair(0x20) == 0x55 && hair(0x1000) == 0x55);
    CHECK(hair(8) == 0x9C && hair(0x10) == 0x9C && hair(0x40) == 0x9C && hair(0x100) == 0x9C && hair(0x200) == 0x9C);
    CHECK(hair(0x400) == 0 && hair(0x800) == 0);
    CHECK(std::none_of(made.problems.begin(), made.problems.end(), [](const std::string& p) { return p.find("hair") != std::string::npos; }));
}

// Change Outfit picks among an outfit object's age data those of the Sim's age and gender (or of
// none), one drawn from the Sim's GUID when there are several, and puts on what its lock names.
void outfitsArePickedAndPutOn() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const auto outfit = [&](const char* age, const char* gender, std::uint32_t part) {
        AgeData d;
        d.properties = {{"age", age}, {"gender", gender}, {"validparts", "992"}};
        d.lists[0x10008] = {key(part)};
        return d;
    };
    const std::vector<AgeData> outfits = {outfit("8", "1", 1), outfit("2", "2", 2), outfit("8", "1", 3), outfit("0", "0", 4)};
    CHECK(pickOutfit(outfits, 4, 2, 7) == &outfits[3]);  // only the one of no age and gender fits a teen male
    const std::vector<AgeData> adultOnly = {outfits[0]};
    CHECK(pickOutfit(adultOnly, 4, 1, 7) == nullptr);
    // Three fit an adult female: the draw from the GUID picks the same one each time.
    const AgeData* first = pickOutfit(outfits, 8, 1, 0x51515151);
    CHECK(first != nullptr && first != &outfits[1] && pickOutfit(outfits, 8, 1, 0x51515151) == first);
    AgeData sim;
    sim.properties = {{"age", "8"}, {"gender", "1"}};
    sim.lists[0x10004] = {key(10)};
    sim.lists[0x10010] = {key(11)};
    sim.lists[0x80008] = {key(12)};
    CHECK(putOn(sim, outfits[0]).empty());
    CHECK(sim.lists.at(0x10008).front().instance == 1 && !sim.lists.contains(0x10004) && !sim.lists.contains(0x10010));
    CHECK(sim.lists.at(0x80008).front().instance == 12);
    // A face lock (bit 8) puts on the outfit's faces where it has them, but not in the bare skin outfit.
    AgeData villain;
    villain.properties = {{"age", "8"}, {"gender", "2"}, {"validparts", "4294967295"}};
    villain.lists[0x10002] = {key(20), key(21), key(22)};
    villain.lists[0x800002] = {key(23)};
    AgeData charlatan;
    charlatan.lists[0x10002] = {key(30)};
    charlatan.lists[0x800002] = {key(31)};
    charlatan.lists[0x80002] = {key(32)};
    putOn(charlatan, villain);
    CHECK(charlatan.lists.at(0x10002).size() == 3 && charlatan.lists.at(0x10002)[2].instance == 22);
    CHECK(charlatan.lists.at(0x800002).front().instance == 31 && charlatan.lists.at(0x80002).front().instance == 32);
}

// A townie made onto a lot gets the outfits the game's check gives it: a coat drawn among those it
// may wear, the everyday hair and face in it, categories 2 and 4 emptied and the bare skin outfit
// picked, while outfits that fit stay as they are. An unknown hair colour turns grey for an elder.
void neighborOutfitsAreChecked() {
    using namespace ts2::scene;
    const std::string brown = "00000002-0000-0000-0000-000000000000";
    const auto piece = [&](std::uint32_t instance, std::uint32_t parts, std::uint32_t category, std::uint32_t gender, std::uint32_t flags) {
        CatalogPart p;
        p.key = {0xEBCF3E27, 0x2C17B74A, instance, 0};
        p.age = 0x08;
        p.gender = gender;
        p.parts = parts;
        p.category = category;
        p.flags = flags;
        p.skinTone = catalogGuid("");
        p.hairTone = catalogGuid("");
        return p;
    };
    OutfitCatalog catalog;
    catalog.parts = {piece(1, 0x01, 0x01, 1, 0),     piece(2, 0x04, 0x01, 1, 0),   piece(3, 0x10, 0x01, 1, 0),
                     piece(4, 0x08, 0x1000, 1, 0x01), piece(5, 0x08, 0x1000, 2, 0), piece(6, 0x08, 0x1000, 1, 0x04),
                     piece(7, 0x02, 0x80, 1, 0),     piece(8, 0x08, 0x08, 1, 0)};
    CatalogPart tone;
    tone.family = catalogGuid(brown);
    catalog.hairTones = {tone};
    AgeData sim;
    sim.properties = {{"age", "8"}, {"gender", "1"}, {"species", "1"}, {"haircolor", brown}, {"skincolor", brown}};
    const auto key = [](std::uint32_t instance) { return ts2::scenegraph::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    const ts2::scenegraph::Link face{0xEBCF3E27, 0x2C17B74A, 0x99, 0};
    sim.lists[0x01 << 16 | 0x01] = {key(1)};
    sim.lists[0x01 << 16 | 0x02] = {face};
    sim.lists[0x01 << 16 | 0x04] = {key(2)};
    sim.lists[0x01 << 16 | 0x10] = {key(3)};
    sim.lists[0x02 << 16 | 0x01] = {key(1)};
    sim.lists[0x08 << 16 | 0x01] = {key(1)};
    sim.lists[0x08 << 16 | 0x02] = {face};
    sim.lists[0x08 << 16 | 0x08] = {key(8)};
    OutfitRandom random(1);
    checkNeighborOutfits(sim, catalog, random, nullptr);
    const auto list = [&](std::uint32_t category, std::uint32_t part) {
        const auto it = sim.lists.find(category << 16 | part);
        return it != sim.lists.end() ? it->second : std::vector<ts2::scenegraph::Link>{};
    };
    CHECK((list(0x1000, 0x08) == std::vector{key(6)}));
    CHECK((list(0x1000, 0x01) == std::vector{key(1)}) && (list(0x1000, 0x02) == std::vector{face}));
    CHECK((list(0x01, 0x04) == std::vector{key(2)}) && (list(0x08, 0x08) == std::vector{key(8)}));
    CHECK(list(0x02, 0x01).empty());
    CHECK((list(0x80, 0x02) == std::vector{key(7)}));

    AgeData elder;
    elder.properties = {{"age", "16"}, {"gender", "1"}, {"species", "1"}, {"haircolor", "00000009-0000-0000-0000-000000000000"}};
    checkNeighborOutfits(elder, catalog, random, nullptr);
    CHECK(elder.properties["haircolor"] == "00000005-0000-0000-0000-000000000000");

    catalog.parts.push_back(piece(9, 0x04, 0x01, 1, 0x01));
    catalog.parts.push_back(piece(10, 0x08, 0x08, 1, 0x01));
    sim.lists[0x01 << 16 | 0x04] = {key(9), key(2)};
    sim.lists[0x08 << 16 | 0x08] = {key(10)};
    checkNeighborOutfits(sim, catalog, random, nullptr);
    CHECK((list(0x01, 0x04) == std::vector{key(9), key(2)}) && (list(0x08, 0x08) == std::vector{key(10)}));
    const auto withoutPiece9 = [](const std::vector<ts2::scenegraph::Link>& pieces) {
        return std::none_of(pieces.begin(), pieces.end(), [](const auto& l) { return l.instance == 9; });
    };
    checkNeighborOutfits(sim, catalog, random, nullptr, nullptr, withoutPiece9);
    CHECK((list(0x01, 0x04) == std::vector{key(2)}) && (list(0x01, 0x10) == std::vector{key(3)}) && (list(0x08, 0x08) == std::vector{key(10)}));
    checkNeighborOutfits(sim, catalog, random, nullptr, nullptr, [](const auto&) { return false; });
    CHECK((list(0x01, 0x04) == std::vector{key(2)}) && (list(0x08, 0x08) == std::vector{key(8)}));
}

// Plan Outfit's rack holds the household wardrobe's pieces that fit the Sim and the category, by
// tab in wardrobe order. OK gives the Sim a body, or a top and bottom, in that category, and is
// treated as Cancel when nothing changed.
void outfitsArePlanned() {
    using namespace ts2::scene;
    const auto key = [](std::uint32_t instance) { return sg::Link{0xEBCF3E27, 0x2C17B74A, instance, 0}; };
    OutfitCatalog catalog;
    const auto piece = [&](std::uint32_t instance, std::uint32_t parts, std::uint32_t age, std::uint32_t category, const char* skin = "") {
        CatalogPart p;
        p.key = key(instance);
        p.age = age;
        p.gender = 2;
        p.parts = parts;
        p.category = category;
        p.skinTone = catalogGuid(skin);
        catalog.parts.push_back(p);
    };
    const char* kSkin = "00000002-0000-0000-0000-000000000000";
    piece(1, 0x04, 0x08, 0x08);  // a formal top
    piece(2, 0x10, 0x48, 0x09);  // a bottom for everyday and formal
    piece(3, 0x08, 0x08, 0x01);  // an everyday body
    piece(4, 0x08, 0x08, 0);     // a body of any category
    piece(5, 0x08, 0x04, 0x08);  // a teen's body
    piece(6, 0x0C, 0x08, 0x08);  // a top with a body goes with the tops
    piece(7, 0x08, 0x08, 0x08, "00000003-0000-0000-0000-000000000000");  // another skin's
    piece(8, 0x08, 0x08, 0x08, kSkin);
    const auto ids = [](const std::vector<sg::Link>& keys) {
        std::vector<std::uint32_t> out;
        for (const auto& k : keys) {
            out.push_back(k.instance);
        }
        return out;
    };
    using Ids = std::vector<std::uint32_t>;
    std::vector<sg::Link> wardrobe;
    for (std::uint32_t i = 1; i <= 9; ++i) {
        wardrobe.push_back(key(i));  // 9 isn't in the catalog
    }
    AgeData sim;
    sim.properties = {{"age", "8"}, {"gender", "2"}, {"species", "1"}, {"skincolor", kSkin}};
    const auto rack = outfitRack(catalog, wardrobe, sim, 0x08);
    CHECK(ids(rack.tops) == (Ids{1, 6}));
    CHECK(ids(rack.bottoms) == (Ids{2}));
    CHECK(ids(rack.bodies) == (Ids{4, 8}));
    // Formal for adult males: tops 1 and 6 times bottom 2, plus bodies 4, 7 and 8 (tones aren't looked at).
    CHECK(wardrobeOutfitCount(catalog, wardrobe, 0x08, 0x02, 0x08) == 5);
    CHECK(wardrobeOutfitCount(catalog, wardrobe, 0x08, 0x01, 0x08) == 0);  // nothing for females
    CHECK(wardrobeOutfitCount(catalog, wardrobe, 0xFFFFFFFF, 0xFFFFFFFF, 0x08) == 6);  // the teen's body too
    sim.lists[0x80001] = {key(20)};  // hair
    sim.lists[0x80002] = {key(21)};  // face
    sim.lists[0x80008] = {key(4)};
    sim.lists[0x10008] = {key(3)};
    // The outfit it wears changes nothing, though its body isn't in the wardrobe.
    sim.lists[0x80008] = {key(30)};
    CHECK(wornOutfit(sim, 0x08).size() == 3 && ids(wornOutfit(sim, 0x08).at(0x08)) == (Ids{30}));
    CHECK(!wearPlannedOutfit(sim, 0x08, wornOutfit(sim, 0x08)) && ids(sim.lists.at(0x80008)) == (Ids{30}));
    sim.lists[0x80008] = {key(4)};
    const auto planned = plannedOutfit(sim, 0x08, {key(1), key(2), std::nullopt});
    CHECK(planned.size() == 4 && ids(planned.at(0x04)) == (Ids{1}) && ids(planned.at(0x10)) == (Ids{2}));
    CHECK(ids(planned.at(0x01)) == (Ids{20}) && !planned.contains(0x08));
    CHECK(!wearPlannedOutfit(sim, 0x08, plannedOutfit(sim, 0x08, {std::nullopt, std::nullopt, key(4)})));
    CHECK(wearPlannedOutfit(sim, 0x08, planned));
    CHECK(!sim.lists.contains(0x80008) && ids(sim.lists.at(0x80004)) == (Ids{1}));
    CHECK(ids(sim.lists.at(0x80001)) == (Ids{20}) && ids(sim.lists.at(0x10008)) == (Ids{3}));

    // Bought clothes: a body takes the place of the top and bottom, a top only that of a body.
    CHECK(wearBoughtClothes(sim.lists, 0x08, {key(4)}, catalog));
    CHECK(ids(sim.lists.at(0x80008)) == (Ids{4}) && !sim.lists.contains(0x80004) && !sim.lists.contains(0x80010));
    CHECK(wearBoughtClothes(sim.lists, 0x08, {key(1)}, catalog));
    CHECK(ids(sim.lists.at(0x80004)) == (Ids{1}) && !sim.lists.contains(0x80008) && !sim.lists.contains(0x80010));
    CHECK(wearBoughtClothes(sim.lists, 0x08, {key(2)}, catalog) && ids(sim.lists.at(0x80004)) == (Ids{1}));
    CHECK(!wearBoughtClothes(sim.lists, 0x08, {key(6), key(9)}, catalog));  // two parts at once, not in the catalog
    CHECK(ids(sim.lists.at(0x10008)) == (Ids{3}) && ids(sim.lists.at(0x80001)) == (Ids{20}));
}

void cartsNeedSomethingToGoWith() {
    constexpr std::uint32_t kEveryday = 1, kSwimwear = 8, kTop = 4, kBody = 8, kBottom = 0x10, kFemale = 1, kMale = 2;
    constexpr std::uint32_t kTeen = 4, kAdult = 8, kAdultAndYoungAdult = 0x48;
    ts2::scene::OutfitCatalog catalog;
    const auto piece = [&](std::uint32_t instance, std::uint32_t parts, std::uint32_t age, std::uint32_t gender, std::uint32_t category) {
        ts2::scene::CatalogPart part;
        part.key = {0xEBCF3E27, 1, instance, 0};
        part.parts = parts;
        part.age = age;
        part.gender = gender;
        part.category = category;
        catalog.parts.push_back(part);
        return part.key;
    };
    const auto top = piece(1, kTop, kAdultAndYoungAdult, kFemale, kEveryday);
    const auto bottom = piece(2, kBottom, kAdult, kFemale, kEveryday);
    const auto manBottom = piece(3, kBottom, kAdult, kMale, kEveryday);
    const auto teenBottom = piece(4, kBottom, kTeen, kFemale, kEveryday);
    const auto swimBottom = piece(5, kBottom, kAdult, kFemale, kSwimwear);
    const auto body = piece(6, kBody, kAdult, kFemale, kEveryday);
    const auto makes = [&](const std::vector<sg::Link>& wardrobe, const std::vector<sg::Link>& cart) {
        return ts2::scene::cartMakesOutfits(catalog, wardrobe, cart, kEveryday);
    };
    CHECK(makes({}, {top, bottom}) && makes({bottom}, {top}) && makes({top}, {bottom}) && makes({}, {body}));
    CHECK(!makes({}, {top}) && !makes({}, {bottom}) && !makes({body}, {top}));
    CHECK(!makes({manBottom, teenBottom, swimBottom}, {top}));
    CHECK(!makes({}, {top, bottom, manBottom}));  // the man's has no top
}

// Jewelry is kept outfit by outfit, one piece a bin, and a piece shows in the outfits that list it.
void jewelryPerOutfit() {
    using namespace ts2::scene;
    constexpr std::uint32_t kEveryday = 0x01, kFormal = 0x20, kUniform = 0x400, kRing = 0x3A, kEarring = 0x32;
    const auto key = [](std::uint32_t instance) { return ts2::scenegraph::Link{0x0C1FE246, 0x10, instance, 0}; };
    OutfitCatalog catalog;
    const auto piece = [&](std::uint32_t instance, std::uint32_t subtype, std::uint32_t bin, const char* family) {
        CatalogPart p;
        p.key = key(instance);
        p.subtype = subtype;
        p.bin = bin;
        p.family = family;
        p.category = 0x137F;
        catalog.faceOverlays.push_back(p);
    };
    piece(1, 8, kEarring, "aa");
    piece(2, 8, kEarring, "bb");
    piece(3, 8, kRing, "cc");
    piece(4, 5, 0xF, "dd");  // glasses

    AgeData sim;
    sim.lists[kUniform << 16 | 0x20] = {key(1)};
    sim.lists[kEveryday << 16 | 0x08] = {key(9)};
    auto lists = jewelryLists(sim);
    CHECK(lists.size() == 1 && lists.contains(kUniform));
    wearJewelry(lists, catalog, kJewelryOutfits, kEarring, key(1));
    wearJewelry(lists, catalog, kFormal, kRing, key(3));
    wearJewelry(lists, catalog, kFormal, kEarring, key(2));  // in place of the first earring
    CHECK(lists.at(kFormal) == std::vector({key(3), key(2)}) && lists.at(kEveryday) == std::vector({key(1)}));
    CHECK(!lists.contains(0x80) && !lists.contains(0x800));

    const auto worn = wornJewelry(catalog, lists);
    CHECK(worn.size() == 3 && worn[0].family == "aa" && worn[0].outfits == ((kJewelryOutfits & ~kFormal) | kUniform));
    CHECK(worn[1].family == "cc" && worn[1].outfits == kFormal && worn[2].family == "bb" && worn[2].outfits == kFormal);
    CHECK(withoutJewelry(catalog, {"dd", "aa", "ee"}) == std::vector<std::string>({"dd", "ee"}));

    CHECK(setJewelryLists(sim, lists) && !setJewelryLists(sim, lists));
    CHECK(sim.lists.at(kFormal << 16 | 0x20) == std::vector({key(3), key(2)}));
    // Taking it all off leaves the uniform's list and the clothes alone.
    wearJewelry(lists, catalog, kJewelryOutfits, kEarring, std::nullopt);
    wearJewelry(lists, catalog, kJewelryOutfits, kRing, std::nullopt);
    CHECK(lists.size() == 1 && setJewelryLists(sim, lists));
    CHECK(sim.lists.size() == 2 && sim.lists.contains(kUniform << 16 | 0x20) && sim.lists.contains(kEveryday << 16 | 0x08));
}

// A face template's vertices take the place of the base face's at their texture coordinates, while
// the hair and neck stay where the base has them.
void faceTemplatesMoveTheFace() {
    auto element = [](std::uint32_t identity, std::uint32_t format, const std::vector<float>& values) {
        sg::Element e;
        e.identity = identity;
        e.blockFormat = format;
        e.count = static_cast<std::uint32_t>(values.size() / (format + 1));
        for (float v : values) {
            const auto bits = std::bit_cast<std::uint32_t>(v);
            for (int i = 0; i < 4; ++i) {
                e.data.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
            }
        }
        return e;
    };
    auto mesh = [&](const std::vector<float>& positions, const std::vector<float>& uv) {
        sg::Mesh m;
        m.elements.push_back(element(sg::kPositions, 2, positions));
        m.elements.push_back(element(sg::kTextureCoordinates, 1, uv));
        sg::ElementLink link;
        link.elements = {0, 1};
        link.vertexCount = static_cast<std::uint32_t>(uv.size() / 2);
        m.links.push_back(link);
        sg::Group g;
        g.primitive = sg::kTriangleList;
        g.indices = {0, 1, 2};
        m.groups.push_back(g);
        return m;
    };
    auto base = mesh({0, 0, 0, 1, 0, 0, 0, 1, 0}, {0, 0, 1, 0, 0, 1});
    const auto from = mesh({5, 5, 5, 7, 7, 7}, {1, 0, 0, 1});
    ts2::scene::FaceMasks masks;
    masks["hairneck"] = {{0, 1, 1}};
    ts2::scene::applyFaceTemplate(base, from, masks);
    CHECK(sg::vertexFloats(base, base.links[0], sg::kPositions) == std::vector<float>({0, 0, 0, 5, 5, 5, 0, 1, 0}));
}

// A model's resource node leads to its shape, geometry node, mesh, material and texture.
void modelsAreBuiltFromTheirResources() {
    const auto root = testres::gameFolder("neots2-builder-test", testres::squareModel("square"));
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("square", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& scene = builder.scene();
            const auto& mesh = scene.meshes[static_cast<std::size_t>(model)];
            CHECK(mesh.primitives.size() == 1);
            if (mesh.primitives.size() == 1) {
                const auto& p = mesh.primitives[0];
                CHECK(p.group == "square" && p.positions.size() == 12 && p.indices.size() == 6 && p.uvs.size() == 8);
                CHECK(p.material >= 0);
                if (p.material >= 0) {
                    const auto& m = scene.materials[static_cast<std::size_t>(p.material)];
                    CHECK(m.image >= 0 && static_cast<std::size_t>(m.image) < scene.images.size());
                    CHECK(m.image >= 0 && scene.images[static_cast<std::size_t>(m.image)].width == 2);
                }
            }
        }
        CHECK(builder.model("square", {}) == model);  // built once, then shared
        CHECK(builder.model("nothing", {}) == -1 && builder.missingModels == 1);
    }
    std::filesystem::remove_all(root);
}

// A model's morph streams come with its primitives: each vertex's delta and the morph its target index
// names, the model's empty pair taking none. The mesh lists the morphs by blend group and name.
void modelsKeepTheirMorphs() {
    auto resources = testres::squareModel("square");
    testres::MeshMorph morph;
    morph.positionDeltas = {0, 0, 0.5f, 0, 0, 1, 0, 0, 0, 0, 0, 0};
    morph.indices = {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    morph.pairs = {{"", ""}, {"FaceBlends", "Y_Nose"}};
    resources[3].data = testres::mesh("square_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, &morph);
    const auto root = testres::gameFolder("neots2-builder-morph-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("square", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(model)];
            CHECK(mesh.morphs.size() == 1 && mesh.morphs[0].group == "faceblends" && mesh.morphs[0].name == "y_nose");
            const auto& p = mesh.primitives.front();
            using P = ts2::scene::Primitive;
            CHECK(p.morphs.size() == 4 * P::kMorphStreams && p.morphs[0] == 0 && p.morphs[1] == P::kNoMorph && p.morphs[4] == P::kNoMorph);
            CHECK(p.positionDeltas.size() == 4 * P::kMorphStreams * 3 && p.positionDeltas[2] == 0.5f && p.positionDeltas[14] == 0);
        }
    }
    std::filesystem::remove_all(root);
}

// A lot imposter's resource node as the game saves it: the root, a transform moving an object to
// (12, 34, 1.5) turned a quarter, and under it the object's model node with its colour choice.
std::vector<std::uint8_t> imposterResourceNode() {
    constexpr std::uint32_t kResourceNodeBlock = 0xE519C933, kTransformBlock = 0x65246462, kDataListBlock = 0x6A836D56;
    testres::Bytes b;
    testres::container(b, {testres::keyOf(testres::kCres, "treeWillowLOD90_cres")},
                       {kResourceNodeBlock, kTransformBlock, kResourceNodeBlock, kDataListBlock});
    auto header = [&](const std::string& className, std::uint32_t id, std::uint32_t version) {
        b.text(className);
        b.u32(id);
        b.u32(version);
    };
    auto graphNode = [&](const std::string& nodeName, const std::vector<std::uint32_t>& extensions) {
        header("cObjectGraphNode", 0, 4);
        b.u32(static_cast<std::uint32_t>(extensions.size()));
        for (const auto e : extensions) {
            b.u8(1);
            b.u8(0);
            b.u32(e);
        }
        b.text(nodeName);
    };
    auto compositionTree = [&](const std::string& nodeName, const std::vector<std::uint32_t>& children) {
        header("cCompositionTreeNode", 0, 11);
        graphNode(nodeName, {});
        b.u32(static_cast<std::uint32_t>(children.size()));
        for (const auto c : children) {
            b.u8(1);
            b.u8(0);
            b.u32(c);
        }
    };
    header("cResourceNode", kResourceNodeBlock, 7);
    b.u8(1);
    testres::sgResource(b, "N001_Lot11!imposter_cres");
    compositionTree("imposter", {1});
    header("cTransformNode", kTransformBlock, 7);
    compositionTree("", {2});
    for (const float v : {12.0f, 34.0f, 1.5f, 0.0f, 0.0f, 0.70710678f, 0.70710678f}) {
        b.f32(v);
    }
    b.u32(0x7FFFFFFF);
    header("cResourceNode", kResourceNodeBlock, 7);
    b.u8(0);
    graphNode("treeWillowLOD90_cres", {3});
    b.u8(1);
    b.u8(1);
    b.u8(1);
    b.u32(0);  // the container's link 0
    header("cDataListExtension", kDataListBlock, 1);
    header("cExtension", 0, 3);
    b.u8(7);  // a list
    b.text("DesignModes");
    b.u32(1);
    b.u8(6);  // a string: the subset, then its material
    b.text("leavesLOD90");
    b.text("treewillow_leavesLOD90_autumn");
    return b.out;
}

// A lot imposter's objects are read from its resource node: each model node with the transforms
// above it, its name without "_cres" and its colour choices.
void imposterObjectsComeFromItsResourceNode() {
    const auto data = imposterResourceNode();
    const auto tree = sg::parseResourceNode(data);
    CHECK(tree.nodes.size() == 4 && tree.nodes[2].kind == sg::SceneNode::Kind::ModelRef && tree.nodes[3].kind == sg::SceneNode::Kind::DataList);
    const auto bytes = testres::package({{testres::keyOf(testres::kCres, "N001_Lot11!imposter_cres"), data}});
    ts2::dbpf::Package package(bytes);
    std::vector<std::string> warnings;
    const auto objects = ts2::scene::readImposterObjects(package, warnings);
    CHECK(objects.size() == 1 && warnings.empty());
    if (objects.size() == 1) {
        const auto& o = objects[0];
        CHECK(o.model == "treeWillowLOD90");
        CHECK(o.overrides.size() == 1 && o.overrides[0].group == "leavesLOD90" && o.overrides[0].material == "treewillow_leavesLOD90_autumn");
        float p[3] = {1, 0, 0};
        o.place.apply(p, true);
        CHECK(std::abs(p[0] - 12) < 1e-4f && std::abs(p[1] - 35) < 1e-4f && std::abs(p[2] - 1.5f) < 1e-4f);
    }
}

// A mirror's model as the game ships it: the root, its reflection camera's node (which holds a
// transform of its own), then the frame's transform node lifted 1.3.
// With a plane, the camera is laid out as the game's frosted club mirror has it: its glass is block 2
// and the plane follows its render settings and target name.
std::vector<std::uint8_t> mirrorResourceNode(std::optional<std::array<float, 4>> plane = std::nullopt) {
    constexpr std::uint32_t kResourceNodeBlock = 0xE519C933, kTransformBlock = 0x65246462, kViewerBlock = 0x0C152B8E;
    testres::Bytes b;
    testres::container(b, {}, {kResourceNodeBlock, kViewerBlock, kTransformBlock});
    auto header = [&](const std::string& className, std::uint32_t id, std::uint32_t version) {
        b.text(className);
        b.u32(id);
        b.u32(version);
    };
    auto compositionTree = [&](const std::string& nodeName, const std::vector<std::uint32_t>& children) {
        header("cCompositionTreeNode", 0, 11);
        header("cObjectGraphNode", 0, 4);
        b.u32(0);
        b.text(nodeName);
        b.u32(static_cast<std::uint32_t>(children.size()));
        for (const auto c : children) {
            b.u8(1);
            b.u8(0);
            b.u32(c);
        }
    };
    auto transform = [&](const std::string& nodeName, float lift) {
        header("cTransformNode", kTransformBlock, 7);
        compositionTree(nodeName, {});
        for (const float v : {0.0f, 0.0f, lift, 0.0f, 0.0f, 0.0f, 1.0f}) {
            b.f32(v);
        }
        b.u32(0x7FFFFFFF);
    };
    header("cResourceNode", kResourceNodeBlock, 7);
    b.u8(1);
    testres::sgResource(b, "mirror_cres");
    compositionTree("mirror", {1, 2});
    header("cViewerRefNodeRecursive", kViewerBlock, 1);
    header("cViewerRefNodeBase", 0, plane ? 5 : 1);
    header("cRenderableNode", 0, 5);
    header("cBoundedNode", 0, 5);
    transform("mirror_camera", 0);
    if (plane) {
        b.u16(0x0101);
        b.u32(1);
        b.text("Practical");
        b.u32(0);
        b.u8(1);
        b.u8(1);
        b.text("screenreflection");
        b.u8(1);
        b.u8(1);
        b.u8(0);
        b.u32(2);
        for (const float v : *plane) {
            b.f32(v);
        }
        b.u32(7);
    } else {
        b.text("screenreflection");
    }
    transform("root_trans", 1.3f);
    return b.out;
}

// A camera's node is read past its own transform, so the node after it keeps its index and place.
void aCameraNodeKeepsTheNodesAfterIt() {
    const auto tree = sg::parseResourceNode(mirrorResourceNode());
    CHECK(tree.nodes.size() == 3);
    if (tree.nodes.size() == 3) {
        CHECK(tree.nodes[1].kind == sg::SceneNode::Kind::ViewerRef && tree.nodes[1].name == "mirror_camera");
        CHECK(tree.nodes[2].kind == sg::SceneNode::Kind::Transform && tree.nodes[2].name == "root_trans" && tree.nodes[2].translation[2] == 1.3f);
    }
}

// A mirror camera's plane is read with the glass node it names, its normal made unit length. One
// with no direction gives none, and the node after it is still read.
void aMirrorCameraKeepsItsPlane() {
    const auto tree = sg::parseResourceNode(mirrorResourceNode(std::array<float, 4>{0, 2, 0, -1}));
    CHECK(tree.nodes.size() == 3);
    if (tree.nodes.size() == 3) {
        const auto& reflection = tree.nodes[1].reflection;
        CHECK(reflection && reflection->glass == 2);
        CHECK(reflection && reflection->plane == (std::array<float, 4>{0, 1, 0, -0.5f}));
        CHECK(tree.nodes[2].name == "root_trans");
    }
    const auto flat = sg::parseResourceNode(mirrorResourceNode(std::array<float, 4>{0, 0, 0, 1}));
    CHECK(flat.nodes.size() == 3 && !flat.nodes[1].reflection && flat.nodes[2].name == "root_trans");
    CHECK(!sg::parseResourceNode(mirrorResourceNode()).nodes[1].reflection);
}

namespace {

// A float from its bits, as the game's files store it.
float bits(std::uint32_t b) { return std::bit_cast<float>(b); }

// Header, composition tree and transform writers for hand-made resource nodes.
struct NodeWriter {
    testres::Bytes& b;
    void header(const std::string& className, std::uint32_t id, std::uint32_t version) {
        b.text(className);
        b.u32(id);
        b.u32(version);
    }
    void tree(const std::string& nodeName, const std::vector<std::uint32_t>& children) {
        header("cCompositionTreeNode", 0, 11);
        header("cObjectGraphNode", 0, 4);
        b.u32(0);
        b.text(nodeName);
        b.u32(static_cast<std::uint32_t>(children.size()));
        for (const auto c : children) {
            b.u8(1);
            b.u8(0);
            b.u32(c);
        }
    }
    void transform(const std::string& nodeName, const std::array<float, 7>& place) {
        header("cTransformNode", 0x65246462, 7);
        tree(nodeName, {});
        for (const float v : place) {
            b.f32(v);
        }
        b.u32(0x7FFFFFFF);
    }
};

// The adult hair picture camera as the game's file has it: its place, then its lens among the values
// after its render group.
std::vector<std::uint8_t> pictureCameraNode() {
    constexpr std::uint32_t kResourceNodeBlock = 0xE519C933, kViewerBlock = 0xDCA76DBB;
    testres::Bytes b;
    testres::container(b, {}, {kResourceNodeBlock, kViewerBlock});
    NodeWriter w{b};
    w.header("cResourceNode", kResourceNodeBlock, 7);
    b.u8(1);
    testres::sgResource(b, "camera_cres");
    w.tree("camera_cres", {1});
    w.header("cViewerRefNode", kViewerBlock, 14);
    w.header("cViewerRefNodeBase", 0, 5);
    w.header("cRenderableNode", 0, 5);
    w.header("cBoundedNode", 0, 5);
    w.transform("thumbnail", {bits(0x3EA4B519), bits(0x3F2DF33E), bits(0x3FE278B8), bits(0x3C16EAA3), bits(0xBCB3084D), bits(0x3F79D17A),
                              bits(0x3E5E59A2)});
    b.u16(0x0100);
    b.u32(1);
    b.text("Practical");
    for (int i = 0; i < 41; ++i) {
        b.u8(i == 4 || i == 40 ? 1 : 0);
    }
    for (const float v : {0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, bits(0x3C23D70A), 1000.0f, 1.0f, 0.0f, 1.0f, bits(0x3F291D96)}) {
        b.f32(v);
    }
    return b.out;
}

// A light rig of light nodes: the key light where the game's rig has it, a light from below, a fill and the ambient.
std::vector<std::uint8_t> pictureLightRig() {
    constexpr std::uint32_t kResourceNodeBlock = 0xE519C933, kLightBlock = 0x253D2018;
    testres::Bytes b;
    testres::container(b, {}, {kResourceNodeBlock, kLightBlock, kLightBlock, kLightBlock, kLightBlock});
    NodeWriter w{b};
    w.header("cResourceNode", kResourceNodeBlock, 7);
    b.u8(1);
    testres::sgResource(b, "rig_cres");
    w.tree("rig_cres", {1, 2, 3, 4});
    auto light = [&](const std::string& name, const std::array<float, 7>& place) {
        w.header("cLightRefNode", kLightBlock, 10);
        w.header("cRenderableNode", 0, 5);
        w.header("cBoundedNode", 0, 5);
        w.transform(name, place);
    };
    light("casthumb_key", {0, 0, 6, bits(0xBE9DBF72), bits(0x3EB534D1), bits(0x3F2D2841), bits(0x3F115602)});
    light("casthumb_z", {0, 0, 0.16f, 0, 1, 0, 0});
    light("casthumb_fill", {0, 0, 4, 0, 0, 0, 1});
    light("casthumb_ambient", {0, 0, -3, 0, 0, 0, 1});
    return b.out;
}

} // namespace

// A part picture's camera comes from its camera node and its lights from the light rig, with the
// light files' intensities over the rig's own. The adult hair camera and key light give the view
// and light the game draws hair pictures with.
void partPicturesUseTheirCameraAndLights() {
    using namespace ts2::scene;
    const auto camera = sg::parseResourceNode(pictureCameraNode());
    const auto rig = sg::parseResourceNode(pictureLightRig());
    CHECK(camera.nodes.size() == 2 && camera.nodes[1].kind == sg::SceneNode::Kind::ViewerRef && camera.nodes[1].lens);
    std::vector<sg::LightResource> lights(4);
    lights[0] = {"cDirectionalLight", "casthumb_key", 0.075f, 1, {1, bits(0x3F7F0DE6), bits(0x3F71EB85)}};
    lights[1] = {"cDirectionalLight", "casthumb_z", 0.8f, 1, {0.46f, 0.63f, 0.83f}};
    lights[2] = {"cDirectionalLight", "casthumb_fill", 0.05f, 1, {0.85f, 0.91f, 1}};
    lights[3] = {"cAmbientLight", "casthumb_ambient", 0.2f, 1, {1, 1, 1}};
    const auto files = ts2::content::readLightingText("lightAttribOverride CASThumb_key intensity 0.99\n"
                                                      "lightAttribOverride CASThumb_fill intensity 0\n"
                                                      "lightAttribOverride CASThumb_ambient intensity 0.225\n");
    const auto view = pictureView(camera, rig, lights, files);
    CHECK(view.has_value());
    if (!view) {
        return;
    }
    auto near = [](float a, float b) { return std::fabs(a - b) < 2e-5f; };
    // The game's view: its rows are the camera's right, ahead and up, and its last column takes the
    // eye to the camera's origin.
    const std::array<float, 3> right{-0.90553f, 0.42339f, 0.02747f}, ahead{-0.42419f, -0.90475f, -0.03865f}, up{0.00849f, -0.04665f, 0.99888f};
    std::array<float, 3> look{};
    for (int i = 0; i < 3; ++i) {
        look[i] = view->target[i] - view->eye[i];
    }
    float origin[3] = {};
    for (int i = 0; i < 3; ++i) {
        origin[0] -= right[i] * view->eye[i];
        origin[1] -= ahead[i] * view->eye[i];
        origin[2] -= up[i] * view->eye[i];
    }
    CHECK(near(look[0], ahead[0]) && near(look[1], ahead[1]) && near(look[2], ahead[2]));
    CHECK(near(view->up[0], up[0]) && near(view->up[1], up[1]) && near(view->up[2], up[2]));
    CHECK(near(origin[0], -0.04499f) && near(origin[1], 0.81962f) && near(origin[2], -1.73835f));
    // About 37.8 degrees from top to bottom, from a hundredth to a thousand.
    CHECK(near(view->fovY, 0.66061f) && near(view->nearPlane, 0.01f) && view->farPlane == 1000);
    // The key light at the game's intensity, toward it in the camera's space as the game lights.
    CHECK(view->lighting.lights.size() == 1 && near(view->lighting.ambient[0], 0.225f) && view->lighting.thumbnailScale == 0.4f);
    if (view->lighting.lights.size() == 1) {
        const auto& key = view->lighting.lights[0];
        float c[3] = {};
        for (int i = 0; i < 3; ++i) {
            c[0] += right[i] * key.direction[i];
            c[1] += ahead[i] * key.direction[i];
            c[2] += up[i] * key.direction[i];
        }
        CHECK(near(c[0], 0.37973f) && near(c[1], -0.76497f) && near(c[2], 0.52022f));
        CHECK(near(key.color[0], 0.99f) && near(key.color[1], 0.98634f) && near(key.color[2], 0.93555f));
    }
    // A directional light resource holds its intensity, specular and colour.
    testres::Bytes l;
    testres::container(l, {}, {0xC9C81BA3});
    NodeWriter lw{l};
    lw.header("cDirectionalLight", 0, 1);
    lw.header("cStandardLightBase", 0, 11);
    testres::sgResource(l, "key_lght");
    lw.header("cLightT", 0, 1);
    testres::sgResource(l, "key_lght");
    lw.header("cReferentNode", 0, 1);
    lw.header("cObjectGraphNode", 0, 4);
    l.u32(0);
    l.u8(0);
    l.text("casthumb_key");
    for (const float v : {0.075f, 1.0f, 1.0f, 0.5f, 0.25f}) {
        l.f32(v);
    }
    const auto keyLight = sg::parseLight(l.out);
    CHECK(keyLight.kind == "cDirectionalLight" && keyLight.name == "casthumb_key" && keyLight.intensity == 0.075f);
    CHECK((keyLight.color == std::array<float, 3>{1.0f, 0.5f, 0.25f}));
    CHECK(pictureAge(1) == PictureAge::Toddler && pictureAge(4) == PictureAge::Teen && pictureAge(0x10) == PictureAge::Adult);
    CHECK(picturePose(PictureAge::Teen) == "a-pose-neutral-stand-CAS" && picturePose(PictureAge::Child) == "c-pose-neutral-stand-CAS");
}

// A shape is drawn where its reference node sits in the model's tree.
void shapesSitWhereTheirNodePutsThem() {
    auto resources = testres::squareModel("square");
    resources[0].data = testres::placedResourceNode("square_cres", "square_shpe", {2, 0, 0.5f});
    const auto tree = ts2::scenegraph::parseResourceNode(resources[0].data);
    CHECK(tree.nodes.size() == 2 && tree.nodes[0].kind == ts2::scenegraph::SceneNode::Kind::Root);
    CHECK(tree.nodes.size() == 2 && tree.nodes[1].kind == ts2::scenegraph::SceneNode::Kind::ShapeRef &&
          tree.nodes[1].shapeLinks.size() == 1);
    const auto root = testres::gameFolder("neots2-builder-tree-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("square", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& p = builder.scene().meshes[static_cast<std::size_t>(model)].primitives.front();
            CHECK(p.positions.size() == 12 && p.positions[0] == 2 && p.positions[2] == 0.5f && p.positions[3] == 3);
            CHECK(p.origin[0] == 2 && p.origin[1] == 0 && p.origin[2] == 0.5f);
            CHECK(builder.bone("square", "shape") != nullptr);
        }
    }
    std::filesystem::remove_all(root);
}

// A lot saves an object's joints as it posed them (a dining chair's seat slid under a table): the
// model is drawn with them, and its bones are known under the posed name. Joints saved at rest
// share the model's own mesh.
void savedJointsMoveTheModel() {
    auto resources = testres::squareModel("square");
    resources[0].data = testres::jointedResourceNode("square_cres", "square_shpe", "Slot_Seat");
    const auto root = testres::gameFolder("neots2-builder-saved-pose-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int rest = builder.model("square", {});
        std::string boneKey;
        CHECK(builder.savedPoseModel("square", {}, std::vector<ts2::cobject::SavedJoint>{{"slot_seat", {0, 0, 0}}}, boneKey) == rest);
        CHECK(boneKey == "square");
        const std::vector<ts2::cobject::SavedJoint> pushed{{"slot_seat", {0, 0.5f, 0}}, {"elsewhere", {9, 9, 9}}};
        const int posed = builder.savedPoseModel("square", {}, pushed, boneKey);
        CHECK(posed >= 0 && posed != rest && boneKey != "square");
        if (posed >= 0 && rest >= 0) {
            const auto& a = builder.scene().meshes[static_cast<std::size_t>(rest)].primitives.front().positions;
            const auto& b = builder.scene().meshes[static_cast<std::size_t>(posed)].primitives.front().positions;
            CHECK(a.size() == b.size() && b[1] == a[1] + 0.5f && b[0] == a[0] && b[2] == a[2]);
        }
        const auto* seat = builder.bone(boneKey, "slot_seat");
        const auto* restSeat = builder.bone("square", "slot_seat");
        CHECK(seat != nullptr && seat->m[7] == 0.5f && restSeat != nullptr && restSeat->m[7] == 0);
        std::string again;
        CHECK(builder.savedPoseModel("square", {}, pushed, again) == posed && again == boneKey);  // shared
    }
    std::filesystem::remove_all(root);
}

// A skinned group follows its joints as a lot saved them, though its shape node doesn't move: a
// bar stool's seat and legs hang on a joint under the one the stool slides on, and a stool saved
// pushed in under its counter is drawn there. A group under a moved shape node moves once.
void savedJointsMoveSkinnedGroups() {
    const std::vector<float> positions{0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0};
    const testres::MeshSkin onSeat{2, 3};
    auto resources = testres::squareModel("stool");
    resources[0].data = testres::slidingResourceNode("stool_cres", "stool_shpe");
    resources[3].data = testres::mesh("stool_tslocator_gmdc", "square", positions, {0, 1, 1, 1, 1, 0, 0, 0}, {0, 1, 2, 0, 2, 3}, nullptr, &onSeat);
    auto jointed = testres::squareModel("chair");
    jointed[0].data = testres::jointedResourceNode("chair_cres", "chair_shpe", "Slot_Seat");
    const testres::MeshSkin onSlot{0, 1};
    jointed[3].data = testres::mesh("chair_tslocator_gmdc", "square", positions, {0, 1, 1, 1, 1, 0, 0, 0}, {0, 1, 2, 0, 2, 3}, nullptr, &onSlot);
    resources.insert(resources.end(), jointed.begin(), jointed.end());
    const auto root = testres::gameFolder("neots2-builder-saved-skin-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const auto moved = [&](const std::string& model, const std::string& joint) -> std::optional<float> {
            const int rest = builder.model(model, {});
            std::string boneKey;
            const int posed = builder.savedPoseModel(model, {}, std::vector<ts2::cobject::SavedJoint>{{joint, {0, 0.5f, 0}}}, boneKey);
            if (rest < 0 || posed < 0 || rest == posed) {
                return std::nullopt;
            }
            const auto& a = builder.scene().meshes[static_cast<std::size_t>(rest)].primitives.front().positions;
            const auto& b = builder.scene().meshes[static_cast<std::size_t>(posed)].primitives.front().positions;
            return a.size() == b.size() && b[0] == a[0] ? std::optional<float>(b[1] - a[1]) : std::nullopt;
        };
        const auto stool = moved("stool", "slide");
        CHECK(stool && std::fabs(*stool - 0.5f) < 1e-5f);
        const auto chair = moved("chair", "slot_seat");
        CHECK(chair && std::fabs(*chair - 0.5f) < 1e-5f);
    }
    std::filesystem::remove_all(root);
}

// A group whose material is the game's Null shader draws nothing, as a fire's box has. The model is
// still built while it can be clicked, so a Sim can put the fire out. One with nothing to click is not.
void nullMaterialsDrawNothing() {
    testres::MeshSkin skin{0, 1, {0, 0, 0}, {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0.5f, 0}};
    auto resources = testres::squareModel("fire");
    resources[0].data = testres::jointedResourceNode("fire_cres", "fire_shpe", "Slot_Seat");
    resources[3].data = testres::mesh("fire_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, nullptr, &skin);
    resources[4].data = testres::material("fire_material_txmt", "Null", {});
    auto plain = testres::squareModel("box");
    plain[4].data = testres::material("box_material_txmt", "Null", {});
    resources.insert(resources.end(), plain.begin(), plain.end());
    const auto root = testres::gameFolder("neots2-builder-null-material-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("fire", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(model)];
            CHECK(mesh.primitives.empty() && mesh.pick.size() == 1);
        }
        CHECK(builder.model("box", {}) == -1);
    }
    std::filesystem::remove_all(root);
}

// A joint's hull is stored in the joint's own space, as a Sim's leg hull runs from its hip down the
// joint's y axis. It is clicked where the joint rests, not at the model's origin.
void jointHullsAreClickedWhereTheirJointsRest() {
    testres::MeshSkin skin{0, 1, {0, 0, 1}, {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0.5f, 0}};
    auto resources = testres::squareModel("chair");
    resources[0].data = testres::jointedResourceNode("chair_cres", "chair_shpe", "Slot_Seat", 1);
    resources[3].data = testres::mesh("chair_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, nullptr, &skin);
    const auto root = testres::gameFolder("neots2-builder-hull-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("chair", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(model)];
            CHECK(mesh.pickRead && mesh.pick.size() == 1);
            if (mesh.pick.size() == 1) {
                const auto& p = mesh.pick.front().positions;
                CHECK(p.size() == 9 && p[2] == 1 && p[5] == 1 && p[8] == 1 && p[0] == -0.5f && p[7] == 0.5f);
            }
        }
    }
    std::filesystem::remove_all(root);
}

void skinnedGroupsStandWhereTheirBonesAre() {
    for (const float bind : {1.0f, 0.0f}) {
        const testres::MeshSkin skin{0, 1, {0, 0, bind}, {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0.5f, 0}};
        auto resources = testres::squareModel("sink");
        resources[0].data = testres::jointedResourceNode("sink_cres", "sink_shpe", "Slot_Seat", 1);
        resources[3].data = testres::mesh("sink_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                          {0, 1, 2, 0, 2, 3}, nullptr, &skin);
        const auto root = testres::gameFolder("neots2-builder-bones-test", resources);
        {
            ts2::scene::Assets assets(root);
            ts2::scene::SceneBuilder builder(assets);
            const int still = builder.model("sink", {}), moving = builder.skinnedModel("sink", {});
            CHECK(still >= 0 && moving >= 0);
            if (still >= 0 && moving >= 0) {
                const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(still)];
                CHECK(mesh.primitives.front().positions[2] == 1 - bind && mesh.pick.size() == 1 && mesh.pick.front().positions[2] == 1);
                const auto& skinned = builder.scene().meshes[static_cast<std::size_t>(moving)];
                CHECK(skinned.skin.size() == 1 && skinned.skin.front().placement.m == ts2::scene::Transform{}.m);
            }
        }
        std::filesystem::remove_all(root);
    }
}

void partsWithoutASkeletonFollowTheirHolder() {
    using ts2::scene::Transform;
    const testres::MeshSkin skin{0, 41, {0, 0, 1}, {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0.5f, 0}};
    auto resources = testres::squareModel("part");
    resources[3].data = testres::mesh("part_tslocator_gmdc", "square", {0, 0, 1, 1, 0, 1, 1, 1, 1, 0, 1, 1}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, nullptr, &skin);
    const auto root = testres::gameFolder("neots2-builder-holder-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int still = builder.model("part", {}), worn = builder.skinnedModel("part", {});
        CHECK(still >= 0 && worn >= 0);
        if (still >= 0 && worn >= 0) {
            CHECK(builder.scene().meshes[static_cast<std::size_t>(still)].followsHolder);
            ts2::scene::Rig rig;
            rig.nodes.push_back({"root_trans", -1, {5, 0, 0}, {0, 0, 0, 1}});
            rig.nodes.push_back({"pelvis", 0, {0, 0, 2}, {0, 0, 0, 1}});
            rig.nodes[0].joint = 0;
            rig.nodes[1].joint = 7;
            ts2::scene::Scene scene;
            scene.meshes.push_back(builder.scene().meshes[static_cast<std::size_t>(worn)]);
            const auto& mesh = scene.meshes.front();
            CHECK(mesh.skin.size() == 1 && mesh.skin.front().holderJoint == 0);
            for (const int number : {7, 9}) {
                scene.meshes.front().skin.front().holderJoint = number;
                scene.instances.assign(1, {});
                scene.instances.front().mesh = 0;
                ts2::scene::Actor sim;
                sim.rig = std::make_shared<const ts2::scene::Rig>(rig);
                sim.place = Transform::at(10, 0, 0, 0);
                sim.held.push_back({0, 1, Transform::at(0, 3, 0, 0), ts2::scene::skinNodes(mesh, rig)});
                scene.actors.assign(1, sim);
                ts2::scene::ScenePose pose;
                ts2::scene::poseActors(scene, 0, pose);
                CHECK(pose.places.size() == 1 && pose.places.front().second.m == sim.place.m);
                CHECK(pose.joints.size() == 1 && pose.joints.front().second.size() == 1);
                if (pose.joints.size() == 1 && pose.joints.front().second.size() == 1) {
                    float at[3] = {0, 0, 1};
                    pose.joints.front().second.front().apply(at, true);
                    CHECK(at[0] == 5 && at[1] == 0 && at[2] == (number == 7 ? 2.0f : 0.0f));
                }
                ts2::scene::Actor own;
                own.object = 4;
                own.instance = 0;
                own.rig = std::make_shared<const ts2::scene::Rig>(ts2::scene::Rig{});
                own.skinned.push_back({0, {-1}});
                scene.objectActors.assign(1, own);
                ts2::scene::ScenePose clipped;
                ts2::scene::poseActors(scene, 0, clipped);
                CHECK(clipped.joints.size() == 1 && clipped.joints.front().second.size() == 1 && pose.joints.size() == 1);
                CHECK((clipped.joints.front().second.front().m == pose.joints.front().second.front().m));
                CHECK(clipped.places.size() == 1 && clipped.places.front().second.m == sim.place.m);
                scene.objectActors.clear();
            }
            ts2::scene::Mesh mixed;
            mixed.skin.resize(2);
            mixed.skin[0].holderJoint = 7;
            mixed.skin[1].placement = Transform::at(1, 0, 0, 0);
            const std::vector<Transform> world{Transform::at(0, 0, 0, 0), Transform::at(0, 0, 2, 0)};
            std::vector<Transform> joints;
            ts2::scene::followHolder(mixed, {1, 1}, world, Transform::at(0, 3, 0, 0), joints);
            CHECK((joints.size() == 2 && joints[0].m == world[1].m && joints[1].m == Transform::at(1, 3, 0, 0).m));
            joints[1] = Transform::at(0, 0, 4, 0);
            ts2::scene::followHolder(mixed, {1, 1}, world, Transform::at(0, 3, 0, 0), joints);
            CHECK((joints[0].m == world[1].m && joints[1].m == Transform::at(0, 3, 4, 0).m));

            namespace shadow = ts2::scene::objectshadow;
            const std::vector<Transform> away{Transform::at(30, 0, 0, 0)};
            const auto asPosed = shadow::liveCamera(mesh, Transform::at(0, 0, 0, 0), {}, 0, {1, 0, 1}, &away);
            const auto asMoved = shadow::liveCamera(mesh, Transform::at(0, 0, 0, 0), {30, 0, 0}, 0, {1, 0, 1});
            CHECK(asPosed && asMoved);
            if (asPosed && asMoved) {
                for (const float x : {0.0f, 1.0f}) {
                    const auto across = [&](const std::array<float, 16>& c, std::size_t row) { return c[row] * (30 + x) + c[row + 1] * x + c[row + 2] + c[row + 3]; };
                    CHECK(std::abs(across(*asPosed, 0)) < 1 && std::abs(across(*asPosed, 4)) < 1);
                    CHECK(std::abs(across(*asPosed, 0) - across(*asMoved, 0)) < 1e-3f);
                }
            }
        }
    }
    std::filesystem::remove_all(root);
}

void modelsAreMadeAgainAtAnotherDetail() {
    testres::MeshSkin skin;
    skin.second = 0.25f;
    auto resources = testres::squareModel("chair");
    const auto distant = testres::squareModel("far");
    resources.push_back(distant[2]);
    resources.push_back(distant[3]);
    resources[0].data = testres::jointedResourceNode("chair_cres", "chair_shpe", "Slot_Seat");
    resources[3].data = testres::mesh("chair_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, nullptr, &skin);
    resources.back().data = testres::mesh("far_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0}, {0, 1, 1, 1, 1, 0}, {0, 1, 2}, nullptr, &skin);
    testres::Bytes shape;
    testres::container(shape, {}, {testres::kShpe});
    testres::blockHeader(shape, "cShape", 8);
    testres::sgResource(shape, "chair_shpe");
    testres::blockHeader(shape, "cReferentNode", 1);
    testres::blockHeader(shape, "cObjectGraphNode", 4);
    shape.u32(0);
    shape.text("chair_shpe");
    shape.u32(0);
    shape.u32(2);
    for (const auto& [level, node] : {std::pair{0u, "chair_tslocator_gmnd"}, std::pair{15u, "far_tslocator_gmnd"}}) {
        shape.u32(level);
        shape.u8(1);
        shape.text(node);
    }
    shape.u32(1);
    shape.text("square");
    shape.text("chair_material");
    shape.u8(0);
    shape.u32(0);
    shape.u32(0);
    resources[1].data = shape.out;
    const auto root = testres::gameFolder("neots2-builder-remade-test", resources);
    const auto before = ts2::scene::modelDetail();
    ts2::scene::setModelDetail({0, false});
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.skinnedModel("chair", {});
        CHECK(model >= 0);
        if (model >= 0) {
            auto fine = builder.scene().meshes[static_cast<std::size_t>(model)];
            auto materials = builder.scene().materials;
            materials.insert(materials.begin(), ts2::scene::Material{});
            fine.primitives.front().material = 1;
            fine.primitives.emplace_back().group = "snow";
            CHECK((fine.recipe && !fine.recipe->looksDifferent({0, false}) && fine.recipe->looksDifferent({35, false}) && fine.recipe->looksDifferent({0, true})));
            CHECK((!fine.recipe->looksDifferent({14, false})));

            ts2::scene::setModelDetail({35, true});
            const auto coarse = ts2::scene::SceneBuilder(assets).remade(fine, materials);
            CHECK(coarse && coarse->primitives.size() == 2 && coarse->primitives[0].positions.size() == 9);
            if (coarse) {
                CHECK(coarse->primitives[0].material == 1 && coarse->primitives[1].group == "snow" && coarse->skin.size() == fine.skin.size());
                CHECK(coarse->primitives[0].weights[0] == 1 && coarse->primitives[0].weights[1] == 0);
                CHECK((!coarse->recipe->looksDifferent({35, true}) && coarse->recipe->looksDifferent({35, false})));

                ts2::scene::setModelDetail({0, false});
                const auto again = ts2::scene::SceneBuilder(assets).remade(*coarse, materials);
                CHECK(again && again->primitives.size() == 2 && again->primitives[0].positions == fine.primitives[0].positions);
                CHECK(again && again->primitives[0].weights == fine.primitives[0].weights && again->primitives[0].weights[1] == 0.25f);
            }
            const auto far = ts2::scenegraph::parseMesh(resources.back().data);
            const ts2::scene::MeshEdit changed{"changed", [](ts2::scenegraph::Mesh&) {}, [far] { return std::optional(far); }};
            const int face = builder.skinnedModel("chair", {}, &changed);
            CHECK(face >= 0 && face != model);
            if (face >= 0) {
                const auto fineFace = builder.scene().meshes[static_cast<std::size_t>(face)];
                CHECK(fineFace.primitives[0].positions.size() == 12 && fineFace.recipe && !fineFace.recipe->drawnCoarse());
                ts2::scene::setModelDetail({35, false});
                const auto coarseFace = ts2::scene::SceneBuilder(assets).remade(fineFace, builder.scene().materials);
                CHECK(coarseFace && coarseFace->primitives[0].positions.size() == 9 && coarseFace->recipe->drawnCoarse());
            }
        }
    }
    ts2::scene::setModelDetail(before);
    std::filesystem::remove_all(root);
}

void aHairsSimplerTwinIsFoundByName() {
    auto resources = testres::squareModel("hair");
    auto twin = testres::squareModel("hairLOD15");
    twin[3].data = testres::mesh("hairLOD15_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0}, {0, 1, 1, 1, 1, 0}, {0, 1, 2});
    resources.push_back(twin[2]);
    resources.push_back(twin[3]);
    const auto root = testres::gameFolder("neots2-builder-twin-test", resources);
    const auto before = ts2::scene::modelDetail();
    {
        ts2::scene::Assets assets(root);
        for (const auto& [level, floats] : {std::pair{0u, std::size_t{12}}, std::pair{14u, std::size_t{12}}, std::pair{35u, std::size_t{9}}}) {
            ts2::scene::setModelDetail({level, false});
            ts2::scene::SceneBuilder builder(assets);
            const int model = builder.model("hair", {});
            CHECK(model >= 0);
            if (model >= 0) {
                const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(model)];
                CHECK(mesh.primitives.size() == 1 && mesh.primitives[0].positions.size() == floats && mesh.recipe != nullptr);
            }
        }
    }
    ts2::scene::setModelDetail(before);
    std::filesystem::remove_all(root);
}

void aModelWithSavedJointsIsMadeAgainWithThem() {
    auto resources = testres::squareModel("square");
    resources[0].data = testres::jointedResourceNode("square_cres", "square_shpe", "Slot_Seat");
    auto twin = testres::squareModel("squareLOD15");
    twin[3].data = testres::mesh("squareLOD15_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0}, {0, 1, 1, 1, 1, 0}, {0, 1, 2});
    resources.push_back(twin[2]);
    resources.push_back(twin[3]);
    const auto root = testres::gameFolder("neots2-builder-remade-pose-test", resources);
    const auto before = ts2::scene::modelDetail();
    ts2::scene::setModelDetail({0, false});
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        std::string boneKey;
        const int posed = builder.savedPoseModel("square", {}, std::vector<ts2::cobject::SavedJoint>{{"slot_seat", {0, 0.5f, 0}}}, boneKey);
        CHECK(posed >= 0);
        if (posed >= 0) {
            const auto fine = builder.scene().meshes[static_cast<std::size_t>(posed)];
            CHECK(fine.recipe && fine.recipe->looksDifferent({35, false}) && fine.primitives[0].positions.size() == 12);
            ts2::scene::setModelDetail({35, false});
            const auto coarse = ts2::scene::SceneBuilder(assets).remade(fine, builder.scene().materials);
            CHECK((coarse && coarse->primitives[0].positions == std::vector<float>{0, 0.5f, 0, 1, 0.5f, 0, 1, 1.5f, 0}));
        }
    }
    ts2::scene::setModelDetail(before);
    std::filesystem::remove_all(root);
}

void aLevelWithoutAClickShapeTakesTheFirstItems() {
    testres::MeshSkin skin{0, 1, {0, 0, 1}, {-0.5f, -0.5f, 0, 0.5f, -0.5f, 0, 0, 0.5f, 0}};
    auto resources = testres::squareModel("chair");
    const auto distant = testres::squareModel("far");
    resources.push_back(distant[2]);
    resources.push_back(distant[3]);
    resources[0].data = testres::jointedResourceNode("chair_cres", "chair_shpe", "Slot_Seat");
    resources[3].data = testres::mesh("chair_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0}, {0, 1, 1, 1, 1, 0, 0, 0},
                                      {0, 1, 2, 0, 2, 3}, nullptr, &skin);
    testres::Bytes shape;
    testres::container(shape, {}, {testres::kShpe});
    testres::blockHeader(shape, "cShape", 8);
    testres::sgResource(shape, "chair_shpe");
    testres::blockHeader(shape, "cReferentNode", 1);
    testres::blockHeader(shape, "cObjectGraphNode", 4);
    shape.u32(0);
    shape.text("chair_shpe");
    shape.u32(0);
    shape.u32(2);
    for (const auto& [level, node] : {std::pair{15u, "chair_tslocator_gmnd"}, std::pair{90u, "far_tslocator_gmnd"}}) {
        shape.u32(level);
        shape.u8(1);
        shape.text(node);
    }
    shape.u32(1);
    shape.text("square");
    shape.text("chair_material");
    shape.u8(0);
    shape.u32(0);
    shape.u32(0);
    resources[1].data = shape.out;
    const auto root = testres::gameFolder("neots2-builder-first-item-test", resources);
    const auto detail = ts2::scene::modelDetail();
    for (const std::uint32_t level : {0u, 90u}) {
        ts2::scene::setModelDetail({level, false});
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        const int model = builder.model("chair", {});
        CHECK(model >= 0);
        if (model >= 0) {
            const auto& mesh = builder.scene().meshes[static_cast<std::size_t>(model)];
            CHECK(mesh.primitives.size() == 1 && mesh.pickRead && mesh.pick.size() == 1);
        }
    }
    ts2::scene::setModelDetail(detail);
    std::filesystem::remove_all(root);
}

// A part whose material is missing draws nothing, and neither does a model whose mesh is missing.
void modelsWithMissingPartsAreHandled() {
    auto resources = testres::squareModel("square");
    std::erase_if(resources, [](const testres::Resource& r) { return r.key.type == testres::kTxmt; });
    auto broken = testres::squareModel("broken");
    std::erase_if(broken, [](const testres::Resource& r) { return r.key.type == testres::kGmdc; });
    resources.insert(resources.end(), broken.begin(), broken.end());
    const auto root = testres::gameFolder("neots2-builder-missing-test", resources);
    {
        ts2::scene::Assets assets(root);
        ts2::scene::SceneBuilder builder(assets);
        CHECK(builder.model("square", {}) == -1);
        CHECK(builder.missingMaterials == 1);
        CHECK(builder.model("broken", {}) == -1);
    }
    std::filesystem::remove_all(root);
}

// A standard material reflects its environment cube only with a mode other than "none", a cube
// named and a coefficient adding to at least 0.003.
void envCubeReflectionTurnsOnAsTheGames() {
    sg::Material m;
    m.type = "StandardMaterial";
    m.properties = {{"stdMatEnvCubeMode", "reflection"},
                    {"stdMatEnvCubeTextureName", "reflectionkitchenhighcontrast-envcube"},
                    {"stdMatEnvCubeCoef", "0.1,0.2,0.3"},
                    {"stdMatEnvCubeLockedToCamera", "1"}};
    const auto on = ts2::scene::envCubeSettings(m);
    CHECK(on && on->texture == "reflectionkitchenhighcontrast-envcube" && on->lockedToCamera);
    CHECK(on && on->coef[0] == 0.1f && on->coef[1] == 0.2f && on->coef[2] == 0.3f);
    m.properties["stdMatEnvCubeLockedToCamera"] = "0";
    CHECK(ts2::scene::envCubeSettings(m) && !ts2::scene::envCubeSettings(m)->lockedToCamera);
    m.properties["stdMatEnvCubeCoef"] = "0.001,0.001,0.0009";
    CHECK(!ts2::scene::envCubeSettings(m));
    m.properties["stdMatEnvCubeCoef"] = "0.001,0.001,0.0011";
    CHECK(ts2::scene::envCubeSettings(m).has_value());
    m.properties["stdMatEnvCubeCoef"] = "inf,0,0";
    CHECK(!ts2::scene::envCubeSettings(m));
    m.properties["stdMatEnvCubeCoef"] = "1,1,1";
    m.properties["stdMatEnvCubeMode"] = "none";
    CHECK(!ts2::scene::envCubeSettings(m));
    m.properties["stdMatEnvCubeMode"] = "reflection";
    m.properties.erase("stdMatEnvCubeTextureName");
    CHECK(!ts2::scene::envCubeSettings(m));
}

// Specular only with a power above 1 and a scale adding to more than 0.3, at 0.4 times the power.
void specularTurnsOnAsTheGames() {
    sg::Material m;
    m.type = "StandardMaterial";
    m.properties = {{"stdMatSpecPower", "10"}, {"stdMatSpecCoef", "0.2,0.2,0.2"}};
    const auto on = ts2::scene::specularSettings(m);
    CHECK(on && on->power == 4.0f && on->coef[0] == 0.2f);
    m.properties["stdMatSpecPower"] = "1";
    CHECK(!ts2::scene::specularSettings(m));
    m.properties["stdMatSpecPower"] = "10";
    m.properties["stdMatSpecCoef"] = "0.1,0.1,0.05";
    CHECK(!ts2::scene::specularSettings(m));
    m.properties["stdMatSpecCoef"] = "nan,1,1";
    CHECK(!ts2::scene::specularSettings(m));
}

// The ground around a lot meets the lot's own ground along the lot's edges, also on a lot placed
// turned, and keeps the neighborhood's heights elsewhere.
// Every container slot of an object type is kept, in its SLOT order, with the bone its entry names
// in "Model - Bones": a chess board holds a piece on each of its 64 squares. Other slot kinds are
// left out of the numbering.
void everyContainerSlotIsKept() {
    constexpr std::uint32_t kGroup = 0x7F1E93ED, kGuid = 0x12345678, kSlotsInstance = 0x80;
    constexpr std::size_t kSquares = 64;
    std::vector<std::uint8_t> definition(64 + 2 * 0x6C, 0);
    const auto set = [&](std::size_t field, std::uint16_t v) {
        definition[64 + 2 * field] = static_cast<std::uint8_t>(v);
        definition[64 + 2 * field + 1] = static_cast<std::uint8_t>(v >> 8);
    };
    set(ts2::objd::field::kGuid1, static_cast<std::uint16_t>(kGuid));
    set(ts2::objd::field::kGuid2, static_cast<std::uint16_t>(kGuid >> 16));
    set(ts2::objd::field::kSlotsId, kSlotsInstance);
    std::vector<std::uint8_t> slots(64, 0);
    const auto put = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) slots.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    for (const std::uint32_t v : {ts2::types::kSlots, 0x47u, 0u, static_cast<std::uint32_t>(kSquares + 1)}) {
        put(v);
    }
    ts2::str::Record bones;
    for (std::size_t i = 0; i <= kSquares; ++i) {
        std::vector<std::uint8_t> entry(78, 0);
        entry[0] = i == 3 ? 3 : 0;  // one routing slot among them
        const auto bone = static_cast<std::uint32_t>(i);
        for (int b = 0; b < 4; ++b) entry[70 + b] = static_cast<std::uint8_t>(bone >> (8 * b));
        slots.insert(slots.end(), entry.begin(), entry.end());
        bones.entries.push_back({1, "slot_" + std::to_string(i), ""});
    }
    const auto root = testres::gameFolder("neots2-container-slots", {});
    testres::writeFile(root / "base" / "TSData" / "Res" / "Objects" / "objects.package",
                       testres::package({{{ts2::types::kObjectDefinition, kGroup, 0x80, 0}, definition},
                                         {{ts2::types::kSlots, kGroup, kSlotsInstance, 0}, slots},
                                         {{ts2::types::kStringTable, kGroup, 0x90, 0}, ts2::str::writeRecord(bones)}}));
    {
        ts2::scene::Assets assets(root);
        CHECK(assets.containerSlotCount(kGuid) == kSquares);
        CHECK(assets.slotBone(kGuid, 2) == "slot_2" && assets.slotBone(kGuid, 3) == "slot_4");
        CHECK(assets.slotBone(kGuid, kSquares - 1) == "slot_64");
        CHECK(assets.slotBone(kGuid, kSquares).empty());
        CHECK(assets.containerSlotCount(kGuid + 1) == 0);
    }
    std::filesystem::remove_all(root);
}

void lotSkirtMeetsTheLotsEdges() {
    using namespace ts2::scene;
    PaintedTerrain terrain;
    terrain.columns = terrain.rows = 6;
    terrain.heights.assign(36, 5.0f);
    LotFootprint lot;
    lot.x0 = lot.y0 = 20;
    lot.x1 = lot.y1 = 30;
    lot.z = 5;
    // A 10 x 10 tile lot a quarter turn round, its ground falling 0.1 a tile along its own x.
    lot.place = Transform::at(20, 30, 5, -1.5707963267948966f);
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = grid->height = 11;
    grid->levels = 1;
    grid->elementSize = 4;
    for (std::uint32_t x = 0; x < 11; ++x) {
        for (std::uint32_t y = 0; y < 11; ++y) {
            const float h = -0.1f * static_cast<float>(x);
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&h);
            grid->elements.insert(grid->elements.end(), bytes, bytes + 4);
        }
    }
    // The elements go level, x, then y, so the loop above filled them in order.
    const Heights heights(grid);
    const auto root = testres::gameFolder("neots2-skirt-test", {});
    {
        Assets assets(root);
        SceneBuilder builder(assets);
        addLotSkirt(builder, terrain, lot, 2, "Temperate", {}, &heights, 0);
        auto heightAt = [&](float x, float y) {
            for (const auto& mesh : builder.scene().meshes) {
                for (const auto& p : mesh.primitives) {
                    for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
                        if (p.positions[i] == x && p.positions[i + 1] == y) {
                            return p.positions[i + 2];
                        }
                    }
                }
            }
            return -100.0f;
        };
        // The lot's own (0, 0) lies at world (20, 30) and its own x runs toward world -y.
        CHECK(std::abs(heightAt(20, 30) - 5.0f) < 1e-4f);
        CHECK(std::abs(heightAt(20, 20) - 4.0f) < 1e-4f);
        CHECK(std::abs(heightAt(30, 20) - 4.0f) < 1e-4f);
        CHECK(std::abs(heightAt(30, 30) - 5.0f) < 1e-4f);
        CHECK(heightAt(10, 20) == 5.0f && heightAt(40, 40) == 5.0f);
    }
    std::filesystem::remove_all(root);
}

// A plant drawn with the far version of a lot object finds the object's own model, made as high as the
// far version. A model of quite another height, a name without one and a missing model give none.
// Snow on a lot lies where the sky is open, and deep snow slopes down to the floor where it ends.
void snowLiesOnLots() {
    using namespace ts2::scene;
    SnowPlaces places;
    places.width = places.height = 6;
    places.groundLevel = 1;
    // A house over tiles 0 to 1 along x, a road tile at (5, 0) and a pool at (4, 4).
    places.open = [](std::int32_t storey, float x, float) { return storey == 0 && x >= 2; };
    places.openToDeep = [](float x, float) { return x >= 2; };
    places.noRoom = [](float x, float) { return x >= 2; };
    places.locked = [](std::int32_t, std::int32_t x, std::int32_t y) { return x == 5 && y == 0; };
    places.beach = [](float, float) { return false; };
    places.pool = [](float x, float y) { return std::floor(x) == 4 && std::floor(y) == 4; };
    places.wet = [](std::int32_t, std::int32_t) { return false; };
    places.cleared = [](std::int32_t, std::int32_t) { return false; };
    places.floorHeight = [](float, float) { return 10.0f; };

    const auto deep = deepSnow(places);
    CHECK(deep.positions.size() == 13 * 13 * 3 && deep.normals.size() == deep.positions.size());
    const auto height = [&](std::size_t x, std::size_t y) { return deep.positions[(y * 13 + x) * 3 + 2]; };
    // The snow faces as the floor does at the lot's edge, as the land around it does.
    float facing = 1;
    for (std::size_t x = 0; x < 13; ++x) {
        facing = std::min(facing, deep.normals[x * 3 + 2]);
    }
    CHECK(facing > 0.999f);
    // The lot's edge lies on the land around, as low as the ground is drawn. The house's side, the road's and
    // the pool's lie on the floor.
    CHECK(std::abs(height(8, 0) - (10 - kGroundDrop)) < 1e-5f && height(4, 5) == 10 && height(10, 1) == 10 && height(9, 9) == 10);
    CHECK(height(7, 5) > 10 && height(7, 5) < 10.5f);
    bool covered = false;
    for (std::size_t i = 0; i + 2 < deep.indices.size(); i += 3) {
        float x = 0, y = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            x += deep.positions[deep.indices[i + k] * 3] / 3;
            y += deep.positions[deep.indices[i + k] * 3 + 1] / 3;
        }
        covered = covered || x < 2 || (x > 5 && y < 1) || (x > 4 && x < 5 && y > 4 && y < 5);
    }
    // 36 tiles less 12 under the house, the road and the pool, 8 triangles each.
    CHECK(!covered && deep.indices.size() == (36 - 12 - 2) * 8 * 3);
    // A curved pool corner over tiles (2, 2) to (3, 3): a fan covers the ground outside its quarter circle.
    places.pool = [](float x, float y) { return x >= 2 && x < 4 && y >= 2 && y < 4; };
    const auto square = deepSnow(places);
    places.curvedPools = {{3, 3, 0}};
    const auto curved = deepSnow(places);
    CHECK(curved.indices.size() == square.indices.size() + 24 * 3 && curved.positions.size() == square.positions.size() + 23 * 3);
    float fan = 0;
    bool faceUp = true;
    for (std::size_t i = square.indices.size(); i + 2 < curved.indices.size(); i += 3) {
        const float *a = &curved.positions[curved.indices[i] * 3], *b = &curved.positions[curved.indices[i + 1] * 3],
                    *c = &curved.positions[curved.indices[i + 2] * 3];
        const float twice = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
        faceUp = faceUp && twice > -1e-5f;
        fan += twice / 2;
    }
    CHECK(faceUp && std::abs(fan - (4 - std::numbers::pi_v<float>)) < 0.01f);
    places.curvedPools = {{300, 3, 0}, {-5, 3, 4}};  // off the lot
    CHECK(deepSnow(places).indices.size() == square.indices.size());
    // The normals at the lot's edge can be given.
    places.landNormal = [](float, float) { return std::array<float, 3>{0.6f, 0, 0.8f}; };
    CHECK(std::abs(deepSnow(places).normals[0] - 0.6f) < 1e-5f);
    places.landNormal = nullptr;
    places.curvedPools.clear();
    places.pool = [](float x, float y) { return std::floor(x) == 4 && std::floor(y) == 4; };
    // It is heaped along a wall in the open.
    places.walls = {{3, 2, 3, 3}};
    const auto heaped = deepSnow(places);
    CHECK(std::abs(heaped.positions[(5 * 13 + 6) * 3 + 2] - height(6, 5) - 0.2f) < 1e-5f);
    // A pond over tile (3, 4) hides what lies below its surface, cut along the waterline.
    places.walls.clear();
    places.wet = [](std::int32_t x, std::int32_t y) { return x == 3 && y == 4; };
    places.waterHeight = [](float, float) { return std::optional(11.0f); };
    CHECK(deepSnow(places).indices.size() == deep.indices.size() - 8 * 3);
    places.waterHeight = [](float x, float) { return std::optional(10.0f + (x - 3)); };
    const auto shore = deepSnow(places);
    bool below = false, onLine = false;
    for (std::size_t i = 0; i + 2 < shore.indices.size(); i += 3) {
        float x = 0, y = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            x += shore.positions[shore.indices[i + k] * 3] / 3;
            y += shore.positions[shore.indices[i + k] * 3 + 1] / 3;
        }
        for (std::size_t k = 0; x > 3 && x < 4 && y > 4 && y < 5 && k < 3; ++k) {
            const float* at = &shore.positions[shore.indices[i + k] * 3];
            const float over = at[2] - (7 + at[0]);
            below = below || over < -1e-4f;
            onLine = onLine || std::abs(over) < 1e-4f;
        }
    }
    CHECK(!below && onLine && shore.normals.size() == shore.positions.size() && shore.uvs.size() * 3 == shore.positions.size() * 2 &&
          shore.lightUvs.size() == shore.uvs.size());
    places.width = 1000;
    CHECK(deepSnow(places).indices.empty());
    // Realistic nights make snow dimmer and less blue at night, and leave the day's alone.
    for (const auto kind : {SnowCover::Kind::Deep, SnowCover::Kind::DeepRoof, SnowCover::Kind::Roof, SnowCover::Kind::Object}) {
        const auto day = snowTint(kind, false, false), night = snowTint(kind, true, false);
        ts2::content::setRealisticNights(true);
        const auto sameDay = snowTint(kind, false, false), dim = snowTint(kind, true, false);
        ts2::content::setRealisticNights(false);
        CHECK(sameDay == day && dim[2] < night[2] / 2 + 0.05f && dim[2] < 1.6f * dim[0]);
    }
    // The dark side of a snowy roof is lighter then, and only then.
    CHECK(snowLeastSun(SnowCover::Kind::DeepRoof, true) == 0);
    ts2::content::setRealisticNights(true);
    CHECK(snowLeastSun(SnowCover::Kind::DeepRoof, true) > 0 && snowLeastSun(SnowCover::Kind::DeepRoof, false) == 0 &&
          snowLeastSun(SnowCover::Kind::Deep, true) == 0);
    ts2::content::setRealisticNights(false);
    places.width = 6;

    Scene scene;
    Mesh ground, floor;
    const auto quad = [](Mesh& mesh, float x, float y, float z) {
        auto& p = mesh.primitives.empty() ? mesh.primitives.emplace_back() : mesh.primitives.front();
        p.positions.insert(p.positions.end(), {x, y, z, x + 1, y, z, x + 1, y + 1, z});
    };
    quad(ground, 0, 3, 10);
    quad(ground, 3, 3, 10);
    quad(ground, 5, 0, 10);
    quad(floor, 3, 3, 13);
    scene.meshes = {ground, floor};
    Instance on;
    on.mesh = 0;
    on.name = "terrain";
    scene.instances.push_back(on);
    on.mesh = 1;
    on.name = "floors";
    on.level = 2;
    scene.instances.push_back(on);
    const auto thin = thinSnow(scene, places);
    CHECK(thin.size() == 2 && !thin[0].road && thin[1].road);
    if (thin.size() == 2) {
        CHECK(thin[0].surface.indices.size() == 3 && thin[0].surface.positions[0] == 3 && thin[0].surface.positions[2] == 10);
        CHECK(thin[1].surface.positions[0] == 5);
    }

    // The land around: its ground is covered, its sand goes under deep snow, and the snowy road shows.
    Scene around;
    const auto part = [&](int sand, bool road, int depth) {
        Instance i;
        i.part = sand != 0 ? Part::Other : Part::Skirt;
        i.skirtSand = sand;
        i.skirtRoad = road;
        i.roadSnow = depth;
        i.hidden = depth > 0;
        around.instances.push_back(i);
    };
    part(0, false, -1);
    part(1, false, -1);
    part(0, true, 0);
    part(0, true, 1);
    part(0, true, 2);
    const SnowImages images{0, 1, 2, 3};
    CHECK(snowAroundLot(around, {}, images).empty());
    CHECK(snowAroundLot(around, {1, false, false}, images).size() == 4);
    CHECK(around.instances[0].snow.kind == SnowCover::Kind::Over && !around.instances[1].hidden);
    CHECK(around.instances[2].hidden && !around.instances[3].hidden && around.instances[4].hidden);
    snowAroundLot(around, {2, false, true}, images);
    CHECK(around.instances[0].snow.kind == SnowCover::Kind::Deep && around.instances[0].snow.night && around.instances[1].hidden);
    CHECK(around.instances[3].hidden && !around.instances[4].hidden && around.instances[4].snow.kind == SnowCover::Kind::Road &&
          around.instances[4].snow.firstOnly);
    snowAroundLot(around, {1, true, false}, images);
    CHECK(around.instances[0].snow.images[0] == 2 && !around.instances[2].hidden && around.instances[4].hidden);
    snowAroundLot(around, {}, images);
    CHECK(around.instances[0].snow == SnowCover{} && !around.instances[1].hidden);

    // A neighbor's house wears snow of its own: its objects and roofs a cover, the rest pieces shown with
    // that much snow. The land's snow leaves it alone.
    Scene houses;
    for (const auto kind : {NeighborSnow::None, NeighborSnow::Object, NeighborSnow::Roof, NeighborSnow::Ground, NeighborSnow::Thin, NeighborSnow::Deep, NeighborSnow::DeepRoof}) {
        Instance i;
        i.neighborHouse = i.lightMapMultiply = true;
        i.neighborSnow = kind;
        i.hidden = kind >= NeighborSnow::Thin;
        houses.instances.push_back(i);
    }
    const SnowImages all{0, 1, 2, 3, 4, 5};
    const auto kinds = [&] {
        std::vector<SnowCover::Kind> out;
        for (const auto& i : houses.instances) {
            CHECK(!i.hidden || i.snow == SnowCover{});
            out.push_back(i.snow.kind);
        }
        return out;
    };
    using Kind = SnowCover::Kind;
    CHECK(snowAroundLot(houses, {1, false, false}, all).empty() && snowOnNeighbors(houses, {}, all).empty());
    CHECK(snowOnNeighbors(houses, {1, false, true}, all).size() == 4);
    CHECK((kinds() == std::vector{Kind::None, Kind::Object, Kind::Roof, Kind::Over, Kind::Alone, Kind::None, Kind::None}));
    CHECK(houses.instances[4].snow.landLight && !houses.instances[4].hidden && houses.instances[5].hidden);
    snowOnNeighbors(houses, {2, false, false}, all);
    CHECK((kinds() == std::vector{Kind::None, Kind::Object, Kind::None, Kind::Deep, Kind::Alone, Kind::Deep, Kind::DeepRoof}));
    snowOnNeighbors(houses, {2, true, false}, all);
    CHECK((kinds() == std::vector{Kind::None, Kind::None, Kind::None, Kind::Over, Kind::Alone, Kind::None, Kind::None}));
    CHECK(snowOnNeighbors(houses, {}, all).size() == 2 && houses.instances[4].hidden);
    Scene street;
    street.instances.resize(1);
    street.instances[0].neighborSnow = NeighborSnow::Object;
    street.instances[0].objectType = kRugType;
    snowOnNeighbors(street, {2, false, false}, all);
    CHECK(street.instances[0].snow.kind == Kind::Over && street.instances[0].snow.firstOnly);

    // Snow lies on the plants and decorations around the lot, but not on a model made for snow or in hail.
    Scene props;
    for (const char* name : {"treeFir_cres", "treeOakSWX06_cres", "bridge_cres"}) {
        Instance prop;
        prop.name = name;
        prop.litOutdoors = true;
        if (props.instances.size() < 2) {
            prop.ground.emplace();
        }
        props.instances.push_back(prop);
    }
    SnowImages withNoise = images;
    CHECK(snowOnProps(props, 0, 3, {1, false, false}, withNoise).empty());
    withNoise.noise = 5;
    CHECK(snowOnProps(props, 0, 3, {1, false, false}, withNoise) == std::vector<std::size_t>{0});
    CHECK(props.instances[0].snow.kind == SnowCover::Kind::Object && props.instances[0].snow.images[0] == 5);
    CHECK(snowOnProps(props, 0, 3, {1, true, false}, withNoise).size() == 1 && props.instances[0].snow == SnowCover{});

    // A thin layer lies on the lot's own roofs in some snow only, not in much snow or hail.
    Scene roofs;
    Instance roof;
    roof.part = Part::Roof;
    roof.name = "roof";
    roofs.instances.push_back(roof);
    roof.neighborHouse = true;
    roofs.instances.push_back(roof);
    const SnowImages withRoof{0, 1, 2, 3, 4};
    CHECK(snowOnRoofs(roofs, {1, false, false}, withRoof) == std::vector<std::size_t>{0});
    CHECK(roofs.instances[0].snow.kind == SnowCover::Kind::Roof && roofs.instances[0].snow.images[0] == 4);
    CHECK(snowOnRoofs(roofs, {2, false, false}, withRoof).size() == 1 && roofs.instances[0].snow == SnowCover{});
    CHECK(snowOnRoofs(roofs, {1, true, false}, withRoof).empty());
}

// Deep snow follows a roof, hangs over its edges and comes back down to them. Of roofs lying at the same
// height only the first keeps its snow.
void deepSnowLiesOnRoofs() {
    using namespace ts2::scene;
    ts2::content::Lot lot;
    const auto add = [&](std::uint32_t id, std::uint32_t type, float x, float y, float size) {
        ts2::roofs::Roof r;
        r.id = id;
        r.type = type;
        r.x0 = x;
        r.y0 = y;
        r.x1 = x + size;
        r.y1 = y + size;
        lot.roofs.push_back(r);
    };
    const auto lay = [&] {
        const RoofHeights roofs(lot, {});
        return std::pair{deepRoofSnow(roofs, 0), roofs.all()};
    };
    add(1, 4, 10, 10, 6);
    const auto [snow, shapes] = lay();
    CHECK(snow.size() == 1 && shapes.size() == 1 && shapes[0].grid);
    if (snow.size() != 1 || shapes.size() != 1 || !shapes[0].grid) {
        return;
    }
    const RoofGrid& g = *shapes[0].grid;
    const auto& s = snow[0].surface;
    const auto columns = static_cast<std::size_t>(g.nx + 4), rows = static_cast<std::size_t>(g.ny + 4);
    CHECK(s.positions.size() == columns * rows * 3 && s.normals.size() == s.positions.size() && s.uvs.size() == columns * rows * 2);
    const auto at = [&](std::size_t c, std::size_t r) { return &s.positions[(r * columns + c) * 3]; };
    bool over = true;
    for (int r = 1; r + 1 < g.ny; ++r) {
        for (int c = 1; c + 1 < g.nx; ++c) {
            const float* p = at(static_cast<std::size_t>(c) + 2, static_cast<std::size_t>(r) + 2);
            const float deep = p[2] - g.z(r, c, 0);
            over = over && deep > 0 && deep < 1.3f;
        }
    }
    CHECK(over);
    // Along the low x side: the outer row lies on the roof's edge and the next hangs out over it.
    const auto middle = static_cast<std::size_t>(g.ny / 2) + 2;
    CHECK(at(0, middle)[0] == g.minX && std::abs(at(0, middle)[2] - g.z(g.ny / 2, 0, 0)) < 1e-4f);
    CHECK(at(1, middle)[0] < g.minX && at(1, middle)[0] > g.minX - 0.6f);
    // The corner between two sides is closed.
    CHECK(std::equal(at(1, 2), at(1, 2) + 3, at(2, 1)));
    // Every cell of the roof and two along each step of its edge.
    const auto cells = static_cast<std::size_t>((g.nx - 1) * (g.ny - 1) + 4 * (g.nx - 1) + 4 * (g.ny - 1));
    CHECK(s.indices.size() == cells * 6);
    // Its triangles all face the way their corners do.
    bool outward = true;
    for (std::size_t i = 0; i + 2 < s.indices.size(); i += 3) {
        const float *a = &s.positions[s.indices[i] * 3], *b = &s.positions[s.indices[i + 1] * 3], *c = &s.positions[s.indices[i + 2] * 3];
        const std::array<float, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]}, v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        const float up = u[0] * v[1] - u[1] * v[0];
        outward = outward && up > -0.3f;
    }
    CHECK(outward);

    add(2, 4, 10, 10, 6);
    CHECK(lay().first.size() == 1);
    // A greenhouse has none, while round and diagonal roofs and a mansard do. A mansard's ends flat.
    lot.roofs.clear();
    add(3, 15, 10, 10, 6);
    CHECK(lay().first.empty());
    lot.roofs.clear();
    for (const std::uint32_t type : {7u, 8u, 9u, 6u}) {
        add(type, type, 10 + 20 * static_cast<float>(type % 3), type == 6 ? 40.0f : 10.0f, type == 6 ? 20.0f : 5.0f);
    }
    const auto [others, all] = lay();
    CHECK(others.size() == 4 && all.size() == 4);
    for (const auto& r : others) {
        const auto& p = r.surface;
        CHECK(std::ranges::all_of(p.positions, [](float x) { return std::isfinite(x); }) && std::ranges::all_of(p.normals, [](float x) { return std::isfinite(x); }));
        CHECK(std::ranges::all_of(p.indices, [&](std::uint32_t i) { return i < p.positions.size() / 3; }));
    }
    if (others.size() == 4 && all[3].grid) {
        float top = 0;
        for (std::size_t i = 2; i < others[3].surface.positions.size(); i += 3) {
            top = std::max(top, others[3].surface.positions[i]);
        }
        CHECK(std::abs(top - (3.4f - 0.42f)) < 0.01f);
    }
}

// Plants change with the neighborhood's season, as far as the game has models and materials for it.
void plantsWearTheSeason() {
    using namespace ts2::scene;
    const std::set<std::string> models{"oakSWX01", "oakSWX03", "oakSWX04", "oakSWX05", "oakSWX06", "oakSWX03LOD90", "firSWX05", "cactusSWX00"};
    const auto has = [&](const std::string& name) { return models.contains(name); };
    const SeasonLook spring{0}, summer{}, autumn{2}, winter{3}, someSnow{3, true, 1}, muchSnow{3, true, 2};
    CHECK(seasonModelName("oak", spring, has) == "oakSWX01");
    CHECK(seasonModelName("oak", summer, has) == "oak");
    CHECK(seasonModelName("oak", autumn, has) == "oakSWX03");
    CHECK(seasonModelName("oakLOD90", autumn, has) == "oakSWX03LOD90");
    CHECK(seasonModelName("oak", winter, has) == "oakSWX04");
    CHECK(seasonModelName("oak", someSnow, has) == "oakSWX05");
    CHECK(seasonModelName("oak", muchSnow, has) == "oakSWX06");
    // Hail isn't snow, and snow left over in another season doesn't show.
    CHECK(seasonModelName("oak", {3, false, 2}, has) == "oakSWX04");
    CHECK(seasonModelName("oak", {2, true, 2}, has) == "oakSWX03");
    // What is missing falls back: much snow to some, snow to winter, winter to the plain model.
    CHECK(seasonModelName("fir", muchSnow, has) == "firSWX05");
    CHECK(seasonModelName("fir", winter, has) == "fir");
    // A lot saved in another season.
    CHECK(seasonModelName("oakSWX06", autumn, has) == "oakSWX03");
    CHECK(seasonModelName("oakSWX06", summer, has) == "oak");
    CHECK(seasonExtraName("cactus", muchSnow, has) == "cactusSWX00");
    // Under a roof it is winter without snow.
    CHECK(seasonModelName("oak", underRoof(muchSnow), has) == "oakSWX04");
    CHECK(seasonExtraName("cactus", someSnow, has).empty() && seasonExtraName("oak", muchSnow, has).empty());
    CHECK(seasonExtraName("cactusSWX00", muchSnow, has).empty());

    const std::set<std::string> paints{"grass-01-hsnow", "grass-01-lsnow"};
    const auto painted = [&](const std::string& name) { return paints.contains(name); };
    CHECK(seasonPaintName("grass-01", muchSnow, painted) == "grass-01-hsnow" && seasonPaintName("grass-01", someSnow, painted) == "grass-01-lsnow");
    CHECK(seasonPaintName("grass-01", winter, painted) == "grass-01" && seasonPaintName("rock", muchSnow, painted) == "rock");
    CHECK(seasonPaintName("grass-01", {3, false, 2}, painted) == "grass-01");

    const std::set<std::string> materials{"oakSWX03_leafSWX03_red", "oakSWX04_bark"};
    const auto made = [&](const std::string& name) { return materials.contains(name); };
    CHECK(seasonMaterialName("oak_leaf_red", autumn, made) == "oakSWX03_leafSWX03_red");
    CHECK(seasonMaterialName("oak_leaf_red", winter, made) == "oak_leaf_red");
    CHECK(seasonMaterialName("oakSWX03_leafSWX03_red", summer, made) == "oak_leaf_red");
    CHECK(seasonMaterialName("oak_bark", winter, made) == "oakSWX04_bark");
    CHECK(seasonMaterialName("a__b", winter, made) == "a__b" && seasonMaterialName("_null", winter, made) == "_null");

    ts2::weather::Weather weather;
    CHECK(seasonLook(weather) == summer);
    weather.values[ts2::weather::Weather::kSeason] = 3;
    weather.values[ts2::weather::Weather::kAccumulationType] = 1;
    weather.values[ts2::weather::Weather::kAccumulationLevel] = 2;
    CHECK(seasonLook(weather) == muchSnow);

    auto resources = testres::squareModel("cactus");
    const auto snow = testres::squareModel("cactusSWX00");
    resources.insert(resources.end(), snow.begin(), snow.end());
    const auto root = testres::gameFolder("neots2-season-look-test", resources);
    {
        Assets assets(root);
        SceneBuilder builder(assets);
        const int bare = builder.model("cactus", {});
        CHECK(bare >= 0 && builder.withSnowModel("cactus", bare) == bare);
        builder.setSeason(muchSnow);
        const int snowed = builder.withSnowModel("cactus", bare);
        CHECK(snowed != bare && snowed >= 0);
        if (bare >= 0 && snowed >= 0) {
            const auto& meshes = builder.scene().meshes;
            CHECK(meshes[static_cast<std::size_t>(snowed)].primitives.size() == 2 * meshes[static_cast<std::size_t>(bare)].primitives.size());
        }
        CHECK(builder.withSnowModel("cactus", bare) == snowed);
    }
    std::filesystem::remove_all(root);
}

void farPlantsFindTheirDetailedModel() {
    using namespace ts2::scene;
    std::vector<testres::Resource> resources;
    const auto add = [&](const std::string& model, float height) {
        auto made = testres::squareModel(model);
        made[3] = {testres::keyOf(testres::kGmdc, model + "_tslocator_gmdc"),
                   testres::mesh(model + "_tslocator_gmdc", "square", {0, 0, 0, 1, 0, 0, 1, 0, height, 0, 0, height}, {0, 1, 1, 1, 1, 0, 0, 0}, {0, 1, 2, 0, 2, 3})};
        resources.insert(resources.end(), made.begin(), made.end());
    };
    add("birch", 4);
    add("birchlod90", 6);
    add("bush", 1);
    add("bushlod90", 6);
    add("lonelod90", 6);
    add("treeelm", 4);
    add("treeelmlod90", 6);
    add("treeelmswx04", 4);
    add("treeelmswx04lod90", 6);
    resources.push_back({testres::keyOf(testres::kTxmt, "elm_red_txmt"), testres::material("elm_red_txmt", "StandardMaterial", {})});
    const auto root = testres::gameFolder("neots2-tree-detail-test", resources);
    {
        Assets assets(root);
        SceneBuilder builder(assets);
        const int simple = builder.model("birchLOD90", {});
        const int detailed = detailedPlant(builder, "birchLOD90", simple);
        CHECK(simple >= 0 && detailed >= 0 && detailed != simple);
        if (detailed >= 0) {
            const auto& made = builder.scene().meshes[static_cast<std::size_t>(detailed)].primitives;
            CHECK(made.size() == 1 && *std::ranges::max_element(made[0].positions) == 6.0f);
        }
        CHECK(detailedPlant(builder, "bushLOD90", builder.model("bushLOD90", {})) == -1);
        CHECK(detailedPlant(builder, "loneLOD90", builder.model("loneLOD90", {})) == -1);
        CHECK(detailedPlant(builder, "birch", builder.model("birch", {})) == -1);
        CHECK(detailedPlant(builder, "birchLOD90", -1) == -1);
        // In winter its looks keep the colours of the tree.
        SceneBuilder winter(assets);
        winter.setSeason({3});
        CHECK(winter.seasonModel("treeElmLOD90") == "treeElmSWX04LOD90");
        const int bare = winter.model("treeElmSWX04LOD90", {});
        std::map<int, int> softened;
        const auto looks = plantLooks(winter, "treeElmSWX04LOD90", bare, detailedPlant(winter, "treeElmSWX04LOD90", bare), softened);
        CHECK(looks.size() == kTreeLooks && looks[0] >= 0);
        for (const int look : looks) {
            const auto& meshes = winter.scene().meshes;
            const auto& materials = winter.scene().materials;
            const auto colour = [&](int mesh) { return materials[static_cast<std::size_t>(meshes[static_cast<std::size_t>(mesh)].primitives[0].material)].color; };
            CHECK(look >= 0 && colour(look) == colour(looks[0]));
        }
        // A lot's tree keeps its own size and its colour. A colour the full model lacks gives none, and
        // neither do objects that aren't trees.
        using Colours = std::vector<ts2::scenegraph::MaterialOverride>;
        const int far = builder.model("treeElmLOD90", {});
        const int tree = detailedLotTree(builder, "treeElmLOD90", far, Colours{{"elmLOD90_red", "squareLOD90"}});
        CHECK(far >= 0 && tree >= 0);
        if (tree >= 0) {
            const auto& made = builder.scene().meshes[static_cast<std::size_t>(tree)].primitives;
            CHECK(made.size() == 1 && *std::ranges::max_element(made[0].positions) == 4.0f && made[0].material == builder.material("elm_red"));
        }
        CHECK(detailedLotTree(builder, "treeElmLOD90", far, Colours{{"elmLOD90_blue", "squareLOD90"}}) == -1);
        CHECK(detailedLotTree(builder, "birchLOD90", simple, {}) == -1);
    }
    std::filesystem::remove_all(root);
}

// The other birches' detailed tree: as high and as wide as the picture it stands for, with its leaves
// tinted like the picture's. A picture without leaves makes none.
void treesTakeTheShapeOfTheirPicture() {
    using namespace ts2::scene;
    Scene scene;
    const auto picture = [&](std::array<std::uint8_t, 4> pixel) {
        Image image;
        image.width = image.height = 1;
        image.rgba = {pixel.begin(), pixel.end()};
        scene.images.push_back(image);
        Material material;
        material.image = static_cast<int>(scene.images.size()) - 1;
        scene.materials.push_back(material);
        return static_cast<int>(scene.materials.size()) - 1;
    };
    const int leaves = picture({40, 100, 40, 255}), dark = picture({20, 50, 20, 255}), bark = picture({200, 200, 200, 255});
    const auto upright = [](int material, const char* group, float halfWidth, float bottom, float top) {
        Primitive p;
        p.material = material;
        p.group = group;
        p.positions = {-halfWidth, 0, bottom, halfWidth, 0, bottom, halfWidth, 0, top, -halfWidth, 0, top};
        p.normals = {0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0};
        p.uvs = {0, 1, 1, 1, 1, 0, 0, 0};
        p.indices = {0, 1, 2, 0, 2, 3};
        return p;
    };
    Mesh full, simple, bare;
    full.primitives = {upright(bark, "treebirchsingle_bark", 0.1f, 0, 6), upright(leaves, "foliage", 2, 2, 6)};
    simple.primitives = {upright(dark, "treebirch01_diffuse", 3, 3, 9)};
    bare.primitives = {upright(bark, "treebirch01_diffuse", 3, 3, 9)};
    for (const int kind : {1, 2, 3}) {
        const Mesh shaped = shapedTree(scene, full, simple, kind);
        CHECK(shaped.primitives.size() == 2);
        if (shaped.primitives.size() != 2) {
            return;
        }
        const Primitive& crown = shaped.primitives[1];
        float widest = 0, highest = 0;
        for (std::size_t i = 0; i + 2 < crown.positions.size(); i += 3) {
            widest = std::max(widest, std::hypot(crown.positions[i], crown.positions[i + 1]));
            highest = std::max(highest, crown.positions[i + 2]);
        }
        CHECK(std::abs(highest - 9) < 0.5f && std::abs(widest - 3) < 0.5f);
        CHECK(crown.material != leaves && scene.materials[static_cast<std::size_t>(crown.material)].color[1] < 1);
    }
    CHECK(scene.materials[static_cast<std::size_t>(leaves)].color[1] == 1);
    CHECK(shapedTree(scene, full, bare, 1).primitives.empty());
    CHECK(shapedTree(scene, bare, simple, 1).primitives.empty());
    CHECK(shapedTree(scene, full, Mesh{}, 1).primitives.empty());
    // A bare winter tree takes the summer trees' shape and keeps its own colours.
    Mesh winter = full;
    winter.primitives[1].group = "foliageswx04";
    winter.primitives[1].material = bark;
    const SeasonTrees season{winter, bare};
    const Mesh summer = shapedTree(scene, full, simple, 1), cold = shapedTree(scene, full, simple, 1, &season);
    CHECK(cold.primitives.size() == 2 && cold.primitives[1].material == bark && cold.primitives[1].positions == summer.primitives[1].positions);
}

// Each bush of a hedge of pictures gets the tree's crown at its own place, size and colour, without the
// tree's flowers and trunk. One bush alone, a hedge that is already detailed and broken indices make none.
void hedgesGetTheLeavesOfATree() {
    using namespace ts2::scene;
    Scene scene;
    const auto picture = [&](std::array<std::uint8_t, 4> pixel) {
        Image image;
        image.width = image.height = 1;
        image.rgba = {pixel.begin(), pixel.end()};
        scene.images.push_back(image);
        Material material;
        material.image = static_cast<int>(scene.images.size()) - 1;
        scene.materials.push_back(material);
        return static_cast<int>(scene.materials.size()) - 1;
    };
    const int leaves = picture({50, 100, 40, 255}), dark = picture({20, 50, 20, 255}), flower = picture({200, 20, 20, 255});
    const auto upright = [](int material, float x, float halfWidth, float bottom, float top) {
        Primitive p;
        p.material = material;
        p.positions = {x - halfWidth, 0, bottom, x + halfWidth, 0, bottom, x + halfWidth, 0, top, x - halfWidth, 0, top};
        p.normals = {0, -1, 0, 0, -1, 0, 0, -1, 0, 0, -1, 0};
        p.uvs = {0, 1, 1, 1, 1, 0, 0, 0};
        p.indices = {0, 1, 2, 0, 2, 3};
        return p;
    };
    // The same picture along the other axis, around the same middle.
    const auto crossed = [](Primitive p, float x) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            p.positions[i + 1] = p.positions[i] - x;
            p.positions[i] = x;
        }
        return p;
    };
    Mesh full, hedge, one, detailed, broken;
    full.primitives = {upright(flower, 0, 1, 3, 4), upright(leaves, 0, 0.1f, 0, 1), upright(leaves, 0, 2, 2, 6)};
    one.primitives = {upright(dark, -5, 3, 0, 4), crossed(upright(dark, -5, 3, 0, 4), -5)};
    hedge = one;
    hedge.primitives.push_back(upright(leaves, 5, 1.5f, 1, 7));
    hedge.primitives.push_back(crossed(upright(leaves, 5, 1.5f, 1, 7), 5));
    const Mesh shaped = shapedHedge(scene, full, hedge);
    CHECK(shaped.primitives.size() == 2);
    if (shaped.primitives.size() != 2) {
        return;
    }
    const float middle[] = {-5, 5}, half[] = {3, 1.5f}, low[] = {0, 1}, high[] = {4, 7};
    for (std::size_t b = 0; b < 2; ++b) {
        const Primitive& bush = shaped.primitives[b];
        for (std::size_t i = 0; i + 2 < bush.positions.size(); i += 3) {
            CHECK(std::abs(bush.positions[i] - middle[b]) <= half[b] + 0.01f);
            CHECK(std::abs(bush.positions[i + 2] - low[b]) < 0.01f || std::abs(bush.positions[i + 2] - high[b]) < 0.01f);
        }
    }
    const auto green = [&](std::size_t b) { return scene.materials[static_cast<std::size_t>(shaped.primitives[b].material)].color[1]; };
    CHECK(green(0) < green(1) && scene.materials[static_cast<std::size_t>(leaves)].color[1] == 1);

    CHECK(shapedHedge(scene, full, one).primitives.empty());
    CHECK(shapedHedge(scene, full, Mesh{}).primitives.empty());
    CHECK(shapedHedge(scene, Mesh{}, hedge).primitives.empty());
    detailed = hedge;
    for (int i = 0; i < 1001; ++i) {
        detailed.primitives[0].indices.insert(detailed.primitives[0].indices.end(), {0, 1, 2});
    }
    CHECK(shapedHedge(scene, full, detailed).primitives.empty());
    broken = hedge;
    broken.primitives[0].indices[0] = 99;
    CHECK(shapedHedge(scene, full, broken).primitives.empty());
    CHECK(shapedHedge(scene, broken, hedge).primitives.empty());
}

// Each tree of a clump of pictures becomes the full tree in its own place and height. Trees of one colour share
// a primitive, and a fence stays as it is. A clump that is already detailed and broken indices make none.
void clumpsGetFullTrees() {
    using namespace ts2::scene;
    Scene scene;
    const auto picture = [&](std::array<std::uint8_t, 4> pixel) {
        Image image;
        image.width = image.height = 1;
        image.rgba = {pixel.begin(), pixel.end()};
        scene.images.push_back(image);
        Material material;
        material.image = static_cast<int>(scene.images.size()) - 1;
        scene.materials.push_back(material);
        return static_cast<int>(scene.materials.size()) - 1;
    };
    const int leaves = picture({50, 100, 40, 255}), dark = picture({20, 50, 20, 255}), iron = picture({40, 40, 40, 255});
    const auto upright = [](int material, float x, float halfWidth, float bottom, float top) {
        Primitive p;
        p.group = "foliage";
        p.material = material;
        p.positions = {x - halfWidth, 0, bottom, x + halfWidth, 0, bottom, x + halfWidth, 0, top, x - halfWidth, 0, top};
        p.uvs = {0, 1, 1, 1, 1, 0, 0, 0};
        p.indices = {0, 1, 2, 0, 2, 3};
        return p;
    };
    Mesh full, clump;
    full.primitives = {upright(leaves, 0, 2, 2, 6)};
    clump.primitives = {upright(iron, 0, 1, 0, 1), upright(dark, -10, 3, 4, 12), upright(leaves, 0, 2, 2, 6), upright(dark, 10, 3, 4, 12)};
    const Mesh shaped = shapedClump(scene, full, clump);
    CHECK(shaped.primitives.size() == 3);
    if (shaped.primitives.size() != 3) {
        return;
    }
    CHECK(shaped.primitives[0].material == iron && shaped.primitives[0].positions == clump.primitives[0].positions);
    const Primitive &pair = shaped.primitives[1], &middle = shaped.primitives[2];
    CHECK(pair.positions.size() == 24 && pair.uvs.size() == 16 && pair.indices.size() == 12 && middle.positions.size() == 12);
    for (std::size_t i = 0; i + 2 < pair.positions.size(); i += 3) {
        CHECK(std::abs(pair.positions[i] - (i < 12 ? -10.0f : 10.0f)) < 4 && pair.positions[i + 2] < 12.1f);
    }
    CHECK(std::ranges::all_of(pair.indices.begin() + 6, pair.indices.end(), [](std::uint32_t i) { return i >= 4 && i < 8; }));
    CHECK(std::abs(middle.positions[0]) < 3 && std::abs(*std::ranges::max_element(middle.positions) - 6) < 0.1f);

    CHECK(shapedClump(scene, full, Mesh{}).primitives.empty() && shapedClump(scene, Mesh{}, clump).primitives.empty());
    Mesh detailed = clump, broken = clump;
    for (int i = 0; i < 1001; ++i) {
        detailed.primitives[1].indices.insert(detailed.primitives[1].indices.end(), {0, 1, 2});
    }
    CHECK(shapedClump(scene, full, detailed).primitives.empty());
    broken.primitives[1].indices[0] = 99;
    CHECK(shapedClump(scene, full, broken).primitives.empty() && shapedClump(scene, broken, clump).primitives.empty());
}

// Every look of a tree but the first has another size and colour, and stands on the ground at its trunk. A
// mirrored one still shows its outer sides. A place always picks the same look, and many places pick all.
void treesOfOneKindLookDifferent() {
    using namespace ts2::scene;
    Scene scene;
    scene.materials.resize(1);
    Primitive p;
    p.material = 0;
    p.positions = {0, 0, 0, 1, 0, 4, 0, 1, 4};
    p.indices = {0, 1, 2};
    p.lighter.push_back({0.1f, {0, 1, 2}});
    const auto normal = [](const Primitive& of, const std::vector<std::uint32_t>& indices) {
        const float *a = &of.positions[indices[0] * 3], *b = &of.positions[indices[1] * 3], *c = &of.positions[indices[2] * 3];
        return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    };
    Mesh tree;
    tree.primitives = {p};
    for (std::size_t look = 0; look < kTreeLooks; ++look) {
        const Mesh varied = variedTree(scene, tree, look);
        CHECK(varied.primitives.size() == 1);
        const Primitive& own = varied.primitives.at(0);
        CHECK((own.positions == p.positions) == (look == 0) && (own.material == 0) == (look == 0));
        CHECK(own.positions[0] == 0 && own.positions[1] == 0 && own.positions[2] == 0);
        CHECK(normal(own, own.indices) > 0 && own.lighter.at(0).indices == own.indices);
    }
    std::vector<int> picked(kTreeLooks);
    for (int x = 0; x < 20; ++x) {
        for (int y = 0; y < 10; ++y) {
            const std::array<float, 3> at{static_cast<float>(x) * 10, static_cast<float>(y) * 10, 300};
            const std::size_t look = plantLookAt(at, kTreeLooks);
            CHECK(look < kTreeLooks && look == plantLookAt(at, kTreeLooks));
            ++picked.at(look);
        }
    }
    CHECK(std::ranges::all_of(picked, [](int n) { return n > 10 && n < 45; }));
    CHECK(plantLookAt({1, 2, 3}, 0) == 0);
}

// A pine takes the lot fir's boughs twice, at its own height, width and colour, hanging down but never below
// the ground, and the trunk once, a little lower. A brown pine counts too, though nothing in it is green, and gets olive.
void pinesTakeTheFirsBoughs() {
    using namespace ts2::scene;
    Scene scene;
    for (const std::array<std::uint8_t, 4>& color : {std::array<std::uint8_t, 4>{40, 60, 30, 255}, {80, 70, 60, 255}, {60, 50, 20, 255}}) {
        Image image;
        image.width = image.height = 1;
        image.rgba.assign(color.begin(), color.end());
        scene.images.push_back(image);
        Material material;
        material.image = static_cast<int>(scene.images.size()) - 1;
        scene.materials.push_back(material);
    }
    // A triangle that reaches this far out to both sides, low down, and up to this height.
    const auto plant = [](int material, float reach, float height) {
        Primitive p;
        p.material = material;
        p.positions = {-reach, 0, 2, reach, 0, 2, 0, 0, height};
        p.normals = {0, 0, 1, 0, 0, 1, 0, 0, 1};
        p.uvs = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
        p.indices = {0, 1, 2};
        return p;
    };
    Mesh fir, pine;
    fir.primitives = {plant(0, 2, 10), plant(1, 0.5f, 8)};
    pine.primitives = {plant(2, 4, 20)};
    const Mesh one = shapedPine(scene, fir, pine);
    CHECK(one.primitives.size() == 3);
    for (const std::size_t set : {0, 1}) {
        const Primitive& boughs = one.primitives.at(set);
        CHECK(std::abs(boughs.positions.at(8) - 20) < 0.01f);
        CHECK(boughs.positions.at(5) < 4 && boughs.positions.at(5) > 0);
        // The hanging end faces outwards as well as up.
        CHECK(boughs.normals.at(3) > 0.1f && boughs.normals.at(5) > 0.1f);
    }
    CHECK(std::abs(one.primitives.at(0).positions.at(3) - 4) < 0.01f);
    CHECK(one.primitives.at(1).positions.at(5) < one.primitives.at(0).positions.at(5));
    const Primitive& trunk = one.primitives.at(2);
    CHECK(trunk.material == 1 && trunk.positions.at(8) < 20 && trunk.positions.at(8) > 19);
    const auto& needles = scene.materials.at(static_cast<std::size_t>(one.primitives.at(0).material)).color;
    // Its brown turns olive, with less red than green. The fir's own material stays.
    CHECK(needles[0] * 40 < needles[1] * 60 * 0.75f && needles[0] * 40 > needles[2] * 30);
    CHECK(scene.materials[0].color[0] == scene.materials[1].color[0]);
    CHECK(shapedPine(scene, fir, Mesh{}).primitives.empty() && shapedPine(scene, Mesh{}, pine).primitives.empty());
    fir.primitives[0].indices[0] = 99;
    CHECK(shapedPine(scene, fir, pine).primitives.empty());
}

// A neon green gets some red and blue and stays a green. Natural greens, bark and alpha stay as they are,
// and so do the plant's own pictures. Two plants with one picture share its softer copy.
void neonGreensGetSofter() {
    using namespace ts2::scene;
    Scene scene;
    Image image;
    image.width = 4;
    image.height = 1;
    image.rgba = {30, 110, 0, 200, 54, 87, 36, 255, 90, 70, 50, 255, 0, 0, 0, 0};
    scene.images.push_back(image);
    scene.materials.resize(2);
    scene.materials[0].image = 0;
    scene.materials[1].image = 9;
    Mesh plant;
    plant.primitives.resize(3);
    plant.primitives[0].material = 0;
    plant.primitives[1].material = 1;
    std::map<int, int> softened;
    const Mesh soft = softerGreens(scene, plant, softened), again = softerGreens(scene, plant, softened);
    CHECK(scene.images.size() == 2 && scene.images[0].rgba == image.rgba);
    CHECK(soft.primitives.at(1).material == 1 && soft.primitives.at(2).material == -1);
    for (const Mesh* mesh : {&soft, &again}) {
        CHECK(scene.materials.at(static_cast<std::size_t>(mesh->primitives.at(0).material)).image == 1);
    }
    const auto& pixels = scene.images[1].rgba;
    CHECK(pixels[0] > 30 && pixels[1] < 110 && pixels[1] > pixels[0] && pixels[2] > 0 && pixels[3] == 200);
    CHECK(std::equal(pixels.begin() + 4, pixels.end(), image.rgba.begin() + 4));
}

// Lists of fewer triangles: a flat grid needs only its rim, a leaf drawn from both sides keeps its size
// and its sides, and a crown of many leaves gets fewer, larger ones. The full list stays as it is.
void smallMeshesTakeFewerTriangles() {
    using namespace ts2::scene;
    const auto extent = [](const Primitive& p, const std::vector<std::uint32_t>& indices, std::size_t axis) {
        float low = 1e9f, high = -1e9f;
        for (const std::uint32_t v : indices) {
            low = std::min(low, p.positions[v * 3 + axis]);
            high = std::max(high, p.positions[v * 3 + axis]);
        }
        return high - low;
    };
    Primitive grid;
    for (std::uint32_t y = 0; y <= 8; ++y) {
        for (std::uint32_t x = 0; x <= 8; ++x) {
            grid.positions.insert(grid.positions.end(), {static_cast<float>(x), 0, static_cast<float>(y)});
            grid.normals.insert(grid.normals.end(), {0, -1, 0});
            grid.uvs.insert(grid.uvs.end(), {static_cast<float>(x) / 8, static_cast<float>(y) / 8});
            if (x < 8 && y < 8) {
                const std::uint32_t a = y * 9 + x;
                grid.indices.insert(grid.indices.end(), {a, a + 1, a + 10, a, a + 10, a + 9});
            }
        }
    }
    const auto addLeaf = [](Primitive& p, float x, float z) {
        for (const float side : {-1.0f, 1.0f}) {
            const auto first = static_cast<std::uint32_t>(p.positions.size() / 3);
            p.positions.insert(p.positions.end(), {x, 0, z, x + 0.2f, 0, z, x + 0.2f, 0, z + 0.2f, x, 0, z + 0.2f});
            for (int k = 0; k < 4; ++k) {
                p.normals.insert(p.normals.end(), {0, side, 0});
            }
            p.uvs.insert(p.uvs.end(), {0, 0, 1, 0, 1, 1, 0, 1});
            if (side < 0) {
                p.indices.insert(p.indices.end(), {first, first + 1, first + 2, first, first + 2, first + 3});
            } else {
                p.indices.insert(p.indices.end(), {first, first + 2, first + 1, first, first + 3, first + 2});
            }
        }
    };
    Primitive crown;
    for (int i = 0; i < 100; ++i) {
        addLeaf(crown, static_cast<float>(i % 10) * 0.5f, 3 + static_cast<float>(i / 10) * 0.5f);
    }
    Mesh mesh;
    mesh.primitives = {grid, crown};
    // Broken normals and texture coordinates don't keep it going without end.
    Mesh unlit = mesh;
    for (Primitive& p : unlit.primitives) {
        std::ranges::fill(p.normals, std::numeric_limits<float>::quiet_NaN());
        std::ranges::fill(p.uvs, std::numeric_limits<float>::quiet_NaN());
    }
    makeLighter(unlit);
    CHECK(unlit.primitives[0].indices == grid.indices);
    makeLighter(mesh);
    const Primitive& flat = mesh.primitives[0];
    const Primitive& leaves = mesh.primitives[1];
    CHECK(flat.indices == grid.indices && leaves.indices == crown.indices);
    CHECK(flat.lighter.size() >= 2 && leaves.lighter.size() >= 2);
    if (flat.lighter.size() < 2 || leaves.lighter.size() < 2) {
        return;
    }
    CHECK(flat.lighter[0].indices.size() == 6 && flat.positions == grid.positions);
    CHECK(extent(flat, flat.lighter[0].indices, 0) == 8 && extent(flat, flat.lighter[0].indices, 2) == 8);
    const auto& fewest = leaves.lighter.back();
    CHECK(!fewest.indices.empty() && fewest.indices.size() <= crown.indices.size() / 2);
    CHECK(leaves.positions.size() == leaves.normals.size() && leaves.positions.size() / 3 == leaves.uvs.size() / 2);
    for (std::size_t t = 0; t + 2 < fewest.indices.size(); t += 3) {
        const std::vector<std::uint32_t> corner(fewest.indices.begin() + static_cast<std::ptrdiff_t>(t), fewest.indices.begin() + static_cast<std::ptrdiff_t>(t + 3));
        CHECK(extent(leaves, corner, 0) > 0.2f && extent(leaves, corner, 0) < 0.4f);
        // Its winding and its normals still agree.
        const auto at = [&](std::size_t k, std::size_t axis) { return leaves.positions[corner[k] * 3 + axis]; };
        const float facing = (at(1, 2) - at(0, 2)) * (at(2, 0) - at(0, 0)) - (at(1, 0) - at(0, 0)) * (at(2, 2) - at(0, 2));
        CHECK(facing * leaves.normals[corner[0] * 3 + 1] > 0);
    }
    for (std::size_t k = 1; k < leaves.lighter.size(); ++k) {
        CHECK(leaves.lighter[k].distance > leaves.lighter[k - 1].distance && leaves.lighter[k].indices.size() <= leaves.lighter[k - 1].indices.size());
    }
    // Broken meshes get none, and nothing is read outside them.
    Mesh broken;
    broken.primitives = {grid, grid, Primitive{}};
    broken.primitives[0].indices[4] = 900;
    broken.primitives[1].positions[5] = std::numeric_limits<float>::quiet_NaN();
    makeLighter(broken);
    CHECK(broken.primitives[0].lighter.empty() && broken.primitives[1].lighter.empty());
}

// On a lot with a level under the ground, as a pool brings, only the storey above the ground storey
// has floor sides and ceilings.
void theGroundStoreyHasNoFloorSides() {
    using namespace ts2;
    using namespace ts2::scene;
    content::Lot lot;
    array3d::Array3D floors;
    floors.width = floors.height = 2;
    floors.levels = 3;
    floors.elementSize = 8;
    floors.elements.assign(std::size_t{2} * 2 * 3 * 8, 0);
    for (const std::size_t level : {1, 2}) {
        for (std::size_t q = 0; q < 4; ++q) floors.elements[level * 4 * 8 + q * 2] = 1;  // tile (0, 0)
    }
    lot.grids[content::kFloorGridInstance] = floors;
    lot.floorPatterns[1] = {"abc", 1};
    lot.roomGraph.emplace();
    lot.roomGraph->firstLevel = -1;
    CHECK(content::groundGridLevel(lot) == 1);
    const auto root = testres::gameFolder("neots2-floor-sides-test", {});
    {
        Assets assets(root);
        SceneBuilder builder(assets);
        rebuildLotFloors(builder, lot, LightMaps{});
        int sides = 0, ceilings = 0;
        for (const auto& instance : builder.scene().instances) {
            if (instance.name == "floor edges" || instance.name == "ceilings") {
                ++(instance.name == "ceilings" ? ceilings : sides);
                CHECK(instance.level == 2);
            }
        }
        CHECK(sides == 1 && ceilings == 1);
    }
    std::filesystem::remove_all(root);
}

// The sea bed goes on around a beach lot's sea end and eases out beside it. Nothing is raised.
void theSeaBedGoesOnAroundABeachLot() {
    using namespace ts2::scene;
    constexpr std::uint32_t kColumns = 16, kRows = 14;
    constexpr float kWater = 100;
    constexpr float kShore[kRows] = {3, 3, 3, 1.5f, 0.6f, -0.4f, -1.5f, -2.7f, -3.9f, -5, -6, -7, -8, -9};
    const auto at = [](int x, int y) { return static_cast<std::size_t>(y) * kColumns + static_cast<std::size_t>(x); };
    std::vector<float> saved(static_cast<std::size_t>(kColumns) * kRows);
    for (int y = 0; y < static_cast<int>(kRows); ++y) {
        for (int x = 0; x < static_cast<int>(kColumns); ++x) {
            const bool dug = x >= 6 && x <= 9 && y >= 3 && y <= 5;
            saved[at(x, y)] = kWater + (dug ? (y == 5 ? -3.0f : 0.0f) : kShore[y]);
        }
    }
    LotFootprint footprint;
    footprint.x0 = 60;
    footprint.x1 = 90;
    footprint.y0 = 20;
    footprint.y1 = 50;
    footprint.place = Transform::at(60, 20, kWater, 0);
    CHECK(!beachLot(footprint, 10));
    footprint.beachSide = std::uint8_t{3};
    const auto lot = beachLot(footprint, 10);
    CHECK(lot && lot->dx == 0 && lot->dy == 1 && lot->x0 == 6 && lot->x1 == 9 && lot->y0 == 2 && lot->y1 == 5);
    if (!lot) {
        return;
    }
    auto heights = saved;
    deepenAroundBeachLots(heights, kColumns, kRows, kWater, std::span(&*lot, 1));
    for (int y = 0; y < static_cast<int>(kRows); ++y) {
        for (int x = 0; x < static_cast<int>(kColumns); ++x) {
            const bool onLot = x >= 6 && x <= 9 && y >= 2 && y <= 5;
            CHECK(heights[at(x, y)] <= saved[at(x, y)]);
            CHECK((!onLot && std::abs(x - 7.5f) < 5) || heights[at(x, y)] == saved[at(x, y)]);
        }
    }
    for (int y = 5; y + 1 < static_cast<int>(kRows); ++y) {
        CHECK(heights[at(7, y + 1)] < heights[at(7, y)]);
    }
    CHECK(heights[at(7, 8)] == saved[at(7, 8)]);
    CHECK(heights[at(10, 5)] < heights[at(11, 5)] && heights[at(11, 5)] < heights[at(12, 5)] && heights[at(12, 5)] < saved[at(13, 5)]);
    CHECK(heights[at(10, 5)] > heights[at(9, 5)]);

    // Turned a quarter, the beach runs along x. Broken places are left alone.
    footprint.place = Transform::at(60, 50, kWater, -1.5707963267948966f);
    const auto turned = beachLot(footprint, 10);
    CHECK(turned && turned->dx == 1 && turned->dy == 0);
    const BeachLot off{1, -5, -5, 40, 40, 1, 0};
    auto kept = saved;
    deepenAroundBeachLots(kept, kColumns, kRows, kWater, std::span(&off, 1));
    CHECK(kept == saved);
    kept.pop_back();
    const auto cut = kept;
    deepenAroundBeachLots(kept, kColumns, kRows, kWater, std::span(&*lot, 1));
    CHECK(kept == cut);
}

// Only a beach lot's imposter loses its ground well under the water.
void aBeachImposterLosesItsSunkenGround() {
    using namespace ts2::scene;
    PaintedTerrain terrain;
    terrain.waterLevel = 100;
    terrain.beachLots.push_back({5, 0, 0, 1, 1, 0, 1});
    const auto part = [](std::uint32_t lot, PaintedTerrain::ImposterPart::Kind kind) {
        PaintedTerrain::ImposterPart p;
        p.lot = lot;
        p.kind = kind;
        for (const float z : {101.0f, 98.0f, 97.0f, 97.0f}) {
            p.vertices.insert(p.vertices.end(), {0, 0, z, 0, 0, 0, 0});
        }
        // A broken file's last triangle names a missing vertex.
        p.indices = {0, 1, 2, 1, 2, 3, 1, 2, 9};
        return p;
    };
    using Kind = PaintedTerrain::ImposterPart::Kind;
    terrain.imposters = {part(5, Kind::Terrain), part(5, Kind::Wall), part(6, Kind::Terrain)};
    dropSunkenGround(terrain);
    CHECK(terrain.imposters[0].indices == std::vector<std::uint32_t>({0, 1, 2, 1, 2, 9}));
    CHECK(terrain.imposters[1].indices.size() == 9 && terrain.imposters[2].indices.size() == 9);
}

// With smooth lot skirts only ground the sea lies over is rounded. A hole in dry land lower than the
// sea keeps its saved corners.
void onlyTheSeaBedIsRounded() {
    using namespace ts2::scene;
    PaintedTerrain terrain;
    terrain.columns = terrain.rows = 6;
    terrain.heights.assign(36, 5.0f);
    terrain.waterLevel = 4;
    LotFootprint lot;
    lot.x0 = lot.y0 = 20;
    lot.x1 = 40;
    lot.y1 = 30;
    lot.place = Transform::at(20, 20, 5, 0);
    CHECK(!lotSea(terrain, lot, nullptr));
    // The neighborhood's ground at x 40 goes under water, so the sea lies over the lot's far tile.
    for (std::uint32_t y = 0; y < 6; ++y) {
        terrain.heights[static_cast<std::size_t>(y) * 6 + 4] = 1.0f;
    }
    const auto sea = lotSea(terrain, lot, nullptr);
    CHECK(sea && std::abs(sea->level + 1.0f) < 1e-4f && sea->areas.size() == 1);
    CHECK(sea && !sea->covers(5, 5) && sea->covers(15, 5));
    // Those tiles are the only ones lot view's sea haze covers: the two beside x 40 in each row.
    markSeaCover(terrain, lot, nullptr);
    CHECK(terrain.seaCover.size() == 25 && terrain.seaCover[2] == 0.0f && terrain.seaCover[3] == 1.0f && terrain.seaCover[4] == 1.0f);
    // The same hole in both halves of a lot whose whole ground is 1 under the sea's level.
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = 21;
    grid->height = 11;
    grid->levels = 1;
    grid->elementSize = 4;
    for (std::uint32_t x = 0; x < 21; ++x) {
        for (std::uint32_t y = 0; y < 11; ++y) {
            const float h = y == 5 && (x == 5 || x == 15) ? -4.0f : -2.0f;
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&h);
            grid->elements.insert(grid->elements.end(), bytes, bytes + 4);
        }
    }
    const auto drawn = Heights(grid).drawnGrid(0, 4, sea);
    const auto at = [&](std::size_t x, std::size_t y) { return drawn.at(x * 4 * 41 + y * 4); };
    CHECK(at(5, 5) == -4.0f && at(4, 5) == -2.0f && at(6, 5) == -2.0f);
    CHECK(at(15, 5) > -3.5f && at(14, 5) < -2.0f);
}

// A beach lot's bed meets its side edges without a wall.
void aBeachLotsBedMeetsItsEdges() {
    using namespace ts2::scene;
    // Shore at sea level up to y 10, 3 down by y 12, even over 10 tiles along both sides.
    auto grid = std::make_shared<ts2::array3d::Array3D>();
    grid->width = grid->height = 21;
    grid->levels = 1;
    grid->elementSize = 4;
    const auto saved = [](std::uint32_t x, std::uint32_t y) {
        const float past = std::max(0.0f, static_cast<float>(y) - 10);
        return x == 0 || x == 20 ? -0.3f * past : -std::min(3.0f, 1.5f * past);
    };
    for (std::uint32_t x = 0; x < 21; ++x) {
        for (std::uint32_t y = 0; y < 21; ++y) {
            const float h = saved(x, y);
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&h);
            grid->elements.insert(grid->elements.end(), bytes, bytes + 4);
        }
    }
    LotSea sea{-0.05f, {{0, 0, 20, 20}}};
    const auto wall = [&](const std::vector<float>& drawn) { return std::abs(drawn.at(1 * 4 * 81 + 13 * 4) - drawn.at(13 * 4)); };
    CHECK(wall(Heights(grid).drawnGrid(0, 4, sea)) > 0.5f);
    sea.beachLot = true;
    const auto drawn = Heights(grid).drawnGrid(0, 4, sea);
    CHECK(wall(drawn) < 0.15f);
    for (std::uint32_t y = 0; y < 21; ++y) {
        CHECK(std::abs(drawn.at(y * 4) - saved(0, y)) < 1e-4f && std::abs(drawn.at(80 * 81 + y * 4) - saved(20, y)) < 1e-4f);
        CHECK(drawn.at(40 * 81 + y * 4) < 0.1f && drawn.at(40 * 81 + y * 4) > -3.1f);
    }
    // Away from the sides, where Sims wade in, only the rounding moves the bed.
    for (std::uint32_t y = 10; y <= 14; ++y) {
        CHECK(drawn.at(40 * 81 + y * 4) <= saved(10, y) + 0.7f && drawn.at(40 * 81 + y * 4) > saved(10, y) - 1.0f);
    }
}

} // namespace

std::vector<Test> assetTests() {
    return {
        {"hand-made resources read back", handMadeResourcesReadBack},
        {"a rig gets only the clips bound to it", clipsFollowTheirOwnRig},
        {"assets find resources by name", assetsFindResourcesByName},
        {"assets keep a DXT texture's levels as stored", assetsKeepDxtLevelsAsStored},
        {"fence pieces are split anew after a redraw", fencePiecesAreSplitAnewAfterARedraw},
        {"the default skin is the first medium skin part", theDefaultSkinIsTheFirstMediumSkinPart},
        {"a shrunk DXT layer is compressed again", aShrunkDxtLayerIsCompressedAgain},
        {"a wall mask stays its own texture", aWallMaskStaysItsOwnTexture},
        {"walls cut down in snow fill window holes", wallsCutDownInSnowFillWindowHoles},
        {"terrain keeps its detail texture", terrainKeepsItsDetailTexture},
        {"a model is found at its key", aModelIsFoundAtItsKey},
        {"a name finds an object group resource without high instance", aNameFindsAnObjectGroupResourceWithoutHighInstance},
        {"neighborhood building materials show by day or night", neighborhoodBuildingMaterialsShowByDayOrNight},
        {"a part set draws a group its shape leaves out", aPartSetDrawsAGroupItsShapeLeavesOut},
        {"a null group is built with a script material", aNullGroupIsBuiltWithAScriptMaterial},
        {"only the Null type hides a group", onlyTheNullTypeHidesAGroup},
        {"lists leave custom content out when it is off", listsLeaveCustomContentOutWhenItIsOff},
        {"a hair part draws its strands as SimHair", aHairPartDrawsItsStrandsAsSimHair},
        {"a collar and fur are drawn as hair", aCollarAndFurAreDrawnAsHair},
        {"character files find their session group names", characterFilesFindTheirSessionGroupNames},
        {"a resource without high instance is found", aResourceWithoutHighInstanceIsFound},
        {"own models of two files stay apart", ownModelsOfTwoFilesStayApart},
        {"outfit answers stay on other assets", outfitAnswersStayOnOtherAssets},
        {"clothes are drawn over the skin by group", clothesAreDrawnOverTheSkinByGroup},
        {"faces without their skin take a stand-in", facesWithoutTheirSkinTakeAStandIn},
        {"outfits fall back to default parts", outfitsFallBackToDefaultParts},
        {"a work outfit keeps the Sim's own face", aWorkOutfitKeepsTheSimsOwnFace},
        {"a part's material is found in its record's group", aPartsMaterialIsFoundInItsRecordsGroup},
        {"business outfits are made and put on", businessOutfitsAreMadeAndPutOn},
        {"sims wear the last hair, top, bottom and body", simsWearTheLastHairTopBottomAndBody},
        {"catalog queries match as the game's", catalogQueriesMatchAsTheGames},
        {"outfits wear their version of a picked hair", outfitsWearTheirVersionOfAPickedHair},
        {"downloaded hair colours colour the face by their proxy", downloadedHairColoursColourTheFaceByTheirProxy},
        {"saved faces take a hair tone their age has", savedFacesTakeAHairToneTheirAgeHas},
        {"overlays suit the skin tone", overlaysSuitTheSkinTone},
        {"old everyday hairs and faces fit outerwear", oldEverydayHairsAndFacesFitOuterwear},
        {"first version parts know no young adults", firstVersionPartsKnowNoYoungAdults},
        {"part products come from their copies", partProductsComeFromTheirCopies},
        {"game sort leaves ties as the game", gameSortLeavesTiesAsTheGame},
        {"binned parts follow the game's order", binnedPartsFollowTheGamesOrder},
        {"removed items leave shared reference lists", removedItemsLeaveSharedReferenceLists},
        {"outfit parts name their keys in fields", outfitPartsNameTheirKeysInFields},
        {"cosmetics bins list face overlays", cosmeticsBinsListFaceOverlays},
        {"Bare bottoms follow the fitness", bareBottomsFollowTheFitness},
        {"special outfit collections fit the Sim", specialOutfitCollectionsFitTheSim},
        {"a vampire gets the body and scalp of its age", vampirePartsFitTheSim},
        {"teens age into adults", teensAgeIntoAdults},
        {"babies grow hair", babiesGrowHair},
        {"puppies grow up", puppiesGrowUp},
        {"edited Sims keep clothes for every age", editedSimsKeepClothesForEveryAge},
        {"edited Sims wear clothes as the clothes page", editedSimsWearClothesAsTheClothesPage},
        {"the head bin lists fitting templates", headBinListsFittingTemplates},
        {"edited Sims take a head", editedSimsTakeAHead},
        {"bin Sims give their build", binSimsGiveTheirBuild},
        {"edited Sims lose deleted parts", editedSimsLoseDeletedParts},
        {"working copies drop a body beside separates", workingCopiesDropABodyBesideSeparates},
        {"made Sims wear their uniform", madeSimsWearTheirUniform},
        {"made Sims take their outfit's hair", madeSimsTakeTheirOutfitsHair},
        {"outfits are picked and put on", outfitsArePickedAndPutOn},
        {"outfits are planned", outfitsArePlanned},
        {"neighbor outfits are checked", neighborOutfitsAreChecked},
        {"face templates move the face", faceTemplatesMoveTheFace},
        {"jewelry is worn outfit by outfit", jewelryPerOutfit},
        {"made Sims wear jewelry", editedSimsWearJewelry},
        {"models are built from their resources", modelsAreBuiltFromTheirResources},
        {"models keep their morphs", modelsKeepTheirMorphs},
        {"diagonal walls follow the ground at their middle", diagonalWallsFollowTheGroundAtTheirMiddle},
        {"moving textures and object water are read", movingTexturesAndObjectWaterAreRead},
        {"walls read their light from the floor up", wallsReadTheirLightFromTheFloorUp},
        {"models with missing parts are handled", modelsWithMissingPartsAreHandled},
        {"saved joints move the model", savedJointsMoveTheModel},
        {"saved joints move skinned groups", savedJointsMoveSkinnedGroups},
        {"joint hulls are clicked where their joints rest", jointHullsAreClickedWhereTheirJointsRest},
        {"skinned groups stand where their bones are", skinnedGroupsStandWhereTheirBonesAre},
        {"parts without a skeleton follow their holder", partsWithoutASkeletonFollowTheirHolder},
        {"models are made again at another detail", modelsAreMadeAgainAtAnotherDetail},
        {"a level without a click shape takes the first item's", aLevelWithoutAClickShapeTakesTheFirstItems},
        {"a hair's simpler twin is found by name", aHairsSimplerTwinIsFoundByName},
        {"a model with saved joints is made again with them", aModelWithSavedJointsIsMadeAgainWithThem},
        {"null materials draw nothing", nullMaterialsDrawNothing},
        {"collections list their items", collectionsListTheirItems},
        {"collections are made and changed", collectionsAreMadeAndChanged},
        {"create a sim collections list what they hold", createSimCollectionsListWhatTheyHold},
        {"shapes sit where their node puts them", shapesSitWhereTheirNodePutsThem},
        {"imposter objects come from its resource node", imposterObjectsComeFromItsResourceNode},
        {"a camera node keeps the nodes after it", aCameraNodeKeepsTheNodesAfterIt},
        {"a mirror camera keeps its plane", aMirrorCameraKeepsItsPlane},
        {"part pictures use their camera and lights", partPicturesUseTheirCameraAndLights},
        {"env cube reflection turns on as the game's", envCubeReflectionTurnsOnAsTheGames},
        {"specular turns on as the game's", specularTurnsOnAsTheGames},
        {"lot skirt meets the lot's edges", lotSkirtMeetsTheLotsEdges},
        {"the sea bed goes on around a beach lot", theSeaBedGoesOnAroundABeachLot},
        {"a beach imposter loses its sunken ground", aBeachImposterLosesItsSunkenGround},
        {"only the sea bed is rounded", onlyTheSeaBedIsRounded},
        {"a beach lot's bed meets its edges", aBeachLotsBedMeetsItsEdges},
        {"every container slot is kept", everyContainerSlotIsKept},
        {"plants wear the season", plantsWearTheSeason},
        {"snow lies on lots", snowLiesOnLots},
        {"deep snow lies on roofs", deepSnowLiesOnRoofs},
        {"far plants find their detailed model", farPlantsFindTheirDetailedModel},
        {"trees take the shape of their picture", treesTakeTheShapeOfTheirPicture},
        {"hedges get the leaves of a tree", hedgesGetTheLeavesOfATree},
        {"tree clumps get full trees", clumpsGetFullTrees},
        {"trees of one kind look different", treesOfOneKindLookDifferent},
        {"neon greens get softer", neonGreensGetSofter},
        {"pines take the fir's boughs", pinesTakeTheFirsBoughs},
        {"carts need something to go with", cartsNeedSomethingToGoWith},
        {"pet overlays come in the coat's colour", petOverlaysComeInTheCoatsColour},
        {"small meshes take fewer triangles", smallMeshesTakeFewerTriangles},
        {"the ground storey has no floor sides", theGroundStoreyHasNoFloorSides},
        {"effects play at a model's shape too", effectsPlayAtAModelsShapeToo},
        {"effect cubes follow their decorations", effectCubesFollowTheirDecorations},
        {"a newborn's face needs not every parent mesh", aNewbornsFaceNeedsNotEveryParentMesh},
        {"the language's textures win", theLanguagesTexturesWin},
        {"the language's faces are read", theLanguagesFacesAreRead},
        {"a missing texture is logged once", aMissingTextureIsLoggedOnce},
    };
}
