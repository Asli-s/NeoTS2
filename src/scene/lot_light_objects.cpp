#include "scene/lot_light_objects.hpp"

#include "content/lot.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/objd.hpp"
#include "formats/resource_types.hpp"
#include "formats/scenegraph.hpp"
#include "scene/assets.hpp"
#include "scene/lamp_lights.hpp"
#include "scene/lot_parts.hpp"
#include "scene/wall_runs.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>

namespace ts2::scene::lotlightobjects {

namespace {

namespace sg = scenegraph;

std::string lowered(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Not in the original game: a colour for a lamp whose light the light files leave white. `wears` is
// part of the name of the material the lamp must wear, empty for every look of the lamp.
struct LampColor {
    std::string_view light;
    std::string_view wears;
    std::array<float, 3> color;      // on Sims and things
    std::array<float, 3> diffusion;  // on floors and walls
};

// Red, green and blue are the light files' own. The rest are made to match the lamps' looks.
constexpr std::array<float, 3> kRed{1, 0.25f, 0.25f}, kRedFloor{1, 0.2f, 0.2f};
constexpr std::array<float, 3> kGreen{0.25f, 1, 0.25f}, kGreenFloor{0.2f, 1, 0.2f};
constexpr std::array<float, 3> kBlue{0.25f, 0.25f, 1}, kBlueFloor{0.2f, 0.2f, 1};
constexpr std::array<float, 3> kSkyBlue{0.68f, 0.8f, 1}, kSkyBlueFloor{0.62f, 0.77f, 1};
constexpr std::array<float, 3> kCandle{1, 0.81f, 0.47f}, kCandleFloor{1, 0.78f, 0.43f};
constexpr std::array<float, 3> kPinkPurple{0.8f, 0.3f, 1}, kPinkPurpleFloor{0.75f, 0.25f, 1};
constexpr std::array<float, 3> kOrangeRed{1, 0.4f, 0.2f}, kOrangeRedFloor{1, 0.35f, 0.15f};
constexpr std::array<float, 3> kBluePink{0.85f, 0.6f, 1}, kBluePinkFloor{0.8f, 0.55f, 1};
constexpr std::array<float, 3> kOrange{1, 0.6f, 0.25f}, kOrangeFloor{1, 0.55f, 0.2f};
constexpr std::array<float, 3> kCyan{0.3f, 0.9f, 1}, kCyanFloor{0.25f, 0.85f, 1};
constexpr std::array<float, 3> kPaleBlue{0.8f, 0.88f, 1}, kPaleBlueFloor{0.75f, 0.85f, 1};
constexpr std::array<float, 3> kRust{1, 0.64f, 0.44f}, kRustFloor{1, 0.6f, 0.4f};
constexpr std::array<float, 3> kYellow{1, 0.9f, 0.25f}, kYellowFloor{1, 0.85f, 0.2f};
constexpr std::array<float, 3> kSoftRed{1, 0.5f, 0.45f}, kSoftRedFloor{1, 0.45f, 0.4f};
constexpr std::array<float, 3> kCyanBlue{0.35f, 0.7f, 1}, kCyanBlueFloor{0.3f, 0.65f, 1};
constexpr std::array<float, 3> kOlive{0.75f, 0.85f, 0.35f}, kOliveFloor{0.7f, 0.8f, 0.3f};

constexpr LampColor kLampColors[] = {
    {"lightingtablelampan_light", "_red", kRed, kRedFloor},
    {"lightingtablemylonit_light", "_red", kSoftRed, kSoftRedFloor},
    {"lightingtablemylonit_light", "_blue", kCyanBlue, kCyanBlueFloor},
    {"lightingtablemylonit_light", "_green", kOlive, kOliveFloor},
    {"lightingfloorum_light", "_red", kRed, kRedFloor},
    {"lightingfloorum_light", "_blue", kBlue, kBlueFloor},
    {"lightingfloorum_light", "_green", kGreen, kGreenFloor},
    {"lightingfloormarek_light", "_red", kOrangeRed, kOrangeRedFloor},
    {"lightingfloormarek_light", "_blue", kCyanBlue, kCyanBlueFloor},
    {"lightingfloormarek_light", "_green", kOlive, kOliveFloor},
    {"lightingfloormarek_light", "_purple", kPinkPurple, kPinkPurpleFloor},
    {"lightingfloormarek_light", "_yellow", kYellow, kYellowFloor},
    {"lightingwallvalue2_light", "", kSkyBlue, kSkyBlueFloor},
    // The SaunaSoothe Wall Light, also under the sconce's name its object lists.
    {"lightingwallsauna_light", "", kRust, kRustFloor},
    {"lightingwallsconceclamshell_light", "wallsauna", kRust, kRustFloor},
    {"lightingwallsconceclamshell", "wallsauna", kRust, kRustFloor},
    // The Chinese Riddle Lantern.
    {"lightingceilingcentralasian_light", "_pink", kBluePink, kBluePinkFloor},
    {"lightingceilingcentralasian_light", "_blue", kPaleBlue, kPaleBlueFloor},
    {"lightingceilingcentralasian_light", "_red", kOrange, kOrangeFloor},
    {"lightingceilingcentralasian_light", "_turq", kCyan, kCyanFloor},
    // Pete's Postlight, whose light goes by a club torch's name.
    {"lightingfloorclublamptorch_light", "tikitorch", kCandle, kCandleFloor},
    {"lightingtablepartyhurricane_light", "", kCandle, kCandleFloor},
    {"lightingtablecandlegoth_light", "", kCandle, kCandleFloor},
    {"lightingtabletealightikeaps_light", "", kCandle, kCandleFloor},
    // The same candle holder where its light goes by the name its object lists.
    {"lightingtablevalue_01_light", "candlegoth", kCandle, kCandleFloor},
};

// A material's name in lower case without its _lit or _unlit ending.
std::string designOf(const std::string& material) {
    std::string name = lowered(material);
    for (const std::string_view ending : {"_unlit", "_lit"}) {
        if (name.size() > ending.size() && name.compare(name.size() - ending.size(), ending.size(), ending) == 0) {
            name.resize(name.size() - ending.size());
            break;
        }
    }
    return name;
}

// Which of a lamp's lights don't count. A light named "<material>_designmodelight" counts only while
// the lamp wears that material. When none matches, the first is kept so the lamp isn't left dark.
std::vector<bool> hiddenDesignLights(const std::vector<lamplights::LightNode>& nodes, const std::function<std::vector<std::string>()>& materials) {
    constexpr std::string_view kDesignLight = "_designmodelight";
    std::vector<bool> hidden(nodes.size(), false);
    std::optional<std::set<std::string>> worn;
    std::optional<std::size_t> first;
    bool shown = false;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const std::string name = lowered(nodes[i].name);
        const auto at = name.find(kDesignLight);
        if (at == std::string::npos) {
            continue;
        }
        if (!worn) {
            worn.emplace();
            for (const auto& material : materials()) {
                worn->insert(designOf(material));
            }
        }
        if (!first) {
            first = i;
        }
        hidden[i] = worn->count(designOf(name.substr(0, at))) == 0;
        shown = shown || !hidden[i];
    }
    if (!shown && first) {
        hidden[*first] = false;
    }
    return hidden;
}

// The colour of its own a lamp's light has, null for most lamps. `materials` gives the names of
// the materials the lamp wears and is only asked for a lamp sold in several colours.
const LampColor* lampColor(const std::string& light, const std::function<std::vector<std::string>()>& materials) {
    const std::string name = lowered(light);
    std::optional<std::vector<std::string>> worn;
    for (const auto& entry : kLampColors) {
        if (entry.light != name) {
            continue;
        }
        if (entry.wears.empty()) {
            return &entry;
        }
        if (!worn) {
            worn = materials ? materials() : std::vector<std::string>{};
        }
        for (const auto& material : *worn) {
            if (lowered(material).find(entry.wears) != std::string::npos) {
                return &entry;
            }
        }
    }
    return nullptr;
}

// Object kinds (the object definition's type) whose lights are portals: doors and windows.
constexpr int kDoorKind = 8, kWindowKind = 9;

// A model's resource tree and its light resources by name, read once per model.
struct Model {
    sg::ResourceNode tree;
    std::map<std::string, sg::LightResource> lights;
};

const Model* modelOf(Assets& assets, std::map<std::string, std::optional<Model>>& cache, const std::string& name) {
    const auto found = cache.find(name);
    if (found != cache.end()) {
        return found->second ? &*found->second : nullptr;
    }
    auto& slot = cache[name];
    const auto cres = assets.byName(0xE519C933, name + "_cres");
    if (!cres) {
        return nullptr;
    }
    Model m;
    try {
        m.tree = sg::parseResourceNode(*cres);
    } catch (const std::exception&) {
        return nullptr;
    }
    m.lights = lightResources(assets, m.tree);
    slot = std::move(m);
    return &*slot;
}

using Edges = std::set<std::tuple<int, int, int, int, int>>;

} // namespace

struct Objects {
    struct Lit {
        std::uint32_t id = 0;
        std::uint32_t guid = 0;  // its type's
        int kind = -1;   // the object definition's type
        int level = 0;   // the object's level, 1 at the ground
        int facing = 0;
        float x = 0, y = 0;  // the tile point it was saved at
        std::vector<lamplights::LightNode> nodes;
        const Model* model = nullptr;  // one of `models`
    };
    std::map<std::string, std::optional<Model>> models;
    std::vector<Lit> lit;
    Edges edges;  // wall edges by level, both ways round, for the portals
};

std::shared_ptr<const Objects> read(Assets& assets, const content::Lot& lot, const std::filesystem::path& lotPackage) {
    auto out = std::make_shared<Objects>();
    if (!lot.grids.contains(content::kFloorGridInstance)) {
        return out;
    }
    const Heights heights(lot);
    for (const auto& w : wallruns::wallsOf(lot, nullptr)) {
        const int dx = (w.x1 > w.x0) - (w.x1 < w.x0), dy = (w.y1 > w.y0) - (w.y1 < w.y0);
        const int n = std::max(std::abs(w.x1 - w.x0), std::abs(w.y1 - w.y0));
        for (int i = 0; i < n; ++i) {
            const int ax = w.x0 + i * dx, ay = w.y0 + i * dy;
            out->edges.insert({w.level, ax, ay, ax + dx, ay + dy});
            out->edges.insert({w.level, ax + dx, ay + dy, ax, ay});
        }
    }
    dbpf::Package package{lotPackage};
    std::map<std::uint32_t, const dbpf::IndexEntry*> records;
    for (const auto& e : package.entries()) {
        if (e.key.type == types::kSceneObject) records[e.key.instance] = &e;
    }
    for (const auto& object : lot.objects) {
        const auto rec = records.find(object.id);
        if (rec == records.end() || isExtraTile(assets, object)) {
            continue;
        }
        sg::SceneObject so;
        try {
            so = sg::parseSceneObject(package.read(*rec->second));
        } catch (const std::exception&) {
            continue;
        }
        const Model* model = so.model.empty() ? nullptr : modelOf(assets, out->models, so.model);
        if (!model) {
            continue;
        }
        const auto& h = object.state.header;
        const float x = h.location[1], y = h.location[0];
        if (!(x >= 0 && y >= 0 && x <= 256 && y <= 256)) {
            continue;
        }
        const auto [floorX, floorY] = floorPoint(x, y, object.state.data[1], object.state.data[0x0D]);
        const float z = savedHeight(lot, object).value_or(heights.blended(content::gridLevel(lot, h.value1), floorX, floorY) + h.value3);
        const auto saved = lot.savedJoints.find(object.id);
        auto nodes = lamplights::lightNodes(model->tree, {{x, y, z}, lamplights::facingRotation(object.state.data[1])},
                                            saved != lot.savedJoints.end() ? std::span<const cobject::SavedJoint>(saved->second)
                                                                           : std::span<const cobject::SavedJoint>{});
        if (nodes.empty()) {
            continue;
        }
        const auto* objd = object.type ? assets.objectDefinition(object.type->guid) : nullptr;
        out->lit.push_back({object.id, object.type ? object.type->guid : 0u, objd ? objd->field(objd::field::kType) : -1, h.value1, object.state.data[1], x, y, std::move(nodes), model});
    }
    return out;
}

bool hasLights(Assets& assets, const std::string& model) {
    std::map<std::string, std::optional<Model>> cache;
    const Model* found = model.empty() ? nullptr : modelOf(assets, cache, model);
    return found && !lamplights::lightNodes(found->tree, {}).empty();
}

Found gather(Assets& assets, const content::Lot& lot, const std::filesystem::path& lotPackage, const content::Lighting::State& state,
             const Queries& queries) {
    return gather(assets, lot, *read(assets, lot, lotPackage), state, queries);
}

Found gather(Assets& assets, const content::Lot& lot, const Objects& objects, const content::Lighting::State& state, const Queries& queries) {
    Found out;
    const auto floors = lot.grids.find(content::kFloorGridInstance);
    if (floors == lot.grids.end()) {
        return out;
    }
    const auto& lighting = queries.lighting != nullptr ? *queries.lighting : assets.lighting();
    const Heights heights(lot);
    const int width = static_cast<int>(floors->second.width), height = static_cast<int>(floors->second.height);
    const int levels = static_cast<int>(floors->second.levels);
    auto roomAt = [&](float x, float y, int level) { return queries.roomAt ? queries.roomAt(level, x, y) : std::int16_t{0}; };

    lamplights::LotQueries lamps;
    lamps.lowestLevel = 0;
    lamps.highestLevel = levels - 1;
    lamps.floorHeight = [&](int level, float x, float y) { return heights.corner(level, std::nearbyint(x - 0.5f), std::nearbyint(y - 0.5f)); };
    lamps.tileOnLot = [&](int x, int y, int level) { return x >= 0 && y >= 0 && level >= 0 && x < width && y < height && level < levels; };
    lamps.roomAt = roomAt;

    const auto& edges = objects.edges;
    auto ints = [](const portalrecords::Edge& e) {
        return std::array<int, 4>{static_cast<int>(std::lround(e.x0)), static_cast<int>(std::lround(e.y0)), static_cast<int>(std::lround(e.x1)),
                                  static_cast<int>(std::lround(e.y1))};
    };
    portalrecords::LotQueries portals;
    portals.lamps = lamps;
    portals.inLot = [&](float x, float y) { return x >= 0 && y >= 0 && x < static_cast<float>(width) && y < static_cast<float>(height); };
    portals.wallAt = [&](const portalrecords::Edge& e) {
        const auto i = ints(e);
        return edges.count({e.level, i[0], i[1], i[2], i[3]}) != 0;
    };
    portals.roomInFront = [&](const portalrecords::Edge& e) {
        const auto i = ints(e);
        return wallruns::roomInFront(wallruns::keyOf(e.level, i[0], i[1], i[2], i[3]),
                                     [&](int level, float x, float y) { return roomAt(x, y, level); });
    };
    portals.roomLit = queries.roomLit;
    const float spillOffset = lighting.number("spillPlaneOffset", 0.3f);
    const auto inside = state.modifiers.find("insideObjects"), outside = state.modifiers.find("outsideObjects");
    const content::Lighting::Modifier none{};

    std::map<std::string, std::optional<Model>> liveModels;
    std::vector<Objects::Lit> moved;
    std::set<std::uint32_t> replaced;
    if (queries.live) {
        for (const LiveObject& o : *queries.live) {
            const auto saved = std::find_if(objects.lit.begin(), objects.lit.end(), [&](const Objects::Lit& l) { return l.id == o.id; });
            if (saved != objects.lit.end()) {
                if (saved->guid == o.guid && saved->level == o.level && saved->facing == o.facing && std::abs(saved->x - o.x) < 0.01f &&
                    std::abs(saved->y - o.y) < 0.01f) {
                    continue;
                }
                replaced.insert(o.id);
            }
            const Model* model = o.model.empty() ? nullptr : modelOf(assets, liveModels, o.model);
            if (!model) {
                continue;
            }
            auto nodes = lamplights::lightNodes(model->tree, {o.position, lamplights::facingRotation(o.facing)});
            if (!nodes.empty()) {
                moved.push_back({o.id, o.guid, o.kind, o.level, o.facing, o.x, o.y, std::move(nodes), model});
            }
        }
    }
    std::vector<const Objects::Lit*> all;
    all.reserve(objects.lit.size() + moved.size());
    for (const auto& lit : objects.lit) {
        if (!replaced.contains(lit.id)) {
            all.push_back(&lit);
        }
    }
    for (const auto& lit : moved) {
        all.push_back(&lit);
    }

    for (const Objects::Lit* each : all) {
        const Objects::Lit& lit = *each;
        const int kind = lit.kind;
        const auto& nodes = lit.nodes;
        const Model* model = lit.model;

        if (kind != kDoorKind && kind != kWindowKind) {
            const float strength = queries.strength ? queries.strength(lit.id, lit.guid) : 1.0f;
            const auto hidden = queries.materials ? hiddenDesignLights(nodes, [&] { return queries.materials(lit.id); }) : std::vector<bool>(nodes.size(), false);
            for (std::size_t n = 0; n < nodes.size(); ++n) {
                const auto& node = nodes[n];
                if (hidden[n]) {
                    continue;
                }
                const auto& p = node.place.position;
                const auto room = roomAt(p[0], p[1], lamplights::levelAt(lamps, p[0], p[1], p[2]));
                if (queries.roomLit && !queries.roomLit(room)) {
                    continue;
                }
                const auto& mod = room != 0 ? (inside != state.modifiers.end() ? inside->second : none)
                                            : (outside != state.modifiers.end() ? outside->second : none);
                content::Lighting::LightAttributes colored;
                const auto* attrs = lighting.light(node.name);
                if (queries.beams && queries.materials) {
                    if (const auto* own = lampColor(node.name, [&] { return queries.materials(lit.id); })) {
                        colored = attrs ? *attrs : content::Lighting::LightAttributes{};
                        colored.color = own->color;
                        colored.diffusionColor = own->diffusion;
                        attrs = &colored;
                    }
                }
                const auto settings = lamplights::scaled(lamplights::settingsFor(attrs), mod, strength);
                std::optional<std::size_t> source;
                if (const auto s = lamplights::sourceFor(settings, node.place, lamps)) {
                    source = out.lamps.size();
                    out.lamps.push_back(*s);
                }
                // Its light on things: the light files' settings over the light resource's, times the
                // state's practical strength and falloff for lamps indoors or outdoors.
                const auto res = model->lights.find(lowered(node.name));
                if (res == model->lights.end() && !attrs) {
                    continue;
                }
                const auto* own = res != model->lights.end() ? &res->second : nullptr;
                const float intensity = attrs && attrs->intensity ? *attrs->intensity : own ? own->intensity : 0.0f;
                const auto color = attrs && attrs->color ? *attrs->color : own ? own->color : std::array<float, 3>{1, 1, 1};
                objectlights::LampLight light;
                light.room = room;
                light.object = lit.id;
                light.node = static_cast<std::uint32_t>(n);
                light.position = p;
                const float floorUnder = lamps.floorHeight ? lamps.floorHeight(lamplights::levelAt(lamps, p[0], p[1], p[2]), p[0], p[1]) : 0.0f;
                if (std::isfinite(floorUnder)) {
                    light.above = std::max(p[2] - floorUnder, 0.0f);
                }
                const float scale = intensity * mod.practicalStrength * strength;
                light.color = {color[0] * scale, color[1] * scale, color[2] * scale};
                if (source) {
                    const auto& spread = out.lamps[*source];
                    for (std::size_t c = 0; c < 3; ++c) {
                        light.floorColor[c] = spread.color[c] * spread.floorIntensity;
                    }
                    light.floorFalloff = spread.falloff;
                    light.floorReach = (std::fabs(spread.x1 - spread.x0) + std::fabs(spread.y1 - spread.y0)) / 4;
                }
                light.falloff = (attrs && attrs->falloffRate ? *attrs->falloffRate : own ? own->falloffRate : 1.0f) * mod.practicalFalloff;
                if (own && own->kind == "cSpotLight") {
                    constexpr float kRadians = 3.14159265358979f / 180;
                    light.spot = true;
                    light.axis = lamplights::turned(node.place.rotation, {0.0f, 0.0f, 1.0f});
                    light.coneAngle = attrs && attrs->coneAngle ? *attrs->coneAngle * kRadians : own->coneAngle;
                    light.conePenumbra = attrs && attrs->conePenumbra ? *attrs->conePenumbra * kRadians : own->conePenumbra;
                    // With lights following their type a beam with a hard edge fades over half its
                    // angle more, as whole plants and wall texels would else pop in and out of it.
                    if (queries.beams) {
                        constexpr float kWidest = 3.0f;  // radians, under a half turn
                        light.conePenumbra = std::clamp(std::max(light.conePenumbra, light.coneAngle * 0.5f), 0.0f,
                                                        std::max(kWidest - light.coneAngle, 0.0f));
                    }
                    // In the original some beams light only things, such as the second one of a garden
                    // light, which leaves a window bright on a dark wall. With lights by type the wall
                    // around it takes the beam as well.
                    const bool wallOnly = queries.beams && !source;
                    if (wallOnly) {
                        source = out.lamps.size();
                        LightSource& wall = out.lamps.emplace_back();
                        wall.color = light.color;
                        wall.level = lamplights::levelAt(lamps, p[0], p[1], p[2]);
                        wall.room = room;
                        wall.x0 = wall.x1 = p[0];
                        wall.y0 = wall.y1 = p[1];
                        wall.falloff = light.falloff;
                        wall.floorIntensity = 0;
                    }
                    // Things take the beam as strongly as the floor does, up to two and a half times,
                    // so Sims under a ceiling spot aren't left dim beside the lit floor.
                    if (queries.beams && !wallOnly && std::isfinite(light.falloff)) {
                        const float above = std::clamp(std::isfinite(floorUnder) ? p[2] - floorUnder : 0.0f, 0.0f, 4.5f);
                        const float gain = std::min(1 + std::max(light.falloff, 0.0f) * above * above, 2.5f);
                        for (auto& c : light.color) {
                            c *= gain;
                        }
                    }
                    // The floor and walls take the same beam.
                    if (source && queries.beams) {
                        auto& lamp = out.lamps[*source];
                        const float floor = lamps.floorHeight ? lamps.floorHeight(lamp.level, p[0], p[1]) : 0.0f;
                        lamp.beam.position = {p[0], p[1], std::isfinite(floor) ? p[2] - floor : p[2]};
                        lamp.beam.direction = {-light.axis[0], -light.axis[1], -light.axis[2]};
                        const float length = std::sqrt(light.axis[0] * light.axis[0] + light.axis[1] * light.axis[1] + light.axis[2] * light.axis[2]);
                        if (length > 0) {
                            for (auto& c : lamp.beam.direction) {
                                c /= length;
                            }
                        }
                        lamp.beam.coneInner = std::cos(light.coneAngle / 2);
                        lamp.beam.coneOuter = std::cos((light.coneAngle + light.conePenumbra) / 2);
                        lamp.beam.falloff = light.falloff;
                        // At most a storey and a half above the floor, against odd places.
                        const float above = std::clamp(lamp.beam.position[2], 0.0f, 4.5f);
                        lamp.beam.gain = !wallOnly && std::isfinite(light.falloff) ? 1 + std::max(light.falloff, 0.0f) * above * above : 1.0f;
                        lamp.spot = length > 0;
                        // A lamp that shines up also lights the floor, in a cone that starts at the lamp and opens
                        // the way it points, or all around under one that points straight up.
                        if (lamp.spot && !wallOnly && lamp.beam.direction[2] > 0) {
                            LightSource ground = lamp;
                            ground.wallIntensity = 0;
                            const float x = lamp.beam.direction[0], y = lamp.beam.direction[1], across = std::sqrt(x * x + y * y);
                            const float ahead = std::min(2 * across, 1.0f), turn = 0.8f * ahead;
                            const float side = across > 0 ? std::sin(turn) / across : 0.0f;
                            ground.beam.direction = {x * side, y * side, -std::cos(turn)};
                            ground.beam.coneInner = std::cos(0.4f);
                            ground.beam.coneOuter = std::cos(1.1f - 0.3f * ahead);
                            ground.beam.position[2] = std::max(lamp.beam.position[2], 1.2f - 0.6f * ahead);
                            const float up = std::min(ground.beam.position[2], 4.5f);
                            ground.beam.gain = std::isfinite(light.falloff) ? 1 + std::max(light.falloff, 0.0f) * up * up : 1.0f;
                            out.lamps.push_back(ground);
                        }
                    }
                }
                out.lampLights.push_back(light);
            }
            continue;
        }

        portalrecords::PortalObject po;
        po.doorOrArch = kind == kDoorKind;
        for (const auto& node : nodes) {
            portalrecords::PortalLight pl;
            pl.place = node.place;
            const auto* attrs = lighting.light(node.name);
            pl.settings = lamplights::settingsFor(attrs);
            const auto res = model->lights.find(lowered(node.name));
            pl.hasLight = res != model->lights.end();
            if (pl.hasLight) {
                pl.intensity = attrs && attrs->intensity ? *attrs->intensity : res->second.intensity;
                pl.color = attrs && attrs->color ? *attrs->color : res->second.color;
                pl.falloffRate = attrs && attrs->falloffRate ? *attrs->falloffRate : res->second.falloffRate;
                // The light files give the cone in degrees, the light resource in radians.
                constexpr float kRadians = 3.14159265358979f / 180;
                pl.spot = res->second.kind == "cSpotLight";
                pl.coneAngle = attrs && attrs->coneAngle ? *attrs->coneAngle * kRadians : res->second.coneAngle;
                pl.conePenumbra = attrs && attrs->conePenumbra ? *attrs->conePenumbra * kRadians : res->second.conePenumbra;
            }
            po.lights.push_back(pl);
        }
        // The wall edge nearest the first light, on the object's level.
        const int level = lit.level - 1;
        const auto& p0 = nodes[0].place.position;
        float best = 1e9f;
        for (const auto& [l, ax, ay, bx, by] : edges) {
            if (l != level) continue;
            const float d = std::hypot((ax + bx) * 0.5f - p0[0], (ay + by) * 0.5f - p0[1]);
            if (d < best) {
                best = d;
                po.edge = {static_cast<float>(ax), static_cast<float>(ay), level, static_cast<float>(bx), static_cast<float>(by)};
            }
        }
        if (best > 1.0f) {
            continue;
        }
        for (auto& b : portalrecords::build(po, portals, spillOffset)) out.portals.push_back(std::move(b));
    }
    return out;
}

} // namespace ts2::scene::lotlightobjects

namespace ts2::scene {

std::map<std::string, scenegraph::LightResource> lightResources(Assets& assets, const scenegraph::ResourceNode& model) {
    std::map<std::string, scenegraph::LightResource> out;
    for (const auto& l : model.container.links) {
        if ((l.type & 0xFFFFFF00u) != 0xC9C81B00u) {
            continue;  // not a light resource
        }
        if (const auto data = assets.byKey(l)) {
            try {
                auto r = scenegraph::parseLight(*data);
                // What an object's directional or ambient light does on the lot is not known yet.
                if (r.kind == "cPointLight" || r.kind == "cSpotLight") {
                    out[lower(r.name)] = r;
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("lights: a light resource that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

} // namespace ts2::scene
