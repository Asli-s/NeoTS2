#include "scene/outfit_catalog.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "scene/age_data.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <initializer_list>
#include <iterator>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kPartProperties = 0xEBCF3E27;
constexpr std::uint32_t kSkinTone = 0x4C158081, kHairTone = 0x8C1580B5;
constexpr std::uint32_t kMeshOverlay = 0x0C1FE246, kTextureOverlay = 0x2C1FD8A1, kFaceTemplate = 0x8C93E35C, kFaceSlider = 0x0C93E3DE;
constexpr int kPartBits = 14;  // the catalog lists parts 0x1 to 0x2000

bool keyOrder(const CatalogPart& a, const CatalogPart& b) {
    return std::tie(a.key.type, a.key.group, a.key.instanceHigh, a.key.instance) <
           std::tie(b.key.type, b.key.group, b.key.instanceHigh, b.key.instance);
}

bool noTone(const std::string& tone) {
    return std::all_of(tone.begin(), tone.end(), [](char c) { return c == '0'; });
}

bool toneFits(const std::string& partTone, const std::optional<std::string>& asked) {
    return !asked || noTone(partTone) || partTone == *asked;
}

bool matches(const CatalogPart& p, const PartQuery& q, const std::optional<std::string>& skin, const std::optional<std::string>& hair) {
    return (q.age & p.age) && (q.gender & p.gender) && toneFits(p.skinTone, skin) && toneFits(p.hairTone, hair) &&
           (q.species == 0 || (q.species & p.species)) && (q.category == 0 || p.category == 0 || (p.category & q.category));
}

} // namespace

std::uint32_t partAges(const std::map<std::string, std::string>& p) {
    constexpr std::uint32_t kTeenAndAdult = 0x0C, kYoungAdult = 0x40;
    const std::uint32_t ages = propset::number(p, "age");
    // A part with no version is version 1.
    if (p.contains("version") && (propset::number(p, "version") & 0xFFFF) != 1) {
        return ages & 0x7F;
    }
    const std::uint32_t first = ages & 0x3F;
    return (first & kTeenAndAdult) == kTeenAndAdult ? first | kYoungAdult : first;
}

std::uint32_t partCategories(const std::map<std::string, std::string>& p) {
    constexpr std::uint32_t kEveryday = 0x01, kOuterwear = 0x1000, kHairPart = 1, kFacePart = 2;
    std::uint32_t categories = propset::number(p, "category") & 0xFFFF;
    // A part with no version is version 1.
    const std::uint32_t version = p.contains("version") ? propset::number(p, "version") & 0xFFFF : 1;
    const std::uint32_t parts = propset::number(p, p.contains("parts") ? "parts" : "outfit");
    const std::uint32_t gender = propset::number(p, "gender") & 0xFF;
    if (!(categories & kEveryday)) {
        return categories;
    }
    const bool oneGender = gender != 0 && (gender & (gender - 1)) == 0;
    if ((version < 5 && parts == kHairPart) || (version < 6 && parts == kFacePart && oneGender)) {
        categories |= kOuterwear;
    }
    return categories;
}

namespace {

// The game's bare lower halves of adult men by skin tone (light to dark), each normal, fit and heavy.
constexpr std::uint32_t kBarePartGroup = 0x2C17B74A;
constexpr std::array<std::array<std::uint32_t, 3>, 4> kBareBottoms = {{{0x0C1EFA40, 0x2C1EFA38, 0xEC1EFA3C},
                                                                       {0x6C1EFA41, 0xAC1EFA39, 0x6C1EFA3D},
                                                                       {0xAC1EFA42, 0xCC1EFA3A, 0xCC1EFA3E},
                                                                       {0x8C1EFA43, 0x4C1EFA3B, 0xEC1EFA3F}}};

const std::array<std::uint32_t, 3>* bareBottoms(const scenegraph::Link& part) {
    if (part.group != kBarePartGroup || part.instanceHigh != 0) {
        return nullptr;
    }
    const auto tone = std::find_if(kBareBottoms.begin(), kBareBottoms.end(),
                                   [&](const auto& t) { return std::find(t.begin(), t.end(), part.instance) != t.end(); });
    return tone != kBareBottoms.end() ? &*tone : nullptr;
}

} // namespace

scenegraph::Link matchingBareBottom(const scenegraph::Link& bottom, std::uint32_t fitness) {
    scenegraph::Link out = bottom;
    if (const auto* tone = bareBottoms(bottom); tone != nullptr && fitness < tone->size()) {
        out.instance = (*tone)[fitness];
    }
    return out;
}

// The game keeps gender and species in a byte each. A part of species 0 is human.
CatalogPart catalogPart(const scenegraph::Link& key, const std::map<std::string, std::string>& p) {
    CatalogPart part;
    part.key = key;
    part.age = partAges(p);
    part.gender = propset::number(p, "gender") & 0xFF;
    part.species = propset::number(p, "species") & 0xFF;
    if (part.species == 0) {
        part.species = 1;
    }
    part.parts = propset::number(p, p.contains("parts") ? "parts" : "outfit");
    part.flags = propset::number(p, "flags");
    part.category = partCategories(p);
    // A mesh overlay older than version 6 worn every day is worn with outerwear too, whatever its parts.
    constexpr std::uint32_t kMeshOverlayType = 0x0C1FE246, kEveryday = 0x01, kOuterwear = 0x1000;
    if (key.type == kMeshOverlayType && (part.category & kEveryday) &&
        (p.contains("version") ? propset::number(p, "version") & 0xFFFF : 1) < 6) {
        part.category |= kOuterwear;
    }
    part.fitness = propset::number(p, "fitness");
    if (const auto* tone = bareBottoms(key); tone != nullptr && key.instance == tone->back()) {
        part.fitness = 2;  // see matchingBareBottom
    }
    part.subtype = propset::number(p, "subtype");
    part.layer = propset::number(p, "layer");
    part.bin = propset::number(p, "bin");
    part.priority = propset::number(p, "priority");
    if (p.contains("product")) {
        part.product = propset::number(p, "product");
    }
    const auto text = [&](const char* name) {
        const auto it = p.find(name);
        return catalogGuid(it != p.end() ? it->second : std::string());
    };
    part.skinTone = text("skintone");
    part.hairTone = text("hairtone");
    part.family = text("family");
    if (key.type == kHairTone && p.contains("proxy")) {
        part.proxy = text("proxy");
    }
    part.creator = text("creator");
    if (const auto name = p.find("name"); name != p.end()) {
        part.name = name->second;
    }
    return part;
}

bool madeByPlayer(std::string_view creator) {
    return creator.find_first_not_of("0-") != std::string_view::npos;
}

std::uint32_t markedProduct(const CatalogPart& part) {
    return madeByPlayer(part.creator) ? 0 : part.product;
}

std::string catalogGuid(const std::string& text) {
    std::string out;
    for (const char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c))) {
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    return out.empty() ? std::string(32, '0') : out;
}

bool tonesGoTogether(const std::string& own, const std::string& asked) {
    return noTone(own) || noTone(asked) || own == asked;
}

namespace {

std::vector<std::pair<std::filesystem::path, std::uint32_t>> skinCatalog(const std::vector<content::Product>& products) {
    std::vector<std::pair<std::filesystem::path, std::uint32_t>> packages;
    for (const auto& product : content::inGameOrder(products)) {
        for (auto& path : content::catalogPackages(product, "Skins")) {
            packages.emplace_back(std::move(path), static_cast<std::uint32_t>(content::gameNumber(product) + 1));
        }
    }
    return packages;
}

} // namespace

std::vector<std::filesystem::path> skinCatalogPackages(const std::vector<content::Product>& products) {
    std::vector<std::filesystem::path> packages;
    for (auto& [path, product] : skinCatalog(products)) {
        packages.push_back(std::move(path));
    }
    return packages;
}

std::vector<std::uint32_t> skinCatalogProducts(const std::vector<content::Product>& products) {
    std::vector<std::uint32_t> numbers;
    for (const auto& [path, product] : skinCatalog(products)) {
        numbers.push_back(product);
    }
    return numbers;
}

std::uint32_t partProduct(const std::vector<PartCopy>& copies) {
    const PartCopy* newest = nullptr;
    std::uint32_t oldest = 0xFFFF;
    for (const auto& copy : copies) {
        if (copy.field && (newest == nullptr || copy.packageProduct >= newest->packageProduct)) {
            newest = &copy;
        }
        oldest = std::min(oldest, copy.packageProduct);
    }
    return newest != nullptr ? *newest->field : oldest;
}

namespace {

// Each part's or face overlay's product from all its copies in the game's packages. A part only in
// Downloads keeps its own field, or 0xFFFF.
void fillProducts(std::initializer_list<std::vector<CatalogPart>*> lists, const std::vector<std::filesystem::path>& packages,
                  const std::vector<std::uint32_t>& packageProducts, const std::atomic<bool>* stop) {
    std::unordered_map<dbpf::ResourceKey, std::vector<PartCopy>, dbpf::ResourceKeyHash> copies;
    for (std::size_t i = 0; i < packages.size(); ++i) {
        if (stop != nullptr && *stop) {
            return;
        }
        content::ResourceIndex one;
        try {
            one.addPackage(packages[i], content::addedPackageGroup(packages[i]));
        } catch (const std::exception&) {
            continue;
        }
        for (const auto& r : one.resources()) {
            if (r.entry.key.type != kPartProperties && r.entry.key.type != kMeshOverlay && r.entry.key.type != kTextureOverlay) {
                continue;
            }
            try {
                const auto p = propset::parse(one.read(r));
                auto& list = copies[r.entry.key];
                list.push_back({packageProducts[i], p.contains("product") ? std::optional(propset::number(p, "product")) : std::nullopt});
            } catch (const std::exception&) {
            }
        }
    }
    for (auto* parts : lists) {
        for (auto& part : *parts) {
            const auto it = copies.find({part.key.type, part.key.group, part.key.instance, part.key.instanceHigh});
            if (it != copies.end()) {
                part.product = partProduct(it->second);
            }
        }
    }
}

// A value that isn't a finite number is taken as the field's default.
float decimal(const std::map<std::string, std::string>& p, const char* name, float fallback) {
    const auto it = p.find(name);
    if (it == p.end()) {
        return fallback;
    }
    const float value = std::strtof(it->second.c_str(), nullptr);
    return std::isfinite(value) ? value : fallback;
}

FaceSlider faceSlider(const scenegraph::Link& key, const std::map<std::string, std::string>& p) {
    FaceSlider s;
    s.key = key;
    if (const auto name = p.find("name"); name != p.end()) {
        s.name = name->second;
    }
    const auto family = p.find("family");
    s.family = catalogGuid(family != p.end() ? family->second : std::string());
    s.age = partAges(p);
    s.gender = propset::number(p, "gender");
    s.species = p.contains("species") ? propset::number(p, "species") : 1;
    s.part = propset::number(p, "groupindex");
    s.negativeLimit = decimal(p, "negativelimit", s.negativeLimit);
    s.positiveLimit = decimal(p, "positivelimit", s.positiveLimit);
    s.negativeScale = decimal(p, "negativescale", s.negativeScale);
    s.positiveScale = decimal(p, "positivescale", s.positiveScale);
    s.images = {propset::number(p, "image0id"), propset::number(p, "image1id")};
    s.validRange = p.contains("validrange") ? static_cast<int>(propset::number(p, "validrange")) : 3;
    s.parts = propset::number(p, "parts");
    s.compareAge = propset::number(p, "compareage");
    s.compareGender = propset::number(p, "comparegender");
    return s;
}

} // namespace

OutfitCatalog readOutfitCatalog(const std::vector<std::filesystem::path>& packages, const std::vector<std::uint32_t>& packageProducts,
                                const std::atomic<bool>* stop) {
    content::ResourceIndex index;
    for (const auto& path : packages) {
        try {
            index.addPackage(path, content::addedPackageGroup(path));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("skin catalog: a package that can't be read is left out: ") + ex.what());
        }
    }
    const std::size_t installed = index.packageCount();
    content::addDownloads(index);
    OutfitCatalog catalog;
    const auto listOf = [&](std::uint32_t type) -> std::vector<CatalogPart>* {
        switch (type) {
        case kPartProperties: return &catalog.parts;
        case kSkinTone: return &catalog.skinTones;
        case kHairTone: return &catalog.hairTones;
        case kMeshOverlay: case kTextureOverlay: return &catalog.faceOverlays;
        case kFaceTemplate: return &catalog.faceTemplates;
        default: return nullptr;
        }
    };
    std::unordered_map<std::size_t, std::uint32_t> downloadOf;
    for (const auto& r : index.resources()) {
        if (stop != nullptr && *stop) {
            break;
        }
        if (r.entry.key.type == kFaceSlider) {
            try {
                catalog.faceSliders.push_back(faceSlider({r.entry.key.type, r.entry.key.group, r.entry.key.instance, r.entry.key.instanceHigh},
                                                         propset::parse(index.read(r))));
            } catch (const std::exception& ex) {
                diag::warnOnce(std::string("skin catalog: a face slider that can't be read is left out: ") + ex.what());
            }
            continue;
        }
        auto* list = listOf(r.entry.key.type);
        if (list == nullptr) {
            continue;
        }
        try {
            const scenegraph::Link key{r.entry.key.type, r.entry.key.group, r.entry.key.instance, r.entry.key.instanceHigh};
            list->push_back(catalogPart(key, propset::parse(index.read(r))));
            list->back().downloaded = r.package >= installed;
            if (list->back().downloaded && index.customPackage(r.entry.key)) {
                const auto [at, isNew] = downloadOf.try_emplace(r.package, static_cast<std::uint32_t>(catalog.downloads.size() + 1));
                if (isNew) {
                    catalog.downloads.push_back(index.packagePath(r.package));
                }
                list->back().download = at->second;
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("skin catalog: a part that can't be read is left out: ") + ex.what());
        }
    }
    if (packageProducts.size() == packages.size()) {
        fillProducts({&catalog.parts, &catalog.faceOverlays}, packages, packageProducts, stop);
    }
    // Sorted by type first, the mesh overlays come before the texture overlays, as the game lists them.
    for (auto* list : {&catalog.parts, &catalog.skinTones, &catalog.hairTones, &catalog.faceOverlays, &catalog.faceTemplates}) {
        std::sort(list->begin(), list->end(), keyOrder);
    }
    std::sort(catalog.faceSliders.begin(), catalog.faceSliders.end(), [](const FaceSlider& a, const FaceSlider& b) {
        return std::tie(a.key.type, a.key.group, a.key.instanceHigh, a.key.instance) <
               std::tie(b.key.type, b.key.group, b.key.instanceHigh, b.key.instance);
    });
    return catalog;
}

void addPart(OutfitCatalog& catalog, CatalogPart part) {
    const auto at = std::lower_bound(catalog.parts.begin(), catalog.parts.end(), part, keyOrder);
    if (at != catalog.parts.end() && !keyOrder(part, *at)) {
        *at = std::move(part);
    } else {
        catalog.parts.insert(at, std::move(part));
    }
}

std::vector<CatalogPart> dropDownload(OutfitCatalog& catalog, const std::filesystem::path& package) {
    std::vector<CatalogPart> dropped;
    const auto at = std::find(catalog.downloads.begin(), catalog.downloads.end(), package);
    if (at == catalog.downloads.end()) {
        return dropped;
    }
    const auto download = static_cast<std::uint32_t>(at - catalog.downloads.begin() + 1);
    for (auto* list : {&catalog.parts, &catalog.skinTones, &catalog.hairTones, &catalog.faceOverlays, &catalog.faceTemplates}) {
        const auto gone = std::stable_partition(list->begin(), list->end(), [&](const CatalogPart& p) { return p.download != download; });
        dropped.insert(dropped.end(), std::make_move_iterator(gone), std::make_move_iterator(list->end()));
        list->erase(gone, list->end());
    }
    return dropped;
}

const CatalogPart* findPart(const OutfitCatalog& catalog, const scenegraph::Link& key) {
    CatalogPart probe;
    probe.key = key;
    const auto& list = key.type == kMeshOverlay || key.type == kTextureOverlay ? catalog.faceOverlays : catalog.parts;
    const auto it = std::lower_bound(list.begin(), list.end(), probe, keyOrder);
    return it != list.end() && !keyOrder(probe, *it) ? &*it : nullptr;
}

namespace {

// The filter with its GUIDs as the catalog keeps them.
PartFilter normalized(PartFilter f) {
    for (auto* guid : {&f.family, &f.skinTone, &f.hairTone}) {
        if (*guid) {
            *guid = catalogGuid(**guid);
        }
    }
    return f;
}

bool fitsNormalized(const CatalogPart& p, const PartFilter& f) {
    const auto shares = [](const std::optional<std::uint32_t>& asked, std::uint32_t value) { return !asked || (*asked & value); };
    const auto tone = [](const std::optional<std::string>& asked, const std::string& own) {
        return !asked || noTone(own) || noTone(*asked) || own == *asked;
    };
    return shares(f.species, p.species) && shares(f.age, p.age) && shares(f.gender, p.gender) &&
           (!f.category || *f.category == 0 || p.category == 0 || (p.category & *f.category)) &&
           (!f.requiredFlags || (p.flags & *f.requiredFlags) == *f.requiredFlags) &&
           (!f.excludedFlags || (p.flags & *f.excludedFlags) == 0) && (!f.family || p.family == *f.family) &&
           tone(f.skinTone, p.skinTone) && tone(f.hairTone, p.hairTone);
}

} // namespace

bool fitsFilter(const CatalogPart& p, const PartFilter& f) {
    return fitsNormalized(p, normalized(f));
}

std::vector<const CatalogPart*> filterParts(const OutfitCatalog& catalog, const PartFilter& filter, std::size_t most) {
    const PartFilter f = normalized(filter);
    const auto fits = [&](const CatalogPart& p) { return fitsNormalized(p, f); };
    std::vector<const CatalogPart*> out;
    for (int i = 0; i < kPartBits && out.size() < most; ++i) {
        const std::uint32_t bit = 1u << i;
        if (!(f.parts & bit)) {
            continue;
        }
        for (const auto& p : catalog.parts) {
            if (out.size() >= most) {
                break;
            }
            if ((p.parts & bit) && fits(p)) {
                out.push_back(&p);
            }
        }
    }
    return out;
}

std::string dashedGuid(const std::string& guid) {
    const std::string g = catalogGuid(guid);
    return g.size() != 32 ? g : g.substr(0, 8) + "-" + g.substr(8, 4) + "-" + g.substr(12, 4) + "-" + g.substr(16, 4) + "-" + g.substr(20);
}

std::string hairToneProxy(const std::vector<CatalogPart>& hairTones, const std::string& tone) {
    const std::string own = catalogGuid(tone);
    const auto record = std::find_if(hairTones.begin(), hairTones.end(), [&](const CatalogPart& t) { return t.family == own; });
    return record != hairTones.end() && !record->proxy.empty() ? dashedGuid(record->proxy) : tone;
}

std::string adultHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, std::uint32_t gender, OutfitRandom& random) {
    constexpr std::uint32_t kAdult = 8, kHidden = 1;
    const std::string own = catalogGuid(tone);
    std::vector<const CatalogPart*> shown;
    bool anyHidden = false;
    for (const CatalogPart& t : hairTones) {
        if (!(t.age & kAdult) || !(t.gender & gender)) {
            continue;
        }
        if (t.flags & kHidden) {
            anyHidden = true;
        } else if (t.family == own) {
            return tone;
        } else {
            shown.push_back(&t);
        }
    }
    if (own != catalogGuid("00000005-0000-0000-0000-000000000000")) {
        return hairToneProxy(hairTones, tone);
    }
    if (shown.empty()) {
        return anyHidden ? hairToneProxy(hairTones, tone) : "00000001-0000-0000-0000-000000000000";
    }
    const CatalogPart& picked = *shown[random.below(static_cast<std::uint32_t>(shown.size()))];
    return picked.proxy.empty() ? dashedGuid(picked.family) : dashedGuid(picked.proxy);
}

std::string facialHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, std::uint32_t age) {
    constexpr std::uint32_t kElder = 0x10;
    return age == kElder ? "00000005-0000-0000-0000-000000000000" : hairToneProxy(hairTones, tone);
}

std::string savedFaceHairTone(const std::vector<CatalogPart>& hairTones, const std::string& tone, const std::string& own, std::uint32_t age,
                              std::uint32_t gender) {
    constexpr std::uint32_t kElder = 0x10, kHuman = 1, kHidden = 1;
    if (age == kElder) {
        return "00000005-0000-0000-0000-000000000000";
    }
    const CatalogPart* first = nullptr;
    bool ownListed = false;
    const std::string wantedFamily = catalogGuid(tone), ownFamily = catalogGuid(own);
    for (const CatalogPart& t : hairTones) {
        if (!(t.age & age) || !(t.gender & gender) || (t.species != 0 && !(t.species & kHuman)) || t.flags == kHidden) {
            continue;
        }
        if (t.family == wantedFamily) {
            return tone;
        }
        ownListed = ownListed || t.family == ownFamily;
        first = first != nullptr ? first : &t;
    }
    return ownListed || first == nullptr ? own : dashedGuid(first->family);
}

bool isDyedHair(const std::string& hairTone) {
    return catalogGuid(hairTone) == "00000006000000000000000000000000";
}

bool isCustomHair(const std::vector<CatalogPart>& hairTones, const std::string& hairTone, std::uint32_t age) {
    const std::string own = catalogGuid(hairTone);
    return !noTone(own) && (isDyedHair(own) || catalogGuid(facialHairTone(hairTones, own, age)) != own);
}

std::string firstEyebrows(const OutfitCatalog& catalog, std::uint32_t age, std::uint32_t gender, const std::string& tone) {
    constexpr std::uint32_t kEyebrows = 1, kHuman = 1, kHidden = 1;
    const std::string anyTone = catalogGuid(""), wanted = catalogGuid(tone);
    for (const CatalogPart& p : catalog.faceOverlays) {
        if (p.subtype == kEyebrows && !(p.flags & kHidden) && (p.species & kHuman) && (p.age & age) && (p.gender & gender) &&
            (p.hairTone == anyTone || p.hairTone == wanted)) {
            return p.family;
        }
    }
    return {};
}

bool hasSkinTone(const OutfitCatalog& catalog, const std::string& tone, std::uint32_t species, std::uint32_t age, std::uint32_t gender) {
    const std::string family = catalogGuid(tone);
    return std::any_of(catalog.skinTones.begin(), catalog.skinTones.end(), [&](const CatalogPart& t) {
        return (species & t.species) && (age & t.age) && (gender & t.gender) && t.family == family;
    });
}

std::vector<const CatalogPart*> findParts(const OutfitCatalog& catalog, const PartQuery& query) {
    const auto skin = query.skinTone ? std::optional(catalogGuid(*query.skinTone)) : std::nullopt;
    const auto hair = query.hairTone ? std::optional(catalogGuid(*query.hairTone)) : std::nullopt;
    std::vector<const CatalogPart*> out;
    for (int i = 0; i < kPartBits; ++i) {
        const std::uint32_t bit = 1u << i;
        if (!(query.part & bit)) {
            continue;
        }
        for (const auto& p : catalog.parts) {
            if ((p.parts & bit) && matches(p, query, skin, hair)) {
                out.push_back(&p);
            }
        }
    }
    return out;
}

} // namespace ts2::scene
