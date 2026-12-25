#pragma once

#include "formats/ngbh.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace ts2::sim {

// A token in an inventory: an object type's GUID, flags (1 visible, 2 memory, 4 marked for
// deletion, 8 shopping), a category and a list of values.
struct InventoryToken {
    std::uint32_t guid = 0;
    std::uint16_t flags = 0;
    std::uint16_t value1 = 0;
    std::uint32_t value2 = 0;
    std::uint16_t category = 0;
    std::vector<std::int16_t> properties;
};

// Counted tokens keep their count in their first property. Singular tokens are one each. Tokens
// are shared so that a script holding one keeps it after it leaves the inventory.
struct Inventory {
    std::vector<std::shared_ptr<InventoryToken>> counted;
    std::vector<std::shared_ptr<InventoryToken>> singular;
};

// Adds `count` counted tokens of `guid` and `kind` (their second property) to the ones held, 32767 at
// most, or as a new token with these flags and category. False for a count below 1.
inline bool addCountedToken(std::vector<std::shared_ptr<InventoryToken>>& tokens, std::uint32_t guid, std::int16_t kind,
                            std::uint16_t flags, std::int16_t count, std::uint16_t category) {
    if (count < 1) {
        return false;
    }
    const auto property = [](const InventoryToken& t, std::size_t i) { return i < t.properties.size() ? t.properties[i] : std::int16_t{0}; };
    for (const auto& t : tokens) {
        if (t && t->guid == guid && property(*t, 1) == kind) {
            if (t->properties.empty()) {
                t->properties.push_back(0);
            }
            t->properties[0] = static_cast<std::int16_t>(std::min<std::int32_t>(t->properties[0] + count, 0x7FFF));
            return true;
        }
    }
    auto made = std::make_shared<InventoryToken>();
    made->guid = guid;
    made->flags = flags;
    made->category = category;
    made->properties = {count, kind};
    tokens.push_back(std::move(made));
    return true;
}

enum class InventoryKind { Global = 0, Lot = 1, Family = 2, Neighbor = 3, GameWide = 4 };

inline std::vector<std::shared_ptr<InventoryToken>> toTokens(const std::vector<xobj::Token>& saved) {
    std::vector<std::shared_ptr<InventoryToken>> tokens;
    for (const auto& t : saved) {
        tokens.push_back(std::make_shared<InventoryToken>(
            InventoryToken{t.guid, t.flags, t.value1, t.value2, t.value3, t.properties}));
    }
    return tokens;
}

inline Inventory toInventory(const ngbh::Inventory& saved) {
    return Inventory{toTokens(saved.counted), toTokens(saved.singular)};
}

inline std::vector<xobj::Token> toSavedTokens(const std::vector<std::shared_ptr<InventoryToken>>& tokens) {
    std::vector<xobj::Token> saved;
    saved.reserve(tokens.size());
    for (const auto& t : tokens) {
        if (t) {
            saved.push_back({t->guid, t->flags, t->value1, t->value2, t->category, t->properties});
        }
    }
    return saved;
}

inline ngbh::Inventory toSavedInventory(const Inventory& inventory) {
    return ngbh::Inventory{ngbh::kInventoryVersion, toSavedTokens(inventory.counted), toSavedTokens(inventory.singular)};
}

} // namespace ts2::sim
