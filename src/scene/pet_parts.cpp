#include "scene/pet_parts.hpp"

#include "scene/newborn_face.hpp"
#include "scene/overlay_fit.hpp"
#include "scene/rig.hpp"

#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

namespace ts2::scene::pet {

namespace {

namespace sg = scenegraph;

constexpr std::uint32_t kBaseShape = 0x8C93E35C, kModifier = 0x0C93E3DE, kRegion = 0x8C93BF6C, kModel = 0x6C93B566, kMeshOverlay = 0x0C1FE246, kBodyOption = 0xD1954460;
constexpr std::uint32_t kTextureOverlay = 0x2C1FD8A1, kTxmt = 0x49596978;
constexpr std::uint32_t kShpe = 0xFC6EB1F7, kCres = 0xE519C933, kGmdc = 0xAC4F8687, kGmnd = 0x7BA3838C;
constexpr std::uint32_t kVertexIds = 0x114113C3, kSeamIds = 0x114113CD;

using Props = std::map<std::string, std::string>;

std::uint32_t number(const Props& p, const char* key) {
    const auto it = p.find(key);
    return it == p.end() ? 0 : static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10));
}

double real(const Props& p, const char* key, double fallback) {
    const auto it = p.find(key);
    return it == p.end() ? fallback : std::strtod(it->second.c_str(), nullptr);
}

std::string text(const Props& p, const char* key) {
    const auto it = p.find(key);
    return it == p.end() ? std::string() : it->second;
}

bool madeFor(const Props& p, std::uint32_t parts, const Wearer& w) {
    return (number(p, "age") & w.age) && (number(p, "gender") & w.gender) && (number(p, "species") & w.species) && (number(p, "parts") & parts);
}

// One four-byte number per vertex, or none when the element is missing or too short.
std::vector<std::uint32_t> perVertex(const sg::Mesh& mesh, const sg::ElementLink& link, std::uint32_t identity) {
    const sg::Element* e = mesh.find(link, identity);
    if (e == nullptr || link.vertexCount == 0) {
        return {};
    }
    const std::size_t width = e->data.size() / link.vertexCount;
    if (width < 4) {
        return {};
    }
    std::vector<std::uint32_t> out(link.vertexCount);
    for (std::size_t v = 0; v < out.size(); ++v) {
        std::memcpy(&out[v], e->data.data() + v * width, 4);
    }
    return out;
}

// The entry of a record's reference list that its property `index` picks, when it is of `type`.
std::optional<sg::Link> recordLink(Assets& assets, const sg::Link& key, const Props& p, const char* index, std::uint32_t type) {
    const auto refs = assets.skinResource({reflist::kType, key.group, key.instance, key.instanceHigh});
    if (!refs || !p.contains(index)) {
        return std::nullopt;
    }
    const auto links = reflist::parse(*refs);
    const std::size_t i = number(p, index);
    return i < links.size() && links[i].type == type ? std::optional(links[i]) : std::nullopt;
}

// A mesh's name without its "_tslocator_gmdc" end.
std::string meshStem(const sg::Mesh& mesh) {
    return mesh.name.substr(0, mesh.name.find("_tslocator"));
}

std::optional<MeshSource> recordSource(Assets& assets, const sg::Link& key, const Props& p, Detail detail = Detail::Full) {
    const auto link = recordLink(assets, key, p, "shapekeyidx", kShpe);
    auto full = link ? shapeMeshSource(assets, *link) : std::nullopt;
    if (!full || detail == Detail::Full) {
        return full;
    }
    // Base shapes and modifiers list the low mesh after the full one. Base models and region masks
    // don't, and their low mesh goes by the full one's name.
    if (auto low = shapeMeshSource(assets, *link, 1)) {
        return low;
    }
    const std::string stem = meshStem(sg::parseMesh(full->mesh)) + "LOD15_tslocator_";
    auto node = assets.byName(kGmnd, stem + "gmnd");
    auto mesh = assets.byName(kGmdc, stem + "gmdc");
    return node && mesh ? std::optional(MeshSource{std::move(*node), std::move(*mesh)}) : std::nullopt;
}

std::optional<sg::Mesh> recordMesh(Assets& assets, const sg::Link& key, const Props& p, Detail detail = Detail::Full) {
    const auto source = recordSource(assets, key, p, detail);
    return source ? std::optional(sg::parseMesh(source->mesh)) : std::nullopt;
}

// Gives each group the material its record's shape lists for it, or the record's own override.
void nameMaterials(Assets& assets, const sg::Link& key, const Props& p, Part& part) {
    const auto link = recordLink(assets, key, p, "shapekeyidx", kShpe);
    const auto shpe = link ? assets.byKey(*link) : std::nullopt;
    if (!shpe) {
        return;
    }
    for (const sg::ShapePart& s : sg::parseShape(*shpe).parts) {
        for (Group& g : part) {
            if (g.name == s.group) {
                g.material = s.material;
            }
        }
    }
    constexpr std::uint32_t kMostOverrides = 64;
    for (std::uint32_t i = 0; i < std::min(number(p, "numoverrides"), kMostOverrides); ++i) {
        const std::string name = "override" + std::to_string(i);
        const auto txmt = recordLink(assets, key, p, (name + "resourcekeyidx").c_str(), kTxmt);
        const auto bytes = txmt ? overrideMaterial(assets, key, *txmt) : std::nullopt;
        if (!bytes) {
            continue;
        }
        std::string material = sg::parseMaterial(*bytes).name;
        material = material.substr(material.find('!') + 1);
        material.resize(material.size() - (material.ends_with("_txmt") ? 5 : 0));
        for (Group& g : part) {
            if (g.name == text(p, (name + "subset").c_str())) {
                g.material = material;
            }
        }
    }
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool ownJoint(std::uint32_t parts, std::string_view joint) {
    const std::string_view region = jointRegion(joint);
    return ((parts & kFacePart) != 0 && region == "snout") || ((parts & kEarParts) != 0 && region == "cranium") ||
           ((parts & kBodyPart) != 0 && region == "body");
}

struct OverlayChoice {
    const PetRecord* record = nullptr;
    std::uint32_t parts = 0;
    std::int32_t colour = 0;
};

// The lowest colour stands in for the coat's.
void chooseOverlay(std::vector<OverlayChoice>& choices, const OverlayChoice& record, std::int32_t coatColour) {
    const auto old = std::find_if(choices.begin(), choices.end(), [&](const OverlayChoice& c) { return c.parts == record.parts; });
    if (old != choices.end()) {
        if (old->colour == coatColour || (record.colour != coatColour && record.colour >= old->colour)) {
            return;
        }
        choices.erase(old);
    }
    choices.push_back(record);
}

std::optional<Overlay> readOverlay(Assets& assets, const OverlayChoice& choice, Detail detail) {
    constexpr std::uint32_t kFur = 0, kFurCards = 11;  // subtypes
    const auto& [key, p] = *choice.record;
    const std::size_t from = detail == Detail::Low ? 1 : 0;
    const auto shape = recordLink(assets, key, p, "shapekeyidx", kShpe);
    auto source = shape ? shapeMeshSource(assets, *shape, from) : std::nullopt;
    if (!source) {
        return std::nullopt;
    }
    const auto maskShape = recordLink(assets, key, p, "maskshapekeyidx", kShpe);
    const auto mask = maskShape ? shapeMesh(assets, *maskShape, from) : std::nullopt;
    const std::uint32_t subtype = number(p, "subtype");
    Part mesh = partOf(sg::parseMesh(source->mesh));
    nameMaterials(assets, key, p, mesh);
    return Overlay{key, choice.parts, std::move(mesh), std::move(*source), mask ? partOf(*mask) : Part{}, subtype == kFur || subtype == kFurCards};
}

} // namespace

std::shared_ptr<const std::vector<PetRecord>> petRecords(Assets& assets, std::uint32_t type) {
    constexpr std::uint32_t kPets = 0xE;
    const std::string name = "pet records " + std::to_string(type);
    if (auto kept = assets.derived(name)) {
        return std::static_pointer_cast<const std::vector<PetRecord>>(kept);
    }
    auto records = std::make_shared<std::vector<PetRecord>>();
    assets.forEachSkinResource(type, [&](const sg::Link& key, const std::vector<std::uint8_t>& bytes) {
        Props p = propset::parse(bytes);
        if ((number(p, "species") & kPets) != 0) {
            records->push_back({key, std::move(p)});
        }
    });
    return std::static_pointer_cast<const std::vector<PetRecord>>(assets.keepDerived(name, std::move(records)));
}

Part partOf(const sg::Mesh& mesh) {
    Part part;
    for (const sg::Group& g : mesh.groups) {
        Group out;
        out.name = g.name;
        if (g.link < mesh.links.size()) {
            const sg::ElementLink& link = mesh.links[g.link];
            out.positions = sg::vertexFloats(mesh, link, sg::kPositions);
            out.normals = sg::vertexFloats(mesh, link, sg::kNormals);
            out.ids = perVertex(mesh, link, kVertexIds);
            out.seams = perVertex(mesh, link, kSeamIds);
            if (const sg::Element* c = mesh.find(link, sg::kColors)) {
                for (std::size_t v = 0; v * 4 + 3 < c->data.size(); ++v) {
                    out.alpha.push_back(static_cast<float>(c->data[v * 4 + 3]) / 255.0f);
                }
            }
        }
        out.indices = g.indices;
        part.push_back(std::move(out));
    }
    return part;
}

std::uint32_t bodyOptionBits(Assets& assets, const Props& ageData) {
    std::vector<std::string> options;
    for (const auto& [name, family] : ageData) {
        if (name.starts_with("petbodyoption") && !family.empty()) {
            options.push_back(family);
        }
    }
    std::uint32_t bits = 0;
    const auto records = petRecords(assets, kBodyOption);
    for (const auto& [key, p] : *records) {
        try {
            if (std::find(options.begin(), options.end(), text(p, "family")) != options.end()) {
                bits |= number(p, "parts");
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("pet: a body option that can't be read is left out: ") + ex.what());
        }
    }
    return bits;
}

std::uint32_t wornParts(std::uint32_t options, std::uint32_t species) {
    constexpr std::uint32_t kCat = 8;
    const std::uint32_t tail = options & kTailParts, ears = options & kEarParts;
    return kFacePart | kBodyPart | (tail != 0 ? tail : kPlainTail) | (species == kCat ? 0 : ears != 0 ? ears : kUpEars);
}

Joints jointsOf(std::span<const std::uint8_t> cres) {
    Joints out;
    for (const JointAdjust& a : jointAdjusts(sg::parseDataLists(cres))) {
        JointPlace j;
        j.translation = a.translation.value_or(j.translation);
        j.rotation = a.rotation.value_or(j.rotation);
        out.try_emplace(a.joint, j);
    }
    return out;
}

std::optional<BaseModel> baseModel(Assets& assets, std::uint32_t parts, const Wearer& wearer, Detail detail) {
    std::optional<BaseModel> found;
    const auto records = petRecords(assets, kModel);
    for (const auto& [key, p] : *records) {
        if (found) {
            break;
        }
        try {
            if (!madeFor(p, parts, wearer)) {
                continue;
            }
            if (auto source = recordSource(assets, key, p, detail)) {
                const sg::Mesh mesh = sg::parseMesh(source->mesh);
                found = BaseModel{partOf(mesh), {}, {}, std::move(*source)};
                if (detail == Detail::Low) {
                    break;
                }
                nameMaterials(assets, key, p, found->mesh);
                // The model record names no CRES, but the mesh's own model shares its name.
                if (const auto cres = assets.byName(kCres, meshStem(mesh) + "_cres")) {
                    found->joints = jointsOf(*cres);
                    std::erase_if(found->joints, [&](const auto& j) { return !ownJoint(parts, j.first); });
                    for (const JointAdjust& a : jointAdjusts(sg::parseDataLists(*cres))) {
                        if (found->joints.contains(a.joint)) {
                            found->jointOrder.push_back(a.joint);
                        }
                    }
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("pet: a model record that can't be read is left out: ") + ex.what());
        }
    }
    return found;
}

LoadedShapes loadShapes(Assets& assets, const Sculpt& sculpt, std::uint32_t part, const Wearer& wearer, Detail detail) {
    std::set<std::string> named{sculpt.coatShape};
    std::string regions = ";";
    for (const Step& s : sculpt.steps) {
        if (s.kind == Step::Kind::Regions) {
            regions += lower(s.target) + ";";
        } else {
            named.insert(s.target);
        }
    }
    LoadedShapes out;
    out.shapes.isTail = (part & kTailParts) != 0;
    const auto load = [&](const sg::Link& key, const Props& p) -> Shape {
        const auto mesh = recordMesh(assets, key, p, detail);
        if (!mesh) {
            return {};
        }
        out.meshes.push_back(partOf(*mesh));
        const auto skeleton = recordLink(assets, key, p, "skelkeyidx", kCres);
        const auto cres = skeleton ? assets.byKey(*skeleton) : std::nullopt;
        if (!cres) {
            return {&out.meshes.back(), nullptr};
        }
        out.joints.push_back(jointsOf(*cres));
        return {&out.meshes.back(), &out.joints.back()};
    };
    for (const std::uint32_t type : {kBaseShape, kModifier, kRegion}) {
        const auto records = petRecords(assets, type);
        for (const auto& [key, p] : *records) {
            try {
                if (type == kRegion) {
                    if (!madeFor(p, ~0u, wearer)) {
                        continue;
                    }
                    const std::string region = lower(text(p, "name"));
                    if (regions.find(";" + region + ";") == std::string::npos) {
                        continue;
                    }
                    const Part*& mask = out.shapes.regionMasks[region];
                    if (!madeFor(p, part, wearer)) {
                        continue;
                    }
                    if (mask == nullptr) {
                        mask = &out.meshes.emplace_back();
                    }
                    if (mask->empty()) {
                        if (const auto mesh = recordMesh(assets, key, p, detail)) {
                            mask = &out.meshes.emplace_back(partOf(*mesh));
                        }
                    }
                    continue;
                }
                if (!madeFor(p, part, wearer) || !named.contains(text(p, "family"))) {
                    continue;
                }
                if (type == kBaseShape) {
                    const std::string family = text(p, "family");
                    if (!out.shapes.baseShapes.contains(family)) {
                        out.shapes.baseShapes[family] = load(key, p);
                    }
                } else {
                    const auto validRange = p.contains("validrange") ? static_cast<int>(number(p, "validrange")) : 3;
                    out.shapes.modifiers[text(p, "family")].push_back(
                        {validRange, real(p, "positivescale", 1), real(p, "negativescale", 1), load(key, p)});
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("pet: a shape record that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

std::vector<Overlay> loadOverlays(Assets& assets, const Props& ageData, const Wearer& wearer, Detail detail) {
    constexpr std::size_t kMaxOverlays = 256;  // a broken file could claim any number
    std::vector<std::string> families;
    for (const auto& [count, stem] : {std::pair{"numpbd", "pbd"}, std::pair{"numpacc", "pacc"}}) {
        for (std::size_t i = 0; i < std::min<std::size_t>(number(ageData, count), kMaxOverlays); ++i) {
            const std::string entry = text(ageData, (stem + std::to_string(i)).c_str());
            families.push_back(entry.substr(0, entry.find(':')));
        }
    }
    if (families.empty()) {
        return {};
    }
    const std::uint32_t worn = wornParts(bodyOptionBits(assets, ageData), wearer.species);
    const std::string coat = text(ageData, "coattex0");
    std::uint32_t colour = 0;
    const auto coats = petRecords(assets, kTextureOverlay);
    for (const auto& [key, p] : *coats) {
        if (colour == 0 && !coat.empty() && text(p, "family") == coat) {
            colour = number(p, "coatcolor");
        }
    }
    std::vector<std::vector<OverlayChoice>> chosen(families.size());
    const auto records = petRecords(assets, kMeshOverlay);
    for (const PetRecord& record : *records) {
        const Props& p = record.properties;
        const std::uint32_t parts = number(p, "parts");
        for (std::size_t i = 0; i < families.size(); ++i) {
            if (!families[i].empty() && text(p, "family") == families[i] && madeFor(p, ~0u, wearer) && (parts & ~worn) == 0) {
                chooseOverlay(chosen[i], {&record, parts, static_cast<std::int32_t>(number(p, "coatcolor"))}, static_cast<std::int32_t>(colour));
            }
        }
    }
    std::vector<Overlay> out;
    for (const auto& family : chosen) {
        for (const OverlayChoice& choice : family) {
            try {
                if (auto overlay = readOverlay(assets, choice, detail)) {
                    out.push_back(std::move(*overlay));
                }
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("pet: an overlay record that can't be read is left out: ") + ex.what());
            }
        }
    }
    return out;
}

} // namespace ts2::scene::pet
