#include "sim/character_look.hpp"

#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/rcol.hpp"
#include "formats/reference_list.hpp"
#include "formats/scenegraph.hpp"
#include "parse_float.hpp"
#include "sim/pet_file.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cstdlib>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <stdexcept>
#include <string>
#include <vector>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kAgeDataType = 0xAC598EAC;
constexpr std::uint32_t kPartType = 0xEBCF3E27;
constexpr std::uint32_t kResourceListType = 0xAC506764;
constexpr std::uint32_t kModelType = 0xE519C933;
constexpr std::uint32_t kFaceShapeType = 0xCCCEF852;
constexpr std::uint32_t kOwnGroup = 0xFFFFFFFF;
// The skeleton every baby's age data names.
constexpr dbpf::ResourceKey kBabySkeleton{kModelType, 0x1C0532FA, 0xFFF2F1EC, 0x32F5382F};

// The ages a new Sim's look is made for, in the order the game makes them: the age number in the
// model's name and the age flag.
struct Age {
    int number;
    std::uint32_t flag;
};
constexpr std::array<Age, 7> kAges{{{5, 0x20}, {0, 0x01}, {1, 0x02}, {2, 0x04}, {7, 0x40}, {3, 0x08}, {4, 0x10}}};

constexpr std::uint32_t kEveryday = 0x1, kSkin = 0x80;
constexpr std::uint32_t kHairPart = 0x1, kFacePart = 0x2, kBodyPart = 0x8;

propset::Property number(const char* name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}
propset::Property signedNumber(const char* name, std::int32_t value) {
    return {propset::kIntType, name, static_cast<std::uint32_t>(value), {}, {}};
}
propset::Property text(const std::string& name, const std::string& value) {
    return {propset::kStringType, name, 0, value, {}};
}
propset::Property real(const char* name, float value) {
    return {propset::kFloatType, name, std::bit_cast<std::uint32_t>(value), {}, {}};
}

const std::string kNullGuid = "00000000-0000-0000-0000-000000000000";
// An elder's hair tone, whatever its hair gene, as the game greys it.
const std::string kGreyHair = "00000005-0000-0000-0000-000000000000";
constexpr std::uint32_t kElderFlag = 0x10;

std::vector<std::uint8_t> resourceList(const std::vector<dbpf::ResourceKey>& keys) {
    std::vector<scenegraph::Link> links;
    for (const dbpf::ResourceKey& key : keys) {
        links.push_back({key.type, key.group, key.instance, key.instanceHigh});
    }
    return reflist::write(links);
}

void add(dbpf::PackageImage& package, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    package.resources.push_back(dbpf::storeResource(key, body));
    package.dataOrder.push_back(package.resources.size() - 1);
}

} // namespace

void addFaceShapeRecord(dbpf::PackageImage& package, std::span<const std::uint8_t> record, std::uint32_t instance) {
    const dbpf::ResourceKey key{kFaceShapeType, kOwnGroup, instance, 0};
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& k) { return k == key; });
    add(package, key, record);
}

namespace {

bool isListProperty(const std::string& name) {
    return name.size() > 2 && (name.starts_with("ls") || name.starts_with("lk") || name.starts_with("le")) &&
           std::isdigit(static_cast<unsigned char>(name[2]));
}

// std::find over 16-byte keys stops newer Visual Studio libraries from compiling, so keys are
// compared one by one.
std::vector<dbpf::ResourceKey>::iterator findKey(std::vector<dbpf::ResourceKey>& keys, const dbpf::ResourceKey& key) {
    return std::find_if(keys.begin(), keys.end(), [&](const dbpf::ResourceKey& k) { return k == key; });
}

} // namespace

std::vector<std::uint8_t> rewriteOutfitLook(std::span<const std::uint8_t> characterFile, const OutfitLook& look) {
    constexpr dbpf::ResourceKey kAgeData{kAgeDataType, kOwnGroup, 1, 0}, kAgeDataList{kResourceListType, kOwnGroup, 1, 0};
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    dbpf::Package reader(characterFile);
    std::optional<std::map<std::string, std::string>> values;
    std::optional<std::vector<propset::Property>> fields;  // the same in the file's order, when it is binary
    std::optional<std::vector<scenegraph::Link>> referenceList;
    for (const auto& entry : reader.entries()) {
        if (entry.key == kAgeData) {
            const std::vector<std::uint8_t> body = reader.read(entry);
            // The game reads the binary form and the older text form alike.
            fields = propset::readBinary(body);
            const bool textForm = !body.empty() && body.front() == '<';
            if (fields || textForm) {
                values = propset::parse(body);
            }
        } else if (entry.key == kAgeDataList) {
            referenceList = reflist::parse(reader.read(entry));
        }
    }
    if (!values) {
        throw std::runtime_error("the character file has no age data that can be read");
    }
    // The age data's list indices point into this list, which is written with it.
    if (!referenceList) {
        throw std::runtime_error("the character file has no resource list for its age data");
    }
    const std::vector<scenegraph::Link>& references = *referenceList;
    const auto keyOf = [](const scenegraph::Link& l) { return dbpf::ResourceKey{l.type, l.group, l.instance, l.instanceHigh}; };
    const auto has = [&](const std::string& name) { return values->contains(name); };
    const auto word = [&](const std::string& name) { return propset::number(*values, name); };
    // The entries no outfit list uses come first. Without keepsResourceList only they stay.
    std::size_t kept = references.size();
    if (!look.keepsResourceList) {
        for (const auto& [name, value] : *values) {
            if (name.starts_with("le") && isListProperty(name)) {
                kept = std::min<std::size_t>(kept, word(name));
            }
        }
    }
    std::vector<dbpf::ResourceKey> keys;
    for (std::size_t i = 0; i < kept; ++i) {
        keys.push_back(keyOf(references[i]));
    }
    // The skeleton: the entry skeletonkeyidx names, or in an older file the key its skeltype,
    // skelgroup and skelinst give.
    std::optional<dbpf::ResourceKey> skeleton;
    if (has("skeletonkeyidx")) {
        if (word("skeletonkeyidx") < references.size()) {
            skeleton = keyOf(references[word("skeletonkeyidx")]);
        }
    } else if (has("skeltype") && has("skelgroup") && has("skelinst")) {
        skeleton = dbpf::ResourceKey{word("skeltype"), word("skelgroup"), word("skelinst"), 0};
    }
    if (!skeleton) {
        throw std::runtime_error("the character file's age data names no skeleton");
    }
    // A file can name its skeleton twice, with and without the key's high instance (as after a
    // pregnancy), the age data pointing past the kept entries at the second. The game's rewrite keeps
    // one: the kept entry of that skeleton takes the key the age data names.
    if (!look.keepsResourceList && has("skeletonkeyidx") && word("skeletonkeyidx") >= kept && findKey(keys, *skeleton) == keys.end()) {
        for (auto& key : keys) {
            if (key.type == skeleton->type && key.group == skeleton->group && key.instance == skeleton->instance) {
                key = *skeleton;
                break;
            }
        }
    }
    if (look.skeleton) {
        skeleton = look.skeleton;
    }
    const auto place = [&](const dbpf::ResourceKey& key) {
        auto at = findKey(keys, key);
        if (at == keys.end()) {
            keys.push_back(key);
            at = keys.end() - 1;
        }
        return static_cast<std::uint32_t>(at - keys.begin());
    };
    // The look's values win over the file's.
    const auto value = [&](const std::string& name) -> std::optional<std::string> {
        if (const auto it = look.properties.find(name); it != look.properties.end()) {
            return it->second;
        }
        if (const auto it = values->find(name); it != values->end()) {
            return it->second;
        }
        return std::nullopt;
    };
    const auto required = [&](const std::string& name) {
        const std::optional<std::string> v = value(name);
        if (!v) {
            throw std::runtime_error("the character file's age data has no " + name);
        }
        return *v;
    };
    const auto wholeNumber = [&](const std::string& name, std::optional<std::uint32_t> missing = std::nullopt) {
        const std::optional<std::string> v = value(name);
        if (!v) {
            if (missing) {
                return number(name.c_str(), *missing);
            }
            throw std::runtime_error("the character file's age data has no " + name);
        }
        return number(name.c_str(), propset::number({{name, *v}}, name));
    };
    const bool pet = word("species") > 1;
    if (pet && !fields) {
        throw std::runtime_error("the pet's age data isn't binary");
    }
    const auto humanAgeData = [&] {
        std::vector<propset::Property> out;
        constexpr std::uint32_t kNoProduct = 0, kEveryPart = 0x3F;
        out.push_back(wholeNumber("product", kNoProduct));
        out.push_back(wholeNumber("age"));
        out.push_back(wholeNumber("gender"));
        out.push_back(wholeNumber("species"));
        out.push_back(wholeNumber("allowedparts", kEveryPart));
        const std::optional<float> stretch = parseFloat(required("stretch"));
        if (!stretch) {
            throw std::runtime_error("the look's stretch is not a number");
        }
        out.push_back({propset::kFloatType, "stretch", std::bit_cast<std::uint32_t>(*stretch), {}, {}});
        for (const char* tone : {"skincolor", "haircolor", "eyecolor"}) {
            out.push_back(text(tone, required(tone)));
        }
        // The skeleton is named by its place in the list. One that isn't among the kept entries goes after
        // them, before the outfits' parts.
        out.push_back(number("skeletonkeyidx", place(*skeleton)));
        out.push_back(wholeNumber("fitness"));
        out.push_back(wholeNumber("validparts"));
        out.push_back(wholeNumber("activecat"));
        out.push_back(text("creatorid", required("creatorid")));
        out.push_back(number("listcnt", static_cast<std::uint32_t>(look.lists.size())));
        std::size_t n = 0;
        for (const auto& [key, parts] : look.lists) {
            const std::string i = std::to_string(n++);
            out.push_back(text("ls" + i, std::to_string(parts.size())));
            out.push_back(text("lk" + i, std::to_string(key)));
            for (std::size_t j = 0; j < parts.size(); ++j) {
                out.push_back(number(("le" + i + "_" + std::to_string(j)).c_str(), place(parts[j])));
            }
        }
        return out;
    };
    const std::vector<propset::Property> out = pet ? petAgeData(*fields, look.properties, look.lists, *skeleton, keys) : humanAgeData();
    for (auto& resource : package.resources) {
        if (resource.key == kAgeData) {
            resource = dbpf::storeResource(kAgeData, propset::writeBinary(out));
        } else if (resource.key == kAgeDataList) {
            resource = dbpf::storeResource(kAgeDataList, resourceList(keys));
        }
    }
    // The portrait of the Sim's age and its shadow show the old look. The game draws missing ones
    // anew, as its own save draws these.
    constexpr std::uint32_t kPortraitType = 0x856DDBAC;
    const std::uint32_t age = word("age");
    const auto stale = [&](const dbpf::ResourceKey& key) {
        return age != 0 && key.type == kPortraitType && key.group == kOwnGroup && key.instanceHigh == 0 && (key.instance == age || key.instance == age << 8);
    };
    dbpf::removeResources(package, stale);
    return dbpf::writeImage(package);
}

std::vector<std::uint8_t> withPortrait(std::span<const std::uint8_t> characterFile, std::uint32_t age,
                                       std::span<const std::uint8_t> portrait, std::span<const std::uint8_t> shadow) {
    constexpr std::uint32_t kPortraitType = 0x856DDBAC;
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    const dbpf::ResourceKey portraitKey{kPortraitType, kOwnGroup, age, 0}, shadowKey{kPortraitType, kOwnGroup, age << 8, 0};
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& key) { return key == portraitKey || key == shadowKey; });
    add(package, portraitKey, portrait);
    add(package, shadowKey, shadow);
    return dbpf::writeImage(package);
}

namespace {

// The record types the game deletes from a Sim's character file when it builds its face anew: part
// property sets, age data, models, shapes, geometry nodes, materials, textures, resource lists,
// portraits and two kinds not known yet. Meshes (GMDC) are not among them and stay.
constexpr std::uint32_t kShapeType = 0xFC6EB1F7, kNodeType = 0x7BA3838C, kMeshType = 0xAC4F8687, kMaterialType = 0x49596978, kTextureType = 0x1C4A276C,
                        kPortraitType = 0x856DDBAC, kUnknownA = 0xFC700D40, kUnknownB = 0x65245517;
constexpr std::array<std::uint32_t, 11> kRebuiltTypes{kPartType, kAgeDataType, kModelType, kUnknownA, kNodeType, kShapeType,
                                                     kUnknownB, kMaterialType, kTextureType, kResourceListType, kPortraitType};

using KeySet = std::unordered_set<dbpf::ResourceKey, dbpf::ResourceKeyHash>;

// A skin part (GZPS) of the Sim's own face, as the game writes one. A mesh overlay worn on the face
// is written the same way with the overlay's outfit categories.
std::vector<std::uint8_t> ownFacePart(std::uint32_t ageFlag, std::uint32_t gender, const std::string& skinTone, const std::string& hairTone,
                                      std::uint32_t category = 0) {
    const std::vector<propset::Property> part{number("version", 6),
                                              number("product", 0xFFFF),
                                              number("age", ageFlag),
                                              number("gender", gender),
                                              number("species", 1),
                                              number("parts", kFacePart),
                                              number("outfit", kFacePart),
                                              number("flags", 1),
                                              text("name", ""),
                                              text("creator", kNullGuid),
                                              text("family", kNullGuid),
                                              real("genetic", 0.0f),
                                              signedNumber("priority", 0),
                                              text("type", "skin"),
                                              text("skintone", skinTone),
                                              text("hairtone", ageFlag == kElderFlag ? kGreyHair : hairTone),
                                              number("category", category),
                                              number("shoe", 0),
                                              number("fitness", 0),
                                              number("resourcekeyidx", 0),
                                              number("shapekeyidx", 1),
                                              number("numoverrides", 0)};
    return propset::writeBinary(part);
}

// The key of a name in the file's own group, its "#0x<group>!" left out.
dbpf::ResourceKey ownKey(std::uint32_t type, std::string_view name) {
    if (name.starts_with('#')) {
        if (const std::size_t bang = name.find('!'); bang != std::string_view::npos) {
            name.remove_prefix(bang + 1);
        }
    }
    const hash::ScenegraphKey key = hash::scenegraphKey(name);
    return {type, kOwnGroup, key.instance, key.instanceHigh};
}

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Writes a rebuilt face's mesh overlays as the parts after the face (instances from 2), as the game
// writes a Sim's look (see addMadeLookRecords): each part with its resource list, model, shape,
// geometry node, fitted mesh and materials, the materials named on from the face's (`counter`).
// A record of the same key the file still holds is replaced.
template <typename Bodies>
void addFaceMeshOverlays(dbpf::PackageImage& package, const Bodies& bodies, std::span<const std::uint8_t> aged, const std::string& faceMaterialName,
                         int ageNumber, std::uint32_t paramGender, const FaceOverlays& face, std::uint32_t counter,
                         const std::set<std::uint64_t>& takenMaterials) {
    if (face.meshOverlays.empty()) {
        return;
    }
    if (face.skeleton.empty()) {
        throw std::runtime_error("a face's mesh overlays without the skeleton model");
    }
    // The group number the face's material name carries ("#0x<group>!").
    std::uint32_t group = 0;
    if (faceMaterialName.starts_with("#0x") && faceMaterialName.find('!') == 11) {
        group = static_cast<std::uint32_t>(std::strtoul(faceMaterialName.substr(3, 8).c_str(), nullptr, 16));
    }
    const auto agedProps = propset::parse(aged);
    const auto field = [&](const char* name) {
        const auto it = agedProps.find(name);
        return it != agedProps.end() ? it->second : std::string();
    };
    const std::uint32_t ageFlag = propset::number(agedProps, "age"), gender = propset::number(agedProps, "gender");
    const auto put = [&](const dbpf::ResourceKey& key, std::span<const std::uint8_t> bytes) {
        dbpf::removeResources(package, [&](const dbpf::ResourceKey& k) { return k == key; });
        add(package, key, bytes);
    };
    const auto named = [](std::uint32_t type, const std::string& name) {
        const hash::ScenegraphKey key = hash::scenegraphKey(name);
        return dbpf::ResourceKey{type, kOwnGroup, key.instance, key.instanceHigh};
    };
    constexpr int kMaxSkips = 1 << 20;  // so a folder holding every name can't hold the save up
    for (std::size_t k = 0; k < face.meshOverlays.size(); ++k) {
        const auto& overlay = face.meshOverlays[k];
        const int part = static_cast<int>(k + 1);
        const auto instance = static_cast<std::uint32_t>(k + 2);
        put({kPartType, kOwnGroup, instance, 0}, ownFacePart(ageFlag, gender, field("skincolor"), field("haircolor"), overlay.category));
        put({kResourceListType, kOwnGroup, instance, 0}, resourceList({newFaceModelKey(ageNumber, part), {}}));
        const std::string stem = "age" + std::to_string(ageNumber) + "_" + std::to_string(part);
        put(named(kNodeType, stem + "_gmnd"), newOverlayNode(overlay.node, ageNumber, part, group));
        put(named(kMeshType, stem + "_gmdc"), newOverlayMesh(overlay.mesh, ageNumber, part, group, overlay.positions));
        std::vector<OverlaySubset> subsets;
        for (const auto& [subset, material] : overlay.subsets) {
            std::string name;
            dbpf::ResourceKey key;
            for (int skips = 0;; ++skips) {
                if (skips == kMaxSkips) {
                    throw std::runtime_error("no free mesh overlay material name");
                }
                name = sim::faceMaterialName(++counter, ageNumber, paramGender);
                key = ownKey(kMaterialType, name + "_txmt");
                if (!takenMaterials.contains(static_cast<std::uint64_t>(key.instanceHigh) << 32 | key.instance) && !bodies.contains(key)) {
                    break;
                }
            }
            put(key, newOverlayMaterial(material, group, name));
            subsets.push_back({subset, lowered(name)});
        }
        put(named(kShapeType, stem + "0_shpe"), newOverlayShape(ageNumber, part, group, subsets));
        put(newFaceModelKey(ageNumber, part), newFaceModel(face.skeleton, ageNumber, group, {}, meshMorphs(overlay.mesh), part));
    }
}

using Bodies = std::unordered_map<dbpf::ResourceKey, std::vector<std::uint8_t>, dbpf::ResourceKeyHash>;

constexpr dbpf::ResourceKey kFirstPart{kPartType, kOwnGroup, 1, 0}, kFirstList{kResourceListType, kOwnGroup, 1, 0};

dbpf::ResourceKey facePart(const Bodies& bodies, std::uint32_t age) {
    constexpr std::uint32_t kFaceParts = 2;
    const auto isFace = [&](const dbpf::ResourceKey& key) {
        const auto it = bodies.find(key);
        if (it == bodies.end()) {
            return false;
        }
        // Older files don't say which part of the body it is.
        const auto part = propset::parse(it->second);
        return propset::number(part, "age") == age && (!part.contains("parts") || propset::number(part, "parts") == kFaceParts);
    };
    if (isFace(kFirstPart)) {
        return kFirstPart;
    }
    std::optional<dbpf::ResourceKey> face;
    for (const auto& [key, bytes] : bodies) {
        if (key.type == kPartType && key.group == kOwnGroup && (!face || key.instance < face->instance) && isFace(key)) {
            face = key;
        }
    }
    if (!face) {
        throw std::runtime_error("the character file has no face of the Sim's age");
    }
    return *face;
}

// Makes `face` the file's first part, as it is the only one the rewrite keeps. Part 1 shares its
// resource list with the age data, so the list's first entries become that face's.
void putFaceFirst(dbpf::PackageImage& package, Bodies& bodies, const dbpf::ResourceKey& face) {
    if (face == kFirstPart) {
        return;
    }
    const auto first = bodies.find(kFirstPart), sharedList = bodies.find(kFirstList);
    const auto faceList = bodies.find({kResourceListType, kOwnGroup, face.instance, 0});
    if (first == bodies.end() || sharedList == bodies.end() || faceList == bodies.end()) {
        throw std::runtime_error("the character file's face has no resource list");
    }
    std::vector<dbpf::ResourceKey> keys;
    for (const auto& l : reflist::parse(sharedList->second)) {
        keys.push_back({l.type, l.group, l.instance, l.instanceHigh});
    }
    const auto links = reflist::parse(faceList->second);
    const auto was = propset::parse(first->second), now = propset::parse(bodies.at(face));
    for (const char* index : {"resourcekeyidx", "shapekeyidx"}) {
        const std::uint32_t at = propset::number(now, index);
        if (propset::number(was, index) != at || at >= links.size() || at >= keys.size()) {
            throw std::runtime_error("the character file's face can't be made its first part");
        }
        keys[at] = {links[at].type, links[at].group, links[at].instance, links[at].instanceHigh};
    }
    first->second = bodies.at(face);
    sharedList->second = resourceList(keys);
    for (auto& resource : package.resources) {
        if (resource.key == kFirstPart || resource.key == kFirstList) {
            resource = dbpf::storeResource(resource.key, bodies.at(resource.key));
        }
    }
}

std::optional<dbpf::ResourceKey> faceOverride(const Bodies& bodies, const dbpf::ResourceKey& face) {
    const auto list = bodies.find({kResourceListType, kOwnGroup, face.instance, 0});
    if (list == bodies.end()) {
        return std::nullopt;
    }
    const auto part = propset::parse(bodies.at(face));
    const auto links = reflist::parse(list->second);
    const std::size_t overrides = std::min<std::size_t>(propset::number(part, "numoverrides"), part.size());
    for (std::size_t i = 0; i < overrides; ++i) {
        const std::string name = "override" + std::to_string(i);
        const auto subset = part.find(name + "subset");
        const std::uint32_t at = propset::number(part, name + "resourcekeyidx");
        if (subset != part.end() && subset->second == "face" && at < links.size()) {
            const dbpf::ResourceKey material{kMaterialType, kOwnGroup, links[at].instance, links[at].instanceHigh};
            return bodies.contains(material) ? std::optional(material) : std::nullopt;
        }
    }
    return std::nullopt;
}

void dropOverrides(dbpf::PackageImage& package, Bodies& bodies) {
    auto& part = bodies.at(kFirstPart);
    auto properties = propset::readBinary(part);
    if (!properties) {
        throw std::runtime_error("the character file's face part isn't in binary form");
    }
    std::erase_if(*properties, [](const propset::Property& p) { return p.name.starts_with("override"); });
    for (auto& p : *properties) {
        if (p.name == "numoverrides") {
            p.word = 0;
        }
    }
    part = propset::writeBinary(*properties);
    for (auto& resource : package.resources) {
        if (resource.key == kFirstPart) {
            resource = dbpf::storeResource(kFirstPart, part);
        }
    }
}

} // namespace

std::vector<std::uint8_t> rebuildFace(std::span<const std::uint8_t> characterFile, const FaceOverlays& face, std::uint32_t counter,
                                      const std::set<std::uint64_t>& takenMaterials) {
    constexpr dbpf::ResourceKey kAgeData{kAgeDataType, kOwnGroup, 1, 0};
    dbpf::PackageImage package = dbpf::readImage(characterFile);
    dbpf::Package reader(characterFile);
    Bodies bodies;
    for (const auto& entry : reader.entries()) {
        if (entry.key.type == kUnknownA || entry.key.type == kUnknownB) {
            throw std::runtime_error("the character file holds records whose rebuild is not known yet");
        }
        if (std::find(kRebuiltTypes.begin(), kRebuiltTypes.end(), entry.key.type) != kRebuiltTypes.end()) {
            bodies[entry.key] = reader.read(entry);
        }
    }
    const auto body = [&](const dbpf::ResourceKey& key) -> const std::vector<std::uint8_t>* {
        const auto it = bodies.find(key);
        return it != bodies.end() ? &it->second : nullptr;
    };
    const auto* aged = body(kAgeData);
    if (aged == nullptr) {
        throw std::runtime_error("the character file has no age data");
    }
    const std::uint32_t age = propset::number(propset::parse(*aged), "age");
    // Only the face part of the Sim's age stays. Its mesh overlays are written again after it.
    const dbpf::ResourceKey ownFace = facePart(bodies, age);
    const auto override = faceOverride(bodies, ownFace);
    putFaceFirst(package, bodies, ownFace);
    if (override) {
        dropOverrides(package, bodies);
    }
    const std::vector<std::uint32_t> kept{1};
    // What the kept parts lead to stays too: their resource lists' models, the models' shapes, the
    // shapes' geometry nodes and materials, and the materials' textures the file holds.
    KeySet keep{kAgeData};
    std::optional<dbpf::ResourceKey> faceShape;
    std::string faceMaterial;
    for (const std::uint32_t instance : kept) {
        keep.insert({kPartType, kOwnGroup, instance, 0});
        const dbpf::ResourceKey listKey{kResourceListType, kOwnGroup, instance, 0};
        keep.insert(listKey);
        const auto* list = body(listKey);
        for (const auto& model : list ? reflist::parse(*list) : std::vector<scenegraph::Link>{}) {
            const dbpf::ResourceKey modelKey{model.type, model.group, model.instance, model.instanceHigh};
            const auto* modelBody = model.type == kModelType ? body(modelKey) : nullptr;
            if (modelBody == nullptr) {
                continue;
            }
            keep.insert(modelKey);
            for (const auto& link : scenegraph::parseContainer(*modelBody).links) {
                const dbpf::ResourceKey shapeKey{link.type, link.group, link.instance, link.instanceHigh};
                const auto* shapeBody = link.type == kShapeType ? body(shapeKey) : nullptr;
                if (shapeBody == nullptr) {
                    continue;
                }
                keep.insert(shapeKey);
                const scenegraph::Shape shape = scenegraph::parseShape(*shapeBody);
                for (const auto& node : shape.geometryNodes) {
                    if (!node.empty()) {
                        keep.insert(ownKey(kNodeType, node));
                    }
                }
                for (const auto& part : shape.parts) {
                    const dbpf::ResourceKey materialKey = ownKey(kMaterialType, part.material + "_txmt");
                    const auto* materialBody = body(materialKey);
                    if (materialBody == nullptr) {
                        continue;
                    }
                    keep.insert(materialKey);
                    for (const auto& texture : scenegraph::parseMaterial(*materialBody).textures) {
                        if (const dbpf::ResourceKey textureKey = ownKey(kTextureType, texture + "_txtr"); body(textureKey) != nullptr) {
                            keep.insert(textureKey);
                        }
                    }
                    if (instance == kept.front() && part.group == "face" && faceMaterial.empty()) {
                        faceShape = shapeKey;
                        faceMaterial = part.material;
                    }
                }
            }
        }
    }
    if (!faceShape) {
        throw std::runtime_error("the character file's face has no face material");
    }
    const dbpf::ResourceKey modelMaterialKey = ownKey(kMaterialType, faceMaterial + "_txmt");
    const dbpf::ResourceKey oldMaterialKey = override.value_or(modelMaterialKey);
    const scenegraph::Material oldMaterial = scenegraph::parseMaterial(*body(oldMaterialKey));
    const auto param = [&](const char* name) {
        const auto it = oldMaterial.properties.find(name);
        return it != oldMaterial.properties.end() ? static_cast<std::uint32_t>(std::strtoul(it->second.c_str(), nullptr, 10)) : 0u;
    };
    // The game counts its material names on past those already taken.
    std::string name;
    dbpf::ResourceKey materialKey;
    constexpr int kMaxSkips = 1 << 20;  // so a folder holding every name can't hold the save up
    for (int skips = 0;; ++skips, ++counter) {
        if (skips == kMaxSkips) {
            throw std::runtime_error("no free face material name");
        }
        name = faceMaterialName(counter, static_cast<int>(param("paramAge")), param("paramGender"));
        materialKey = ownKey(kMaterialType, name + "_txmt");
        if (!takenMaterials.contains(static_cast<std::uint64_t>(materialKey.instanceHigh) << 32 | materialKey.instance) &&
            body(materialKey) == nullptr) {
            break;
        }
    }
    const std::vector<std::uint8_t> material = rewriteFaceMaterial(*body(oldMaterialKey), name, face);
    // The face shape draws the new material.
    rcol::Resource shape = rcol::read(*body(*faceShape));
    for (auto& block : shape.blocks) {
        if (auto* s = std::get_if<rcol::Shape>(&block)) {
            for (auto& part : s->parts) {
                if (lowered(part.material) == lowered(faceMaterial)) {
                    part.material = lowered(name);
                }
            }
        }
    }
    const std::vector<std::uint8_t> shapeBytes = rcol::write(shape);
    for (auto& resource : package.resources) {
        if (resource.key == oldMaterialKey) {
            resource = dbpf::storeResource(materialKey, material);
        } else if (resource.key == *faceShape) {
            resource = dbpf::storeResource(*faceShape, shapeBytes);
        }
    }
    for (auto& key : package.directoryOrder) {
        if (key == oldMaterialKey) {
            key = materialKey;
        }
    }
    keep.erase(oldMaterialKey);
    keep.erase(modelMaterialKey);
    keep.insert(materialKey);
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& key) {
        return std::find(kRebuiltTypes.begin(), kRebuiltTypes.end(), key.type) != kRebuiltTypes.end() && !keep.contains(key);
    });
    addFaceMeshOverlays(package, bodies, *aged, oldMaterial.name, static_cast<int>(param("paramAge")), param("paramGender"), face, counter,
                        takenMaterials);
    return dbpf::writeImage(package);
}

bool clearFaceRecords(dbpf::PackageImage& package, std::span<const std::uint8_t> characterFile, const dbpf::ResourceKey& model) {
    constexpr dbpf::ResourceKey kAgeData{kAgeDataType, kOwnGroup, 1, 0}, kAgeDataList{kResourceListType, kOwnGroup, 1, 0};
    constexpr std::uint32_t kGrownAges = 0x5F;  // every age flag but the baby's
    dbpf::Package reader(characterFile);
    std::optional<std::vector<propset::Property>> data;
    std::optional<std::vector<dbpf::ResourceKey>> keys;
    std::uint32_t covered = 0;
    for (const auto& entry : reader.entries()) {
        if (entry.key.type == kUnknownA || entry.key.type == kUnknownB) {
            throw std::runtime_error("the character file holds records whose rebuild is not known yet");
        }
        if (entry.key == kAgeData) {
            data = propset::readBinary(reader.read(entry));
        } else if (entry.key == kAgeDataList) {
            keys.emplace();
            for (const auto& l : reflist::parse(reader.read(entry))) {
                keys->push_back({l.type, l.group, l.instance, l.instanceHigh});
            }
        } else if (entry.key.type == kPartType && entry.key.group == kOwnGroup) {
            covered |= propset::number(propset::parse(reader.read(entry)), "age");
        }
    }
    if (!data || !keys) {
        throw std::runtime_error("the character file has no age data with a resource list");
    }
    // The face part finds its model by its place in the list, so entries the age data uses move back.
    const auto isIndex = [](const propset::Property& p) {
        return p.name == "skeletonkeyidx" || (p.name.starts_with("le") && isListProperty(p.name));
    };
    const bool used = keys->size() < 2 || std::ranges::any_of(*data, [&](const auto& p) { return isIndex(p) && p.word < 2; });
    if (used) {
        for (auto& p : *data) {
            if (isIndex(p)) {
                p.word += 2;
            }
        }
        keys->insert(keys->begin(), 2, dbpf::ResourceKey{});
    }
    (*keys)[0] = model;
    (*keys)[1] = {};
    std::uint32_t age = 0;
    for (const auto& p : *data) {
        if (p.name == "age") {
            age = p.word;
        }
    }
    dbpf::removeResources(package, [&](const dbpf::ResourceKey& key) {
        return std::find(kRebuiltTypes.begin(), kRebuiltTypes.end(), key.type) != kRebuiltTypes.end() && key != kAgeData && key != kAgeDataList;
    });
    for (auto& resource : package.resources) {
        if (resource.key == kAgeData) {
            resource = dbpf::storeResource(kAgeData, propset::writeBinary(*data));
        } else if (resource.key == kAgeDataList) {
            resource = dbpf::storeResource(kAgeDataList, resourceList(*keys));
        }
    }
    const std::uint32_t wanted = age != 0 ? (~(2 * age - 1) & kGrownAges) | age : 0;
    return wanted != 0 && (wanted & ~covered) == 0;
}

std::set<std::uint64_t> packageMaterials(const dbpf::Package& package) {
    std::set<std::uint64_t> out;
    for (const auto& e : package.entries()) {
        if (e.key.type == kMaterialType && e.key.group == kOwnGroup) {
            out.insert(static_cast<std::uint64_t>(e.key.instanceHigh) << 32 | e.key.instance);
        }
    }
    return out;
}

std::set<std::uint64_t> characterMaterials(const std::filesystem::path& folder) {
    std::set<std::uint64_t> out;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().extension() != ".package") {
            continue;
        }
        try {
            out.merge(packageMaterials(dbpf::Package{it->path()}));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("face materials: a character file that can't be read is passed over: ") + ex.what());
        }
    }
    return out;
}

dbpf::ResourceKey newFaceModelKey(int age, int part) {
    const hash::ScenegraphKey key = hash::scenegraphKey("age" + std::to_string(age) + "_" + std::to_string(part) + "_cres");
    return {kModelType, kOwnGroup, key.instance, key.instanceHigh};
}

namespace {

// The age data's fields before its lists. A newborn's and a made Sim's differ only in the product.
std::vector<propset::Property> ageHead(std::uint32_t product, std::uint32_t ageFlag, std::uint32_t gender, float stretch, const std::string& skin,
                                       const std::string& hair, const std::string& eyes, std::size_t lists) {
    return {number("product", product),
            number("age", ageFlag),
            number("gender", gender),
            number("species", 1),
            number("allowedparts", 0x3F),
            real("stretch", stretch),
            text("skincolor", skin),
            text("haircolor", hair),
            text("eyecolor", eyes),
            number("skeletonkeyidx", 2),
            number("fitness", 0),
            number("validparts", 0xFFFFFFFF),
            number("activecat", kEveryday),
            text("creatorid", kNullGuid),
            number("listcnt", static_cast<std::uint32_t>(lists))};
}

// Each list is a key and the resource list indices of its parts.
std::vector<std::uint8_t> madeAgeData(const MadeAgeLook& look, const std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>>& lists) {
    std::vector<propset::Property> age =
        ageHead(0xFFFF, look.ageFlag, look.gender, look.stretch, look.skinTone, look.hairTone, look.eyeColour, lists.size());
    for (std::size_t i = 0; i < lists.size(); ++i) {
        const std::string n = std::to_string(i);
        age.push_back(text("ls" + n, std::to_string(lists[i].second.size())));
        age.push_back(text("lk" + n, std::to_string(lists[i].first)));
        for (std::size_t j = 0; j < lists[i].second.size(); ++j) {
            age.push_back({propset::kUintType, "le" + n + "_" + std::to_string(j), lists[i].second[j], {}, {}});
        }
    }
    return propset::writeBinary(age);
}

void replaceOrAdd(dbpf::PackageImage& package, const dbpf::ResourceKey& key, std::span<const std::uint8_t> body) {
    for (auto& resource : package.resources) {
        if (resource.key == key) {
            resource = dbpf::storeResource(key, body);
            return;
        }
    }
    add(package, key, body);
}

} // namespace

void addMadeLookRecords(dbpf::PackageImage& package, const MadeAgeLook& look) {
    const dbpf::ResourceKey ownFace{kPartType, kOwnGroup, 1, 0};
    // The parts of the mesh overlays the face wears, after the face's own.
    std::vector<dbpf::ResourceKey> ownOverlays;
    for (std::size_t k = 0; k < look.overlayCategories.size(); ++k) {
        ownOverlays.push_back({kPartType, kOwnGroup, static_cast<std::uint32_t>(k + 2), 0});
    }
    std::vector<dbpf::ResourceKey> used{newFaceModelKey(look.ageNumber), {}, look.skeleton};
    const auto indexOf = [&](const dbpf::ResourceKey& key) {
        const auto it = std::find_if(used.begin() + 3, used.end(), [&](const dbpf::ResourceKey& k) { return k == key; });
        if (it != used.end()) {
            return static_cast<std::uint32_t>(it - used.begin());
        }
        used.push_back(key);
        return static_cast<std::uint32_t>(used.size() - 1);
    };
    // The skin's face list (0x80) keeps the catalog's face. Categories 0x02 and 0x04 are dropped last.
    constexpr int kCategories = 13;
    constexpr std::uint32_t kOtherFaces = 0xC80, kEmptied = 0x02 | 0x04;
    std::map<std::uint32_t, std::vector<dbpf::ResourceKey>> outfits = look.lists;
    std::vector<dbpf::ResourceKey> faceList{ownFace};
    faceList.insert(faceList.end(), ownOverlays.begin(), ownOverlays.end());
    for (int i = 0; i < kCategories; ++i) {
        const std::uint32_t category = 1u << i;
        if ((category & kOtherFaces) == 0) {
            outfits[category << 16 | kFacePart] = faceList;
        }
    }
    std::erase_if(outfits, [](const auto& list) { return ((list.first >> 16) & kEmptied) != 0; });
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> lists;
    for (const auto& [key, parts] : outfits) {
        if (parts.empty()) {
            continue;
        }
        std::vector<std::uint32_t> entries;
        for (const auto& part : parts) {
            entries.push_back(indexOf(part));
        }
        lists.emplace_back(key, std::move(entries));
    }
    replaceOrAdd(package, {kAgeDataType, kOwnGroup, 1, 0}, madeAgeData(look, lists));
    replaceOrAdd(package, {kResourceListType, kOwnGroup, 1, 0}, resourceList(used));
    addFacePartRecords(package, look);
}

void addFacePartRecords(dbpf::PackageImage& package, const MadeAgeLook& look) {
    replaceOrAdd(package, {kPartType, kOwnGroup, 1, 0}, ownFacePart(look.ageFlag, look.gender, look.skinTone, look.hairTone));
    std::uint32_t instance = 2;
    for (std::size_t k = 0; k < look.overlayCategories.size(); ++k) {
        replaceOrAdd(package, {kPartType, kOwnGroup, instance, 0},
            ownFacePart(look.ageFlag, look.gender, look.skinTone, look.hairTone, look.overlayCategories[k]));
        replaceOrAdd(package, {kResourceListType, kOwnGroup, instance, 0}, resourceList({newFaceModelKey(look.ageNumber, static_cast<int>(k + 1)), {}}));
        ++instance;
    }
    for (const MadeAgeLook::LaterAge& later : look.laterAges) {
        replaceOrAdd(package, {kPartType, kOwnGroup, instance, 0}, ownFacePart(later.ageFlag, look.gender, look.skinTone, look.hairTone));
        replaceOrAdd(package, {kResourceListType, kOwnGroup, instance, 0}, resourceList({newFaceModelKey(later.ageNumber), {}}));
        ++instance;
        for (std::size_t k = 0; k < later.overlayCategories.size(); ++k) {
            replaceOrAdd(package, {kPartType, kOwnGroup, instance, 0},
                ownFacePart(later.ageFlag, look.gender, look.skinTone, look.hairTone, later.overlayCategories[k]));
            replaceOrAdd(package, {kResourceListType, kOwnGroup, instance, 0},
                resourceList({newFaceModelKey(later.ageNumber, static_cast<int>(k + 1)), {}}));
            ++instance;
        }
    }
}

void putOutfitFaceLookRecords(dbpf::PackageImage& package, const MadeAgeLook& look, std::vector<dbpf::ResourceKey> references) {
    const auto indexOf = [&](const dbpf::ResourceKey& key) {
        const auto it = findKey(references, key);
        if (it != references.end()) {
            return static_cast<std::uint32_t>(it - references.begin());
        }
        references.push_back(key);
        return static_cast<std::uint32_t>(references.size() - 1);
    };
    std::vector<std::pair<std::uint32_t, std::vector<std::uint32_t>>> lists;
    for (const auto& [key, parts] : look.lists) {
        if (parts.empty()) {
            continue;
        }
        std::vector<std::uint32_t> entries;
        for (const auto& part : parts) {
            entries.push_back(indexOf(part));
        }
        lists.emplace_back(key, std::move(entries));
    }
    replaceOrAdd(package, {kAgeDataType, kOwnGroup, 1, 0}, madeAgeData(look, lists));
    replaceOrAdd(package, {kResourceListType, kOwnGroup, 1, 0}, resourceList(references));
}

void addBabyLookRecords(dbpf::PackageImage& package, const BabyLook& look) {
    // The age data's resource list: the indices its outfit lists point at.
    constexpr std::uint32_t kCategories = 13;
    const bool ownFace = look.skinHair.has_value();
    std::vector<dbpf::ResourceKey> used{ownFace ? newFaceModelKey(kAges[0].number) : dbpf::ResourceKey{}, {}, kBabySkeleton};
    // By outfit category << 16 | part.
    std::map<std::uint32_t, std::uint32_t> lists;
    const auto wear = [&](const std::optional<dbpf::ResourceKey>& part, std::initializer_list<std::uint32_t> keys) {
        if (part) {
            for (const std::uint32_t key : keys) {
                lists[key] = static_cast<std::uint32_t>(used.size());
            }
            used.push_back(*part);
        }
    };
    if (ownFace) {
        wear(dbpf::ResourceKey{kPartType, kOwnGroup, 1, 0},
             {kEveryday << 16 | kFacePart, 0x08u << 16 | kFacePart, 0x10u << 16 | kFacePart, 0x20u << 16 | kFacePart, 0x40u << 16 | kFacePart,
              0x100u << 16 | kFacePart, 0x200u << 16 | kFacePart, 0x1000u << 16 | kFacePart});
    }
    wear(look.everydayBody, {kEveryday << 16 | kBodyPart});
    wear(look.skinHair, {kSkin << 16 | kHairPart});
    wear(look.skinBody, {kSkin << 16 | kBodyPart});
    wear(look.skinFace, {kSkin << 16 | kFacePart});
    for (std::uint32_t i = 0; !ownFace && look.skinFace && i < kCategories; ++i) {
        lists[1u << i << 16 | kHairPart] = lists.at(kSkin << 16 | kFacePart);
    }
    std::vector<propset::Property> age = ageHead(0, kAges[0].flag, look.gender, 1.0f, look.skinTone, look.hairTone, look.eyeColour, lists.size());
    std::size_t list = 0;
    for (const auto& [key, part] : lists) {
        const std::string n = std::to_string(list++);
        age.push_back(text("ls" + n, "1"));
        age.push_back(text("lk" + n, std::to_string(key)));
        age.push_back({propset::kUintType, "le" + n + "_0", part, {}, {}});
    }
    add(package, {kAgeDataType, kOwnGroup, 1, 0}, propset::writeBinary(age));
    add(package, {kResourceListType, kOwnGroup, 1, 0}, resourceList(used));
    for (std::size_t i = ownFace ? 0 : 1; i < kAges.size(); ++i) {
        const auto instance = static_cast<std::uint32_t>(i + 1);
        add(package, {kPartType, kOwnGroup, instance, 0}, ownFacePart(kAges[i].flag, look.gender, look.skinTone, look.hairTone));
        if (i > 0) {
            add(package, {kResourceListType, kOwnGroup, instance, 0}, resourceList({newFaceModelKey(kAges[i].number), {}}));
        }
    }
}

} // namespace ts2::sim
