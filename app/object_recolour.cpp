#include "object_recolour.hpp"

#include "lot_life.hpp"

#include "content/material_shine.hpp"
#include "formats/scenegraph.hpp"
#include "scene/builder.hpp"
#include "scene/part_pictures.hpp"
#include "sim/recolour_rows.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <numbers>
#include <random>
#include <stdexcept>

namespace app {

namespace {

using ts2::scene::lower;
namespace texture = ts2::texture;

constexpr std::size_t kMostSubsets = 2;
constexpr std::uint32_t kPreviewSide = 512;
constexpr std::string_view kCutout = "-cutout-";

ts2::scene::Image pictureOf(const texture::Levels& levels, std::size_t level) {
    ts2::scene::Image out;
    out.width = texture::levelSide(levels.width, level);
    out.height = texture::levelSide(levels.height, level);
    out.rgba = texture::levelPixels(levels, level);
    return out;
}

ts2::scene::Image halved(const ts2::scene::Image& picture) {
    ts2::scene::Image out;
    out.width = std::max(picture.width / 2, 1u);
    out.height = std::max(picture.height / 2, 1u);
    out.rgba.reserve(std::size_t{out.width} * out.height * 4);
    for (std::uint32_t y = 0; y < out.height; ++y) {
        for (std::uint32_t x = 0; x < out.width; ++x) {
            std::array<unsigned, 3> sum{}, plain{};
            unsigned alpha = 0;
            for (std::uint32_t i = 0; i < 4; ++i) {
                const std::size_t row = std::min(y * 2 + i / 2, picture.height - 1), column = std::min(x * 2 + i % 2, picture.width - 1);
                const std::uint8_t* from = &picture.rgba[(row * picture.width + column) * 4];
                alpha += from[3];
                for (std::size_t k = 0; k < 3; ++k) {
                    sum[k] += unsigned{from[k]} * from[3];
                    plain[k] += from[k];
                }
            }
            for (std::size_t k = 0; k < 3; ++k) {
                out.rgba.push_back(static_cast<std::uint8_t>(alpha > 0 ? sum[k] / alpha : plain[k] / 4));
            }
            out.rgba.push_back(static_cast<std::uint8_t>(alpha / 4));
        }
    }
    return out;
}

ts2::scene::Image previewOf(const texture::Levels& levels) {
    std::size_t level = 0;
    while (level + 1 < levels.levels.size() && std::max(texture::levelSide(levels.width, level), texture::levelSide(levels.height, level)) > kPreviewSide) {
        ++level;
    }
    ts2::scene::Image out = pictureOf(levels, level);
    while (std::max(out.width, out.height) > kPreviewSide) {
        out = halved(out);
    }
    return out;
}

std::string plainName(std::string name) {
    if (const auto mask = lower(name).find(kCutout); mask != std::string::npos) {
        name.resize(mask);
    }
    for (const std::string_view ending : {" coloured rug", " rug"}) {
        if (name.ends_with(ending)) {
            name.resize(name.size() - ending.size());
            break;
        }
    }
    return name;
}

bool isLaidRug(const ts2::scene::Mesh& mesh) { return mesh.name.ends_with(" rug"); }

bool takesColour(const std::string& group, const ts2::scene::Material& material) {
    using ts2::scene::AlphaMode;
    static constexpr std::string_view kNever[] = {"lightpattern", "lightbulb", "glow", "water", "foam", "shadow", "reflection"};
    if (material.alpha == AlphaMode::Add || material.alpha == AlphaMode::Sum || material.alpha == AlphaMode::Brighten) {
        return false;
    }
    return std::ranges::none_of(kNever, [&](std::string_view word) { return group.find(word) != std::string::npos; });
}

bool sameTextures(const std::vector<ts2::content::RecolourState>& a, const std::vector<ts2::content::RecolourState>& b) {
    return std::ranges::equal(a, b, [](const auto& x, const auto& y) { return !x.texture.levels.empty() && x.textureName == y.textureName && x.texture == y.texture; });
}

std::array<float, 3> turned(const ts2::scene::Transform& by, std::array<float, 3> v, bool point) {
    by.apply(v.data(), point);
    return v;
}

} // namespace

std::optional<ObjectRecolour> ObjectRecolour::of(LotLife& life, std::uint32_t object, ts2::scene::Scene& scene, std::vector<int>& slots) {
    ObjectRecolour out;
    out.object_ = object;
    if (!out.findTiles(life, scene)) {
        return std::nullopt;
    }
    out.findSubsets(life, scene);
    out.findColours(scene);
    if (out.partCount() == 0) {
        return std::nullopt;
    }
    std::size_t used = 0;
    for (Surface& surface : out.surfaces_) {
        if (surface.painter.empty()) {
            continue;
        }
        if (used == slots.size()) {
            slots.push_back(static_cast<int>(scene.images.size()));
            scene.images.emplace_back();
        }
        surface.image = slots[used++];
        scene.images[static_cast<std::size_t>(surface.image)] = previewOf(out.looks(surface)[surface.shown].texture);
    }
    return out;
}

const std::vector<ts2::content::RecolourState>& ObjectRecolour::looks(const Surface& surface) const {
    const auto& subset = subsets_[surface.subset];
    return surface.linked ? subset.linked[*surface.linked].states : subset.states;
}

std::vector<ObjectRecolour::Surface>::const_iterator ObjectRecolour::surfaceOf(std::size_t subset, std::optional<std::size_t> linked) const {
    const auto own = std::ranges::find_if(surfaces_, [&](const Surface& s) { return s.subset == subset && s.linked == linked; });
    if (own != surfaces_.end()) {
        return own;
    }
    const auto& states = linked ? subsets_[subset].linked[*linked].states : subsets_[subset].states;
    return std::ranges::find_if(surfaces_, [&](const Surface& s) { return s.subset == subset && sameTextures(looks(s), states); });
}

std::span<const ts2::content::OtherDesign> ObjectRecolour::designs(const Surface& surface) const {
    return surface.linked ? std::span<const ts2::content::OtherDesign>() : designs_[surface.subset];
}

bool ObjectRecolour::findTiles(LotLife& life, ts2::scene::Scene& scene) {
    std::optional<ts2::scene::Transform> toFirst;
    for (const auto& part : life.drawnParts(object_, scene)) {
        const int mesh = life.objectMaterials().model(part.model, scene);
        if (mesh < 0) {
            continue;
        }
        const auto& place = scene.instances[part.instance].transform;
        toFirst = toFirst ? toFirst : place.rigidInverse();
        tiles_.push_back({part.object, mesh, *toFirst * place});
    }
    return !tiles_.empty();
}

std::vector<ts2::scene::PlacedMesh> ObjectRecolour::meshes(const ts2::scene::Scene& scene) const {
    std::vector<ts2::scene::PlacedMesh> out;
    for (const Tile& tile : tiles_) {
        out.push_back(ts2::scene::placeMesh(scene, static_cast<std::size_t>(tile.mesh), tile.place));
    }
    return out;
}

float ObjectRecolour::areaOf(const ts2::scene::Scene& scene, const std::string& group) const {
    double area = 0;
    for (const Tile& tile : tiles_) {
        for (const auto& p : scene.meshes[static_cast<std::size_t>(tile.mesh)].primitives) {
            const std::size_t points = p.positions.size() / 3;
            for (std::size_t t = 0; p.group == group && t + 2 < p.indices.size(); t += 3) {
                const std::size_t a = p.indices[t], b = p.indices[t + 1], c = p.indices[t + 2];
                if (std::max({a, b, c}) >= points) {
                    continue;
                }
                const auto at = [&](std::size_t v, std::size_t k) { return static_cast<double>(p.positions[v * 3 + k] - p.positions[a * 3 + k]); };
                const double x = at(b, 1) * at(c, 2) - at(b, 2) * at(c, 1), y = at(b, 2) * at(c, 0) - at(b, 0) * at(c, 2),
                             z = at(b, 0) * at(c, 1) - at(b, 1) * at(c, 0);
                area += std::sqrt(x * x + y * y + z * z) / 2;
            }
        }
    }
    return static_cast<float>(area);
}

void ObjectRecolour::findSubsets(LotLife& life, ts2::scene::Scene& scene) {
    const auto own = life.designSubsets(object_);
    std::vector<std::pair<float, ts2::content::DesignSubset>> others;
    for (auto& subset : life.plainSubsets(object_)) {
        const float area = areaOf(scene, lower(subset.subset));
        if (std::ranges::none_of(own, [&](const auto& s) { return lower(s.subset) == lower(subset.subset); })) {
            others.emplace_back(area, std::move(subset));
        }
    }
    std::ranges::stable_sort(others, std::greater{}, [](const auto& o) { return o.first; });
    std::vector<ts2::content::DesignSubset> followers, leaders, changing;
    const auto models = life.designModels(object_);
    for (auto& [area, subset] : others) {
        const bool leads = area > 0 && std::ranges::any_of(models, [&](const auto& m) { return lower(m.first) == lower(subset.model); });
        if (subset.changes) {
            if (leads) {
                changing.push_back(std::move(subset));
            }
            continue;
        }
        if (leads) {
            leaders.push_back(subset);
        }
        followers.push_back(std::move(subset));
    }
    const auto add = [&](const ts2::content::DesignSubset& subset) {
        return addSubset(life, scene, subset, subsets_.empty() ? std::span<const ts2::content::DesignSubset>(followers) : std::span<const ts2::content::DesignSubset>());
    };
    for (const auto& subset : own) {
        (void)add(subset);
    }
    for (std::size_t i = 0; subsets_.empty() && i < leaders.size(); ++i) {
        (void)add(leaders[i]);
    }
    std::size_t places = kMostSubsets - std::min(kMostSubsets, std::max(own.size(), subsets_.size()));
    for (const auto& subset : changing) {
        if (places > 0 && add(subset)) {
            --places;
        }
    }
}

bool ObjectRecolour::addSubset(LotLife& life, ts2::scene::Scene& scene, const ts2::content::DesignSubset& subset,
                               std::span<const ts2::content::DesignSubset> followers) {
    constexpr std::uint16_t kMaterialNames = 0x88;
    constexpr std::size_t kMostRows = 1024;  // against a broken table
    const std::string group = lower(subset.subset);
    if (subsets_.size() == kMostSubsets || std::ranges::any_of(surfaces_, [&](const Surface& s) { return isOn(s, group); })) {
        return false;
    }
    auto& sim = life.simulation();
    const auto parts = life.drawnParts(object_, scene);
    const auto shownAnywhere = [&](const std::string& wanted) {
        for (const auto& part : parts) {
            if (const int material = life.shownMaterial(part, wanted, scene); material >= 0) {
                return material;
            }
        }
        return -1;
    };
    for (const auto& part : parts) {
        const auto* object = sim.world().find(static_cast<std::int16_t>(part.object));
        if (object == nullptr) {
            continue;
        }
        const auto shown = [&](const std::string& wanted) { return life.shownMaterial(part, wanted, scene); };
        const int material = shown(group);
        if (material < 0 || (!subset.own.empty() && !takesColour(group, scene.materials[static_cast<std::size_t>(material)]))) {
            continue;
        }
        ts2::content::WornSubset worn;
        worn.model = subset.mesh.empty() ? subset.model : subset.mesh;
        worn.subset = subset.subset;
        worn.guid = subset.guid;
        worn.material = plainName(scene.materials[static_cast<std::size_t>(material)].name);
        for (std::size_t row = 0; row < kMostRows; ++row) {
            auto name = sim.code().dataName(object->group, kMaterialNames, row);
            if (!name) {
                break;
            }
            worn.rows.push_back(std::move(*name));
        }
        const auto taken = [&](const std::string& name) {
            return std::ranges::any_of(subsets_, [&](const auto& s) {
                return std::ranges::any_of(s.linked, [&](const auto& linked) { return lower(linked.subset) == name; });
            });
        };
        for (const auto& linked : life.linkedGroups(*object, group)) {
            if (!taken(lower(linked.group))) {
                worn.followers.push_back({linked.group, linked.material});
            }
        }
        for (const auto& follower : followers) {
            const std::string name = lower(follower.subset);
            const int drawn = shownAnywhere(name);
            if (drawn < 0) {
                worn.followers.push_back({name, follower.own});
            } else if (takesColour(name, scene.materials[static_cast<std::size_t>(drawn)])) {
                worn.followers.push_back({name, plainName(scene.materials[static_cast<std::size_t>(drawn)].name)});
            }
        }
        const auto source = [&](std::uint32_t type, const std::string& name) { return life.assets().byName(type, name); };
        auto gathered = ts2::content::gatherRecolourSubset(sim.recolours(), worn, source, ts2::sim::recolourRow);
        if (!gathered) {
            continue;
        }
        designs_.push_back(ts2::content::otherDesigns(sim.recolours(), worn, gathered->states.front(), source));
        subsets_.push_back(std::move(*gathered));
        const std::size_t at = subsets_.size() - 1;
        addSurface(scene, at, std::nullopt, group, material);
        for (std::size_t i = 0; i < subsets_[at].linked.size(); ++i) {
            const std::string linked = lower(subsets_[at].linked[i].subset);
            addSurface(scene, at, i, linked, shownAnywhere(linked));
        }
        return true;
    }
    return false;
}

void ObjectRecolour::addSurface(const ts2::scene::Scene& scene, std::size_t subset, std::optional<std::size_t> linked, const std::string& group,
                                int material) {
    Surface surface;
    surface.subset = subset;
    surface.linked = linked;
    surface.group = group;
    const auto& states = looks(surface);
    if (material < 0 || states.empty() || states[0].texture.levels.empty() ||
        std::ranges::any_of(surfaces_, [&](const Surface& s) { return isOn(s, group); })) {
        return;
    }
    const std::string worn = lower(plainName(scene.materials[static_cast<std::size_t>(material)].name));
    for (std::size_t i = states.size(); i-- > 0;) {
        if (lower(states[i].material) == worn || (!states[i].ending.empty() && worn.find(states[i].ending) != std::string::npos)) {
            surface.shown = i;
        }
    }
    if (states[surface.shown].texture.levels.empty()) {
        return;
    }
    surface.shine = ts2::content::shineOf(states[surface.shown].txmt);
    surface.usual = previewOf(states[0].texture);
    surface.cutOut = scene.materials[static_cast<std::size_t>(material)].alpha != ts2::scene::AlphaMode::Opaque;
    const auto twin = std::ranges::find_if(surfaces_, [&](const Surface& s) {
        return s.subset == subset && s.cutOut == surface.cutOut && s.shown == surface.shown && sameTextures(looks(s), states);
    });
    if (twin != surfaces_.end()) {
        twin->alsoOn.push_back(group);
        return;
    }
    surfaces_.push_back(std::move(surface));
}

// Gives the pictures of the other designs, with an empty one for the source.
std::vector<ts2::scene::Image> ObjectRecolour::findSource(Surface& surface) const {
    std::vector<ts2::scene::Image> others;
    for (const auto& design : designs(surface)) {
        others.push_back(previewOf(design.texture));
    }
    surface.basis = surface.usual;
    const auto& state = looks(surface).front();
    if (surface.linked || ts2::content::recolourToken(state.material).empty()) {
        return others;
    }
    surface.origin = ts2::content::originOf(state.textureName);
    if (surface.origin) {
        const auto made = std::ranges::find(designs(surface), surface.origin->design, [](const auto& d) { return ts2::content::designNumber(d.material); });
        if (made != designs(surface).end()) {
            surface.source = static_cast<std::size_t>(made - designs(surface).begin());
        }
    } else {
        surface.source = ts2::scene::likestDesign(surface.usual, others);
    }
    if (surface.source) {
        surface.basis = std::exchange(others[*surface.source], {});
    }
    return others;
}

void ObjectRecolour::findColours(const ts2::scene::Scene& scene) {
    std::vector<ts2::scene::PartTexture> textures;
    std::vector<std::vector<ts2::scene::Image>> pictures;
    for (Surface& surface : surfaces_) {
        pictures.push_back(findSource(surface));
        textures.push_back({surface.group, &surface.basis, surface.cutOut, surface.alsoOn});
    }
    parts_ = ts2::scene::findParts(meshes(scene), textures);
    colours_.resize(partCount(), {Rgb{128, 128, 128}});
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        Surface& surface = surfaces_[i];
        if (std::ranges::none_of(parts_.parts, [&](const auto& part) { return part.texture == i; })) {
            continue;
        }
        const auto& map = parts_.maps[i];
        ts2::scene::PartColours own = ts2::scene::paintedColours(surface.basis, map);
        surface.guide = ts2::scene::guideFrom(surface.basis, pictures[i], map, own);
        if (surface.source) {
            surface.guide.fromSource = true;
            own = ts2::scene::coloursWhere(surface.usual, map, surface.guide.colours, ts2::scene::patchesOf(surface.guide.picture, map, surface.guide.colours));
        }
        for (std::size_t p = 0; p < std::min(partCount(), own.size()); ++p) {
            if (parts_.parts[p].texture == i && !own[p].empty()) {
                colours_[p] = own[p];
            }
        }
        makePainter(i);
    }
    for (std::size_t p = 0; p < partCount(); ++p) {
        const auto& there = surfaces_[parts_.parts[p].texture].guide.colours;
        splits_.push_back({{colours_[p].size(), {p < there.size() ? there[p] : colours_[p], colours_[p]}}});
    }
    restoreSplits();
}

void ObjectRecolour::restoreSplits() {
    for (std::size_t i = 0; i < surfaces_.size(); ++i) {
        std::vector<std::size_t> mine, counts;
        for (std::size_t p = 0; p < partCount(); ++p) {
            if (parts_.parts[p].texture == i) {
                mine.push_back(p);
            }
        }
        if (surfaces_[i].origin) {
            counts = surfaces_[i].origin->colours;
        } else if (surfaces_[i].source) {
            const auto seen = ts2::scene::paintedColours(surfaces_[i].usual, parts_.maps[i]);
            for (const std::size_t p : mine) {
                counts.push_back(std::max(colours_[p].size(), p < seen.size() ? seen[p].size() : 1));
            }
        }
        for (std::size_t k = 0; counts.size() == mine.size() && k < mine.size(); ++k) {
            (void)split(mine[k], std::min(counts[k], ts2::scene::kMostPartColours));
        }
    }
}

std::string ObjectRecolour::originMark(std::size_t at) const {
    const Surface& surface = surfaces_[at];
    const std::string& material = looks(surface).front().material;
    ts2::content::RecolourOrigin origin;
    if (surface.source) {
        origin.design = ts2::content::designNumber(designs(surface)[*surface.source].material);
    } else if (surface.origin) {
        origin.design = surface.origin->design;
    } else if (!surface.linked && ts2::content::recolourToken(material).empty()) {
        origin.design = ts2::content::designNumber(material);
    } else {
        return {};
    }
    for (std::size_t p = 0; p < partCount(); ++p) {
        if (parts_.parts[p].texture == at) {
            origin.colours.push_back(colours_[p].size());
        }
    }
    return ts2::content::originMark(origin);
}

void ObjectRecolour::makePainter(std::size_t at) {
    Surface& surface = surfaces_[at];
    surface.painter.clear();
    surface.painter.emplace_back(surface.shown == 0 ? surface.usual : previewOf(looks(surface)[surface.shown].texture), parts_.maps[at], colours_,
                                 &surface.guide.picture, &surface.guide.colours);
}

const std::vector<ObjectRecolour::Rgb>& ObjectRecolour::split(std::size_t part, std::size_t count) {
    const std::size_t at = parts_.parts.at(part).texture;
    Surface& surface = surfaces_[at];
    if (surface.painter.empty() || part >= surface.guide.colours.size() || colours_[part].size() == count) {
        return colours_[part];
    }
    auto known = splits_[part].find(count);
    if (known == splits_[part].end()) {
        ts2::scene::splitPart(surface.usual, parts_.maps[at], part, count, surface.guide, colours_);
        known = splits_[part].emplace(count, std::array{surface.guide.colours[part], colours_[part]}).first;
    }
    surface.guide.colours[part] = known->second[0];
    colours_[part] = known->second[1];
    makePainter(at);
    return colours_[part];
}

std::vector<ts2::tga::Pixels> ObjectRecolour::partPictures(const ts2::scene::Scene& scene, unsigned side) const {
    constexpr Rgb kMarked{48, 57, 155}, kPlain{196, 204, 240};
    std::vector<ts2::tga::Pixels> out;
    for (auto& picture : ts2::scene::partPictures(meshes(scene), parts_, side, kMarked, kPlain)) {
        out.push_back({picture.width, picture.height, std::move(picture.rgba)});
    }
    return out;
}

int ObjectRecolour::paint(ts2::scene::Scene& scene, std::size_t part, std::span<const std::optional<Rgb>> colours) {
    if (part >= partCount()) {
        return -1;
    }
    const Surface& surface = surfaces_[parts_.parts[part].texture];
    if (surface.image < 0) {
        return -1;
    }
    surface.painter.front().paint(static_cast<std::uint8_t>(part), colours, scene.images[static_cast<std::size_t>(surface.image)]);
    return surface.image;
}

std::vector<std::size_t> ObjectRecolour::materialNumbers() const {
    std::vector<std::size_t> out;
    for (const auto& part : parts_.parts) {
        out.push_back(part.texture);
    }
    return out;
}

std::vector<std::optional<ts2::content::Shine>> ObjectRecolour::shine() const {
    std::vector<std::optional<ts2::content::Shine>> out;
    for (const auto& part : parts_.parts) {
        out.push_back(surfaces_[part.texture].shine);
    }
    return out;
}

std::vector<int> ObjectRecolour::polish(LotLife& life, ts2::scene::Scene& scene, std::size_t part, const ts2::content::ShineChange& shine) {
    if (part >= partCount() || !surfaces_[parts_.parts[part].texture].shine) {
        return {};
    }
    Surface& surface = surfaces_[parts_.parts[part].texture];
    surface.polish.reset();
    if (shine.any()) {
        const auto material = ts2::scenegraph::parseMaterial(ts2::content::withShine(looks(surface)[surface.shown].txmt, shine));
        Polish& polish = surface.polish.emplace();
        if (const auto highlight = ts2::scene::specularSettings(material)) {
            polish.highlight = highlight->coef;
            polish.power = highlight->power;
        }
        if (const auto mirror = ts2::scene::envCubeSettings(material)) {
            polish.mirror = life.objectMaterials().reflection(mirror->texture, scene);
            polish.mirrored = mirror->coef;
            polish.locked = mirror->lockedToCamera;
        }
    }
    std::vector<int> changed;
    for (const auto& [own, copy] : surface.copies) {
        wear(surface, scene.materials[static_cast<std::size_t>(own)], scene.materials[static_cast<std::size_t>(copy)]);
        changed.push_back(copy);
    }
    return changed;
}

bool ObjectRecolour::isOn(const Surface& surface, const std::string& group) {
    return surface.group == group || std::ranges::find(surface.alsoOn, group) != surface.alsoOn.end();
}

void ObjectRecolour::wear(const Surface& surface, const ts2::scene::Material& own, ts2::scene::Material& copy) {
    const Polish polish = surface.polish.value_or(Polish{own.specCoef, own.envCubeCoef, own.specPower, own.envCube, own.envCubeLocked});
    copy.specCoef = polish.highlight;
    copy.specPower = own.unlit ? 0 : polish.power;
    copy.envCube = polish.mirror;
    copy.envCubeCoef = polish.mirrored;
    copy.envCubeLocked = polish.locked;
}

std::vector<int> ObjectRecolour::images() const {
    std::vector<int> out;
    for (const Surface& surface : surfaces_) {
        if (surface.image >= 0) {
            out.push_back(surface.image);
        }
    }
    return out;
}

int ObjectRecolour::coloured(ts2::scene::Scene& scene, Surface& surface, int material) const {
    if (const auto had = std::ranges::find(surface.copies, material, &std::pair<int, int>::first); had != surface.copies.end()) {
        return had->second;
    }
    ts2::scene::Material copy = scene.materials[static_cast<std::size_t>(material)];
    copy.name += " being recoloured";
    copy.image = surface.image;
    // The texture has a tint already (see gatherRecolourSubset), so only its brightness is left.
    const float most = std::max({copy.color[0], copy.color[1], copy.color[2]});
    copy.color = {most, most, most, copy.color[3]};
    wear(surface, scene.materials[static_cast<std::size_t>(material)], copy);
    scene.materials.push_back(std::move(copy));
    const int made = static_cast<int>(scene.materials.size()) - 1;
    surface.copies.emplace_back(material, made);
    return made;
}

ObjectRecolour::Materials ObjectRecolour::materials(LotLife& life, ts2::scene::Scene& scene, bool coloured) {
    Materials out;
    for (const auto& part : life.drawnParts(object_, scene)) {
        const int mesh = scene.instances[part.instance].mesh;
        std::vector<int> shown = life.shownMaterials(part, scene);
        const auto& primitives = scene.meshes[static_cast<std::size_t>(mesh)].primitives;
        const bool rug = isLaidRug(scene.meshes[static_cast<std::size_t>(mesh)]);
        for (std::size_t i = 0; coloured && i < shown.size() && i < primitives.size(); ++i) {
            const auto surface = std::ranges::find_if(surfaces_, [&](const Surface& s) { return s.image >= 0 && (rug || isOn(s, primitives[i].group)); });
            if (shown[i] >= 0 && surface != surfaces_.end()) {
                shown[i] = this->coloured(scene, *surface, shown[i]);
            }
        }
        out.emplace_back(part.instance, std::move(shown));
    }
    return out;
}

std::optional<ts2::scene::PictureView> ObjectRecolour::view(LotLife& life, const ts2::scene::Scene& scene, unsigned width, unsigned height, float turn,
                                                            float away) const {
    constexpr float kMost = std::numeric_limits<float>::max(), kMargin = 1.08f, kNearest = 0.02f;
    std::array<float, 3> low{kMost, kMost, kMost}, high{-kMost, -kMost, -kMost};
    for (const Tile& tile : tiles_) {
        for (const auto& p : scene.meshes[static_cast<std::size_t>(tile.mesh)].primitives) {
            for (std::size_t v = 0; v + 2 < p.positions.size(); v += 3) {
                const auto at = turned(tile.place, {p.positions[v], p.positions[v + 1], p.positions[v + 2]}, true);
                for (std::size_t k = 0; k < 3; ++k) {
                    low[k] = std::min(low[k], at[k]);
                    high[k] = std::max(high[k], at[k]);
                }
            }
        }
    }
    const auto parts = life.drawnParts(object_, scene);
    if (parts.empty() || width == 0 || height == 0) {
        return std::nullopt;
    }
    auto view = ts2::scene::objectPictureView(life.assets(), low, high);
    if (!view) {
        return std::nullopt;
    }
    const float x = high[0] - low[0], y = high[1] - low[1], z = high[2] - low[2];
    const float across = std::sqrt(x * x + y * y), ratio = static_cast<float>(width) / static_cast<float>(height);
    const float fitted = std::max(across / ratio, z + across / 2) * kMargin;
    const std::array<float, 3> back{view->eye[0] - view->target[0], view->eye[1] - view->target[1], view->eye[2] - view->target[2]};
    const float was = std::sqrt(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    if (!(was > 0) || !std::isfinite(fitted)) {
        return std::nullopt;
    }
    const float off = std::max(fitted / (2 * std::tan(view->fovY / 2)) * away, kNearest);
    const float reach = std::sqrt(across * across + z * z) / 2 * kMargin;
    const auto round = ts2::scene::Transform::at(0, 0, 0, -turn);
    const auto& lot = scene.instances[parts.front().instance].transform;
    const auto up = turned(round, view->up, false);
    const std::array<float, 3> centre = view->target;
    const auto out = turned(round, {back[0] / was * off, back[1] / was * off, back[2] / was * off}, false);
    view->target = turned(lot, centre, true);
    view->eye = turned(lot, {centre[0] + out[0], centre[1] + out[1], centre[2] + out[2]}, true);
    view->up = turned(lot, up, false);
    for (auto& light : view->lighting.lights) {
        light.direction = turned(lot, turned(round, light.direction, false), false);
    }
    view->nearPlane = std::max(off - reach, kNearest);
    view->farPlane = off + reach + kNearest;
    return view;
}

std::optional<ObjectRecolour::Rgb> ObjectRecolour::mainColour(std::span<const std::optional<Rgb>> colours) const {
    const auto first = std::ranges::find_if(colours, [](const auto& c) { return c.has_value(); });
    return first != colours.end() ? *first : std::nullopt;
}

bool ObjectRecolour::wearsUnsaved() const { return std::ranges::any_of(subsets_, &ts2::content::RecolourSubset::unsaved); }

std::optional<ObjectRecolour::Rgb> ObjectRecolour::unsavedColour() const {
    for (std::size_t p = 0; p < partCount(); ++p) {
        if (subsets_[surfaces_[parts_.parts[p].texture].subset].unsaved && !colours_[p].empty()) {
            return colours_[p].front();
        }
    }
    return std::nullopt;
}

ts2::scene::Image ObjectRecolour::fullGuide(const Surface& surface) const {
    const ts2::scene::Image usual = pictureOf(surface.source ? designs(surface)[*surface.source].texture : looks(surface)[0].texture, 0);
    const auto& design = surface.guide.design;
    std::vector<ts2::scene::Image> others;
    for (std::size_t i = 0; i < designs(surface).size(); ++i) {
        const bool used = std::ranges::find(design, static_cast<int>(i)) != design.end();
        others.push_back(used ? pictureOf(designs(surface)[i].texture, 0) : ts2::scene::Image());
    }
    const auto map = ts2::scene::scaledMap(parts_.maps[static_cast<std::size_t>(&surface - surfaces_.data())], usual.width, usual.height);
    return ts2::scene::guidePicture(usual, others, map, design);
}

ts2::dbpf::PackageImage ObjectRecolour::package(std::span<const std::optional<Rgb>> colours, std::span<const ts2::content::ShineChange> shine,
                                           bool unsaved, std::string_view changedToken) const {
    std::vector<std::span<const std::optional<Rgb>>> ofPart;
    for (std::size_t first = 0; const auto& own : colours_) {
        const std::size_t from = std::min(first, colours.size());
        ofPart.push_back(colours.subspan(from, std::min(own.size(), colours.size() - from)));
        first += own.size();
    }
    const auto isColoured = [&](std::size_t part) { return std::ranges::any_of(ofPart[part], [](const auto& c) { return c.has_value(); }); };
    const auto polishOf = [&](std::size_t part) { return part < shine.size() ? shine[part] : ts2::content::ShineChange(); };
    const auto finish = [&](std::size_t s, std::optional<std::size_t> linked, std::vector<ts2::content::RecolourState>& states) {
        const auto found = surfaceOf(s, linked);
        std::vector<std::size_t> mine;
        ts2::content::ShineChange polished;
        for (std::size_t p = 0; found != surfaces_.end() && p < partCount(); ++p) {
            if (parts_.parts[p].texture != static_cast<std::size_t>(found - surfaces_.begin())) {
                continue;
            }
            if (isColoured(p)) {
                mine.push_back(p);
            }
            polished = polished.any() ? polished : polishOf(p);
        }
        const ts2::scene::Image guide = mine.empty() ? ts2::scene::Image() : fullGuide(*found);
        for (auto& state : states) {
            if (polished.any() && ts2::content::shineOf(state.txmt)) {
                state.txmt = ts2::content::withShine(state.txmt, polished);
            }
            if (mine.empty() && !state.tinted && !ts2::content::hasCustomTexture(state)) {
                state.texture.levels.clear();
            }
            if (found != surfaces_.end()) {
                state.origin = originMark(static_cast<std::size_t>(found - surfaces_.begin()));
            }
            if (mine.empty() || state.texture.levels.empty()) {
                continue;
            }
            ts2::scene::Image pixels = pictureOf(state.texture, 0);
            const ts2::scene::PartRecolourer painter(pixels, parts_.maps[static_cast<std::size_t>(found - surfaces_.begin())], colours_, &guide,
                                                      &found->guide.colours);
            for (const std::size_t p : mine) {
                painter.paint(static_cast<std::uint8_t>(p), ofPart[p], pixels);
            }
            texture::replaceColours(state.texture, pixels.rgba);
        }
    };
    std::vector<ts2::content::RecolourSubset> written;
    for (std::size_t s = 0; s < subsets_.size(); ++s) {
        // A new file takes all of an unsaved recolour, also what stays as it is.
        bool any = !unsaved && changedToken.empty() && subsets_[s].unsaved;
        for (std::size_t p = 0; p < partCount(); ++p) {
            any = any || ((isColoured(p) || polishOf(p).any()) && surfaces_[parts_.parts[p].texture].subset == s);
        }
        if (!any) {
            continue;
        }
        auto& subset = written.emplace_back(subsets_[s]);
        finish(s, std::nullopt, subset.states);
        for (std::size_t i = 0; i < subset.linked.size(); ++i) {
            finish(s, i, subset.linked[i].states);
        }
    }
    std::random_device random;
    const std::string fresh = std::format("{:08x}", static_cast<std::uint32_t>(random()));
    const bool changes = !changedToken.empty();
    return ts2::content::makeRecolourPackage(written, changes ? changedToken : fresh, ts2::content::recolourInstanceNow(), unsaved, changes ? "-" + fresh : std::string());
}

} // namespace app
