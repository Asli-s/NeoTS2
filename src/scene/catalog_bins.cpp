#include "scene/catalog_bins.hpp"

#include "content/added_packages.hpp"
#include "content/downloads.hpp"
#include "content/household_wardrobes.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"
#include "scene/game_sort.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kCollection = 0x6C4F359D, kBinaryIndex = 0x0C560F39, kPartProperties = 0xEBCF3E27, kNameList = 0x53545223;
constexpr std::uint32_t kAgeData = 0xAC598EAC;
constexpr std::uint32_t kTextureOverlay = 0x2C1FD8A1, kMeshOverlay = 0x0C1FE246;
constexpr std::uint32_t kBuiltInGroup = 0x0FFEFEFE, kBuiltInInstance = 0x0FFE0000;

auto tied(const scenegraph::Link& k) {
    return std::tie(k.type, k.group, k.instance, k.instanceHigh);
}

bool sameKey(const scenegraph::Link& a, const scenegraph::Link& b) {
    return tied(a) == tied(b);
}

struct KeyLess {
    bool operator()(const scenegraph::Link& a, const scenegraph::Link& b) const { return tied(a) < tied(b); }
};

bool noTone(const std::string& tone) {
    return std::all_of(tone.begin(), tone.end(), [](char c) { return c == '0'; });
}

} // namespace

std::int32_t sortIndexOf(const std::map<std::string, std::string>& p) {
    const std::string key = "sortindex";
    const auto it = p.find(key);
    if (it == p.end()) {
        return 0;
    }
    const std::string_view s = it->second;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        return static_cast<std::int32_t>(propset::number(p, key));
    }
    std::int64_t value = 0;
    const auto [end, error] = std::from_chars(s.data(), s.data() + s.size(), value);
    return error == std::errc{} ? static_cast<std::int32_t>(value) : 0;
}

std::optional<std::uint32_t> ageDataProduct(const std::map<std::string, std::string>& ageData) {
    if (const auto creator = ageData.find("creatorid"); creator != ageData.end() && madeByPlayer(creator->second)) {
        return 0;
    }
    return ageData.contains("product") ? std::optional(propset::number(ageData, "product")) : std::nullopt;
}

std::uint32_t markedProduct(const SimTemplate& sim) {
    constexpr std::uint32_t kUnknownProduct = 0xFFFF;
    return sim.downloaded && sim.product == kUnknownProduct ? 0 : sim.product;
}

std::uint32_t collectionKind(std::string_view type) {
    // The game's own list. "lotcollection" sets two bits, as written.
    static constexpr std::pair<std::string_view, std::uint32_t> kKinds[] = {
        {"gamesim", 0x1}, {"gamehead", 0x2}, {"toolsim", 0x4}, {"genetics", 0x8}, {"cosmetics", 0x10},
        {"archetype", 0x20}, {"modifier", 0x40}, {"clothing", kClothingKind}, {"collection", 0x100},
        {"gamenpcsim", 0x200}, {"communitylotcollection", 0x400}, {"lotcollection", 0x500},
        {"toolmodifier", 0x1000}, {"gamepetbreed", 0x2000}, {"gamepetcoat", 0x4000},
        {"gamebodyoptions", 0x8000}, {"breedcollection", 0x10000}, {"specialoutfit", kSpecialOutfitKind},
        {"hiddenpetbreed", 0x40000},
    };
    for (const auto& [name, kind] : kKinds) {
        if (name == type) {
            return kind;
        }
    }
    return 0;
}

bool comesBefore(const CatalogPlace& a, const CatalogPlace& b) {
    constexpr std::uint32_t kLast = 0xFFFF;
    if (a.product != b.product) {
        if (a.product == 0 || b.product == 0) {
            return a.product == 0;
        }
        return b.product == kLast || (a.product != kLast && b.product < a.product);
    }
    if (a.collection != b.collection) {
        return a.collection < b.collection;
    }
    return a.product == 0 ? a.sortIndex > b.sortIndex : a.sortIndex < b.sortIndex;
}

std::vector<std::filesystem::path> catalogBinPackages(const std::vector<content::Product>& products) {
    auto packages = content::catalogPackages(products, "Bins");
    for (const auto& product : content::openingOrder(products)) {
        const auto ofLanguage = content::languagePackages(product, "Bins");
        packages.insert(packages.end(), ofLanguage.begin(), ofLanguage.end());
    }
    return packages;
}

// The icon is named through the reference list (iconidx), or in older binary indexes by fields of
// its own, like the keys. An icon key of type 0 names none.
std::optional<CatalogBinEntry> binaryIndexEntry(const std::map<std::string, std::string>& p, const std::vector<scenegraph::Link>& links,
                                                std::uint32_t packageGroup) {
    const auto keys = content::binaryIndexKeys(p, links, packageGroup);
    if (!keys) {
        return std::nullopt;
    }
    const auto icon = [](const scenegraph::Link& key) { return key.type != 0 ? std::optional(key) : std::nullopt; };
    CatalogBinEntry entry{keys->object, keys->collection, sortIndexOf(p), std::nullopt};
    if (p.contains("stringsetidx") && p.contains("stringindex")) {
        if (const std::uint32_t at = propset::number(p, "stringsetidx"); at < links.size() && links[at].type == kNameList) {
            entry.names = links[at];
            entry.nameAt = propset::number(p, "stringindex");
        }
    }
    if (p.contains("objectidx") && p.contains("binidx")) {
        if (p.contains("iconidx")) {
            if (const std::uint32_t at = propset::number(p, "iconidx"); at < links.size()) {
                entry.icon = icon(links[at]);
            }
        }
        return entry;
    }
    entry.icon = icon(reflist::keyInFields(p, "icon", packageGroup));
    return entry;
}

namespace {

using Places = std::vector<content::ResourceIndex*>;

std::optional<std::vector<std::uint8_t>> readFrom(const Places& places, const dbpf::ResourceKey& key) {
    for (auto* index : places) {
        if (const auto* found = index->find(key)) {
            return index->read(*found);
        }
    }
    return std::nullopt;
}

std::vector<scenegraph::Link> linksOf(const Places& places, const dbpf::ResourceKey& key) {
    const auto list = readFrom(places, {reflist::kType, key.group, key.instance, key.instanceHigh});
    return list ? reflist::parse(*list) : std::vector<scenegraph::Link>{};
}

// A collection names its name list by a place in its reference list. Empty when the list can't be read.
std::string collectionName(const Places& places, const dbpf::ResourceKey& key, const std::map<std::string, std::string>& p) try {
    if (!p.contains("stringsetidx")) {
        return {};
    }
    const auto links = linksOf(places, key);
    const std::uint32_t at = propset::number(p, "stringsetidx");
    if (at >= links.size() || links[at].type != kNameList) {
        return {};
    }
    const auto list = readFrom(places, {links[at].type, links[at].group, links[at].instance, links[at].instanceHigh});
    if (!list) {
        return {};
    }
    const auto table = str::parse(*list);
    const auto texts = table.forLanguage(1);
    return texts.empty() ? std::string() : texts[0]->value;
} catch (const std::exception& ex) {
    diag::warnOnce(std::string("catalog bins: a collection's name can't be read: ") + ex.what());
    return {};
}

void readBins(content::ResourceIndex& index, const Places& places, CatalogBins& bins, bool downloaded, const std::function<bool(const dbpf::ResourceKey&)>& taken,
              const std::atomic<bool>* stop) {
    constexpr std::uint32_t kBaseGame = 1, kUnknownProduct = 0xFFFF;
    auto& entries = bins.packages.emplace_back();
    for (const auto& r : index.resources()) {
        if (stop != nullptr && *stop) {
            break;
        }
        const auto& key = r.entry.key;
        if (key.type != kCollection && key.type != kBinaryIndex && key.type != kAgeData && key.type != kNameList) {
            continue;
        }
        if (!taken(key)) {
            continue;
        }
        try {
            if (key.type == kNameList) {
                // The list's first US English text is its name.
                const auto table = str::parse(index.read(r));
                if (const auto [kept, isNew] = bins.texts.try_emplace({key.group, key.instance}); isNew) {
                    for (const auto* text : table.inLanguage(str::textLanguage())) {
                        kept->second.push_back(text->value);
                    }
                }
                const auto texts = table.forLanguage(1);
                if (!texts.empty() && !bins.nameLists.contains(texts[0]->value)) {
                    bins.nameListGroups[texts[0]->value] = key.group;
                    auto& names = bins.nameLists[texts[0]->value];
                    for (std::size_t i = 1; i < texts.size(); ++i) {
                        names.push_back(texts[i]->value);
                    }
                }
                continue;
            }
            const auto p = propset::parse(index.read(r));
            if (key.type == kAgeData) {
                const auto skin = p.find("skincolor");
                bins.templates.push_back({{key.type, key.group, key.instance, key.instanceHigh},
                                          propset::number(p, "age"),
                                          propset::number(p, "gender"),
                                          propset::number(p, "species"),
                                          skin != p.end() ? skin->second : std::string(),
                                          index.packagePath(r.package), downloaded,
                                          ageDataProduct(p).value_or(downloaded ? kUnknownProduct : kBaseGame)});
                continue;
            }
            if (key.type == kCollection) {
                const auto type = p.find("type");
                bins.collections.push_back({{key.type, key.group, key.instance, key.instanceHigh},
                                            collectionKind(type != p.end() ? type->second : std::string()),
                                            propset::number(p, "flags"),
                                            sortIndexOf(p),
                                            collectionName(places, r.entry.key, p)});
                continue;
            }
            const auto links = linksOf(places, key);
            // The game's own packages are not indexed under the group of their file name.
            const auto& package = index.packagePath(r.package);
            const std::uint32_t packageGroup = downloaded ? content::packageNameGroup(package) : content::addedPackageGroup(package).value_or(0xFFFFFFFF);
            if (auto entry = binaryIndexEntry(p, links, packageGroup)) {
                entries.push_back(std::move(*entry));
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("catalog bins: a resource that can't be read is left out: ") + ex.what());
        }
    }
}

} // namespace

CatalogBins readCatalogBins(const std::vector<std::filesystem::path>& packages, const std::atomic<bool>* stop) {
    CatalogBins bins;
    std::vector<std::filesystem::path> overriding;
    std::copy_if(packages.begin(), packages.end(), std::back_inserter(overriding),
                 [](const auto& path) { return content::isAddedPackage(path) || content::isLanguagePackage(path); });
    const content::LastCopies last(overriding, std::array{kCollection, kBinaryIndex, kAgeData, kNameList});
    content::ResourceIndex ofOverriding, all;
    if (!overriding.empty()) {
        content::addInstallPackages(ofOverriding, overriding);
        content::addInstallPackages(all, packages);
    }
    for (const auto& path : packages) {
        const auto place = static_cast<std::size_t>(std::find(overriding.begin(), overriding.end(), path) - overriding.begin());
        content::ResourceIndex index;
        try {
            index.addPackage(path, content::addedPackageGroup(path));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("catalog bins: a package that can't be read is left out: ") + ex.what());
            continue;
        }
        readBins(index, {&ofOverriding, &index, &all}, bins, false, [&](const dbpf::ResourceKey& key) { return last.isIn(place, path, key); }, stop);
    }
    // Custom content files its parts with binary indexes of its own, kept in its own packages.
    content::ResourceIndex downloads;
    if (content::addDownloads(downloads) > 0) {
        readBins(downloads, {&downloads}, bins, true, [](const dbpf::ResourceKey&) { return true; }, stop);
    }
    return bins;
}

std::vector<CatalogCollection> rankedCollections(const CatalogBins& bins) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, CatalogCollection> gathered;
    for (std::uint32_t kind = 1; kind <= kClothingKind; kind <<= 1) {
        gathered.emplace(std::pair(kBuiltInGroup, kBuiltInInstance | kind),
                         CatalogCollection{{kCollection, kBuiltInGroup, kBuiltInInstance | kind, 0}, kind, 0, 0});
    }
    for (const auto& c : bins.collections) {
        gathered.emplace(std::pair(c.key.group, c.key.instance), c);
    }
    std::vector<CatalogCollection> ranked;
    ranked.reserve(gathered.size());
    for (const auto& [key, c] : gathered) {
        ranked.push_back(c);
    }
    gameSort(ranked, [](const CatalogCollection& a, const CatalogCollection& b) { return a.sortIndex < b.sortIndex; });
    return ranked;
}

std::vector<const CatalogPart*> binnedParts(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind) {
    const auto entries = binnedEntries(bins, catalog, kind);
    std::vector<const CatalogPart*> parts;
    parts.reserve(entries.size());
    for (const auto& e : entries) {
        parts.push_back(e.part);
    }
    return parts;
}

std::string entryName(const CatalogBins& bins, const CatalogBinEntry& entry) {
    const auto texts = bins.texts.find({entry.names.group, entry.names.instance});
    return entry.nameAt != 0 && texts != bins.texts.end() && entry.nameAt <= texts->second.size() ? texts->second[entry.nameAt - 1] : std::string();
}

namespace {

// The parts those of the `ranked` collections list that `included` takes by their place.
std::vector<BinnedPart> listedParts(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind,
                                    const std::vector<CatalogCollection>& ranked, const std::function<bool(std::size_t)>& included) {
    struct Item {
        const CatalogPart* part;
        CatalogPlace place;
        const CatalogBinEntry* entry;
    };
    std::vector<Item> items;
    std::set<scenegraph::Link, KeyLess> seen;
    const auto listed = [&](std::uint32_t type) {
        return kind == kCosmeticsKind ? type == kTextureOverlay || type == kMeshOverlay : type == kPartProperties;
    };
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        const auto& c = ranked[i];
        if (!included(i)) {
            continue;
        }
        for (const auto& entries : bins.packages) {
            for (const auto& e : entries) {
                if (!sameKey(e.bin, c.key) || !listed(e.object.type) || !seen.insert(e.object).second) {
                    continue;
                }
                if (const auto* part = findPart(catalog, e.object)) {
                    items.push_back({part, {markedProduct(*part), i, e.sortIndex}, &e});
                }
            }
        }
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return comesBefore(a.place, b.place); });
    std::vector<BinnedPart> parts;
    parts.reserve(items.size());
    for (const auto& item : items) {
        parts.push_back({item.part, item.entry->icon, entryName(bins, *item.entry)});
    }
    return parts;
}

// The parts the collection at `place` of `ranked` files, none past its end.
std::vector<const CatalogPart*> partsAt(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind,
                                        const std::vector<CatalogCollection>& ranked, std::size_t place) {
    std::vector<const CatalogPart*> parts;
    for (const auto& entry : listedParts(bins, catalog, kind, ranked, [&](std::size_t i) { return i == place; })) {
        parts.push_back(entry.part);
    }
    return parts;
}

// The place of the first collection with this name, past the end when there is none.
std::size_t placeOf(const std::vector<CatalogCollection>& ranked, std::string_view name) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return static_cast<std::size_t>(
        std::ranges::find_if(ranked, [&](const CatalogCollection& c) { return std::ranges::equal(c.name, name, {}, lower, lower); }) - ranked.begin());
}

} // namespace

std::vector<BinnedPart> binnedEntries(const CatalogBins& bins, const OutfitCatalog& catalog, std::uint32_t kind) {
    const auto ranked = rankedCollections(bins);
    // A collection with flag 0x1 or 0x2 is passed over, unless it is the first of exactly this kind.
    const auto primary = static_cast<std::size_t>(std::ranges::find(ranked, kind, &CatalogCollection::kind) - ranked.begin());
    return listedParts(bins, catalog, kind, ranked,
                       [&](std::size_t i) { return (ranked[i].kind & kind) != 0 && (i == primary || (ranked[i].flags & 3) == 0); });
}

std::vector<const CatalogPart*> namedCollectionOverlays(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view name) {
    const auto ranked = rankedCollections(bins);
    return partsAt(bins, catalog, kCosmeticsKind, ranked, placeOf(ranked, name));
}

std::vector<const CatalogPart*> namedCollectionParts(const CatalogBins& bins, const OutfitCatalog& catalog, std::string_view name) {
    const auto ranked = rankedCollections(bins);
    return partsAt(bins, catalog, kClothingKind, ranked, placeOf(ranked, name));
}

std::vector<const CatalogPart*> collectionOverlays(const CatalogBins& bins, const OutfitCatalog& catalog, const scenegraph::Link& key) {
    const auto ranked = rankedCollections(bins);
    const auto found = std::ranges::find_if(ranked, [&](const CatalogCollection& c) { return c.key == key; });
    return partsAt(bins, catalog, kCosmeticsKind, ranked, static_cast<std::size_t>(found - ranked.begin()));
}

std::vector<const CatalogPart*> builderParts(const std::vector<const CatalogPart*>& binned, const BuilderQuery& query) {
    const auto tone = query.hairTone ? std::optional(catalogGuid(*query.hairTone)) : std::nullopt;
    std::vector<const CatalogPart*> out;
    const bool custom = content::customContentAllowed();
    for (const auto* p : binned) {
        if ((!custom && markedProduct(*p) == 0) || !(query.age & p->age) || !(query.gender & p->gender) || !(query.species & p->species) ||
            (p->parts != 0 && !(p->parts & query.parts)) || (p->category != 0 && !(p->category & query.category)) ||
            (p->flags & query.leftOutFlags) != 0 || (tone && !noTone(p->hairTone) && p->hairTone != *tone)) {
            continue;
        }
        out.push_back(p);
    }
    return out;
}

const CatalogPart* firstClothing(const std::vector<const CatalogPart*>& binned, std::uint32_t age, std::uint32_t gender,
                                 std::uint32_t part, std::uint32_t category) {
    BuilderQuery query;
    query.age = age;
    query.gender = gender;
    query.parts = part;
    query.category = category;
    query.leftOutFlags = ~4u;
    const auto found = builderParts(binned, query);
    return found.empty() ? nullptr : found.front();
}

std::vector<const CatalogPart*> builderOverlays(const std::vector<const CatalogPart*>& binned, const OverlayQuery& query) {
    const std::string skin = catalogGuid(query.skinTone.value_or("")), hair = catalogGuid(query.hairTone.value_or(""));
    std::vector<const CatalogPart*> out;
    const bool custom = content::customContentAllowed();
    for (const auto* p : binned) {
        if ((custom || markedProduct(*p) != 0) && (p->key.type == kTextureOverlay || p->key.type == kMeshOverlay) && (query.age & p->age) && (query.gender & p->gender) &&
            (query.species & p->species) && !(p->flags & 1) && tonesGoTogether(p->skinTone, skin) && tonesGoTogether(p->hairTone, hair)) {
            out.push_back(p);
        }
    }
    return out;
}

std::vector<const CatalogPart*> specialOutfitParts(const CatalogBins& bins, const OutfitCatalog& catalog, const scenegraph::Link& collection,
                                                   const SpecialOutfitSim& sim) {
    const auto sameKey = [](const scenegraph::Link& a, const scenegraph::Link& b) {
        return a.type == b.type && a.group == b.group && a.instance == b.instance && a.instanceHigh == b.instanceHigh;
    };
    const bool special = std::any_of(bins.collections.begin(), bins.collections.end(), [&](const CatalogCollection& c) {
        return sameKey(c.key, collection) && c.kind == kSpecialOutfitKind;
    });
    if (!special) {
        return {};
    }
    const std::string skin = catalogGuid(sim.skinTone), hair = catalogGuid(sim.hairTone);
    std::vector<const CatalogPart*> out;
    for (const auto& package : bins.packages) {
        for (const auto& entry : package) {
            if (!sameKey(entry.bin, collection)) {
                continue;
            }
            const CatalogPart* p = findPart(catalog, entry.object);
            if (p == nullptr || std::find(out.begin(), out.end(), p) != out.end()) {
                continue;
            }
            if (!(sim.age & p->age) || !(sim.gender & p->gender) || !(sim.species & p->species) ||
                (sim.allowedParts != 0 && p->parts != 0 && !(sim.allowedParts & p->parts)) ||
                (!noTone(p->skinTone) && p->skinTone != skin) || (!noTone(p->hairTone) && p->hairTone != hair)) {
                continue;
            }
            out.push_back(p);
        }
    }
    return out;
}

std::vector<const CatalogPart*> creatureParts(const OutfitCatalog& catalog, std::string_view family, const SpecialOutfitSim& sim) {
    constexpr std::uint32_t kScalp = 1, kBody = 8, kSkinCategory = 0x800;
    const std::string wanted = catalogGuid(std::string(family));
    std::vector<const CatalogPart*> out;
    for (const std::uint32_t kind : {kBody, kScalp}) {
        const auto it = std::find_if(catalog.parts.begin(), catalog.parts.end(), [&](const CatalogPart& p) {
            return (sim.age & p.age) != 0 && (sim.gender & p.gender) != 0 && (sim.species & p.species) != 0 &&
                   (p.parts == 0 || (p.parts & kind) != 0) && (p.category == 0 || (p.category & kSkinCategory) != 0) &&
                   catalogGuid(p.family) == wanted;
        });
        if (it != catalog.parts.end()) {
            out.push_back(&*it);
        }
    }
    return out;
}

} // namespace ts2::scene
