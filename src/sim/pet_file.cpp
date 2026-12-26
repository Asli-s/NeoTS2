#include "sim/pet_file.hpp"

#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/rcol.hpp"
#include "formats/reference_list.hpp"
#include "formats/scenegraph.hpp"
#include "parse_float.hpp"
#include "scene/age_data.hpp"
#include "scene/assets.hpp"
#include "scene/pet_build.hpp"
#include "scene/pet_coat.hpp"
#include "sim/character_models.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <format>
#include <future>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace ts2::sim {

namespace {

namespace pet = scene::pet;
namespace sg = scenegraph;

constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
constexpr std::uint32_t kAgeDataType = 0xAC598EAC, kPartType = 0xEBCF3E27, kResourceListType = 0xAC506764, kModelType = 0xE519C933,
                        kShapeType = 0xFC6EB1F7, kNodeType = 0x7BA3838C, kMeshType = 0xAC4F8687, kMaterialType = 0x49596978;
constexpr std::uint32_t kAdultFlag = 8, kElderFlag = 16, kYoungFlag = 32, kFemale = 1;
constexpr std::uint32_t kWholeLook = 0xFFFFFFFF;  // validparts with nothing left to draw
constexpr const char* kNullGuid = "00000000-0000-0000-0000-000000000000";

using Props = std::map<std::string, std::string>;

dbpf::ResourceKey ownKey(std::uint32_t type, const std::string& name) {
    const hash::ScenegraphKey key = hash::scenegraphKey(name);
    return {type, kOwnGroup, key.instance, key.instanceHigh};
}

void add(dbpf::PackageImage& package, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    package.resources.push_back(dbpf::storeResource(key, body));
    package.dataOrder.push_back(package.resources.size() - 1);
}

propset::Property number(const std::string& name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}
propset::Property text(const std::string& name, const std::string& value) {
    return {propset::kStringType, name, 0, value, {}};
}

std::vector<std::uint8_t> resourceList(const std::vector<dbpf::ResourceKey>& keys) {
    std::vector<sg::Link> links;
    for (const dbpf::ResourceKey& k : keys) {
        links.push_back({k.type, k.group, k.instance, k.instanceHigh});
    }
    return reflist::write(links);
}

// A resource of the outfit by type and key, whatever group a link names it in.
const TemplateResource* find(std::span<const TemplateResource> outfit, std::uint32_t type, std::uint32_t instance, std::uint32_t instanceHigh = 0) {
    const auto it = std::find_if(outfit.begin(), outfit.end(), [&](const TemplateResource& r) {
        return r.key.type == type && r.key.instance == instance && r.key.instanceHigh == instanceHigh;
    });
    return it != outfit.end() ? &*it : nullptr;
}

const TemplateResource& needed(std::span<const TemplateResource> outfit, std::uint32_t type, std::uint32_t instance, std::uint32_t instanceHigh = 0) {
    const TemplateResource* r = find(outfit, type, instance, instanceHigh);
    if (r == nullptr) {
        throw std::runtime_error("a pet's outfit lacks part of its look");
    }
    return *r;
}

// A catalog mesh under a new name, with each group's points and normals from `built`.
std::vector<std::uint8_t> newPartMesh(std::span<const std::uint8_t> catalogMesh, const std::string& stem, std::uint32_t group, const pet::Part& built) {
    constexpr std::uint32_t kPositions = 0x5B830781, kNormals = 0x3B83078B;
    rcol::Resource resource = rcol::read(catalogMesh);
    auto* mesh = resource.blocks.size() == 1 ? std::get_if<rcol::Mesh>(&resource.blocks[0]) : nullptr;
    if (mesh == nullptr || mesh->groups.size() != built.size()) {
        throw std::runtime_error("a pet's part doesn't fit its catalog mesh");
    }
    for (std::size_t i = 0; i < built.size(); ++i) {
        if (mesh->groups[i].link >= mesh->links.size()) {
            throw std::runtime_error("a pet's catalog mesh has a group without points");
        }
        for (const std::uint16_t e : mesh->links[mesh->groups[i].link].elements) {
            if (e >= mesh->elements.size() || mesh->elements[e].stream != 0) {
                continue;
            }
            auto& element = mesh->elements[e];
            if (element.identity != kPositions && element.identity != kNormals) {
                continue;
            }
            const std::vector<float>& values = element.identity == kPositions ? built[i].positions : built[i].normals;
            if (element.data.size() != values.size() * sizeof(float)) {
                throw std::runtime_error("a pet's part doesn't fit its catalog mesh");
            }
            std::memcpy(element.data.data(), values.data(), element.data.size());
        }
    }
    mesh->name.name = ownGroupName(group, stem + "_gmdc");
    return rcol::write(resource);
}

struct MaterialLook {
    std::string name;
    std::vector<pet::CoatLayer> layers;
    std::vector<std::string> overlays;
    bool eye = false, seeThrough = false;
    std::uint32_t age = 0, gender = 0, species = 0;  // as the material's parameters number them
};

// A coat material: the lowest layer's catalog material, or a see-through group's own, with the
// layers to draw over it.
std::vector<std::uint8_t> newCoatMaterial(std::span<const std::uint8_t> catalogMaterial, std::uint32_t group, const MaterialLook& look) {
    rcol::Resource resource = rcol::read(catalogMaterial);
    auto* material = resource.blocks.size() == 1 ? std::get_if<rcol::Material>(&resource.blocks[0]) : nullptr;
    if (material == nullptr) {
        throw std::runtime_error("a pet's catalog material isn't one material");
    }
    Props p(material->properties.begin(), material->properties.end());
    for (std::size_t i = 0; i < look.layers.size(); ++i) {
        const pet::CoatLayer& l = look.layers[i];
        const std::string n = std::to_string(i);
        p["baseTexture" + n] = l.color.texture;
        if (!l.mask.texture.empty()) {
            p["baseMask" + n] = l.mask.texture;
        }
        if (l.amount < 255) {
            p["baseMaskAmount" + n] = std::to_string(l.amount);
        }
    }
    p["cafHairTone"] = p["cafSkinTone"] = kNullGuid;
    p["cafNumOverlays"] = std::to_string(look.overlays.size());
    for (std::size_t i = 0; i < look.overlays.size(); ++i) {
        p["cafOverlay" + std::to_string(i)] = look.overlays[i] + ",";
    }
    const std::string composite = pet::compositeName(look.layers);
    p["compositeBaseTextureName"] = composite;
    p["numTexturesToComposite"] = std::to_string(look.layers.size());
    p["paramAge"] = std::to_string(look.age);
    p["paramGender"] = std::to_string(look.gender);
    p["paramSpecies"] = std::to_string(look.species);
    if (look.eye) {
        p["eyeGizmoEnable"] = "true";
    }
    if (look.seeThrough) {
        p["diffuseCompositeTextureFormat"] = "RGBA";
        p["outputDiffuseCompositeTextureAlpha"] = "true";
        p["simHairFlag"] = "true";
        p["stdMatAlphaBlendMode"] = "blend";
    }
    const std::string base = p["stdMatBaseTextureName"];
    material->properties.assign(p.begin(), p.end());
    material->type = "SimSkin";
    std::string lower = look.name;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    material->description = lower;
    material->name.name = ownGroupName(group, look.name + "_txmt");
    material->textures = {composite, base};
    return rcol::write(resource);
}

std::vector<std::uint8_t> skinPart(std::uint32_t age, std::uint32_t gender, std::uint32_t species, std::uint32_t parts) {
    return propset::writeBinary({number("version", 6),
                                 number("product", 0xFFFF),
                                 number("age", age),
                                 number("gender", gender),
                                 number("species", species),
                                 number("parts", parts),
                                 number("outfit", parts),
                                 number("flags", 1),
                                 text("name", ""),
                                 text("creator", kNullGuid),
                                 text("family", kNullGuid),
                                 {propset::kFloatType, "genetic", 0, {}, {}},
                                 {propset::kIntType, "priority", 0, {}, {}},
                                 text("type", "skin"),
                                 text("skintone", kNullGuid),
                                 text("hairtone", kNullGuid),
                                 number("category", 0),
                                 number("shoe", 0),
                                 number("fitness", 0),
                                 number("resourcekeyidx", 0),
                                 number("shapekeyidx", 1),
                                 number("numoverrides", 0)});
}

// The last number of a part's model, which tells the parts apart.
std::uint32_t modelValue(std::uint32_t bits) {
    if ((bits & pet::kTailParts) != 0) {
        return 14;
    }
    if ((bits & pet::kEarParts) != 0) {
        return 15;
    }
    return bits == pet::kFacePart ? 9 : 3;
}

// One mesh of the pet, in the order the game numbers a life stage's parts.
struct Piece {
    std::uint32_t bits = 0;
    const scene::MeshSource* full = nullptr;
    const scene::MeshSource* low = nullptr;
    const pet::Part* mesh = nullptr;
    const pet::Part* lowMesh = nullptr;
    const pet::Part* stock = nullptr;  // the catalog's groups, with their materials
    std::vector<GripAdjust> joints;
};

std::vector<Piece> piecesOf(const pet::BuiltPet& full, const pet::BuiltPet& low) {
    std::vector<Piece> out;
    const auto addPart = [&](const pet::BuiltPart& part, const pet::BuiltPart& far) {
        const bool hasLow = !far.base.mesh.empty();
        Piece p{part.bits, &part.base.source, hasLow ? &far.base.source : nullptr, &part.mesh, hasLow ? &far.mesh : nullptr, &part.base.mesh, {}};
        for (const std::string& joint : part.base.jointOrder) {
            const pet::JointPlace& at = part.joints.at(joint);
            GripAdjust grip{joint, {}, {}};
            std::copy(at.translation.begin(), at.translation.end(), grip.translation.begin());
            std::copy(at.rotation.begin(), at.rotation.end(), grip.rotation.begin());
            p.joints.push_back(std::move(grip));
        }
        out.push_back(std::move(p));
        for (const pet::BuiltOverlay& o : full.overlays) {
            if (o.bits == part.bits) {
                const auto twin = std::find_if(low.overlays.begin(), low.overlays.end(), [&](const pet::BuiltOverlay& l) { return l.catalog.record == o.catalog.record; });
                const bool hasTwin = twin != low.overlays.end();
                out.push_back({part.bits, &o.catalog.source, hasTwin ? &twin->catalog.source : nullptr, &o.mesh, hasTwin ? &twin->mesh : nullptr, &o.catalog.mesh, {}});
            }
        }
    };
    addPart(full.face, low.face);
    addPart(full.body, low.body);
    addPart(full.tail, low.tail);
    if (full.ears && low.ears) {
        addPart(*full.ears, *low.ears);
    }
    return out;
}

// The number of a pet's life stage in the names of its parts.
int stageNumber(std::uint32_t age) {
    return age == kYoungFlag ? 5 : age == kElderFlag ? 4 : 3;
}

// Writes the pet's parts one life stage after the other.
class PartWriter {
public:
    PartWriter(dbpf::PackageImage& package, scene::Assets& assets, const PetLookParts& parts, const Props& aged, std::span<const std::uint8_t> skeleton)
        : package_(package), assets_(assets), parts_(parts), aged_(aged), skeleton_(skeleton), counter_(parts.materialCounter) {}

    // The part bits of the stage's skin parts and the key of each.
    std::vector<std::pair<std::uint32_t, dbpf::ResourceKey>> addStage(std::uint32_t age);

private:
    std::string materialName(int stage, std::uint32_t gender);
    void addMaterials(const Piece& piece, const pet::Coat& coat, int stage, std::vector<OverlaySubset>& subsets);

    dbpf::PackageImage& package_;
    scene::Assets& assets_;
    const PetLookParts& parts_;
    const Props& aged_;
    std::span<const std::uint8_t> skeleton_;
    std::uint32_t counter_;
    std::uint32_t instance_ = 1;
};

std::string PartWriter::materialName(int stage, std::uint32_t gender) {
    constexpr int kMaxSkips = 1 << 20;  // so a folder holding every name can't hold the save up
    for (int skips = 0; skips < kMaxSkips; ++skips) {
        std::string name = faceMaterialName(counter_++, stage, gender);
        const hash::ScenegraphKey key = hash::scenegraphKey(name + "_txmt");
        if (!parts_.takenMaterials.contains(static_cast<std::uint64_t>(key.instanceHigh) << 32 | key.instance)) {
            return name;
        }
    }
    throw std::runtime_error("no free name for a pet's material");
}

void PartWriter::addMaterials(const Piece& piece, const pet::Coat& coat, int stage, std::vector<OverlaySubset>& subsets) {
    for (const pet::Group& g : *piece.stock) {
        // The large dog's face mesh has two groups named "teethtongue", and the shape lists one.
        const bool listed = std::any_of(subsets.begin(), subsets.end(), [&](const OverlaySubset& s) { return s.subset == g.name; });
        if (g.material.empty() || listed) {
            continue;
        }
        const pet::CoatKind kind = pet::coatKindOf(g.name, coat.hasSecondEye);
        const std::uint32_t gender = propset::number(aged_, "gender") == kFemale ? 1 : 0;
        // Species are numbered by their flag's place: 1 a large dog, 2 a small one, 3 a cat.
        std::uint32_t species = 0;
        for (std::uint32_t flag = propset::number(aged_, "species"); flag > 1; flag >>= 1) {
            ++species;
        }
        if (kind == pet::CoatKind::None) {
            // A beard, eyebrows and a poodle's puffs wear a copy of the catalog's material, or the
            // catalog's own when it can't be read.
            std::string worn = g.material.substr(g.material.find('!') + 1);
            if (const pet::CoatMaterial stock = pet::coatMaterial(assets_, g.material); !stock.bytes.empty()) {
                worn = materialName(stage, gender);
                add(package_, ownKey(kMaterialType, worn + "_txmt"),
                    newOverlayMaterial(stock.bytes, parts_.group, worn, static_cast<int>(species)));
            }
            std::transform(worn.begin(), worn.end(), worn.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            subsets.push_back({g.name, worn});
            continue;
        }
        const auto layers = coat.layers.find(kind);
        if (layers == coat.layers.end() || layers->second.empty()) {
            throw std::runtime_error("a pet's coat has no layer for " + g.name);
        }
        MaterialLook look;
        look.layers = layers->second;
        look.overlays = kind == pet::CoatKind::SecondEye ? std::vector<std::string>{} : coat.overlays;
        look.eye = g.name == "eyel" || g.name == "eyer" || g.name == "leyes" || g.name == "reyes";
        look.seeThrough = pet::isSeeThrough(g.name);
        look.age = static_cast<std::uint32_t>(stage);
        look.gender = gender;
        look.species = species;
        std::vector<std::uint8_t> catalog = look.layers[0].color.bytes;
        if (look.seeThrough) {
            pet::CoatMaterial stock = pet::coatMaterial(assets_, g.material);
            if (stock.bytes.empty()) {
                throw std::runtime_error("a pet's see-through fur has no material");
            }
            catalog = stock.bytes;
            look.layers[0].mask = std::move(stock);
        }
        look.name = materialName(stage, look.gender);
        add(package_, ownKey(kMaterialType, look.name + "_txmt"), newCoatMaterial(catalog, parts_.group, look));
        std::string lower = look.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        subsets.push_back({g.name, lower});
    }
}

std::vector<std::pair<std::uint32_t, dbpf::ResourceKey>> PartWriter::addStage(std::uint32_t age) {
    const int stage = stageNumber(age);
    const pet::Wearer wearer{age, propset::number(aged_, "gender"), propset::number(aged_, "species")};
    const pet::BuiltPet full = pet::buildPet(assets_, aged_, wearer, pet::Detail::Full);
    const pet::BuiltPet low = pet::buildPet(assets_, aged_, wearer, pet::Detail::Low);
    const pet::Coat coat = pet::loadCoat(assets_, aged_, wearer);
    std::vector<std::pair<std::uint32_t, dbpf::ResourceKey>> out;
    // Packing the meshes takes most of the time, so each is packed on a thread of its own.
    std::vector<std::pair<std::size_t, std::future<decltype(dbpf::storeResource({}, {}))>>> meshes;
    const auto addMesh = [&](const std::string& stem, const scene::MeshSource& source, const pet::Part& built) {
        package_.dataOrder.push_back(package_.resources.size());
        meshes.emplace_back(package_.resources.size(), std::async(std::launch::async, [&source, &built, stem, group = parts_.group] {
            return dbpf::storeResource(ownKey(kMeshType, stem + "_gmdc"), newPartMesh(source.mesh, stem, group, built));
        }));
        package_.resources.emplace_back();
    };
    int part = 0;
    for (const Piece& piece : piecesOf(full, low)) {
        const std::string stem = "age" + std::to_string(stage) + "_" + std::to_string(part);
        add(package_, ownKey(kNodeType, stem + "_gmnd"), newPartNode(piece.full->node, stem, parts_.group));
        addMesh(stem, *piece.full, *piece.mesh);
        if (piece.low != nullptr) {
            add(package_, ownKey(kNodeType, stem + "LOD15_gmnd"), newPartNode(piece.low->node, stem + "LOD15", parts_.group));
            addMesh(stem + "LOD15", *piece.low, *piece.lowMesh);
        }
        std::vector<OverlaySubset> subsets;
        addMaterials(piece, coat, stage, subsets);
        add(package_, ownKey(kShapeType, stem + "0_shpe"), newPartShape(stem, piece.low != nullptr, parts_.group, subsets));
        add(package_, ownKey(kModelType, stem + "_cres"), newFaceModel(skeleton_, stage, parts_.group, piece.joints, meshMorphs(piece.full->mesh), part, PetModel{subsets.size(), modelValue(piece.bits)}));
        const dbpf::ResourceKey key{kPartType, kOwnGroup, instance_, 0};
        add(package_, key, skinPart(age, wearer.gender, wearer.species, piece.bits));
        if (instance_ != 1) {
            add(package_, {kResourceListType, kOwnGroup, instance_, 0}, resourceList({ownKey(kModelType, stem + "_cres"), {}}));
        }
        out.emplace_back(piece.bits, key);
        ++instance_;
        ++part;
    }
    for (auto& [at, mesh] : meshes) {
        package_.resources[at] = mesh.get();
    }
    return out;
}

// The look's age data for the new pet, every outfit wearing its own parts, with the resource list
// that data points into.
void addAgeData(dbpf::PackageImage& package, const PetLook& look,
                const std::vector<std::pair<std::uint32_t, dbpf::ResourceKey>>& worn, int stage) {
    // The outfit categories, each of which wears all of the pet's parts.
    constexpr std::array<std::uint32_t, 8> kCategories{0x1, 0x8, 0x10, 0x20, 0x40, 0x100, 0x200, 0x1000};
    std::map<std::uint32_t, std::vector<dbpf::ResourceKey>> lists;
    for (const auto& [bits, key] : worn) {
        for (const std::uint32_t category : kCategories) {
            lists[category << 16 | bits].push_back(key);
        }
    }
    std::vector<dbpf::ResourceKey> references{ownKey(kModelType, "age" + std::to_string(stage) + "_0_cres"),
                                              {},
                                              {look.skeleton.type, look.skeleton.group, look.skeleton.instance, look.skeleton.instanceHigh}};
    std::vector<propset::Property> made = look.ageData;
    const bool wearsCollar = std::ranges::any_of(made, [](const propset::Property& p) { return p.name == "numpacc" && p.word != 0; });
    if (const auto allowed = std::ranges::find(made, "allowedparts", &propset::Property::name); allowed != made.end()) {
        constexpr std::uint32_t kFurCards = 0x20;
        allowed->word = kFurCards;
        for (const auto& [bits, key] : worn) {
            allowed->word |= bits;
        }
    }
    std::erase_if(made, [&](const propset::Property& p) { return p.name == "creatorid" || (p.name == "numpacc" && !wearsCollar); });
    const std::vector<propset::Property> out = petAgeData(made, {}, lists, references[2], references);
    add(package, {kAgeDataType, kOwnGroup, 1, 0}, propset::writeBinary(out));
    add(package, {kResourceListType, kOwnGroup, 1, 0}, resourceList(references));
}

Props ageDataOf(const PetLook& look) {
    return propset::parse(propset::writeBinary(look.ageData));
}

void addLook(dbpf::PackageImage& package, scene::Assets& assets, const PetLookParts& parts, const Props& aged, const std::set<std::uint32_t>& stages) {
    const std::uint32_t age = propset::number(aged, "age");
    const auto skeleton = assets.byKey(parts.look.skeleton);
    if (!skeleton) {
        throw std::runtime_error("a pet's look names no skeleton the catalog has");
    }
    PartWriter writer(package, assets, parts, aged, *skeleton);
    std::vector<std::pair<std::uint32_t, dbpf::ResourceKey>> worn;
    // A puppy's own parts come first.
    std::vector<std::uint32_t> order(stages.begin(), stages.end());
    std::stable_partition(order.begin(), order.end(), [](std::uint32_t stage) { return stage == kYoungFlag; });
    for (const std::uint32_t stage : order) {
        auto written = writer.addStage(stage);
        if (stage == age) {
            worn = std::move(written);
        }
    }
    addAgeData(package, parts.look, worn, stageNumber(age));
}

} // namespace

Genome petGenes(scene::Assets& assets, const Props& ageData) {
    const auto value = [&](const std::string& name, const char* missing = "") {
        const auto it = ageData.find(name);
        return it != ageData.end() ? it->second : std::string(missing);
    };
    Genome out;
    const auto put = [&](std::uint32_t gene, const std::string& v) { out[gene] = {v, v}; };
    put(kEyeGene, value("eyecolor", kNullGuid));
    put(kSecondEyeGene, value("alteyecolor", kNullGuid));
    put(kTailGene, kNullGuid);
    put(kEarGene, kNullGuid);
    for (const auto& [name, family] : ageData) {
        if (name.starts_with("petbodyoption")) {
            const std::uint32_t bits = pet::bodyOptionBits(assets, {{name, family}});
            if ((bits & pet::kTailParts) != 0) {
                put(kTailGene, family);
            } else if ((bits & pet::kEarParts) != 0) {
                put(kEarGene, family);
            }
        }
    }
    put(kCoatShapeGene, value("coatshapemod", kNullGuid));
    put(kCoatShapeAmountGene, std::format("{:.6f}", std::strtof(value("coatshapemodamt", "0").c_str(), nullptr)));
    put(kCoatFlagsGene, value("coatflags", "0"));
    const auto putList = [&](std::uint32_t countGene, const char* count, std::initializer_list<std::pair<std::uint32_t, const char*>> lists) {
        const std::uint32_t n = std::min(propset::number(ageData, count), kMostListGenes);
        put(countGene, std::to_string(n));
        for (std::uint32_t i = 0; i < n; ++i) {
            for (const auto& [first, name] : lists) {
                put(first + i, value(name + std::to_string(i)));
            }
        }
    };
    putList(kCoatLayersGene, "coatlayers", {{kCoatColourGenes, "coattex"}, {kCoatMaskGenes, "coatmask"}, {kCoatAmountGenes, "coatmaskamt"}});
    putList(kShapeStepsGene, "numpsd", {{kShapeStepGenes, "psd"}});
    putList(kMeshOverlaysGene, "numpbd", {{kMeshOverlayGenes, "pbd"}});
    return out;
}

Genome petGenes(scene::Assets& assets, const PetLook& look) {
    return petGenes(assets, ageDataOf(look));
}

bool petOutfitFits(std::span<const TemplateResource> outfit, const pet::Wearer& who) {
    return std::ranges::any_of(outfit, [&](const TemplateResource& r) {
        if (r.key.type != kAgeDataType || r.key.instance != 1) {
            return false;
        }
        const Props aged = propset::parse(r.body);
        return (propset::number(aged, "age") & who.age) != 0 && (propset::number(aged, "gender") & who.gender) != 0 &&
               (propset::number(aged, "species") & who.species) != 0;
    });
}

PetLook outfitPetLook(std::span<const TemplateResource> outfit) {
    const TemplateResource& ageData = needed(outfit, kAgeDataType, 1);
    const auto properties = propset::readBinary(ageData.body);
    if (!properties) {
        throw std::runtime_error("a pet's outfit has age data that can't be read");
    }
    const Props aged = propset::parse(ageData.body);
    const std::uint32_t age = propset::number(aged, "age"), species = propset::number(aged, "species");
    if ((age != kAdultFlag && age != kElderFlag) || (species != 2 && species != 4 && species != 8)) {
        throw std::runtime_error("a pet's outfit isn't for a grown or elder pet");
    }
    if (propset::number(aged, "validparts") != kWholeLook) {
        throw std::runtime_error("a pet's outfit leaves part of its look to be drawn, which isn't known yet");
    }
    const auto links = reflist::parse(needed(outfit, kResourceListType, 1).body);
    const std::uint32_t at = propset::number(aged, "skeletonkeyidx");
    if (at >= links.size()) {
        throw std::runtime_error("a pet's outfit names no skeleton");
    }
    PetLook look{*properties, links[at], {}};
    for (const TemplateResource& r : outfit) {
        if (r.key.type == kPartType) {
            look.stages.insert(propset::number(propset::parse(r.body), "age"));
        }
    }
    if (!look.stages.contains(age) || std::any_of(look.stages.begin(), look.stages.end(), [](std::uint32_t s) { return s != kAdultFlag && s != kElderFlag; })) {
        throw std::runtime_error("a pet's outfit has parts of an age that isn't known");
    }
    return look;
}

PetLook breedPetLook(const pet::Breed& breed, const pet::Wearer& who, int skin) {
    if (who.age != kAdultFlag && who.age != kElderFlag) {
        throw std::runtime_error("a pet made without an outfit isn't grown or elder");
    }
    PetLook look{breed.ageData, breed.skeleton, {who.age, kElderFlag}};
    const auto set = [&](const propset::Property& value) {
        const auto it = std::find_if(look.ageData.begin(), look.ageData.end(), [&](const propset::Property& p) { return p.name == value.name; });
        if (it == look.ageData.end()) {
            throw std::runtime_error("a pet's breed lacks part of its age data");
        }
        *it = value;
    };
    set(number("product", 0));
    set(number("age", who.age));
    set(number("gender", who.gender));
    set(number("species", who.species));
    set(number("validparts", kWholeLook));
    if (skin >= 1 && skin <= 4) {
        set(text("skincolor", std::format("{:08}-0000-0000-0000-000000000000", skin)));
    }
    return look;
}

std::vector<propset::Property> petAgeData(std::span<const propset::Property> saved, const std::map<std::string, std::string>& changed,
                                          const std::map<std::uint32_t, std::vector<dbpf::ResourceKey>>& lists,
                                          dbpf::ResourceKey skeleton, std::vector<dbpf::ResourceKey>& references) {
    static constexpr std::array kShared{"age", "gender", "species", "allowedparts", "stretch", "skincolor", "haircolor", "eyecolor", "fitness", "validparts", "activecat"};
    const auto place = [&](const dbpf::ResourceKey& key) {
        const auto at = std::find_if(references.begin(), references.end(), [&](const dbpf::ResourceKey& k) { return k == key; });
        if (at != references.end()) {
            return static_cast<std::uint32_t>(at - references.begin());
        }
        references.push_back(key);
        return static_cast<std::uint32_t>(references.size() - 1);
    };
    const auto isList = [](const std::string& name) {
        if (name.starts_with("listcnt")) {
            return true;
        }
        // Older data names them ls0, lk0 and le0_0, newer data lss0, lks0 and les0_0.
        const std::string_view rest = std::string_view(name).substr(std::min<std::size_t>(name.size(), 2));
        const std::size_t digit = rest.starts_with('s') ? 1 : 0;
        return (name.starts_with("ls") || name.starts_with("lk") || name.starts_with("le")) && rest.size() > digit &&
               std::isdigit(static_cast<unsigned char>(rest[digit])) != 0;
    };
    const auto isOverlay = [](const std::string& name) { return name == "numpbd" || name.starts_with("pbd"); };
    const auto named = [&](std::string_view name) {
        return std::find_if(saved.begin(), saved.end(), [&](const propset::Property& p) { return p.name == name; });
    };
    const auto creator = named("creatorid");
    std::vector<propset::Property> out;
    const auto addLists = [&] {
        out.push_back(creator != saved.end() ? *creator : text("creatorid", kNullGuid));
        out.push_back(number("listcntStd", static_cast<std::uint32_t>(lists.size())));
        std::size_t n = 0;
        for (const auto& [key, keys] : lists) {
            const std::string i = std::to_string(n++);
            out.push_back(text("lss" + i, std::to_string(keys.size())));
            out.push_back(text("lks" + i, std::to_string(key)));
            for (std::size_t j = 0; j < keys.size(); ++j) {
                out.push_back(number("les" + i + "_" + std::to_string(j), place(keys[j])));
            }
        }
        out.push_back(number("listcntOverride", 0));
    };
    for (std::size_t i = 0; i < saved.size(); ++i) {
        propset::Property p = saved[i];
        if (isList(p.name) || p.name == "creatorid") {
            continue;
        }
        if (p.name == "skeletonkeyidx") {
            p = number(p.name, place(skeleton));
        } else if (const auto it = changed.find(p.name); it != changed.end() && std::find(kShared.begin(), kShared.end(), p.name) != kShared.end()) {
            if (p.type == propset::kStringType) {
                p.text = it->second;
            } else if (p.type == propset::kFloatType) {
                p.word = std::bit_cast<std::uint32_t>(parseFloat(it->second).value_or(std::bit_cast<float>(p.word)));
            } else {
                p.word = propset::number(changed, p.name);
            }
        }
        out.push_back(p);
        if (p.name == "activecat") {
            addLists();
        } else if (isOverlay(p.name) && (i + 1 == saved.size() || !isOverlay(saved[i + 1].name)) && named("numpacc") == saved.end()) {
            out.push_back(number("numpacc", 0));
        }
    }
    return out;
}

PetLook bornPetLook(scene::Assets& assets, const Genome& genes, std::uint32_t gender, std::uint32_t species) {
    constexpr std::uint32_t kCat = 8, kFullAmount = 255, kEveryday = 1;
    // The face, the body and the fur cards, which every pet has.
    constexpr std::uint32_t kPlainParts = 0x2A;
    constexpr const char* kPlainDogColour = "4d7b1f8e-0d23-4f13-b5d3-343f2dc9f1ee";
    constexpr const char* kPlainCatColour = "815e9f4a-2c5f-42eb-950d-5060cbd2567d";
    const auto gene = [&](std::uint32_t number) {
        const auto it = genes.find(number);
        return it != genes.end() ? it->second.dominant : std::string();
    };
    const auto guid = [&](std::uint32_t number) {
        const std::string value = gene(number);
        return value.empty() ? std::string(kNullGuid) : value;
    };
    const auto count = [&](std::uint32_t number) {
        return static_cast<std::uint32_t>(std::clamp<long>(std::strtol(gene(number).c_str(), nullptr, 10), 0, kMostListGenes));
    };
    std::vector<propset::Property> options;
    for (const auto& [name, number] : {std::pair{"petbodyoption0", kEarGene}, std::pair{"petbodyoption1", kTailGene}}) {
        if (const std::string family = guid(number); family != kNullGuid) {
            options.push_back(text(name, family));
        }
    }
    const std::uint32_t parts = kPlainParts | pet::bodyOptionBits(assets, propset::parse(propset::writeBinary(options)));
    PetLook look;
    auto& out = look.ageData;
    out = {number("product", 0),
           number("age", kYoungFlag),
           number("gender", gender),
           number("species", species),
           number("allowedparts", parts),
           {propset::kFloatType, "stretch", std::bit_cast<std::uint32_t>(1.0f), {}, {}},
           text("skincolor", guid(kSkinGene)),
           text("haircolor", guid(kHairGene)),
           text("eyecolor", guid(kEyeGene)),
           number("skeletonkeyidx", 2),
           number("fitness", 0),
           number("validparts", kWholeLook),
           number("activecat", kEveryday),
           text("alteyecolor", guid(kSecondEyeGene))};
    out.insert(out.end(), options.begin(), options.end());
    const auto addLayer = [&](std::uint32_t at, const std::string& colour, const std::string& mask, std::uint32_t amount) {
        const std::string i = std::to_string(at);
        out.push_back(text("coattex" + i, colour));
        out.push_back(text("coatmask" + i, mask));
        out.push_back(number("coatmaskamt" + i, amount));
    };
    const std::uint32_t layers = count(kCoatLayersGene);
    out.push_back(number("coatlayers", std::max(layers, 1u)));
    for (std::uint32_t i = 0; i < layers; ++i) {
        const long amount = std::strtol(gene(kCoatAmountGenes + i).c_str(), nullptr, 10);
        addLayer(i, gene(kCoatColourGenes + i), gene(kCoatMaskGenes + i), static_cast<std::uint32_t>(std::clamp<long>(amount, 0, kFullAmount)));
    }
    if (layers == 0) {
        addLayer(0, species == kCat ? kPlainCatColour : kPlainDogColour, "", kFullAmount);
    }
    const auto addList = [&](const std::string& counted, const std::string& name, std::uint32_t countGene, std::uint32_t first) {
        const std::uint32_t n = count(countGene);
        out.push_back(number(counted, n));
        for (std::uint32_t i = 0; i < n; ++i) {
            out.push_back(text(name + std::to_string(i), gene(first + i)));
        }
    };
    addList("numpsd", "psd", kShapeStepsGene, kShapeStepGenes);
    addList("numpbd", "pbd", kMeshOverlaysGene, kMeshOverlayGenes);
    out.push_back(number("coatflags", static_cast<std::uint32_t>(std::strtoul(gene(kCoatFlagsGene).c_str(), nullptr, 10))));
    out.push_back(text("coatshapemod", guid(kCoatShapeGene)));
    out.push_back({propset::kFloatType, "coatshapemodamt", std::bit_cast<std::uint32_t>(std::strtof(gene(kCoatShapeAmountGene).c_str(), nullptr)), {}, {}});
    constexpr std::uint32_t kSkeletonGroup = 0x1C0532FA;
    const hash::ScenegraphKey skeleton = hash::scenegraphKey(species == kCat ? "kuskel_cres" : "wuskel_cres");
    look.skeleton = {kModelType, kSkeletonGroup, skeleton.instance, skeleton.instanceHigh};
    look.stages = {kYoungFlag, kAdultFlag, kElderFlag};
    return look;
}

PetLook collarPictureLook(scene::Assets& assets, std::uint32_t gender, std::uint32_t species, const std::string& collar) {
    PetLook look = bornPetLook(assets, {{kMeshOverlaysGene, {"1", "1"}}, {kMeshOverlayGenes, {collar, collar}}}, gender, species);
    std::ranges::replace_if(look.ageData, [](const propset::Property& p) { return p.name == "age"; }, number("age", kAdultFlag));
    const hash::ScenegraphKey skeleton = hash::scenegraphKey(scene::skeletonOf(kAdultFlag, species) + "_cres");
    look.skeleton.instance = skeleton.instance;
    look.skeleton.instanceHigh = skeleton.instanceHigh;
    look.stages = {kAdultFlag};
    return look;
}

dbpf::PackageImage petCharacterPackage(scene::Assets& assets, std::span<const TemplateResource> templ, const NewCharacter& character,
                                       std::span<const std::uint8_t> installedPacks, const PetLookParts& parts) {
    dbpf::PackageImage package = newCharacterPackage(templ, character, installedPacks);
    addPetLook(package, assets, parts);
    return package;
}

void addPetLook(dbpf::PackageImage& package, scene::Assets& assets, const PetLookParts& parts) {
    addLook(package, assets, parts, ageDataOf(parts.look), parts.look.stages);
}

dbpf::PackageImage petLookPackage(scene::Assets& assets, const PetLookParts& parts) {
    dbpf::PackageImage package;
    const Props aged = ageDataOf(parts.look);
    addLook(package, assets, parts, aged, {propset::number(aged, "age")});
    return package;
}

} // namespace ts2::sim
