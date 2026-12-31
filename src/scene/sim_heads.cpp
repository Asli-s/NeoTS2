#include "scene/sim_heads.hpp"

#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/dbpf.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/scenegraph.hpp"
#include "scene/age_data.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <map>
#include <set>
#include <span>
#include <stdexcept>
#include <tuple>
#include <unordered_map>

namespace ts2::scene {

namespace sg = scenegraph;

namespace {

constexpr std::uint32_t kAgeData = 0xAC598EAC, kPartProperties = 0xEBCF3E27, kShape = 0xFC6EB1F7, kMaterial = 0x49596978;
constexpr std::uint32_t kLocalGroup = 0xFFFFFFFF;
constexpr std::uint32_t kEveryday = 1, kHairPart = 1, kFacePart = 2;
// The most overlays a face material is read for, against a broken count.
constexpr std::uint32_t kMaxOverlays = 64;

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Tones are written with and without dashes.
std::string guidText(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (c != '-') {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

class TemplateFiles {
public:
    TemplateFiles(const std::filesystem::path& package, std::uint32_t group) : group_(group) { index_.addPackage(package); }

    std::optional<std::vector<std::uint8_t>> read(sg::Link key) {
        if (key.group == kLocalGroup) {
            key.group = group_;
        }
        const auto* r = index_.find({key.type, key.group, key.instance, key.instanceHigh});
        if (r == nullptr && key.instanceHigh == 0) {
            for (const auto& candidate : index_.resources()) {
                const auto& k = candidate.entry.key;
                if (k.type == key.type && k.group == key.group && k.instance == key.instance) {
                    r = &candidate;
                    break;
                }
            }
        }
        return r != nullptr ? std::optional(index_.read(*r)) : std::nullopt;
    }

    // A scenegraph resource by name. A name may start with its group ("#0x7f93b1db!face_txmt").
    std::optional<std::vector<std::uint8_t>> byName(std::uint32_t type, std::string name) {
        std::uint32_t group = group_;
        const auto bang = name.find('!');
        if (bang != std::string::npos) {
            const auto at = name.find("0x");
            std::uint32_t named = 0;
            if (at != std::string::npos && at < bang &&
                std::from_chars(name.data() + at + 2, name.data() + bang, named, 16).ec == std::errc{}) {
                group = named;
            }
            name = name.substr(bang + 1);
        }
        const auto key = hash::scenegraphKey(name);
        return read({type, group, key.instance, key.instanceHigh});
    }

private:
    content::ResourceIndex index_;
    std::uint32_t group_;
};

// The overlay families (GUIDs, lower case) of a face part's face material.
std::vector<std::string> faceOverlays(TemplateFiles& files, const sg::Link& facePart) {
    std::vector<std::string> families;
    const auto bytes = files.read(facePart);
    const auto refs = files.read({reflist::kType, facePart.group, facePart.instance, facePart.instanceHigh});
    if (!bytes || !refs) {
        return families;
    }
    const auto p = propset::parse(*bytes);
    const auto links = reflist::parse(*refs);
    const std::uint32_t resource = propset::number(p, "resourcekeyidx");
    const auto cres = resource < links.size() ? files.read(links[resource]) : std::nullopt;
    if (!cres) {
        return families;
    }
    std::string material;
    for (const auto& link : sg::parseResourceNode(*cres).container.links) {
        const auto shape = link.type == kShape ? files.read(link) : std::nullopt;
        if (!shape) {
            continue;
        }
        for (const auto& part : sg::parseShape(*shape).parts) {
            if (material.empty() && part.group == "face") {
                material = part.material;
            }
        }
    }
    if (material.empty()) {
        return families;
    }
    auto txmt = files.byName(kMaterial, material + "_txmt");
    if (!txmt) {
        txmt = files.byName(kMaterial, material);
    }
    if (!txmt) {
        return families;
    }
    const auto m = sg::parseMaterial(*txmt);
    const std::uint32_t count = std::min(propset::number(m.properties, "cafNumOverlays"), kMaxOverlays);
    for (std::uint32_t i = 0; i < count; ++i) {
        if (const auto it = m.properties.find("cafOverlay" + std::to_string(i)); it != m.properties.end()) {
            families.push_back(lowered(it->second.substr(0, it->second.find(','))));
        }
    }
    return families;
}

} // namespace

namespace {

bool fits(const SimTemplate& sim, std::uint32_t age, std::uint32_t gender, const std::string* skinTone) {
    const std::uint32_t species = sim.species == 0 ? 1 : sim.species;
    if (!(sim.age & age) || !(sim.gender & gender) || !(species & 1) || (sim.product == 0 && !content::customContentAllowed())) {
        return false;
    }
    const std::string own = guidText(sim.skinTone);
    return skinTone == nullptr || own == guidText(*skinTone) || own.find_first_not_of('0') == std::string::npos;
}

dbpf::ResourceKey resourceKey(const sg::Link& key) {
    return {key.type, key.group, key.instance, key.instanceHigh};
}

struct FoundTemplate {
    CatalogPlace place;
    const SimTemplate* sim;
};

std::vector<SimTemplate> inOrder(std::vector<FoundTemplate> found) {
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return comesBefore(a.place, b.place); });
    std::vector<SimTemplate> out;
    out.reserve(found.size());
    for (const auto& f : found) {
        out.push_back(*f.sim);
    }
    return out;
}

// With `collection`, only the templates of the first collection of that name.
std::vector<SimTemplate> binTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender, const std::string* skinTone,
                                      const std::string* collection = nullptr) {
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const SimTemplate*> templates;
    for (const auto& t : bins.templates) {
        templates.emplace(std::tuple(t.ageData.group, t.ageData.instance, t.ageData.instanceHigh), &t);
    }
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> rank;
    const auto ranked = rankedCollections(bins);
    // A collection with flag 0x1 or 0x2 is passed over unless it is the first of its kind. This hides
    // the shipped "plastic surgery" faces.
    const auto primary = std::find_if(ranked.begin(), ranked.end(), [](const CatalogCollection& c) { return c.kind == kGameSimKind; });
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        const bool passedOver = ranked.begin() + static_cast<std::ptrdiff_t>(i) != primary && (ranked[i].flags & 3) != 0;
        if (collection != nullptr) {
            if (rank.empty() && ranked[i].name == *collection) {
                rank.emplace(std::pair(ranked[i].key.group, ranked[i].key.instance), i);
            }
        } else if (ranked[i].kind == kGameSimKind && !passedOver) {
            rank.emplace(std::pair(ranked[i].key.group, ranked[i].key.instance), i);
        }
    }
    std::vector<FoundTemplate> found;
    std::set<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> seen;
    for (const auto& package : bins.packages) {
        for (const auto& e : package) {
            const auto filed = rank.find({e.bin.group, e.bin.instance});
            if (e.object.type != kAgeData || filed == rank.end()) {
                continue;
            }
            const auto key = std::tuple(e.object.group, e.object.instance, e.object.instanceHigh);
            const auto t = templates.find(key);
            if (t == templates.end() || !seen.insert(key).second) {
                continue;
            }
            const SimTemplate& sim = *t->second;
            if (fits(sim, age, gender, skinTone)) {
                found.push_back({{sim.product, filed->second, e.sortIndex}, &sim});
            }
        }
    }
    return inOrder(std::move(found));
}

} // namespace

std::vector<SimTemplate> headBinTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender, const std::string& skinTone) {
    return binTemplates(bins, age, gender, &skinTone);
}

std::vector<SimTemplate> simBinTemplates(const CatalogBins& bins, std::uint32_t age, std::uint32_t gender) {
    return binTemplates(bins, age, gender, nullptr);
}

std::vector<SimTemplate> collectionTemplates(const CatalogBins& bins, const std::string& collection, std::uint32_t age, std::uint32_t gender) {
    return binTemplates(bins, age, gender, nullptr, &collection);
}

std::vector<SimTemplate> collectionTemplates(const CatalogBins& bins, const BuyCollection& collection, std::uint32_t age, std::uint32_t gender,
                                             const std::string* skinTone) {
    std::unordered_map<dbpf::ResourceKey, const SimTemplate*, dbpf::ResourceKeyHash> templates;
    for (const auto& t : bins.templates) {
        templates.try_emplace(resourceKey(t.ageData), &t);
    }
    std::vector<FoundTemplate> found;
    for (const auto& item : collection.items) {
        const auto t = item.kind == CollectionItem::Kind::Resource ? templates.find(resourceKey(item.resource)) : templates.end();
        if (t != templates.end() && fits(*t->second, age, gender, skinTone)) {
            found.push_back({{t->second->product, 0, item.sortIndex}, t->second});
        }
    }
    return inOrder(std::move(found));
}

std::vector<const CatalogPart*> collectionClothes(const OutfitCatalog& catalog, const BuyCollection& collection) {
    std::vector<std::pair<CatalogPlace, const CatalogPart*>> found;
    for (const auto& item : collection.items) {
        const auto* part = item.kind == CollectionItem::Kind::Resource ? findPart(catalog, item.resource) : nullptr;
        if (part != nullptr) {
            found.emplace_back(CatalogPlace{markedProduct(*part), 0, item.sortIndex}, part);
        }
    }
    std::ranges::stable_sort(found, [](const auto& a, const auto& b) { return comesBefore(a.first, b.first); });
    std::vector<const CatalogPart*> parts;
    for (const auto& [place, part] : found) {
        parts.push_back(part);
    }
    return parts;
}

namespace {

// A made Sim's file stores its template's shape with texture coordinates, which version 2 lacks.
faceshape::FaceShape parseTemplateShape(std::span<const std::uint8_t> bytes) {
    faceshape::FaceShape shape = faceshape::parse(bytes);
    if (!shape.hasCoordinates()) {
        throw std::runtime_error("a template with a version 2 face shape");
    }
    return shape;
}

} // namespace

std::shared_ptr<const faceshape::FaceShape> templateFaceShape(const SimTemplate& sim) {
    try {
        TemplateFiles files(sim.package, sim.ageData.group);
        for (const std::uint32_t instance : {2u, 1u}) {
            if (const auto shape = files.read({faceshape::kType, sim.ageData.group, instance, 0})) {
                return std::make_shared<const faceshape::FaceShape>(parseTemplateShape(*shape));
            }
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("a Sim template's face shape can't be read: ") + ex.what());
    }
    return nullptr;
}

std::optional<bool> givenBuild(std::uint32_t validParts, std::uint32_t fitness) {
    constexpr std::uint32_t kFitnessPart = 0x40, kFat = 2;
    return (validParts & kFitnessPart) != 0 ? std::optional(fitness == kFat) : std::nullopt;
}

std::optional<SimHead> readSimHead(const SimTemplate& sim) {
    try {
        TemplateFiles files(sim.package, sim.ageData.group);
        const auto aged = files.read(sim.ageData);
        const auto refs = files.read({reflist::kType, sim.ageData.group, sim.ageData.instance, sim.ageData.instanceHigh});
        const auto shape = files.read({faceshape::kType, sim.ageData.group, sim.ageData.instance, sim.ageData.instanceHigh});
        if (!aged || !refs || !shape) {
            diag::warnOnce("head bin: a Sim template's age data or face shape is missing");
            return std::nullopt;
        }
        const AgeData data = readAgeData(propset::parse(*aged), reflist::parse(*refs));
        SimHead head;
        char name[16];
        std::snprintf(name, sizeof name, "%08x", static_cast<unsigned>(sim.ageData.group));
        head.name = name;
        head.faceShape = std::make_shared<const faceshape::FaceShape>(parseTemplateShape(*shape));
        const auto property = [&](const char* key) {
            const auto it = data.properties.find(key);
            return it != data.properties.end() ? it->second : std::string();
        };
        head.eyes = property("eyecolor");
        head.skinTone = property("skincolor");
        head.fat = givenBuild(propset::number(data.properties, "validparts"), propset::number(data.properties, "fitness"));
        // The bare skin outfit is picked anew for the Sim's skin, so it isn't taken.
        constexpr std::uint32_t kClothingParts = 4 | 8 | 16, kSkinOutfit = 0x80;
        for (const auto& [key, list] : data.lists) {
            if ((key & 0xFFFF & kClothingParts) != 0 && (key >> 16) != kSkinOutfit && !list.empty()) {
                head.clothes.emplace(key, list);
            }
        }
        head.hairColour = property("haircolor");
        const auto listOf = [&](std::uint32_t category, std::uint32_t part) -> const std::vector<sg::Link>* {
            const auto it = data.lists.find(category << 16 | part);
            return it != data.lists.end() && !it->second.empty() ? &it->second : nullptr;
        };
        const auto* everyday = listOf(kEveryday, kHairPart);
        for (std::size_t bit = 0; bit < head.hairs.size(); ++bit) {
            const auto* hair = listOf(1u << bit, kHairPart);
            if (hair == nullptr) {
                hair = everyday;
            }
            if (hair != nullptr) {
                head.hairs[bit] = hair->front();
            }
        }
        if (const auto* face = listOf(kEveryday, kFacePart); face != nullptr && face->front().type == kPartProperties) {
            head.overlays = faceOverlays(files, face->front());
        }
        return head;
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("head bin: a Sim template can't be read: ") + ex.what());
        return std::nullopt;
    }
}

} // namespace ts2::scene
