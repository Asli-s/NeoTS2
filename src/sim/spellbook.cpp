#include "sim/spellbook.hpp"

#include <algorithm>
#include <cstddef>
#include <map>

namespace ts2::sim::spellbook {

namespace {

constexpr std::uint32_t kController = 0xB4B33AB5;
constexpr std::uint16_t kReagentGuids = 0x1004;  // the controller's list of reagents, two numbers each
constexpr int kCraftables = 23, kBitsPerProperty = 16;
constexpr int kMostSpells = 48;  // three properties of known spells

// The witch token's properties.
enum Property : std::size_t { kAlignment = 0, kSkill = 1 };
// Which property holds what is known, and which what the book has shown.
struct Bits {
    std::size_t known, shown;
};
constexpr std::array<Bits, 3> kSpellBits{{{2, 7}, {3, 8}, {6, 9}}};
constexpr std::array<Bits, 2> kCraftableBits{{{4, 10}, {5, 11}}};

std::int16_t property(const InventoryToken& token, std::size_t index) {
    return index < token.properties.size() ? token.properties[index] : std::int16_t{0};
}

std::int16_t at(const std::vector<std::int16_t>* list, std::size_t index) {
    return list != nullptr && index < list->size() ? (*list)[index] : std::int16_t{0};
}

std::uint32_t guidOf(std::int16_t low, std::int16_t high) {
    return static_cast<std::uint16_t>(low) | static_cast<std::uint32_t>(static_cast<std::uint16_t>(high)) << 16;
}

bool hasBit(std::int16_t bits, int bit) { return (static_cast<std::uint16_t>(bits) >> bit & 1) != 0; }

// An entry for what bit `number` of the lists `where` stands for, or nothing when the witch doesn't know it.
template <std::size_t N>
std::optional<Entry> known(const InventoryToken& witch, const std::array<Bits, N>& where, int number) {
    const Bits& bits = where[static_cast<std::size_t>(number / kBitsPerProperty)];
    const int bit = number % kBitsPerProperty;
    if (!hasBit(property(witch, bits.known), bit)) {
        return std::nullopt;
    }
    Entry entry;
    entry.fresh = !hasBit(property(witch, bits.shown), bit);
    return entry;
}

std::vector<Reagent> reagentsOf(const std::vector<std::int16_t>* counts, const std::vector<std::int16_t>* guids) {
    std::vector<Reagent> out;
    for (std::size_t i = 0; counts != nullptr && i < counts->size(); ++i) {
        if ((*counts)[i] > 0) {
            out.push_back({guidOf(at(guids, 2 * i), at(guids, 2 * i + 1)), (*counts)[i]});
        }
    }
    return out;
}

} // namespace

std::int16_t alignment(const InventoryToken& witch) { return property(witch, kAlignment); }
std::int16_t skill(const InventoryToken& witch) { return property(witch, kSkill); }

Book read(const InventoryToken& witch, const Source& source) {
    // A spell's constants: which side it is on, whether it is a spell the book lists, and its order.
    constexpr std::size_t kSide = 0, kKind = 15, kOrder = 16;
    constexpr std::int16_t kListed = 2, kEvil = -1000, kGood = 1000;
    std::map<std::int16_t, Entry> neutral, good, evil;
    const auto* reagents = source.constants(kController, kReagentGuids);
    const auto count = source.ask(kController, "CT - Code - Get No Spells", 0);
    const int last = count ? std::min<int>((*count)[0], kMostSpells) : 0;
    // The spells are numbered from 1.
    for (int spell = 1; spell <= last; ++spell) {
        auto entry = known(witch, kSpellBits, spell - 1);
        const auto guid = entry ? source.ask(kController, "CT - Code - Get GUID By Spell Num", static_cast<std::int16_t>(spell)) : std::nullopt;
        if (!guid) {
            continue;
        }
        entry->guid = guidOf((*guid)[0], (*guid)[1]);
        const auto lists = source.ask(entry->guid, "CT - Code - Return Tuning And Type", 0);
        const auto* frame = lists ? source.constants(entry->guid, static_cast<std::uint16_t>((*lists)[0])) : nullptr;
        if (at(frame, kKind) != kListed) {
            continue;
        }
        entry->reagents = reagentsOf(source.constants(entry->guid, static_cast<std::uint16_t>((*lists)[1])), reagents);
        const std::int16_t side = at(frame, kSide);
        if (auto* page = side == 0 ? &neutral : side == kGood ? &good : side == kEvil ? &evil : nullptr) {
            (*page)[at(frame, kOrder)] = std::move(*entry);
        }
    }
    Book book;
    const auto listed = [](std::map<std::int16_t, Entry>& page) {
        std::vector<Entry> out;
        for (auto& [order, entry] : page) {
            out.push_back(std::move(entry));
        }
        return out;
    };
    book.neutral = listed(neutral);
    book.good = listed(good);
    book.evil = listed(evil);
    for (int i = 0; i < kCraftables; ++i) {
        auto entry = known(witch, kCraftableBits, i);
        const auto guid = entry ? source.ask(kController, "CT - Code - Get in Temp 0,1 Guid of Reagent", static_cast<std::int16_t>(i)) : std::nullopt;
        if (guid) {
            entry->guid = guidOf((*guid)[0], (*guid)[1]);
            book.craftables.push_back(std::move(*entry));
        }
    }
    return book;
}

void markShown(InventoryToken& witch) {
    const auto copy = [&](const Bits& bits) {
        if (bits.shown >= witch.properties.size()) {
            witch.properties.resize(bits.shown + 1);
        }
        witch.properties[bits.shown] = property(witch, bits.known);
    };
    std::ranges::for_each(kSpellBits, copy);
    std::ranges::for_each(kCraftableBits, copy);
}

} // namespace ts2::sim::spellbook
