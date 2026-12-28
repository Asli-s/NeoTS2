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
// Its other lines run at once under the same id, or wait in the queue under this one.
constexpr std::uint16_t kQueuedExtraLine = 0xFFFF;
// The line names its own queue icon (an object type and picture).
constexpr std::uint32_t kOwnIcon = 0x00400000;  // a flag bit, leakcheck: ok
constexpr std::uint32_t kNested = 0x8000;
constexpr std::uint32_t kRunsAtOnce = 0x4;
constexpr std::uint32_t kJoinable = 0x2;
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

bool hasIcon(const World& world, const QueuedInteraction& q) {
    constexpr std::uint32_t kNone = 0xFFFFFFFF;
    return (q.iconGuid != 0 && q.iconGuid != kNone) || world.find(q.icon()) != nullptr;
}

// Whether `sim` has room to queue `line`. A sub-interaction (flag 0x8000) needs a running interaction
// that takes them and fewer than 5 waiting. Any other line needs fewer than 7 waiting in the main
// queue, not counting those without an icon, or one of those less urgent than a menu choice.
bool queueHasRoom(CodeSource& code, const World* world, const SimObject& sim, const ttab::Interaction& line) {
    const bool nested = (line.flags & kNested) != 0;
    const auto waiting = std::count_if(sim.queue.begin(), sim.queue.end(), [&](const QueuedInteraction& q) {
        return q.nested == nested && (nested || world == nullptr || hasIcon(*world, q));
    });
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

namespace {

constexpr std::size_t kTreeTableOverrideField = 0x6B;

std::uint32_t overrideGroup(CodeSource& code, const SimObject& object, std::uint8_t kind) {
    return kind == 0 ? code.ownCodeGroup(object.group) : kind == 1 ? code.semiGlobalGroup(object.group) : kGlobalGroup;
}

ObjectInteractions overrideOf(CodeSource& code, const SimObject& object) {
    const auto value = static_cast<std::uint16_t>(object.data[kTreeTableOverrideField]);
    const auto instance = static_cast<std::uint8_t>(value & 0xFF);
    if (instance == 0) {
        return {};
    }
    const std::uint32_t group = overrideGroup(code, object, static_cast<std::uint8_t>(value >> 8));
    return {code.interactionTable(group, instance), group, instance};
}

} // namespace

bool overrideTreeTable(CodeSource& code, SimObject& object, std::uint8_t instance, std::uint8_t kind) {
    const auto before = overrideOf(code, object).table;
    std::shared_ptr<const ttab::InteractionTable> table;
    if (instance != 0) {
        table = code.interactionTable(overrideGroup(code, object, kind), instance);
    }
    object.data[kTreeTableOverrideField] = table ? static_cast<std::int16_t>(kind << 8 | instance) : std::int16_t{0};
    return table != before;
}

ObjectInteractions interactionsOf(CodeSource& code, const SimObject& object) {
    if (auto found = overrideOf(code, object); found.table) {
        return found;
    }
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
    const std::uint32_t own = code.ownCodeGroup(object.group);
    if (auto table = code.interactionTable(own, tableId)) {
        return {std::move(table), own, tableId};
    }
    const std::uint32_t semiGlobal = code.semiGlobalGroup(object.group);
    return {code.interactionTable(semiGlobal, tableId), semiGlobal, tableId};
}

bool takesSubInteractions(CodeSource& code, const World& world, const SimObject& sim) {
    const SimObject* object = sim.running ? world.find(sim.running->object) : nullptr;
    const auto table = object != nullptr ? interactionsOf(code, *object).table : nullptr;
    const ttab::Interaction* line = table ? ttab::find(*table, sim.running->index) : nullptr;
    return line != nullptr && (line->flags & kTakesSubInteractions) != 0;
}

std::optional<QueuedInteraction> queuedChoice(CodeSource& code, const World& world, const SimObject& object,
                                              const PieChoice& choice) {
    const auto found = interactionsOf(code, object);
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
    queued.nested = line != nullptr && (line->flags & kNested) != 0;
    if (line != nullptr) {
        queued.lineFlags = line->flags;
        queued.attenuationCode = line->attenuationCode;
        queued.lineAttenuation = line->attenuation;
    }
    if (choice.joined) {
        constexpr std::uint32_t kSubQueueFlags = kNested | kTakesSubInteractions;
        queued.joining = true;
        queued.partner = choice.joined->partner;
        queued.noIconObject = choice.joined->noIconObject;
        queued.nested = choice.joined->nested;
        queued.lineFlags = (queued.lineFlags & ~kSubQueueFlags) | (choice.joined->lineFlags & kSubQueueFlags);
    }
    queued.iconObject = choice.icon.object;
    queued.iconGuid = choice.icon.guid;
    queued.iconIndex = choice.icon.index;
    return queued;
}

bool runsAtOnce(CodeSource& code, const SimObject& object, const PieChoice& choice) {
    if (choice.interaction == kForceErrorLine) {
        return true;
    }
    const auto found = interactionsOf(code, object);
    const ttab::Interaction* line = found.table ? ttab::find(*found.table, choice.interaction) : nullptr;
    return line != nullptr && (line->flags & kRunsAtOnce) != 0;
}

RunResult runAtOnce(Vm& vm, CodeSource& code, World& world, SimObject& sim, SimObject& object, const PieChoice& choice) {
    const auto menu = pieMenu(vm, code, sim, object, {.debug = object.shiftClicked && world.testingCheats});
    const bool offered = std::any_of(menu.choices.begin(), menu.choices.end(), [&](const PieChoice& c) {
        return c.interaction == choice.interaction && c.tree == choice.tree && c.params == choice.params && c.disabled == OfferedAction::Disabled::No;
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
        sim.running->markedAutonomous = false;
    }
    const RunResult r = vm.runEvent(sim, queued->group, queued->action, part->id, queued->args, true);
    sim.personData[vm_detail::kPriorityPersonData] = priority;
    sim.personData[vm_detail::kInteractionAutonomousPersonData] = autonomous;
    // The tree can end the running interaction or start another, which keeps its own flag.
    if (running && sim.running && sim.running->object == running->object && sim.running->group == running->group &&
        sim.running->index == running->index && sim.running->action == running->action) {
        sim.running->markedAutonomous = running->markedAutonomous;
    }
    if (r.outcome != Outcome::True && r.outcome != Outcome::False && r.outcome != Outcome::Unsupported && r.outcome != Outcome::MissingCode) {
        sim.failedRun = FailedRun{(r.outcome == Outcome::Sleeping ? "an interaction run at once waited" : r.reason + " " + r.detail) + " in " +
                                  vm_detail::hex(r.group, 8) + " " + vm_detail::hex(r.instance, 4) + " at " + std::to_string(r.pc)};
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

namespace {

// Tests one line of a menu as `sim` and adds it, or the lines its check tree offers instead. `checked`
// is the object its check tree looks at and `args` the tree's params.
void offerLine(Vm& vm, CodeSource& code, SimObject& sim, const ObjectInteractions& found, const ttab::Interaction& line,
               const SimObject& object, std::int16_t checked, const std::array<std::int16_t, 4>& args, const PieMenuOptions& options,
               const std::optional<JoinedInteraction>& joined, PieMenu& menu) {
    sim.data[kHideInteraction] = 0;
    sim.data[kStopBaseInteraction] = 0;
    sim.data[kMenuIcons] = 0;
    sim.data[kMenuOrder] = 0;
    if (objectOffersNothing(object) || !mayOffer(line, sim, vm, options)) {
        return;
    }
    const bool nested = joined ? joined->nested : (line.flags & kNested) != 0;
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
        const RunResult r = vm.runCheck(sim, object.group, line.test, checked, args, line, offered, &icon);
        if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
            menu.problems.push_back("line " + std::to_string(line.stringIndex) + ": " + r.reason + " " + r.detail);
        }
        passed = r.outcome == Outcome::True;
    }
    if (options.allMenus) {
        passed = true;
        sim.data[kHideInteraction] = 0;
    }
    // A line the check tree offers choices from keeps no icons, as what the game gives them is not
    // known yet.
    const auto interaction = static_cast<std::uint16_t>(line.stringIndex);
    for (auto& o : offered) {
        menu.choices.push_back(PieChoice{std::move(o.name), interaction, o.params, o.disabled, 0, o.icon, 0, nested, 0, joined});
    }
    if (offered.empty() && passed && sim.data[kHideInteraction] == 0) {
        menu.choices.push_back(PieChoice{lineName(code, found.group, found.instance, line, object.group), interaction, {},
                                         OfferedAction::Disabled::No, sim.data[kMenuOrder], icon, 0, nested,
                                         static_cast<std::uint16_t>(sim.data[kMenuIcons]), joined});
    }
}

// The line for `sim` to join what `other` is doing (see pieMenu). Its check tree gets 1 in param 1 and
// `asked` in param 2. A joined interaction needs no room in the queue to be offered.
void offerJoin(Vm& vm, CodeSource& code, SimObject& sim, const SimObject& other, std::int16_t asked, PieMenuOptions options, PieMenu& menu) {
    const auto& running = other.running;
    const SimObject* object = running && !running->ownTree && vm.world() != nullptr ? vm.world()->find(running->object) : nullptr;
    const auto found = object != nullptr ? interactionsOf(code, *object) : ObjectInteractions{};
    const ttab::Interaction* doing = found.table ? ttab::find(*found.table, running->index) : nullptr;
    if (doing == nullptr || (doing->flags & kJoinable) == 0 || doing->joiningIndex < 0 || doing->joiningIndex > 0x7FFF) {
        return;
    }
    if (const ttab::Interaction* line = ttab::find(*found.table, static_cast<std::uint32_t>(doing->joiningIndex))) {
        options.debug = object->shiftClicked && vm.world()->testingCheats;
        offerLine(vm, code, sim, found, *line, *object, object->id, {0, 1, asked, 0}, options,
                  JoinedInteraction{sim.id, object->id, running->partner, running->noIconObject, running->nested, running->lineFlags}, menu);
    }
}

void offerCheats(Vm& vm, SimObject& object, PieMenu& menu) {
    const World* world = vm.world();
    if (world == nullptr || !object.isPerson()) {
        return;
    }
    const auto add = [&](const char* name, std::uint16_t line, std::uint16_t tree) {
        menu.choices.push_back(PieChoice{name, line, {}, OfferedAction::Disabled::No, 0, {}, tree});
    };
    if (world->menuCheats.ageSims) {
        add("Set Age/Toddler", kQueuedExtraLine, 0x2010);
        add("Set Age/Child", kQueuedExtraLine, 0x2011);
        add("Set Age/Teen", kQueuedExtraLine, 0x202A);
        add("Set Age/Adult", kQueuedExtraLine, 0x202B);
        add("Set Age/Elder", kQueuedExtraLine, 0x202C);
    }
    constexpr std::uint16_t kMayJoinFamily = 0x237E, kAddToFamily = 0x237F;
    if (world->menuCheats.addToFamily && vm.runEvent(object, object.group, kMayJoinFamily, object.id, {}, true).outcome == Outcome::True) {
        add("Add Sim to Family", kForceErrorLine, kAddToFamily);
    }
}

} // namespace

PieMenu pieMenu(Vm& vm, CodeSource& code, SimObject& sim, SimObject& object, const PieMenuOptions& options) {
    PieMenu menu;
    const auto found = interactionsOf(code, object);
    if (found.table == nullptr) {
        return menu;
    }

    // Each check tree starts with the temps the one before left. The Sim gets its own back at the end.
    const auto temps = sim.thread.temps;
    // The checks look at the part the interactions run on (see World::interactionPart), so either
    // half of a two-tile stereo offers what its lead's state allows.
    const std::int16_t checked = vm.world() != nullptr ? vm.world()->interactionPart(object) : object.id;
    for (const ttab::Interaction& line : found.table->interactions) {
        // Ids above 0x7FFF can't be named by scripts or the queue.
        if (line.stringIndex > 0x7FFF || !queueHasRoom(code, vm.world(), sim, line)) {
            continue;
        }
        offerLine(vm, code, sim, found, line, object, checked, {}, options, std::nullopt, menu);
        if (options.firstOnly && !menu.choices.empty()) {
            break;
        }
    }
    // A debug menu also offers "Force Error" (global tree "Interaction - Object Error"), which runs
    // "CT - Object Error" on the object to make it fail at a Break Point. It has no check and no line
    // of its own.
    if (options.debug && !(options.firstOnly && !menu.choices.empty())) {
        menu.choices.push_back(PieChoice{"Force Error", kForceErrorLine, {}, OfferedAction::Disabled::No, 0, {}, kForceErrorTree});
    }
    if (object.isPerson() && object.id != sim.id && !(options.firstOnly && !menu.choices.empty())) {
        const auto otherTemps = object.thread.temps;
        offerJoin(vm, code, object, sim, 0, options, menu);
        offerJoin(vm, code, sim, object, object.id, options, menu);
        object.thread.temps = otherTemps;
    }
    if (!(options.firstOnly && !menu.choices.empty())) {
        offerCheats(vm, object, menu);
    }
    sim.thread.temps = temps;
    std::stable_sort(menu.choices.begin(), menu.choices.end(), [](const PieChoice& a, const PieChoice& b) { return a.order > b.order; });
    return menu;
}

} // namespace ts2::sim
