#include "scene/jewelry.hpp"

#include <algorithm>

namespace ts2::scene {

namespace {

constexpr std::uint32_t kAccessoryPart = 0x20;
constexpr std::uint32_t kJewelrySubtype = 8;

} // namespace

JewelryLists jewelryLists(const AgeData& data) {
    JewelryLists lists;
    for (const auto& [key, pieces] : data.lists) {
        if ((key & 0xFFFF) == kAccessoryPart && !pieces.empty()) {
            lists[key >> 16] = pieces;
        }
    }
    return lists;
}

void wearJewelry(JewelryLists& lists, const OutfitCatalog& catalog, std::uint32_t outfits, std::uint32_t bin,
                 const std::optional<scenegraph::Link>& piece) {
    for (std::uint32_t rest = outfits; rest != 0; rest &= rest - 1) {
        const std::uint32_t category = rest & (~rest + 1);
        auto& worn = lists[category];
        std::erase_if(worn, [&](const scenegraph::Link& key) {
            const CatalogPart* part = findPart(catalog, key);
            return part != nullptr && part->bin == bin;
        });
        if (piece) {
            worn.push_back(*piece);
        }
        if (worn.empty()) {
            lists.erase(category);
        }
    }
}

std::optional<scenegraph::Link> jewelryFor(const OutfitCatalog& catalog, const scenegraph::Link& piece, std::uint32_t category,
                                           std::uint32_t age, std::uint32_t gender) {
    constexpr std::uint32_t kHidden = 1;
    const auto fits = [&](const CatalogPart& p) {
        return (p.age & age) != 0 && (p.gender & gender) != 0 && (p.category == 0 || (p.category & category) != 0);
    };
    const CatalogPart* own = findPart(catalog, piece);
    if (own == nullptr || own->subtype != kJewelrySubtype) {
        return std::nullopt;
    }
    if (fits(*own)) {
        return piece;
    }
    const auto other = std::find_if(catalog.faceOverlays.begin(), catalog.faceOverlays.end(), [&](const CatalogPart& p) {
        return p.subtype == kJewelrySubtype && p.family == own->family && (p.flags & kHidden) == 0 && fits(p);
    });
    return other != catalog.faceOverlays.end() ? std::optional(other->key) : std::nullopt;
}

bool setJewelryLists(AgeData& data, const JewelryLists& lists) {
    bool changed = false;
    for (std::uint32_t rest = kJewelryOutfits; rest != 0; rest &= rest - 1) {
        const std::uint32_t category = rest & (~rest + 1), key = category << 16 | kAccessoryPart;
        const auto picked = lists.find(category);
        const auto old = data.lists.find(key);
        const bool wears = picked != lists.end() && !picked->second.empty();
        if (wears && (old == data.lists.end() || old->second != picked->second)) {
            data.lists[key] = picked->second;
            changed = true;
        } else if (!wears && old != data.lists.end()) {
            changed |= !old->second.empty();
            data.lists.erase(old);
        }
    }
    return changed;
}

std::vector<WornJewelry> wornJewelry(const OutfitCatalog& catalog, const JewelryLists& lists) {
    std::vector<WornJewelry> worn;
    for (const auto& [category, pieces] : lists) {
        for (const auto& key : pieces) {
            const CatalogPart* part = findPart(catalog, key);
            if (part == nullptr || part->subtype != kJewelrySubtype) {
                continue;
            }
            const auto same = std::find_if(worn.begin(), worn.end(), [&](const WornJewelry& w) { return w.family == part->family; });
            if (same != worn.end()) {
                same->outfits |= category;
            } else {
                worn.push_back({part->family, category, key});
            }
        }
    }
    return worn;
}

std::vector<std::string> withoutJewelry(const OutfitCatalog& catalog, std::vector<std::string> families) {
    std::erase_if(families, [&](const std::string& family) {
        const std::string guid = catalogGuid(family);
        return std::any_of(catalog.faceOverlays.begin(), catalog.faceOverlays.end(),
                           [&](const CatalogPart& p) { return p.subtype == kJewelrySubtype && p.family == guid; });
    });
    return families;
}

} // namespace ts2::scene
