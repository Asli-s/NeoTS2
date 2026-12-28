#pragma once

#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

// The rules of Open for Business's "Pick a Business Perk" dialog. A business owner spends perk points
// on five tracks of perks, each bought one at a time from the bottom for a point. A perk chosen in the
// dialog can be taken back until Accept. The perks' data is in the group of "Business Rewards".
namespace business_perks {

constexpr std::uint32_t kGroup = 0x7FFD6D58;
// The table of a neighbor's data tables that keeps its perks and points.
constexpr std::uint32_t kDataTable = 1;

// BCON 0x156 of the global group.
constexpr std::uint16_t kTuning = 0x156;
constexpr std::size_t kInfluenceFriends = 0;
constexpr std::size_t kBoundlessFactor = 15;

bool has(World& world, std::int16_t neighbor, const std::string& name);

struct Tables {
    // Each track's perks by number, the cheapest level first (BCON 0x1000 names the tracks' own).
    std::vector<std::vector<std::int16_t>> tracks;
    // What a neighbor's table calls each perk, by number from 1 (the scripts' "gRewardNames").
    std::vector<std::string> names;
};
std::optional<Tables> loadTables(CodeSource& code, LuaRuntime& scripts);

// Tracks and levels count from 0, level 0 at the bottom.
struct State {
    std::int16_t neighbor = 0;
    int points = 0;                  // left to spend while the dialog is open
    std::vector<int> owned, chosen;  // how many levels of each track
};

// What a neighbor has as the dialog opens. A track counts as owned up to its highest perk.
State load(World& world, const Tables& tables, std::int16_t neighbor);

// The perk at a level, 0 for none.
int perkAt(const Tables& tables, std::size_t track, int level);
bool owned(const State& state, std::size_t track, int level);
// Whether a level is owned or chosen in the dialog.
bool chosen(const State& state, std::size_t track, int level);
// Whether a level can be clicked: the next one while there are points, or one chosen in the dialog.
bool canChoose(const State& state, std::size_t track, int level);
// Chooses a level (`checked`), or takes it and every level chosen above it back.
void choose(State& state, std::size_t track, int level, bool checked);

// Accept: puts the chosen perks and the points left in the neighbor's table. `given` is called after
// each perk is put in, with its number.
void accept(World& world, const Tables& tables, const State& state, const std::function<void(std::int16_t perk)>& given);

} // namespace business_perks
} // namespace ts2::sim
