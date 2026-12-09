#include "sim/pie_menu.hpp"

#include "sim/vm_execution.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

// Interaction flags.
constexpr std::uint32_t kVisitorsMay = 0x1;
constexpr std::uint32_t kDebugOnly = 0x80;
// The game's own Force Error line: its id (-2, which no table line has) and its global tree.
constexpr std::uint16_t kForceErrorLine = 0xFFFE, kForceErrorTree = 0x02DA;
// The custom stations' line in the stereos' group: the action tree that starts one, and the check
// tree that offers a line per station the player has. Every shipped stereo but one leaves the line
// out of its own table, though the trees are there for all of them.
constexpr std::uint16_t kCustomStationTree = 0x205A, kCustomStationTest = 0x205B;
constexpr std::uint32_t kCustomStationFlags = 0x00000C50;  // as the one shipped line has them
constexpr std::uint32_t kCustomStationText = 23;           // "Custom Station Switch To" in that line's table
// The line names its own queue icon (an object type and picture).
constexpr std::uint32_t kOwnIcon = 0x00400000;  // a flag bit, leakcheck: ok
constexpr std::uint32_t kNested = 0x8000;
constexpr std::uint32_t kRunsAtOnce = 0x4;
constexpr std::uint32_t kHiddenByParentalControl = 0x20000;
// The flags naming who may use an interaction (see whoFlag).
constexpr std::uint32_t kWhoFlags = 0x3F013E51;

// Person data.
constexpr std::size_t kPersonType = 0x20;  // non-zero for visitors
constexpr std::size_t kAge = 0x3A;
constexpr std::size_t kYoungAdult = 0xAF;
constexpr std::size_t kSpecies = 0xBA;

// The Sim's object data the check tree answers in.
constexpr std::size_t kHideInteraction = 0x32;
constexpr std::size_t kStopBaseInteraction = 0x06;
constexpr std::size_t kMenuIcons = 0x65;  // the menu's icons for the line, one per bit
constexpr std::size_t kMenuOrder = 0x68;

// The object's object data that turn its menu off.
constexpr std::size_t kFlags = 0x08;
constexpr std::int16_t kBurning = 0x200;
constexpr std::size_t kPlacementFlags2 = 0x52;
constexpr std::int16_t kPlacementNoInteractions = 0x4;
constexpr std::size_t kDisableAllInteractions = 0x57;
constexpr std::size_t kLockout = 0x19;

constexpr std::size_t kParentalControlGlobal = 0x23;

// A Sim may queue a new interaction while fewer than this many wait, or one of them is less urgent
// than a menu choice. Sub-interactions wait in a queue of their own and count apart.
constexpr std::size_t kMaxQueued = 7;
constexpr std::size_t kMaxQueuedSub = 5;
constexpr std::int16_t kMenuPriority = 50;
constexpr std::uint32_t kTakesSubInteractions = 0x4000;

// The interaction flag for what `sim` is: its age and species.
std::uint32_t whoFlag(const SimObject& sim) {
    const auto& pd = sim.personData;
    const std::int16_t age = pd[kAge];
    switch (pd[kSpecies]) {
    case 0:
        if (age > 50) return 0x400;
        if (age > 18 || pd[kYoungAdult] != 0) return 0x40;
        if (age > 15) return 0x800;
        if (age > 2) return 0x10;
        if (age == 2) return 0x200;
        return 0x10000;
    case 1:
        return age > 50 ? 0x4000000 : age > 18 ? 0x1000 : 0x1000000;
    case 2:
        return age > 50 ? 0x20000000 : age > 18 ? 0x10000000 : 0x1000000;
    case 3:
        return age > 50 ? 0x8000000 : age > 18 ? 0x2000 : 0x2000000;
    default:
        return 0;
    }
}

bool objectOffersNothing(const SimObject& object) {
    return (object.data[kFlags] & kBurning) != 0 || object.data[kDisableAllInteractions] > 0 ||
           (object.data[kPlacementFlags2] & kPlacementNoInteractions) != 0;
}

// Whether `sim` has room to queue `line`. A sub-interaction (flag 0x8000) needs a running interaction
// that takes them and fewer than 5 waiting. Any other line needs fewer than 7 waiting in the main
// queue, or one of those less urgent than a menu choice.
bool queueHasRoom(CodeSource& code, const World* world, const SimObject& sim, const ttab::Interaction& line) {
    const bool nested = (line.flags & kNested) != 0;
    const auto waiting = std::count_if(sim.queue.begin(), sim.queue.end(), [&](const QueuedInteraction& q) { return q.nested == nested; });
    if (nested) {
        return world != nullptr && takesSubInteractions(code, *world, sim) && static_cast<std::size_t>(waiting) < kMaxQueuedSub;
    }
    return static_cast<std::size_t>(waiting) < kMaxQueued || std::any_of(sim.queue.begin(), sim.queue.end(), [](const QueuedInteraction& q) {
               return !q.nested && q.priority < kMenuPriority;
           });
}

// The checks before the check tree runs.
bool mayOffer(const ttab::Interaction& line, const SimObject& sim, const Vm& vm, const PieMenuOptions& options) {
    if ((whoFlag(sim) & line.flags & kWhoFlags) == 0) {
        return false;
    }
    if (sim.personData[kPersonType] != 0 && (line.flags & kVisitorsMay) == 0) {
        return false;
    }
    if (vm.globals[kParentalControlGlobal] != 0 && (line.flags & kHiddenByParentalControl) != 0) {
        return false;
    }
    return ((line.flags & kDebugOnly) != 0) == options.debug;
}

// The text of an interaction table line: from the table's pie-menu strings, else the name of its
// action tree, else "?" and the tree's number.
std::string lineName(CodeSource& code, std::uint32_t group, std::uint16_t table, const ttab::Interaction& line, std::uint32_t codeGroup) {
    if (auto text = code.interactionString(group, table, line.stringIndex); text && !text->empty()) {
        return *text;
    }
    const std::uint32_t treeGroup = line.action < 0x1000 ? kGlobalGroup : line.action < 0x2000 ? codeGroup : code.semiGlobalGroup(codeGroup);
    if (const auto tree = code.behavior(treeGroup, line.action); tree && !tree->name.empty()) {
        return tree->name;
    }
    return "?" + std::to_string(line.action);
}

bool startChecksPass(const ttab::Interaction& line, const SimObject& sim, const SimObject& object, bool parentalControl,
                     bool autonomy, bool debugOnly) {
    if ((whoFlag(sim) & line.flags & kWhoFlags) == 0 || (sim.personData[kPersonType] != 0 && (line.flags & kVisitorsMay) == 0)) {
        return false;
    }
    if (objectOffersNothing(object) || (autonomy && object.data[kLockout] > 0)) {
        return false;
    }
    return !(parentalControl && (line.flags & kHiddenByParentalControl) != 0) && ((line.flags & kDebugOnly) != 0) == debugOnly;
}

} // namespace

bool mayStartLine(const ttab::Interaction& line, const SimObject& sim, const SimObject& object, bool parentalControl,
                  bool autonomy, bool debugOnly) {
    return startChecksPass(line, sim, object, parentalControl, autonomy, debugOnly);
}

ObjectInteractions interactionsOf(CodeSource& code, const SimObject& object) {
    std::uint16_t tableId = object.definition.field(objd::field::kInteractionTableId);
    if (tableId == 0xFFFF) {
        const ObjectType* type = code.objectType(object.definition.guid());
        const ObjectType* master = type ? code.multiTileMaster(*type) : nullptr;
        tableId = master ? master->definition.field(objd::field::kInteractionTableId) : 0;
    }
    // Ids with the top bit set name no table (0xFFFF only redirects to the master once).
    if (tableId == 0 || tableId >= 0x8000) {
        return {};
    }
    if (auto table = code.interactionTable(object.group, tableId)) {
        return {std::move(table), object.group, tableId};
    }
    const std::uint32_t semiGlobal = code.semiGlobalGroup(object.group);
    return {code.interactionTable(semiGlobal, tableId), semiGlobal, tableId};
}

// The custom stations' line for a table that leaves it out (every shipped stereo but one does, though
// the group has its trees): the line the one table that has it carries, offered only when the player
// has stations, since its check tree asks the world for their names.
std::optional<ttab::Interaction> customStationLine(CodeSource& code, const World* world, const SimObject& object,
                                                   const ttab::InteractionTable& table) {
    if (world == nullptr || !world->customStationNames() || world->customStationNames()().empty()) {
        return std::nullopt;
    }
    const bool listed = std::any_of(table.interactions.begin(), table.interactions.end(),
                                    [](const ttab::Interaction& line) { return line.action == kCustomStationTree; });
    const std::uint32_t group = code.semiGlobalGroup(object.group);
    if (listed || code.behavior(group, kCustomStationTree) == nullptr || code.behavior(group, kCustomStationTest) == nullptr) {
        return std::nullopt;
    }
    ttab::Interaction line;
    line.action = kCustomStationTree;
    line.test = kCustomStationTest;
    line.flags = kCustomStationFlags;
    line.stringIndex = kCustomStationText;
    return line;
}

// The table an object offers, with the custom stations' line added for a stereo whose own table leaves
// it out. Both the menu and the choice taken from it must see the same lines.
ObjectInteractions interactionsWithCustomStations(CodeSource& code, const World* world, const SimObject& object) {
    ObjectInteractions found = interactionsOf(code, object);
    if (found.table != nullptr) {
        if (auto line = customStationLine(code, world, object, *found.table)) {
            auto copy = std::make_shared<ttab::InteractionTable>(*found.table);
            copy->interactions.push_back(std::move(*line));
            found.table = std::move(copy);
        }
    }
    return found;
}

bool takesSubInteractions(CodeSource& code, const World& world, const SimObject& sim) {
    const SimObject* object = sim.running ? world.find(sim.running->object) : nullptr;
    const auto table = object != nullptr ? interactionsOf(code, *object).table : nullptr;
    const ttab::Interaction* line = table ? ttab::find(*table, sim.running->index) : nullptr;
    return line != nullptr && (line->flags & kTakesSubInteractions) != 0;
}

std::optional<QueuedInteraction> queuedChoice(CodeSource& code, const World& world, const SimObject& object,
                                              const PieChoice& choice) {
    const auto found = interactionsWithCustomStations(code, &world, object);
    const ttab::Interaction* line = found.table ? ttab::find(*found.table, choice.interaction) : nullptr;
    if (line == nullptr && choice.tree == 0) {
        return std::nullopt;
    }
    const SimObject* part = world.find(world.interactionPart(object));
    if (part == nullptr) {
        part = &object;
    }
    QueuedInteraction queued;
    queued.object = part->id;
    queued.group = part->group;
    queued.index = choice.interaction;
    queued.action = line != nullptr ? line->action : choice.tree;
    queued.priority = kMenuPriority;
    queued.args = choice.params;
    queued.source = QueuedInteraction::Source::Player;
    queued.name = choice.name;
    // Line flag 0x8000 shows it nested in the queue.
    queued.nested = line != nullptr && (line->flags & 0x8000) != 0;
    if (line != nullptr) {
        queued.lineFlags = line->flags;
        queued.attenuationCode = line->attenuationCode;
        queued.lineAttenuation = line->attenuation;
    }
    queued.iconObject = choice.icon.object;
    queued.iconGuid = choice.icon.guid;
    queued.iconIndex = choice.icon.index;
    return queued;
}

bool runsAtOnce(CodeSource& code, const SimObject& object, const PieChoice& choice) {
    const auto found = interactionsOf(code, object);
    const ttab::Interaction* line = found.table ? ttab::find(*found.table, choice.interaction) : nullptr;
    return line != nullptr && (line->flags & kRunsAtOnce) != 0;
}

RunResult runAtOnce(Vm& vm, CodeSource& code, World& world, SimObject& sim, SimObject& object, const PieChoice& choice) {
    const auto menu = pieMenu(vm, code, sim, object, {.debug = object.shiftClicked && world.testingCheats});
    const bool offered = std::any_of(menu.choices.begin(), menu.choices.end(), [&](const PieChoice& c) {
        return c.interaction == choice.interaction && c.params == choice.params && c.disabled == OfferedAction::Disabled::No;
    });
    const auto queued = offered ? queuedChoice(code, world, object, choice) : std::nullopt;
    SimObject* part = queued ? world.find(queued->object) : nullptr;
    if (part == nullptr) {
        return {Outcome::False};
    }
    const std::int16_t priority = sim.personData[vm_detail::kPriorityPersonData];
    const std::int16_t autonomous = sim.personData[vm_detail::kInteractionAutonomousPersonData];
    const Boxed<QueuedInteraction> running = sim.running;
    sim.personData[vm_detail::kPriorityPersonData] = queued->priority;
    sim.personData[vm_detail::kInteractionAutonomousPersonData] = 0;
    if (sim.running) {
        sim.running->autonomous = false;
        sim.running->markedAutonomous = false;
    }
    const RunResult r = vm.runEvent(sim, queued->group, queued->action, part->id, queued->args, true);
    sim.personData[vm_detail::kPriorityPersonData] = priority;
    sim.personData[vm_detail::kInteractionAutonomousPersonData] = autonomous;
    // The tree can end the running interaction or start another, which keeps its own flag.
    if (running && sim.running && sim.running->object == running->object && sim.running->group == running->group &&
        sim.running->index == running->index && sim.running->action == running->action) {
        sim.running->autonomous = running->autonomous;
        sim.running->markedAutonomous = running->markedAutonomous;
    }
    return r;
}

std::string interactionName(CodeSource& code, const SimObject& object, std::uint16_t index) {
    const auto [table, tableGroup, tableId] = interactionsOf(code, object);
    const ttab::Interaction* line = table ? ttab::find(*table, index) : nullptr;
    if (line == nullptr) {
        return "?" + std::to_string(index);
    }
    return lineName(code, tableGroup, tableId, *line, object.group);
}

PieMenu pieMenu(Vm& vm, CodeSource& code, SimObject& sim, SimObject& object, const PieMenuOptions& options) {
    PieMenu menu;
    const auto interactions = interactionsWithCustomStations(code, vm.world(), object);
    const ttab::InteractionTable* table = interactions.table.get();
    const std::uint32_t tableGroup = interactions.group;
    const std::uint16_t tableId = interactions.instance;
    if (table == nullptr || objectOffersNothing(object)) {
        return menu;
    }

    // Each check tree starts with the temps the one before left. The Sim gets its own back at the end.
    const auto temps = sim.thread.temps;
    // The checks look at the part the interactions run on (see World::interactionPart), so either
    // half of a two-tile stereo offers what its lead's state allows.
    const std::int16_t checked = vm.world() != nullptr ? vm.world()->interactionPart(object) : object.id;
    for (std::size_t i = 0; i < table->interactions.size(); ++i) {
        const ttab::Interaction& line = table->interactions[i];
        // Ids above 0x7FFF can't be named by scripts or the queue.
        if (line.stringIndex > 0x7FFF || !queueHasRoom(code, vm.world(), sim, line)) {
            continue;
        }
        sim.data[kHideInteraction] = 0;
        sim.data[kStopBaseInteraction] = 0;
        sim.data[kMenuIcons] = 0;
        sim.data[kMenuOrder] = 0;
        if (!mayOffer(line, sim, vm, options)) {
            continue;
        }
        std::vector<OfferedAction> offered;
        bool passed = true;
        // The line's queue icon: the object, or the object type it names with flag 0x400000, as
        // its check tree leaves it (a line the tree offers keeps it as it was then).
        InteractionIcon icon;
        if (line.flags & kOwnIcon) {
            icon.guid = line.iconGuid;
            icon.index = line.iconIndex;
        }
        if (line.test != 0) {
            const RunResult r = vm.runCheck(sim, object.group, line.test, checked, std::array<std::int16_t, 4>{}, line, offered, &icon);
            if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
                menu.problems.push_back("line " + std::to_string(i) + ": " + r.reason + " " + r.detail);
            }
            passed = r.outcome == Outcome::True;
        }
        if (options.allMenus) {
            passed = true;
            sim.data[kHideInteraction] = 0;
        }
        // A line the check tree offers choices from keeps no icons, as what the game gives them is not
        // known yet.
        for (auto& o : offered) {
            menu.choices.push_back(PieChoice{std::move(o.name), static_cast<std::uint16_t>(line.stringIndex), o.params, o.disabled, 0, o.icon});
            menu.choices.back().nested = (line.flags & kNested) != 0;
        }
        if (offered.empty() && passed && sim.data[kHideInteraction] == 0) {
            const std::string name = lineName(code, tableGroup, tableId, line, object.group);
            menu.choices.push_back(PieChoice{name, static_cast<std::uint16_t>(line.stringIndex), {}, OfferedAction::Disabled::No,
                                             sim.data[kMenuOrder], icon});
            menu.choices.back().nested = (line.flags & kNested) != 0;
            menu.choices.back().iconFlags = static_cast<std::uint16_t>(sim.data[kMenuIcons]);
        }
        if (options.firstOnly && !menu.choices.empty()) {
            break;
        }
    }
    sim.thread.temps = temps;
    // A debug menu also offers "Force Error" (global tree "Interaction - Object Error"), which runs
    // "CT - Object Error" on the object to make it fail at a Break Point. It has no check and no line
    // of its own.
    if (options.debug && !(options.firstOnly && !menu.choices.empty())) {
        menu.choices.push_back(PieChoice{"Force Error", kForceErrorLine, {}, OfferedAction::Disabled::No, 0, {}, kForceErrorTree});
    }
    std::stable_sort(menu.choices.begin(), menu.choices.end(), [](const PieChoice& a, const PieChoice& b) { return a.order > b.order; });
    return menu;
}

} // namespace ts2::sim
