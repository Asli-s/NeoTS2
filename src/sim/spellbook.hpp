#pragma once

#include "sim/inventory.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// What a witch's spell book holds. The Sim's witch token has the alignment (-1000 evil to 1000 good),
// the magic skill (0 to 1000) and a bit for each spell and craftable they know. The spells, their side
// and what they need come from the scripts of the witch controller and of each spell's object.
namespace ts2::sim::spellbook {

inline constexpr std::uint32_t kWitchToken = 0x74ACBAF4;

struct Reagent {
    std::uint32_t guid = 0;
    std::int16_t count = 0;
};

// A spell or a craftable, by the GUID of its object. `fresh` when the book hasn't shown it yet.
struct Entry {
    std::uint32_t guid = 0;
    bool fresh = false;
    std::vector<Reagent> reagents;
};

struct Book {
    std::vector<Entry> neutral, good, evil, craftables;
};

// Where the spells are read from.
struct Source {
    // Runs an object type's tree by name with a number in temp 0, and gives temps 0 to 2 when it is true.
    std::function<std::optional<std::array<std::int16_t, 3>>(std::uint32_t guid, const std::string& tree, std::int16_t first)> ask;
    // One of an object type's constant lists (BCON), null when there is none.
    std::function<const std::vector<std::int16_t>*(std::uint32_t guid, std::uint16_t instance)> constants;
};

std::int16_t alignment(const InventoryToken& witch);
std::int16_t skill(const InventoryToken& witch);
// The spells and craftables the witch knows, the spells in their book order.
Book read(const InventoryToken& witch, const Source& source);
// Remembers that the book has shown everything the witch knows.
void markShown(InventoryToken& witch);

} // namespace ts2::sim::spellbook
