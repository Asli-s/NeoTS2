#pragma once

#include "formats/dbpf.hpp"

#include <cstdint>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ts2::content {

// A property set of the player's Downloads: a wall or floor covering, a fence, a roof pattern, a
// terrain paint or an object's recolour.
struct CustomSet {
    dbpf::ResourceKey key;
    std::filesystem::path package;  // the file it came from
    std::map<std::string, std::string> values;
    // The lines of the string table the set names (stringsetgroupid and stringsetid), in the game's
    // language. A fence and a roof pattern keep their name, description and price there.
    std::vector<std::string> texts;
};

// Every property set of resource type `type` in the chosen Downloads, in their load order. One that
// can't be read is left out. Real collections hold thousands of small files, so several threads read them.
[[nodiscard]] std::vector<CustomSet> readCustomSets(std::uint32_t type);

// The same without the packages deleted since. Read once and kept until other Downloads are chosen.
[[nodiscard]] std::vector<std::shared_ptr<const CustomSet>> customSets(std::uint32_t type);

} // namespace ts2::content
