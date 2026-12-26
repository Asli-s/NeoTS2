#pragma once

#include "formats/ngbh.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace ts2::sim {

namespace token_flag {
inline constexpr std::uint16_t kShown = 0x1, kMemory = 0x2, kDeleted = 0x4, kShopping = 0x8;
}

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

// A token's property, or 0 past its end.
inline std::int16_t propertyOf(const InventoryToken& token, std::size_t index) {
    return index < token.properties.size() ? token.properties[index] : std::int16_t{0};
}

// The GUID that two properties hold as its low and high half.
inline std::uint32_t guidFromHalves(std::int16_t low, std::int16_t high) {
    return static_cast<std::uint16_t>(low) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(high)) << 16;
}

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
    for (const auto& t : tokens) {
        if (t && t->guid == guid && propertyOf(*t, 1) == kind) {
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
