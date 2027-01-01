#include "scene/builder.hpp"

#include "diag/log.hpp"
#include "scene/composite_blocks.hpp"
#include "scene/parallel.hpp"
#include "scene/model_detail.hpp"
#include "scene/sim_subdivide.hpp"
#include "scene/texture_blend.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>

namespace sg = ts2::scenegraph;

namespace ts2::scene {

namespace {
constexpr std::uint32_t kCres = 0xE519C933;
constexpr std::uint32_t kShpe = 0xFC6EB1F7;
constexpr std::uint32_t kGmnd = 0x7BA3838C;
constexpr std::uint32_t kGmdc = 0xAC4F8687;
constexpr std::uint32_t kTxmt = 0x49596978;

std::vector<float> parseFloats(const std::string& text) {
    std::vector<float> out;
    std::stringstream ss(text);
    std::string part;
    while (std::getline(ss, part, ',')) {
        try {
            out.push_back(std::stof(part));
        } catch (const std::exception&) {
            out.push_back(1.0f);
        }
    }
    return out;
}

std::string property(const sg::Material& m, const char* key) {
    const auto it = m.properties.find(key);
    return it != m.properties.end() ? it->second : std::string();
}

// A whole-number property, 0 when missing or not a number, kept within +-1000 (the game's layers
// are in -32..32 steps of 18 with small additions).
int intProperty(const sg::Material& m, const char* key) {
    const std::string text = property(m, key);
    int v = 0;
    const bool read = std::from_chars(text.data(), text.data() + text.size(), v).ec == std::errc{};
    return read ? std::clamp(v, -1000, 1000) : 0;
}

std::array<float, 3> diffuse(const sg::Material& m) {
    auto c = parseFloats(property(m, "stdMatDiffCoef"));
    c.resize(3, 1.0f);
    return {c[0], c[1], c[2]};
}
// The game's older material types are its standard material with some settings fixed, as its script
// of deprecated material definitions sets them: whether the base texture is used, blending or alpha
// test with the diffuse's alpha as the alpha multiplier, no lighting, the normal map (on only for
// the Bump types), and the diffuse times the material's deprecatedStdMatInvDiffuseCoeffMultiplier.
// Returns whether `m` was one of those types.
bool asStandardMaterial(sg::Material& m) {
    struct Old {
        const char* type;
        bool blend, test, unlit, additive, bump;
    };
    static constexpr Old kOld[] = {
        {"Phong", false, false, false, false, false},
        {"PhongAlpha", true, false, false, false, false},
        {"DiffuseAlphaMaterial", true, false, false, false, false},
        {"PhongTexture", false, false, false, false, false},
        {"PhongTextureMask", false, true, false, false, false},
        {"PhongTextureAlpha", true, false, false, false, false},
        {"PhongTextureSpec", false, false, false, false, false},
        {"PhongTextureSpecMask", false, true, false, false, false},
        {"UnlitTexture", false, false, true, false, false},
        {"UnlitTextureAlpha", true, false, true, false, false},
        {"AdditiveTextureBlend", false, false, true, true, false},
        {"AdditiveTextureAlphaBlend", false, false, true, true, false},
        {"PhongTextureBump", false, false, false, false, true},
        {"PhongTextureMaskBump", false, true, false, false, true},
        {"PhongTextureCubeMapReflection", false, false, false, false, false},
        {"PhongAlphaCubeMapReflection", true, false, false, false, false},
    };
    const auto old = std::find_if(std::begin(kOld), std::end(kOld), [&](const Old& o) { return m.type == o.type; });
    if (old == std::end(kOld)) {
        return false;
    }
    auto& p = m.properties;
    auto diff = parseFloats(property(m, "stdMatDiffCoef"));
    diff.resize(4, 1.0f);
    const auto multiplier = parseFloats(property(m, "deprecatedStdMatInvDiffuseCoeffMultiplier"));
    const float scale = multiplier.empty() ? 1.0f : multiplier[0];
    p["stdMatBaseTextureEnabled"] = sg::drawsBaseTexture(m.type, {}) ? "true" : "false";
    p["stdMatNormalMapTextureEnabled"] = old->bump ? "true" : "false";
    if (old->additive) {
        p["stdMatAlphaBlendMode"] = "additive";
        if (m.type == "AdditiveTextureAlphaBlend") {
            p["stdMatBaseTextureAlphaReplicate"] = "true";
        }
        const auto strength = parseFloats(property(m, "blendStrength"));
        p["stdMatAlphaMultiplier"] = std::to_string(strength.empty() ? 1.0f : strength[0]);
    } else if (old->blend || old->test) {
        p["stdMatAlphaMultiplier"] = std::to_string(diff[3]);
    }
    if (old->blend) {
        p["stdMatAlphaBlendMode"] = "blend";
    }
    if (old->test) {
        p["stdMatAlphaTestEnabled"] = "true";
        const std::string ref = property(m, "alphaRefValue");
        p["stdMatAlphaRefValue"] = ref.empty() ? "0" : ref;
    }
    if (old->unlit) {
        p["stdMatLightingEnabled"] = "0";
    }
    p["stdMatDiffCoef"] = std::to_string(diff[0] * scale) + "," + std::to_string(diff[1] * scale) + "," + std::to_string(diff[2] * scale) + "," +
                          std::to_string(diff[3]);
    return true;
}

// The vertices' colors (rgb into `colors`, alpha into `alphas`), when the link has one per vertex.
void vertexColors(const sg::Mesh& mesh, const sg::ElementLink& link, std::size_t vertices, Primitive& p) {
    const sg::Element* e = mesh.find(link, sg::kColors);
    if (e == nullptr || e->blockFormat != 4 || e->data.size() < vertices * 4) {
        return;
    }
    p.colors.resize(vertices * 3);
    p.alphas.resize(vertices);
    for (std::size_t i = 0; i < vertices; ++i) {
        const std::uint8_t* c = &e->data[i * 4];
        p.colors[i * 3] = static_cast<float>(c[2]) / 255;
        p.colors[i * 3 + 1] = static_cast<float>(c[1]) / 255;
        p.colors[i * 3 + 2] = static_cast<float>(c[0]) / 255;
        p.alphas[i] = static_cast<float>(c[3]) / 255;
    }
}
} // namespace

std::optional<EnvCubeSettings> envCubeSettings(const sg::Material& m) {
    const std::string mode = property(m, "stdMatEnvCubeMode");
    EnvCubeSettings out;
    out.texture = property(m, "stdMatEnvCubeTextureName");
    if (mode.empty() || mode == "none" || out.texture.empty()) {
        return std::nullopt;
    }
    auto coef = parseFloats(property(m, "stdMatEnvCubeCoef"));
    coef.resize(3, 0.0f);
    if (!std::all_of(coef.begin(), coef.begin() + 3, [](float c) { return std::isfinite(c); }) ||
        coef[0] + coef[1] + coef[2] < 0.003f) {
        return std::nullopt;
    }
    out.coef = {coef[0], coef[1], coef[2]};
    const std::string locked = property(m, "stdMatEnvCubeLockedToCamera");
    out.lockedToCamera = locked == "true" || intProperty(m, "stdMatEnvCubeLockedToCamera") != 0;
    return out;
}

std::optional<SpecularSettings> specularSettings(const sg::Material& m) {
    const auto power = parseFloats(property(m, "stdMatSpecPower"));
    auto coef = parseFloats(property(m, "stdMatSpecCoef"));
    coef.resize(3, 0.0f);
    if (power.empty() || !std::isfinite(power[0]) || power[0] <= 1 ||
        !std::all_of(coef.begin(), coef.begin() + 3, [](float c) { return std::isfinite(c); }) ||
        coef[0] + coef[1] + coef[2] <= 0.3f) {
        return std::nullopt;
    }
    return SpecularSettings{{coef[0], coef[1], coef[2]}, power[0] * 0.4f};
}

bool isWallShadowGroup(const std::string& group) {
    return objectshadow::wallShadowOf(group) != 0;
}

void addVertex(Primitive& p, const std::array<float, 3>& position, const std::array<float, 3>& normal,
               const std::array<float, 2>& uv) {
    p.indices.push_back(static_cast<std::uint32_t>(p.positions.size() / 3));
    p.positions.insert(p.positions.end(), position.begin(), position.end());
    p.normals.insert(p.normals.end(), normal.begin(), normal.end());
    p.uvs.insert(p.uvs.end(), uv.begin(), uv.end());
}

void addQuad(Primitive& p, const std::array<std::array<float, 3>, 4>& c, const std::array<float, 3>& facing,
             const std::array<std::array<float, 2>, 4>& uv) {
    // The quad's normal from all its corners (Newell), so that a quad with two corners in one place
    // (a triangle) is still wound the right way.
    float nx = 0, ny = 0, nz = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto& a = c[i];
        const auto& b = c[(i + 1) % 4];
        nx += (a[1] - b[1]) * (a[2] + b[2]);
        ny += (a[2] - b[2]) * (a[0] + b[0]);
        nz += (a[0] - b[0]) * (a[1] + b[1]);
    }
    const bool flip = nx * facing[0] + ny * facing[1] + nz * facing[2] < 0;
    const int order[2][6] = {{0, 1, 2, 0, 2, 3}, {0, 2, 1, 0, 3, 2}};
    for (const int i : order[flip ? 1 : 0]) {
        addVertex(p, c[static_cast<std::size_t>(i)], facing, uv[static_cast<std::size_t>(i)]);
    }
}

namespace {

// Keeps apart models of one name at different keys, as mods often clone a model without renaming it.
std::string modelKeyText(const sg::Link* at) {
    return at == nullptr ? std::string() : "|at=" + std::to_string(at->group) + ":" + std::to_string(at->instance) + ":" + std::to_string(at->instanceHigh);
}

} // namespace

int SceneBuilder::model(const std::string& name, const std::vector<sg::MaterialOverride>& overrides, const MeshEdit* edit,
                        const sg::Link* at, bool hair) {
    std::string key = lower(name) + modelKeyText(at) + (hair ? "|hair" : "");
    if (edit != nullptr) {
        key += "|" + edit->key;
    }
    for (const auto& o : overrides) {
        key += "|" + lower(o.group) + "=" + lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    return models_[key] = buildModel(name, overrides, nullptr, false, nullptr, {}, edit, at, hair);
}

void SceneBuilder::setSeason(const SeasonLook& season) {
    if (season != season_) {
        season_ = season;
        seasonModels_.clear();
        seasonMaterials_.clear();
        snowModels_.clear();
    }
}

// The caches' key of a name, which sheltered objects have their own of.
static std::string seasonKey(const std::string& name, bool sheltered) { return (sheltered ? "|" : "") + lower(name); }

std::string SceneBuilder::seasonModel(const std::string& name, bool sheltered) {
    auto [known, added] = seasonModels_.try_emplace(seasonKey(name, sheltered));
    if (added) {
        known->second = seasonModelName(name, sheltered ? underRoof(season_) : season_, [&](const std::string& n) { return assets_.byName(kCres, n + "_cres").has_value(); });
    }
    return known->second;
}

void SceneBuilder::markSeasonal(Instance& instance, const std::vector<sg::MaterialOverride>& colours, bool sheltered) {
    auto [known, added] = hasSeasons_.try_emplace(lower(withoutSeason(instance.name)));
    if (added) {
        constexpr int kWinter = 3;
        const auto exists = [&](const std::string& n) { return assets_.byName(kCres, n + "_cres").has_value(); };
        for (const SeasonLook& look : {SeasonLook{0}, SeasonLook{1}, SeasonLook{2}, SeasonLook{kWinter}, SeasonLook{kWinter, true, 1}, SeasonLook{kWinter, true, 2}}) {
            known->second = known->second || lower(seasonModelName(known->first, look, exists)) != known->first;
        }
    }
    if (known->second) {
        instance.seasonal = std::make_shared<const SeasonalModel>(SeasonalModel{colours, sheltered});
        instance.seasonWorn = seasonNumber(season_);
    }
}

std::string SceneBuilder::seasonMaterial(const std::string& name, bool sheltered) {
    auto [known, added] = seasonMaterials_.try_emplace(seasonKey(name, sheltered));
    if (added) {
        known->second = seasonMaterialName(name, sheltered ? underRoof(season_) : season_, [&](const std::string& n) { return assets_.byName(kTxmt, n + "_txmt").has_value(); });
    }
    return known->second;
}

std::vector<sg::MaterialOverride> SceneBuilder::seasonMaterials(std::vector<sg::MaterialOverride> overrides, bool sheltered) {
    for (auto& o : overrides) {
        o.material = seasonMaterial(o.material, sheltered);
    }
    return overrides;
}

// BUGFIX: the game piles this snow on a cactus under a roof too, whose other snowy looks it leaves out there.
std::string SceneBuilder::snowModel(const std::string& name, bool sheltered) {
    if (sheltered) {
        return {};
    }
    auto [known, added] = snowModels_.try_emplace(lower(name));
    if (added) {
        known->second = seasonExtraName(name, season_, [&](const std::string& n) { return assets_.byName(kCres, n + "_cres").has_value(); });
    }
    return known->second;
}

int SceneBuilder::withSnowModel(const std::string& name, int mesh, bool sheltered) {
    const std::string over = snowModel(name, sheltered);
    if (mesh < 0 || over.empty()) {
        return mesh;
    }
    if (const auto it = snowed_.find(mesh); it != snowed_.end()) {
        return it->second;
    }
    const int snow = model(over, {});
    if (snow < 0) {
        return mesh;
    }
    Mesh both = scene_.meshes[static_cast<std::size_t>(mesh)];
    const auto& layer = scene_.meshes[static_cast<std::size_t>(snow)].primitives;
    both.primitives.insert(both.primitives.end(), layer.begin(), layer.end());
    scene_.meshes.push_back(std::move(both));
    return snowed_[mesh] = static_cast<int>(scene_.meshes.size() - 1);
}

// The game draws a fence's groups named "togglewalls" with their "wallsdown" material, which is Null,
// in place of "wallsup" when the walls are down.
SceneBuilder::FenceParts SceneBuilder::fenceParts(int mesh) {
    if (mesh < 0) {
        return {};
    }
    const auto [known, added] = fenceParts_.try_emplace(mesh);
    if (!added) {
        return known->second;
    }
    const Mesh& whole = scene_.meshes[static_cast<std::size_t>(mesh)];
    const auto toggled = [](const Primitive& p) { return p.group.find("togglewalls") != std::string::npos; };
    const auto count = static_cast<std::size_t>(std::ranges::count_if(whole.primitives, toggled));
    if (count == 0) {
        known->second.always = mesh;
    } else if (count == whole.primitives.size()) {
        known->second.wallsShown = mesh;
    } else {
        Mesh always = whole, wallsShown = whole;
        std::erase_if(always.primitives, toggled);
        std::erase_if(wallsShown.primitives, [&](const Primitive& p) { return !toggled(p); });
        known->second = {static_cast<int>(scene_.meshes.size()), static_cast<int>(scene_.meshes.size() + 1)};
        scene_.meshes.push_back(std::move(always));
        scene_.meshes.push_back(std::move(wallsShown));
    }
    return known->second;
}

int SceneBuilder::posedModel(const std::string& name, const std::vector<sg::MaterialOverride>& overrides, const Pose& pose,
                             const std::string& poseName) {
    std::string key = lower(name) + "|pose=" + poseName;
    for (const auto& o : overrides) {
        key += "|" + lower(o.group) + "=" + lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    return models_[key] = buildModel(name, overrides, &pose);
}

int SceneBuilder::savedPoseModel(const std::string& name, const std::vector<sg::MaterialOverride>& overrides,
                                 std::span<const cobject::SavedJoint> joints, std::string& boneKey) {
    boneKey = name;
    if (joints.empty()) {
        return model(name, overrides);
    }
    auto [known, added] = restJoints_.try_emplace(lower(name));
    if (added) {
        if (const auto cres = assets_.byName(kCres, name + "_cres")) {
            try {
                for (const auto& n : sg::parseResourceNode(*cres).nodes) {
                    if (n.kind == sg::SceneNode::Kind::Transform || n.kind == sg::SceneNode::Kind::ShapeRef) {
                        known->second.try_emplace(lower(n.name), RestJoint{n.translation, n.rotation});
                    }
                }
            } catch (const std::exception&) {
                // model() reports the broken model.
            }
        }
    }
    // Only joints that moved count, so that objects saved at rest share the model's own mesh.
    constexpr float kSame = 1e-4f;
    auto near = [&](float a, float b) { return std::fabs(a - b) <= kSame; };
    Pose places;
    for (const auto& j : joints) {
        const std::string low = lower(j.name);
        const auto rest = known->second.find(low);
        if (rest == known->second.end() || !std::ranges::all_of(j.translation, [](float v) { return std::isfinite(v); }) ||
            !std::ranges::all_of(j.rotation, [](float v) { return std::isfinite(v); })) {
            continue;
        }
        bool same = true;
        for (std::size_t i = 0; i < 3; ++i) {
            same = same && near(j.translation[i], rest->second.translation[i]);
        }
        // q and -q are the same turn.
        bool sameTurn = true, oppositeTurn = true;
        for (std::size_t i = 0; i < 4; ++i) {
            sameTurn = sameTurn && near(j.rotation[i], rest->second.rotation[i]);
            oppositeTurn = oppositeTurn && near(j.rotation[i], -rest->second.rotation[i]);
        }
        if (!same || !(sameTurn || oppositeTurn)) {
            places.insert_or_assign(low, Transform::of(j.translation, j.rotation));
        }
    }
    if (places.empty()) {
        return model(name, overrides);
    }
    std::string key = lower(name) + "|joints";
    for (const auto& [joint, place] : places) {
        key += "|" + joint;
        for (const float v : place.m) {
            char text[32];
            const auto end = std::to_chars(text, text + sizeof text, v).ptr;
            key += ",";
            key.append(text, end);
        }
    }
    boneKey = key;
    for (const auto& o : overrides) {
        key += "|" + lower(o.group) + "=" + lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    return models_[key] = buildModel(name, overrides, nullptr, false, &places, boneKey);
}

namespace {

// Not in the original game: the Smoother Sims option smooths Sims' opaque surfaces, once as the
// mesh is made, since Sims wearing the same part share it. Hair and see-through parts keep theirs.
void smoothSimSurfaces(Mesh& mesh, const std::vector<Material>& materials, bool edited) {
    if (!smoothSims()) {
        return;
    }
    std::vector<Primitive*> smoothed;
    for (auto& p : mesh.primitives) {
        const Material* m = p.material >= 0 && static_cast<std::size_t>(p.material) < materials.size() ? &materials[static_cast<std::size_t>(p.material)] : nullptr;
        if (m && m->simLighting && m->alpha == AlphaMode::Opaque) {
            smoothed.push_back(&p);
        }
    }
    // Each part is smoothed on its own, so all are smoothed in parallel. A face built with an edit
    // keeps its unsmoothed copy for Create a Sim's slider drags.
    forEachIndex(smoothed.size(), [&](std::size_t i) {
        auto& p = *smoothed[i];
        if (edited) {
            p.beforeSmoothing = std::make_shared<const Primitive>(p);
        }
        smoothSubdivide(p);
    });
}

} // namespace

int SceneBuilder::skinnedModel(const std::string& name, const std::vector<sg::MaterialOverride>& overrides, const MeshEdit* edit,
                               const sg::Link* at, bool hair) {
    std::string key = lower(name) + modelKeyText(at) + (hair ? "|hair" : "") + "|skinned";
    if (edit != nullptr) {
        key += "|" + edit->key;
    }
    for (const auto& o : overrides) {
        key += "|" + lower(o.group) + "=" + lower(o.material);
    }
    if (const auto it = models_.find(key); it != models_.end()) {
        return it->second;
    }
    const int mesh = models_[key] = buildModel(name, overrides, nullptr, true, nullptr, {}, edit, at, hair);
    if (!hair && mesh >= 0) {
        smoothSimSurfaces(scene_.meshes[static_cast<std::size_t>(mesh)], scene_.materials, edit != nullptr);
    }
    return mesh;
}

const Transform* SceneBuilder::bone(const std::string& model, const std::string& node) const {
    const auto m = bones_.find(lower(model));
    if (m == bones_.end()) {
        return nullptr;
    }
    const auto b = m->second.find(lower(node));
    return b != m->second.end() ? &b->second : nullptr;
}

namespace {

// Whether a material's switch is on ("true" or "1").
bool enabled(const sg::Material& m, const char* key) {
    const std::string v = property(m, key);
    return v == "true" || v == "1";
}

// How a standard material blends or masks: "additive" adds the colour times its alpha,
// "addNoSrcAlphaScale" the colour alone, and the other modes are drawn as blending. Its alpha
// multiplier, and without a texture the material's own alpha standing in for the texture's (window
// glass is half see-through this way).
void readAlpha(const sg::Material& m, Material& out) {
    if (const std::string blend = property(m, "stdMatAlphaBlendMode"); blend == "additive") {
        out.alpha = AlphaMode::Add;
    } else if (blend == "addNoSrcAlphaScale") {
        out.alpha = AlphaMode::Sum;
    } else if (!blend.empty() && blend != "none") {
        out.alpha = AlphaMode::Blend;
    } else if (enabled(m, "stdMatAlphaTestEnabled")) {
        out.alpha = AlphaMode::Mask;
        // The game keeps alpha at least the reference out of 255. Half a step under it, so an alpha
        // that is 255 in the texture but a hair under 1 once interpolated still passes a 255
        // reference (a crib's bedding, a grill).
        if (const auto ref = parseFloats(property(m, "stdMatAlphaRefValue")); !ref.empty()) {
            out.alphaReference = (ref[0] - 0.5f) / 255.0f;
        }
    }
    if (const auto multiplier = parseFloats(property(m, "stdMatAlphaMultiplier")); !multiplier.empty()) {
        out.color[3] = multiplier[0];
    }
    out.alphaReplicate = enabled(m, "stdMatBaseTextureAlphaReplicate");
    if (out.image < 0) {
        if (const auto alpha = parseFloats(property(m, "stdMatUntexturedDiffAlpha")); !alpha.empty()) {
            out.color[3] *= alpha[0];
        }
    }
}

void readTileAnimation(const sg::Material& m, Material& out) {
    if (property(m, "stdMatTextureCoordAnimMode") != "tile" || out.image < 0) {
        return;
    }
    const auto tiles = parseFloats(property(m, "stdMatTextureCoordAnimNumTiles"));
    const auto speed = parseFloats(property(m, "stdMatTextureCoordTileAnimSpeed"));
    static constexpr float kMaxTiles = 64;
    const auto counted = [](float n) { return n >= 1 && n <= kMaxTiles; };
    if (tiles.size() < 2 || !counted(tiles[0]) || !counted(tiles[1])) {
        return;
    }
    out.tiles = static_cast<int>(tiles[0]);
    out.tileRows = static_cast<int>(tiles[1]);
    out.tileSpeed = !speed.empty() && speed[0] > 0 && std::isfinite(speed[0]) ? speed[0] : 0.0f;
}

void readTextureMotion(const sg::Material& m, Material& out) {
    if (property(m, "stdMatTextureCoordAnimMode") != "transform" || out.image < 0) {
        return;
    }
    static constexpr float kMost = 1000;  // more is a broken file
    const auto read = [&](const std::string& key, std::array<float, 2> value) {
        const auto numbers = parseFloats(property(m, ("stdMatTextureCoordTfAnim" + key).c_str()));
        for (std::size_t i = 0; i < 2 && i < numbers.size(); ++i) {
            value[i] = std::isfinite(numbers[i]) ? std::clamp(numbers[i], -kMost, kMost) : value[i];
        }
        return value;
    };
    const auto part = [&](const std::string& name) {
        TextureMotion::Part p;
        p.speed = read(name + "Speed", {0, 0})[0];
        const std::string wave = property(m, ("stdMatTextureCoordTfAnim" + name + "Waveform").c_str());
        p.wave = wave == "sawtooth" ? TextureMotion::Wave::Sawtooth : wave == "sine" ? TextureMotion::Wave::Sine : TextureMotion::Wave::Triangle;
        return p;
    };
    const auto ends = [&](TextureMotion::Part& p, const std::string& key, std::array<float, 2> usual) {
        const auto both = read(key, usual);
        p.from = {both[0], both[0]};
        p.to = {both[1], both[1]};
    };
    TextureMotion motion;
    motion.slide = part("Trans");
    motion.slide.from = read("TransStart", {0, 0});
    motion.slide.to = read("TransEnd", {0, 0});
    motion.turn = part("Rot");
    ends(motion.turn, "RotStartEnd", {0, 1});
    motion.scale = part("Scale");
    ends(motion.scale, "ScaleStartEnd", {1, 2});
    // As in the game, a texture never starts at size 0. Its end may be 0.
    if (motion.scale.from[0] == 0) {
        motion.scale.from = {0.001f, 0.001f};
    }
    motion.origin = read("Origin", motion.origin);
    if (motion.slide.speed != 0 || motion.turn.speed != 0 || motion.scale.speed != 0) {
        out.textureMotion = motion;
    }
}

// The game always blends the water of baths, sinks, hot tubs and fountains, before other blended surfaces.
void readObjectWater(const sg::Material& m, Material& out) {
    if (m.type != "WaterAnimatingTextures" && m.type != "WaterMorphAnimatingTextures") {
        return;
    }
    constexpr int kWaterLayer = 5;
    out.alpha = AlphaMode::Blend;
    out.color[3] = 1;
    out.layer = intProperty(m, "stdMatLayer") + kWaterLayer;
}

// The game's floor shader takes 0.125 to 64 tiles a repeat.
void readFloorTiles(const sg::Material& m, Material& out) {
    for (std::size_t i = 0; i < 2; ++i) {
        if (const auto tiles = parseFloats(property(m, i == 0 ? "floorMaterialScaleU" : "floorMaterialScaleV")); !tiles.empty()) {
            out.floorTiles[i] = std::isfinite(tiles[0]) ? std::clamp(tiles[0], 0.125f, 64.0f) : 1.0f;
        }
    }
}

// Without lighting the colour is the diffuse, plus the emissive colour on a texture, clamped to 1
// as the game's pixel shader clamps it. An additive material is never lit, whatever its
// stdMatLightingEnabled says. Needs readAlpha first.
void readUnlit(const sg::Material& m, const std::string& name, Material& out) {
    if (const std::string lighting = property(m, "stdMatLightingEnabled");
        lighting != "0" && lighting != "false" && out.alpha != AlphaMode::Add) {
        return;
    }
    out.unlit = true;
    const std::string anim = property(m, "stdMatTextureCoordAnimMode");
    const auto glow = parseFloats(property(m, "stdMatEmissiveCoef"));
    for (std::size_t i = 0; i < 3; ++i) {
        const float add = out.image >= 0 && i < glow.size() && std::isfinite(glow[i]) ? glow[i] : 0.0f;
        out.color[i] = std::clamp(std::isfinite(out.color[i]) ? out.color[i] + add : 1.0f, 0.0f, 1.0f);
    }
    // The standard material scales such a texture by the room's or the outdoors' light, unless
    // its texture moves, it glows or it is a lamp's: the game counts a material whose name holds
    // "lighting" (exact case) as a light material, as every lamp's is named.
    out.takesTextureLight = out.image >= 0 && (anim.empty() || anim == "none") && std::none_of(glow.begin(), glow.end(), [](float c) { return c > 0; }) &&
                            name.find("lighting") == std::string::npos;
}

// Whether a Sim's material is drawn as hair: typed so, or marked with simHairFlag, as the game marks a
// pet's fur and collar and a Sim's mesh beard.
bool isDrawnAsHair(const sg::Material& m) {
    return m.type == "SimHair" || ((m.type == "SimSkin" || m.type == "SimStandardMaterial") && property(m, "simHairFlag") == "true");
}

// Which faces show and the layer the material is drawn on. As the game's material scripts number
// it, a Sim's hair blends 3 above its opaque layer instead of 17, so it is drawn before other
// blended surfaces of the same stdMatLayer. Every blend mode counts, adding ones too.
void readLayer(const sg::Material& m, Material& out) {
    const int stdLayer = intProperty(m, "stdMatLayer");
    out.doubleSided = property(m, "stdMatCullMode") == "none";
    const bool hair = isDrawnAsHair(m);
    out.blendedHair = hair && property(m, "stdMatAlphaBlendMode") == "blend";
    const bool blends = out.alpha == AlphaMode::Blend || out.alpha == AlphaMode::Add || out.alpha == AlphaMode::Sum;
    if (hair) {
        out.layer = stdLayer * 18 + (blends ? 3 : 0);
    } else {
        out.layer = stdLayer * 18 + intProperty(m, "stdMatAddLayer") + (blends ? 17 : 0);
    }
}

bool namedNull(const std::string& name) { return lower(name).find("_null") != std::string::npos; }

// How the game draws the few Sim materials named "_null" with another type than Null is not known yet, so
// they stay hidden.
bool isNullMaterial(const sg::Material& m, const std::string& name) {
    return m.type == "Null" || (namedNull(name) && (m.type == "SimSkin" || m.type == "SimStandardMaterial"));
}

struct Swinging {
    std::string_view type;
    const char* texture;
    Swing::Kind kind;
    float reach;
};

const Swinging* swingOf(std::string_view type) {
    static constexpr Swinging kSwinging[] = {
        {"BirdWingFlapVertexShaderMaterial", "birdTexture", Swing::Kind::Wings, 1},
        {"FishSwimVertexShaderMaterial", "fishTexture", Swing::Kind::Fish, 0.02f},
        {"pondFishSwimVertexShaderMaterial", "pondFishTexture", Swing::Kind::PondFish, 0.05f},
        {"koiFishSwimVertexShaderMaterial", "koiFishTexture", Swing::Kind::PondFish, 0.0125f},
        {"BannerVertexShaderMaterial", "bannerTexture", Swing::Kind::Banner, 0.85f},
    };
    const auto found = std::find_if(std::begin(kSwinging), std::end(kSwinging), [&](const Swinging& s) { return s.type == type; });
    return found != std::end(kSwinging) ? found : nullptr;
}

void readSwing(const sg::Material& m, const Swinging& swinging, Material& out) {
    const auto number = [&](const char* key, float usual) {
        const auto v = parseFloats(property(m, key));
        return !v.empty() && std::isfinite(v[0]) ? std::clamp(v[0], -1000.0f, 1000.0f) : usual;
    };
    out.swing = Swing{swinging.kind, swinging.reach, number("timeScale", 1), number("timeOffset", 0)};
    out.unlit = true;
    out.takesShapeColor = false;
    if (swinging.kind == Swing::Kind::Wings) {
        return;
    }
    out.alpha = AlphaMode::Mask;
    out.alphaReference = 0.5f / 255;
    if (swinging.kind == Swing::Kind::Banner) {
        out.color = {0.7f, 0.7f, 0.7f, 1};
        out.nightBrightness = 0.3f / 0.7f;
    } else {
        out.textureUse = Material::TextureUse::DarkerAlongU;
    }
}

void readFacingFade(const sg::Material& m, Material& out) {
    out.textureUse = Material::TextureUse::AlphaByFacing;
    out.unlit = true;
    out.layer = intProperty(m, "stdMatLayer") * 18 + 17;
    if (m.type == "CubeAlphaFalloffTexture") {
        out.alpha = AlphaMode::Blend;
        out.takesParticleColour = out.takesParticleScale = true;
        return;
    }
    out.alpha = AlphaMode::Add;
    out.takesShapeColor = false;
    const auto colour = parseFloats(property(m, "stdMatDiffCoeff"));
    for (std::size_t i = 0; i < 3 && i < colour.size(); ++i) {
        out.color[i] = std::isfinite(colour[i]) ? std::clamp(colour[i], 0.0f, 1.0f) : 1.0f;
    }
    if (const auto alpha = parseFloats(property(m, "stdMatAlphaMultiplier")); !alpha.empty() && std::isfinite(alpha[0])) {
        out.color[3] = std::clamp(alpha[0], 0.0f, 1.0f);
    }
}

constexpr std::string_view kParticleModel = "StandardParticleModelMaterial";

std::optional<sg::Material> fromScript(const content::ScriptMaterial* script) {
    if (script == nullptr) {
        return std::nullopt;
    }
    sg::Material m;
    m.type = script->type;
    m.properties = script->properties;
    if (m.type == "PartiallyUnderWaterMaterial" || m.type == "GeneralReflectiveMaterial") {
        m.type = "StandardMaterial";
    }
    static constexpr std::string_view kDrawn[] = {"StandardMaterial", "NeighborhoodBuildingMaterial", "NeighborhoodTreeGUOBMaterial", "TextureAlpha",
                                                  "CubeAlphaFalloff", "CubeAlphaFalloffTexture", kParticleModel};
    if (std::find(std::begin(kDrawn), std::end(kDrawn), m.type) == std::end(kDrawn) && !swingOf(m.type)) {
        return std::nullopt;
    }
    return m;
}

// The original draws a part whose texture is missing with a white picture, here it is drawn untextured.
void warnMissingTexture(Assets& assets, const std::string& material, const std::string& texture) {
    try {
        if (assets.textureByName(texture)) {
            return;
        }
    } catch (const std::exception&) {
        return;
    }
    constexpr std::size_t kMostNames = 1000;
    static std::mutex namesMutex;
    static std::set<std::string> names;
    {
        const std::lock_guard lock(namesMutex);
        if (names.size() >= kMostNames || !names.insert(lower(texture)).second) {
            return;
        }
    }
    diag::warning("texture " + texture + " of material " + material + " is missing");
}

} // namespace

// The name the game gives a shadow group it hides. No file has a material of that name, and a lot can be
// saved with it.
constexpr std::string_view kHiddenShadow = "guoboff";

bool SceneBuilder::drawsNothing(const std::string& name) {
    const std::string key = lower(name);
    if (const auto it = drawsNothing_.find(key); it != drawsNothing_.end()) {
        return it->second;
    }
    bool nothing = namedNull(name) || key == kHiddenShadow;
    if (const auto scripted = fromScript(assets_.scriptMaterial(name))) {
        nothing = isNullMaterial(*scripted, name);
    } else if (const auto data = assets_.byName(kTxmt, name + "_txmt")) {
        try {
            nothing = isNullMaterial(sg::parseMaterial(*data), name);
        } catch (const std::exception&) {
        }
    }
    return drawsNothing_[key] = nothing;
}

int SceneBuilder::material(const std::string& name, bool hair, std::string_view asType) {
    const std::string key = lower(name) + (hair ? "|hair" : "") + (asType.empty() ? "" : "|" + lower(std::string(asType)));
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    auto scripted = hair || !asType.empty() ? std::nullopt : fromScript(assets_.scriptMaterial(name));
    const auto data = scripted ? std::nullopt : assets_.byName(kTxmt, name + "_txmt");
    // Only a file's SimStandardMaterial differs on a hair part. Anything else, such as the scalp's
    // composited skin, is the material of that name.
    if (hair && !data) {
        return material(name);
    }
    if (!data && !scripted) {
        // A counter's top is named "<top>-cutout-<mask texture>" while something such as a sink sits
        // in it ("-cutout-0" for nothing): the top with the mask's hole cut out, made while playing.
        // The game copies the whole top material and only adds the mask, so the top keeps its shine.
        if (const auto cut = key.find("-cutout-"); cut != std::string::npos) {
            const std::string top = name.substr(0, cut), mask = name.substr(cut + 8);
            const int whole = material(top);
            const int hole = whole < 0 || mask == "0" ? -1 : image(mask);
            const auto empty = [&](int i) { return scene_.images[static_cast<std::size_t>(i)].width == 0 || scene_.images[static_cast<std::size_t>(i)].height == 0; };
            if (hole < 0 || empty(hole)) {
                return materials_[key] = whole;
            }
            Material m = scene_.materials[static_cast<std::size_t>(whole)];
            m.name = name;
            m.mask = hole;
            m.maskMirrored = false;
            return addMaterial(key, std::move(m));
        }
        ++missingMaterials;
        return materials_[key] = -1;
    }
    sg::Material m;
    try {
        m = scripted ? std::move(*scripted) : sg::parseMaterial(*data);
    } catch (const std::exception& ex) {
        assets_.warnings.push_back("material " + name + ": " + ex.what());
        ++missingMaterials;
        return materials_[key] = -1;
    }
    if (hair && m.type != "SimStandardMaterial") {
        return material(name);
    }
    drawsNothing_[lower(name)] = isNullMaterial(m, name);
    if (hair) {
        m.type = "SimHair";
    } else if (!asType.empty()) {
        m.type = asType;
    }
    const bool deprecated = asStandardMaterial(m);
    Material out;
    out.name = name;
    const int stdLayer = intProperty(m, "stdMatLayer");
    // A mirror's glass takes none of its standard properties. The game draws it in one flat colour
    // when it shows no reflection.
    if (m.type == "SimpleMirrorReflection") {
        out.mirror = true;
        out.unlit = true;
        out.color = {kMirrorOffGrey, kMirrorOffGrey, kMirrorOffGrey, 1};
        out.takesShapeColor = false;
        return addMaterial(key, std::move(out));
    }
    if (m.type == "NeighborhoodTreeGUOBMaterial") {
        constexpr const char* kRoundShadow = "genericroundsoftguob-alpha";
        out.image = image(kRoundShadow);
        baseTextures_[key] = kRoundShadow;
        out.color = {1, 1, 1, 0.65f};
        out.unlit = true;
        out.alpha = AlphaMode::Blend;
        out.takesShapeColor = false;
        out.clamp = true;
        out.layer = -2;
        return addMaterial(key, std::move(out));
    }
    if (const Swinging* swinging = swingOf(m.type)) {
        readSwing(m, *swinging, out);
        const std::string texture = property(m, swinging->texture);
        out.image = image(texture);
        baseTextures_[key] = texture;
        return addMaterial(key, std::move(out));
    }
    if (m.type == "CubeAlphaFalloff" || m.type == "CubeAlphaFalloffTexture") {
        readFacingFade(m, out);
        const std::string texture = property(m, "stdMatBaseTextureName");
        out.image = image(texture);
        baseTextures_[key] = texture;
        return addMaterial(key, std::move(out));
    }
    // Untextured and unlit, its color and see-through alpha are its vertices' (counters' shadows).
    if (m.type == "VertexAlpha") {
        out.vertexColor = true;
        out.unlit = true;
        out.alpha = AlphaMode::Blend;
        out.layer = stdLayer * 18 + 17;
        out.doubleSided = property(m, "stdMatCullMode") == "none";
        return addMaterial(key, std::move(out));
    }
    // Unlit and blended: the diffuse, with the texture's alpha times its own (a fig tree's ground shadow).
    if (m.type == "TextureAlpha") {
        const auto d = parseFloats(property(m, "stdMatDiffCoef"));
        for (std::size_t i = 0; i < 4; ++i) {
            out.color[i] = i < d.size() && std::isfinite(d[i]) ? std::clamp(d[i], 0.0f, 1.0f) : 1.0f;
        }
        if (const std::string texture = property(m, "stdMatBaseTextureName"); !texture.empty()) {
            out.image = image(texture);
            baseTextures_[key] = texture;
        }
        out.textureUse = Material::TextureUse::AlphaOnly;
        out.unlit = true;
        out.alpha = AlphaMode::Blend;
        out.layer = stdLayer * 18 + 17;
        out.takesShapeColor = false;
        return addMaterial(key, std::move(out));
    }
    // A particle model only the scripts define (the swirl of a clothes change): unlit, coloured by twice
    // its texture's alpha. A material file of this type is a lit model, such as a plumbob.
    if (scripted && m.type == kParticleModel) {
        const std::string texture = property(m, "stdMatBaseTextureName");
        out.image = image(texture);
        baseTextures_[key] = texture;
        out.alphaReplicate = out.alphaDoubled = true;
        out.unlit = true;
        out.clamp = true;
        out.alpha = AlphaMode::Blend;
        out.blendWritesDepth = true;
        out.takesParticleColour = out.takesParticleScale = true;
        out.layer = stdLayer * 18 + 17;
        return addMaterial(key, std::move(out));
    }
    // A neighborhood building, as the "Shaders for neighborhood" script draws it: shown only by day
    // or only at night by its showOnDay, with the texture its texMaterial names. By day it is lit with
    // an ambient and diffuse of 0.8, at night it is its bare texture. Custom content's
    // NeighborhoodGlowMaterial, which no game script defines, carries the same showOnDay and
    // texMaterial, and the game shows it the same way (MO-14).
    if (m.type == "NeighborhoodBuildingMaterial" || m.type == "NeighborhoodGlowMaterial") {
        const std::string day = lower(property(m, "showOnDay"));
        out.shown = day == "true" || day == "1"    ? Material::Shown::ByDay
                    : day == "false" || day == "0" ? Material::Shown::AtNight
                                                   : Material::Shown::Always;
        out.bareAtNight = true;
        out.color = {0.8f, 0.8f, 0.8f, 1};
        std::string texture = property(m, "texMaterial");
        if (texture.empty()) {
            texture = property(m, "stdMatBaseTextureName");
        } else if (texture.starts_with('!')) {
            // A leading '!' names the game's group, as the game's name reader takes it.
            texture.erase(0, 1);
        }
        // Custom buildings name it without its group, which the material's own texture list keeps.
        for (const auto& listed : m.textures) {
            const auto bang = listed.find('!');
            if (listed.starts_with('#') && bang != std::string::npos && lower(listed.substr(bang + 1)) == lower(texture)) {
                texture = listed;
                break;
            }
        }
        if (!texture.empty()) {
            out.image = image(texture);
            baseTextures_[key] = texture;
        }
        // The script sets no alpha state of its own. Custom night materials shape their light pools
        // by alpha and ask to be blended, so the material's own alpha settings are kept.
        readAlpha(m, out);
        // A glow is cut by its texture's alpha even when its file asks for no blending. Some custom
        // glows keep areas at alpha 0 that the game never shows.
        if (m.type == "NeighborhoodGlowMaterial" && out.alpha == AlphaMode::Opaque) {
            out.alpha = AlphaMode::Blend;
        }
        readLayer(m, out);
        return addMaterial(key, std::move(out));
    }
    const auto c = diffuse(m);
    out.color = {c[0], c[1], c[2], 1};
    if (const std::string texture = property(m, "stdMatBaseTextureName");
        !texture.empty() && property(m, "stdMatBaseTextureEnabled") == "true") {
        out.image = image(texture);
        baseTextures_[key] = texture;
    }
    if (const int face = composedFace(m); face >= 0) {
        out.image = face;
    } else if (const auto base = baseTextures_.find(key); out.image < 0 && base != baseTextures_.end()) {
        warnMissingTexture(assets_, name, base->second);
    }
    readAlpha(m, out);
    readTileAnimation(m, out);
    readTextureMotion(m, out);
    readFloorTiles(m, out);
    readUnlit(m, name, out);
    readMaps(m, deprecated, out);
    if (m.type == "CelShadedMaterial") {
        readCelShade(m, out);
    }
    readLayer(m, out);
    readObjectWater(m, out);
    // The game tells the other materials snow stays off by their names. The partly underwater ones have
    // a definition of their own that draws no snow, on lots too.
    const auto named = [&](const char* part) { return name.find(part) != std::string::npos; };
    const std::string blend = property(m, "stdMatAlphaBlendMode");
    out.takesSnow = m.type == "StandardMaterial" && !out.partlyUnderwater && (blend.empty() || blend == "none") && !named("shadow") && !named("_lit") && !named("_unlit") &&
                    !named("zengarden_surfacequadrant01");
    return addMaterial(key, std::move(out));
}

// A Sim's face: its textures (skin, eyes, brows, beard...) drawn one over another, as the game
// composites them. Each layer is a property of its own, so a count past the material's properties
// (a broken file) can't name more. -1 for a material with no layers. A missing skin takes the
// stand-in's, else the eyes or brows would cover the whole face.
int SceneBuilder::composedFace(const sg::Material& m) {
    const long layerCount = std::strtol(property(m, "numTexturesToComposite").c_str(), nullptr, 10);
    const std::size_t layers = std::min(static_cast<std::size_t>(std::max(layerCount, 0L)), m.properties.size());
    if (layers == 0) {
        return -1;
    }
    std::vector<ImageLayer> textures;
    for (std::size_t i = 0; i < layers; ++i) {
        const std::string n = std::to_string(i);
        std::string t = property(m, ("baseTexture" + n).c_str());
        if (i == 0 && faceStandIn_) {
            t = faceSkin(t, m.name);
            if (t.empty()) {
                return -1;
            }
        }
        if (!t.empty()) {
            // A layer's amount is clamped to 0..255 and counts only with a mask, as the game reads it.
            const std::string amount = property(m, ("baseMaskAmount" + n).c_str());
            const long value = amount.empty() ? 255 : std::strtol(amount.c_str(), nullptr, 10);
            textures.push_back({std::move(t), property(m, ("baseMask" + n).c_str()), static_cast<std::uint8_t>(std::clamp(value, 0L, 255L))});
        }
    }
    CompositeAlpha alpha = CompositeAlpha::None;
    if (!property(m, "outputDiffuseCompositeTextureAlpha").empty() && !textures.empty() && !textures.front().mask.empty()) {
        alpha = lower(property(m, "diffuseCompositeTextureFormat")) == "rgba" ? CompositeAlpha::Rgba : CompositeAlpha::Dxt1;
    }
    return layeredImage(textures, 0, alpha);
}

std::string SceneBuilder::faceSkin(const std::string& texture, const std::string& material) {
    if (!texture.empty() && assets_.textureSize(texture)) {
        return texture;
    }
    if (!texture.empty()) {
        warnMissingTexture(assets_, material, texture);
    }
    std::string standIn = faceStandIn_();
    return assets_.textureSize(standIn) ? standIn : std::string();
}

// A material's normal map, glow, caustics, environment cube and highlights, by its type.
void SceneBuilder::readMaps(const sg::Material& m, bool deprecated, Material& out) {
    // As the game's standard material: a normal map only when lit (the scripts' default bump map is
    // reggrid-bump). The Sims' own material types bump-map through other scripts, not drawn yet.
    const bool standard = m.type == "StandardMaterial" || m.type == "PhongTextureBump" || m.type == "PhongTextureMaskBump";
    // A model drawn by an effect (a plumbob): its material script lights it as the standard material
    // does, with its emissive, its specular and a pass adding its environment cube.
    const bool particleModel = m.type == kParticleModel;
    out.takesParticleColour = particleModel;
    out.takesParticleScale = particleModel || (m.type == "CelShadedMaterial" && enabled(m, "csParticleMode"));
    const auto bumpMap = [&] {
        const std::string bump = property(m, "stdMatNormalMapTextureName");
        return normalMap(bump.empty() ? "reggrid-bump" : bump);
    };
    // A lit standard material glows by its emissive colour (a lit lamp's glass and shade).
    if ((m.type == "StandardMaterial" || deprecated || particleModel) && !out.unlit) {
        const auto glow = parseFloats(property(m, "stdMatEmissiveCoef"));
        for (std::size_t i = 0; i < 3 && i < glow.size(); ++i) {
            out.emissive[i] = std::isfinite(glow[i]) ? std::clamp(glow[i], 0.0f, 4.0f) : 0.0f;
        }
    }
    if (standard && enabled(m, "stdMatNormalMapTextureEnabled") && !out.unlit) {
        out.normalMap = bumpMap();
    }
    // A pool's floor tiles (the FloorPool shader with floorCausticsPass) show the pools' caustics.
    if (m.type == "FloorPool" && enabled(m, "floorCausticsPass")) {
        out.caustics = 1;
    }
    // Floors bump-map like standard materials, through their incidence map.
    if (m.type == "Floor" && enabled(m, "stdMatNormalMapTextureEnabled")) {
        out.normalMap = bumpMap();
    }
    if (m.type == "Wallpaper" || m.type == "WallpaperBump") {
        out.normalMap = wallNormalMap(m);
    }
    // The Sims' materials. Those not composited take their own normal map, as the Sim shader does
    // (a composited outfit's bump composite is not made yet).
    out.simLighting = m.type == "SimSkin" || m.type == "SimStandardMaterial" || m.type == "SimHair";
    // The game's material script defines these materials by name as partly under water, whatever
    // their own type.
    static constexpr std::string_view kPartlyUnderwater[] = {"cliff_boulder_material", "bridge_sides", "neighborhood_bouyside_material",
                                                             "plesiosaur_skin_material"};
    out.partlyUnderwater = std::find(std::begin(kPartlyUnderwater), std::end(kPartlyUnderwater), lower(out.name)) != std::end(kPartlyUnderwater);
    out.eyes = m.type == "SimSkin" && enabled(m, "eyeGizmoEnable");
    // A face is all skin. Outfits can be SimSkin too, but they lie over the skin (see layeredMaterial).
    if (out.eyes) {
        out.skin = SkinCover::Whole;
    }
    if ((m.type == "SimStandardMaterial" || m.type == "SimHair") && enabled(m, "stdMatNormalMapTextureEnabled") && !out.unlit) {
        out.normalMap = bumpMap();
    }
    if (standard || particleModel) {
        if (const auto cube = envCubeSettings(m); cube) {
            out.envCube = envCube(cube->texture);
            out.envCubeCoef = cube->coef;
            out.envCubeLocked = cube->lockedToCamera;
        }
        if (const auto spec = specularSettings(m); spec && !out.unlit) {
            out.specCoef = spec->coef;
            out.specPower = spec->power;
        }
    }
}

// A cel-shaded material's ramps, rim, highlight and outline, with the material script's defaults for
// what the file leaves out.
void SceneBuilder::readCelShade(const sg::Material& m, Material& out) {
    const auto text = [&](const char* key, const char* fallback) {
        std::string v = property(m, key);
        return v.empty() ? std::string(fallback) : v;
    };
    const auto on = [&](const char* key, bool fallback) {
        const std::string v = property(m, key);
        return v.empty() ? fallback : v == "true" || v == "1";
    };
    const auto number = [&](const char* key, float fallback, float low, float high) {
        const auto v = parseFloats(property(m, key));
        return !v.empty() && std::isfinite(v[0]) ? std::clamp(v[0], low, high) : fallback;
    };
    CelShade cel;
    cel.ramp = image(text("csRampTexture", "64shade"));
    cel.rampSmooth = text("csShadeFilter", "point") == "bilinear";
    cel.rampSmoothFar = text("csColorFilter", "point") == "bilinear";
    if (on("csAddEdge", true)) {
        cel.edgeRamp = image(text("csEdgeRampTexture", "blackwhite"));
        cel.edgeInverted = on("csEdgeRampTextureAlphaInvert", true);
        cel.edgeOffset = number("csEdgeOffset", 0.3f, -1, 1);
        cel.edgeLightDamping = number("csEdgeLightDamping", 0, -1000, 1000);
    }
    if (on("csAddSpecular", false)) {
        cel.specularRamp = image(text("csSpecRampTexture", "blackwhite"));
        cel.shininess = number("csShininess", 100, 0, 10000);
    }
    cel.rowFromAlpha = on("csRouteColorFromAlpha", true);
    if (!on("csUseCameraLight", true)) {
        diag::warnOnce("material " + out.name + ": a cel-shaded material lit by the sun is not drawn yet, it is lit from the camera");
    }
    if (const auto dir = parseFloats(property(m, "csCameraLightDir")); dir.size() >= 3 && std::all_of(dir.begin(), dir.begin() + 3, [](float v) { return std::isfinite(v); })) {
        constexpr float kMost = 1000;  // the light's numbers are multiplied, and a broken file's could overflow
        cel.lightDirection = {std::clamp(dir[0], -kMost, kMost), std::clamp(dir[1], -kMost, kMost), std::clamp(dir[2], -kMost, kMost)};
    }
    if (on("csAddEnvironmentMap", false) || on("csParticleMode", false)) {
        diag::warnOnce("material " + out.name + ": a cel-shaded material's environment map and particle mode are not drawn yet");
    }
    if (on("csAddOutline", false)) {
        cel.outlineWidth = number("csOutlineWidth", 0.01f, 0, 1);
        if (const auto c = parseFloats(property(m, "csOutlineColor")); c.size() >= 3) {
            for (std::size_t i = 0; i < 3; ++i) {
                cel.outlineColor[i] = std::isfinite(c[i]) ? std::clamp(c[i], 0.0f, 1.0f) : 0.0f;
            }
        }
        cel.outlineColor[3] = number("csOutlineAlpha", 1, 0, 1);
    }
    out.cel = cel;
}

int SceneBuilder::colorMaterial(const std::string& name, const std::array<float, 3>& color, bool doubleSided) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    m.color = {color[0], color[1], color[2], 1};
    m.doubleSided = doubleSided;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::blendedColorMaterial(const std::string& name, const std::array<float, 4>& color, int layer) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    m.color = color;
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::poolSurfaceMaterial(const std::string& name, const std::string& bump, const std::string& caustics, int layer,
                                      const std::array<float, 3>& tint, float murk) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int normals = normalMap(bump);
    if (normals < 0) {
        return -1;
    }
    Material m;
    m.name = name;
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    m.normalMap = normals;
    m.poolSurface = true;
    m.color = {tint[0], tint[1], tint[2], std::clamp(murk, 0.0f, 1.0f)};
    m.causticsImage = image(caustics);
    return addMaterial(key, std::move(m));
}

int SceneBuilder::pondWaterMaterial(const std::string& name, const std::string& cube, const std::array<std::string, 2>& ripples,
                                    int layer) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    m.doubleSided = true;
    m.envCube = envCube(cube);
    m.ripples = {normalMap(ripples[0]), normalMap(ripples[1])};
    if (m.envCube < 0 || m.ripples[0] < 0 || m.ripples[1] < 0) {
        return -1;
    }
    m.pondWater = true;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::pondIceMaterial(const std::string& name, const std::string& cube, const std::string& ice, int layer) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    m.doubleSided = true;
    m.envCube = envCube(cube);
    m.ripples = {image(ice), image(ice)};
    if (m.envCube < 0 || m.ripples[0] < 0) {
        return -1;
    }
    m.pondWater = true;
    m.pondIce = true;
    return addMaterial(key, std::move(m));
}

std::string SceneBuilder::poolWallMaterial(const std::string& name) {
    const std::string key = lower(name) + "|pool wall";
    if (materials_.contains(key)) {
        return key;
    }
    const int base = material(name);
    if (base < 0) {
        return name;
    }
    Material m = scene_.materials[static_cast<std::size_t>(base)];
    m.caustics = 2;
    // Its own name, so a wall rebuild matching materials by name doesn't take the plain one.
    m.name = key;
    addMaterial(key, std::move(m));
    return key;
}

int SceneBuilder::causticsOverlayMaterial(const std::string& name) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    // Black, summed: drawn without the caustics, it adds nothing.
    m.color = {0, 0, 0, 1};
    m.alpha = AlphaMode::Sum;
    m.caustics = 3;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::blendedTextureMaterial(const std::string& texture, int layer) {
    const std::string key = lower(texture) + " blended " + std::to_string(layer);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = texture;
    const std::string opaqueKey = "opaque|" + lower(texture);
    if (const auto known = knownImage(opaqueKey)) {
        m.image = *known;
    } else if (auto img = assets_.texture(texture)) {
        for (std::size_t i = 3; i < img->rgba.size(); i += 4) {
            img->rgba[i] = 255;
        }
        for (auto& level : img->smallerLevels) {
            for (std::size_t i = 3; i < level.size(); i += 4) {
                level[i] = 255;
            }
        }
        m.image = images_[opaqueKey] = addImage(std::move(*img));
    }
    if (m.image < 0) {
        return -1;
    }
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::cubeReflectionMaterial(const std::string& name, const std::string& cube, const std::array<float, 3>& scale,
                                         float alpha, int layer) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    // Black, so the cube alone gives the colour.
    m.color = {0, 0, 0, alpha};
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    m.envCube = envCube(cube);
    m.envCubeCoef = scale;
    m.envCubeTakesLight = false;
    if (m.envCube < 0) {
        return -1;
    }
    return addMaterial(key, std::move(m));
}

int SceneBuilder::skirtSeaMaterial(const std::string& name, const std::string& bump, const std::string& cube,
                                   const std::array<float, 3>& scale, float alpha, int layer, const std::string& caustics) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name;
    m.color = {0, 0, 0, alpha};
    m.alpha = AlphaMode::Blend;
    m.layer = layer;
    m.unlit = true;
    m.envCube = envCube(cube);
    m.envCubeCoef = scale;
    m.envCubeTakesLight = false;
    m.normalMap = normalMap(bump);
    m.skirtSea = true;
    if (!caustics.empty()) {
        m.causticsImage = image(caustics);
    }
    if (m.envCube < 0 || m.normalMap < 0) {
        return -1;
    }
    return addMaterial(key, std::move(m));
}

int SceneBuilder::particleMaterial(const std::string& texture, const std::array<float, 4>& color, bool added, int layer) {
    char key[256];
    std::snprintf(key, sizeof key, "%.200s particle %g %g %g %g %d %d", lower(texture).c_str(), color[0], color[1], color[2], color[3],
                  added ? 1 : 0, layer);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = texture;
    m.image = image(texture);
    if (m.image < 0) {
        return -1;
    }
    m.color = color;
    m.alpha = added ? AlphaMode::Add : AlphaMode::Blend;
    m.unlit = true;
    m.doubleSided = true;
    m.clamp = true;
    m.layer = layer;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::textureMaterial(const std::string& texture, float shade, bool doubleSided) {
    const std::string key = lower(texture) + " texture " + std::to_string(shade) + (doubleSided ? " both sides" : "");
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = texture;
    m.color = {shade, shade, shade, 1};
    m.image = image(texture);
    m.doubleSided = doubleSided;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::textureCellMaterial(const std::string& texture, int columns, int rows, int column, int row,
                                      const std::array<float, 3>& color) {
    return textureRegionMaterial(texture, static_cast<double>(column) / columns, static_cast<double>(row) / rows,
                                 static_cast<double>(column + 1) / columns, static_cast<double>(row + 1) / rows, 128, 128,
                                 color);
}

int SceneBuilder::textureRegionMaterial(const std::string& texture, double u0, double v0, double u1, double v1,
                                        std::uint32_t width, std::uint32_t height, const std::array<float, 3>& color) {
    std::ostringstream name;
    name << texture << " region " << u0 << "," << v0 << "," << u1 << "," << v1 << " " << color[0] << "," << color[1] << "," << color[2];
    const std::string key = lower(name.str());
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    Material m;
    m.name = name.str();
    m.color = {color[0], color[1], color[2], 1};
    if (const auto tex = assets_.texture(texture); tex && tex->width > 0 && tex->height > 0) {
        Image region{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                const auto sx = std::min<std::size_t>(tex->width - 1, static_cast<std::size_t>((u0 + (u1 - u0) * (x + 0.5) / width) * tex->width));
                const auto sy = std::min<std::size_t>(tex->height - 1, static_cast<std::size_t>((v0 + (v1 - v0) * (y + 0.5) / height) * tex->height));
                std::copy_n(tex->rgba.begin() + static_cast<std::ptrdiff_t>((sy * tex->width + sx) * 4), 4,
                            region.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(y) * width + x) * 4));
            }
        }
        m.image = addImage(std::move(region));
    }
    return addMaterial(key, std::move(m));
}

int SceneBuilder::terrainMaterial(const std::string& texture, int repeats, float shade, bool paint) {
    const std::string key = lower(texture) + " terrain " + std::to_string(repeats) + " " + std::to_string(shade) + (paint ? " paint" : "");
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int base = image(texture);
    if (base < 0 || scene_.images[static_cast<std::size_t>(base)].width == 0 || scene_.images[static_cast<std::size_t>(base)].height == 0) {
        // A base ground that isn't installed, such as removed custom content, becomes the catalog's first.
        const std::string kFirstGround = "lottexture-test-01";
        return paint || lower(texture) == kFirstGround ? -1 : terrainMaterial(kFirstGround, repeats, shade, paint);
    }
    Material m;
    m.name = texture + " terrain";
    m.color = {shade, shade, shade, 1};
    m.image = base;
    m.terrain = true;
    if (const int detail = image(texture + "_detail");
        detail >= 0 && scene_.images[static_cast<std::size_t>(detail)].width > 0 && scene_.images[static_cast<std::size_t>(detail)].height > 0) {
        m.detail = detail;
        m.detailRepeats = static_cast<float>(repeats);
    }
    m.alpha = paint ? AlphaMode::Layer : AlphaMode::Opaque;
    m.alphaReference = 10.0f / 255;  // the game draws a paint where its strength is above 10
    const std::string low = lower(texture);
    m.terrainCanvas = !paint || (low.find("lottexture") != std::string::npos && low.find("beach") == std::string::npos && low.find("cliff") == std::string::npos);
    return addMaterial(key, std::move(m));
}

// The Buy and Build grids' layer, the script's gridLayer. It comes after rugs (layer -2) and pool
// water (layer 5), so the grid's lines show over both.
constexpr int kGridLayer = 13;

int SceneBuilder::groundGridMaterial(bool underPonds) {
    const std::string key = underPonds ? "floor-grid ground grid under ponds" : "floor-grid ground grid";
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int base = image("floor-grid");
    if (base < 0) {
        return -1;
    }
    Material m;
    m.name = "floorGridBlack";
    m.color = {0, 0, 0, 0.775f};  // the script's floorGridAlpha
    m.image = base;
    m.unlit = true;
    m.depthOffset = 2;
    m.alpha = AlphaMode::Blend;
    // Ponds drawn like pools (not in the original game) are on the pools' layer, 5.
    constexpr int kUnderPonds = 4;
    m.layer = underPonds ? kUnderPonds : kGridLayer;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::upperGridMaterial(bool active) {
    const std::string texture = active ? "floor-grid-active" : "floor-grid";
    const std::string key = texture + " upper grid";
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int base = image(texture);
    if (base < 0) {
        return -1;
    }
    Material m;
    m.name = active ? "floorGridWhiteActiveLevel" : "floorGridWhite";
    m.image = base;
    m.unlit = true;
    // The textures are black, so the game's colour, one minus the texture times its alpha, is the alpha.
    m.alphaReplicate = true;
    m.alpha = AlphaMode::Brighten;
    m.alphaReference = 51.0f / 255;
    return addMaterial(key, std::move(m));
}

int SceneBuilder::maskedMaterial(const std::string& covering, const std::string& mask) {
    const std::string name = covering + " cut by " + mask;
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    std::string texture;
    bool mirrored = false;
    if (const auto data = assets_.byName(kTxmt, mask + "_txmt")) {
        try {
            const auto m = sg::parseMaterial(*data);
            texture = property(m, "stdMatBaseTextureName");
            // The mask's own flag says which way it runs across the face, off when it has none.
            mirrored = property(m, "tsMirrorWallMask") == "1";
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("walls: a cutout material that can't be read is left out: ") + ex.what());
        }
    }
    return materials_[key] = cutMaterial(name, covering, texture, mirrored);
}

int SceneBuilder::cutMaterial(const std::string& name, const std::string& covering, const std::string& maskTexture,
                              bool mirrored) {
    std::array<float, 3> color{1, 1, 1};
    int base = -1, normals = -1;
    if (const auto data = assets_.byName(kTxmt, covering + "_txmt")) {
        try {
            const auto m = sg::parseMaterial(*data);
            color = diffuse(m);
            normals = wallNormalMap(m);
            if (const std::string texture = property(m, "stdMatBaseTextureName"); !texture.empty()) {
                base = image(texture);
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("walls: a wall covering material that can't be read is left out: ") + ex.what());
        }
    }
    const int mask = maskTexture.empty() ? -1 : image(maskTexture);
    auto empty = [&](int i) {
        const Image& im = scene_.images[static_cast<std::size_t>(i)];
        return im.width == 0 || im.height == 0;
    };
    if (base < 0 || mask < 0 || empty(base) || empty(mask)) {
        return -1;
    }
    Material m;
    m.name = name;
    m.color = {color[0], color[1], color[2], 1};
    m.image = base;
    m.mask = mask;
    m.maskMirrored = mirrored;
    m.normalMap = normals;
    return addMaterial(lower(name), std::move(m));
}

int SceneBuilder::addMesh(const std::string& name, Surfaces surfaces) {
    Mesh mesh;
    mesh.name = name;
    for (auto& [materialIndex, p] : surfaces) {
        if (p.indices.empty()) {
            continue;
        }
        p.material = materialIndex;
        mesh.primitives.push_back(std::move(p));
    }
    if (mesh.primitives.empty()) {
        return -1;
    }
    scene_.meshes.push_back(std::move(mesh));
    return static_cast<int>(scene_.meshes.size() - 1);
}

Instance* SceneBuilder::place(int mesh, const std::string& name, const Transform& transform, Part part, int level) {
    if (mesh < 0) {
        return nullptr;
    }
    Instance& instance = scene_.instances.emplace_back();
    instance.mesh = mesh;
    instance.name = name;
    instance.transform = transform;
    instance.part = part;
    instance.level = level;
    return &instance;
}

std::optional<int> SceneBuilder::knownImage(const std::string& key) {
    if (const auto it = images_.find(key); it != images_.end()) {
        return it->second;
    }
    const auto drawn = drawnImages_.find(key);
    if (drawn == drawnImages_.end()) {
        return std::nullopt;
    }
    return images_[key] = addImage(Image{drawn->second[0], drawn->second[1]});
}

int SceneBuilder::image(const std::string& texture) {
    const std::string key = lower(texture);
    if (const auto known = knownImage(key)) {
        return *known;
    }
    auto img = assets_.textureAsStored(texture, keepPixels_);
    return images_[key] = img ? addImage(std::move(*img)) : -1;
}

const Image* SceneBuilder::imageWithPixels(int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= scene_.images.size()) {
        return nullptr;
    }
    const auto whole = [](const Image& i) { return i.width > 0 && i.height > 0 && i.rgba.size() >= std::size_t{i.width} * i.height * 4; };
    const Image& held = scene_.images[static_cast<std::size_t>(index)];
    if (whole(held)) {
        return &held;
    }
    if (held.width == 0 || held.height == 0) {
        return nullptr;
    }
    auto at = pixels_.find(index);
    if (at == pixels_.end()) {
        const auto named = std::ranges::find_if(images_, [&](const auto& i) { return i.second == index; });
        auto read = named != images_.end() ? assets_.texture(named->first) : std::nullopt;
        at = pixels_.emplace(index, read ? std::move(*read) : Image{}).first;
    }
    return whole(at->second) ? &at->second : nullptr;
}

int SceneBuilder::envCube(const std::string& texture) {
    const std::string key = lower(texture);
    if (const auto it = envCubes_.find(key); it != envCubes_.end()) {
        return it->second;
    }
    auto faces = assets_.textureFaces(texture);
    const bool whole = faces.size() == 6 && std::all_of(faces.begin(), faces.end(), [&](const Image& f) {
        return f.width > 0 && f.width == f.height && f.width == faces.front().width;
    });
    if (!whole) {
        assets_.warnings.push_back("environment cube " + texture + ": not six square faces of one size");
        return envCubes_[key] = -1;
    }
    scene_.envCubes.push_back(std::move(faces));
    return envCubes_[key] = static_cast<int>(scene_.envCubes.size() - 1);
}

int SceneBuilder::wallNormalMap(const sg::Material& m) {
    // The game hands a wall its covering's stdMatNormalMapTextureName whenever the covering has a
    // stdMatNormalMapTextureEnabled property, whatever its value.
    const std::string bump = property(m, "stdMatNormalMapTextureName");
    return m.properties.contains("stdMatNormalMapTextureEnabled") && !bump.empty() ? normalMap(bump) : -1;
}

int SceneBuilder::normalMap(const std::string& texture) {
    const std::string key = lower(texture) + " normals";
    if (const auto known = knownImage(key)) {
        return *known;
    }
    auto img = assets_.normalMap(texture);
    return images_[key] = img ? addImage(std::move(*img)) : -1;
}

int SceneBuilder::layeredImage(const std::vector<std::string>& textures) {
    std::vector<ImageLayer> layers;
    layers.reserve(textures.size());
    for (const auto& t : textures) {
        layers.push_back({t, {}, 255});
    }
    return layeredImage(layers);
}

int SceneBuilder::layeredImage(const std::vector<ImageLayer>& layers, std::size_t skinLayers, CompositeAlpha alpha) {
    std::string key = "layers";
    for (const auto& l : layers) {
        key += "|" + lower(l.texture);
        if (!l.mask.empty()) {
            key += "~" + lower(l.mask) + "@" + std::to_string(l.amount);
        }
    }
    if (skinLayers > 0) {
        key += "#skin" + std::to_string(skinLayers);
    }
    if (alpha != CompositeAlpha::None) {
        key += alpha == CompositeAlpha::Rgba ? "#alpha8" : "#alpha";
    }
    if (const auto known = knownImage(key)) {
        return *known;
    }
    // As the game composites: at the smallest layer's width and height, each layer taken from its
    // own mip level of that size rather than stretched. Each texture is read once, and the layers
    // are made and blended in parallel with the same result.
    std::vector<std::string> names;
    for (const auto& l : layers) {
        names.push_back(l.texture);
    }
    std::vector<int> maskOf(layers.size(), -1);
    for (std::size_t n = 0; n < layers.size(); ++n) {
        if (!layers[n].mask.empty()) {
            maskOf[n] = static_cast<int>(names.size());
            names.push_back(layers[n].mask);
        }
    }
    const auto sources = assets_.compositeSources(names, layers.size());
    const std::uint32_t width = sources.width, height = sources.height;
    if (skinLayers == 0 && (!skinInComposites() || alpha != CompositeAlpha::None)) {
        if (auto blocks = blockComposite(layers, sources, maskOf, alpha)) {
            return images_[key] = addImage(std::move(*blocks));
        }
    }
    std::vector<std::optional<Image>> made(names.size());
    if (width > 0 && height > 0) {
        std::vector<std::vector<std::string>> warned(names.size());
        const auto keepWarnings = [&] {
            for (auto& w : warned) {
                for (auto& warning : w) {
                    assets_.warnings.push_back(std::move(warning));
                }
            }
        };
        // A mask is made only for a layer drawn over another.
        const auto make = [&](std::size_t i) { made[i] = layerImage(sources.layers[i], width, height, warned[i]); };
        try {
            forEachIndex(layers.size(), make);
            std::vector<std::size_t> masks;
            bool under = false;
            for (std::size_t n = 0; n < layers.size(); ++n) {
                if (made[n] && maskOf[n] >= 0 && under) {
                    masks.push_back(static_cast<std::size_t>(maskOf[n]));
                }
                under = under || made[n];
            }
            forEachIndex(masks.size(), [&](std::size_t m) { make(masks[m]); });
        } catch (...) {
            keepWarnings();
            throw;
        }
        keepWarnings();
    }
    std::optional<Image> out;
    std::size_t next = layers.size();
    for (std::size_t n = 0; n < layers.size(); ++n) {
        if (made[n]) {
            out = std::move(*made[n]);
            const std::uint8_t shows = skinLayers == 0 || n < skinLayers ? 255 : 0;
            for (std::size_t i = 3; i < out->rgba.size(); i += 4) {
                out->rgba[i] = shows;
            }
            next = n + 1;
            break;
        }
    }
    if (!out) {
        return images_[key] = -1;
    }
    // Pixels blend independently, so bands are blended in parallel.
    constexpr std::size_t kBandPixels = 1 << 16;
    const std::size_t pixels = out->rgba.size() / 4;
    forEachIndex((pixels + kBandPixels - 1) / kBandPixels, [&](std::size_t band) {
        const textureblend::PixelRange range{band * kBandPixels, std::min(pixels, (band + 1) * kBandPixels)};
        for (std::size_t n = next; n < layers.size(); ++n) {
            if (!made[n]) {
                continue;
            }
            const auto& layer = *made[n];
            const bool cover = skinLayers > 0 && n >= skinLayers;
            if (maskOf[n] < 0) {
                textureblend::drawOver(*out, layer, range);
                if (cover) {
                    textureblend::coverAlpha(*out, layer, nullptr, 255, range);
                }
            } else if (const auto& mask = made[static_cast<std::size_t>(maskOf[n])]) {
                textureblend::drawThroughMask(*out, layer, *mask, layers[n].amount, range);
                if (cover) {
                    textureblend::coverAlpha(*out, layer, &*mask, layers[n].amount, range);
                }
            }
        }
    });
    return images_[key] = addImage(std::move(*out));
}

std::optional<Image> SceneBuilder::blockComposite(const std::vector<ImageLayer>& layers, const CompositeSources& sources,
                                                  const std::vector<int>& maskOf, CompositeAlpha alpha) {
    const std::uint32_t width = sources.width, height = sources.height;
    if (width == 0 || height == 0) {
        return std::nullopt;
    }
    // A layer's mask is made only when the layer is drawn over another and the mask differs from its
    // texture.
    std::vector<std::optional<StoredLevel>> stored(sources.layers.size());
    forEachIndex(layers.size(), [&](std::size_t n) { stored[n] = layerStored(sources.layers[n], width, height); });
    std::vector<std::size_t> masks;
    bool under = false;
    if (alpha != CompositeAlpha::None) {
        masks.push_back(static_cast<std::size_t>(maskOf.front()));
    }
    for (std::size_t n = 0; n < layers.size(); ++n) {
        if (stored[n] && under && maskOf[n] >= 0 && lower(layers[n].mask) != lower(layers[n].texture)) {
            masks.push_back(static_cast<std::size_t>(maskOf[n]));
        }
        under = under || stored[n];
    }
    forEachIndex(masks.size(), [&](std::size_t m) { stored[masks[m]] = layerStored(sources.layers[masks[m]], width, height); });
    BlockComposite composite;
    bool started = false;
    for (std::size_t n = 0; n < layers.size(); ++n) {
        const auto& l = layers[n];
        const auto& layer = stored[n];
        if (!layer) {
            continue;
        }
        if (!started) {
            if (!composite.start(*layer)) {
                return std::nullopt;
            }
            started = true;
        } else if (l.mask.empty() || lower(l.mask) == lower(l.texture)) {
            composite.draw(*layer);
        } else if (const auto& mask = stored[static_cast<std::size_t>(maskOf[n])]) {
            composite.drawThroughMask(*layer, *mask, l.amount);
        }
    }
    if (!started) {
        return std::nullopt;
    }
    if (alpha != CompositeAlpha::None) {
        if (const auto& cut = stored[static_cast<std::size_t>(maskOf.front())]) {
            composite.cutByAlpha(*cut);
        }
    }
    if (alpha == CompositeAlpha::Rgba) {
        return Image{width, height, composite.rgba()};
    }
    auto bytes = composite.dxt1();
    try {
        Image image{width, height, sg::decodeRgba(bytes, width, height, kDxt1)};
        image.blockFormat = kDxt1;
        image.blockLevels.push_back(std::move(bytes));
        return image;
    } catch (const std::exception& ex) {
        assets_.warnings.push_back(std::string("composite: ") + ex.what());
        return std::nullopt;
    }
}

int SceneBuilder::layeredMaterial(const std::string& name, const std::string& material, const std::vector<std::string>& under,
                                  const std::vector<std::string>& over, std::size_t skinLayers) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int base = this->material(material);
    if (base < 0) {
        return -1;
    }
    Material m = scene_.materials[static_cast<std::size_t>(base)];
    m.name = name;
    if (const auto texture = baseTextures_.find(lower(material)); texture != baseTextures_.end()) {
        const std::string own = under.empty() && faceStandIn_ ? faceSkin(texture->second, material) : texture->second;
        if (own.empty()) {
            return addMaterial(key, std::move(m));
        }
        std::vector<ImageLayer> layers;
        for (const auto& t : under) {
            layers.push_back({t, {}, 255});
        }
        layers.push_back({own, {}, 255});
        for (const auto& t : over) {
            layers.push_back({t, {}, 255});
        }
        // A face keeps its whole skin, and a see-through material needs its alpha for itself.
        const bool skinMask = skinInComposites() && skinLayers > 0 && m.skin != SkinCover::Whole && m.alpha == AlphaMode::Opaque;
        if (const int composite = layeredImage(layers, skinMask ? std::min(skinLayers, under.size()) : 0); composite >= 0) {
            m.image = composite;
            if (skinMask) {
                m.skin = SkinCover::ByAlpha;
            }
        }
    }
    return addMaterial(key, std::move(m));
}

int SceneBuilder::compositeMaterial(const std::string& name, const std::string& material, const std::vector<std::string>& textures,
                                    std::size_t skinLayers, std::string_view asType) {
    const std::string key = lower(name);
    if (const auto it = materials_.find(key); it != materials_.end()) {
        return it->second;
    }
    const int base = this->material(material, false, asType);
    if (base < 0) {
        return -1;
    }
    Material m = scene_.materials[static_cast<std::size_t>(base)];
    m.name = name;
    std::vector<ImageLayer> layers;
    for (const auto& t : textures) {
        layers.push_back({t, {}, 255});
    }
    const bool skinMask = skinInComposites() && skinLayers > 0 && m.skin != SkinCover::Whole && m.alpha == AlphaMode::Opaque;
    if (const int composite = layeredImage(layers, skinMask ? std::min(skinLayers, textures.size()) : 0); composite >= 0) {
        m.image = composite;
        if (skinMask) {
            m.skin = SkinCover::ByAlpha;
        }
    }
    return addMaterial(key, std::move(m));
}

std::vector<std::string> SceneBuilder::imageKeys() const {
    std::vector<std::string> keys(scene_.images.size());
    for (const auto& [key, index] : images_) {
        if (index >= 0 && static_cast<std::size_t>(index) < keys.size()) {
            keys[static_cast<std::size_t>(index)] = key;
        }
    }
    return keys;
}

int SceneBuilder::addImage(Image image) {
    scene_.images.push_back(std::move(image));
    return static_cast<int>(scene_.images.size() - 1);
}

int SceneBuilder::addMaterial(const std::string& key, Material m) {
    scene_.materials.push_back(std::move(m));
    return materials_[key] = static_cast<int>(scene_.materials.size() - 1);
}

namespace {

// Moves a mesh group's vertices by its joints' `moves`. Each follows up to four joints (three weights
// stored, the fourth what is left), one without a joint goes to `place`. Tangents keep their length,
// as in the game's vertex shader.
void moveByJoints(const sg::Mesh& mesh, const sg::ElementLink& link, const sg::Group& group, const std::vector<Transform>& moves, const Transform& place,
                  std::vector<float>& positions, std::vector<float>& normals, std::vector<float>& tangents) {
    const std::size_t vertices = positions.size() / 3;
    const sg::Element* indices = mesh.find(link, sg::kBlendIndices);
    const sg::Element* weightElement = mesh.find(link, sg::kBlendWeights);
    if (indices == nullptr || weightElement == nullptr || group.bones.empty() || indices->data.size() < vertices * 4 ||
        !link.aliases[0].empty()) {
        return;
    }
    const std::vector<float> weights = sg::floats(*weightElement);
    const std::size_t perVertex = weights.size() / std::max<std::size_t>(vertices, 1);
    const bool withNormals = normals.size() == positions.size();
    const bool withTangents = tangents.size() == positions.size();
    for (std::size_t v = 0; v < vertices; ++v) {
        float p[3] = {0, 0, 0}, n[3] = {0, 0, 0}, t[3] = {0, 0, 0}, used = 0, left = 1;
        for (std::size_t k = 0; k < 4; ++k) {
            const std::uint8_t b = indices->data[v * 4 + k];
            float w = k < perVertex ? weights[v * perVertex + k] : left;
            left -= k < perVertex ? w : 0;
            if (b == 0xFF || b >= moves.size() || w <= 0) {
                continue;
            }
            float q[3] = {positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2]};
            moves[b].apply(q, true);
            for (int i = 0; i < 3; ++i) {
                p[i] += w * q[i];
            }
            if (withNormals) {
                float m[3] = {normals[v * 3], normals[v * 3 + 1], normals[v * 3 + 2]};
                moves[b].apply(m, false);
                for (int i = 0; i < 3; ++i) {
                    n[i] += w * m[i];
                }
            }
            if (withTangents) {
                float m[3] = {tangents[v * 3], tangents[v * 3 + 1], tangents[v * 3 + 2]};
                moves[b].apply(m, false);
                for (int i = 0; i < 3; ++i) {
                    t[i] += w * m[i];
                }
            }
            used += w;
        }
        if (used <= 0) {
            place.apply(&positions[v * 3], true);
            if (withNormals) {
                place.apply(&normals[v * 3], false);
            }
            if (withTangents) {
                place.apply(&tangents[v * 3], false);
            }
            continue;
        }
        for (int i = 0; i < 3; ++i) {
            positions[v * 3 + i] = p[i] / used;
        }
        if (withNormals) {
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 0) {
                for (int i = 0; i < 3; ++i) {
                    normals[v * 3 + i] = n[i] / len;
                }
            }
        }
        if (withTangents) {
            for (int i = 0; i < 3; ++i) {
                tangents[v * 3 + i] = t[i] / used;
            }
        }
    }
}

// Places a skinned mesh group by its joints alone, wherever its shape node sits. False, with nothing
// moved, for a group that isn't skinned or that `place` puts in the same spot.
bool placeByJoints(const sg::Mesh& mesh, const sg::ElementLink& link, const sg::Group& group, const std::map<int, std::string>& joints,
                   const Pose& pose, const Transform& place, std::vector<float>& positions, std::vector<float>& normals,
                   std::vector<float>& tangents) {
    constexpr float kSame = 1e-5f;
    const std::size_t vertices = positions.size() / 3;
    const sg::Element* indices = mesh.find(link, sg::kBlendIndices);
    if (indices == nullptr || mesh.find(link, sg::kBlendWeights) == nullptr || indices->data.size() < vertices * 4 || !link.aliases[0].empty()) {
        return false;
    }
    std::vector<Transform> moves(group.bones.size(), place);
    bool differs = false;
    for (std::size_t b = 0; b < group.bones.size(); ++b) {
        const std::uint16_t j = group.bones[b];
        const auto name = joints.find(j);
        const auto at = name != joints.end() && j < mesh.inverseBinds.size() ? pose.find(name->second) : pose.end();
        if (at != pose.end()) {
            const auto& inverse = mesh.inverseBinds[j];
            moves[b] = at->second * Transform::of(inverse.translation, inverse.rotation);
            differs = differs || !std::ranges::equal(moves[b].m, place.m, [](float x, float y) { return std::fabs(x - y) <= kSame; });
        }
    }
    if (differs) {
        moveByJoints(mesh, link, group, moves, place, positions, normals, tangents);
    }
    return differs;
}

// Gives a mesh group's vertices their morphs (see Primitive::morphs): each stream's deltas, one per
// vertex of the link, and the morph its target index names among the model's morph pairs, added to
// `morphs` as needed. An empty pair, or an index past the pairs, takes none. Nothing when the link
// has no target indices or position deltas, or the morphs would number more than a byte holds.
void morphData(const sg::Mesh& mesh, const sg::ElementLink& link, std::vector<MorphName>& morphs, Primitive& p) {
    const std::size_t vertices = p.positions.size() / 3;
    const sg::Element* indices = mesh.find(link, sg::kMorphIndices);
    if (indices == nullptr || indices->data.size() < vertices * Primitive::kFileMorphStreams) {
        return;
    }
    std::array<const sg::Element*, Primitive::kFileMorphStreams> positions{}, normals{};
    bool any = false;
    for (const std::uint16_t i : link.elements) {
        const sg::Element* e = i < mesh.elements.size() ? &mesh.elements[i] : nullptr;
        if (e == nullptr || e->stream >= Primitive::kFileMorphStreams || e->blockFormat != 2 || e->data.size() < vertices * 3 * sizeof(float)) {
            continue;
        }
        if (e->identity == sg::kPositionDeltas) {
            positions[e->stream] = e;
            any = true;
        } else if (e->identity == sg::kNormalDeltas) {
            normals[e->stream] = e;
        }
    }
    if (!any) {
        return;
    }
    // The slot of each of the model's pairs among the mesh's morphs.
    std::vector<std::uint8_t> slots(mesh.morphs.size(), Primitive::kNoMorph);
    for (std::size_t m = 0; m < mesh.morphs.size(); ++m) {
        MorphName name{lower(mesh.morphs[m].group), lower(mesh.morphs[m].name)};
        if (name.group.empty() && name.name.empty()) {
            continue;
        }
        auto at = std::find(morphs.begin(), morphs.end(), name);
        if (at == morphs.end()) {
            if (morphs.size() >= Primitive::kNoMorph) {
                return;
            }
            at = morphs.insert(morphs.end(), std::move(name));
        }
        slots[m] = static_cast<std::uint8_t>(at - morphs.begin());
    }
    const auto delta = [&](const sg::Element* e, std::size_t v, float* out) {
        if (e != nullptr) {
            std::memcpy(out, e->data.data() + v * 3 * sizeof(float), 3 * sizeof(float));
            for (int k = 0; k < 3; ++k) {
                out[k] = std::isfinite(out[k]) ? out[k] : 0.0f;
            }
        }
    };
    p.positionDeltas.assign(vertices * Primitive::kMorphStreams * 3, 0.0f);
    p.normalDeltas.assign(vertices * Primitive::kMorphStreams * 3, 0.0f);
    p.morphs.assign(vertices * Primitive::kMorphStreams, Primitive::kNoMorph);
    for (std::size_t v = 0; v < vertices; ++v) {
        for (std::size_t k = 0; k < Primitive::kFileMorphStreams; ++k) {
            const std::size_t at = v * Primitive::kMorphStreams + k;
            const std::uint8_t pair = indices->data[v * Primitive::kFileMorphStreams + k];
            if (positions[k] == nullptr || pair >= slots.size() || slots[pair] == Primitive::kNoMorph) {
                continue;
            }
            p.morphs[at] = slots[pair];
            delta(positions[k], v, &p.positionDeltas[at * 3]);
            delta(normals[k], v, &p.normalDeltas[at * 3]);
        }
    }
}

// The mesh's skin entry for a joint with this inverse bind at `placement`, added when missing. -1 when
// the skin is full.
int skinEntry(const std::string& joint, const Transform& inverseBind, const Transform& placement, const std::map<std::string, Transform>& rests,
              std::vector<SkinJoint>& skin, int holderJoint = -1) {
    for (std::size_t i = 0; i < skin.size(); ++i) {
        if (skin[i].joint == joint && skin[i].holderJoint == holderJoint && skin[i].inverseBind.m == inverseBind.m && skin[i].placement.m == placement.m) {
            return static_cast<int>(i);
        }
    }
    if (skin.size() >= 255) {
        return -1;
    }
    const auto rest = rests.find(joint);
    skin.push_back({joint, inverseBind, placement, rest != rests.end() ? std::optional(rest->second) : std::nullopt, holderJoint});
    return static_cast<int>(skin.size() - 1);
}

// Whether a joint of a mesh is one of what holds the model: a model without a root joint (number 0) is
// no skeleton, and the game then takes the joints it lacks from the skeleton it hangs in.
bool isHolderJoint(int joint, const std::map<int, std::string>& joints) {
    return !joints.contains(0) && !joints.contains(joint);
}

bool followsHolderJoint(const sg::Mesh& mesh, const sg::ElementLink& link, const sg::Group& group, const std::map<int, std::string>& joints) {
    const sg::Element* indices = mesh.find(link, sg::kBlendIndices);
    if (indices == nullptr || mesh.find(link, sg::kBlendWeights) == nullptr) {
        return false;
    }
    return std::ranges::any_of(indices->data, [&](std::uint8_t b) {
        return b < group.bones.size() && group.bones[b] < mesh.inverseBinds.size() && isHolderJoint(group.bones[b], joints);
    });
}

// Gives a mesh group's vertices their joints and weights for skinning when drawn: up to four joints
// each (three weights stored, the fourth what is left), as entries of the mesh's skin (`skin`,
// added to as needed). Joints of what holds the model are entries by their number (see
// SkinJoint::holderJoint). Weights of other joints the model doesn't name are dropped and the rest scaled up
// to one. A vertex left without any follows no joint and goes to `placement`, where the group's
// shape sits. Returns false (and adds nothing) when the group has no skinning data. A link that reaches
// its positions through aliases is skinned only when its blend data holds one entry per vertex, as
// the faces of NPCs kept in the object packages do (the Therapist's). `severalJoints` is also set for
// vertices with several joints that follow only one.
bool skinData(const sg::Mesh& mesh, const sg::ElementLink& link, const sg::Group& group, const std::map<int, std::string>& joints,
              const std::map<std::string, Transform>& rests, const Transform& placement, std::vector<SkinJoint>& skin,
              Primitive& p, bool& severalJoints) {
    const std::size_t vertices = p.positions.size() / 3;
    const sg::Element* indices = mesh.find(link, sg::kBlendIndices);
    const sg::Element* weightElement = mesh.find(link, sg::kBlendWeights);
    if (indices == nullptr || weightElement == nullptr || group.bones.empty() || indices->data.size() < vertices * 4 ||
        (!link.aliases[0].empty() && indices->data.size() != vertices * 4)) {
        return false;
    }
    const std::vector<float> weights = sg::floats(*weightElement);
    const std::size_t perVertex = weights.size() / std::max<std::size_t>(vertices, 1);
    // The group's joints as skin entries.
    std::vector<int> entries(group.bones.size(), -1);
    for (std::size_t b = 0; b < group.bones.size(); ++b) {
        const std::uint16_t j = group.bones[b];
        const auto name = joints.find(j);
        if (j < mesh.inverseBinds.size() && name != joints.end()) {
            const auto& inverse = mesh.inverseBinds[j];
            entries[b] = skinEntry(name->second, Transform::of(inverse.translation, inverse.rotation), Transform{}, rests, skin);
        } else if (j < mesh.inverseBinds.size() && isHolderJoint(j, joints)) {
            const auto& inverse = mesh.inverseBinds[j];
            entries[b] = skinEntry("", Transform::of(inverse.translation, inverse.rotation), placement, rests, skin, j);
        }
    }
    p.joints.assign(vertices * 4, 255);
    p.weights.assign(vertices * 4, 0.0f);
    const bool firstJointOnly = modelDetail().firstJointOnly;
    for (std::size_t v = 0; v < vertices; ++v) {
        float used = 0, left = 1;
        for (std::size_t k = 0; k < 4; ++k) {
            const std::uint8_t b = indices->data[v * 4 + k];
            const float w = k < perVertex ? weights[v * perVertex + k] : left;
            left -= k < perVertex ? w : 0;
            if (b == 0xFF || b >= entries.size() || entries[b] < 0 || w <= 0) {
                continue;
            }
            if (used > 0) {
                severalJoints = true;
                if (firstJointOnly) {
                    break;
                }
            }
            p.joints[v * 4 + k] = static_cast<std::uint8_t>(entries[b]);
            p.weights[v * 4 + k] = w;
            used += w;
        }
        if (used > 0) {
            for (std::size_t k = 0; k < 4; ++k) {
                p.weights[v * 4 + k] /= used;
            }
        } else if (const int none = skinEntry("", Transform{}, placement, rests, skin); none >= 0) {
            p.joints[v * 4] = static_cast<std::uint8_t>(none);
            p.weights[v * 4] = 1;
        }
    }
    return true;
}

// Skins a group without skinning data wholly to `node`, the joint that holds its shape, so it moves
// as that joint does (a held snack bag's root_rot, a school bus's seats under its body_rot). Its
// vertices stay in the shape's own space, which sits at `fromNode` from the joint. Returns false (and
// adds nothing) when the mesh's skin is full.
bool skinToNode(const std::string& node, const Transform& fromNode, std::vector<SkinJoint>& skin, Primitive& p) {
    auto at = std::find_if(skin.begin(), skin.end(), [&](const SkinJoint& s) {
        return s.joint == node && s.inverseBind.m == fromNode.m && s.placement.m == Transform{}.m && !s.rest;
    });
    if (at == skin.end()) {
        if (skin.size() >= 255) {
            return false;
        }
        at = skin.insert(skin.end(), SkinJoint{node, fromNode, Transform{}, std::nullopt, -1});
    }
    const std::size_t vertices = p.positions.size() / 3;
    p.joints.assign(vertices * 4, 255);
    p.weights.assign(vertices * 4, 0.0f);
    for (std::size_t v = 0; v < vertices; ++v) {
        p.joints[v * 4] = static_cast<std::uint8_t>(at - skin.begin());
        p.weights[v * 4] = 1;
    }
    return true;
}

} // namespace

std::optional<std::pair<std::array<float, 3>, std::array<float, 3>>> SceneBuilder::modelBox(const std::string& name) {
    const auto model = readModelShapes(name, nullptr, name, nullptr);
    if (!model) {
        return std::nullopt;
    }
    constexpr float kHuge = std::numeric_limits<float>::max();
    std::array<float, 3> low{kHuge, kHuge, kHuge}, high{-kHuge, -kHuge, -kHuge};
    for (const auto& placed : model->shapes) {
        const sg::Shape& shape = placed.shape;
        for (const auto& [item, data] : drawnMeshes(shape, name, nullptr)) {
            for (const auto& group : data.groups) {
                if (group.link >= data.links.size()) {
                    continue;
                }
                const auto positions = sg::vertexFloats(data, data.links[group.link], sg::kPositions);
                for (std::size_t v = 0; v + 2 < positions.size(); v += 3) {
                    float p[3] = {positions[v], positions[v + 1], positions[v + 2]};
                    placed.place.apply(p, true);
                    for (std::size_t k = 0; k < 3; ++k) {
                        low[k] = std::min(low[k], p[k]);
                        high[k] = std::max(high[k], p[k]);
                    }
                }
            }
        }
    }
    if (low[0] > high[0]) {
        return std::nullopt;
    }
    return std::pair{low, high};
}

int SceneBuilder::buildModel(const std::string& name, const std::vector<sg::MaterialOverride>& overrides, const Pose* pose,
                             bool skinned, const Pose* places, const std::string& boneKey, const MeshEdit* edit,
                             const sg::Link* at, bool hair) {
    const auto model = readModelShapes(name, places, boneKey, at);
    if (!model) {
        return -1;
    }
    const ModelRequest request{name, overrides, pose, skinned, hair};
    bool skinnedGroups = false, severalJoints = false;
    // Read first, so that a mesh built while the option changes counts as built at the old detail.
    const ModelDetail detail = modelDetail();
    auto mesh = buildMesh(request, *model, edit, {}, skinnedGroups, severalJoints);
    if (!mesh) {
        return -1;
    }
    if (!skinnedGroups && model->shapeJoints.size() == 1 && !model->shapeJoints.begin()->empty()) {
        followJoints_.try_emplace(boneKey.empty() ? lower(name) : boneKey, *model->shapeJoints.begin());
    }
    std::vector<sg::Shape> levels;
    if (edit == nullptr) {
        for (const auto& s : model->shapes) {
            auto& l = levels.emplace_back();
            l.geometryNodes.resize(s.shape.geometryNodes.size());
            l.detailLevels = s.shape.detailLevels;
        }
    } else if (edit->coarse) {
        auto& l = levels.emplace_back();
        l.geometryNodes.resize(2);
        l.detailLevels = {0, kCoarseLevel};
    }
    const bool severalLevels = std::ranges::any_of(levels, [](const sg::Shape& s) {
        return std::ranges::adjacent_find(s.detailLevels, std::not_equal_to{}) != s.detailLevels.end();
    });
    if (pose == nullptr && (severalLevels || severalJoints)) {
        auto recipe = std::make_shared<ModelRecipe>();
        recipe->name = name;
        recipe->overrides = overrides;
        if (edit != nullptr) {
            recipe->edit = *edit;
        }
        if (at != nullptr) {
            recipe->at = *at;
        }
        if (places != nullptr) {
            recipe->places = *places;
        }
        recipe->character = assets_.characterNow();
        recipe->skinned = skinned;
        recipe->hair = hair;
        recipe->drawShadows = drawShadows_;
        recipe->shapes = std::move(levels);
        recipe->severalJoints = severalJoints;
        recipe->detail = detail;
        recipe->primitives = mesh->primitives.size();
        mesh->recipe = std::move(recipe);
    }
    scene_.meshes.push_back(std::move(*mesh));
    return static_cast<int>(scene_.meshes.size() - 1);
}

bool ModelRecipe::looksDifferent(const ModelDetail& now) const {
    if (severalJoints && now.firstJointOnly != detail.firstJointOnly) {
        return true;
    }
    return std::ranges::any_of(shapes, [&](const sg::Shape& s) { return detailsToTry(s, now.level) != detailsToTry(s, detail.level); });
}

bool ModelRecipe::drawnCoarse() const {
    const auto tried = shapes.empty() ? std::vector<std::uint32_t>{} : detailsToTry(shapes.front(), detail.level);
    return !tried.empty() && tried.front() >= kCoarseLevel;
}

std::optional<Mesh> SceneBuilder::remade(const Mesh& old, const std::vector<Material>& materials) {
    if (!old.recipe || old.primitives.size() < old.recipe->primitives) {
        return std::nullopt;
    }
    const ModelRecipe& recipe = *old.recipe;
    const Assets::CharacterInUse inUse(assets_, recipe.character);
    const auto model = readModelShapes(recipe.name, recipe.places ? &*recipe.places : nullptr, {}, recipe.at ? &*recipe.at : nullptr);
    if (!model) {
        return std::nullopt;
    }
    drawShadows_ = recipe.drawShadows;
    const ModelRequest request{recipe.name, recipe.overrides, nullptr, recipe.skinned, recipe.hair, &old, &materials};
    const ModelDetail detail = modelDetail();
    Mesh start;
    start.skin = old.skin;
    start.morphs = old.morphs;
    bool skinnedGroups = false, severalJoints = false;
    auto mesh = buildMesh(request, *model, recipe.edit ? &*recipe.edit : nullptr, std::move(start), skinnedGroups, severalJoints);
    if (!mesh) {
        return std::nullopt;
    }
    if (recipe.skinned && !recipe.hair) {
        smoothSimSurfaces(*mesh, materials, recipe.edit.has_value());
    }
    mesh->name = old.name;
    auto next = std::make_shared<ModelRecipe>(recipe);
    next->detail = detail;
    next->severalJoints = recipe.severalJoints || severalJoints;
    next->primitives = mesh->primitives.size();
    mesh->recipe = std::move(next);
    mesh->primitives.insert(mesh->primitives.end(), old.primitives.begin() + static_cast<std::ptrdiff_t>(recipe.primitives), old.primitives.end());
    return mesh;
}

std::optional<Mesh> SceneBuilder::buildMesh(const ModelRequest& request, const ModelShapes& model, const MeshEdit* edit, Mesh mesh,
                                            bool& skinnedGroups, bool& severalJoints) {
    const std::string& name = request.name;
    mesh.name = name;
    mesh.pickRead = true;
    for (const auto& placed : model.shapes) {
        bool picked = false;  // the game tests one mesh per shape, its first
        const sg::Shape& shape = placed.shape;
        for (const auto& [item, data] : drawnMeshes(shape, name, edit)) {
            // A mirror's bounding box only bounds its reflection and isn't drawn.
            if (lower(shape.geometryNodes[item]).find("boundingbox") != std::string::npos) {
                continue;
            }
            for (const auto& group : data.groups) {
                if (auto p = groupPrimitive(request, model, placed, data, group, mesh, severalJoints)) {
                    skinnedGroups = skinnedGroups || !group.bones.empty();
                    p->shape = static_cast<int>(&placed - model.shapes.data());
                    mesh.primitives.push_back(std::move(*p));
                }
            }
            if (!picked) {
                picked = true;
                std::optional<sg::Mesh> first;
                const bool coarse = item != 0 || (edit != nullptr && edit->coarse && modelDetail().level >= kCoarseLevel);
                if (coarse && data.bounds.indices.empty() && data.hulls.empty()) {
                    first = readShapeMesh(shape, 0, name, nullptr);
                }
                const bool byFirst = first && (!first->bounds.indices.empty() || !first->hulls.empty());
                const sg::Mesh& clicked = byFirst ? *first : data;
                mesh.pickRead = mesh.pickRead && clicked.hullsRead;
                addPickMeshes(request, model, placed, clicked, mesh);
            }
        }
    }
    if (!mesh.pickRead) {
        mesh.pick.clear();
    }
    // A model with nothing drawn is still built while it can be clicked: a fire's box, whose
    // material draws nothing, is what a Sim clicks to put the fire out.
    if (mesh.primitives.empty() && mesh.pick.empty()) {
        return std::nullopt;
    }
    return mesh;
}

// A model's shapes, each with where it sits in the model, and its joints. Effects name a shape
// itself (e.g. "..._shpe"), drawn where the effect places it. A model whose tree places no shape
// draws the first shape it links to, untransformed. The model's bones are kept for bone() as
// `boneKey` (its name when empty). None, counted as missing, when no shape can be read.
std::optional<SceneBuilder::ModelShapes> SceneBuilder::readModelShapes(const std::string& name, const Pose* places, const std::string& boneKey,
                                                                      const sg::Link* at) {
    const auto cres = at != nullptr ? assets_.byKey(*at) : assets_.byName(kCres, name + "_cres");
    ModelShapes model;
    sg::ResourceNode tree;
    if (!cres) {
        const auto shpe = assets_.byName(kShpe, name);
        if (!shpe) {
            ++missingModels;
            return std::nullopt;
        }
        try {
            model.shapes.push_back({readShape(*shpe), Transform{}, {}});
        } catch (const std::exception& ex) {
            assets_.warnings.push_back("shape " + name + ": " + ex.what());
            ++missingModels;
            return std::nullopt;
        }
    } else {
        try {
            tree = sg::parseResourceNode(*cres);
        } catch (const std::exception& ex) {
            assets_.warnings.push_back("model " + name + ": " + ex.what());
            ++missingModels;
            return std::nullopt;
        }
    }
    for (const auto& n : tree.nodes) {
        if ((n.kind == sg::SceneNode::Kind::Transform || n.kind == sg::SceneNode::Kind::ShapeRef) && n.joint >= 0 &&
            n.joint < 0x7FFFFFFF) {
            model.joints.emplace(n.joint, lower(n.name));
            model.rests.try_emplace(lower(n.name), Transform::of(n.translation, n.rotation));
        }
    }
    std::vector<Transform> world(tree.nodes.size());
    std::vector<bool> seen(tree.nodes.size(), false);
    std::map<std::string, Transform> jointPlaces;  // where each named node sits in the model
    auto walk = [&](auto&& self, std::uint32_t index, const Transform& parent, const std::string& under,
                    int depth) -> void {
        if (index >= tree.nodes.size() || seen[index] || depth > 64) {
            return;
        }
        seen[index] = true;
        const auto& node = tree.nodes[index];
        const Transform rest = Transform::of(node.translation, node.rotation);
        const Transform* placed = nullptr;
        // A saved place goes to the node of that name, shape nodes too, as the game restores them.
        if (places != nullptr && (node.kind == sg::SceneNode::Kind::Transform || node.kind == sg::SceneNode::Kind::ShapeRef)) {
            const auto found = places->find(lower(node.name));
            placed = found != places->end() ? &found->second : nullptr;
        }
        world[index] = parent * (placed != nullptr ? *placed : rest);
        if (node.joint >= 0 && node.joint < 0x7FFFFFFF && !node.name.empty()) {
            model.places.insert_or_assign(lower(node.name), world[index]);
        }
        // A named shape node is a joint itself, which its shapes follow.
        const std::string next = (node.kind == sg::SceneNode::Kind::Transform || node.kind == sg::SceneNode::Kind::ShapeRef) &&
                                         !node.name.empty()
                                     ? lower(node.name)
                                     : under;
        if (next != under) {
            jointPlaces.insert_or_assign(next, world[index]);
        }
        if (node.kind == sg::SceneNode::Kind::ShapeRef) {
            const auto joint = jointPlaces.find(next);
            const Transform fromNode = joint != jointPlaces.end() ? joint->second.rigidInverse() * world[index] : Transform{};
            if (!node.shapeLinks.empty()) {
                model.shapeJoints.insert(next);
            }
            for (const auto l : node.shapeLinks) {
                if (l < tree.container.links.size() && tree.container.links[l].type == kShpe) {
                    if (const auto data = assets_.byKey(tree.container.links[l])) {
                        try {
                            model.shapes.push_back({readShape(*data), world[index], next, fromNode});
                            model.shapes.back().block = static_cast<int>(index);
                        } catch (const std::exception& ex) {
                            diag::warnOnce(std::string("models: a shape that can't be read is left out: ") + ex.what());
                        }
                    }
                }
            }
        }
        for (const auto c : node.children) {
            self(self, c, world[index], next, depth + 1);
        }
    };
    if (!tree.nodes.empty()) {
        walk(walk, 0, Transform{}, {}, 0);
        // Nodes the root didn't reach: start from those no node lists as a child.
        std::vector<bool> isChild(tree.nodes.size(), false);
        for (const auto& n : tree.nodes) {
            for (const auto c : n.children) {
                if (c < isChild.size()) {
                    isChild[c] = true;
                }
            }
        }
        for (std::uint32_t i = 0; i < tree.nodes.size(); ++i) {
            if (!seen[i] && !isChild[i]) {
                walk(walk, i, Transform{}, {}, 0);
            }
        }
        // A mirror camera's plane moves with its glass node into the model.
        for (const auto& n : tree.nodes) {
            if (!n.reflection || n.reflection->glass >= tree.nodes.size() || !seen[n.reflection->glass]) {
                continue;
            }
            const auto& [a, b, c, d] = n.reflection->plane;
            const Transform& glassAt = world[n.reflection->glass];
            float normal[3] = {a, b, c}, point[3] = {-d * a, -d * b, -d * c};
            glassAt.apply(normal, false);
            glassAt.apply(point, true);
            const std::array<float, 4> plane{normal[0], normal[1], normal[2], -(normal[0] * point[0] + normal[1] * point[1] + normal[2] * point[2])};
            for (auto& s : model.shapes) {
                if (s.block == static_cast<int>(n.reflection->glass)) {
                    s.mirrorPlane = plane;
                }
            }
        }
        auto& bones = bones_[boneKey.empty() ? lower(name) : boneKey];
        for (std::uint32_t i = 0; i < tree.nodes.size(); ++i) {
            if (seen[i] && !tree.nodes[i].name.empty()) {
                bones.try_emplace(lower(tree.nodes[i].name), world[i]);
            }
        }
    }
    if (model.shapes.empty()) {
        for (const auto& link : tree.container.links) {
            if (link.type == kShpe) {
                if (const auto data = assets_.byKey(link)) {
                    try {
                        model.shapes.push_back({readShape(*data), Transform{}, {}});
                        break;
                    } catch (const std::exception& ex) {
                        diag::warnOnce(std::string("models: a shape that can't be read is left out: ") + ex.what());
                    }
                }
            }
        }
    }
    if (model.shapes.empty()) {
        ++missingModels;
        return std::nullopt;
    }
    return model;
}

std::vector<sg::Mesh::Morph> SceneBuilder::savedMorphNames(const std::string& name) {
    std::vector<sg::Mesh::Morph> out;
    std::string boneKey;
    const auto model = readModelShapes(name, nullptr, boneKey, nullptr);
    if (!model) {
        return out;
    }
    for (const auto& placed : model->shapes) {
        const sg::Shape& shape = placed.shape;
        for (std::size_t item = 0; item < shape.geometryNodes.size(); ++item) {
            if (const auto data = readShapeMesh(shape, item, name, nullptr)) {
                for (const auto& m : data->morphs) {
                    if (std::none_of(out.begin(), out.end(), [&](const sg::Mesh::Morph& o) { return o.group == m.group && o.name == m.name; })) {
                        out.push_back(m);
                    }
                }
            }
        }
    }
    return out;
}

sg::Shape SceneBuilder::readShape(std::span<const std::uint8_t> data) {
    auto shape = sg::parseShape(data);
    for (const std::uint32_t level : twinLevels(shape)) {
        auto twin = simplerNodeName(shape.geometryNodes.front(), level);
        if (!twin.empty() && assets_.byName(kGmnd, twin)) {
            shape.geometryNodes.push_back(std::move(twin));
            shape.geometryLinks.emplace_back();
            shape.detailLevels.push_back(level);
        }
    }
    return shape;
}

std::vector<std::pair<std::size_t, sg::Mesh>> SceneBuilder::drawnMeshes(const sg::Shape& shape, const std::string& name, const MeshEdit* edit) {
    std::vector<std::pair<std::size_t, sg::Mesh>> out;
    if (edit != nullptr && edit->coarse && modelDetail().level >= kCoarseLevel && !shape.geometryNodes.empty()) {
        try {
            if (auto coarse = edit->coarse()) {
                out.emplace_back(0, std::move(*coarse));
                return out;
            }
        } catch (const std::exception& ex) {
            diag::warnOnce("models: a changed model's simpler mesh can't be read: " + std::string(ex.what()));
        }
    }
    for (const std::uint32_t level : detailsToTry(shape, edit != nullptr ? 0 : modelDetail().level)) {
        for (std::size_t item = 0; item < shape.geometryNodes.size(); ++item) {
            if (detailOf(shape, item) != level) {
                continue;
            }
            if (auto data = readShapeMesh(shape, item, name, edit)) {
                out.emplace_back(item, std::move(*data));
            }
        }
        if (!out.empty()) {
            break;
        }
    }
    return out;
}

// The mesh of a shape's geometry node `item`, with `edit` applied. None when it is missing or can't
// be read.
std::optional<sg::Mesh> SceneBuilder::readShapeMesh(const sg::Shape& shape, std::size_t item, const std::string& name, const MeshEdit* edit) {
    const std::string& nodeName = shape.geometryNodes[item];
    const auto linked = item < shape.geometryLinks.size() ? shape.geometryLinks[item] : std::nullopt;
    const auto gmnd = !linked                                  ? assets_.byName(kGmnd, nodeName)
                      : *linked < shape.container.links.size() ? assets_.byKey(shape.container.links[*linked])
                                                               : std::nullopt;
    if (!gmnd) {
        return std::nullopt;
    }
    std::optional<sg::Mesh> data;
    try {
        for (const auto& link : sg::parseContainer(*gmnd).links) {
            if (link.type == kGmdc) {
                if (const auto bytes = assets_.byKey(link)) {
                    data = sg::parseMesh(*bytes);
                    if (edit != nullptr && edit->apply) {
                        edit->apply(*data);
                    }
                }
            }
        }
    } catch (const std::exception& ex) {
        assets_.warnings.push_back("mesh of " + name + ": " + ex.what());
    }
    if (data) {
        try {
            data->noShadow = sg::noShadowGroups(*gmnd);
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("models: a geometry node's lists that can't be read are left out: ") + ex.what());
        }
    }
    return data;
}

// A few models have a group at one level of detail only. It takes the material of a group with the same
// material name.
static std::optional<int> keptMaterial(const Mesh& old, const std::vector<Material>& materials, const std::vector<sg::MaterialOverride>& overrides,
                                       int shape, const std::string& group, const std::string& name) {
    const auto of = [&](const std::string& other) -> std::optional<int> {
        const auto p = std::ranges::find_if(old.primitives, [&](const Primitive& q) { return q.shape == shape && q.group == other; });
        return p != old.primitives.end() ? std::optional(p->material) : std::nullopt;
    };
    if (const auto own = of(group)) {
        return own;
    }
    const std::string low = lower(name);
    for (const auto& o : overrides) {
        if (lower(o.material) == low) {
            if (const auto same = of(lower(o.group))) {
                return same;
            }
        }
    }
    const auto named = std::ranges::find_if(materials, [&](const Material& m) { return lower(m.name) == low; });
    return named != materials.end() ? std::optional(static_cast<int>(named - materials.begin())) : std::nullopt;
}

// One mesh group drawn with the material its shape or the request's overrides give it, posed,
// morphed or skinned as asked and placed in the model. Morphs and skin joints it needs are added
// to `mesh`. None for a group not drawn.
std::optional<Primitive> SceneBuilder::groupPrimitive(const ModelRequest& request, const ModelShapes& model, const ModelShape& placed,
                                                      const sg::Mesh& data, const sg::Group& group, Mesh& mesh, bool& severalJoints) {
    const sg::Shape& shape = placed.shape;
    const Transform& xf = placed.place;
    const std::string lowGroup = lower(group.name);
    const auto part = std::find_if(shape.parts.begin(), shape.parts.end(), [&](const sg::ShapePart& p) { return lower(p.group) == lowGroup; });
    // A part set may give a material to a group its shape doesn't list, as many custom hairs do for
    // their strands.
    const auto& overrides = request.overrides;
    const auto named = std::find_if(overrides.rbegin(), overrides.rend(), [&](const sg::MaterialOverride& o) { return lower(o.group) == lowGroup; });
    if ((part == shape.parts.end() && named == overrides.rend()) || (!drawShadows_ && isWallShadowGroup(lowGroup)) ||
        group.primitive != sg::kTriangleList || group.link >= data.links.size() || group.indices.empty()) {
        return std::nullopt;
    }
    std::string materialName = named != overrides.rend() ? named->material : part->material;
    std::optional<int> kept;
    if (request.old != nullptr) {
        kept = keptMaterial(*request.old, *request.materials, overrides, static_cast<int>(&placed - model.shapes.data()), lowGroup, materialName);
        if (!kept) {
            return std::nullopt;
        }
    }
    int found = kept ? *kept : material(materialName, request.hair);
    // Not in the original game: an object whose recolour is gone from Downloads shows its usual colour.
    if (!kept && found < 0 && named != overrides.rend() && part != shape.parts.end() && lower(materialName).starts_with("##0x1c050000!")) {
        materialName = part->material;
        found = material(materialName, request.hair);
    }
    if (drawsNothing(materialName)) {
        return std::nullopt;
    }
    // A shape part whose material no file has draws nothing. Materials from a part set or a saved
    // override, and hair's, may be made while playing, so those parts are kept.
    if (found < 0 && named == overrides.rend() && !request.hair) {
        return std::nullopt;
    }
    const auto& link = data.links[group.link];
    Primitive p;
    p.group = lowGroup;
    p.alphaSort = static_cast<std::int32_t>(group.opacity);
    p.groupIndex = static_cast<int>(&group - data.groups.data());
    p.noShadow = std::find(data.noShadow.begin(), data.noShadow.end(), lowGroup) != data.noShadow.end();
    p.positions = sg::vertexFloats(data, link, sg::kPositions);
    const std::size_t vertices = p.positions.size() / 3;
    const auto highest = *std::max_element(group.indices.begin(), group.indices.end());
    if (vertices == 0 || highest >= vertices) {
        return std::nullopt;
    }
    p.normals = sg::vertexFloats(data, link, sg::kNormals);
    // Tangents are stored one per vertex, not through the link's aliases (in every mesh of the game
    // their count is the link's vertex count).
    if (const sg::Element* t = data.find(link, sg::kTangents); t != nullptr && t->blockFormat == 2) {
        p.tangents = sg::floats(*t);
        if (p.tangents.size() != p.positions.size()) {
            p.tangents.clear();
        }
    }
    const Pose& pose = request.pose != nullptr ? *request.pose : model.places;
    const bool followsJoints = !request.skinned && placeByJoints(data, link, group, model.joints, pose, xf, p.positions, p.normals, p.tangents);
    // Morphs move a vertex before its joints do, so a group posed here, to a fixed pose, keeps none.
    if (request.pose == nullptr) {
        morphData(data, link, mesh.morphs, p);
    }
    mesh.followsHolder = mesh.followsHolder || followsHolderJoint(data, link, group, model.joints);
    // A skinned group is placed by its joints' matrices when drawn.
    bool skinnedHere = request.skinned && skinData(data, link, group, model.joints, model.rests, xf, mesh.skin, p, severalJoints);
    if (request.skinned && !skinnedHere && group.bones.empty() && !placed.node.empty()) {
        skinnedHere = skinToNode(placed.node, placed.fromNode, mesh.skin, p);
    }
    if (!skinnedHere && !followsJoints) {
        for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
            xf.apply(&p.positions[i], true);
        }
    }
    for (std::size_t i = 0; !skinnedHere && !followsJoints && i + 2 < p.positionDeltas.size(); i += 3) {
        xf.apply(&p.positionDeltas[i], false);
        xf.apply(&p.normalDeltas[i], false);
    }
    if (p.normals.size() == p.positions.size()) {
        for (std::size_t i = 0; !skinnedHere && !followsJoints && i + 2 < p.normals.size(); i += 3) {
            xf.apply(&p.normals[i], false);
        }
    } else {
        p.normals.clear();
    }
    for (std::size_t i = 0; !skinnedHere && !followsJoints && i + 2 < p.tangents.size(); i += 3) {
        xf.apply(&p.tangents[i], false);
    }
    p.uvs = sg::vertexFloats(data, link, sg::kTextureCoordinates);
    if (p.uvs.size() / 2 != vertices) {
        p.uvs.clear();
    }
    p.indices.assign(group.indices.begin(), group.indices.end());
    p.material = found;
    const auto& materials = request.materials != nullptr ? *request.materials : scene_.materials;
    if (p.material >= 0 && materials[static_cast<std::size_t>(p.material)].vertexColor) {
        vertexColors(data, link, vertices, p);
    }
    // The game moves the eyes only where there is a second set of texture coordinates.
    if (p.material >= 0 && materials[static_cast<std::size_t>(p.material)].eyes) {
        p.eyeUvs = sg::vertexFloats(data, link, sg::kTextureCoordinates, 1);
        if (p.eyeUvs.size() != vertices * 2) {
            p.eyeUvs.clear();
        }
    }
    p.origin = {xf.m[3], xf.m[7], xf.m[11]};
    if (!skinnedHere) {
        p.mirrorPlane = placed.mirrorPlane;
    }
    return p;
}

// Adds to `mesh.pick` what the game tests the mouse against for one of a model's meshes: its joints'
// hulls, each following its joint, or else its bounding mesh (see scenegraph::Mesh::bounds). They are
// placed, posed or skinned as groupPrimitive does its groups. A hull of a joint the model doesn't name
// is left out, unless what holds the model may have that joint.
void SceneBuilder::addPickMeshes(const ModelRequest& request, const ModelShapes& model, const ModelShape& placed, const sg::Mesh& data,
                                 Mesh& mesh) {
    const Transform& xf = placed.place;
    auto add = [&](const sg::Mesh::Hull& hull, std::optional<std::uint16_t> joint) {
        if (hull.indices.size() < 3 || hull.points.size() < 3) {
            return;
        }
        Primitive p;
        p.positions = hull.points;
        p.indices.assign(hull.indices.begin(), hull.indices.end());
        const std::size_t vertices = p.positions.size() / 3;
        bool placedHere = false;
        if (joint) {
            const auto name = model.joints.find(*joint);
            const bool holders = request.skinned && isHolderJoint(*joint, model.joints);
            if ((name == model.joints.end() && !holders) || *joint >= data.inverseBinds.size()) {
                return;
            }
            const auto& bind = data.inverseBinds[*joint];
            const Transform inverse = Transform::of(bind.translation, bind.rotation);
            Transform hullPlace = inverse.rigidInverse();
            if (request.skinned) {
                const int entry = holders ? skinEntry("", inverse, xf, model.rests, mesh.skin, *joint)
                                          : skinEntry(name->second, inverse, Transform{}, model.rests, mesh.skin);
                if (entry < 0) {
                    return;
                }
                p.joints.assign(vertices * 4, 255);
                p.weights.assign(vertices * 4, 0.0f);
                for (std::size_t v = 0; v < vertices; ++v) {
                    p.joints[v * 4] = static_cast<std::uint8_t>(entry);
                    p.weights[v * 4] = 1;
                }
            } else {
                const Pose& pose = request.pose != nullptr ? *request.pose : model.places;
                const auto at = pose.find(name->second);
                hullPlace = at != pose.end() ? at->second : xf * hullPlace;
            }
            for (std::size_t i = 0; i + 2 < p.positions.size(); i += 3) {
                hullPlace.apply(&p.positions[i], true);
            }
            placedHere = true;
        } else if (request.skinned && !placed.node.empty()) {
            placedHere = skinToNode(placed.node, placed.fromNode, mesh.skin, p);
        }
        for (std::size_t i = 0; !placedHere && i + 2 < p.positions.size(); i += 3) {
            xf.apply(&p.positions[i], true);
        }
        mesh.pick.push_back(std::move(p));
    };
    bool anyHull = false;
    for (std::size_t j = 0; j < data.hulls.size() && j <= 0xFFFF; ++j) {
        anyHull = anyHull || !data.hulls[j].indices.empty();
        add(data.hulls[j], static_cast<std::uint16_t>(j));
    }
    if (!anyHull) {
        add(data.bounds, std::nullopt);
    }
}

const std::string* SceneBuilder::followJoint(const std::string& model) const {
    const auto it = followJoints_.find(lower(model));
    return it != followJoints_.end() ? &it->second : nullptr;
}

} // namespace ts2::scene
