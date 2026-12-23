#pragma once

#include "content/neighborhood.hpp"
#include "formats/dbpf_writer.hpp"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace ts2::sim {

class World;

// What the familyFunds cheat asks for: a household by its name, and its new funds or what to add.
struct FundsChange {
    std::string family;
    std::int32_t amount = 0;
    bool add = false;
};

// Reads the cheat's amount: digits, with + or - in front to add or subtract. Nothing for 0, for any
// other word and for more than 7 digits, as the game then changes nothing.
std::optional<FundsChange> readFundsChange(std::string_view family, std::string_view amount);

// The household's funds after the change, within -9,999,999 to 9,999,999.
std::int32_t changedFunds(std::int32_t funds, const FundsChange& change);

// The first household with that name in the game's own order, compared without case.
std::optional<std::uint32_t> familyNamed(const std::map<std::uint32_t, std::string>& names, std::string_view name,
                                         const std::function<std::int32_t(std::uint32_t family)>& rank);

// Changes a household's funds and its last saved funds. While its own lot is played its funds are the
// lot's budget. A name no household has does nothing.
void changeFamilyFunds(World& world, std::span<std::int16_t> globals, const FundsChange& change);
// The same in the main neighborhood's package, whose households `hood` holds. False when nothing
// changed. Throws std::runtime_error for a record that can't be written back.
bool changeFamilyFunds(dbpf::PackageImage& package, const content::Neighborhood& hood, const FundsChange& change);

} // namespace ts2::sim
