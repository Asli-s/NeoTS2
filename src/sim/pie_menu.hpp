#pragma once

#include "sim/code_source.hpp"
#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ts2::sim {

// What a join line is made from: the running interaction it joins.
struct JoinedInteraction {
    std::int16_t sim = 0;     // who joins
    std::int16_t object = 0;  // the interaction's object, which need not be the one clicked
    // The joining one is with the same Sim or object as the joined one (see QueuedInteraction::partner)
    // and waits in the same queue.
    std::int16_t partner = 0;
    bool noIconObject = false;
    bool nested = false;
    std::uint32_t lineFlags = 0;
};

// One line of a pie menu.
struct PieChoice {
    std::string name;  // '/' separates sub-menu levels
    std::uint16_t interaction = 0;  // the id (string index) of the interaction table line it runs
    std::array<std::int16_t, 4> params{};
    OfferedAction::Disabled disabled = OfferedAction::Disabled::No;
    std::int16_t order = 0;  // higher first
    InteractionIcon icon;    // its queue icon, as the line and its check tree left it
    // A line the game adds itself, outside the object's table: the global tree it runs. 0 for a table line.
    std::uint16_t tree = 0;
    bool nested = false;  // a sub-interaction (line flag 0x8000), which the menu marks with a ring icon
    // The menu's icons for it: object data 0x65 as its check tree left it, one icon per bit the pie
    // menu script names (kIcon0, kIcon1...).
    std::uint16_t iconFlags = 0;
    std::optional<JoinedInteraction> joined;  // set on a join line
    std::uint32_t object = 0;  // 0 for the one clicked
};

struct PieMenuOptions {
    bool debug = false;     // shift-click with testing cheats on: only the debug lines
    bool allMenus = false;  // the allMenus cheat: every line passes its check tree
    bool firstOnly = false; // stop at the first line offered (whether the object can be used)
};

struct PieMenu {
    std::vector<PieChoice> choices;
    std::vector<std::string> problems;  // check trees that stopped without an answer
};

// What `sim` may do with `object`, as the game's pie menu offers it: each line of the object's
// interaction table that passes the game's checks and its check tree, highest order first. A debug
// menu ends with the game's own "Force Error" line. "Dump Happy Log" is not offered
// yet. The menu cheats add their choices to a Sim's menu (see World::menuCheats).
// On another Sim, two join lines can follow. When `sim` is doing something joinable (line flag 0x2),
// the first has the other Sim join it. When the other Sim is, the second has `sim` join them. Each is
// the line the running line's joining index names, on the running interaction's own object.
PieMenu pieMenu(Vm& vm, CodeSource& code, SimObject& sim, SimObject& object, const PieMenuOptions& options = {});

// The checks the game gives a waiting interaction's line just before it starts, before its check
// tree: who may use it (age and species, visitors), whether `object` takes interactions (not burning,
// not turned off, and with `autonomy` its lockout, object data 0x19, at 0), parental control, and
// whether it is a debug line. Only debug lines start with `debugOnly` (not autonomy, a Shift-clicked
// object and testingCheatsEnabled on), and no debug line starts otherwise.
[[nodiscard]] bool mayStartLine(const ttab::Interaction& line, const SimObject& sim, const SimObject& object,
                                bool parentalControl, bool autonomy, bool debugOnly = false);

// The interaction table an object's menu comes from: its override (see overrideTreeTable), else the
// one its definition names (field 7), from the group of its own code (see CodeSource::ownCodeGroup),
// else its semi-global group. It is returned with the group it was found in and its instance (its
// texts are the TTAs of the same instance). A multi-tile part whose definition names 0xFFFF uses
// its master's.
struct ObjectInteractions {
    std::shared_ptr<const ttab::InteractionTable> table;
    std::uint32_t group = 0;
    std::uint16_t instance = 0;
};
ObjectInteractions interactionsOf(CodeSource& code, const SimObject& object);

// Gives the object interaction table `instance` in place of its definition's, as OverrideTreeTable
// does. `kind` picks the group: 0 its own code's, 1 its semi-global one, anything else the global
// group. Instance 0, or a table the group lacks, takes the override off. Object data 0x6B keeps it
// as kind << 8 | instance (0 for none), so it is saved with the object. Returns whether the table
// in use changed.
bool overrideTreeTable(CodeSource& code, SimObject& object, std::uint8_t instance, std::uint8_t kind);

// Whether `sim`'s running interaction lets sub-interactions (lines with flag 0x8000) wait and be
// offered: its line has flag 0x4000, as a bed's Relax has.
[[nodiscard]] bool takesSubInteractions(CodeSource& code, const World& world, const SimObject& sim);

// What a Sim queues for a choice of `object`'s menu, at the priority the game gives a menu choice.
// It runs on the part World::interactionPart gives. For a join line `object` is the one it names, and
// the Sim it names queues it.
[[nodiscard]] std::optional<QueuedInteraction> queuedChoice(CodeSource& code, const World& world, const SimObject& object,
                                                            const PieChoice& choice);

// Whether a choice of `object`'s menu runs at once when picked instead of waiting in the Sim's queue
// (interaction table flag 0x4, as the lights' Turn On and Turn Off have). Force Error and Add Sim to Family always do.
[[nodiscard]] bool runsAtOnce(CodeSource& code, const SimObject& object, const PieChoice& choice);

// Runs such a choice as the game does when it is picked: its line is checked again and dropped
// (False) when it is no longer offered. Otherwise its action tree runs to its end at once on top
// of whatever `sim` is doing, as `sim`, with the part as its stack object. Meanwhile person data
// 0x21 holds the choice's priority and the Sim counts as not autonomous (person data 0xA6 and its
// running interaction). Those and the Sim's temps are put back afterwards.
RunResult runAtOnce(Vm& vm, CodeSource& code, World& world, SimObject& sim, SimObject& object, const PieChoice& choice);

// The text of interaction `index` of `object`'s menu, as the pie menu shows it ("?" and the index
// when the object has no such line).
[[nodiscard]] std::string interactionName(CodeSource& code, const SimObject& object, std::uint16_t index);

} // namespace ts2::sim
