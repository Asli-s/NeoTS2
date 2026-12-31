#include "sim/made_wardrobe.hpp"

#include "content/household_wardrobes.hpp"
#include "diag/log.hpp"
#include "formats/fami.hpp"
#include "formats/propset.hpp"
#include "formats/qfs.hpp"
#include "formats/reference_list.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <string>
#include <tuple>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPackageGroup = 0xFFFFFFFF;

propset::Property number(const char* name, std::uint32_t value) {
    return {propset::kUintType, name, value, {}, {}};
}

propset::Property noCreator() {
    return {propset::kStringType, "creatorid", 0, "00000000-0000-0000-0000-000000000000", {}};
}

propset::Property sortIndex(std::uint32_t value) {
    return {propset::kIntType, "sortindex", value, {}, {}};
}

std::vector<std::uint8_t> collection() {
    constexpr std::uint32_t kFlags = 0x1D;  // the same in every household's, its meaning not known yet
    return propset::writeBinary({{propset::kStringType, "type", 0, "clothing", {}},
                                 number("iconidx", 0),
                                 number("stringsetidx", 0),
                                 noCreator(),
                                 sortIndex(0),
                                 number("flags", kFlags),
                                 number("stringindex", 0)});
}

// "binidx" and "objectidx" are places in the index's reference list.
std::vector<std::uint8_t> binaryIndex(std::uint32_t sort) {
    return propset::writeBinary({number("iconidx", 0), number("stringsetidx", 0), number("binidx", 1), number("objectidx", 2), noCreator(),
                                 sortIndex(sort), number("stringindex", 0)});
}

// Replaces a record of the same key, which a broken file can hold without its collection.
void add(dbpf::PackageImage& hood, std::uint32_t type, std::uint32_t instance, std::span<const std::uint8_t> body) {
    const dbpf::ResourceKey key{type, kPackageGroup, instance, 0};
    if (const auto old = std::ranges::find_if(hood.resources, [&](const dbpf::StoredResource& r) { return r.key == key; });
        old != hood.resources.end()) {
        *old = dbpf::storeResource(key, body);
        return;
    }
    hood.resources.push_back(dbpf::storeResource(key, body));
    hood.dataOrder.push_back(hood.resources.size() - 1);
}

void addCollection(dbpf::PackageImage& hood, std::uint32_t household) {
    add(hood, kWardrobeType, household, collection());
    add(hood, reflist::kType, household, reflist::write(std::vector<scenegraph::Link>(1)));
}

struct Filed {
    scenegraph::Link outfit;
    std::int32_t sort = 0;
};

// Numbers new binary indexes and gives them their place in the wardrobe's order.
class Filing {
public:
    Filing(dbpf::PackageImage& hood, std::uint32_t firstEntry, const ProductOf& productOf) : hood_(hood), next_(firstEntry), productOf_(productOf) {
        for (const dbpf::StoredResource& r : hood.resources) {
            if (r.key.type == kWardrobeEntryType || r.key.type == reflist::kType) {
                used_.insert(r.key.instance);
            }
        }
    }
    // `filed` are the collection's entries so far.
    void open(const scenegraph::Link& wardrobe, std::span<const Filed> filed) {
        wardrobe_ = wardrobe;
        count_ = filed.size();
        highest_.clear();
        for (const Filed& f : filed) {
            const auto [last, first] = highest_.try_emplace(productOf_(f.outfit), f.sort);
            if (!first) {
                last->second = std::max(last->second, f.sort);
            }
        }
    }
    void file(const scenegraph::Link& outfit) {
        constexpr std::size_t kUnsorted = 16;
        while (used_.contains(next_)) {
            ++next_;
        }
        const auto [last, first] = highest_.try_emplace(productOf_(outfit), 0);
        const bool sorted = !first && count_ >= kUnsorted;
        if (sorted && last->second != std::numeric_limits<std::int32_t>::max()) {
            ++last->second;
        }
        add(hood_, kWardrobeEntryType, next_, binaryIndex(sorted ? static_cast<std::uint32_t>(last->second) : 0));
        add(hood_, reflist::kType, next_, reflist::write(std::vector<scenegraph::Link>{{}, wardrobe_, outfit}));
        ++next_;
        ++count_;
    }

private:
    dbpf::PackageImage& hood_;
    std::uint32_t next_;
    const ProductOf& productOf_;
    std::set<std::uint32_t> used_;
    scenegraph::Link wardrobe_;
    std::size_t count_ = 0;
    std::map<std::uint32_t, std::int32_t> highest_;  // by product
};

std::vector<std::uint8_t> bodyOf(const dbpf::StoredResource& resource) {
    return resource.compressed ? qfs::decompress(resource.bytes) : resource.bytes;
}

// Every wardrobe entry of the package that can be read, by household.
std::map<std::uint32_t, std::vector<Filed>> filedOutfits(const dbpf::PackageImage& hood) {
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, const dbpf::StoredResource*> lists;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == reflist::kType) {
            lists[{r.key.group, r.key.instance, r.key.instanceHigh}] = &r;
        }
    }
    std::map<std::uint32_t, std::vector<Filed>> filed;
    for (const dbpf::StoredResource& r : hood.resources) {
        const auto list = r.key.type == kWardrobeEntryType ? lists.find({r.key.group, r.key.instance, r.key.instanceHigh}) : lists.end();
        if (list == lists.end()) {
            continue;
        }
        try {
            const auto properties = propset::parse(bodyOf(r));
            const auto keys = content::binaryIndexKeys(properties, reflist::parse(bodyOf(*list->second)));
            if (keys && keys->collection.type == kWardrobeType) {
                filed[keys->collection.instance].push_back({keys->object, static_cast<std::int32_t>(propset::number(properties, "sortindex"))});
            }
        } catch (const std::exception& ex) {
            diag::warnOnce(std::string("household wardrobes: an entry that can't be read is kept as it is: ") + ex.what());
        }
    }
    return filed;
}

struct InKeyOrder {
    bool operator()(const scenegraph::Link& a, const scenegraph::Link& b) const {
        return std::tie(a.type, a.group, a.instance, a.instanceHigh) < std::tie(b.type, b.group, b.instance, b.instanceHigh);
    }
};
using Outfits = std::set<scenegraph::Link, InKeyOrder>;

constexpr std::uint32_t kHuman = 1;

void addClothesAndJewelry(Outfits& outfits, const scene::AgeData& sim, const scene::OutfitCatalog& catalog) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10, kAccessory = 0x20;
    constexpr std::uint32_t kCategories = 0x1FFF & ~0x0C86u;  // all but 0x2, 0x4, bare skin (0x80), 0x400 and 0x800
    for (const auto& [key, parts] : sim.lists) {
        const std::uint32_t category = key >> 16, part = key & 0xFFFF;
        if ((category & kCategories) != 0 && (part == kTop || part == kBody || part == kBottom)) {
            outfits.insert(parts.begin(), parts.end());
        }
        if ((category & kCategories) == 0 || part != kAccessory) {
            continue;
        }
        for (const scenegraph::Link& piece : parts) {
            const scene::CatalogPart* own = scene::findPart(catalog, piece);
            for (const scene::CatalogPart& version : catalog.faceOverlays) {
                if (own != nullptr && version.key.type == piece.type && version.family == own->family && (version.species & kHuman) != 0) {
                    outfits.insert(version.key);
                }
            }
        }
    }
}

// The list of collars (pacc0, pacc1...) ends at the first one missing.
void addCollars(Outfits& outfits, const scene::AgeData& pet, const scene::OutfitCatalog& catalog) {
    constexpr std::uint32_t kMeshOverlay = 0x0C1FE246;
    constexpr std::size_t kGuidDigits = 32;
    const std::uint32_t age = propset::number(pet.properties, "age"), gender = propset::number(pet.properties, "gender"),
                        species = propset::number(pet.properties, "species"), count = propset::number(pet.properties, "numpacc");
    for (std::uint32_t i = 0; i < count; ++i) {
        const auto collar = pet.properties.find("pacc" + std::to_string(i));
        if (collar == pet.properties.end()) {
            break;
        }
        const std::string family = scene::catalogGuid(collar->second).substr(0, kGuidDigits);
        for (const scene::CatalogPart& version : catalog.faceOverlays) {
            if (version.key.type == kMeshOverlay && version.family == family && (version.age & age) != 0 && (version.gender & gender) != 0 &&
                (version.species & species) != 0) {
                outfits.insert(version.key);
            }
        }
    }
}

} // namespace

std::vector<scenegraph::Link> broughtOutfits(std::span<const scene::AgeData* const> sims, const scene::OutfitCatalog& catalog) {
    Outfits outfits;
    for (const scene::AgeData* sim : sims) {
        // Age data without a species is a human's.
        if (propset::number(sim->properties, "species") <= kHuman) {
            addClothesAndJewelry(outfits, *sim, catalog);
        } else {
            addCollars(outfits, *sim, catalog);
        }
    }
    return {outfits.begin(), outfits.end()};
}

void addWardrobe(dbpf::PackageImage& hood, std::int16_t household, std::span<const scenegraph::Link> outfits, std::uint32_t firstEntry,
                 const ProductOf& productOf) {
    const auto id = static_cast<std::uint32_t>(static_cast<std::uint16_t>(household));
    dropWardrobe(hood, id);
    addCollection(hood, id);
    Filing filing(hood, firstEntry, productOf);
    filing.open({kWardrobeType, kPackageGroup, id, 0}, {});
    for (const scenegraph::Link& outfit : outfits) {
        filing.file(outfit);
    }
}

int addToWardrobes(dbpf::PackageImage& hood, const std::map<std::uint32_t, std::vector<scenegraph::Link>>& added, std::uint32_t firstEntry,
                   const ProductOf& productOf) {
    const auto has = [&](std::uint32_t type, std::uint32_t household) {
        return std::ranges::any_of(hood.resources, [&](const dbpf::StoredResource& r) { return r.key.type == type && r.key.instance == household; });
    };
    const auto filed = filedOutfits(hood);
    Filing filing(hood, firstEntry, productOf);
    int count = 0;
    for (const auto& [household, outfits] : added) {
        if (!has(fami::kType, household)) {
            continue;
        }
        const auto known = filed.find(household);
        const std::span<const Filed> own = known != filed.end() ? std::span<const Filed>(known->second) : std::span<const Filed>();
        if (!has(kWardrobeType, household)) {
            addCollection(hood, household);
        }
        filing.open({kWardrobeType, kPackageGroup, household, 0}, own);
        for (const scenegraph::Link& outfit : outfits) {
            if (std::ranges::find(own, outfit, &Filed::outfit) == own.end()) {
                filing.file(outfit);
                ++count;
            }
        }
    }
    return count;
}

} // namespace ts2::sim
