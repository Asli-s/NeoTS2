#pragma once

#include "sim/code_source.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace ts2::sim {

class Vm;

// The rules of Free Time's "Choose Lifetime Aspiration Benefits" dialog. A Sim spends benefit points
// (person data 0xD9 earned, 0xDA spent) on four tracks of four benefits each: Needs, Work, its
// aspiration's and its secondary aspiration's. The first level of the fourth track is the choice of
// a secondary aspiration. Levels are bought one at a time from the bottom, and a level chosen in the
// dialog can be taken back until Accept. Its data is in the group of "Controller - LTA Superpowers".
namespace lifetime_benefits {

constexpr std::uint32_t kControllerGroup = 0x7FFA8F9F;
constexpr int kTracks = 4, kLevels = 4;
// The benefit index of the fourth track's first level while the Sim has no secondary aspiration.
constexpr int kChooseSecondary = 0x25;

// BCON 0x1019 "Reward Track Translation" (the benefit group of the Needs and Work tracks, then one per
// aspiration) and BCON 0x101A "Reward Costs" (by benefit index - 1).
struct Tables {
    std::vector<std::int16_t> translation, costs;
    bool hasCosts = false;  // BCON 0x101A was found
};
std::optional<Tables> loadTables(CodeSource& code);

// An aspiration flag's index: its highest bit among bits 0 to 8, -1 for none.
int aspirationIndex(int flags);

// The benefit at `level` (1 to 4, bottom up) of `track` (1 to 4): its 1-based line in STR# 0x95 and
// picture instance, or -1 for none. `primary` and `secondary` are aspiration indexes (-1 for none).
int benefitIndex(const Tables& tables, int track, int level, int primary, int secondary);

struct State {
    std::int16_t sim = 0, neighbor = 0;
    int points = 0;  // left to spend while the dialog is open
    std::array<int, kTracks + 1> saved{}, pending{};  // levels by track (index 0 unused)
    int primary = -1, secondary = -1;
    // Toddlers and children get neither aspiration track, nor does a Sim whose aspiration is Grow Up.
    bool toddler = false, child = false, growUp = false;
    bool aspirationTracksBlocked() const { return toddler || child || growUp; }
};

// The dialog's state for `sim` as it opens. None when it isn't a Sim with a neighbor record.
std::optional<State> load(World& world, std::int16_t sim);

// Points a benefit costs. With BCON 0x101A, a missing entry costs 0. Without it, every level costs 1.
int cost(const Tables& tables, int index);
// Whether a level is bought or chosen in the dialog.
bool chosen(const State& state, int track, int level);
// Whether a level's button can be clicked: the next level to buy, when the points cover it, or a
// level chosen in the dialog, which can be taken back.
bool canChoose(const State& state, const Tables& tables, int track, int level);
// A click on a level: chooses it (`checked`) or takes it and every level chosen above it back.
void choose(State& state, const Tables& tables, int track, int level, bool checked);

// The secondary aspiration chooser's Accept: person data 0x2E becomes the primary aspiration's flag
// with `flag` added, and "Token - Secondary Aspiration" (made when missing) keeps `flag` in value 0.
// The dialog's state takes the new index.
void setSecondary(World& world, State& state, int flag);
// Drops the secondary aspiration: its flag leaves person data 0x2E and the token's value 0 becomes -1.
void dropSecondary(World& world, State& state);
// A neighbor's secondary aspiration's flag, 0 for none.
int secondaryFlag(World& world, std::int16_t neighbor);
// Gives `person` the aspiration `flag` as the primary one and keeps the secondary one, unless they
// are the same: then that one is the primary and there is no secondary any more.
void setPrimary(World& world, SimObject& person, std::int16_t neighbor, int flag);

// Accept: every newly chosen benefit is given by "CT - GiveBenefits" (with the neighbor and the
// benefit), run on the first object whose object definition field 0x2A is 1. Without such an object
// no benefit is given. Either way the track levels are kept in the Sim's "Token - LTA Superpowers"
// (values 3 to 6), and the points not spent set person data 0xDA.
void accept(World& world, Vm& vm, CodeSource& code, const Tables& tables, const State& state);

} // namespace lifetime_benefits
} // namespace ts2::sim
