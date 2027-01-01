#include "scene/sims.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "content/animation_lists.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/objd.hpp"
#include "formats/person_slots.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/resource_types.hpp"
#include "formats/slot.hpp"
#include "formats/str.hpp"
#include "parse_float.hpp"
#include "scene/age_data.hpp"
#include "scene/face_blend.hpp"
#include "scene/hair_swing.hpp"
#include "scene/newborn_face.hpp"
#include "scene/newborn_face_shape.hpp"
#include "scene/outfit_catalog.hpp"
#include "scene/outfit_properties.hpp"
#include "scene/overlay_fit.hpp"
#include "scene/rig.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>
#include <string_view>
#include <utility>

namespace sg = ts2::scenegraph;

namespace ts2::scene {

namespace {

constexpr std::uint32_t kAgeData = 0xAC598EAC;
constexpr std::uint32_t kPartProperties = 0xEBCF3E27;
constexpr std::uint32_t kSkinCategory = 0x80;  // the outfit category of the bare skin
constexpr std::uint32_t kTextureOverlay = 0x2C1FD8A1;
constexpr std::uint32_t kPlantCategory = 0x800;  // a PlantSim's plant skin, drawn over the bare skin
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr std::uint32_t kTxmt = 0x49596978;
constexpr std::uint32_t kCres = 0xE519C933;

using propset::number;

// A resource's own name (its root block's), without the type suffix ("_cres", "_txmt").
std::string resourceName(const std::string& name, const char* suffix) {
    const std::string s = suffix;
    return name.size() > s.size() && lower(name.substr(name.size() - s.size())) == s ? name.substr(0, name.size() - s.size()) : name;
}

// A pet's idle list: the string table its species' idle controller keeps (group and instance).
// Elders use the adult list, as the game's own elder lists are empty. None for a human.
std::optional<std::pair<std::uint32_t, std::uint16_t>> petIdleList(std::uint32_t age, std::uint32_t species) {
    constexpr std::uint32_t kDogIdleGroup = 0x7F4C1DD2, kSmallDogIdleGroup = 0x7F820EC2, kCatIdleGroup = 0x7FE9E283;
    constexpr std::uint16_t kDogList = 0x8D, kSmallDogList = 0x9B, kCatList = 0x8C, kPuppyList = 0x99, kKittenList = 0x9A;
    switch (species) {
    case kDogSpecies:      return std::pair{kDogIdleGroup, isYoungPet(age) ? kPuppyList : kDogList};
    case kSmallDogSpecies: return std::pair{kSmallDogIdleGroup, isYoungPet(age) ? kPuppyList : kSmallDogList};
    case kCatSpecies:      return std::pair{kCatIdleGroup, isYoungPet(age) ? kKittenList : kCatList};
    default:               return std::nullopt;
    }
}

} // namespace

std::string petPrefix(std::uint32_t age, std::uint32_t species) {
    switch (species) {
    case kDogSpecies:
    case kSmallDogSpecies: return isYoungPet(age) ? "w-" : species == kDogSpecies ? "d-" : "l-";
    case kCatSpecies:      return isYoungPet(age) ? "k-" : "f-";
    default:               return {};
    }
}

namespace {

// How much a Sim's bones are stretched ("stretch", 1 when missing or not a sane number).
float stretchOf(const std::map<std::string, std::string>& p) {
    const auto it = p.find("stretch");
    if (it == p.end()) {
        return 1;
    }
    const auto value = parseLeadingFloat(it->second);
    return value && std::isfinite(*value) ? std::clamp(*value, 0.02f, 50.0f) : 1.0f;
}

// The Sim's skeleton model, read as the game does: older files name its key outright (and then
// any index into the reference list is ignored), newer ones index their reference list. Without
// either, the default skeleton for the Sim's age. Empty when it can't be read.
std::string skeletonName(Assets& assets, const std::map<std::string, std::string>& age, const std::optional<sg::Link>& listed,
                         std::uint32_t ageFlag, std::uint32_t species, std::vector<std::string>& problems) {
    std::optional<sg::Link> key;
    bool useRefs = true;
    if (age.count("skeltype")) {
        key = sg::Link{number(age, "skeltype"), 0, 0, 0};
        useRefs = false;
    }
    if (age.count("skelgroup")) {
        key = key.value_or(sg::Link{});
        key->group = number(age, "skelgroup");
    }
    if (age.count("skelinst")) {
        key = key.value_or(sg::Link{});
        key->instance = number(age, "skelinst");
    }
    if (useRefs && listed) {
        key = *listed;
    }
    const auto cres = key ? assets.byKey(*key) : assets.byName(kCres, skeletonOf(ageFlag, species) + "_cres");
    if (!cres) {
        problems.push_back("no skeleton");
        return {};
    }
    try {
        const auto tree = sg::parseResourceNode(*cres);
        return tree.nodes.empty() ? std::string() : resourceName(tree.nodes[0].name, "_cres");
    } catch (const std::exception& ex) {
        problems.push_back(ex.what());
        return {};
    }
}

std::string& skinOf(SimLook& look, std::uint32_t part) {
    switch (part) {
    case kHairPart:
        return look.skinHair;
    case kTopPart:
        return look.skinTop;
    case kBodyPart:
        return look.skinBody;
    default:
        return look.skinBottom;
    }
}

// A part from its part property set (GZPS) and that set's reference list: its model and the
// materials replacing its groups' own. Nullopt when the set or its model is missing.
std::optional<SimPart> readPart(Assets& assets, const sg::Link& set, std::uint32_t kind, std::vector<std::string>& problems,
                                std::uint32_t wornIn = 0) {
    const auto bytes = assets.skinResource(set);
    // A mesh overlay's reference list sits with its meshes, outside the skin catalog.
    auto setRefs = assets.skinResource({reflist::kType, set.group, set.instance, set.instanceHigh});
    if (!setRefs) {
        setRefs = assets.byKey({reflist::kType, set.group, set.instance, set.instanceHigh});
    }
    if (!bytes) {
        problems.push_back("part property set not found");
        return std::nullopt;
    }
    const auto props = propset::parse(*bytes);
    if (!setRefs && !props.contains("resourcerestypeid")) {
        problems.push_back("part property set not found");
        return std::nullopt;
    }
    // A part worn in an outfit category its own "category" leaves out is not put on, as glasses are
    // taken off in the shower. A part with no categories fits all, and so does any outfit with 0x400.
    constexpr std::uint32_t kFitsAllCategory = 0x400;
    const std::uint32_t categories = partCategories(props);
    if (wornIn != 0 && categories != 0 && !(wornIn & kFitsAllCategory) && !(categories & wornIn)) {
        return std::nullopt;
    }
    const auto links = setRefs ? reflist::parse(*setRefs) : std::vector<sg::Link>{};
    const auto model = partKey(assets, set, props, links, "resource");
    if (!model) {
        return std::nullopt;
    }
    const auto cres = assets.byKey(*model);
    if (!cres) {
        problems.push_back("model of " + (props.count("name") ? props.at("name") : std::string("a part")) + " not found");
        return std::nullopt;
    }
    SimPart part;
    part.part = kind;
    part.shoe = number(props, "shoe");
    // Two Sims' files can give their face models the same names, so the file's group names them.
    if (const sg::Link own = assets.ownLink(*model); own.group != kLocalGroup) {
        part.modelKey = own;
    }
    try {
        const auto tree = sg::parseResourceNode(*cres);
        part.model = tree.nodes.empty() ? std::string() : resourceName(tree.nodes[0].name, "_cres");
        part.jointAdjusts = jointAdjusts(sg::parseDataLists(*cres));
        part.hairJoints = hairJoints(tree);
        part.targetMorphs = targetMorphs(tree);
    } catch (const std::exception& ex) {
        problems.push_back(ex.what());
        return std::nullopt;
    }
    // Each override has its own properties, so a set can't have more than it has properties.
    const auto overrides = static_cast<std::uint32_t>(std::min<std::size_t>(number(props, "numoverrides"), props.size()));
    for (std::uint32_t k = 0; k < overrides; ++k) {
        const std::string n = "override" + std::to_string(k);
        auto material = partKey(assets, set, props, links, n + "resource");
        const auto txmt = material ? overrideMaterial(assets, set, *material) : std::nullopt;
        if (!txmt) {
            continue;
        }
        try {
            part.overrides.push_back({overrideName(sg::parseMaterial(*txmt).name, *material), props.at(n + "subset")});
        } catch (const std::exception& ex) {
            problems.push_back(ex.what());
        }
    }
    return part;
}

} // namespace

bool listFound(Assets& assets, const std::vector<sg::Link>& list) {
    const auto found = [&](const sg::Link& l) { return assets.byKey(l).has_value(); };
    for (const auto& set : list) {
        const auto bytes = assets.skinResource(set);
        auto refs = assets.skinResource({reflist::kType, set.group, set.instance, set.instanceHigh});
        if (!refs) {
            refs = assets.byKey({reflist::kType, set.group, set.instance, set.instanceHigh});
        }
        if (!bytes) {
            return false;
        }
        try {
            const auto props = propset::parse(*bytes);
            const auto links = refs ? reflist::parse(*refs) : std::vector<sg::Link>{};
            const auto linked = [&](const std::string& name) {
                const auto key = partKey(assets, set, props, links, name);
                return key && found(*key);
            };
            if (!linked("resource")) {
                return false;
            }
            // A part with no shape names a null key.
            if (const auto shape = partKey(assets, set, props, links, "shape"); shape && shape->type != 0 && !found(*shape)) {
                return false;
            }
            const auto overrides = std::min<std::size_t>(number(props, "numoverrides"), props.size());
            for (std::size_t k = 0; k < overrides; ++k) {
                if (!linked("override" + std::to_string(k) + "resource")) {
                    return false;
                }
            }
        } catch (const std::exception&) {
            return false;
        }
    }
    return true;
}

namespace {

// A list the game picks for a part of an outfit (see pickList).
struct PickedList {
    bool ok = false;  // false when the part can't be dressed, which also drops a top's bottom and the reverse
    std::vector<sg::Link> entries;
    bool addsSkin = false;  // taken from the bare skin outfit or the everyday face, or a default part
};

// The game's default part for a human outfit's part: the first part the catalog lists for the Sim's
// age, gender, skin tone, hair tone and species, the category and the part, whose flags have 4.
// With none, hair is asked again in black (grey for an elder) and a face takes the first part
// listed. Other parts get none.
PickedList defaultPart(Assets& assets, const SimLook& look, const std::map<std::string, std::string>& age, std::uint32_t category,
                       std::uint32_t kind) {
    constexpr std::uint32_t kDefaultPartFlag = 4;
    PartQuery query;
    query.age = look.age;
    query.gender = look.gender;
    query.species = look.species;
    query.part = kind;
    query.category = category;
    if (const auto it = age.find("skincolor"); it != age.end()) {
        query.skinTone = it->second;
    }
    if (const auto it = age.find("haircolor"); it != age.end()) {
        query.hairTone = it->second;
    }
    const auto first = [&](bool flagged) -> const CatalogPart* {
        for (const CatalogPart* p : findParts(assets.outfitCatalog(), query)) {
            if (!flagged || (p->flags & kDefaultPartFlag)) {
                return p;
            }
        }
        return nullptr;
    };
    const CatalogPart* part = first(true);
    if (part == nullptr && kind == kHairPart) {
        const std::string tone = look.age == kElderAge ? "00000005-0000-0000-0000-000000000000" : "00000001-0000-0000-0000-000000000000";
        if (!query.hairTone || catalogGuid(*query.hairTone) != catalogGuid(tone)) {
            query.hairTone = tone;
            part = first(true);
        }
    } else if (part == nullptr && kind == kFacePart) {
        part = first(false);
    }
    PickedList out;
    if (part != nullptr) {
        out.ok = true;
        out.addsSkin = true;
        out.entries = {part->key};
    }
    return out;
}

// The list a human outfit wears for one part, as the game picks it: the category's own list, else
// the bare skin outfit's list for that part. The face of category 0x400 has a third, the everyday
// face. The category's own list is its override list (a hair override's) when the age data has
// one, and the other two never are. A list not found as it stands, or a missing one for a part
// other than accessories, is replaced by the default part.
PickedList pickList(Assets& assets, const AgeData& data, SimLook& look, std::uint32_t category, std::uint32_t kind) {
    constexpr std::uint32_t kAccessoryPart = 0x20;
    constexpr std::uint32_t kFaceFromEveryday = 0x400;
    const auto find = [&](std::uint32_t key) -> const std::vector<sg::Link>* {
        const auto it = data.lists.find(key);
        return it != data.lists.end() ? &it->second : nullptr;
    };
    PickedList out;
    const std::vector<sg::Link>* own = find(category << 16 | kind << 8);  // age data's key for an override list
    if (own == nullptr) {
        own = find(category << 16 | kind);
    }
    const std::vector<sg::Link>* list = own;
    // BUGFIX: the game asks the bare skin outfit for a uniform's face before the everyday outfit. For
    // many Sims that is a face of the catalog, so in a uniform they lose their eyebrows, makeup and
    // the shape of their own face. The everyday face comes first here.
    if (list == nullptr && kind == kFacePart && category == kFaceFromEveryday) {
        list = find(1u << 16 | kFacePart);
    }
    if (list == nullptr) {
        list = find(kSkinCategory << 16 | kind);
    }
    out.addsSkin = list != nullptr && list != own;
    if (list == nullptr) {
        return kind == kAccessoryPart ? out : defaultPart(assets, look, data.properties, category, kind);
    }
    if (!listFound(assets, *list)) {
        look.problems.push_back("an outfit's part set can't be found, so the default part is worn");
        return defaultPart(assets, look, data.properties, category, kind);
    }
    out.ok = true;
    out.entries = *list;
    return out;
}

// The parts a human outfit puts on together: one part, or a top and its bottom.
struct WornGroup {
    std::vector<std::pair<std::uint32_t, sg::Link>> entries;  // part kind and part property set
    bool addsSkin = false;
};

void addEntries(WornGroup& group, std::uint32_t kind, const PickedList& picked) {
    const std::size_t first = wearsLastEntryOnly(kind, kHumanSpecies) && !picked.entries.empty() ? picked.entries.size() - 1 : 0;
    for (std::size_t j = first; j < picked.entries.size(); ++j) {
        group.entries.emplace_back(kind, picked.entries[j]);
    }
    group.addsSkin = group.addsSkin || picked.addsSkin;
}

// Puts on a group's parts and returns how many were built. A makeup entry counts as built.
std::size_t putOn(Assets& assets, SimLook& look, const WornGroup& group, const std::function<std::uint32_t(std::uint32_t)>& wornCategory,
                  bool addSkin) {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246;
    std::size_t built = 0;
    for (const auto& [kind, set] : group.entries) {
        if (set.type == kMeshOverlay) {
            ++built;
            continue;
        }
        if (set.type != kPartProperties) {
            look.problems.push_back("an outfit list holds no part property set");
            continue;
        }
        // A part taken from the bare skin outfit, or a default part, also fits that outfit's category.
        const std::uint32_t category = wornCategory(kind) | (addSkin ? kSkinCategory : 0);
        if (auto part = readPart(assets, set, kind, look.problems, category)) {
            look.parts.push_back(std::move(*part));
            ++built;
        }
    }
    return built;
}

// Dresses a human as the game does: hair, face, then a full body or a top and bottom, then
// accessories. The outfit wears a body when its category has a body list, a top and bottom when it
// has both, and otherwise a body only on a toddler or baby. A top and bottom are worn only together,
// so when either can't be dressed neither is. When a group's list builds no part at all, as when
// every part leaves out the outfit's category, the default parts are put on in its place.
// `wornCategory` gives the category each part is taken from.
void dressHuman(Assets& assets, const AgeData& data, SimLook& look, const std::function<std::uint32_t(std::uint32_t)>& wornCategory) {
    constexpr std::uint32_t kAccessoryPart = 0x20;
    const auto filled = [&](std::uint32_t kind) {
        const auto it = data.lists.find(look.category << 16 | kind);
        return it != data.lists.end() && !it->second.empty();
    };
    const bool separates = filled(kTopPart) && filled(kBottomPart);
    const bool body = filled(kBodyPart) || (!separates && (look.age == kToddlerAge || look.age == kBabyAge));
    const auto pick = [&](std::uint32_t kind) { return pickList(assets, data, look, wornCategory(kind), kind); };
    std::vector<std::vector<std::uint32_t>> groups = {{kHairPart}, {kFacePart}};
    groups.push_back(body ? std::vector<std::uint32_t>{kBodyPart} : std::vector<std::uint32_t>{kTopPart, kBottomPart});
    groups.push_back({kAccessoryPart});
    for (const auto& kinds : groups) {
        WornGroup group;
        bool ok = true;
        for (std::uint32_t kind : kinds) {
            const PickedList picked = pick(kind);
            if (!picked.ok) {
                ok = false;
                break;
            }
            addEntries(group, kind, picked);
        }
        if (!ok || group.entries.empty() || putOn(assets, look, group, wornCategory, group.addsSkin) > 0) {
            continue;
        }
        WornGroup fallback;
        for (std::uint32_t kind : kinds) {
            addEntries(fallback, kind, defaultPart(assets, look, data.properties, wornCategory(kind), kind));
        }
        putOn(assets, look, fallback, wornCategory, false);
    }
}

} // namespace

bool wearsLastEntryOnly(std::uint32_t part, std::uint32_t species) {
    return part == kHairPart || part == kTopPart || part == kBottomPart || (part == kBodyPart && species == kHumanSpecies);
}

std::optional<AgeData> characterAgeData(Assets& assets, const std::filesystem::path& characterFile) {
    assets.useCharacterFile(characterFile);
    const auto aged = assets.byKey({kAgeData, kLocalGroup, 1, 0});
    const auto agedRefs = assets.byKey({reflist::kType, kLocalGroup, 1, 0});
    if (!aged || !agedRefs) {
        return std::nullopt;
    }
    return readAgeData(propset::parse(*aged), reflist::parse(*agedRefs));
}

std::optional<AgeData> characterGroupAgeData(Assets& assets, std::uint32_t group) {
    assets.useCharacterGroup(group);
    const auto aged = assets.byKey({kAgeData, kLocalGroup, 1, 0});
    const auto agedRefs = assets.byKey({reflist::kType, kLocalGroup, 1, 0});
    if (!aged || !agedRefs) {
        return std::nullopt;
    }
    return readAgeData(propset::parse(*aged), reflist::parse(*agedRefs));
}

SimLook simLook(Assets& assets, const std::filesystem::path& characterFile, std::optional<std::uint32_t> category) {
    const auto data = characterAgeData(assets, characterFile);
    if (!data) {
        SimLook look;
        look.problems.push_back("no age data");
        return look;
    }
    return simLook(assets, *data, category);
}

SimLook simLook(Assets& assets, const AgeData& source, std::optional<std::uint32_t> category) {
    AgeData data = workingCopy(source);
    SimLook look;
    const auto& age = data.properties;
    if (const auto it = data.lists.find(kSkinCategory << 16 | kBottomPart); it != data.lists.end()) {
        for (sg::Link& bottom : it->second) {
            bottom = matchingBareBottom(bottom, number(age, "fitness"));
        }
    }
    look.category = category.value_or(number(age, "activecat"));
    look.age = number(age, "age");
    look.gender = number(age, "gender");
    look.species = number(age, "species");
    if (look.species == 0) {
        look.species = 1;
    }
    if (const auto it = age.find("skincolor"); it != age.end()) {
        look.skinTone = it->second;
    }
    look.stretch = stretchOf(age);
    look.skeleton = skeletonName(assets, age, data.skeleton, look.age, look.species, look.problems);
    // The bare skin outfit takes its hair and face from the formal outfit (category 8), so a Sim in
    // the shower keeps its own head.
    const auto wornCategory = [&](std::uint32_t kind) {
        return look.category == kSkinCategory && (kind == kHairPart || kind == kFacePart) ? 8u : look.category;
    };
    // Humans are dressed by the game's outfit rules below (dressHuman). For pets, a category with a
    // body wears it alone, without its tops and bottoms.
    const bool human = look.species == 1;
    const auto body = data.lists.find(look.category << 16 | kBodyPart);
    const bool wearsBody = body != data.lists.end() && !body->second.empty();
    SimPart bald;  // the skin outfit's bald head
    for (const auto& [key, list] : data.lists) {
        // Each list holds the parts of one kind for one category: key (category << 16) | part.
        // The skin outfit (category 0x80) holds the Sim's bald head and bare top and bottom (a toddler's
        // bare body): the skin under hair and clothes.
        const std::uint32_t kind = key & 0xFFFF;
        const bool skin = (key >> 16) == kSkinCategory &&
                          (kind == kHairPart || kind == kTopPart || kind == kBodyPart || kind == kBottomPart);
        // The game lays a 0x800 list over the skin whenever the file has one: the head's over the bald
        // head, and the body's under tops, bottoms and full outfits alike.
        const bool plant = (key >> 16) == kPlantCategory && (kind == kHairPart || kind == kBodyPart);
        const bool worn = !human && (key >> 16) == wornCategory(kind) && !(wearsBody && (kind == kTopPart || kind == kBottomPart));
        if (!worn && !skin && !plant) {
            continue;
        }
        const std::size_t entries = list.size();
        const bool lastOnly = wearsLastEntryOnly(kind, look.species);
        for (std::size_t j = lastOnly && !skin && !plant && entries > 0 ? entries - 1 : 0; j < entries; ++j) {
            if (list[j].type != kPartProperties) {
                look.problems.push_back("an outfit list holds no part property set");
                continue;
            }
            auto read = readPart(assets, list[j], kind, look.problems, skin || plant ? 0 : wornCategory(kind));
            if (!read) {
                continue;
            }
            SimPart part = std::move(*read);
            if (skin) {
                if (!part.overrides.empty()) {
                    skinOf(look, part.part) = part.overrides[0].material;
                }
                look.skinSets.try_emplace(part.part, part.overrides);
                if (part.part == kHairPart) {
                    bald = std::move(part);
                    continue;
                }
                // Worn as the outfit itself, the list's last entry is the one put on.
                if (!worn || (lastOnly && j + 1 != entries)) {
                    continue;
                }
            }
            if (plant) {
                if (!part.overrides.empty()) {
                    (part.part == kHairPart ? look.plantHead : look.plantBody) = part.overrides[0].material;
                }
                if (part.part == kBodyPart) {
                    look.plantBodySets.push_back(part.overrides);
                }
                continue;
            }
            look.parts.push_back(std::move(part));
        }
    }
    if (human) {
        dressHuman(assets, data, look, wornCategory);
    }
    // An outfit with no hair (a baby's) shows the bald head itself.
    if (!bald.model.empty() && std::none_of(look.parts.begin(), look.parts.end(), [](const SimPart& p) { return p.part == kHairPart; })) {
        look.parts.push_back(std::move(bald));
    }
    return look;
}
namespace {

bool noGuid(const std::string& guid) {
    return guid.empty() || guid == "00000000-0000-0000-0000-000000000000";
}

bool sameGuid(std::string a, std::string b) {
    const auto lowerCase = [](std::string& t) {
        std::transform(t.begin(), t.end(), t.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    };
    lowerCase(a);
    lowerCase(b);
    return a == b;
}

} // namespace

bool alienSkin(const std::string& skinTone) {
    return sameGuid(skinTone, "6baf064a-85ad-4e37-8d81-a987e9f8da46");
}

namespace {

std::string text(const std::map<std::string, std::string>& p, const char* name) {
    const auto it = p.find(name);
    return it != p.end() ? it->second : std::string();
}

// A face overlay's (eyes, eyebrows, makeup) texture, its material's base texture, and the material's
// own name without "_txmt", as the game names a face's composite after it.
FaceOverlayLayer overlayLayer(Assets& assets, const sg::Link& key, const std::map<std::string, std::string>& p) {
    const auto refs = assets.skinResource({reflist::kType, key.group, key.instance, key.instanceHigh});
    const auto links = refs ? reflist::parse(*refs) : std::vector<sg::Link>{};
    const std::uint32_t index = number(p, "materialkeyidx");
    const auto txmt = index < links.size() ? assets.byKey(links[index]) : std::nullopt;
    if (!txmt) {
        return {};
    }
    try {
        const sg::Material material = sg::parseMaterial(*txmt);
        std::string name = material.name;
        if (name.ends_with("_txmt")) {
            name.resize(name.size() - 5);
        }
        return {text(material.properties, "stdMatBaseTextureName"), std::move(name)};
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("Sims: a face overlay's material can't be read: ") + ex.what());
        return {};
    }
}

std::string overlayTexture(Assets& assets, const sg::Link& key, const std::map<std::string, std::string>& p) {
    return overlayLayer(assets, key, p).texture;
}

constexpr std::uint32_t kEyebrowOverlay = 1, kEyeOverlay = 3;

constexpr std::uint32_t kTextureOverlayType = 0x2C1FD8A1, kMeshOverlayType = 0x0C1FE246;

bool fitsNewborn(const std::map<std::string, std::string>& p, const Newborn& baby) {
    return (number(p, "age") & kBabyAge) && (number(p, "gender") & baby.gender) &&
           (noGuid(text(p, "skintone")) || sameGuid(text(p, "skintone"), baby.skinTone));
}

const std::pair<sg::Link, std::map<std::string, std::string>>* drawnBabyBrow(const BabyCatalog& catalog, const Newborn& baby) {
    const std::string tone = facialHairTone(catalog.hairTones, baby.hairTone, kBabyAge);
    std::vector<const std::pair<sg::Link, std::map<std::string, std::string>>*> brows;
    for (const auto& overlay : catalog.overlays) {
        const auto& p = overlay.second;
        if (fitsNewborn(p, baby) && number(p, "subtype") == kEyebrowOverlay && !(number(p, "flags") & 1) &&
            (noGuid(text(p, "hairtone")) || sameGuid(text(p, "hairtone"), tone))) {
            brows.push_back(&overlay);
        }
    }
    return brows.empty() ? nullptr : brows[static_cast<std::size_t>((static_cast<std::uint64_t>(baby.browDraw) * brows.size()) >> 32)];
}

// The newborn's eye colour and eyebrows, lowest layer first.
std::vector<std::string> newbornFaceOverlays(Assets& assets, const BabyCatalog& catalog, const Newborn& baby) {
    std::optional<std::pair<std::uint32_t, std::string>> eyes;
    for (const auto& [key, p] : catalog.overlays) {
        if (fitsNewborn(p, baby) && number(p, "subtype") == kEyeOverlay && sameGuid(text(p, "family"), baby.eyeColour)) {
            eyes.emplace(number(p, "layer"), overlayTexture(assets, key, p));
            break;
        }
    }
    std::vector<std::pair<std::uint32_t, std::string>> layers;
    if (eyes) {
        layers.push_back(*eyes);
    }
    if (const auto* brow = drawnBabyBrow(catalog, baby)) {
        layers.emplace_back(number(brow->second, "layer"), overlayTexture(assets, brow->first, brow->second));
    }
    std::stable_sort(layers.begin(), layers.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    std::vector<std::string> textures;
    for (auto& [layer, texture] : layers) {
        if (!texture.empty()) {
            textures.push_back(std::move(texture));
        }
    }
    return textures;
}

} // namespace

std::string newbornBrowFamily(const BabyCatalog& catalog, const Newborn& baby) {
    const auto* brow = drawnBabyBrow(catalog, baby);
    return brow != nullptr ? text(brow->second, "family") : std::string();
}

BabyCatalog readBabyCatalog(const std::vector<std::filesystem::path>& skinPackages, const std::atomic<bool>* stop) {
    BabyCatalog catalog;
    content::ResourceIndex index;
    for (const auto& path : skinPackages) {
        try {
            index.addPackage(path, content::addedPackageGroup(path));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("skins: a package that can't be read is left out: ") + ex.what());
        }
    }
    content::addDownloads(index);
    constexpr std::uint32_t kHairTone = 0x8C1580B5;
    for (const auto& r : index.resources()) {
        if (stop != nullptr && *stop) {
            break;
        }
        if (r.entry.key.type != kPartProperties && r.entry.key.type != kTextureOverlay && r.entry.key.type != kHairTone) {
            continue;
        }
        try {
            auto p = propset::parse(index.read(r));
            const sg::Link key{r.entry.key.type, r.entry.key.group, r.entry.key.instance, r.entry.key.instanceHigh};
            if (key.type == kHairTone) {
                catalog.hairTones.push_back(catalogPart(key, p));
            } else if (number(p, "age") & kBabyAge) {
                (r.entry.key.type == kPartProperties ? catalog.parts : catalog.overlays).push_back({key, std::move(p)});
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("skins: a resource that can't be read is left out: ") + ex.what());
        }
    }
    return catalog;
}

std::string newbornHairTone(const BabyCatalog& catalog, const std::string& dominant, const std::string& recessive, std::uint32_t gender,
                            std::uint32_t seed) {
    OutfitRandom random(seed);
    const std::string forDominant = adultHairTone(catalog.hairTones, dominant, gender, random);
    const std::string forRecessive = adultHairTone(catalog.hairTones, recessive, gender, random);
    return !sameGuid(forDominant, dominant) && sameGuid(forRecessive, recessive) ? recessive : forDominant;
}

NewbornOutfit newbornOutfit(const BabyCatalog& catalog, const Newborn& baby) {
    constexpr std::uint32_t kEverydayCategory = 1, kHuman = 1;
    NewbornOutfit out;
    // The first set of each part in catalog order: the skin outfit's (by tone) and the everyday body.
    for (const auto& [key, p] : catalog.parts) {
        const std::uint32_t species = number(p, "species"), parts = number(p, "outfit"), category = number(p, "category");
        if (!(number(p, "age") & kBabyAge) || !(number(p, "gender") & baby.gender) || (species != 0 && !(species & kHuman))) {
            continue;
        }
        const std::string tone = text(p, "skintone");
        if (category & kSkinCategory) {
            for (const std::uint32_t kind : {kFacePart, kHairPart, kBodyPart}) {
                if ((parts & kind) && (noGuid(tone) || sameGuid(tone, baby.skinTone))) {
                    out.skin.try_emplace(kind, key);
                }
            }
        }
        if ((category & kEverydayCategory) && (parts & kBodyPart) && (noGuid(tone) || sameGuid(tone, baby.skinTone)) && !out.body) {
            out.body = key;
        }
    }
    return out;
}

SimLook newbornLook(Assets& assets, const BabyCatalog& catalog, const Newborn& baby) {
    constexpr std::uint32_t kEverydayCategory = 1;
    SimLook look;
    look.category = kEverydayCategory;
    look.age = kBabyAge;
    look.gender = baby.gender;
    look.skinTone = baby.skinTone;
    look.skeleton = skeletonName(assets, {}, {}, kBabyAge, kHumanSpecies, look.problems);
    const NewbornOutfit outfit = newbornOutfit(catalog, baby);
    const std::map<std::uint32_t, sg::Link>& skinSets = outfit.skin;
    const std::optional<sg::Link>& body = outfit.body;
    for (const auto& [kind, set] : skinSets) {
        auto part = readPart(assets, set, kind, look.problems);
        if (!part) {
            continue;
        }
        if (kind != kFacePart && !part->overrides.empty()) {
            skinOf(look, kind) = part->overrides[0].material;
        }
        if (kind == kFacePart) {
            part->meshEdit = baby.face;
        }
        // With no hair, the bald head is worn (see simLook).
        if (kind != kBodyPart) {
            look.parts.push_back(std::move(*part));
        }
    }
    if (auto part = body ? readPart(assets, *body, kBodyPart, look.problems) : std::nullopt) {
        look.parts.push_back(std::move(*part));
    } else {
        look.problems.push_back("no baby body");
    }
    look.faceOverlays = newbornFaceOverlays(assets, catalog, baby);
    return look;
}

namespace {

// The face shape's age number of an age flag: a young adult has the adult's face.
std::uint8_t faceShapeAge(std::uint32_t ageFlag) {
    switch (ageFlag) {
    case kToddlerAge: return 0;
    case kChildAge: return 1;
    case kTeenAge: return 2;
    case kElderAge: return 4;
    case kBabyAge: return 5;
    default: return 3;
    }
}

// The change that turns a face into its face template's: the first template in catalog order of
// the family, species, age and gender. None when there is no such template or its mesh can't be read.
std::optional<MeshEdit> faceTemplateEdit(Assets& assets, const OutfitCatalog& catalog, const std::string& family, std::uint32_t age,
                                         std::uint32_t gender, const std::string& skinTone, std::vector<std::string>& problems) {
    constexpr std::uint32_t kHuman = 1;
    const auto t = std::find_if(catalog.faceTemplates.begin(), catalog.faceTemplates.end(), [&](const CatalogPart& p) {
        return p.family == family && (p.species & kHuman) && (p.age & age) && (p.gender & gender);
    });
    if (t == catalog.faceTemplates.end()) {
        return std::nullopt;
    }
    const auto bytes = assets.skinResource(t->key);
    const auto refs = assets.skinResource({reflist::kType, t->key.group, t->key.instance, t->key.instanceHigh});
    if (!bytes || !refs) {
        problems.push_back("a face template can't be found");
        return std::nullopt;
    }
    try {
        const auto p = propset::parse(*bytes);
        const auto links = reflist::parse(*refs);
        const std::uint32_t shape = number(p, "shapekeyidx");
        auto mesh = p.contains("shapekeyidx") && shape < links.size() ? shapeMesh(assets, links[shape]) : std::nullopt;
        if (!mesh) {
            problems.push_back("a face template has no mesh");
            return std::nullopt;
        }
        auto from = std::make_shared<const sg::Mesh>(std::move(*mesh));
        auto masks = std::make_shared<const FaceMasks>(faceRegionMasks(assets, age));
        std::string key = "facetemplate_" + family + "_" + std::to_string(age) + "_" + std::to_string(gender);
        const auto coarse = [&assets, templates = std::vector<CatalogPart>{*t}, family, skinTone, shapeAge = faceShapeAge(age),
                             shapeGender = static_cast<std::uint8_t>(gender == 1 ? 1 : 0)] {
            return farFaceMesh(assets, skinTone, shapeAge, shapeGender, madeFaceVertices(assets, templates, family, skinTone, shapeAge, shapeGender, true));
        };
        return MeshEdit{std::move(key), [from, masks](sg::Mesh& m) { applyFaceTemplate(m, *from, *masks); }, coarse};
    } catch (const std::exception& ex) {
        problems.push_back(std::string("a face template can't be read: ") + ex.what());
        return std::nullopt;
    }
}

} // namespace

std::optional<FittedFaceOverlay> fitToFace(Assets& assets, const sg::Link& key, std::uint32_t age, std::uint32_t gender, const std::string& skinTone,
                                           std::span<const float> face, std::string& problem) {
    std::string missing;
    auto pieces = meshOverlayCatalog(assets, key, missing);
    if (!pieces) {
        problem = missing;
        return std::nullopt;
    }
    const auto baseNode = baseFaceNode(assets, age == kYoungAdultAge ? kAdultAge : age, gender, false, skinTone);
    std::optional<std::vector<std::uint8_t>> baseMesh;
    for (const auto& link : baseNode ? sg::parseContainer(*baseNode).links : std::vector<sg::Link>{}) {
        if (link.type == 0xAC4F8687 && !baseMesh) {  // the node's mesh (GMDC)
            baseMesh = assets.byKey(link);
        }
    }
    auto fitted = baseMesh ? fitMeshOverlay(meshPositions(pieces->mesh), meshPositions(pieces->maskMesh), meshColours(pieces->maskMesh),
                                            meshPositions(*baseMesh), face)
                           : std::vector<float>{};
    if (fitted.empty()) {
        problem = "a mesh overlay can't be fitted to the face";
        return std::nullopt;
    }
    return FittedFaceOverlay{{}, std::move(*pieces), std::move(fitted)};
}

namespace {

// Whether the outfit `category` keeps a mesh overlay of these categories on, as glasses are taken off
// in the shower. An overlay with no categories fits all, and so does any outfit with 0x400.
bool wornInOutfit(std::uint32_t overlayCategories, std::uint32_t category) {
    constexpr std::uint32_t kFitsAllCategory = 0x400;
    return overlayCategories == 0 || (category & kFitsAllCategory) || (overlayCategories & category);
}

// Whether a made Sim's mesh overlay is drawn: a beard, eyebrows or glasses (subtype 0, 1 or 5) the
// outfit `category` keeps on, and jewelry (8) always, as the outfits' own lists say where it is worn.
// A problem is noted for other mesh overlays.
bool drawnMeshOverlay(const CatalogPart& overlay, std::uint32_t category, std::vector<std::string>& problems) {
    constexpr std::uint32_t kBeardSubtype = 0, kEyebrowSubtype = 1, kGlassesSubtype = 5, kJewelrySubtype = 8;
    if (overlay.subtype == kJewelrySubtype) {
        return true;
    }
    if (overlay.subtype != kBeardSubtype && overlay.subtype != kEyebrowSubtype && overlay.subtype != kGlassesSubtype) {
        problems.push_back("a mesh overlay that isn't a beard, eyebrows or glasses isn't drawn yet");
        return false;
    }
    return wornInOutfit(overlay.category, category);
}

// The positions of mesh overlay `key` fitted to `face` (see fitToFace), kept in the Assets under
// `fitName`, which must differ for every overlay, face, age, gender and skin tone. The appearance
// editor draws its Sim view again on every turn, and the fit is slow. Null, with `problem` set,
// when it can't be fitted.
std::shared_ptr<const std::vector<float>> keptFit(Assets& assets, const sg::Link& key, std::uint32_t age, std::uint32_t gender,
                                                  const std::string& skinTone, std::span<const float> face, const std::string& fitName,
                                                  std::string& problem) {
    const std::string name = "fitted mesh overlay " + fitName;
    if (auto kept = assets.derived(name)) {
        return std::static_pointer_cast<const std::vector<float>>(kept);
    }
    auto fitted = fitToFace(assets, key, age, gender, skinTone, face, problem);
    if (!fitted) {
        return nullptr;
    }
    return std::static_pointer_cast<const std::vector<float>>(
        assets.keepDerived(name, std::make_shared<const std::vector<float>>(std::move(fitted->positions))));
}

// A fitted mesh overlay as a part of the Sim's look, its mesh's positions replaced by `shared`.
// `editKey` names the fit for the mesh cache, so it must differ for every overlay and face.
std::optional<SimPart> fittedOverlayPart(Assets& assets, const sg::Link& key, std::shared_ptr<const std::vector<float>> shared,
                                         const std::string& editKey, std::vector<std::string>& problems) {
    constexpr std::uint32_t kAccessoryPart = 0x20;
    auto part = readPart(assets, key, kAccessoryPart, problems);
    if (!part) {
        return std::nullopt;
    }
    // The fitted positions replace every vertex list's, in the mesh's order, when they fit exactly.
    part->meshEdit = std::make_shared<const MeshEdit>(MeshEdit{editKey, [shared](sg::Mesh& m) {
        const auto lists = [](sg::Element& e) { return e.identity == sg::kPositions && e.stream == 0 && e.count > 0; };
        std::size_t total = 0;
        for (auto& e : m.elements) {
            if (lists(e)) {
                if (e.data.size() != static_cast<std::size_t>(e.count) * 3 * sizeof(float)) {
                    return;
                }
                total += static_cast<std::size_t>(e.count) * 3;
            }
        }
        if (total != shared->size()) {
            return;
        }
        std::size_t at = 0;
        for (auto& e : m.elements) {
            if (lists(e)) {
                std::memcpy(e.data.data(), shared->data() + at, e.data.size());
                at += e.data.size() / sizeof(float);
            }
        }
    }});
    return part;
}

// A made Sim's mesh beard, glasses or piece of jewelry as a part of its own, fitted to the Sim's face
// as its character file has it. None, with a problem noted, for other mesh overlays and pieces the catalog lacks, and
// none when the outfit `category` takes it off.
std::optional<SimPart> fittedMeshOverlay(Assets& assets, const OutfitCatalog& catalog, const MadeLook& made, SimLook& look, const sg::Link& key,
                                         std::uint32_t category) {
    const auto found = std::find_if(catalog.faceOverlays.begin(), catalog.faceOverlays.end(), [&](const CatalogPart& p) {
        return p.key.type == key.type && p.key.group == key.group && p.key.instance == key.instance && p.key.instanceHigh == key.instanceHigh;
    });
    if (found == catalog.faceOverlays.end()) {
        look.problems.push_back("a mesh overlay the catalog doesn't have isn't drawn");
        return std::nullopt;
    }
    if (!drawnMeshOverlay(*found, category, look.problems)) {
        return std::nullopt;
    }
    const std::uint8_t shapeGender = look.gender == 1 ? 1 : 0;
    const auto face = made.faceShape ? shapedFaceVertices(assets, *made.faceShape, look.skinTone, faceShapeAge(look.age), shapeGender, false)
                                     : madeFaceVertices(assets, catalog.faceTemplates, made.faceFamily, look.skinTone, faceShapeAge(look.age),
                                                        shapeGender, false);
    std::string problem = "a mesh overlay can't be fitted to the face";
    const std::string faceName = made.faceShape ? "shape" + made.faceShapeName : made.faceFamily;
    const std::string editKey = "fittedoverlay_" + std::to_string(key.group) + "_" + std::to_string(key.instance) + "_" + faceName + "_" +
                                look.skinTone + "_" + std::to_string(look.age) + "_" + std::to_string(look.gender);
    auto fitted = face ? keptFit(assets, key, look.age, look.gender, look.skinTone, face->positions, editKey, problem) : nullptr;
    if (!fitted) {
        look.problems.push_back(problem);
        return std::nullopt;
    }
    return fittedOverlayPart(assets, key, std::move(fitted), editKey, look.problems);
}

// None when the shape has no face of that age and gender.
std::shared_ptr<const MeshEdit> faceShapeEdit(Assets& assets, const faceshape::FaceShape& shape, const std::string& name, std::uint32_t ageFlag,
                                              std::uint32_t gender, const std::string& skinTone) {
    const std::uint32_t age = ageFlag == kYoungAdultAge ? kAdultAge : ageFlag;
    const auto* own = shape.find(faceShapeAge(age), gender == 1 ? 1 : 0, 0);
    if (own == nullptr) {
        return nullptr;
    }
    auto masks = std::make_shared<const FaceMasks>(faceRegionMasks(assets, age));
    auto mesh = std::make_shared<const faceshape::FaceShape::Mesh>(*own);
    auto farShape = std::make_shared<faceshape::FaceShape>();
    if (const auto* far = shape.find(own->age, own->gender, static_cast<std::uint8_t>(kCoarseLevel))) {
        farShape->meshes.push_back(*far);
    }
    const auto coarse = [&assets, farShape, skinTone, shapeAge = own->age, shapeGender = own->gender] {
        return farFaceMesh(assets, skinTone, shapeAge, shapeGender, shapedFaceVertices(assets, *farShape, skinTone, shapeAge, shapeGender, true));
    };
    return std::make_shared<const MeshEdit>(MeshEdit{"faceshape_" + name + "_" + std::to_string(age) + "_" + std::to_string(gender),
                                                     [mesh, masks](sg::Mesh& m) { applyFaceShape(m, *mesh, *masks); }, coarse});
}

} // namespace

bool wearFaceShape(Assets& assets, SimLook& look, const faceshape::FaceShape& shape, const std::string& name) {
    const auto worn = std::find_if(look.parts.begin(), look.parts.end(), [](const SimPart& p) { return p.part == kFacePart; });
    const auto key = baseFacePart(assets, look.age == kYoungAdultAge ? kAdultAge : look.age, look.gender, look.skinTone);
    auto edit = faceShapeEdit(assets, shape, name, look.age, look.gender, look.skinTone);
    auto base = worn != look.parts.end() && key && edit ? readPart(assets, *key, kFacePart, look.problems) : std::nullopt;
    if (!base) {
        return false;
    }
    base->meshEdit = std::move(edit);
    *worn = std::move(*base);
    return true;
}

SimLook madeSimLook(Assets& assets, const OutfitCatalog& catalog, const MadeLook& made, std::uint32_t category) {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246;
    // The face parts an outfit brought are found by their object's group, as an NPC's are.
    std::optional<Assets::CharacterInUse> outfitParts;
    if (made.outfitFaceGroup) {
        outfitParts.emplace(assets, *made.outfitFaceGroup);
    }
    SimLook look = simLook(assets, made.data, category);
    look.problems.insert(look.problems.end(), made.problems.begin(), made.problems.end());
    look.fat = made.fat && look.age != kToddlerAge && look.age != kBabyAge;
    // The game gives the made Sim a face of its own, built on the bare skin outfit's and worn in
    // every outfit (its part property set has no category).
    const auto skinFace = made.data.lists.find(kSkinCategory << 16 | kFacePart);
    if (skinFace != made.data.lists.end() && !skinFace->second.empty() &&
        std::none_of(look.parts.begin(), look.parts.end(), [](const SimPart& p) { return p.part == kFacePart; })) {
        if (auto face = readPart(assets, skinFace->second.back(), kFacePart, look.problems)) {
            look.parts.push_back(std::move(*face));
        }
    }
    if (made.faceShape) {
        if (auto shared = faceShapeEdit(assets, *made.faceShape, made.faceShapeName, look.age, look.gender, look.skinTone)) {
            for (auto& part : look.parts) {
                if (part.part == kFacePart) {
                    part.meshEdit = shared;
                }
            }
        }
    } else if (!made.faceFamily.empty()) {
        if (auto edit = faceTemplateEdit(assets, catalog, made.faceFamily, look.age == kYoungAdultAge ? kAdultAge : look.age, look.gender,
                                         look.skinTone, look.problems)) {
            auto shared = std::make_shared<const MeshEdit>(std::move(*edit));
            for (auto& part : look.parts) {
                if (part.part == kFacePart) {
                    part.meshEdit = shared;
                }
            }
        }
    }
    std::vector<std::pair<std::uint32_t, std::string>> layers;
    for (const auto& key : made.faceOverlays) {
        if (key.type == kMeshOverlay) {
            if (auto overlay = fittedMeshOverlay(assets, catalog, made, look, key, category)) {
                look.parts.push_back(std::move(*overlay));
            }
            continue;
        }
        const auto bytes = assets.skinResource(key);
        if (!bytes) {
            continue;
        }
        try {
            const auto p = propset::parse(*bytes);
            layers.emplace_back(number(p, "layer"), overlayTexture(assets, key, p));
        } catch (const std::exception& ex) {
            look.problems.push_back(std::string("a face overlay can't be read: ") + ex.what());
        }
    }
    for (const auto& piece : wornJewelry(catalog, jewelryLists(made.data))) {
        if (!wornInOutfit(piece.outfits, category)) {
            continue;
        }
        if (auto overlay = fittedMeshOverlay(assets, catalog, made, look, piece.piece, category)) {
            look.parts.push_back(std::move(*overlay));
        }
    }
    std::stable_sort(layers.begin(), layers.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
    for (auto& [layer, texture] : layers) {
        if (!texture.empty()) {
            look.faceOverlays.push_back(std::move(texture));
        }
    }
    return look;
}

namespace {

// The bare picture Sim of `age` and `gender` in skin tone `tone`.
SimLook pictureSim(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& tone) {
    constexpr std::uint32_t kEverydayCategory = 1, kHuman = 1, kDefaultFitness = 0;
    SimLook look;
    look.category = kEverydayCategory;
    look.age = age;
    look.gender = gender;
    look.skinTone = catalogGuid(tone);
    look.skeleton = skeletonName(assets, {}, {}, age, kHumanSpecies, look.problems);
    // A teen is the adult skeleton made smaller, as every teen's age data says.
    constexpr float kTeenStretch = 0.94f;
    look.stretch = age == kTeenAge ? kTeenStretch : 1.0f;
    // The first bare skin set of each part in catalog order, of medium skin at the default fitness.
    // A young adult wears the adults' skin.
    const std::uint32_t skinAge = age == kYoungAdultAge ? kAdultAge : age;
    std::map<std::uint32_t, sg::Link> skin;
    for (const auto& p : catalog.parts) {
        if (!(p.category & kSkinCategory) || !(p.age & skinAge) || !(p.gender & gender) || !(p.species & kHuman) || p.skinTone != look.skinTone ||
            p.fitness != kDefaultFitness) {
            continue;
        }
        for (const std::uint32_t kind : {kHairPart, kFacePart, kTopPart, kBottomPart, kBodyPart}) {
            if (p.parts & kind) {
                skin.try_emplace(kind, p.key);
            }
        }
    }
    for (const auto& [kind, set] : skin) {
        auto part = readPart(assets, set, kind, look.problems);
        if (!part) {
            continue;
        }
        if (kind != kFacePart && !part->overrides.empty()) {
            skinOf(look, kind) = part->overrides[0].material;
        }
        look.parts.push_back(std::move(*part));
    }
    return look;
}

} // namespace

SimLook facePictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender) {
    return pictureSim(assets, catalog, age, gender, "00000002-0000-0000-0000-000000000000");  // Medium
}

namespace {

constexpr const char* kMannequinTone = "6eea47c7-8a35-4be7-9242-dcd082f53b55";

void dressIn(SimLook& look, Assets& assets, const OutfitCatalog& catalog, const sg::Link& piece) {
    const CatalogPart* part = findPart(catalog, piece);
    if (part == nullptr) {
        look.problems.push_back("the clothing piece isn't in the catalog");
        return;
    }
    const std::uint32_t kind = (part->parts & kTopPart) ? kTopPart : (part->parts & kBottomPart) ? kBottomPart : kBodyPart;
    // A top or bottom replaces the mannequin's own and its body, a body all three.
    const std::uint32_t covers = kind == kBodyPart ? (kTopPart | kBottomPart | kBodyPart) : (kind | kBodyPart);
    std::erase_if(look.parts, [&](const SimPart& p) { return (p.part & covers) != 0; });
    if (auto worn = readPart(assets, piece, kind, look.problems)) {
        look.parts.push_back(std::move(*worn));
    }
}

// The bald head is only the scalp under the hair.
void putHair(SimLook& look, Assets& assets, const sg::Link& hair) {
    std::erase_if(look.parts, [](const SimPart& p) { return p.part == kHairPart; });
    if (auto part = readPart(assets, hair, kHairPart, look.problems)) {
        look.parts.push_back(std::move(*part));
    }
}

} // namespace

SimLook clothingPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const sg::Link& piece) {
    SimLook look = pictureSim(assets, catalog, age, gender, kMannequinTone);
    dressIn(look, assets, catalog, piece);
    // Clothes made for heavy Sims are shown on a heavy figure.
    constexpr std::uint32_t kHeavyFitness = 2;
    const CatalogPart* part = findPart(catalog, piece);
    look.fat = part != nullptr && part->fitness == kHeavyFitness && look.age != kToddlerAge && look.age != kBabyAge;
    return look;
}

SimLook shopViewLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                     const std::vector<sg::Link>& pieces, const std::optional<sg::Link>& hair) {
    SimLook look = pictureSim(assets, catalog, age, gender, kMannequinTone);
    for (const auto& piece : pieces) {
        dressIn(look, assets, catalog, piece);
    }
    if (hair) {
        putHair(look, assets, *hair);
    }
    return look;
}

SimLook presetPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& family) {
    SimLook look = facePictureLook(assets, catalog, age, gender);
    if (auto edit = faceTemplateEdit(assets, catalog, family, age == kYoungAdultAge ? kAdultAge : age, gender, look.skinTone, look.problems)) {
        auto shared = std::make_shared<const MeshEdit>(std::move(*edit));
        for (auto& part : look.parts) {
            if (part.part == kFacePart) {
                part.meshEdit = shared;
            }
        }
    }
    return look;
}

SimLook hairPictureLook(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const sg::Link& hair) {
    SimLook look = facePictureLook(assets, catalog, age, gender);
    putHair(look, assets, hair);
    return look;
}

std::string skinUnderClothes(const SimLook& look, bool separates) {
    if (separates) {
        return look.skinBottom;
    }
    return look.skinBody.empty() ? look.skinTop : look.skinBody;
}

namespace {

// A layer's texture for a clothing composite, as the game takes it: the material's base texture,
// when there is one and it and the material's spec mask and normal map (when named) are found.
// Empty for a layer the game leaves out.
std::string compositeLayerTexture(Assets& assets, const std::string& material) {
    const auto data = assets.byName(kTxmt, material + "_txmt");
    if (!data) {
        return {};
    }
    try {
        const auto m = sg::parseMaterial(*data);
        const auto named = [&](const char* property) {
            const auto it = m.properties.find(property);
            return it != m.properties.end() ? it->second : std::string();
        };
        const std::string base = named("stdMatBaseTextureName");
        if (base.empty() || !assets.textureSize(base)) {
            return {};
        }
        for (const char* other : {"stdMatSpecMaskTextureName", "stdMatNormalMapTextureName"}) {
            if (const std::string name = named(other); !name.empty() && !assets.textureSize(name)) {
                return {};
            }
        }
        return base;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("Sims: a material that can't be read is left out of a composite: ") + ex.what());
    }
    return {};
}

bool isSimSkinMaterial(Assets& assets, const std::string& material) {
    const auto data = assets.byName(kTxmt, material + "_txmt");
    if (!data) {
        return false;
    }
    try {
        return lower(sg::parseMaterial(*data).type) == "simskin";
    } catch (const std::exception&) {
        return false;
    }
}

// The material of a set the game lays under a clothing group named `group`: the set's only one,
// otherwise the one whose subset has that name (ignoring case). Empty when none has it.
std::string setMaterialFor(const std::vector<sg::MaterialOverride>& set, const std::string& group) {
    if (set.size() == 1) {
        return set.front().material;
    }
    for (const auto& o : set) {
        if (lower(o.group) == lower(group)) {
            return o.material;
        }
    }
    return {};
}

// The skin set under clothes of part `kind`: that part's own skin set, otherwise the top's, the
// bottom's and the body's, in that order. A look without its sets (made from the catalog) has
// only its single skin materials.
std::vector<sg::MaterialOverride> skinSetUnder(const SimLook& look, std::uint32_t kind) {
    for (const std::uint32_t k : {kind, kTopPart, kBottomPart, kBodyPart}) {
        if (const auto it = look.skinSets.find(k); it != look.skinSets.end()) {
            return it->second;
        }
    }
    const std::string single = skinUnderClothes(look, kind == kBottomPart);
    return single.empty() ? std::vector<sg::MaterialOverride>{} : std::vector<sg::MaterialOverride>{{single, {}}};
}

} // namespace

const CatalogPart* defaultSkinPart(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, std::uint32_t species,
                                   std::initializer_list<std::uint32_t> parts) {
    PartQuery query;
    query.age = age == kYoungAdultAge ? kAdultAge : age;
    query.gender = gender;
    query.species = species;
    query.category = kSkinCategory;
    query.skinTone = catalogGuid("00000002-0000-0000-0000-000000000000");
    for (const std::uint32_t part : parts) {
        query.part = part;
        if (const auto found = findParts(catalog, query); !found.empty()) {
            return found.front();
        }
    }
    return nullptr;
}

std::vector<sg::MaterialOverride> defaultSkinSet(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age,
                                                 std::uint32_t gender, std::uint32_t species, std::initializer_list<std::uint32_t> parts) {
    const CatalogPart* part = defaultSkinPart(catalog, age, gender, species, parts);
    if (part == nullptr) {
        return {};
    }
    std::vector<std::string> problems;
    try {
        if (auto read = readPart(assets, part->key, kBodyPart, problems)) {
            return std::move(read->overrides);
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("Sims: the default skin can't be read: ") + ex.what());
    }
    return {};
}

std::map<std::pair<std::size_t, std::size_t>, std::string> clothesComposites(
    SceneBuilder& builder, Assets& assets, const SimLook& look,
    const std::function<std::vector<sg::MaterialOverride>()>& defaultSkin) {
    std::map<std::pair<std::size_t, std::size_t>, std::string> out;
    std::optional<std::vector<sg::MaterialOverride>> fallback;
    const auto dress = [&](std::initializer_list<std::uint32_t> kinds, std::uint32_t skinKind) {
        // The groups by subset name, a bottom's taken as the top's, in the order the parts list them.
        std::map<std::string, std::vector<std::pair<std::size_t, std::size_t>>> named;
        for (const std::uint32_t kind : kinds) {
            for (std::size_t i = 0; i < look.parts.size(); ++i) {
                if (look.parts[i].part != kind) {
                    continue;
                }
                for (std::size_t j = 0; j < look.parts[i].overrides.size(); ++j) {
                    const std::string& group = look.parts[i].overrides[j].group;
                    named[group == "bottom" ? "top" : group].push_back({i, j});
                }
            }
        }
        const auto skin = skinSetUnder(look, skinKind);
        for (const auto& [group, members] : named) {
            std::vector<std::string> own;
            for (const auto& [i, j] : members) {
                const std::string& material = look.parts[i].overrides[j].material;
                if (isSimSkinMaterial(assets, material)) {
                    own.push_back(material);
                }
            }
            if (own.empty()) {
                continue;
            }
            std::string name, first;
            std::vector<std::string> textures;
            std::size_t skinLayers = 0;
            const auto add = [&](const std::string& material, bool isSkin) {
                if (material.empty()) {
                    return;
                }
                if (first.empty()) {
                    first = material;
                }
                name += "_" + material;
                if (const std::string texture = compositeLayerTexture(assets, material); !texture.empty()) {
                    textures.push_back(texture);
                    skinLayers += isSkin ? 1 : 0;
                }
            };
            std::string skinMaterial = setMaterialFor(skin, group);
            if (skinMaterial.empty()) {
                if (!fallback) {
                    fallback = defaultSkin ? defaultSkin()
                                           : defaultSkinSet(assets, assets.outfitCatalog(), look.age, look.gender, look.species);
                }
                skinMaterial = setMaterialFor(*fallback, group);
            }
            add(skinMaterial, true);
            for (const auto& set : look.plantBodySets) {
                add(setMaterialFor(set, group), true);
            }
            for (const auto& material : own) {
                add(material, false);
            }
            // The composite is drawn with a SimSkin copy of its bottom layer's material (the skin's),
            // so a clothing material's own blending, layer or cull mode plays no part.
            const bool made = !textures.empty() && (builder.compositeMaterial(name, first, textures, skinLayers, "SimSkin") >= 0 ||
                                                    builder.compositeMaterial(name, own.front(), textures, skinLayers) >= 0);
            if (!made) {
                continue;
            }
            for (const auto& member : members) {
                out[member] = name;
            }
        }
    };
    const auto wears = [&](std::uint32_t kind) {
        return std::any_of(look.parts.begin(), look.parts.end(), [&](const SimPart& p) { return p.part == kind; });
    };
    if (wears(kTopPart) || wears(kBottomPart)) {
        dress({kTopPart, kBottomPart}, kBottomPart);
    }
    if (wears(kBodyPart)) {
        dress({kBodyPart}, kBodyPart);
    }
    return out;
}

namespace {

// With none of the hair tone the game takes its proxy's, then the black one, or the grey one for an elder.
const CatalogPart* overlayOfTone(const OutfitCatalog& catalog, std::uint32_t type, const std::string& family, std::uint32_t age,
                                 std::uint32_t gender, std::uint32_t species, const FaceTones& tones) {
    constexpr std::uint32_t kElder = 0x10;
    const std::string guid = catalogGuid(family), skin = catalogGuid(tones.skin);
    const auto find = [&](const std::string& hair) -> const CatalogPart* {
        const auto it = std::find_if(catalog.faceOverlays.begin(), catalog.faceOverlays.end(), [&](const CatalogPart& p) {
            return p.key.type == type && p.family == guid && (p.age & age) && (p.gender & gender) && (p.species & species) &&
                   tonesGoTogether(catalogGuid(p.skinTone), skin) && tonesGoTogether(catalogGuid(p.hairTone), hair);
        });
        return it != catalog.faceOverlays.end() ? &*it : nullptr;
    };
    const CatalogPart* part = find(catalogGuid(tones.hair));
    if (const std::string proxy = hairToneProxy(catalog.hairTones, tones.hair); part == nullptr && proxy != tones.hair) {
        part = find(catalogGuid(proxy));
    }
    return part != nullptr ? part : find(catalogGuid((age & kElder) ? "00000005-0000-0000-0000-000000000000" : "00000001-0000-0000-0000-000000000000"));
}

} // namespace

std::vector<FaceOverlayLayer> faceOverlayLayers(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                                                std::uint32_t species, const std::vector<std::string>& families, const FaceTones& tones) {
    struct Layer {
        std::uint32_t layer = 0;
        FaceOverlayLayer overlay;
    };
    std::vector<std::uint32_t> bins;  // in the order first met
    std::map<std::uint32_t, Layer> byBin;
    for (const auto& family : families) {
        const CatalogPart* part = overlayOfTone(catalog, kTextureOverlayType, family, age, gender, species, tones);
        if (part == nullptr) {
            continue;
        }
        const auto bytes = assets.skinResource(part->key);
        if (!bytes) {
            continue;
        }
        try {
            const auto p = propset::parse(*bytes);
            if (!byBin.contains(part->bin)) {
                bins.push_back(part->bin);
            }
            byBin[part->bin] = {part->layer, overlayLayer(assets, part->key, p)};
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("Sims: a face overlay can't be read: ") + ex.what());
        }
    }
    std::vector<Layer> stack;
    for (const std::uint32_t bin : bins) {
        const Layer& l = byBin[bin];
        const auto at = std::find_if(stack.begin(), stack.end(), [&](const Layer& s) { return l.layer < s.layer; });
        stack.insert(at, l);
    }
    std::vector<FaceOverlayLayer> out;
    for (auto& l : stack) {
        if (!l.overlay.texture.empty()) {
            out.push_back(std::move(l.overlay));
        }
    }
    return out;
}

std::vector<sg::Link> faceOverlayKeys(const OutfitCatalog& catalog, const std::vector<std::string>& families, std::uint32_t age,
                                      std::uint32_t gender, std::uint32_t species, const FaceTones& tones) {
    std::vector<sg::Link> keys;
    for (const auto& family : families) {
        for (const std::uint32_t type : {kTextureOverlayType, kMeshOverlayType}) {
            if (const CatalogPart* part = overlayOfTone(catalog, type, family, age, gender, species, tones)) {
                keys.push_back(part->key);
                break;
            }
        }
    }
    return keys;
}

std::vector<std::string> faceOverlayTextures(Assets& assets, const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender,
                                             std::uint32_t species, const std::vector<std::string>& families, const FaceTones& tones) {
    std::vector<std::string> textures;
    for (auto& l : faceOverlayLayers(assets, catalog, age, gender, species, families, tones)) {
        textures.push_back(std::move(l.texture));
    }
    return textures;
}

namespace {

// The positions of the mesh a part's model draws: its first shape's first geometry node's mesh.
// Empty when a piece can't be found.
std::vector<float> partMeshPositions(Assets& assets, const SimPart& part) {
    constexpr std::uint32_t kShapeType = 0xFC6EB1F7, kNodeType = 0x7BA3838C, kMeshType = 0xAC4F8687;
    const auto cres = part.modelKey ? assets.byKey(*part.modelKey) : assets.byName(kCres, part.model + "_cres");
    if (!cres) {
        return {};
    }
    for (const auto& link : sg::parseContainer(*cres).links) {
        const auto shapeBytes = link.type == kShapeType ? assets.byKey(link) : std::nullopt;
        if (!shapeBytes) {
            continue;
        }
        const auto shape = sg::parseShape(*shapeBytes);
        std::optional<std::vector<std::uint8_t>> node;
        if (!shape.geometryNodes.empty() && !shape.geometryNodes[0].empty()) {
            node = assets.byName(kNodeType, shape.geometryNodes[0]);
        } else if (!shape.geometryLinks.empty() && shape.geometryLinks[0] && *shape.geometryLinks[0] < shape.container.links.size()) {
            node = assets.byKey(shape.container.links[*shape.geometryLinks[0]]);
        }
        for (const auto& nodeLink : node ? sg::parseContainer(*node).links : std::vector<sg::Link>{}) {
            if (nodeLink.type == kMeshType) {
                if (const auto mesh = assets.byKey(nodeLink)) {
                    return meshPositions(*mesh);
                }
            }
        }
        return {};
    }
    return {};
}

// A name for a fit to one face, from the face's positions, for the mesh cache.
std::string faceFitKey(const sg::Link& overlay, std::span<const float> face) {
    std::uint64_t hash = 0xCBF29CE484222325ull;
    for (const float f : face) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof bits);
        hash = (hash ^ bits) * 0x100000001B3ull;
    }
    return "fittedoverlay_" + std::to_string(overlay.group) + "_" + std::to_string(overlay.instance) + "_" + std::to_string(hash);
}

} // namespace

std::optional<std::vector<FittedFaceOverlay>> fittedFaceOverlays(Assets& assets, const OutfitCatalog& catalog, const AgeData& data,
                                                                 const std::vector<std::string>& families, const std::string& hairTone,
                                                                 std::string& problem) {
    constexpr std::uint32_t kEverydayFace = 1u << 16 | kFacePart;
    const auto number = [&](const char* name) { return propset::number(data.properties, name); };
    const std::uint32_t age = number("age"), gender = number("gender"), species = number("species") != 0 ? number("species") : 1;
    const auto skin = data.properties.find("skincolor");
    const std::string skinTone = skin != data.properties.end() ? skin->second : std::string();
    std::vector<FittedFaceOverlay> out;
    std::vector<float> face;
    for (const auto& family : families) {
        const CatalogPart* overlay = overlayOfTone(catalog, kMeshOverlayType, family, age, gender, species, {skinTone, hairTone});
        if (overlay == nullptr) {
            continue;
        }
        if (face.empty()) {
            const auto faces = data.lists.find(kEverydayFace);
            std::vector<std::string> problems;
            const auto part = faces != data.lists.end() && !faces->second.empty() ? readPart(assets, faces->second.front(), kFacePart, problems)
                                                                                 : std::nullopt;
            face = part ? partMeshPositions(assets, *part) : std::vector<float>{};
            if (face.empty()) {
                problem = "the Sim's face mesh can't be read";
                return std::nullopt;
            }
        }
        auto fitted = fitToFace(assets, overlay->key, age, gender, skinTone, face, problem);
        if (!fitted) {
            return std::nullopt;
        }
        fitted->part = *overlay;
        out.push_back(std::move(*fitted));
    }
    return out;
}

void wearMeshOverlays(Assets& assets, const OutfitCatalog& catalog, SimLook& look, const std::vector<std::string>& families,
                      const FaceTones& tones, const std::vector<WornJewelry>& jewelry, const faceshape::FaceShape* shape) {
    const auto first = std::find_if(look.parts.begin(), look.parts.end(), [](const SimPart& p) { return p.part == kFacePart; });
    if (first == look.parts.end()) {
        return;
    }
    std::vector<float> face;
    if (shape != nullptr) {
        const auto shaped = shapedFaceVertices(assets, *shape, look.skinTone, faceShapeAge(look.age), look.gender == 1 ? 1 : 0, false);
        face = shaped ? shaped->positions : std::vector<float>{};
    } else {
        face = partMeshPositions(assets, *first);
    }
    // The face parts after the first are the overlays the character file holds fitted, as the game
    // writes them after the face.
    bool faceKept = false;
    std::erase_if(look.parts, [&](const SimPart& p) {
        if (p.part == kFacePart && !faceKept) {
            faceKept = true;
            return false;
        }
        return p.part == kFacePart || (p.meshEdit && p.meshEdit->key.starts_with("fittedoverlay_"));
    });
    std::vector<const CatalogPart*> worn;
    for (const auto& family : families) {
        const CatalogPart* overlay = overlayOfTone(catalog, kMeshOverlayType, family, look.age, look.gender, look.species, tones);
        if (overlay != nullptr && wornInOutfit(overlay->category, look.category)) {
            worn.push_back(overlay);
        }
    }
    for (const auto& piece : jewelry) {
        const CatalogPart* overlay = overlayOfTone(catalog, kMeshOverlayType, piece.family, look.age, look.gender, look.species, tones);
        if (overlay != nullptr && wornInOutfit(piece.outfits, look.category)) {
            worn.push_back(overlay);
        }
    }
    for (const CatalogPart* overlay : worn) {
        std::string problem = "a mesh overlay can't be fitted to the face";
        const std::string editKey = faceFitKey(overlay->key, face);
        const std::string fitName = editKey + "_" + look.skinTone + "_" + std::to_string(look.age) + "_" + std::to_string(look.gender);
        auto fitted = face.empty() ? nullptr : keptFit(assets, overlay->key, look.age, look.gender, look.skinTone, face, fitName, problem);
        if (!fitted) {
            look.problems.push_back(problem);
            continue;
        }
        if (auto part = fittedOverlayPart(assets, overlay->key, std::move(fitted), editKey, look.problems)) {
            look.parts.push_back(std::move(*part));
        }
    }
}

std::vector<const CatalogPart*> meshOverlayParts(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, std::uint32_t species,
                                                 const std::vector<std::string>& families, const FaceTones& tones) {
    std::vector<const CatalogPart*> out;
    for (const auto& family : families) {
        if (const CatalogPart* overlay = overlayOfTone(catalog, kMeshOverlayType, family, age, gender, species, tones)) {
            out.push_back(overlay);
        }
    }
    return out;
}

std::string overlayPictureName(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& family,
                               const std::string& hairTone, std::uint32_t species) {
    const FaceTones tones{{}, hairTone};
    const CatalogPart* part = overlayOfTone(catalog, kTextureOverlayType, family, age, gender, species, tones);
    if (part == nullptr) {
        part = overlayOfTone(catalog, kMeshOverlayType, family, age, gender, species, tones);
    }
    const char* speciesWord = species == kDogSpecies ? "dog" : species == kSmallDogSpecies ? "smalldog" : species == kCatSpecies ? "cat" : "";
    const char* ageWord = age == kToddlerAge ? "toddler" : age == kChildAge ? "child" : age == kTeenAge ? "teen" : age == kAdultAge ? "adult"
                        : age == kElderAge ? "elder" : age == kYoungAdultAge ? "youngadult" : nullptr;
    const char* genderWord = gender == 1 ? "female" : gender == 2 ? "male" : nullptr;
    if (part == nullptr || ageWord == nullptr || genderWord == nullptr) {
        return {};
    }
    return std::string(ageWord) + genderWord + speciesWord + "_" + dashedGuid(part->family) + "_" + dashedGuid(part->hairTone);
}

std::string clothingPictureName(std::uint32_t age, std::uint32_t gender, const CatalogPart& piece) {
    const char* ageWord = age == kToddlerAge ? "toddler" : age == kChildAge ? "child" : age == kTeenAge ? "teen" : age == kAdultAge ? "adult"
                        : age == kElderAge ? "elder" : age == kYoungAdultAge ? "youngadult" : nullptr;
    const char* genderWord = gender == 1 ? "female" : gender == 2 ? "male" : nullptr;
    if (ageWord == nullptr || genderWord == nullptr) {
        return {};
    }
    const auto signedText = [](std::uint32_t v) { return std::to_string(static_cast<std::int32_t>(v)); };
    std::string name = std::string(ageWord) + genderWord + "_" + signedText(piece.key.group) + "-" + signedText(piece.key.type) + "-" +
                       signedText(piece.key.instance);
    const std::string tone = catalogGuid(piece.hairTone);
    if (tone.size() == 32 && std::any_of(tone.begin(), tone.end(), [](char c) { return c != '0'; })) {
        name += "_" + tone.substr(0, 8) + "-" + tone.substr(8, 4) + "-" + tone.substr(12, 4) + "-" + tone.substr(16, 4) + "-" + tone.substr(20);
    }
    return name;
}

std::string faceWithOverlays(SceneBuilder& builder, const SimLook& look, const std::string& material) {
    if (look.faceOverlays.empty()) {
        return material;
    }
    std::string name = "_" + material;
    for (const auto& t : look.faceOverlays) {
        name += "_" + t;
    }
    return builder.layeredMaterial(name, material, {}, look.faceOverlays) >= 0 ? name : material;
}

std::string hairOverScalp(SceneBuilder& builder, Assets& assets, const SimLook& look, const std::string& material,
                          const std::function<std::vector<sg::MaterialOverride>()>& defaultHead) {
    // A scalp is composited as clothes are, and a layer without a texture it can find is left out.
    // The bald head's material is the base, so a scalp that blends is drawn solid.
    if (!isSimSkinMaterial(assets, material)) {
        return material;
    }
    std::string head = look.skinHair;
    if (head.empty()) {
        const auto set = defaultHead ? defaultHead()
                                     : defaultSkinSet(assets, assets.outfitCatalog(), look.age, look.gender, look.species, {kHairPart});
        head = set.empty() ? std::string() : set.front().material;
    }
    std::string name;
    std::vector<std::string> textures;
    std::size_t skinLayers = 0;
    for (const std::string* layer : {&std::as_const(head), &look.plantHead, &material}) {
        if (layer->empty()) {
            continue;
        }
        name += "_" + *layer;
        if (const std::string texture = compositeLayerTexture(assets, *layer); !texture.empty()) {
            textures.push_back(texture);
            skinLayers += layer != &material ? 1 : 0;
        }
    }
    const std::string& base = head.empty() ? material : head;
    if (textures.empty() || builder.compositeMaterial(name, base, textures, skinLayers, "SimSkin") < 0) {
        return material;
    }
    return name;
}

namespace {

// The type new Sims are made from. Its own resources serve Sims whose files carry no trees.
constexpr std::uint32_t kTemplatePersonGuid = 0x7FD96B54;
constexpr std::uint32_t kBoneNames = 0x90;

// The SLOT a Sim of type `definition` uses: `own`, or the SLOT of the type it was cloned from when
// the game takes that one (see objd::takesOriginalSlots).
slot::Slots personSlots(Assets& assets, const objd::ObjectDefinition& definition, slot::Slots own) {
    const std::uint32_t originalGuid = objd::originalGuid(definition);
    const auto group = originalGuid != 0 ? assets.objectGroup(originalGuid) : std::nullopt;
    const objd::ObjectDefinition* original = group ? assets.objectDefinition(originalGuid) : nullptr;
    if (original == nullptr) {
        return own;
    }
    const auto bytes = assets.byKey({types::kSlots, *group, definition.field(objd::field::kSlotsId), 0});
    if (!bytes) {
        return own;
    }
    try {
        slot::Slots from = slot::parse(*bytes);
        if (objd::takesOriginalSlots(definition, own.entries.size(), *original, from.entries.size())) {
            return from;
        }
    } catch (const std::exception&) {
    }
    return own;
}

// The group a character file's Sim reads its bone names from in place of its own table: that of the
// NPC template (OBJD type 0x10) it was made from, or the template person's when the file has no trees
// of its own. The file's table is a copy that can be older than the template's. None: its own.
std::optional<std::uint32_t> boneNameGroup(Assets& assets, const objd::ObjectDefinition& definition, bool ownTrees) {
    constexpr std::uint16_t kNpcTemplateType = 0x10;
    const std::uint32_t originalGuid = objd::originalGuid(definition);
    const objd::ObjectDefinition* original = originalGuid != 0 ? assets.objectDefinition(originalGuid) : nullptr;
    if (original != nullptr) {
        return original->field(objd::field::kType) == kNpcTemplateType ? assets.objectGroup(originalGuid) : std::nullopt;
    }
    return ownTrees ? std::nullopt : assets.objectGroup(kTemplatePersonGuid);
}

// The bones (lowercase) a Sim's SLOT entries sit at, named by its "Model - Bones" strings: each
// container slot's by slot, or with `targeting` each targeting slot's. A container slot names a bone
// only when its flag word has 0x20000, as the game reads it. Any other gets none and holds what is
// in it at the Sim's root: slot 17, where a pizza box plays its counter get and put clips. The
// entry's offset from the root is not applied yet.
std::vector<std::string> slotBonesOf(const slot::Slots& parsed, const std::vector<std::string>& entries, bool targeting) {
    constexpr std::uint32_t kBoneSlot = 0x20000;
    const auto boneName = [&](std::int32_t b) {
        return b >= 0 && static_cast<std::size_t>(b) < entries.size() ? lower(entries[static_cast<std::size_t>(b)]) : std::string();
    };
    std::vector<std::string> bones;
    if (targeting) {
        for (const auto& e : parsed.entries) {
            if (e.type == slot::kTargetSlot) {
                bones.push_back(boneName(e.bone));
            }
        }
        return bones;
    }
    for (const auto& e : parsed.entries) {
        if (e.type == slot::kContainerSlot) {
            bones.push_back((e.objectFlags & kBoneSlot) != 0 ? boneName(e.bone) : std::string());
        }
    }
    return bones;
}

} // namespace

std::string simSlotBone(Assets& assets, const std::filesystem::path& characterFile, std::size_t slot) {
    const auto bones = simSlotBones(assets, characterFile);
    return slot < bones.size() ? bones[slot] : std::string();
}

std::vector<std::string> simSlotBones(Assets& assets, const std::filesystem::path& characterFile, bool targeting) {
    try {
        dbpf::Package package{characterFile};
        const dbpf::IndexEntry* definition = nullptr;
        bool trees = false;
        for (const auto& e : package.entries()) {
            if (e.key.type == types::kObjectDefinition) {
                definition = &e;
            }
            trees = trees || e.key.type == types::kBehavior;
        }
        if (definition == nullptr) {
            return {};
        }
        const objd::ObjectDefinition parsedDefinition = objd::parse(package.read(*definition));
        const std::uint32_t slotsId = parsedDefinition.field(objd::field::kSlotsId);
        const dbpf::IndexEntry *slots = nullptr, *names = nullptr;
        for (const auto& e : package.entries()) {
            if (e.key.type == types::kSlots && e.key.instance == slotsId) {
                slots = &e;
            } else if (e.key.type == types::kStringTable && e.key.instance == kBoneNames) {
                names = &e;
            }
        }
        if (slots == nullptr) {
            return {};
        }
        const auto parsed = personSlots(assets, parsedDefinition, slot::parse(package.read(*slots)));
        std::vector<std::string> entries;
        if (const auto group = boneNameGroup(assets, parsedDefinition, trees)) {
            entries = assets.objectStrings(*group, kBoneNames);
        }
        if (entries.empty() && names != nullptr) {
            const auto table = str::parse(package.read(*names));
            for (const str::Entry* e : table.forLanguage(1)) {
                entries.push_back(e->value);
            }
        }
        if (entries.empty()) {
            const auto group = assets.objectGroup(kTemplatePersonGuid);
            entries = group ? assets.objectStrings(*group, kBoneNames) : std::vector<std::string>();
        }
        return slotBonesOf(parsed, entries, targeting);
    } catch (const std::exception&) {
        return {};
    }
}

std::vector<std::string> npcSlotBones(Assets& assets, std::uint32_t guid, bool targeting) {
    const objd::ObjectDefinition* definition = assets.objectDefinition(guid);
    const auto group = assets.objectGroup(guid);
    if (definition == nullptr || !group) {
        return {};
    }
    const Assets::CharacterInUse inUse(assets, *group);
    const auto slots = assets.byKey({types::kSlots, *group, definition->field(objd::field::kSlotsId), 0});
    const auto entries = assets.objectStrings(*group, kBoneNames);
    if (!slots || entries.empty()) {
        return {};
    }
    try {
        const objd::ObjectDefinition own = *definition;
        return slotBonesOf(personSlots(assets, own, slot::parse(*slots)), entries, targeting);
    } catch (const std::exception&) {
        return {};
    }
}

std::string standingIdle(Assets& assets, std::uint32_t age, std::uint32_t species) {
    if (const auto list = petIdleList(age, species)) {
        const auto entry = assets.objectString(list->first, list->second, content::kStandingIdleEntry);
        const std::string name = entry ? content::animationName(*entry) : std::string();
        return !name.empty() && assets.byName(anim::kType, name + "_anim") ? name : std::string();
    }
    const std::uint8_t ageList = content::ageAnimationList(content::animation_list::kAdult, content::ageValue(age));
    for (const std::uint8_t list : {ageList, content::animation_list::kAdult}) {
        const auto entry = assets.objectString(content::kIdleSystemGroup, list, content::kStandingIdleEntry);
        const std::string name = entry ? content::animationName(*entry) : std::string();
        if (!name.empty() && assets.byName(anim::kType, name + "_anim")) {
            return name;
        }
    }
    return {};
}

std::string standingPose(Assets& assets, std::uint32_t age, std::uint32_t species) {
    if (const std::string prefix = petPrefix(age, species); !prefix.empty()) {
        // An elder pet's own pose isn't shipped, so the game gives it an adult's.
        const std::string name = prefix + "pose-neutral-stand";
        return assets.byName(anim::kType, name + "_anim") ? name : std::string();
    }
    const char* own = age == kToddlerAge     ? "p-sitPose-slotRigged"
                      : age == kChildAge     ? "c-pose-neutral-stand"
                      : age == kTeenAge      ? "t-pose-neutral-stand"
                      : age == kElderAge     ? "e-pose-neutral-stand"
                      : age == kBabyAge      ? ""
                                             : "a-pose-neutral-stand";
    for (const std::string& name : {std::string(own), std::string("a-pose-neutral-stand")}) {
        if (age != kBabyAge && !name.empty() && assets.byName(anim::kType, name + "_anim")) {
            return name;
        }
    }
    return {};
}

std::optional<anim::Animation> loadAnimation(Assets& assets, const std::string& name) {
    const auto data = assets.byName(anim::kType, name + "_anim");
    if (!data) {
        return std::nullopt;
    }
    try {
        return anim::parse(*data);
    } catch (const std::exception& ex) {
        assets.warnings.push_back("animation " + name + ": " + ex.what());
        return std::nullopt;
    }
}

Pose posedSkeleton(Assets& assets, const std::string& skeleton, const anim::Animation* animation, float ms) {
    Pose pose;
    const Rig rig = loadRig(assets, skeleton);
    // Not owned: the animation outlives the binding.
    const RigAnimation bound = bindAnimation(rig, std::shared_ptr<const anim::Animation>(std::shared_ptr<void>(), animation));
    std::vector<Transform> world;
    poseRig(rig, animation ? &bound : nullptr, ms, world);
    for (std::size_t i = 0; i < rig.nodes.size(); ++i) {
        if (!rig.nodes[i].name.empty()) {
            pose.try_emplace(rig.nodes[i].name, world[i]);
        }
    }
    return pose;
}

} // namespace ts2::scene
