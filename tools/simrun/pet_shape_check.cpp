#include "pet_shape_check.hpp"

#include "formats/dbpf.hpp"
#include "formats/propset.hpp"
#include "formats/scenegraph.hpp"
#include "formats/sdsc.hpp"
#include "formats/resource_types.hpp"
#include "scene/assets.hpp"
#include "scene/pet_build.hpp"
#include "scene/pet_coat.hpp"
#include "scene/pet_parts.hpp"
#include "sim/hood_save_detail.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace {

namespace pet = ts2::scene::pet;
namespace sg = ts2::scenegraph;

constexpr std::uint32_t kAgeData = 0xAC598EAC, kGmdc = 0xAC4F8687, kCres = 0xE519C933, kShpe = 0xFC6EB1F7, kTxmt = 0x49596978;

// Prints how many points of `ours` lie where the game's do, and returns whether all do.
bool compare(const char* part, const pet::Group& ours, const std::vector<pet::Group>& game) {
    const std::unordered_set<std::uint32_t> ids(ours.ids.begin(), ours.ids.end());
    const pet::Group* best = nullptr;
    std::size_t bestShared = 0;
    for (const pet::Group& g : game) {
        const auto shared = static_cast<std::size_t>(std::count_if(g.ids.begin(), g.ids.end(), [&](std::uint32_t id) { return ids.contains(id); }));
        const bool sameSize = ids.empty() && g.positions.size() == ours.positions.size();
        if (g.name == ours.name && (shared > bestShared || sameSize)) {
            best = &g;
            bestShared = shared;
        }
    }
    if (best == nullptr) {
        std::printf("%s %s: no matching group\n", part, ours.name.c_str());
        return false;
    }
    // Meshes with the same ids are compared in order, and so are overlays, which have none.
    const bool inOrder = best->ids == ours.ids;
    const std::size_t count = ours.positions.size() / 3;
    std::unordered_map<std::uint32_t, std::size_t> at;
    for (std::size_t j = 0; j < best->ids.size(); ++j) {
        at.emplace(best->ids[j], j);
    }
    std::size_t same = 0, sameNormals = 0, compared = 0;
    double worst = 0, worstNormal = 0;
    for (std::size_t v = 0; v < count; ++v) {
        const auto it = inOrder ? at.end() : at.find(ours.ids[v]);
        if (!inOrder && it == at.end()) {
            continue;
        }
        const std::size_t o = inOrder ? v : it->second;
        double d = 0, n = 0;
        for (std::size_t k = 0; k < 3; ++k) {
            d = std::max(d, static_cast<double>(std::abs(ours.positions[v * 3 + k] - best->positions[o * 3 + k])));
            n = std::max(n, static_cast<double>(std::abs(ours.normals[v * 3 + k] - best->normals[o * 3 + k])));
        }
        worst = std::max(worst, d);
        worstNormal = std::max(worstNormal, n);
        same += d < 1e-5;
        sameNormals += n < 1e-3;
        ++compared;
    }
    const bool exact = same == compared && sameNormals == compared && compared == count;
    std::printf("%s %s %-18s points %zu/%zu worst %.6f, normals %zu/%zu worst %.6f\n", exact ? "same" : "DIFF", part, ours.name.c_str(), same,
                count, worst, sameNormals, count, worstNormal);
    return exact;
}

using Props = std::map<std::string, std::string>;

struct Saved {
    Props aged;
    std::map<std::string, sg::Mesh> meshes;
    std::vector<pet::Joints> models;
    std::vector<sg::Shape> shapes;
    std::map<std::string, Props> materials;  // by lower case name without group or "_txmt"
};

std::string shortName(std::string s) {
    s.erase(0, s.find('!') == std::string::npos ? 0 : s.find('!') + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s.ends_with("_txmt") ? s.substr(0, s.size() - 5) : s;
}

Saved readSaved(const char* characterFile) {
    Saved out;
    ts2::dbpf::Package package{std::filesystem::path(characterFile)};
    for (const auto& e : package.entries()) {
        if (e.key.type == kAgeData && out.aged.empty()) {
            out.aged = ts2::propset::parse(package.read(e));
        } else if (e.key.type == kGmdc) {
            sg::Mesh m = sg::parseMesh(package.read(e));
            out.meshes.emplace(m.name, std::move(m));
        } else if (e.key.type == kCres) {
            out.models.push_back(pet::jointsOf(package.read(e)));
        } else if (e.key.type == kShpe) {
            out.shapes.push_back(sg::parseShape(package.read(e)));
        } else if (e.key.type == kTxmt) {
            const sg::Material m = sg::parseMaterial(package.read(e));
            out.materials.emplace(shortName(m.name), m.properties);
        }
    }
    return out;
}

bool compareJoints(const char* part, const pet::Joints& built, const std::vector<pet::Joints>& models) {
    bool exact = true;
    for (const auto& [joint, ours] : built) {
        double worst = 1e9;
        for (const pet::Joints& joints : models) {
            const auto saved = joints.find(joint);
            if (saved == joints.end()) {
                continue;
            }
            double d = 0;
            for (std::size_t k = 0; k < 3; ++k) {
                d = std::max(d, static_cast<double>(std::abs(ours.translation[k] - saved->second.translation[k])));
            }
            for (std::size_t k = 0; k < 4; ++k) {
                d = std::max(d, static_cast<double>(std::abs(ours.rotation[k] - saved->second.rotation[k])));
            }
            worst = std::min(worst, d);
        }
        std::printf("%s %s joint %s worst %.6f\n", worst < 1e-5 ? "same" : "DIFF", part, joint.c_str(), worst);
        exact = exact && worst < 1e-5;
    }
    return exact;
}

bool checkShapes(ts2::scene::Assets& assets, const Saved& saved, const pet::Wearer& wearer, pet::Detail detail) {
    const bool low = detail == pet::Detail::Low;
    pet::Part game;
    // Mesh names hold the life stage: 3 for a grown pet, 4 for an elder.
    const std::string stage = wearer.age == 16 ? "age4_" : "age3_";
    for (const auto& [name, mesh] : saved.meshes) {
        if (name.find(stage) != std::string::npos && (name.find("LOD15") != std::string::npos) == low) {
            for (pet::Group& g : pet::partOf(mesh)) {
                game.push_back(std::move(g));
            }
        }
    }
    // Not every file has both stages, and meshes no shape draws anymore stay in it.
    const bool drawn = std::any_of(saved.shapes.begin(), saved.shapes.end(), [&](const sg::Shape& s) {
        return std::any_of(s.geometryNodes.begin(), s.geometryNodes.end(), [&](const std::string& n) { return n.find(stage) != std::string::npos; });
    });
    if (game.empty() || !drawn) {
        return true;
    }
    const pet::BuiltPet built = pet::buildPet(assets, saved.aged, wearer, detail);
    bool exact = true;
    const std::string prefix = stage + (low ? "low " : "");
    std::vector<std::pair<const char*, const pet::BuiltPart*>> parts{{"face", &built.face}, {"body", &built.body}, {"tail", &built.tail}};
    if (built.ears) {
        parts.emplace_back("ears", &*built.ears);
    }
    for (const auto& [name, part] : parts) {
        const std::string label = prefix + name;
        for (const pet::Group& g : part->mesh) {
            if (!g.ids.empty()) {
                exact = compare(label.c_str(), g, game) && exact;
            }
        }
        exact = (low || compareJoints(label.c_str(), part->joints, saved.models)) && exact;
    }
    for (const pet::BuiltOverlay& o : built.overlays) {
        for (const pet::Group& g : o.mesh) {
            exact = compare(low ? "low overlay" : "overlay", g, game) && exact;
        }
    }
    return exact;
}

// Compares every saved material of a life stage with the layers of its group.
bool checkCoat(ts2::scene::Assets& assets, const Saved& saved, pet::Wearer wearer, std::uint32_t age) {
    wearer.age = age;
    const std::string stage = age == 16 ? "age4_" : "age3_";
    std::map<std::string, std::string> stock;
    const auto keep = [&](const pet::Part& part) {
        for (const pet::Group& g : part) {
            stock.emplace(shortName(g.name), g.material);
        }
    };
    const std::uint32_t options = pet::bodyOptionBits(assets, saved.aged);
    if (const auto tail = pet::baseModel(assets, (options & pet::kTailParts) != 0 ? options & pet::kTailParts : pet::kPlainTail, wearer)) {
        keep(tail->mesh);
    }
    for (const pet::Overlay& o : pet::loadOverlays(assets, saved.aged, wearer)) {
        keep(o.mesh);
    }
    const pet::Coat coat = pet::loadCoat(assets, saved.aged, wearer);
    const auto value = [](const Props& p, const std::string& key) {
        const auto it = p.find(key);
        return it == p.end() ? std::string() : it->second;
    };
    bool exact = true;
    for (const sg::Shape& shape : saved.shapes) {
        if (shape.name.find(stage) == std::string::npos) {
            continue;
        }
        for (const sg::ShapePart& s : shape.parts) {
            const auto material = saved.materials.find(shortName(s.material));
            if (material == saved.materials.end()) {
                continue;
            }
            const std::string group = shortName(s.group);
            const auto found = coat.layers.find(pet::coatKindOf(group, coat.hasSecondEye));
            std::vector<pet::CoatLayer> layers = found == coat.layers.end() ? std::vector<pet::CoatLayer>{} : found->second;
            if (pet::isSeeThrough(group) && !layers.empty() && stock.contains(group)) {
                layers[0].mask = pet::coatMaterial(assets, shortName(stock[group]));
            }
            const Props& p = material->second;
            bool same = value(p, "compositeBaseTextureName") == pet::compositeName(layers) && value(p, "numTexturesToComposite") == std::to_string(layers.size());
            for (std::size_t i = 0; i < layers.size(); ++i) {
                const std::string n = std::to_string(i);
                same = same && value(p, "baseTexture" + n) == layers[i].color.texture && value(p, "baseMask" + n) == layers[i].mask.texture &&
                       value(p, "baseMaskAmount" + n) == (layers[i].amount < 255 ? std::to_string(layers[i].amount) : "");
            }
            const std::size_t overlays = coat.hasSecondEye && pet::coatKindOf(group, true) == pet::CoatKind::SecondEye ? 0 : coat.overlays.size();
            same = same && value(p, "cafNumOverlays") == std::to_string(overlays);
            for (std::size_t i = 0; i < overlays; ++i) {
                same = same && value(p, "cafOverlay" + std::to_string(i)) == coat.overlays[i] + ",";
            }
            std::printf("%s coat %s%s\n", same ? "same" : "DIFF", stage.c_str(), group.c_str());
            if (!same) {
                std::printf("  ours %zu overlays, %s\n  game %s overlays, %s\n", overlays, pet::compositeName(layers).c_str(), value(p, "cafNumOverlays").c_str(),
                            value(p, "compositeBaseTextureName").c_str());
            }
            exact = exact && same;
        }
    }
    return exact;
}

} // namespace

int checkPetShape(const char* install, const char* characterFile) {
    const Saved saved = readSaved(characterFile);
    const auto field = [&](const char* key) {
        const auto it = saved.aged.find(key);
        return it == saved.aged.end() ? 0 : static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10));
    };
    pet::Wearer wearer{field("age"), field("gender"), field("species")};
    ts2::scene::Assets assets{std::filesystem::path(install)};
    bool exact = true;
    for (const std::uint32_t age : {8u, 16u}) {
        wearer.age = age;
        for (const pet::Detail detail : {pet::Detail::Full, pet::Detail::Low}) {
            exact = checkShapes(assets, saved, wearer, detail) && exact;
        }
    }
    // A grown pet's file has its elder look too.
    exact = checkCoat(assets, saved, wearer, 8) && exact;
    exact = checkCoat(assets, saved, wearer, 16) && exact;
    return exact ? 0 : 1;
}

int checkPetDna(const char* install, const char* characterFile, const char* neighborhoodPackage) {
    const Saved saved = readSaved(characterFile);
    std::uint32_t guid = 0;
    ts2::dbpf::Package character{std::filesystem::path(characterFile)};
    for (const auto& e : character.entries()) {
        constexpr std::size_t kGuidAt = 0x40 + 2 * 0x0E;
        if (const auto body = character.read(e); e.key.type == ts2::types::kObjectDefinition && body.size() >= kGuidAt + 4) {
            std::memcpy(&guid, body.data() + kGuidAt, 4);
        }
    }
    ts2::dbpf::Package hood{std::filesystem::path(neighborhoodPackage)};
    std::optional<std::uint32_t> neighbor;
    for (const auto& e : hood.entries()) {
        if (e.key.type == ts2::sdsc::kType) {
            const auto record = ts2::sdsc::readRecord(hood.read(e));
            if (record && record->guid == guid) {
                neighbor = e.key.instance;
            }
        }
    }
    ts2::scene::Assets assets{std::filesystem::path(install)};
    const auto ours = ts2::sim::hoodsave::dnaProperties(ts2::sim::petGenes(assets, saved.aged));
    for (const auto& e : hood.entries()) {
        if (e.key.type == ts2::types::kSimDna && neighbor && e.key.instance == *neighbor) {
            const auto theirs = hood.read(e);
            const auto made = ours ? ts2::propset::writeXml(*ours) : std::vector<std::uint8_t>{};
            std::printf("neighbor %u: DNA %s (ours %zu bytes, game %zu)\n", *neighbor, made == theirs ? "the same" : "DIFFERS", made.size(), theirs.size());
            return made == theirs ? 0 : 1;
        }
    }
    std::printf("the neighborhood has no DNA for GUID 0x%08X\n", guid);
    return 1;
}
