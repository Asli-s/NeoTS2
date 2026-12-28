#include "scene/buy_collections.hpp"

#include "content/downloads.hpp"
#include "content/household_wardrobes.hpp"
#include "content/resource_index.hpp"
#include "diag/log.hpp"
#include "formats/hash.hpp"
#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "formats/str.hpp"

#include <algorithm>
#include <format>
#include <map>
#include <set>
#include <system_error>
#include <utility>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kObjectItem = 0x69DA3F9F, kCoveringItem = 0xE9DA450E;
constexpr std::uint32_t kPartItem = 0xEBCF3E27, kAgeDataItem = 0xAC598EAC;
constexpr std::uint32_t kFloorGroup = 1, kWallGroup = 2;
constexpr std::uint32_t kImage = 0x856DDBAC, kStringTable = 0x53545223;
// Far more than a collection's icon (28 x 22 pixels) or the shipped collections' number need, so that
// broken files can't take much memory or time.
constexpr std::uint32_t kMaxIconSide = 256;
constexpr std::size_t kMaxPackages = 4096;

using Properties = std::map<std::string, std::string>;

// The reference list beside a resource. What it names in the package itself is given the package's group.
std::vector<scenegraph::Link> referencesOf(content::ResourceIndex& index, const dbpf::ResourceKey& key) {
    constexpr std::uint32_t kThisPackage = 0xFFFFFFFF;
    const auto* refs = index.find({reflist::kType, key.group, key.instance, key.instanceHigh});
    auto links = refs != nullptr ? reflist::parse(index.read(*refs)) : std::vector<scenegraph::Link>{};
    for (auto& link : links) {
        link.group = link.group == kThisPackage ? key.group : link.group;
    }
    return links;
}

// The resource a collection names by its place in the reference list (`place`), or in older ones by
// fields of its own that start with `name`, where group 0xFFFFFFFF is the package's `packageGroup`.
const content::ResourceIndex::Resource* named(const content::ResourceIndex& index, const Properties& p, const std::vector<scenegraph::Link>& links,
                                              const std::string& name, std::uint32_t packageGroup) {
    if (p.contains(name + "idx")) {
        const std::uint32_t at = propset::number(p, name + "idx");
        return at < links.size() ? index.find({links[at].type, links[at].group, links[at].instance, links[at].instanceHigh}) : nullptr;
    }
    const auto key = reflist::keyInFields(p, name, packageGroup);
    return index.find({key.type, key.group, key.instance, 0});
}

BuyCollection readCollection(content::ResourceIndex& index, const dbpf::ResourceKey& key, const Properties& p, std::uint32_t packageGroup) {
    const auto type = p.find("type");
    BuyCollection made;
    made.collection = {{key.type, key.group, key.instance, key.instanceHigh},
                       collectionKind(type != p.end() ? type->second : std::string()), propset::number(p, "flags"), sortIndexOf(p), {}};
    const auto links = referencesOf(index, key);
    // A collection whose name or icon can't be read is still shown.
    try {
        const auto* list = named(index, p, links, "stringset", packageGroup);
        if (list != nullptr && list->entry.key.type == kStringTable) {
            const auto table = str::parse(index.read(*list));
            const auto texts = table.inLanguage(str::textLanguage());
            const std::uint32_t at = propset::number(p, "stringindex");
            made.name = at < texts.size() && texts[at] != nullptr ? texts[at]->value : std::string();
        }
        const auto* icon = named(index, p, links, "icon", packageGroup);
        if (icon != nullptr && icon->entry.key.type == kImage) {
            made.icon = tga::decode(index.read(*icon), kMaxIconSide);
        }
    } catch (const std::exception& ex) {
        diag::warnOnce(std::string("collections: a collection's name or icon can't be read: ") + ex.what());
    }
    return made;
}

// An index without an object type names an object by its GUID.
std::optional<CollectionItem> itemOf(const scenegraph::Link& object, std::uint32_t record, std::int32_t sortIndex, const std::filesystem::path& package) {
    if (object.type == kObjectItem || object.type == 0) {
        return CollectionItem{CollectionItem::Kind::Object, object.instance, record, sortIndex, package};
    }
    if (object.type == kCoveringItem && (object.group == kFloorGroup || object.group == kWallGroup)) {
        return CollectionItem{object.group == kWallGroup ? CollectionItem::Kind::Wall : CollectionItem::Kind::Floor, object.instance, record, sortIndex,
                              package};
    }
    if (object.type == kPartItem || object.type == kAgeDataItem) {
        return CollectionItem{CollectionItem::Kind::Resource, 0, record, sortIndex, package, object};
    }
    return std::nullopt;
}

} // namespace

std::uint32_t coveringHash(std::uint32_t guid) {
    return hash::crc32(std::format("{:x}", guid));
}

std::vector<BuyCollection> readBuyCollections(const std::filesystem::path& folder) {
    std::vector<std::filesystem::path> packages;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end && packages.size() < kMaxPackages; it.increment(ec)) {
        std::error_code unreadable;
        if (it->path().extension() == ".package" && it->is_regular_file(unreadable)) {
            packages.push_back(it->path());
        }
    }
    std::sort(packages.begin(), packages.end());

    content::ResourceIndex index;
    for (const auto& path : packages) {
        try {
            index.addPackage(path, content::packageNameGroup(path));
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("collections: a package that can't be read is left out: ") + ex.what());
        }
    }

    using Key = std::pair<std::uint32_t, std::uint32_t>;  // a collection's group and instance
    std::vector<BuyCollection> collections;
    std::map<Key, std::vector<CollectionItem>> filed;
    for (const auto& r : index.resources()) {
        const auto& key = r.entry.key;
        if (key.type != content::kCollectionType && key.type != content::kBinaryIndexType) {
            continue;
        }
        try {
            const auto p = propset::parse(index.read(r));
            const std::uint32_t packageGroup = content::packageNameGroup(index.packagePath(r.package));
            if (key.type == content::kCollectionType) {
                collections.push_back(readCollection(index, key, p, packageGroup));
                collections.back().package = index.packagePath(r.package);
            } else if (const auto entry = binaryIndexEntry(p, referencesOf(index, key), packageGroup)) {
                if (const auto item = itemOf(entry->object, key.instance, entry->sortIndex, index.packagePath(r.package))) {
                    filed[{entry->bin.group, entry->bin.instance}].push_back(*item);
                }
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("collections: a resource that can't be read is left out: ") + ex.what());
        }
    }
    for (auto& c : collections) {
        const auto found = filed.find({c.collection.key.group, c.collection.key.instance});
        if (found == filed.end()) {
            continue;
        }
        constexpr std::uint32_t kOwnPackageOnly = 0x10;
        for (auto& item : found->second) {
            if (item.elsewhere == c.package) {
                item.elsewhere.clear();
            } else if ((c.collection.flags & kOwnPackageOnly) != 0) {
                continue;
            }
            c.items.push_back(std::move(item));
        }
        std::stable_sort(c.items.begin(), c.items.end(), [](const CollectionItem& a, const CollectionItem& b) { return a.sortIndex < b.sortIndex; });
    }
    return collections;
}

std::vector<std::size_t> rankedPlaces(const std::vector<BuyCollection>& collections, const CatalogBins& bins) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::size_t> places;
    CatalogBins every;
    every.collections = bins.collections;
    for (std::size_t i = 0; i < collections.size(); ++i) {
        const auto& c = collections[i].collection;
        places.emplace(std::pair(c.key.group, c.key.instance), i);
        every.collections.push_back(c);
    }
    std::vector<std::size_t> ranked;
    for (const auto& c : rankedCollections(every)) {
        if (const auto place = places.find({c.key.group, c.key.instance}); place != places.end()) {
            ranked.push_back(place->second);
        }
    }
    return ranked;
}

std::vector<std::size_t> shownCollections(const std::vector<BuyCollection>& collections, const CatalogBins& bins, bool communityLot) {
    return shownCollectionsOf(communityLot ? kCommunityCollection : kHomeCollection, collections, bins);
}

std::vector<std::size_t> shownCollectionsOf(std::uint32_t kind, const std::vector<BuyCollection>& collections, const CatalogBins& bins) {
    constexpr std::uint32_t kHiddenFlags = 0x1 | 0x4, kShownFlag = 0x2;
    auto shown = rankedPlaces(collections, bins);
    std::erase_if(shown, [&](std::size_t place) {
        const auto& c = collections[place].collection;
        return (c.kind & kind) == 0 || (c.flags & kHiddenFlags) != 0 ||
               ((c.flags & kShownFlag) == 0 && c.kind != kHomeCollection);
    });
    return shown;
}

} // namespace ts2::scene
