#include "sim/made_wardrobe.hpp"

#include "formats/propset.hpp"
#include "formats/reference_list.hpp"
#include "sim/template_wardrobes.hpp"

#include <algorithm>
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

} // namespace

std::vector<scenegraph::Link> broughtOutfits(std::span<const scene::AgeData* const> sims) {
    constexpr std::uint32_t kTop = 0x04, kBody = 0x08, kBottom = 0x10;
    constexpr std::uint32_t kCategories = 0x1FFF & ~0x0C86u;  // all but 0x2, 0x4, bare skin (0x80), 0x400 and 0x800
    const auto inKeyOrder = [](const scenegraph::Link& a, const scenegraph::Link& b) {
        return std::tie(a.type, a.group, a.instance, a.instanceHigh) < std::tie(b.type, b.group, b.instance, b.instanceHigh);
    };
    std::set<scenegraph::Link, decltype(inKeyOrder)> outfits(inKeyOrder);
    for (const scene::AgeData* sim : sims) {
        for (const auto& [key, parts] : sim->lists) {
            const std::uint32_t category = key >> 16, part = key & 0xFFFF;
            if ((category & kCategories) != 0 && (part == kTop || part == kBody || part == kBottom)) {
                outfits.insert(parts.begin(), parts.end());
            }
        }
    }
    return {outfits.begin(), outfits.end()};
}

void addWardrobe(dbpf::PackageImage& hood, std::int16_t household, std::span<const scenegraph::Link> outfits, std::uint32_t firstEntry,
                 const ProductOf& productOf) {
    constexpr std::size_t kUnsorted = 16;
    const auto id = static_cast<std::uint32_t>(static_cast<std::uint16_t>(household));
    dropWardrobe(hood, id);
    add(hood, kWardrobeType, id, collection());
    add(hood, reflist::kType, id, reflist::write(std::vector<scenegraph::Link>(1)));
    std::set<std::uint32_t> used;
    for (const dbpf::StoredResource& r : hood.resources) {
        if (r.key.type == kWardrobeEntryType || r.key.type == reflist::kType) {
            used.insert(r.key.instance);
        }
    }
    std::map<std::uint32_t, std::uint32_t> highest;  // by product
    std::uint32_t instance = firstEntry;
    for (std::size_t i = 0; i < outfits.size(); ++i) {
        while (used.contains(instance)) {
            ++instance;
        }
        const auto [last, first] = highest.try_emplace(productOf(outfits[i]), 0);
        if (!first && i >= kUnsorted) {
            ++last->second;
        }
        add(hood, kWardrobeEntryType, instance, binaryIndex(last->second));
        add(hood, reflist::kType, instance, reflist::write(std::vector<scenegraph::Link>{{}, {kWardrobeType, kPackageGroup, id, 0}, outfits[i]}));
        ++instance;
    }
}

} // namespace ts2::sim
