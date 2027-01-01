// Pictures, movies, models and animation data.
#include "test_support.hpp"
#include "scene/model_detail.hpp"
#include "formats/png_encode.hpp"
#include "scene/ground_decal.hpp"
#include "scene/neighborhood_decals.hpp"
#include "scene/normal_map.hpp"

namespace {

// Data list values of type 1 (a flag byte, any non-zero is true) and 4 (two floats).
void clipEffectEventsReadTheirKeys() {
    using ts2::anim::Event;
    Event e;
    e.type = ts2::anim::kEffectEvent;
    e.text = "effectName=cooking_steam boneName=l_hand op=softStart";
    const auto found = ts2::anim::effectEvent(e);
    CHECK(found && found->effect == "cooking_steam" && found->bone == "l_hand" && found->op == "softStart");
    e.text = "op=softStart\nboneName=neck\neffectName=x\n";
    const auto lines = ts2::anim::effectEvent(e);
    CHECK(lines && lines->effect == "x" && lines->bone == "neck" && lines->op == "softStart");
    e.text = "boneName=neck";
    CHECK(!ts2::anim::effectEvent(e));
    e.text = "effectName=x";
    e.type = ts2::anim::kSimAnticsEvent;
    CHECK(!ts2::anim::effectEvent(e));
}

void dataListReadsFlagsAndTwoFloatVectors() {
    std::vector<std::uint8_t> d;
    auto u32 = [&d](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    auto str = [&d](const std::string& s) {
        d.push_back(static_cast<std::uint8_t>(s.size()));
        d.insert(d.end(), s.begin(), s.end());
    };
    u32(0);
    u32(1);
    u32(0x6A836D56);
    str("cDataListExtension");
    u32(0x6A836D56);
    u32(1);
    str("cExtension");
    u32(0);
    u32(3);
    d.push_back(7);
    str("root");
    u32(2);
    d.push_back(1);
    str("on");
    d.push_back(5);
    d.push_back(4);
    str("uv");
    u32(std::bit_cast<std::uint32_t>(0.5f));
    u32(std::bit_cast<std::uint32_t>(2.0f));
    const auto lists = ts2::scenegraph::parseDataLists(d);
    CHECK(lists.size() == 1);
    const auto* on = lists[0].find("on");
    const auto* uv = lists[0].find("uv");
    CHECK(on != nullptr && on->type == ts2::scenegraph::DataValue::Type::Bool && on->integer == 1);
    CHECK(uv != nullptr && uv->type == ts2::scenegraph::DataValue::Type::Vector2 && (uv->floats == std::vector<float>{0.5f, 2.0f}));
}

void geometryNodesNameTheGroupsWithoutShadow() {
    std::vector<std::uint8_t> d;
    auto u32 = [&d](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    auto str = [&d](const std::string& s) {
        d.push_back(static_cast<std::uint8_t>(s.size()));
        d.insert(d.end(), s.begin(), s.end());
    };
    u32(0);
    u32(1);
    u32(0x6A836D56);
    str("cDataListExtension");
    u32(0x6A836D56);
    u32(1);
    str("cExtension");
    u32(0);
    u32(3);
    d.push_back(7);
    str("TSNoShadow");
    u32(3);
    d.push_back(2);
    str("Glow");
    u32(1);
    d.push_back(2);
    str("base");
    u32(0);
    d.push_back(1);
    str("shade");
    d.push_back(1);
    CHECK((ts2::scenegraph::noShadowGroups(d) == std::vector<std::string>{"glow"}));
}

// A shape part ends in a flag byte, a counted list of extra names and a number. Parts after one with
// extra names still read right.
void shapeSkipsPartExtraNames() {
    std::vector<std::uint8_t> d;
    auto u32 = [&d](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    auto str = [&d](const std::string& s) {
        d.push_back(static_cast<std::uint8_t>(s.size()));
        d.insert(d.end(), s.begin(), s.end());
    };
    auto block = [&](const std::string& name, std::uint32_t version) {
        str(name);
        u32(0);
        u32(version);
    };
    u32(0);
    u32(1);
    u32(0xFC6EB1F7);
    block("cShape", 8);
    block("cSGResource", 2);
    str("chair_shpe");
    block("cReferentNode", 1);
    block("cObjectGraphNode", 4);
    u32(0);
    str("chair");
    u32(0);  // detail levels
    u32(0);  // geometry nodes
    u32(2);
    str("body");
    str("body_txmt");
    d.push_back(0);
    u32(2);
    str("a");
    str("bb");
    u32(7);
    str("cushion");
    str("cushion_txmt");
    d.push_back(1);
    u32(0);
    u32(0);
    const auto shape = ts2::scenegraph::parseShape(d);
    CHECK(shape.parts.size() == 2 && shape.parts[1].group == "cushion" && shape.parts[1].material == "cushion_txmt");
}

void shapesAreDrawnAtTheDetailAskedFor() {
    ts2::scenegraph::Shape shape;
    shape.geometryNodes = {"near", "far", "farToo", "distant"};
    shape.detailLevels = {0, 15, 15, 90};
    using Levels = std::vector<std::uint32_t>;
    CHECK((ts2::scene::detailsToTry(shape, 0) == Levels{0}));
    CHECK((ts2::scene::detailsToTry(shape, 35) == Levels{15, 0}));
    CHECK((ts2::scene::detailsToTry(shape, 90) == Levels{90, 15, 0}));
    shape.detailLevels = {90, 90, 90, 90};
    CHECK((ts2::scene::detailsToTry(shape, 35) == Levels{90}));
    shape.detailLevels.clear();
    CHECK((ts2::scene::detailsToTry(shape, 35) == Levels{0}));
    CHECK(ts2::scene::detailsToTry({}, 35).empty());
}

void aShapeWithOneNodeHasSimplerTwinsByName() {
    using ts2::scene::simplerNodeName;
    CHECK(simplerNodeName("afHairPigtails_tslocator_gmnd", 15) == "afHairPigtailsLOD15_tslocator_gmnd");
    CHECK(simplerNodeName("plain", 15).empty());
    using Levels = std::vector<std::uint32_t>;
    ts2::scenegraph::Shape shape;
    CHECK(ts2::scene::twinLevels(shape).empty());
    shape.geometryNodes = {"near_gmnd"};
    shape.detailLevels = {0};
    CHECK((ts2::scene::twinLevels(shape) == Levels{15}));
    shape.namedLevels = {90, 20, 0, 15, 20, 31};
    CHECK((ts2::scene::twinLevels(shape) == Levels{15, 20}));
    shape.namedLevels = {90};
    CHECK(ts2::scene::twinLevels(shape).empty());
    shape.namedLevels.clear();
    shape.detailLevels = {15};
    CHECK(ts2::scene::twinLevels(shape).empty());
    shape.geometryNodes = {"near_gmnd", "far_gmnd"};
    shape.detailLevels = {0, 15};
    CHECK(ts2::scene::twinLevels(shape).empty());
}

// Before version 8 a shape's items refer to their geometry node by link (two bytes and the index in
// the links) instead of naming it. Version 6 has no level-of-detail list, as in lot imposters.
void shapeBeforeVersion8LinksItsGeometry() {
    for (const std::uint32_t version : {6u, 7u}) {
        std::vector<std::uint8_t> d;
        auto u32 = [&d](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        };
        auto str = [&d](const std::string& s) {
            d.push_back(static_cast<std::uint8_t>(s.size()));
            d.insert(d.end(), s.begin(), s.end());
        };
        auto block = [&](const std::string& name, std::uint32_t v) {
            str(name);
            u32(0);
            u32(v);
        };
        u32(1);
        u32(0xFFFFFFFF);
        u32(0xFF753AAF);
        u32(0x7BA3838C);
        u32(1);
        u32(0xFC6EB1F7);
        block("cShape", version);
        block("cSGResource", 2);
        str("imposter_shpe");
        block("cReferentNode", 1);
        block("cObjectGraphNode", 4);
        u32(0);
        str("");
        if (version > 6) {
            u32(0);  // detail levels
        }
        u32(1);
        u32(0);
        d.push_back(1);
        d.push_back(1);
        u32(0);
        u32(1);
        str("walls_1");
        str("wall1material");
        d.push_back(0);
        u32(0);
        u32(0);
        const auto shape = ts2::scenegraph::parseShape(d);
        CHECK(shape.geometryLinks.size() == 1 && shape.geometryLinks[0] == 0u && shape.geometryNodes[0].empty());
        CHECK(shape.parts.size() == 1 && shape.parts[0].material == "wall1material");
    }
}

void oldMeshVersionsParse() {
    for (const std::uint32_t version : {1u, 2u, 3u, 4u}) {
        std::vector<std::uint8_t> d;
        auto u32 = [&d](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        };
        auto str = [&d](const std::string& s) {
            d.push_back(static_cast<std::uint8_t>(s.size()));
            d.insert(d.end(), s.begin(), s.end());
        };
        auto indexList = [&](std::initializer_list<std::uint16_t> values) {
            u32(static_cast<std::uint32_t>(values.size()));
            for (const auto v : values) {
                if (version < 3) {
                    u32(v);
                } else {
                    d.push_back(static_cast<std::uint8_t>(v));
                    d.push_back(static_cast<std::uint8_t>(v >> 8));
                }
            }
        };
        u32(0);
        u32(1);
        u32(0xAC4F8687);
        str("cGeometryDataContainer");
        u32(0);
        u32(version);
        str("cSGResource");
        u32(0);
        u32(2);
        str("chair_tslocator_gmdc");
        u32(1);  // one element: a position
        u32(1);
        u32(0x5B830781);
        u32(0);
        u32(2);
        u32(0);
        u32(12);
        for (int i = 0; i < 3; ++i) u32(0);
        indexList({0});
        u32(1);  // one link
        indexList({0});
        u32(1);
        u32(1);
        indexList({});
        indexList({});
        indexList({});
        u32(1);  // one group
        u32(2);
        u32(0);
        str("seat");
        indexList({0, 0, 0});
        u32(0xFFFFFFFF);
        if (version > 1) {
            indexList({3, 4});
        }
        u32(0);  // no joints
        u32(2);  // two morphs: none, and a face morph
        str("");
        str("");
        str("faceblends");
        str("y_nose");
        // A bounding mesh of one triangle, then two joint hulls: an empty one and a triangle.
        auto hull = [&](float x) {
            u32(3);
            u32(3);
            for (int k = 0; k < 9; ++k) u32(std::bit_cast<std::uint32_t>(k == 0 ? x : 0.0f));
            for (const std::uint32_t i : {0u, 1u, 2u}) {
                if (version < 4) {
                    u32(i);
                    continue;
                }
                d.push_back(static_cast<std::uint8_t>(i));
                d.push_back(0);
            }
        };
        hull(5);
        u32(2);
        u32(0);
        hull(7);
        const auto mesh = ts2::scenegraph::parseMesh(d);
        CHECK(mesh.hullsRead && mesh.bounds.points.size() == 9 && mesh.bounds.points[0] == 5 && mesh.bounds.indices.size() == 3);
        CHECK(mesh.hulls.size() == 2 && mesh.hulls[0].points.empty() && mesh.hulls[1].points[0] == 7 && mesh.hulls[1].indices[2] == 2);
        // A broken end leaves the hulls unread and keeps the mesh.
        d.resize(d.size() - 5);
        const auto cut = ts2::scenegraph::parseMesh(d);
        CHECK(!cut.hullsRead && cut.hulls.empty() && cut.groups.size() == 1);
        CHECK(mesh.morphs.size() == 2 && mesh.morphs[0].group.empty() && mesh.morphs[1].group == "faceblends" && mesh.morphs[1].name == "y_nose");
        CHECK(mesh.version == version && mesh.links.size() == 1 && (mesh.links[0].elements == std::vector<std::uint16_t>{0}));
        CHECK(mesh.groups.size() == 1 && mesh.groups[0].name == "seat" && mesh.groups[0].indices.size() == 3);
        CHECK(mesh.groups[0].bones == (version > 1 ? std::vector<std::uint16_t>{3, 4} : std::vector<std::uint16_t>{}));
    }
}

// Textures before version 9 keep all mip levels in one block, largest first, and have no float
// after each texture (version 7) or no colour either (version 5). Version 7 has the name string.
void oldTextureVersionsParse() {
    for (const std::uint32_t version : {5u, 7u}) {
        std::vector<std::uint8_t> d;
        auto u32 = [&d](std::uint32_t v) {
            for (int i = 0; i < 4; ++i) d.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        };
        auto str = [&d](const std::string& s) {
            d.push_back(static_cast<std::uint8_t>(s.size()));
            d.insert(d.end(), s.begin(), s.end());
        };
        u32(0);
        u32(1);
        u32(0x1C4A276C);
        str("cImageData");
        u32(0);
        u32(version);
        str("cSGResource");
        u32(0);
        u32(2);
        str("wall_txtr");
        u32(2);  // 2 x 2
        u32(2);
        u32(3);  // a byte per pixel
        u32(2);  // two mip levels
        u32(0x3F800000);
        u32(1);  // one texture
        u32(0);
        if (version > 6) {
            str("");
        }
        u32(5);
        for (const std::uint8_t b : std::initializer_list<std::uint8_t>{1, 2, 3, 4, 9}) d.push_back(b);
        if (version >= 6) {
            u32(0xFF808080);
        }
        const auto image = ts2::scenegraph::parseImage(d);
        CHECK(image.mips.size() == 2 && (image.mips[0].data == std::vector<std::uint8_t>{9}));
        CHECK((image.mips[1].data == std::vector<std::uint8_t>{1, 2, 3, 4}));
        d.pop_back();
        bool threw = false;
        try {
            ts2::scenegraph::parseImage(d);
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
    }
}

// A clip made for one body size fits another as the game fits it: each sampled translation on the
// joint's stretch axis by factor = skeleton stretch / ((clip stretch - 1) x weight + 1), the root
// moved by (factor - 1) x the clip's root height while it is above the floor, other values scaled.
// An adult clip on a teen puts the root 0.0557 lower all through a climb (live: 0.055 to 0.056).
void clipsFitTheSkeletonsStretch() {
    using ts2::scene::Rig;
    Rig adultRig;
    adultRig.nodes.push_back({"root_trans", -1, {0, 0, 1.0122f}, {0, 0, 0, 1}});
    adultRig.nodes[0].stretchAxis = 2;
    adultRig.nodes.push_back({"pelvis", 0, {0, 0.111f, 0}, {0, 0, 0, 1}});
    adultRig.nodes[1].stretchAxis = Rig::kStretchNone;
    adultRig.nodes.push_back({"spine2", 1, {0, 0.16f, 0}, {0, 0, 0, 1}});
    adultRig.nodes[2].stretchWeight = 0.9f;
    const Rig teenRig = ts2::scene::stretched(adultRig, 0.94f);
    const auto clip = [](float bodyStretch) {
        auto a = std::make_shared<ts2::anim::Animation>();
        a->bodyStretch = bodyStretch;
        a->rootHeight = 0.9286f;
        for (const char* joint : {"root_trans", "pelvis", "spine2", "no_such_joint"}) {
            ts2::anim::Channel c;
            c.name = joint;
            c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000;
            for (int k = 0; k < 3; ++k) {
                c.components.push_back({{{0, 4.0f, 0.5f, 0.5f}}});
            }
            a->channels.push_back(c);
        }
        return a;
    };
    const auto adult = ts2::scene::bindAnimation(teenRig, clip(1.0f));
    const auto at = [&](const ts2::scene::RigAnimation& a, std::size_t node, std::array<float, 3> t) {
        return ts2::scene::fittedPlace(ts2::scene::placeFitAt(a, node), t, 0);
    };
    CHECK(std::fabs(at(adult, 0, {0, 0, 4})[2] - (4 - 0.06f * 0.9286f)) < 1e-5f);
    CHECK(std::fabs(at(adult, 0, {0, 0, 0.9286f})[2] - 0.8729f) < 1e-4f);
    CHECK((at(adult, 0, {1, 2, -0.5f}) == std::array<float, 3>{1, 2, -0.5f * 0.94f}));
    CHECK((at(adult, 1, {0, 4, 0}) == std::array<float, 3>{0, 4, 0}));
    // Joints other than the root have no height: positive values are scaled, by the unweighted
    // skeleton stretch for an adult clip.
    CHECK(std::fabs(at(adult, 2, {0, 4, 0})[1] - 3.76f) < 1e-5f);
    const auto teen = ts2::scene::bindAnimation(teenRig, clip(0.94f));
    CHECK((at(teen, 0, {0, 0, 4}) == std::array<float, 3>{0, 0, 4}));
    // A teen clip on a teen body: spine2's weight 0.9 leaves a factor of 0.94 / 0.946.
    CHECK(std::fabs(at(teen, 2, {0, 4, 0})[1] - 4 * 0.94f / 0.946f) < 1e-5f);
    // The clip's weight channel for root_trans (a chair's seated clips hold it at 1) takes the fit back
    // in proportion: at 1 the root keeps the clip's place, at 0.5 it moves half as far.
    auto seated = clip(1.0f);
    ts2::anim::Channel weight;
    weight.name = "root_trans";
    weight.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Scalar) << 22 | 0x8000;
    weight.components.push_back({{{0, 0.0f, 0, 0}, {1000, 1.0f, 0, 0}}});
    seated->channels.push_back(weight);
    const auto sits = ts2::scene::bindAnimation(teenRig, seated);
    const auto fitAt = [&](float ms) { return ts2::scene::fittedPlace(ts2::scene::placeFitAt(sits, 0), {0, 0, 0.5f}, ms)[2]; };
    CHECK(std::fabs(fitAt(0) - (0.5f - 0.06f * 0.9286f)) < 1e-5f);
    CHECK(std::fabs(fitAt(500) - (0.5f - 0.03f * 0.9286f)) < 1e-5f);
    CHECK(fitAt(1000) == 0.5f && fitAt(2000) == 0.5f);
}

// Solving a limb places again only what hangs below it, which must come out as placing the whole rig does.
void limbIkLeavesEveryJointPlaced() {
    using ts2::anim::Animation;
    const auto curve = [](float v) {
        ts2::anim::Curve c;
        c.keys.push_back({0, v, 0, 0});
        return c;
    };
    const auto channel = [&](const std::string& name, ts2::anim::ChannelKind kind, std::vector<float> values) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = 15u << 25 | static_cast<std::uint32_t>(kind) << 22 | 0x8000;  // of no IK chain
        for (const float v : values) c.components.push_back(curve(v));
        return c;
    };
    const auto h = [](const char* s) { return ts2::hash::crc32(s); };
    ts2::scene::Rig rig;
    rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"a0", 0, {0, 1.0f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"beside", 0, {0.5f, 0.5f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"a1", 1, {0, 0.25f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"a2", 3, {0, 0.25f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"toe", 4, {0, 0.1f, 0}, {0, 0, 0, 1}});
    rig.nodes.push_back({"besideEnd", 2, {0, 0.1f, 0}, {0, 0, 0, 1}});
    auto animation = std::make_shared<Animation>();
    animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, 0.1f}));
    animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Rotation, {0, 0, 90}));
    animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
    ts2::anim::IkChain chain;
    chain.strategy = ts2::anim::kLimbStrategy;
    chain.begin = h("a0");
    chain.end = h("a2");
    chain.pole = h("pole");
    ts2::anim::IkTarget target;
    target.node = h("ctr");
    target.position = h("ctr");
    chain.targets.push_back(target);
    animation->chains.push_back(chain);
    const auto bound = ts2::scene::bindAnimation(rig, animation);
    CHECK(bound.limbs.size() == 1);
    for (const float share : {1.0f, 0.5f}) {
        std::vector<ts2::scene::Transform> local, world(rig.nodes.size()), whole(rig.nodes.size());
        for (const auto& node : rig.nodes) {
            local.push_back(ts2::scene::Transform::of(node.translation, node.rotation));
        }
        ts2::scene::placeRig(rig, local, world);
        const auto toeAtRest = world[5];
        const std::vector<float> shares(rig.nodes.size(), share);
        ts2::scene::solveLimbs(rig, *animation, bound.limbs, 0, local, world, &shares);
        ts2::scene::placeRig(rig, local, whole);
        for (std::size_t i = 0; i < world.size(); ++i) {
            CHECK(world[i].m == whole[i].m);
        }
        CHECK(world[5].m != toeAtRest.m);
    }
}

void limbIkReachesChannelTargets() {
    using ts2::anim::Animation;
    using ts2::scene::Rig;
    const auto curve = [](float v) {
        ts2::anim::Curve c;
        c.keys.push_back({0, v, 0, 0});
        return c;
    };
    const auto channel = [&](const std::string& name, ts2::anim::ChannelKind kind, std::vector<float> values) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = 15u << 25 | static_cast<std::uint32_t>(kind) << 22 | 0x8000;  // of no IK chain
        for (const float v : values) c.components.push_back(curve(v));
        return c;
    };
    // The angle a joint's world transform turns by, in radians.
    const auto angle = [](const ts2::scene::Transform& t) {
        return std::acos(std::clamp((t.m[0] + t.m[5] + t.m[10] - 1) / 2, -1.0f, 1.0f));
    };
    const auto h = [](const char* s) { return ts2::hash::crc32(s); };
    for (const bool arm : {false, true}) {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        const std::vector<std::string> names = arm ? std::vector<std::string>{"a0", "a1", "a2", "a3", "a4"}
                                                   : std::vector<std::string>{"a0", "a1", "a2"};
        for (std::size_t i = 0; i < names.size(); ++i)
            rig.nodes.push_back({names[i], static_cast<int>(i), {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        auto animation = std::make_shared<Animation>();
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, 0.1f}));
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Rotation, {0, 0, 90}));
        animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
        ts2::anim::IkChain chain;
        chain.strategy = ts2::anim::kLimbStrategy;
        chain.begin = h("a0");
        chain.end = h(arm ? "a4" : "a2");
        chain.pole = h("pole");
        ts2::anim::IkTarget target;
        target.node = h("ctr");
        target.position = h("ctr");
        chain.targets.push_back(target);
        animation->chains.push_back(chain);
        const auto bound = ts2::scene::bindAnimation(rig, animation);
        CHECK(bound.limbs.size() == 1 && bound.limbs[0].joints.size() == names.size());
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRig(rig, &bound, 0, world);
        const auto& end = world.back().m;
        CHECK(std::fabs(end[3] - 0.2f) < 1e-4f && std::fabs(end[7] - 1.3f) < 1e-4f && std::fabs(end[11] - 0.1f) < 1e-4f);
        // Turned 90 degrees about z: the end's x axis points along +y.
        CHECK(std::fabs(end[4] - 1.0f) < 1e-4f);
    }

    // Two half-weighted targets: the leg reaches between them. Chain weight 0 keeps the clip's pose
    // (rest, end at y 1.5). Half weight still reaches fully when no clip turns the joints. A clip turn
    // of the first joint counts in full against the limb's weight there (0.5), so the joint takes a
    // third of the solved turn. A turn tagged with the chain counts by 1 minus the chain weight: half.
    float solvedAngle = 0;
    for (const float chainWeight : {1.0f, 0.5f, 0.0f}) {
      for (const int clipTurns : {0, 1, 2}) {
        if (clipTurns != 0 && chainWeight != 0.5f) continue;
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        auto animation = std::make_shared<Animation>();
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, 0.1f}));
        animation->channels.push_back(channel("ctr2", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, -0.1f}));
        animation->channels.push_back(channel("ctr_a", ts2::anim::ChannelKind::Scalar, {0.5f}));
        animation->channels.push_back(channel("ctr2_a", ts2::anim::ChannelKind::Scalar, {0.5f}));
        animation->channels.push_back(channel("w", ts2::anim::ChannelKind::Scalar, {chainWeight}));
        animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
        if (clipTurns != 0) {
            auto turn = channel("a0", ts2::anim::ChannelKind::Rotation, {0, 0, 0});
            if (clipTurns == 2) {
                turn.flags &= ~(15u << 25);  // of chain 0
            }
            animation->channels.push_back(turn);
        }
        ts2::anim::IkChain chain;
        chain.strategy = ts2::anim::kLimbStrategy;
        chain.begin = h("a0");
        chain.end = h("a2");
        chain.pole = h("pole");
        chain.extra = h("w");
        for (const char* name : {"ctr", "ctr2"}) {
            ts2::anim::IkTarget target;
            target.position = h(name);
            target.weight = h((std::string(name) + "_a").c_str());
            chain.targets.push_back(target);
        }
        animation->chains.push_back(chain);
        const auto bound = ts2::scene::bindAnimation(rig, animation);
        CHECK(bound.limbs.size() == 1 && bound.limbs[0].targets.size() == 2);
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRig(rig, &bound, 0, world);
        const auto& end = world.back().m;
        if (chainWeight == 1.0f) {
            solvedAngle = angle(world[1]);
            CHECK(solvedAngle > 0.1f);
        }
        if (clipTurns != 0) {
            CHECK(std::fabs(end[3] - 0.2f) > 0.01f || std::fabs(end[7] - 1.3f) > 0.01f);
            CHECK(std::fabs(angle(world[1]) - solvedAngle / (clipTurns == 1 ? 3 : 2)) < 1e-3f);
            // The layered mix weighs it the same way.
            std::vector<ts2::scene::Transform> layered;
            ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&bound, 0, 1, 0, 0}}, layered);
            CHECK(std::fabs(angle(layered[1]) - angle(world[1])) < 1e-4f);
        } else if (chainWeight > 0) {
            CHECK(std::fabs(end[3] - 0.2f) < 1e-4f && std::fabs(end[7] - 1.3f) < 1e-4f && std::fabs(end[11]) < 1e-4f);
        } else {
            CHECK(std::fabs(end[3]) < 1e-4f && std::fabs(end[7] - 1.5f) < 1e-4f && std::fabs(end[11]) < 1e-4f);
        }
      }
    }

    // Two clips with the same limb, one fading into the other: the limb reaches between their targets
    // by the clips' weights rather than jumping to the newer clip's.
    {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        const auto clipReaching = [&](float z) {
            auto animation = std::make_shared<Animation>();
            animation->duration = 1000;
            animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, z}));
            animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
            ts2::anim::IkChain chain;
            chain.strategy = ts2::anim::kLimbStrategy;
            chain.begin = h("a0");
            chain.end = h("a2");
            chain.pole = h("pole");
            ts2::anim::IkTarget target;
            target.position = h("ctr");
            chain.targets.push_back(target);
            animation->chains.push_back(chain);
            return ts2::scene::bindAnimation(rig, animation);
        };
        const auto older = clipReaching(0.1f), newer = clipReaching(-0.1f);
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&older, 0, 0.75f, 1, 0}, {&newer, 0, 0.25f, 1, 1}}, world);
        CHECK(std::fabs(world.back().m[11] - 0.05f) < 1e-4f);
    }

    {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        const auto reaching = [&](float z, float weight) {
            auto animation = std::make_shared<Animation>();
            animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, z}));
            animation->channels.push_back(channel("w", ts2::anim::ChannelKind::Scalar, {weight}));
            animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
            ts2::anim::IkChain chain;
            chain.strategy = ts2::anim::kLimbStrategy;
            chain.begin = h("a0");
            chain.end = h("a2");
            chain.pole = h("pole");
            chain.extra = h("w");
            ts2::anim::IkTarget target;
            target.position = h("ctr");
            target.weight = h("w");
            chain.targets.push_back(target);
            animation->chains.push_back(chain);
            return ts2::scene::bindAnimation(rig, animation);
        };
        const auto top = reaching(0.1f, 0.5f), under = reaching(-0.1f, 1.0f);
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&top, 0, 1, 1, 0}, {&under, 0, 1, 0, 0}}, world);
        CHECK(std::fabs(world.back().m[11] + 0.1f / 3) < 1e-3f);
    }

    {
        Rig rig;
        rig.nodes.push_back({"spine", -1, {0, 0, 0}, {0, 0, 0, 1}});
        const auto turned = [&](float degrees) {
            auto animation = std::make_shared<Animation>();
            animation->duration = 1000;
            animation->channels.push_back(channel("spine", ts2::anim::ChannelKind::Rotation, {0, 0, degrees}));
            return ts2::scene::bindAnimation(rig, animation);
        };
        const auto still = turned(0), far = turned(120);
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&still, 0, 0.75f, 0, 0}, {&far, 0, 0.25f, 0, 1}}, world);
        CHECK(std::fabs(angle(world[0]) - 30 * 0.0174532925f) < 1e-3f);
    }

    // A clip whose root move is left out (the climb under a walk fading in) still moves the body, but
    // the root goes where the other clip has it.
    {
        Rig rig;
        rig.nodes.push_back({"root_trans", -1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"spine", 0, {0, 0, 0}, {0, 0, 0, 1}});
        const auto clipAt = [&](float rootZ, float spineZ) {
            auto animation = std::make_shared<Animation>();
            animation->duration = 1000;
            animation->channels.push_back(channel("root_trans", ts2::anim::ChannelKind::Translation, {0, 0, rootZ}));
            animation->channels.push_back(channel("spine", ts2::anim::ChannelKind::Translation, {0, 0, spineZ}));
            return ts2::scene::bindAnimation(rig, animation);
        };
        const auto climb = clipAt(4, 1), walk = clipAt(1, 0);
        ts2::scene::LayeredClip held{&climb, 0, 0.5f, 0, 0};
        held.noRootMove = true;
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{held, {&walk, 0, 0.5f, 0, 1}}, world);
        CHECK(std::fabs(world[0].m[11] - 1) < 1e-4f && std::fabs(world[1].m[11] - 1.5f) < 1e-4f);
    }

    // A finished clip's kept pose moves only the joints no other clip moves: a lowering seat fading out
    // stays down, and the lid it leaves alone keeps the kept place.
    {
        Rig rig;
        rig.nodes.push_back({"seat", -1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"lid", -1, {0, 0, 0}, {0, 0, 0, 1}});
        auto raise = std::make_shared<Animation>();
        raise->duration = 1000;
        raise->channels.push_back(channel("seat", ts2::anim::ChannelKind::Translation, {0, 0, 1}));
        raise->channels.push_back(channel("lid", ts2::anim::ChannelKind::Translation, {0, 0, 2}));
        auto lower = std::make_shared<Animation>();
        lower->duration = 1000;
        lower->channels.push_back(channel("seat", ts2::anim::ChannelKind::Translation, {0, 0, 0}));
        const auto raised = ts2::scene::bindAnimation(rig, raise), lowering = ts2::scene::bindAnimation(rig, lower);
        ts2::scene::LayeredClip kept{&raised, 0, 1, 0, 0};
        kept.keptOnly = true;
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{kept, {&lowering, 0, 0.1f, 0, 1}}, world);
        CHECK(std::fabs(world[0].m[11]) < 1e-4f && std::fabs(world[1].m[11] - 2) < 1e-4f);
    }

    // A clip fading out by its body only keeps reaching where it did in the world. Under one that turns
    // the root its target stays put (a chat's listen clips handing over keep the feet still). When the
    // Sim was placed anew as the latest started (getting into bed handing over to lying there, a
    // quarter turn round) its target moves back by that change of place (placeMove).
    {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"root_trans", 0, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"root_rot", 1, {0, 0, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i == 0 ? 2 : 2 + i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        auto getIn = std::make_shared<Animation>();
        getIn->duration = 1000;
        getIn->channels.push_back(channel("root_rot", ts2::anim::ChannelKind::Rotation, {0, 0, 0}));
        getIn->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, 0.1f}));
        getIn->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
        ts2::anim::IkChain chain;
        chain.strategy = ts2::anim::kLimbStrategy;
        chain.begin = h("a0");
        chain.end = h("a2");
        chain.pole = h("pole");
        ts2::anim::IkTarget target;
        target.position = h("ctr");
        chain.targets.push_back(target);
        getIn->chains.push_back(chain);
        auto lie = std::make_shared<Animation>();
        lie->duration = 1000;
        lie->channels.push_back(channel("root_rot", ts2::anim::ChannelKind::Rotation, {0, 0, 90}));
        const auto fading = ts2::scene::bindAnimation(rig, getIn), lying = ts2::scene::bindAnimation(rig, lie);
        ts2::scene::LayeredClip under{&fading, 0, 1, 0, 0};
        under.bodyOnly = true;
        ts2::scene::LayeredClip over{&lying, 0, 1, 1, 1};
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{under, over}, world);
        // Its target (0.2, 1.3, 0.1) doesn't turn with the root, so the turned arm doesn't reach the
        // turned target (-1.3, 0.2, 0.1).
        CHECK(std::hypot(world.back().m[3] + 1.3f, world.back().m[7] - 0.2f, world.back().m[11] - 0.1f) > 0.05f);
        // The same target after a quarter turn of the Sim's place round z.
        under.placeMove = ts2::scene::Transform::of({0, 0, 0}, {0, 0, 0.70710678f, 0.70710678f});
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{under, over}, world);
        CHECK(std::fabs(world.back().m[3] + 1.3f) < 1e-3f && std::fabs(world.back().m[7] - 0.2f) < 1e-3f && std::fabs(world.back().m[11] - 0.1f) < 1e-3f);
    }

    // A clip that started where the Sim no longer stands plays its root there: the whole body moves
    // by the change of place, also when root_trans's own axes are turned from the skeleton's (the
    // game's root has y up under a z-up skeleton).
    {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"root_trans", 0, {0, 0, 0}, {0.70710678f, 0, 0, 0.70710678f}});
        rig.nodes.push_back({"root_rot", 1, {0, 0, 0}, {0, 0, 0, 1}});
        rig.nodes.push_back({"spine", 2, {0, 1, 0.5f}, {0, 0, 0, 1}});
        auto animation = std::make_shared<Animation>();
        animation->duration = 1000;
        animation->channels.push_back(channel("root_trans", ts2::anim::ChannelKind::Translation, {0.3f, 0.9f, 0.1f}));
        animation->channels.push_back(channel("root_rot", ts2::anim::ChannelKind::Rotation, {20, 35, 10}));
        const auto bound = ts2::scene::bindAnimation(rig, animation);
        ts2::scene::LayeredClip clip{&bound, 0, 1, 0, 0};
        std::vector<ts2::scene::Transform> still, moved;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{clip}, still);
        const auto move = ts2::scene::Transform::of({2, -1, 0}, {0, 0, 0.38268343f, 0.92387953f});
        clip.placeMove = move;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{clip}, moved);
        for (const std::size_t i : {std::size_t{2}, std::size_t{3}}) {
            const auto want = move * still[i];
            float off = 0;
            for (std::size_t k = 0; k < 12; ++k) off = std::max(off, std::fabs(want.m[k] - moved[i].m[k]));
            CHECK(off < 1e-4f);
        }
        // Additive root channels are offsets on top of the other clips, so they don't move.
        for (auto& c : animation->channels) c.flags &= ~0x8000u;
        const auto added = ts2::scene::bindAnimation(rig, animation);
        ts2::scene::LayeredClip offset{&added, 0, 1, 0, 0};
        std::vector<ts2::scene::Transform> offsetStill, offsetMoved;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{offset}, offsetStill);
        offset.placeMove = move;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{offset}, offsetMoved);
        float off = 0;
        for (std::size_t i = 0; i < rig.nodes.size(); ++i) {
            for (std::size_t k = 0; k < 12; ++k) off = std::max(off, std::fabs(offsetStill[i].m[k] - offsetMoved[i].m[k]));
        }
        CHECK(off < 1e-6f);
    }

    // An overlay on a higher layer that reaches with one limb (an arm carrying something) leaves the
    // other limbs (the legs of a walk under it) to the clips below.
    {
        Rig rig;
        rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"leg" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        for (int i = 0; i < 3; ++i) rig.nodes.push_back({"arm" + std::to_string(i), i == 0 ? 0 : 3 + i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
        const auto clipReaching = [&](const char* first, const char* last, const char* ctr, float z) {
            auto animation = std::make_shared<Animation>();
            animation->duration = 1000;
            animation->channels.push_back(channel(ctr, ts2::anim::ChannelKind::Translation, {0.2f, 1.3f, z}));
            animation->channels.push_back(channel(std::string(ctr) + "pole", ts2::anim::ChannelKind::Translation, {0, 1.4f, 1}));
            ts2::anim::IkChain chain;
            chain.strategy = ts2::anim::kLimbStrategy;
            chain.begin = h(first);
            chain.end = h(last);
            chain.pole = h((std::string(ctr) + "pole").c_str());
            ts2::anim::IkTarget target;
            target.position = h(ctr);
            chain.targets.push_back(target);
            animation->chains.push_back(chain);
            return ts2::scene::bindAnimation(rig, animation);
        };
        const auto walk = clipReaching("leg0", "leg2", "footctr", 0.1f), carry = clipReaching("arm0", "arm2", "handctr", -0.1f);
        std::vector<ts2::scene::Transform> world;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&walk, 0, 1, 0, 0}, {&carry, 0, 1, 3, 1}}, world);
        CHECK(std::fabs(world[3].m[11] - 0.1f) < 1e-4f && std::fabs(world[6].m[11] + 0.1f) < 1e-4f);

        // A clip that only turns the arm's joints (a walk's swinging arms) covers a reach with the arm
        // below it (the standing pose's) joint by joint: the arm keeps the turns.
        auto swing = std::make_shared<Animation>();
        swing->duration = 1000;
        swing->channels.push_back(channel("arm0", ts2::anim::ChannelKind::Rotation, {30, 0, 0}));
        swing->channels.push_back(channel("arm1", ts2::anim::ChannelKind::Rotation, {10, 0, 0}));
        swing->channels.push_back(channel("arm2", ts2::anim::ChannelKind::Rotation, {5, 0, 0}));
        const auto swinging = ts2::scene::bindAnimation(rig, swing);
        const auto stand = clipReaching("arm0", "arm2", "handctr", -0.1f);
        std::vector<ts2::scene::Transform> alone;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&swinging, 0, 1, 0, 0}}, alone);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&stand, 0, 1, -1, 0}, {&swinging, 0, 1, 0, 1}}, world);
        CHECK(std::fabs(world[6].m[3] - alone[6].m[3]) < 1e-4f && std::fabs(world[6].m[7] - alone[6].m[7]) < 1e-4f &&
              std::fabs(world[6].m[11] - alone[6].m[11]) < 1e-4f);

        // A grasp on a higher layer that only holds the hand's turn (no position, no pole) leaves where
        // the hand reaches to the put below it: the hand lands on the put's target.
        auto hold = std::make_shared<Animation>();
        hold->duration = 1000;
        hold->channels.push_back(channel("handturn", ts2::anim::ChannelKind::Rotation, {0, 0, 0}));
        ts2::anim::IkChain held;
        held.strategy = ts2::anim::kLimbStrategy;
        held.begin = h("arm0");
        held.end = h("arm2");
        ts2::anim::IkTarget turnOnly;
        turnOnly.node = h("handturn");
        held.targets.push_back(turnOnly);
        hold->chains.push_back(held);
        const auto grasp = ts2::scene::bindAnimation(rig, hold);
        const auto put = clipReaching("arm0", "arm2", "handctr", -0.1f);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&put, 0, 1, 2, 0}, {&grasp, 0, 1, 3, 1}}, world);
        CHECK(std::fabs(world[6].m[3] - 0.2f) < 1e-4f && std::fabs(world[6].m[7] - 1.3f) < 1e-4f && std::fabs(world[6].m[11] + 0.1f) < 1e-4f);

        auto spot = std::make_shared<Animation>(*hold);
        spot->channels = {channel("gripctr", ts2::anim::ChannelKind::Translation, {0.25f, 1.35f, 0})};
        spot->chains[0].targets[0] = {};
        spot->chains[0].targets[0].position = h("gripctr");
        const auto grip = ts2::scene::bindAnimation(rig, spot);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&put, 0, 1, 2, 0}, {&grip, 0, 1, 3, 1}}, world);
        CHECK(std::fabs(world[6].m[3] - 0.25f) < 1e-4f && std::fabs(world[6].m[7] - 1.35f) < 1e-4f && std::fabs(world[6].m[11]) < 1e-4f);
        std::vector<ts2::scene::Transform> untouched;
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{}, untouched);
        ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&grip, 0, 1, 3, 1}}, world);
        CHECK(std::fabs(world[6].m[3] - untouched[6].m[3]) < 1e-4f && std::fabs(world[6].m[7] - untouched[6].m[7]) < 1e-4f);
    }
}

// A clip whose limb targets are additive channels moves the others' target by its offset times its own
// weight, without taking a share of the layers.
void limbIkAddsAdditiveTargets() {
    using ts2::anim::Animation;
    const auto channel = [](const std::string& name, ts2::anim::ChannelKind kind, std::vector<float> values, bool additive) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = static_cast<std::uint32_t>(kind) << 22 | (additive ? 0u : 0x8000u);
        for (const float v : values) {
            ts2::anim::Curve curve;
            curve.keys.push_back({0, v, 0, 0});
            c.components.push_back(curve);
        }
        return c;
    };
    const auto h = [](const char* s) { return ts2::hash::crc32(s); };
    ts2::scene::Rig rig;
    rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
    const auto leg = [&](std::vector<float> at, std::vector<float> pole, bool additive) {
        auto animation = std::make_shared<Animation>();
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, at, additive));
        animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, pole, additive));
        ts2::anim::IkChain chain;
        chain.strategy = ts2::anim::kLimbStrategy;
        chain.begin = h("a0");
        chain.end = h("a2");
        chain.pole = h("pole");
        ts2::anim::IkTarget target;
        target.node = h("ctr");
        target.position = h("ctr");
        chain.targets.push_back(target);
        animation->chains.push_back(chain);
        return ts2::scene::bindAnimation(rig, animation);
    };
    const auto base = leg({0.2f, 1.3f, 0.1f}, {0, 1.4f, 1}, false);
    const auto shift = leg({0.04f, 0, 0}, {0, 0, 0}, true);
    std::vector<ts2::scene::Transform> world;
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&base, 0, 1, 0}, {&shift, 0, 0.5f, 1}}, world);
    const auto& end = world.back().m;
    CHECK(std::fabs(end[3] - 0.22f) < 1e-4f && std::fabs(end[7] - 1.3f) < 1e-4f && std::fabs(end[11] - 0.1f) < 1e-4f);

    // An additive turn of the target is in the target's own frame: it comes after the target's turn.
    const auto turned = [&](std::vector<float> at, std::vector<float> turn, bool additive) {
        auto animation = std::make_shared<Animation>();
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Translation, at, additive));
        animation->channels.push_back(channel("ctr", ts2::anim::ChannelKind::Rotation, turn, additive));
        animation->channels.push_back(channel("pole", ts2::anim::ChannelKind::Translation, {0, additive ? 0.0f : 1.4f, additive ? 0.0f : 1.0f}, additive));
        ts2::anim::IkChain chain;
        chain.strategy = ts2::anim::kLimbStrategy;
        chain.begin = h("a0");
        chain.end = h("a2");
        chain.pole = h("pole");
        ts2::anim::IkTarget target;
        target.node = h("ctr");
        target.position = h("ctr");
        chain.targets.push_back(target);
        animation->chains.push_back(chain);
        return ts2::scene::bindAnimation(rig, animation);
    };
    const auto facing = turned({0.2f, 1.3f, 0.1f}, {0, 90, 0}, false);
    const auto tilt = turned({0, 0, 0}, {30, 0, 0}, true);
    std::vector<ts2::scene::Transform> plain, tilted;
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&facing, 0, 1, 0}}, plain);
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{{&facing, 0, 1, 0}, {&tilt, 0, 1, 1}}, tilted);
    // tilted = plain's turn then 30 degrees about x, so tilted * plain^T turns about plain's x axis:
    // y turned 90 degrees takes x to -z.
    const auto& r0 = plain.back().m;
    const auto& r1 = tilted.back().m;
    const float c = std::cos(0.5235988f), s = std::sin(0.5235988f);
    const float expected[3][3] = {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
    bool same = true;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            float v = 0;
            for (int k = 0; k < 3; ++k) v += r1[4 * i + k] * r0[4 * j + k];
            same = same && std::fabs(v - expected[i][j]) < 1e-3f;
        }
    }
    CHECK(same);
}

// A target on a named bone of the clip's IK object (a hug's hand on the other Sim's back) is placed
// in that bone's frame. Without the bone it is left out and the limb keeps its own turns.
void limbIkReachesBonesOfTheIkObject() {
    using ts2::anim::Animation;
    const auto h = [](const char* s) { return ts2::hash::crc32(s); };
    ts2::scene::Rig rig;
    rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    for (int i = 0; i < 3; ++i) rig.nodes.push_back({"a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
    auto animation = std::make_shared<Animation>();
    for (const auto& [name, v] : {std::pair<std::string, std::array<float, 3>>{"ctr", {0.2f, 0.3f, 0.1f}}, {"pole", {0, 1.4f, 1}}}) {
        ts2::anim::Channel c;
        c.name = name;
        c.flags = static_cast<std::uint32_t>(ts2::anim::ChannelKind::Translation) << 22 | 0x8000u;
        for (const float x : v) {
            ts2::anim::Curve curve;
            curve.keys.push_back({0, x, 0, 0});
            c.components.push_back(curve);
        }
        animation->channels.push_back(c);
    }
    ts2::anim::IkChain chain;
    chain.strategy = ts2::anim::kLimbStrategy;
    chain.begin = h("a0");
    chain.end = h("a2");
    chain.pole = h("pole");
    ts2::anim::IkTarget target;
    target.kind = 2;
    target.frame = target.frameMirror = h("backtarget_surface");
    target.position = h("ctr");
    chain.targets.push_back(target);
    animation->chains.push_back(chain);
    const auto clip = ts2::scene::bindAnimation(rig, animation);
    ts2::scene::LayeredClip layered{&clip, 0, 1, 0};
    layered.objectBone = [&](std::uint32_t bone) -> std::optional<ts2::scene::Transform> {
        return bone == h("backtarget_surface") ? std::optional(ts2::scene::Transform::at(0.1f, 1, 0, 0)) : std::nullopt;
    };
    std::vector<ts2::scene::Transform> world;
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{layered}, world);
    const auto& end = world.back().m;
    CHECK(std::fabs(end[3] - 0.3f) < 1e-4f && std::fabs(end[7] - 1.3f) < 1e-4f && std::fabs(end[11] - 0.1f) < 1e-4f);
    layered.objectBone = [](std::uint32_t) -> std::optional<ts2::scene::Transform> { return std::nullopt; };
    ts2::scene::poseRigLayered(rig, std::vector<ts2::scene::LayeredClip>{layered}, world);
    CHECK(std::fabs(world.back().m[3]) < 1e-4f && std::fabs(world.back().m[7] - 1.5f) < 1e-4f);
}

// Scenegraph resources are filed under name hashes: instance 0xFF000000 | crc24, high instance
// CRC-32/MPEG-2 of the lowercase name.
// DXT1 blocks hold two 5:6:5 colors and a 2-bit index per pixel.
void lightResourcesAreRead() {
    // A spot light as the game saves one (built by hand): container, the light's classes, its name,
    // then intensity, specular, colour, falloff rate, cone angle, penumbra and range.
    std::vector<std::uint8_t> b;
    auto u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    };
    auto f32 = [&](float v) { u32(std::bit_cast<std::uint32_t>(v)); };
    auto str = [&](const std::string& s) {
        b.push_back(static_cast<std::uint8_t>(s.size()));
        b.insert(b.end(), s.begin(), s.end());
    };
    auto block = [&](const std::string& name, std::uint32_t version) {
        str(name);
        u32(0);
        u32(version);
    };
    u32(0xFFFF0001);
    u32(0);           // no links
    u32(1);
    u32(0xC9C81BAD);  // one block
    block("cSpotLight", 5);
    block("cStandardLightBase", 11);
    block("cSGResource", 2);
    str("window_light_lght");
    block("cLightT", 1);
    block("cSGResource", 2);
    str("window_light_lght");
    block("cReferentNode", 1);
    block("cObjectGraphNode", 4);
    u32(0);
    b.push_back(0);
    str("window_light");
    for (float v : {1.0f, 1.0f, 1.0f, 0.99362f, 0.772f, 0.4f, 1.65807f, 0.17453f, 2.35293f}) f32(v);
    const auto light = ts2::scenegraph::parseLight(b);
    CHECK(light.kind == "cSpotLight" && light.name == "window_light");
    CHECK((light.color == std::array<float, 3>{1.0f, 0.99362f, 0.772f}));
    CHECK(light.intensity == 1 && light.falloffRate == 0.4f && light.coneAngle == 1.65807f && light.range == 2.35293f);
    // Cut short or of another kind: refused.
    auto cut = b;
    cut.resize(cut.size() - 6);
    auto refused = [](const std::vector<std::uint8_t>& data) {
        try {
            ts2::scenegraph::parseLight(data);
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    CHECK(refused(cut));
    auto other = b;
    other[18] = 'X';  // "cXpotLight"
    CHECK(refused(other));
}

void scenegraphHashesAndTextures() {
    const auto key = ts2::hash::scenegraphKey("fridgeCheap_cres");
    CHECK(key.instance == 0xFF4F7CA0 && key.instanceHigh == 0x128A6A6A);
    const auto lifo = ts2::hash::scenegraphKey("afTopHalter-Dots0_lifo");
    CHECK(lifo.instance == 0x001780DC && lifo.instanceHigh == 0x26227C85);

    const std::vector<std::uint8_t> block = {0x00, 0xF8, 0x1F, 0x00, 0b11100100, 0, 0, 0};  // red, blue, then indices 0 1 2 3
    const auto rgba = ts2::scenegraph::decodeRgba(block, 4, 4, 4);
    auto px = [&](int i) { return std::array<int, 4>{rgba[i * 4], rgba[i * 4 + 1], rgba[i * 4 + 2], rgba[i * 4 + 3]}; };
    CHECK((px(0) == std::array<int, 4>{255, 0, 0, 255}) && (px(1) == std::array<int, 4>{0, 0, 255, 255}));
    CHECK((px(2) == std::array<int, 4>{170, 0, 85, 255}) && (px(3) == std::array<int, 4>{85, 0, 170, 255}));
    CHECK((px(4) == std::array<int, 4>{255, 0, 0, 255}));  // second row: index 0 again

    // Format 3 is alpha only: black, with each byte as the alpha.
    const std::vector<std::uint8_t> alphas = {0, 155, 255, 7};
    const auto shadow = ts2::scenegraph::decodeRgba(alphas, 2, 2, 3);
    CHECK(shadow[0] == 0 && shadow[3] == 0 && shadow[4] == 0 && shadow[7] == 155 && shadow[11] == 255 && shadow[15] == 7);
    // Format 6 (bump map heights): a byte per pixel, shown as grey.
    const auto bump = ts2::scenegraph::decodeRgba(alphas, 2, 2, 6);
    CHECK(bump[4] == 155 && bump[5] == 155 && bump[6] == 155 && bump[7] == 255 && bump[12] == 7);
    // A size whose pixel count would wrap around to nothing is refused, not decoded into no memory.
    bool refused = false;
    try {
        ts2::scenegraph::decodeRgba(alphas, 0x80000000u, 0x80000000u, 1);
    } catch (const std::exception&) {
        refused = true;
    }
    CHECK(refused);
    // A few bytes claiming the largest DXT1 texture are refused before its pixels are allocated.
    refused = false;
    try {
        ts2::scenegraph::decodeRgba(block, ts2::tga::kMaxSide, ts2::tga::kMaxSide, 4);
    } catch (const std::exception&) {
        refused = true;
    }
    CHECK(refused);

    // A lot's scene record names the object's model and its material overrides (group: material).
    std::vector<std::uint8_t> record(64, 0);
    auto str = [&](std::string_view t) {
        record.push_back(static_cast<std::uint8_t>(t.size()));
        record.insert(record.end(), t.begin(), t.end());
    };
    auto u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            record.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    u32(0xFA1C39F7);
    u32(0x11);
    str("cObject");
    str("couchModern");
    u32(1);
    str("couchModern");
    u32(12);
    u32(1);
    str("couchmodern_fabric_blue");
    str("fabric");
    const auto so = ts2::scenegraph::parseSceneObject(record);
    CHECK(so.model == "couchModern" && so.overrides.size() == 1 && so.overrides[0].material == "couchmodern_fabric_blue" &&
          so.overrides[0].group == "fabric");

    // Older records (cObject version 0x10, often inside a cAnimatable block) have no overrides, and
    // a record without entries has none either. The position that follows isn't read as a count.
    record.assign(64, 0);
    u32(0x7D4F2BB8);
    u32(0x0F);
    str("cAnimatable");
    u32(0xFA1C39F7);
    u32(0x10);
    str("cObject");
    str("windowtwotilewideloft");
    u32(1);
    str("windowtwotilewideloft");
    u32(0);
    u32(0x41780000);  // 15.5, the object's x
    const auto older = ts2::scenegraph::parseSceneObject(record);
    CHECK(older.model == "windowtwotilewideloft" && older.overrides.empty());
    record.assign(64, 0);
    u32(0xFA1C39F7);
    u32(0x11);
    str("cObject");
    str("noModel");
    u32(0);
    u32(0x41A14138);  // a position, not an override count
    const auto empty = ts2::scenegraph::parseSceneObject(record);
    CHECK(empty.model == "noModel" && empty.overrides.empty());
}

// Targa images: true color stored bottom row first, and run-length encoded with alpha.
void targaImagesDecode() {
    std::vector<std::uint8_t> plain(18, 0);
    plain[2] = 2;
    plain[12] = 2;
    plain[14] = 2;
    plain[16] = 24;
    // Bottom row then top row, blue-green-red per pixel.
    const std::uint8_t rows[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    plain.insert(plain.end(), std::begin(rows), std::end(rows));
    const auto a = ts2::tga::decode(plain);
    CHECK(a && a->width == 2 && a->height == 2);
    CHECK(!ts2::tga::decode(plain, 1) && !ts2::image::decode(plain, 1) && ts2::image::decode(plain, 2));  // a caller's size limit
    CHECK((std::vector<std::uint8_t>(a->rgba.begin(), a->rgba.begin() + 4) == std::vector<std::uint8_t>{9, 8, 7, 255}));
    CHECK((std::vector<std::uint8_t>(a->rgba.begin() + 8, a->rgba.begin() + 12) == std::vector<std::uint8_t>{3, 2, 1, 255}));

    std::vector<std::uint8_t> packed(18, 0);
    packed[2] = 10;
    packed[12] = 3;
    packed[14] = 1;
    packed[16] = 32;
    packed[17] = 0x28;  // top row first, 8 alpha bits
    const std::uint8_t runs[] = {0x81, 10, 20, 30, 40, 0x00, 50, 60, 70, 80};
    packed.insert(packed.end(), std::begin(runs), std::end(runs));
    const auto b = ts2::tga::decode(packed);
    CHECK(b && b->width == 3 && b->height == 1);
    CHECK((b->rgba == std::vector<std::uint8_t>{30, 20, 10, 40, 30, 20, 10, 40, 70, 60, 50, 80}));
    CHECK(!ts2::tga::decode(std::vector<std::uint8_t>(10, 0)));
    // A header claiming far more pixels than the data can hold is refused before any memory is set
    // aside for them, plain or run-length coded.
    auto huge = packed;
    huge[12] = huge[13] = huge[14] = huge[15] = 0xFF;  // 65535 x 65535
    CHECK(!ts2::tga::decode(huge));
    huge[13] = huge[15] = 0x30;  // 12543 x 12543: within the size limit, still far too few bytes
    CHECK(!ts2::tga::decode(huge));
    huge[2] = 2;  // plain
    CHECK(!ts2::tga::decode(huge));
    // 16384 x 16384 at the side limit, with enough run-length data to claim every pixel: refused by
    // the pixel limit before gigabytes are set aside.
    std::vector<std::uint8_t> big(18, 0);
    big[2] = 10;
    big[13] = big[15] = 0x40;
    big[16] = 32;
    big.resize(18 + (std::size_t{1} << 28) / 128 * 5, 0xFF);
    CHECK(!ts2::tga::decode(big) && !ts2::image::decode(big));
}

// A neighborhood's moving picture: one 32 x 32 block, a pixel written out then runs of one color,
// added to a black start. The next frame leaves the block as it was, the one after adds to it.
void neighborhoodVideosDecode() {
    std::vector<std::uint8_t> file;
    auto u32 = [&](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            file.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    auto tag = [&](const char* t) { file.insert(file.end(), t, t + 4); };
    tag("RIFF");
    u32(0);
    tag("Reia");
    tag("head");
    u32(24);
    for (const std::uint32_t v : {1u, 32u, 32u, 10u, 1u, 2u}) {
        u32(v);
    }
    std::vector<std::uint8_t> frame{1, 0x00, 30, 20, 10};  // block changed, one pixel: blue 30, green 20, red 10
    for (int left = 1023; left > 0;) {
        const int n = std::min(left, 129);
        const std::uint8_t px[] = {static_cast<std::uint8_t>(257 - n), 3, 2, 1};
        frame.insert(frame.end(), std::begin(px), std::end(px));
        left -= n;
    }
    tag("frme");
    u32(static_cast<std::uint32_t>(frame.size()));
    file.insert(file.end(), frame.begin(), frame.end());
    if (frame.size() & 1) {
        file.push_back(0);
    }
    tag("frme");
    u32(1);
    file.push_back(0);  // unchanged
    file.push_back(0);
    tag("frme");
    u32(static_cast<std::uint32_t>(frame.size()));
    file.insert(file.end(), frame.begin(), frame.end());
    const auto video = ts2::reia::parse(file);
    CHECK(video.width == 32 && video.height == 32 && video.frames.size() == 3 && video.rateNumerator == 10);
    ts2::tga::Pixels picture;
    CHECK(ts2::reia::decodeFrame(video, 0, picture));
    CHECK((std::vector<std::uint8_t>(picture.rgba.begin(), picture.rgba.begin() + 8) == std::vector<std::uint8_t>{10, 20, 30, 255, 1, 2, 3, 255}));
    CHECK(ts2::reia::decodeFrame(video, 1, picture) && picture.rgba[0] == 10 && picture.rgba[4 * 1023] == 1);
    CHECK(ts2::reia::decodeFrame(video, 2, picture) && picture.rgba[0] == 20 && picture.rgba[2] == 60 && picture.rgba[4 * 1023] == 2);

    // A 40 x 8 video covers 2 x 1 blocks of a 64 x 32 picture. A run past a block's last pixel is cut
    // there and the next block's flag follows the run.
    const std::vector<std::uint8_t> wide{1, 0x80, 9, 8, 7, 0x80, 1, 1, 1, 0x80, 1, 1, 1, 0x80, 1, 1, 1, 0x80, 1, 1, 1,
                                         0x80, 1, 1, 1, 0x80, 1, 1, 1, 0x80, 1, 1, 1, 0x00};
    ts2::reia::Video small;
    small.width = 40;
    small.height = 8;
    small.frames.push_back(wide);
    ts2::tga::Pixels padded;
    CHECK(ts2::reia::decodeFrame(small, 0, padded) && padded.width == 64 && padded.height == 32);
    // Block pixel 128 (x 0, y 4) ends the first run, pixel 129 starts the second.
    CHECK(padded.rgba[0] == 7 && padded.rgba[2] == 9 && padded.rgba[4 * (4 * 64)] == 7 && padded.rgba[4 * (4 * 64 + 1)] == 1);
    CHECK(padded.rgba[4 * 32] == 0);  // the second block is unchanged
}

// Animation curves run as cubic Hermite segments between keys, holding the end values outside.
void animationCurvesSample() {
    ts2::anim::Curve flat{{{0, 1, 0, 0}, {100, 1, 0, 0}}};
    CHECK(flat.sample(-5) == 1 && flat.sample(50) == 1 && flat.sample(500) == 1);
    // Slopes equal to the rise make the segment a straight line.
    ts2::anim::Curve line{{{0, 0, 0, 2}, {100, 2, 2, 0}}};
    CHECK(std::abs(line.sample(25) - 0.5f) < 1e-5f && std::abs(line.sample(50) - 1.0f) < 1e-5f);
    // Without slopes it eases in and out.
    ts2::anim::Curve eased{{{0, 0, 0, 0}, {100, 1, 0, 0}}};
    CHECK(std::abs(eased.sample(50) - 0.5f) < 1e-5f && eased.sample(10) < 0.1f);
}

// A tiny baseline JPEG writer for the decoder tests: one quantizer for every coefficient, a DC
// table whose code for size s is s in 4 bits, and an AC table whose code for symbol v is v in 8 bits.
struct JpegWriter {
    std::vector<std::uint8_t> scan;
    int bits = 0, count = 0;
    std::vector<int> predictors;

    void put(int value, int n) {
        for (int i = n - 1; i >= 0; --i) {
            bits = (bits << 1) | ((value >> i) & 1);
            if (++count == 8) {
                scan.push_back(static_cast<std::uint8_t>(bits));
                if (bits == 0xFF) scan.push_back(0);
                bits = count = 0;
            }
        }
    }
    static int sizeOf(int v) {
        int s = 0;
        for (int a = std::abs(v); a; a >>= 1) ++s;
        return s;
    }
    void putValue(int v, int s) {
        if (s) put(v < 0 ? v + (1 << s) - 1 : v, s);
    }
    // One block of a component, its coefficients in natural order.
    void block(std::size_t component, const std::map<int, int>& coefficients) {
        static constexpr int kZigzag[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                            41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                            30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
        std::array<int, 64> c{};
        for (const auto& [k, v] : coefficients) c[static_cast<std::size_t>(k)] = v;
        predictors.resize(std::max(predictors.size(), component + 1));
        const int diff = c[0] - predictors[component];
        predictors[component] = c[0];
        put(sizeOf(diff), 4);
        putValue(diff, sizeOf(diff));
        int run = 0;
        for (int k = 1; k < 64; ++k) {
            const int v = c[static_cast<std::size_t>(kZigzag[k])];
            if (!v) {
                ++run;
                continue;
            }
            for (; run > 15; run -= 16) put(0xF0, 8);
            put(run << 4 | sizeOf(v), 8);
            putValue(v, sizeOf(v));
            run = 0;
        }
        if (run) put(0, 8);
    }
    // The whole file. Sampling holds each component's h << 4 | v. Its frame header starts at kFrame.
    static constexpr std::size_t kFrame = 2 + 69 + 33 + 276;
    std::vector<std::uint8_t> file(int width, int height, int quant, const std::vector<int>& sampling) {
        while (count) put(1, 1);
        std::vector<std::uint8_t> f{0xFF, 0xD8, 0xFF, 0xDB, 0, 67, 0};
        f.insert(f.end(), 64, static_cast<std::uint8_t>(quant));
        f.insert(f.end(), {0xFF, 0xC4, 0, 31, 0x00, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0});
        for (int v = 0; v < 12; ++v) f.push_back(static_cast<std::uint8_t>(v));
        f.insert(f.end(), {0xFF, 0xC4, 0x01, 0x12, 0x10, 0, 0, 0, 0, 0, 0, 0, 255, 0, 0, 0, 0, 0, 0, 0, 0});
        for (int v = 0; v < 255; ++v) f.push_back(static_cast<std::uint8_t>(v));
        const auto n = static_cast<std::uint8_t>(sampling.size());
        f.insert(f.end(), {0xFF, 0xC0, 0, static_cast<std::uint8_t>(8 + 3 * n), 8, 0, static_cast<std::uint8_t>(height), 0,
                           static_cast<std::uint8_t>(width), n});
        for (std::uint8_t i = 0; i < n; ++i) f.insert(f.end(), {static_cast<std::uint8_t>(i + 1), static_cast<std::uint8_t>(sampling[i]), 0});
        f.insert(f.end(), {0xFF, 0xDA, 0, static_cast<std::uint8_t>(6 + 2 * n), n});
        for (std::uint8_t i = 0; i < n; ++i) f.insert(f.end(), {static_cast<std::uint8_t>(i + 1), 0x00});
        f.insert(f.end(), {0, 63, 0});
        f.insert(f.end(), scan.begin(), scan.end());
        f.insert(f.end(), {0xFF, 0xD9});
        return f;
    }
};

void pngPicturesKeepEveryPixel() {
    // Repeats, gradients and noise each take a different filter, and all come back exact.
    ts2::tga::Pixels picture{70, 33, std::vector<std::uint8_t>(70 * 33 * 4)};
    std::uint32_t noise = 12345;
    for (std::size_t i = 0; i < picture.rgba.size(); ++i) {
        noise = noise * 1103515245u + 12345u;
        const std::size_t x = (i / 4) % 70, y = (i / 4) / 70;
        picture.rgba[i] = static_cast<std::uint8_t>(y < 10 ? 200 : y < 20 ? x * 3 + y : noise >> 24);
    }
    const auto file = ts2::image::encodePng(picture);
    CHECK(file.size() > 33 && file[1] == 'P' && file[2] == 'N' && file[3] == 'G');
    const auto back = ts2::image::decode(file);
    CHECK(back && back->width == 70 && back->height == 33 && back->rgba == picture.rgba);
    bool threw = false;
    try {
        (void)ts2::image::encodePng(ts2::tga::Pixels{4, 4, {}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

// Family pictures are saved as JPEGs with their alpha in an "ALFA" segment. The alpha coding
// reproduces the game's saved segments byte for byte.
void jpegWithAlphaWrites() {
    // Two or more equal bytes make a run of up to 129, the rest go in literals of up to 128.
    std::vector<std::uint8_t> alpha(300, 0);
    alpha[200] = 5;
    alpha[201] = 6;
    alpha[202] = 6;
    alpha[203] = 7;
    const std::vector<std::uint8_t> expected{0x80, 0, 0xBA, 0, 0x00, 5, 0xFF, 6, 0x00, 7, 0xA1, 0};
    CHECK(ts2::image::packAlpha(alpha) == expected);
    std::vector<std::uint8_t> noisy(260);
    for (std::size_t i = 0; i < noisy.size(); ++i) noisy[i] = static_cast<std::uint8_t>(i & 0xFF);
    const auto packedNoise = ts2::image::packAlpha(noisy);
    CHECK(packedNoise.size() == 263 && packedNoise[0] == 127 && packedNoise[129] == 127 && packedNoise[258] == 3);

    // A picture with soft alpha decodes back to the same alpha and close colours.
    ts2::tga::Pixels picture{37, 21, std::vector<std::uint8_t>(37 * 21 * 4)};
    for (std::size_t y = 0; y < 21; ++y) {
        for (std::size_t x = 0; x < 37; ++x) {
            auto* p = &picture.rgba[(y * 37 + x) * 4];
            p[0] = static_cast<std::uint8_t>(x * 6);
            p[1] = static_cast<std::uint8_t>(y * 10);
            p[2] = 128;
            p[3] = static_cast<std::uint8_t>(x < 10 ? 0 : x * 7);
        }
    }
    const auto file = ts2::image::encodeJpegWithAlpha(picture);
    CHECK(file.size() > 200 && file[0] == 0xFF && file[1] == 0xD8);
    const auto back = ts2::image::decode(file);
    CHECK(back && back->width == 37 && back->height == 21);
    if (back) {
        bool alphaSame = true;
        int worst = 0;
        for (std::size_t i = 0; i < 37 * 21; ++i) {
            alphaSame = alphaSame && back->rgba[i * 4 + 3] == picture.rgba[i * 4 + 3];
            for (std::size_t c = 0; c < 3; ++c) {
                worst = std::max(worst, std::abs(back->rgba[i * 4 + c] - picture.rgba[i * 4 + c]));
            }
        }
        CHECK(alphaSame);
        CHECK(worst < 24);
    }
    CHECK(ts2::image::encodeJpegWithAlpha(ts2::tga::Pixels{4, 4, {}}).empty());
}

void picturesAreSentAlone() {
    ts2::tga::Pixels picture{40, 24, std::vector<std::uint8_t>(40 * 24 * 4, 200)};
    auto photo = ts2::jpeg::encode(picture, 90);
    const std::string place = "Exif GPS 52.1 4.3";
    std::vector<std::uint8_t> details{0xFF, 0xE1, 0, static_cast<std::uint8_t>(place.size() + 2)};
    details.insert(details.end(), place.begin(), place.end());
    photo.insert(photo.begin() + 2, details.begin(), details.end());
    const auto sent = ts2::image::pictureAlone(photo);
    CHECK(std::search(sent.begin(), sent.end(), place.begin(), place.end()) == sent.end());
    const auto back = ts2::image::decode(sent);
    CHECK(back && back->width == 40 && back->height == 24 && std::abs(back->rgba[0] - 200) < 4);

    for (std::size_t y = 0; y < 8; ++y) {
        for (std::size_t x = 0; x < 8; ++x) {
            std::fill_n(picture.rgba.begin() + static_cast<std::ptrdiff_t>((y * 40 + x) * 4), 3, std::uint8_t{20});
        }
    }
    const auto plain = ts2::jpeg::encode(picture, 90);
    const std::array<std::pair<bool, bool>, 9> corners{{{}, {false, false}, {true, false}, {true, true}, {false, true}, {false, false}, {true, false}, {true, true}, {false, true}}};
    for (const bool little : {true, false}) {
        for (std::uint8_t orientation = 1; orientation <= 8; ++orientation) {
            std::vector<std::uint8_t> exif{0xFF, 0xE1, 0, 34, 'E', 'x', 'i', 'f', 0, 0};
            const std::vector<std::uint8_t> entry = little ? std::vector<std::uint8_t>{'I', 'I', 42, 0, 8, 0, 0, 0, 1, 0, 0x12, 1, 3, 0, 1, 0, 0, 0, orientation, 0, 0, 0}
                                                           : std::vector<std::uint8_t>{'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1, 1, 0x12, 0, 3, 0, 0, 0, 1, 0, orientation, 0, 0};
            exif.insert(exif.end(), entry.begin(), entry.end());
            exif.resize(36);
            auto turned = plain;
            turned.insert(turned.begin() + 2, exif.begin(), exif.end());
            const auto seen = ts2::image::decode(ts2::image::pictureAlone(turned));
            const bool swapped = orientation >= 5;
            CHECK(seen && seen->width == (swapped ? 24u : 40u) && seen->height == (swapped ? 40u : 24u));
            if (seen) {
                const auto [right, bottom] = corners[orientation];
                const std::size_t at = (bottom ? seen->height - 3 : 2) * std::size_t{seen->width} + (right ? seen->width - 3 : 2);
                CHECK(seen->rgba[at * 4] < 60);
            }
        }
    }

    const std::string text = "not a picture at all";
    CHECK(ts2::image::pictureAlone(std::vector<std::uint8_t>(text.begin(), text.end())).empty());
    photo.resize(20);
    CHECK(ts2::image::pictureAlone(photo).empty());
    CHECK(ts2::image::pictureAlone({}).empty());
}

void jpegDecodesAsTheGame() {
    // Expected blocks come from running the game's JPEG library's own inverse DCT instructions.
    auto grey = [](int quant, const std::map<int, int>& coefficients) {
        JpegWriter w;
        w.block(0, coefficients);
        return ts2::jpeg::decode(w.file(8, 8, quant, {0x11}));
    };
    auto plane = [](const std::optional<ts2::tga::Pixels>& p) {
        std::vector<int> v;
        if (p) {
            for (std::size_t i = 0; i < p->rgba.size(); i += 4) v.push_back(p->rgba[i]);
        }
        return v;
    };
    const std::vector<int> dc{129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129, 129,
                              128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128,
                              128, 128, 128, 128, 128, 128, 128, 128, 129, 129, 129, 129, 129, 129, 129, 129,
                              128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128, 128};
    CHECK(plane(grey(1, {{0, 4}})) == dc);
    const std::vector<int> busy{144, 91,  64,  68,  56,  11, 0,   19, 114, 128, 113, 48,  35,  41,  43,  8,
                                112, 139, 122, 68,  37,  55, 54,  32, 156, 113, 108, 102, 97,  42,  54,  83,
                                160, 116, 93,  112, 101, 71, 64,  92, 135, 142, 131, 78,  92,  110, 115, 74,
                                121, 141, 127, 86,  81,  112, 114, 86, 142, 109, 108, 118, 112, 73,  88,  126};
    CHECK(plane(grey(1, {{0, -300}, {1, 200}, {8, -150}, {9, 90}, {2, 60}, {16, -45}, {27, 33}, {63, -20}, {7, 15}, {56, -10}, {36, 120}})) ==
          busy);
    // Coefficients times quantizers past 16 bits wrap as the game's do.
    const std::vector<int> wrap{128, 128, 0,   0,   0,   0,   0,   0, 255, 255, 255, 0,   0,   0,   0,   0,
                                255, 255, 255, 0,   0,   0,   0,   0, 255, 255, 255, 0,   0,   0,   0,   0,
                                255, 255, 255, 12,  0,   0,   0,   0, 255, 255, 255, 166, 0,   0,   0,   0,
                                255, 255, 255, 0,   0,   0,   0,   0, 255, 255, 255, 128, 128, 128, 255, 255};
    CHECK(plane(grey(255, {{0, 200}, {1, -130}, {8, 129}, {18, 7}})) == wrap);

    // Colour: four flat luma blocks and one chroma pair spread over them, in a picture smaller than
    // its MCU, turned to RGB with the game's integer steps.
    JpegWriter w;
    for (int dcValue : {80, 160, -80, 0}) w.block(0, {{0, dcValue}});
    w.block(1, {{0, -160}});
    w.block(2, {{0, 240}});
    const auto colourFile = w.file(13, 11, 1, {0x22, 0x11, 0x11});
    const auto colour = ts2::jpeg::decode(colourFile);
    CHECK(colour && colour->width == 13 && colour->height == 11);
    if (colour) {
        const std::array<std::array<int, 3>, 4> expected{{{180, 124, 102}, {190, 134, 112}, {160, 104, 82}, {170, 114, 92}}};
        bool same = true;
        for (std::size_t y = 0; y < 11; ++y) {
            for (std::size_t x = 0; x < 13; ++x) {
                const auto& e = expected[(y >= 8 ? 2u : 0u) + (x >= 8 ? 1u : 0u)];
                const auto* p = &colour->rgba[(y * 13 + x) * 4];
                same = same && p[0] == e[0] && p[1] == e[1] && p[2] == e[2] && p[3] == 255;
            }
        }
        CHECK(same);
        const auto viaImage = ts2::image::decode(colourFile);
        CHECK(viaImage && viaImage->rgba == colour->rgba);
        // Over a caller's size limit: refused by both the exact decoder and stb.
        CHECK(!ts2::jpeg::decode(colourFile, 12) && !ts2::image::decode(colourFile, 12) && ts2::image::decode(colourFile, 13));
    }

    // Broken or unsupported files give nothing. Cut-off data never reads past its end.
    CHECK(!ts2::jpeg::decode({}));
    CHECK(!ts2::jpeg::decode(std::vector<std::uint8_t>{0xFF, 0xD8, 0xFF}));
    constexpr std::size_t frame = JpegWriter::kFrame;
    CHECK(colourFile[frame] == 0xFF && colourFile[frame + 1] == 0xC0);
    auto progressive = colourFile;
    progressive[frame + 1] = 0xC2;
    CHECK(!ts2::jpeg::decode(progressive));
    auto huge = colourFile;
    for (std::size_t i = frame + 5; i < frame + 9; ++i) huge[i] = 0xFF;
    CHECK(!ts2::jpeg::decode(huge));
    // A few hundred bytes claiming 8192 x 8192 are refused by both decoders before allocating.
    auto large = colourFile;
    large[frame + 5] = large[frame + 7] = 0x20;
    large[frame + 6] = large[frame + 8] = 0x00;
    CHECK(!ts2::jpeg::decode(large) && !ts2::image::decode(large));
    std::vector<std::uint8_t> bmp(54, 0);
    bmp[0] = 'B';
    bmp[1] = 'M';
    bmp[10] = 54;            // pixels start
    bmp[14] = 40;            // info header size
    bmp[19] = bmp[23] = 0x20;  // 8192 x 8192
    bmp[26] = 1;             // planes
    bmp[28] = 24;            // bits per pixel
    CHECK(!ts2::image::decode(bmp));
    // A 1 x 1 PNG decodes. The same header claiming 8192 x 8192 asks for more than its few bytes can
    // unpack to, and is refused before allocating.
    const std::vector<std::uint8_t> png{
        0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A, 0x00, 0x00, 0x00, 0x0D, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00,
        0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0x1F, 0x15, 0xC4, 0x89, 0x00, 0x00, 0x00,
        0x0D, 0x49, 0x44, 0x41, 0x54, 0x78, 0xDA, 0x63, 0x64, 0x60, 0xF8, 0x5F, 0x0F, 0x00, 0x02, 0x87, 0x01, 0x80,
        0xEB, 0x47, 0xBA, 0x92, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4E, 0x44, 0xAE, 0x42, 0x60, 0x82};
    const auto pngDecoded = ts2::image::decode(png);
    CHECK(pngDecoded && pngDecoded->width == 1 && pngDecoded->height == 1);
    auto largePng = png;
    largePng[18] = largePng[22] = 0x20;  // 8192 x 8192
    largePng[19] = largePng[23] = 0x00;
    CHECK(!ts2::image::decode(largePng));
    // A 1-bit BMP whose palette holds only white: the pixel naming the missing second colour is black.
    std::vector<std::uint8_t> shortPalette(62, 0);
    shortPalette[0] = 'B';
    shortPalette[1] = 'M';
    shortPalette[10] = 58;  // pixels start after one palette entry
    shortPalette[14] = 40;
    shortPalette[18] = 2;   // 2 x 1
    shortPalette[22] = 1;
    shortPalette[26] = 1;
    shortPalette[28] = 1;   // bits per pixel
    shortPalette[54] = shortPalette[55] = shortPalette[56] = 0xFF;
    shortPalette[58] = 0x40;  // first pixel colour 0, second colour 1
    const auto shortDecoded = ts2::image::decode(shortPalette);
    CHECK((shortDecoded && shortDecoded->rgba == std::vector<std::uint8_t>{255, 255, 255, 255, 0, 0, 0, 255}));
    bool safe = true;
    for (std::size_t n = 0; n < colourFile.size(); ++n) {
        const std::vector<std::uint8_t> cut(colourFile.begin(), colourFile.begin() + static_cast<std::ptrdiff_t>(n));
        const auto p = ts2::jpeg::decode(cut);
        safe = safe && (!p || p->rgba.size() == std::size_t{13} * 11 * 4);
    }
    CHECK(safe);
}

void barPaintingKeepsTheFillShape() {
    ts2::tga::Pixels fill{3, 2, {9, 9, 9, 0, 9, 9, 9, 128, 9, 9, 9, 255, 9, 9, 9, 255, 9, 9, 9, 64, 9, 9, 9, 0}};
    ts2::tga::Pixels gradient{3, 2, {1, 2, 3, 255, 4, 5, 6, 255, 7, 8, 9, 255, 10, 11, 12, 255, 13, 14, 15, 0, 16, 17, 18, 255}};
    const auto painted = ts2::content::paintBar(fill, gradient, 1);
    CHECK(painted.width == 3 && painted.height == 2);
    for (std::size_t i = 0; i < 6; ++i) {
        const unsigned mask = fill.rgba[i * 4 + 3];
        for (std::size_t c = 0; c < 4; ++c) {
            CHECK(painted.rgba[i * 4 + c] == gradient.rgba[(3 + i % 3) * 4 + c] * mask / 255);
        }
    }
    ts2::tga::Pixels broken{4, 4, {1, 2, 3}};
    CHECK(ts2::content::paintBar(broken, gradient, 0).rgba.size() == 3);  // left as it is
    CHECK(ts2::content::pixel(gradient, 9, 9) == (std::array<std::uint8_t, 3>{0, 0, 0}));
}

void moodColourFillsTheBackgroundShape() {
    ts2::tga::Pixels shape{2, 1, {255, 255, 0, 0, 200, 200, 10, 255}};
    const auto filled = ts2::content::fillShape(shape, {1, 203, 57});
    CHECK(filled.rgba == (std::vector<std::uint8_t>{1, 203, 57, 0, 1, 203, 57, 255}));
}

void portraitIsCroppedForThumbnails() {
    ts2::tga::Pixels portrait{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 0)};
    portrait.rgba[(38 * 256 + 38) * 4] = 7;
    const auto crop = ts2::content::portraitCrop(portrait);
    CHECK(crop.width == 180 && crop.height == 180 && crop.rgba[0] == 7);
    const auto half = ts2::content::portraitCrop(ts2::tga::Pixels{128, 128, std::vector<std::uint8_t>(128 * 128 * 4, 0)});
    CHECK(half.width == 90);
    CHECK(ts2::content::portraitCrop(ts2::tga::Pixels{4, 2, {1}}).width == 4);  // broken: left as it is
    CHECK(ts2::content::placed(ts2::tga::Pixels{1, 1, {1, 2, 3, 4}}, 100000, 100000, 0, 0).rgba.empty());  // too big: nothing
}

// Want target pictures load in the background: unknown until they arrive, at most four at once,
// a failed read leaves none, and forgetting them while loads run doesn't wait for those.
void targetPicturesLoadInTheBackground() {
    std::promise<void> open;
    const std::shared_future<void> gate = open.get_future().share();
    ts2::content::TargetPictures pictures([gate](const std::filesystem::path& file, std::uint32_t) -> std::optional<ts2::tga::Pixels> {
        gate.wait();
        if (file == "broken") {
            throw std::runtime_error("broken file");
        }
        if (file == "none") {
            return std::nullopt;
        }
        return ts2::tga::Pixels{256, 256, std::vector<std::uint8_t>(256 * 256 * 4, 255)};
    });
    CHECK(pictures.load(1, "good", 0x10) && pictures.load(2, "broken", 0x10) && pictures.load(3, "none", 0x10));
    CHECK(pictures.known(1) && pictures.find(1) == nullptr && !pictures.load(1, "good", 0x10));  // loading
    CHECK(pictures.load(4, "good", 0x10) && !pictures.load(5, "good", 0x10));  // four at most
    CHECK(!pictures.collect());  // nothing finished yet
    open.set_value();
    for (int tries = 0; tries < 500 && pictures.loading() > 0; ++tries) {
        pictures.collect();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(pictures.loading() == 0);
    const auto* good = pictures.find(1);
    CHECK(good && good->width == 44 && good->height == 44 && good->rgba[3] == 255);
    CHECK(pictures.known(2) && pictures.find(2) == nullptr && pictures.find(3) == nullptr);
    pictures.make(6, ts2::tga::Pixels{2048, 2048, std::vector<std::uint8_t>(2048u * 2048u * 4u, 255)});
    CHECK(pictures.known(6) && pictures.find(6) == nullptr);  // too large to be a portrait

    // Forgetting while a load runs returns at once, and the load finishes on its own.
    std::promise<void> later;
    const std::shared_future<void> slow = later.get_future().share();
    auto slowToken = std::make_shared<int>(0);
    const std::weak_ptr<int> slowGone = slowToken;
    {
        ts2::content::TargetPictures waiting([slow, slowToken](const std::filesystem::path&, std::uint32_t) -> std::optional<ts2::tga::Pixels> {
            slow.wait();
            return std::nullopt;
        });
        slowToken.reset();
        CHECK(waiting.load(1, "slow", 0x10));
        waiting.clear();
        CHECK(!waiting.known(1) && waiting.loading() == 0);
        later.set_value();  // let it end before the pictures go
    }

    // Going away while a load is stuck returns at once, and the load ends later on its own.
    std::promise<void> stuck;
    const std::shared_future<void> held = stuck.get_future().share();
    std::promise<void> ended;
    auto endedFuture = ended.get_future();
    std::weak_ptr<std::promise<void>> stuckGone;
    {
        auto endedShared = std::make_shared<std::promise<void>>(std::move(ended));
        stuckGone = endedShared;
        ts2::content::TargetPictures leaving([held, endedShared](const std::filesystem::path&, std::uint32_t) -> std::optional<ts2::tga::Pixels> {
            held.wait();
            endedShared->set_value();
            return std::nullopt;
        });
        CHECK(leaving.load(1, "stuck", 0x10));
    }
    stuck.set_value();
    CHECK(endedFuture.wait_for(std::chrono::seconds(5)) == std::future_status::ready);

    // Both left-over threads free what they hold after their result is in. The test waits for that,
    // so the debug leak check after it doesn't count memory a finishing thread is about to free.
    for (int tries = 0; tries < 500 && !(slowGone.expired() && stuckGone.expired()); ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    CHECK(slowGone.expired() && stuckGone.expired());
    std::this_thread::sleep_for(std::chrono::milliseconds(50));  // the thread's own last frees
}

// Bump heights become the game's normal map, texel for texel: the centre texel of each 3 x 3 image
// has the diagonal neighbours of a texel of wall-brickandmetal-bump, and the colour the game makes
// of it.
void bumpHeightsBecomeTheGamesNormals() {
    struct Case {
        std::uint8_t aboveLeft, aboveRight, belowLeft, belowRight;
        std::uint8_t r, g, b;
    };
    for (const Case& c : {Case{225, 183, 238, 236, 171, 62, 228}, Case{205, 240, 232, 237, 82, 100, 243},
                          Case{164, 179, 135, 168, 76, 170, 236}}) {
        const std::vector<std::uint8_t> heights{c.aboveLeft, 7, c.aboveRight, 9, 200, 3, c.belowLeft, 1, c.belowRight};
        const auto normals = ts2::scene::bumpNormals(heights, 3, 3, 10);
        CHECK(normals.size() == 36);
        CHECK(normals[16] == c.r && normals[17] == c.g && normals[18] == c.b && normals[19] == 255);
    }
    // Flat: straight up. The neighbours wrap around the edges.
    const auto flat = ts2::scene::bumpNormals(std::vector<std::uint8_t>(8, 90), 4, 2);
    CHECK(flat.size() == 32 && flat[0] == 128 && flat[1] == 128 && flat[2] == 255);
    CHECK(ts2::scene::bumpNormals(std::vector<std::uint8_t>(8, 90), 4, 2, 0).empty());
    const auto wrapped = ts2::scene::bumpNormals(std::vector<std::uint8_t>{0, 0, 0, 255}, 4, 1);
    CHECK(wrapped[0] == 253 && wrapped[1] == 128 && wrapped[2] == 153);  // the 255 on the far end is its left neighbour
    CHECK(wrapped[2 * 4] == 2 && wrapped[1 * 4] == 128);
    // Heights that don't fill the size give nothing.
    CHECK(ts2::scene::bumpNormals(std::vector<std::uint8_t>(5, 0), 2, 3).empty());
    CHECK(ts2::scene::bumpNormals({}, 0, 0).empty());
}

// A ground decal covers the terrain tiles its turned rectangle reaches, whole, its texture spanning
// the rectangle.
void groundDecalsCoverTheTilesTheyReach() {
    ts2::scene::PaintedTerrain t;
    t.columns = t.rows = 4;
    t.tileSize = 10;
    for (std::uint32_t y = 0; y < 4; ++y) {
        for (std::uint32_t x = 0; x < 4; ++x) {
            t.heights.push_back(300 + 0.5f * static_cast<float>(x) * 10 + 0.25f * static_cast<float>(y) * 10);
        }
    }
    const auto p = ts2::scene::groundDecal(t, {15, 15}, 10, 0.125f, 0);
    CHECK(!p.indices.empty() && p.indices.size() % 3 == 0);
    // Whole tiles on the terrain's own corners, the middle tile among them.
    bool onCorners = true, middle = false;
    for (std::size_t v = 0; v * 3 < p.positions.size(); ++v) {
        const float x = p.positions[v * 3], y = p.positions[v * 3 + 1], z = p.positions[v * 3 + 2];
        onCorners = onCorners && std::fmod(x, 10.0f) == 0 && std::fmod(y, 10.0f) == 0 && std::abs(z - (300 + 0.5f * x + 0.25f * y)) < 1e-3f;
        middle = middle || (x == 20 && y == 20);
    }
    CHECK(onCorners && middle);
    // A rectangle half as deep as wide, unturned, reaches only the middle tile: its texture runs from
    // 0 to 1 across and from -0.5 to 1.5 down the tile.
    const auto r = ts2::scene::groundDecal(t, {15, 15}, 10, 0, 0, 0.5f);
    float lowU = 9, highU = -9, lowV = 9, highV = -9;
    for (std::size_t v = 0; v + 1 < r.uvs.size(); v += 2) {
        lowU = std::min(lowU, r.uvs[v]);
        highU = std::max(highU, r.uvs[v]);
        lowV = std::min(lowV, r.uvs[v + 1]);
        highV = std::max(highV, r.uvs[v + 1]);
    }
    CHECK(std::abs(lowU) < 1e-4f && std::abs(highU - 1) < 1e-4f && std::abs(lowV + 0.5f) < 1e-4f && std::abs(highV - 1.5f) < 1e-4f);
    CHECK(ts2::scene::groundDecal(t, {15, 15}, 10, 0, 0, 0).indices.empty());
    CHECK(ts2::scene::groundDecal(t, {15, 15}, 10, 0, 0, std::numeric_limits<float>::quiet_NaN()).indices.empty());
    const auto pose = ts2::scene::DecorationPose::of(ts2::scene::Transform::at(20, 5, 0, 1.57079633f));
    const auto carried = ts2::scene::layDecal(t, {0, 0, {10, 5}, -0.25f, 10, 0.5f}, pose);
    CHECK(carried.positions == r.positions && carried.uvs.size() == r.uvs.size());
    CHECK(std::ranges::equal(carried.uvs, r.uvs, [](float a, float b) { return std::abs(a - b) < 1e-3f; }));
    // Past the terrain's edge nothing is left, and broken values give nothing.
    CHECK(ts2::scene::groundDecal(t, {-50, -50}, 10, 0, 0).indices.empty());
    const float nan = std::numeric_limits<float>::quiet_NaN(), inf = std::numeric_limits<float>::infinity();
    CHECK(ts2::scene::groundDecal(t, {nan, 15}, 10, 0, 0).indices.empty());
    CHECK(ts2::scene::groundDecal(t, {1e30f, 15}, 10, 0, 0).indices.empty());
    CHECK(ts2::scene::groundDecal(t, {15, 15}, 0, 0, 0).indices.empty());
    CHECK(ts2::scene::groundDecal(t, {15, 15}, inf, 0, 0).indices.empty());
    CHECK(ts2::scene::groundDecal(t, {15, 15}, 10, nan, 0).indices.empty());
    auto tiny = t;
    tiny.tileSize = 1e-30f;
    CHECK(ts2::scene::groundDecal(tiny, {0, 0}, 10, 0, 0).indices.size() <= 9 * 2 * 15);
    auto shortHeights = t;
    shortHeights.heights.pop_back();
    CHECK(ts2::scene::groundDecal(shortHeights, {15, 15}, 10, 0, 0).indices.empty());
}

using Point = std::array<float, 3>;
using Clips = std::vector<ts2::scene::LayeredClip>;
using Places = std::vector<ts2::scene::Transform>;

ts2::anim::Channel headPart(const std::string& name, ts2::anim::ChannelKind kind, const std::vector<float>& values, bool additive = false,
                            std::uint32_t chain = 15) {
    ts2::anim::Channel c;
    c.name = name;
    c.flags = chain << 25 | static_cast<std::uint32_t>(kind) << 22 | (additive ? 0u : 0x8000u);
    for (const float v : values) {
        c.components.emplace_back().keys.push_back({0, v, 0, 0});
    }
    return c;
}

constexpr std::size_t kSpineNode = 2, kHeadNode = 6, kGripNode = 7, kHandNode = 10;

ts2::scene::Rig headRig() {
    const std::array<float, 4> none{0, 0, 0, 1};
    ts2::scene::Rig rig;
    rig.nodes.push_back({"auskel", -1, {0, 0, 0}, none});
    rig.nodes.push_back({"root_trans", 0, {0, 0, 0}, none});
    rig.nodes.push_back({"spine0", 1, {0, 0, 1}, none});
    rig.nodes.push_back({"spine1", 2, {0, 0, 0.1f}, none});
    rig.nodes.push_back({"spine2", 3, {0, 0, 0.1f}, none});
    rig.nodes.push_back({"neck", 4, {0, 0, 0.1f}, none});
    rig.nodes.push_back({"head", 5, {0, 0, 0.1f}, none});
    rig.nodes.push_back({"head_grip", 6, {0, 0.075f, 0}, none});
    rig.nodes.push_back({"l_a0", 4, {0.2f, 0, 0}, none});
    rig.nodes.push_back({"l_a1", 8, {0, 0.25f, 0}, none});
    rig.nodes.push_back({"l_a2", 9, {0, 0.25f, 0}, none});
    return rig;
}

std::shared_ptr<ts2::anim::Animation> headClip(const Point& target, const Point& pole, bool additive = false) {
    using ts2::anim::ChannelKind;
    auto a = std::make_shared<ts2::anim::Animation>();
    a->duration = 1000;
    a->targetTypes = {1};
    a->channels = {headPart("head_ikctr", ChannelKind::Translation, {target[0], target[1], target[2]}, additive),
                   headPart("head_ikpole", ChannelKind::Translation, {pole[0], pole[1], pole[2]}, additive)};
    ts2::anim::IkChain chain;
    chain.strategy = ts2::anim::kLookAtStrategy;
    chain.begin = chain.beginMirror = ts2::hash::crc32("head");
    chain.end = chain.endMirror = ts2::hash::crc32("head_grip");
    chain.pole = ts2::hash::crc32("head_ikpole");
    chain.targets.emplace_back().position = ts2::hash::crc32("head_ikctr");
    a->chains.push_back(chain);
    return a;
}

void weighHead(ts2::anim::Animation& a, float weight) {
    a.channels.push_back(headPart("head_ikctr", ts2::anim::ChannelKind::Scalar, {weight}));
    a.chains[0].extra = ts2::hash::crc32("head_ikctr");
}

bool headAimedAt(const Places& world, const Point& target, const Point& pole) {
    const auto& h = world[kHeadNode].m;
    const auto& g = world[kGripNode].m;
    const Point to{target[0] - g[3], target[1] - g[7], target[2] - g[11]};
    const Point up{pole[0] - h[3], pole[1] - h[7], pole[2] - h[11]};
    const auto on = [&](const Point& v, std::size_t axis) { return v[0] * h[axis] + v[1] * h[axis + 4] + v[2] * h[axis + 8]; };
    return on(to, 2) > 0 && std::abs(on(to, 0)) < 1e-3f && std::abs(on(to, 1)) < 1e-3f && std::abs(on(up, 0)) < 1e-3f && on(up, 1) > 0;
}

float apartFrom(const ts2::scene::Transform& at, const Point& p) { return std::hypot(at.m[3] - p[0], at.m[7] - p[1], at.m[11] - p[2]); }

bool samePlaces(const Places& a, const Places& b) {
    return std::ranges::equal(a, b, [](const auto& x, const auto& y) {
        return std::ranges::equal(x.m, y.m, [](float p, float q) { return std::abs(p - q) < 1e-4f; });
    });
}

bool finitePlaces(const Places& world) {
    return std::ranges::all_of(world, [](const auto& t) { return std::ranges::all_of(t.m, [](float v) { return std::isfinite(v); }); });
}

Places layeredPose(const ts2::scene::Rig& rig, const Clips& clips, std::vector<ts2::scene::HeldJoint>* held = nullptr) {
    Places world;
    ts2::scene::poseRigLayered(rig, clips, world, held);
    return world;
}

constexpr Point kAim{1, 2, 1.7f}, kAimPole{0, 0.2f, 3};

void clipsAimTheHead() {
    const auto rig = headRig();
    const auto clip = ts2::scene::bindAnimation(rig, headClip(kAim, kAimPole));
    CHECK(clip.heads.size() == 1 && clip.limbs.empty());
    Places world;
    ts2::scene::poseRig(rig, &clip, 0, world);
    CHECK(headAimedAt(world, kAim, kAimPole));
    std::vector<ts2::scene::HeldJoint> held;
    CHECK(samePlaces(world, layeredPose(rig, {{&clip, 0, 1, 0}}, &held)));
    CHECK(samePlaces(world, layeredPose(rig, {}, &held)));

    ts2::scene::Mesh mesh;
    mesh.skin.resize(1);
    mesh.skin[0].rest = ts2::scene::Transform{};
    Places joints;
    ts2::scene::skinMatrices(mesh, {static_cast<int>(kHeadNode)}, rig, &clip, world, joints);
    CHECK(samePlaces(joints, {world[kHeadNode]}));

    auto pet = rig;
    pet.nodes[3].name = "neck0";
    CHECK(ts2::scene::bindAnimation(pet, headClip(kAim, kAimPole)).heads.empty());
}

void clipAimsTurnAndMirror() {
    auto rig = headRig();
    rig.nodes.push_back({"head_ikctr", 0, {0, 0, 0}, {0, 0, 0, 1}});
    rig.nodes.back().mirrorAxis = 2;
    rig.nodes.back().turnAxis = 0;
    rig.nodes[kSpineNode].mirrorAxis = 1;
    rig.nodes[kSpineNode].turnAxis = 2;
    constexpr float kTurn = 1.57f;
    for (const bool mirrored : {false, true}) {
        const auto moved = [&](Point p) {
            p[0] = mirrored ? -p[0] : p[0];
            return ts2::scene::turnedPlace(p, 2, mirrored ? -kTurn : kTurn);
        };
        auto a = headClip(kAim, kAimPole);
        a->frameTurn = kTurn;
        const auto clip = ts2::scene::bindAnimation(rig, a, mirrored);
        Places world;
        ts2::scene::poseRig(rig, &clip, 0, world);
        CHECK(headAimedAt(world, moved(kAim), moved(kAimPole)));
        CHECK(samePlaces(world, layeredPose(rig, {{&clip, 0, 1, 0, 0, mirrored ? -kTurn : kTurn}})));

        auto inSpine = headClip({0.3f, 1, 0.8f}, {0, 0.1f, 2});
        inSpine->frameTurn = kTurn;
        auto& chain = inSpine->chains[0];
        auto& target = chain.targets[0];
        target.kind = 1;
        target.frame = target.frameMirror = chain.poleFrame = chain.poleFrameMirror = ts2::hash::crc32("spine0");
        const auto framed = ts2::scene::bindAnimation(rig, inSpine, mirrored);
        ts2::scene::poseRig(rig, &framed, 0, world);
        const float side = mirrored ? -1.0f : 1.0f;
        CHECK(headAimedAt(world, {0.3f, side, 1.8f}, {0, 0.1f * side, 3}));
        CHECK(samePlaces(world, layeredPose(rig, {{&framed, 0, 1, 0, 0, mirrored ? -kTurn : kTurn}})));
    }
}

void clipAimsShareTheHead() {
    const auto rig = headRig();
    const auto turnWith = [&](float weight, bool layered) {
        auto a = headClip(kAim, kAimPole);
        weighHead(*a, weight);
        a->channels.push_back(headPart("head", ts2::anim::ChannelKind::Rotation, {20, 0, 0}, false, 0));
        const auto clip = ts2::scene::bindAnimation(rig, a);
        Places world;
        if (layered) {
            world = layeredPose(rig, {{&clip, 0, 1, 0}});
        } else {
            ts2::scene::poseRig(rig, &clip, 0, world);
        }
        return ts2::scene::turnOf(world[kHeadNode]);
    };
    const auto same = [](const std::array<float, 4>& a, const std::array<float, 4>& b) {
        return std::abs(std::abs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]) - 1) < 1e-4f;
    };
    const auto own = ts2::scene::eulerRotation(20, 0, 0);
    for (const bool layered : {false, true}) {
        const auto aimed = turnWith(1, layered);
        CHECK(!same(aimed, own));
        CHECK(same(turnWith(0, layered), own) && same(turnWith(-0.13f, layered), own) && same(turnWith(2, layered), aimed));
        CHECK(same(turnWith(0.5f, layered), ts2::scene::turnToward(own, aimed, 0.5f)));
    }

    const Point other{-1, 1.5f, 2}, otherPole{0.4f, 0, 3};
    const auto between = [](const Point& a, const Point& b, float t) {
        return Point{a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t, a[2] + (b[2] - a[2]) * t};
    };
    const auto first = ts2::scene::bindAnimation(rig, headClip(kAim, kAimPole)), second = ts2::scene::bindAnimation(rig, headClip(other, otherPole));
    const Point mixed = between(kAim, other, 0.25f), mixedPole = between(kAimPole, otherPole, 0.25f);
    CHECK(headAimedAt(layeredPose(rig, {{&first, 0, 0.75f, 0, 0}, {&second, 0, 0.25f, 0, 1}}), mixed, mixedPole));
    CHECK(headAimedAt(layeredPose(rig, {{&first, 0, 1, 0}, {&second, 0, 0.25f, 2}}), mixed, mixedPole));

    const auto shift = ts2::scene::bindAnimation(rig, headClip({0.2f, 0, -0.4f}, {0, 0, 0}, true));
    CHECK(headAimedAt(layeredPose(rig, {{&first, 0, 1, 0}, {&shift, 0, 0.5f, 1}}), {1.1f, 2, 1.5f}, kAimPole));
    CHECK(samePlaces(layeredPose(rig, {{&shift, 0, 1, 1}}), layeredPose(rig, {})));

    auto nod = std::make_shared<ts2::anim::Animation>();
    nod->channels.push_back(headPart("head", ts2::anim::ChannelKind::Rotation, {30, 0, 0}, true));
    const auto nodding = ts2::scene::bindAnimation(rig, nod);
    const auto still = layeredPose(rig, {{&first, 0, 1, 0}}), nodded = layeredPose(rig, {{&first, 0, 1, 0}, {&nodding, 0, 1, 1}});
    CHECK(same(ts2::scene::turnOf(nodded[kHeadNode]),
               ts2::scene::turnProduct(ts2::scene::turnOf(still[kHeadNode]), ts2::scene::eulerRotation(30, 0, 0))));
}

void reachWithHand(ts2::anim::Animation& a, const Point& at, const char* frame) {
    using ts2::anim::ChannelKind;
    a.channels.push_back(headPart("handctr", ChannelKind::Translation, {at[0], at[1], at[2]}));
    a.channels.push_back(headPart("handpole", ChannelKind::Translation, {1, 0, 0.5f}));
    for (const char* joint : {"spine0", "spine1", "spine2", "neck"}) {
        a.channels.push_back(headPart(joint, ChannelKind::Rotation, {0, 0, 0}));
    }
    ts2::anim::IkChain arm;
    arm.strategy = ts2::anim::kLimbStrategy;
    arm.begin = ts2::hash::crc32("l_a0");
    arm.end = ts2::hash::crc32("l_a2");
    arm.pole = ts2::hash::crc32("handpole");
    auto& target = arm.targets.emplace_back();
    target.position = ts2::hash::crc32("handctr");
    if (frame != nullptr) {
        target.kind = 1;
        target.frame = ts2::hash::crc32(frame);
    }
    a.chains.push_back(arm);
}

void looksShareTheClipsAim() {
    const auto rig = headRig();
    const Point other{-1, 1.5f, 2}, otherPole{0.4f, 0, 3};
    const auto clip = ts2::scene::bindAnimation(rig, headClip(kAim, kAimPole));
    std::array<float, 4> started{};
    const auto looking = [&](const Clips& clips, float weight, float spineTurn) {
        const std::function<std::optional<ts2::scene::HeadLook>(const ts2::scene::HeadPlace&)> look = [&](const ts2::scene::HeadPlace& head) {
            started = head.headTurn;
            return ts2::scene::HeadLook{weight, other, otherPole, spineTurn};
        };
        Places world;
        ts2::scene::poseRigLayered(rig, clips, world, nullptr, &look);
        return world;
    };
    const Clips one{{&clip, 0, 1, 0}};
    const auto alone = layeredPose(rig, one);
    CHECK(samePlaces(looking(one, 0, 0), alone));
    CHECK(headAimedAt(looking(one, 1, 0), other, otherPole));
    CHECK(headAimedAt(looking(one, 0.5f, 0), {0, 1.75f, 1.85f}, {0.2f, 0.1f, 3}));
    const auto aimed = ts2::scene::turnOf(alone[kHeadNode]);
    CHECK(std::abs(std::abs(started[0] * aimed[0] + started[1] * aimed[1] + started[2] * aimed[2] + started[3] * aimed[3]) - 1) < 1e-4f);

    const Point cheek{0.05f, 0.05f, 0.05f}, still{0.3f, 0.2f, 1.3f};
    auto holding = headClip(kAim, kAimPole), pointing = std::make_shared<ts2::anim::Animation>();
    reachWithHand(*holding, cheek, "head_grip");
    reachWithHand(*pointing, still, nullptr);
    const auto onCheek = ts2::scene::bindAnimation(rig, holding), inSpace = ts2::scene::bindAnimation(rig, pointing);
    const auto cheekOf = [&](const Places& world) {
        Point p = cheek;
        world[kGripNode].apply(p.data(), true);
        return p;
    };
    Places world;
    ts2::scene::poseRig(rig, &onCheek, 0, world);
    CHECK(headAimedAt(world, kAim, kAimPole) && apartFrom(world[kHandNode], cheekOf(world)) < 1e-3f);
    for (const float weight : {0.0f, 0.5f, 1.0f}) {
        world = looking({{&onCheek, 0, 1, 0}}, weight, 0.5f);
        CHECK(apartFrom(world[kHandNode], cheekOf(world)) < 1e-3f);
    }
    world = looking({{&inSpace, 0, 1, 0}}, 1, 0.5f);
    CHECK(std::abs(world[kSpineNode].m[0] - std::cos(0.1f)) < 1e-4f);
    CHECK(headAimedAt(world, other, otherPole) && apartFrom(world[kHandNode], still) < 1e-3f);

    auto inSpine = headClip({0.3f, 1, 0.8f}, {0, 0.1f, 2});
    for (const char* joint : {"spine0", "spine1", "spine2", "neck"}) {
        inSpine->channels.push_back(headPart(joint, ts2::anim::ChannelKind::Rotation, {0, 0, 0}));
    }
    auto& chain = inSpine->chains[0];
    chain.targets[0].kind = 1;
    chain.targets[0].frame = chain.poleFrame = ts2::hash::crc32("spine0");
    const auto framed = ts2::scene::bindAnimation(rig, inSpine);
    world = looking({{&framed, 0, 1, 0}}, 0.5f, 0.5f);
    Point target{0.3f, 1, 0.8f}, pole{0, 0.1f, 2};
    world[kSpineNode].apply(target.data(), true);
    world[kSpineNode].apply(pole.data(), true);
    for (std::size_t k = 0; k < 3; ++k) {
        target[k] = (target[k] + other[k]) / 2;
        pole[k] = (pole[k] + otherPole[k]) / 2;
    }
    CHECK(headAimedAt(world, target, pole));

    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto broken = ts2::scene::bindAnimation(rig, headClip({nan, 2, 1}, kAimPole)), brokenAdding = ts2::scene::bindAnimation(rig, headClip({nan, 2, 1}, kAimPole, true));
    CHECK(headAimedAt(looking({{&broken, 0, 1, 0}}, 0.5f, 0), other, {0.2f, 0.1f, 3}));
    CHECK(headAimedAt(looking({{&brokenAdding, 0, 1, 0}}, 1, 0), other, {0.4f, 0.2f, 6}));
}

void walksFitTheirAimToTheSim() {
    auto rig = headRig();
    rig.stretch = 0.94f;
    for (const std::uint16_t type : {std::uint16_t{1}, std::uint16_t{5}}) {
        for (const float height : {1.7f, -0.5f}) {
            auto a = headClip({1, 2, height}, kAimPole);
            a->targetTypes = {type};
            const auto clip = ts2::scene::bindAnimation(rig, a);
            Places world;
            ts2::scene::poseRig(rig, &clip, 0, world);
            if (type == 5) {
                CHECK(headAimedAt(world, {1, 1.88f, height > 0 ? 1.598f : -0.44f}, {0, 0.188f, 2.82f}));
            } else {
                CHECK(headAimedAt(world, {1, 2, height}, kAimPole));
            }
        }
    }
}

void brokenHeadAimsAreLeftOut() {
    const auto rig = headRig();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto posed = [&](const std::shared_ptr<ts2::anim::Animation>& a) {
        const auto clip = ts2::scene::bindAnimation(rig, a);
        Places world;
        ts2::scene::poseRig(rig, &clip, 0, world);
        CHECK(finitePlaces(world) && samePlaces(world, layeredPose(rig, {{&clip, 0, 1, 0}})));
        return world;
    };
    Places rest;
    ts2::scene::poseRig(rig, nullptr, 0, rest);

    auto wrongEnd = headClip(kAim, kAimPole);
    wrongEnd->chains[0].end = ts2::hash::crc32("l_a2");
    CHECK(ts2::scene::bindAnimation(rig, wrongEnd).heads.empty());
    auto noFrame = headClip(kAim, kAimPole);
    noFrame->chains[0].targets[0].kind = 1;
    noFrame->chains[0].targets[0].frame = 77;
    CHECK(ts2::scene::bindAnimation(rig, noFrame).heads.empty());
    auto noPole = headClip(kAim, kAimPole);
    noPole->chains[0].pole = 0;
    CHECK(ts2::scene::bindAnimation(rig, noPole).heads.size() == 1 && samePlaces(posed(noPole), rest));
    auto many = headClip(kAim, kAimPole);
    many->chains[0].targets.resize(65535, many->chains[0].targets[0]);
    CHECK(ts2::scene::bindAnimation(rig, many).heads[0].targets.size() <= 8 && headAimedAt(posed(many), kAim, kAimPole));
    for (const float bad : {nan, std::numeric_limits<float>::infinity(), 1e30f}) {
        CHECK(samePlaces(posed(headClip({bad, 2, 1}, kAimPole)), rest));
    }
    CHECK(samePlaces(posed(headClip({0, 0.01f, 1.4f}, kAimPole)), rest));
}

void mirroredLimbsKeepAPoleWithoutAJoint() {
    ts2::scene::Rig rig;
    rig.nodes.push_back({"skel", -1, {0, 0, 0}, {0, 0, 0, 1}});
    for (int i = 0; i < 3; ++i) {
        rig.nodes.push_back({"r_a" + std::to_string(i), i, {0, i == 0 ? 1.0f : 0.25f, 0}, {0, 0, 0, 1}});
    }
    ts2::anim::Animation a;
    reachWithHand(a, {0.2f, 1.3f, 0.1f}, nullptr);
    a.chains[0].beginMirror = ts2::hash::crc32("r_a0");
    a.chains[0].endMirror = ts2::hash::crc32("r_a2");
    const auto clip = ts2::scene::bindAnimation(rig, std::make_shared<ts2::anim::Animation>(a), true);
    Places world;
    ts2::scene::poseRig(rig, &clip, 0, world);
    CHECK(apartFrom(world.back(), {-0.2f, 1.3f, 0.1f}) < 1e-4f);
}

} // namespace

std::vector<Test> modelAndImageTests() {
    return {
        {"clip effect events read their keys", clipEffectEventsReadTheirKeys},
        {"ground decals cover the tiles they reach", groundDecalsCoverTheTilesTheyReach},
        {"clips fit the skeleton's stretch", clipsFitTheSkeletonsStretch},
        {"Limb IK reaches channel targets", limbIkReachesChannelTargets},
        {"Limb IK leaves every joint placed", limbIkLeavesEveryJointPlaced},
        {"Limb IK adds additive targets", limbIkAddsAdditiveTargets},
        {"Limb IK reaches bones of the IK object", limbIkReachesBonesOfTheIkObject},
        {"Clips aim the head", clipsAimTheHead},
        {"Clips' head aims turn and mirror", clipAimsTurnAndMirror},
        {"Clips' head aims share the head", clipAimsShareTheHead},
        {"Looks share the clips' head aim", looksShareTheClipsAim},
        {"Walks fit their head aim to the Sim", walksFitTheirAimToTheSim},
        {"Broken head aims are left out", brokenHeadAimsAreLeftOut},
        {"Mirrored limbs keep a pole without a joint", mirroredLimbsKeepAPoleWithoutAJoint},
        {"JPEG pictures decode as the game decodes them", jpegDecodesAsTheGame},
        {"JPEG pictures with alpha write as the game lays them out", jpegWithAlphaWrites},
        {"PNG pictures keep every pixel", pngPicturesKeepEveryPixel},
        {"scenegraph hashes and textures", scenegraphHashesAndTextures},
        {"Light resources are read", lightResourcesAreRead},
        {"data list reads flags and two-float vectors", dataListReadsFlagsAndTwoFloatVectors},
        {"geometry nodes name the groups without shadow", geometryNodesNameTheGroupsWithoutShadow},
        {"shape skips part extra names", shapeSkipsPartExtraNames},
        {"shape before version 8 links its geometry", shapeBeforeVersion8LinksItsGeometry},
        {"Shapes are drawn at the detail asked for", shapesAreDrawnAtTheDetailAskedFor},
        {"A shape with one node has simpler twins by name", aShapeWithOneNodeHasSimplerTwinsByName},
        {"old mesh versions parse", oldMeshVersionsParse},
        {"old texture versions parse", oldTextureVersionsParse},
        {"bump heights become the game's normals", bumpHeightsBecomeTheGamesNormals},
        {"targa images decode", targaImagesDecode},
        {"neighborhood videos decode", neighborhoodVideosDecode},
        {"animation curves sample", animationCurvesSample},
        {"bar painting keeps the fill shape", barPaintingKeepsTheFillShape},
        {"mood colour fills the background shape", moodColourFillsTheBackgroundShape},
        {"portrait is cropped for thumbnails", portraitIsCroppedForThumbnails},
        {"target pictures load in the background", targetPicturesLoadInTheBackground},
        {"pictures are sent alone and upright", picturesAreSentAlone},
    };
}
