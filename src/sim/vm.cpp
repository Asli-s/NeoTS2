#include "sim/vm.hpp"
#include "sim/vm_execution.hpp"
#include "diag/log.hpp"
#include "sim/forget_object.hpp"
#include "sim/linked_interactions.hpp"
#include "sim/look_at.hpp"
#include "sim/lot_world.hpp"
#include "sim/simulator_ids.hpp"
#include "sim/want_refill.hpp"

#include <format>

namespace ts2::sim {

namespace vm_detail {

// BUGFIX: to learn when a neighbor in an apartment building should sleep, the original asks the job object
// for the Sim's job level, which is an error and starts the residents' controller over each time. The level
// is the Sim's, whose id is the tree's first param.
const SimObject* Execution::apartmentResident(std::uint8_t owner, std::uint16_t data, const Frame& f) {
    constexpr std::uint32_t kApartmentResidents = 0x7F5B142F;
    constexpr std::uint16_t kJobLevel = 0x39;
    if (f.codeOwner != kApartmentResidents || owner != owner::kStackObjectPersonData || data != kJobLevel || f.params.empty()) {
        return nullptr;
    }
    const SimObject* asked = world().find(stackObject());
    const SimObject* sim = world().find(f.params[0]);
    return asked != nullptr && !asked->isPerson() && sim != nullptr && sim->isPerson() ? sim : nullptr;
}

// BUGFIX: "Interaction - View" asks the art piece for its hobby and has a tree of its own, the arts, for
// pieces that don't say. "Painting - Animated - Country Rapids" is made with the lamps' shared trees, so
// the original finds neither and goes on with whatever number was left in temp 0. The view line's own
// tree answers for it here.
static bool asksArtForItsHobby(const Frame& f, std::string_view name) {
    constexpr std::uint32_t kArtTrees = 0x7F18E0F0;
    constexpr std::uint16_t kView = 0x2001;
    return f.group == kArtTrees && f.instance == kView && name == "CT - View - Enthusiasm in T0";
}

// Run Tree by Name. Byte 4 is the name's entry in string table 0x12F, from 1 (plus 0x100 with flag
// 0x40), in the global table (flag 0x01), the code owner's semi-global one (0x02) or its own.
// Mode (byte 5) 0 and 1 run the tree to its end at once, as me or as the stack object (see
// runAtOnce), and 2 pushes it onto my stack as an action. These look in the running tree's group.
// Mode 3 runs a tree of the object type whose GUID is in temps 0 (low) and 1 (high), with the stack
// object (or me, without one) as stack object. The group's semi-global group comes next (unless
// flag 0x08), then the global one (unless 0x04).
std::optional<Execution::NamedCall> Execution::namedTree(const bhav::Instruction& in, Frame& f) {
    const auto& o = in.operands;
    const std::uint8_t mode = o[5];
    if (mode > kRunTypeTreeFromTemps) {
        throw Stop{Outcome::Error, "bad parameter to call named tree", hex(mode, 2)};
    }
    const std::uint8_t flags = o[2];
    const std::size_t nameNumber = o[4] | ((flags & 0x40) ? 0x100 : 0);
    if (nameNumber == 0) {
        return std::nullopt;
    }
    const std::size_t nameIndex = nameNumber - 1;
    std::uint32_t treeGroup = 0;
    std::optional<std::int16_t> frameStackObject;
    if (mode == kRunTypeTreeFromTemps) {
        const std::uint32_t guid = static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[0])) |
                                   static_cast<std::uint32_t>(static_cast<std::uint16_t>(thread_.temps[1])) << 16;
        const ObjectType* type = code_.objectType(guid);
        if (type == nullptr) {
            throw Stop{Outcome::Error, "you sent me a crappy GUID, please fix it", hex(guid, 8)};
        }
        treeGroup = type->group;
        frameStackObject = world().findIncludingRemoved(stackObject()) != nullptr ? stackObject() : me().id;
    } else {
        treeGroup = stackData().group;
    }
    // The names: the global table, the code owner's semi-global one (flag 0x02) or the code owner's own.
    const std::uint32_t tableGroup = (flags & 0x01) ? kGlobalGroup
                                   : (flags & 0x02) ? code_.semiGlobalGroup(f.codeOwner)
                                                    : ownTexts(f);
    auto name = code_.dataName(tableGroup, kTreeNameTable, nameIndex);
    if (!name || name->empty()) {
        return std::nullopt;
    }

    NamedCall call;
    call.stackObject = frameStackObject;
    const std::array<std::uint32_t, 4> groups{treeGroup, code_.semiGlobalGroup(treeGroup), kGlobalGroup, f.group};
    const std::array<bool, 4> searched{true, (flags & 0x08) == 0, (flags & 0x04) == 0, asksArtForItsHobby(f, *name)};
    for (std::size_t i = 0; i < groups.size(); ++i) {
        const std::uint32_t group = groups[i];
        if (!searched[i]) {
            continue;
        }
        if (const auto instance = code_.behaviorByName(group, *name)) {
            call.group = group;
            call.instance = *instance;
            call.code = code_.behavior(group, *instance);
            break;
        }
    }
    if (!call.code) {
        return std::nullopt;
    }
    call.codeOwner = treeGroup;

    // The new frame takes as many of these as the tree has params (the frame push copies them).
    if (flags & 0x20) {
        call.args.assign(f.params.begin(), f.params.end());
    } else if (flags & 0x10) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto data = static_cast<std::uint16_t>(o[7 + 3 * i] | o[8 + 3 * i] << 8);
            const SimObject* resident = apartmentResident(o[6 + 3 * i], data, f);
            call.args[i] = resident != nullptr ? resident->personData[data] : read(o[6 + 3 * i], data, f);
        }
    } else {
        // Without either flag the called tree's params are the temps of the object it runs on, my
        // running temps when that is me.
        const bool onOther = mode == kRunInStackObjectsStack && &stackData() != &me();
        const auto& temps = onOther ? stackData().thread.temps : thread_.temps;
        call.args.assign(temps.begin(), temps.end());
    }
    if (mode == kRunInMyStack || mode == kRunInStackObjectsStack) {
        call.atOnce = true;
        call.onStackObject = mode == kRunInStackObjectsStack;
        call.stackObject = stackObject();
    }
    return call;
}

bool Execution::primitive(const bhav::Instruction& in, Frame& f) {
    switch (in.opcode) {
    case bhav::kExpressionOpcode: return expression(in, f);
    case kSetToNextOpcode:        return setToNext(in, f);
    case kSetMotiveChangeOpcode:  return setMotiveChange(in, f);
    case kWantSatisfyOpcode:      return wantSatisfy(in, f);
    case kOnTimerOpcode:          return onTimer(in, f);
    case kCinematicOpcode:        return cinematic(in, f);
    case kMessageOpcode:          return message(in, f);
    case kGetDirectionToOpcode:   return getDirectionTo(in, f);
    case kGetDistanceToOpcode:    return getDistanceTo(in, f);
    case kPushInteractionOpcode:  return pushInteraction(in, f);
    case kAlterBudgetOpcode:      return alterBudget(in, f);
    case kActionStringOpcode:     return actionString(in, f);
    case kManageInventoryOpcode:  return manageInventory(in, f);
    case kLuaScriptOpcode:        return luaScript(in, f);
    case kTestObjectTypeOpcode:   return testObjectType(in, f);
    case kNotifyOutOfIdleOpcode:  return notifyOutOfIdle();
    case kRandomNumberOpcode:     return randomNumber(in, f);
    case kGenericSimsCallOpcode:  return genericSimsCall(in);
    case kCreateObjectOpcode:     return createObject(in, f);
    case kRelationshipOpcode:     return relationship(in, f);
    case kRemoveObjectOpcode:     return removeObject(in);
    case kBreakPointOpcode:       return breakPoint(in, f);
    case kFindLocationForOpcode:  return findLocationFor(in, f);
    case kSnapOpcode:             return snap(in, f);
    case kSnapIntoOpcode:         return snapInto(in, f);
    case kArrayOperationOpcode:   return arrayOperation(in, f);
    case kRefreshOpcode:          return refresh(in);
    case kFindWorstMotivesOpcode: return findWorstMotives(in);
    case kTestSimInteractingWithOpcode: return testSimInteractingWith();
    case kFollowSimOpcode:        return followSim();
    case kSoundEventOpcode:       return soundEvent(in, f);
    case kRayTraceOpcode:         return rayTrace(in, f);
    case kUiEffectOpcode:         return uiEffect(in, f);
    case kChangeOutfitOpcode:     return changeOutfit(in, f);
    case kAgeOpcode:              return age(in);
    case kFindBestObjectOpcode:   return findBestObject(in, f);
    case kFindBestInteractionOpcode: return findBestInteraction(in);
    case kChangeLightOpcode:      return changeLight(in, f);
    case kAnimateOverlayOpcode:   return animateOverlay(in, f);
    case kAnimateStopOpcode:      return animateStop(in, f);
    case kAnimateObjectOpcode:    return animateObject(in, f);
    case kLookAtOpcode:           return lookAt(in, f);
    case kAssignLocomotionOpcode: return assignLocomotion(in, f);
    case kEffectOpcode:           return effectStopStart(in, f);
    // This stops all of an object's sounds: its own, or with a nonzero u16 the stack object's, and
    // carries on at once.
    case kStopAllSoundsOpcode: {
        const std::int16_t source = in.operands[0] != 0 || in.operands[1] != 0 ? stackObject() : me().id;
        if (const auto& stop = world().soundStopAll(); stop && world().find(source) != nullptr) {
            stop(source);
        }
        return true;
    }
    // Debug only does something with the game's debug (cheat) setting on: console commands.
    case kDebugOpcode:
    case kAlwaysTrueOpcode:
        return true;
    // The game has no other primitives.
    default:
        throw Stop{Outcome::Error, "primitive not supported for this type of object", hex(in.opcode, 4)};
    }
}

// The arguments of a tree call. Byte 12 picks the form in trees of format 0x8003 and later (0xFF
// picks neither): bit 0 four (owner, 16-bit data) pairs, else bit 1 the caller's own params. A call
// saved before node version 1 only has bit 0 left (see bhav::upgradeOperands).
// Otherwise they are bytes 0-15 as eight numbers. Bytes 0-7 all 0xFF mean no arguments (zeros)
// in the first two forms and the temps in the last. Only the callee's argument count is passed.
std::array<std::int16_t, 8> Execution::callArgs(const bhav::Instruction& in, Frame& f,
                                     std::size_t calleeArgCount) {
    const auto& o = in.operands;
    const std::size_t count = std::min<std::size_t>(calleeArgCount, 8);
    const bool noArgs = std::all_of(o.begin(), o.begin() + 8, [](std::uint8_t v) { return v == 0xFF; });
    const bool flagged = f.code->format >= 0x8003 && o[12] != 0xFF;
    std::array<std::int16_t, 8> args{};
    if (flagged && (o[12] & 0x01) != 0) {
        for (std::size_t i = 0; !noArgs && i < std::min<std::size_t>(count, 4); ++i) {
            const auto data = static_cast<std::uint16_t>(o[i * 3 + 1] | o[i * 3 + 2] << 8);
            args[i] = read(o[i * 3], data, f);
        }
    } else if (flagged && (o[12] & 0x02) != 0) {
        for (std::size_t i = 0; !noArgs && i < std::min(count, f.params.size()); ++i) {
            args[i] = f.params[i];
        }
    } else if (noArgs) {
        std::copy_n(thread_.temps.begin(), std::min(count, thread_.temps.size()), args.begin());
    } else {
        for (std::size_t i = 0; i < count; ++i) {
            args[i] = static_cast<std::int16_t>(o[i * 2] | o[i * 2 + 1] << 8);
        }
    }
    return args;
}

} // namespace vm_detail

using namespace vm_detail;

namespace {

// Counts a run started by a primitive as nested while it lasts, however it ends.
class NestedRun {
public:
    explicit NestedRun(int& runs) : runs_(runs) { ++runs_; }
    ~NestedRun() { --runs_; }
    NestedRun(const NestedRun&) = delete;
    NestedRun& operator=(const NestedRun&) = delete;

private:
    int& runs_;
};

RunResult tooManyNestedChecks() {
    RunResult r;
    r.outcome = Outcome::DepthLimit;
    r.reason = "too many nested check trees";
    return r;
}

// Each frame's tree and node from the bottom up. A deep stack keeps only its first and last
// kShownCalls frames, and a loop shows in the last ones.
std::string callChain(const std::vector<Frame>& frames) {
    constexpr std::size_t kShownCalls = 12;
    const bool cut = frames.size() > 2 * kShownCalls;
    std::string text;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        if (cut && i == kShownCalls) {
            text += " > (" + std::to_string(frames.size() - 2 * kShownCalls) + " more)";
            i = frames.size() - kShownCalls;
        }
        if (!text.empty()) {
            text += " > ";
        }
        text += frames[i].code ? frames[i].code->name : "?";
        text += " at " + std::to_string(frames[i].pc);
    }
    return text;
}

} // namespace

const char* outcomeName(Outcome outcome) {
    switch (outcome) {
    case Outcome::True:        return "returned true";
    case Outcome::False:       return "returned false";
    case Outcome::Error:       return "error";
    case Outcome::Unsupported: return "unsupported";
    case Outcome::StepLimit:   return "step limit";
    case Outcome::DepthLimit:  return "depth limit";
    case Outcome::MissingCode: return "missing code";
    case Outcome::Sleeping:    return "sleeping";
    case Outcome::MeRemoved:   return "me was removed";
    }
    return "?";
}

Vm::Vm(CodeSource& code, Limits limits, World* world)
    : code_(code), limits_(limits), world_(world) {}

RunResult Vm::run(ThreadState& thread, std::uint32_t objectGroup, std::uint16_t entry,
                  std::span<const std::int16_t> args) {
    return execute(thread, objectGroup, nullptr, &entry, args);
}

RunResult Vm::run(SimObject& me, std::uint16_t entry, std::span<const std::int16_t> args) {
    return execute(me.thread, me.group, &me, &entry, args);
}

RunResult Vm::run(SimObject& me, std::uint32_t codeGroup, std::uint16_t entry,
                  std::span<const std::int16_t> args) {
    return execute(me.thread, codeGroup, &me, &entry, args);
}

bool Vm::hasTree(std::uint32_t codeGroup, std::uint16_t tree) {
    const std::uint32_t group = tree < 0x1000 ? kGlobalGroup : tree < 0x2000 ? codeGroup : code_.semiGlobalGroup(codeGroup);
    return code_.behavior(group, tree) != nullptr;
}

namespace {

// Gives a run its own step count from 0 and puts the caller's count back after, however the run ends.
struct OwnStepCount {
    std::size_t& steps;
    std::size_t outer;
    explicit OwnStepCount(std::size_t& count) : steps(count), outer(std::exchange(count, 0)) {}
    OwnStepCount(const OwnStepCount&) = delete;
    OwnStepCount& operator=(const OwnStepCount&) = delete;
    ~OwnStepCount() { steps = outer; }
};

// For an object whose run at once failed earlier, which runs nothing more until it is reset.
RunResult refusedRun() {
    RunResult refused;
    refused.outcome = Outcome::False;
    return refused;
}

}  // namespace

// A tree run at once that fails or waits leaves its object in error until its next turn. A primitive the
// engine doesn't run yet is our gap, not the object's error. When the tree itself doesn't exist, the run is
// only false.
void Vm::noteFailedAtOnce(SimObject& object, RunResult& r, std::string_view kind, std::int16_t stackObject) {
    if (r.outcome == Outcome::MissingCode && r.group == 0) {
        constexpr std::size_t kMostTold = 32;
        if (missingTrees_.size() < kMostTold && missingTrees_.insert(r.detail).second) {
            diag::warning(std::format("simulation: {} ({}) has no tree {} to run as {}, with object {}", object.definition.name, object.id, r.detail, kind, stackObject));
        }
        r.outcome = Outcome::False;
        return;
    }
    const bool failed = r.outcome == Outcome::Error || r.outcome == Outcome::StepLimit || r.outcome == Outcome::DepthLimit ||
                        r.outcome == Outcome::MissingCode || r.outcome == Outcome::Sleeping;
    if (failed && !object.failedRun) {
        const std::string why = r.outcome == Outcome::Sleeping ? kCheckTreeBlocked : r.detail.empty() ? r.reason : r.reason + " " + r.detail;
        object.failedRun = FailedRun{why, false, r.group, r.instance, r.pc};
    }
}

RunResult Vm::runOnce(SimObject& me, std::uint32_t codeGroup, std::uint16_t tree, std::span<const std::int16_t> args) {
    ThreadState scratch;
    scratch.codeGroup = codeGroup;
    RunResult r = execute(scratch, codeGroup, &me, &tree, args);
    noteFailedAtOnce(me, r, "an object function", 0);
    return r;
}

RunResult Vm::runEvent(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                       std::span<const std::int16_t> args, bool keepTemps) {
    if (me.failedRun) {
        return refusedRun();
    }
    ThreadState event;
    event.temps = me.thread.temps;
    event.stackObjectId = stackObject;
    event.codeGroup = codeOwner;
    const OwnStepCount own(stepsUsed_);
    RunResult r = execute(event, codeOwner, &me, &tree, args);
    if (!keepTemps) {
        me.thread.temps = event.temps;
    }
    noteFailedAtOnce(me, r, "an event", stackObject);
    return r;
}

RunResult Vm::runCheck(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                       std::span<const std::int16_t> args, const ttab::Interaction& line, std::vector<OfferedAction>& offered,
                       InteractionIcon* icon) {
    testedLine_ = line;
    if (me.failedRun) {
        return refusedRun();
    }
    const OwnStepCount own(stepsUsed_);
    ThreadState check;
    check.temps = me.thread.temps;
    check.stackObjectId = stackObject;
    check.codeGroup = codeOwner;
    struct Restore {
        std::vector<OfferedAction>*& sink;
        std::vector<OfferedAction>* before;
        InteractionIcon*& iconSink;
        InteractionIcon* iconBefore;
        ~Restore() {
            sink = before;
            iconSink = iconBefore;
        }
    } restore{offered_, offered_, candidateIcon_, candidateIcon_};
    offered_ = icon != nullptr ? &offered : nullptr;
    candidateIcon_ = icon;
    RunResult r = execute(check, codeOwner, &me, &tree, args);
    r.steps = stepsUsed_;
    releaseWaiting(check);
    me.thread.temps = check.temps;
    noteFailedAtOnce(me, r, "a check", stackObject);
    return r;
}

RunResult Vm::resume(SimObject& me) {
    return execute(me.thread, me.thread.codeGroup, &me, nullptr, {});
}

RunResult Vm::resume(ThreadState& thread, std::uint32_t objectGroup) {
    return execute(thread, objectGroup, nullptr, nullptr, {});
}

namespace {

// Keeps a run's failure as the object's own.
void noteFailure(SimObject& object, const RunResult& r) {
    if (r.outcome != Outcome::True && r.outcome != Outcome::False && r.outcome != Outcome::Sleeping && !object.failedRun) {
        object.failedRun = FailedRun{r.detail.empty() ? r.reason : r.reason + " " + r.detail, r.outcome == Outcome::Unsupported, r.group, r.instance, r.pc};
    }
}

} // namespace

// The game gives a new object the reset an object gets when it loads with a changed type: data from
// its OBJD, Main at the top of its stack, then (unless it is a multi-tile part) Init and the two
// placement fields. Its Main then runs until it first waits. Failures are reported as the object's.
// Init and Main each count their own steps, as the new object's own runs, so a new Sim's long Init
// doesn't use up the step limit of the tree that made it.
void Vm::startCreated(SimObject& created, const ObjectType& type) {
    if (nestedRuns_ >= kMaxNestedRuns) {
        throw Stop{Outcome::DepthLimit, "too many nested runs", "creating an object"};
    }
    const NestedRun counted(nestedRuns_);

    if (created.isPerson() && world_ != nullptr) {
        resetPersonData(created, type);
    }
    resetCreated(created, type);
    markVisitor(created);
    if (created.thread.isRunning()) {
        const OwnStepCount own(stepsUsed_);
        noteFailure(created, resume(created));
    }
}

// A new Sim is the neighbor of its GUID. It gets that neighbor's person data and id before Init
// runs, which reads them.
void Vm::resetPersonData(SimObject& sim, const ObjectType& type) {
    // Greet Status (0x22), Person Type (0x20), and 0x23 and 0x58, not known yet, outlast a Sim started over.
    static constexpr std::array<std::size_t, 4> kKept{0x20, 0x22, 0x23, 0x58};
    for (std::size_t i = 0; i < kNeighborPersonDataCount; ++i) {
        if (std::ranges::find(kKept, i) == kKept.end()) {
            sim.personData[i] = 0;
        }
    }
    sim.personData[kLookStatePersonData] = static_cast<std::int16_t>(kLookNone);
    // How fast its motives fall, which only a Sim without a neighbor keeps.
    struct Decay {
        std::size_t field;
        std::int16_t rate;
    };
    constexpr std::array<Decay, 10> kDecay{{{0x5D, -400}, {0x5E, -30}, {0x5F, -200}, {0x60, -200}, {0x61, -100},
                                            {0x62, -50}, {0x63, -100}, {0x64, -30}, {0x65, -100}, {0x6A, -30}}};
    for (const auto& [field, rate] : kDecay) {
        sim.personData[field] = rate;
    }
    const std::int16_t neighbor = world_->neighborIdWithGuid(type.definition.guid());
    if (neighbor == 0) {
        // It becomes a new neighbor, an adult, and takes nothing else from it.
        constexpr std::size_t kNeighborIdPersonData = 0x1F;
        if (const auto made = addTypeNeighbor(*world_, type.definition.guid())) {
            sim.personData[kLifeStagePersonData] = kTypeNeighborLifeStage;
            sim.personData[kNeighborIdPersonData] = *made;
        }
        return;
    }
    const auto* data = world_->livePersonData(neighbor);
    if (data == nullptr) {
        return;
    }
    takeNeighborPersonData(sim, neighbor, *data);
    loadSimWants({*world_, code_, *this, gameEdition(globals)}, sim);
}

void Vm::resetCreated(SimObject& created, const ObjectType& type) {
    constexpr std::uint16_t kInit = 0;  // OBJf entry
    resetObject(created, type, code_);
    if (!isMultiTilePart(type)) {
        const auto* functions = code_.objectFunctions(type);
        if (functions != nullptr && kInit < functions->size() && (*functions)[kInit].action != 0 &&
            hasTree(type.group, (*functions)[kInit].action)) {
            const OwnStepCount own(stepsUsed_);
            // Init runs to its end at once. One that waits is the new object's own error (the game's
            // 0x451), which it shows or is reset for on its next turn.
            noteFailure(created, runOnce(created, type.group, (*functions)[kInit].action));
        }
        finishSingleTileReset(created, type);
    }
}

// The game tells the lot's household of every object it makes, and the household makes a new Sim of
// Person Type 0 (person data 0x20) a visitor (1), unless it is one of the household's Sims. A
// visitor passes outside doors only once greeted. Create a Sim's backdrop makes no visitors. Loading
// a lot gives the household's own Sims 0 again, and until then they are kept at 0 here.
void Vm::markVisitor(SimObject& created) {
    constexpr std::size_t kPersonTypePersonData = 0x20;
    constexpr std::int16_t kVisitor = 1;
    if (!created.isPerson() || world_ == nullptr || world_->createSimLot() || created.personData[kPersonTypePersonData] != 0 ||
        inLotHousehold(created)) {
        return;
    }
    created.personData[kPersonTypePersonData] = kVisitor;
}

// Whether the family of the lot's household lists this Sim's GUID.
bool Vm::inLotHousehold(const SimObject& sim) const {
    if (world_ == nullptr) {
        return false;
    }
    const auto household = world_->lotHousehold();
    if (!household) {
        return false;
    }
    const auto members = world_->familyMemberGuids(*household);
    return std::find(members.begin(), members.end(), sim.definition.guid()) != members.end();
}

// The game starts a multi-tile object it made through its lead, as the lot load does: every part
// gets the reset a new object gets, then each part in turn runs its Init and takes the two
// placement fields. The lead's Main then runs until it first waits. Other parts with a Main run
// theirs from their next turn.
void Vm::startCreatedParts(std::span<SimObject* const> parts) {
    if (parts.empty()) {
        return;
    }
    if (nestedRuns_ >= kMaxNestedRuns) {
        throw Stop{Outcome::DepthLimit, "too many nested runs", "creating an object"};
    }
    const NestedRun counted(nestedRuns_);
    resetCreatedParts(parts);
    SimObject& lead = *parts.front();
    if (lead.thread.isRunning()) {
        const OwnStepCount own(stepsUsed_);
        noteFailure(lead, resume(lead));
    }
}

void Vm::resetCreatedParts(std::span<SimObject* const> parts) {
    constexpr std::uint16_t kInit = 0;  // OBJf entry
    for (SimObject* part : parts) {
        if (const ObjectType* type = code_.objectType(part->definition.guid())) {
            resetObject(*part, *type, code_);
        }
    }
    for (SimObject* part : parts) {
        const ObjectType* type = code_.objectType(part->definition.guid());
        if (type == nullptr) {
            continue;
        }
        const auto* functions = code_.objectFunctions(*type);
        if (functions != nullptr && kInit < functions->size() && (*functions)[kInit].action != 0 &&
            hasTree(type->group, (*functions)[kInit].action)) {
            const OwnStepCount own(stepsUsed_);
            noteFailure(*part, runOnce(*part, type->group, (*functions)[kInit].action));
        }
        finishSingleTileReset(*part, *type);
    }
}

void Vm::tellSimsObjectGoes(std::int16_t object) {
    if (world_ == nullptr) {
        return;
    }
    // Sims queued for delete still hear it, as the game keeps them in its list of Sims until then.
    // A copy, as a reset may add Sims.
    const std::vector<std::int16_t> sims = world_->personList();
    for (const std::int16_t id : sims) {
        SimObject* sim = id != object ? world_->findIncludingRemoved(id) : nullptr;
        if (sim == nullptr || !sim->isPerson() || !forgetObject(*sim, object)) {
            continue;
        }
        if (!resetSim) {
            throw Stop{Outcome::Unsupported, "a Sim reset needs the lot simulation", std::to_string(id)};
        }
        resetSim(*sim);
        if (SimObject* after = world_->findIncludingRemoved(id)) {
            forgetInterrupted(*after, object);
        }
    }
}

bool Vm::isRunning(const SimObject& object) const {
    return std::ranges::any_of(running_, [&](const auto& run) { return run.first == &object.thread || run.second == &object; });
}

bool Vm::inNestedRun(const SimObject& object) const {
    return std::ranges::any_of(running_, [&](const auto& run) { return run.second == &object && run.first != &object.thread; });
}

void Vm::dropFrames(SimObject& object) {
    if (world_ != nullptr) {
        world_->releaseUses(object.thread.frames);
    }
    if (isRunning(object)) {
        replacedFrames_.push_back(std::exchange(object.thread.frames, {}));
        ++object.thread.restarts;
        object.failedRun.reset();
    } else {
        object.thread.frames.clear();
    }
    object.runDepths.clear();
}

void Vm::startOver(std::int16_t id) {
    SimObject* object = world_ != nullptr ? world_->find(id) : nullptr;
    const ObjectType* type = object != nullptr ? code_.objectType(object->definition.guid()) : nullptr;
    if (type == nullptr) {
        return;
    }
    std::vector<SimObject*> parts{object};
    const bool part = isMultiTilePart(*type), lead = part && object->data[kLeadTileField] == id;
    if (lead) {
        world_->nextAfter(std::numeric_limits<std::int16_t>::min(), [&](SimObject& o) {
            if (o.id != id && o.data[kLeadTileField] == id) {
                parts.push_back(&o);
            }
            return false;
        });
    }
    if (nestedRuns_ >= kMaxNestedRuns) {
        throw Stop{Outcome::DepthLimit, "too many nested runs", "starting an object over"};
    }
    const NestedRun counted(nestedRuns_);
    for (SimObject* each : parts) {
        dropFrames(*each);
        std::ranges::fill(each->attributes, std::int16_t{0});
        each->semiAttributes.fill(0);
        each->failedRun.reset();
    }
    if (object->isPerson()) {
        endRunningInteraction(*object);
        // The hand-off and the clip's other events come with the reach clip, not with the script.
        constexpr std::size_t kMostLeftReaches = 8;
        if (object->reaching && object->leftReaches.size() < kMostLeftReaches) {
            object->leftReaches.push_back(*object->reaching);
        }
        object->reaching.reset();
        if (isRunning(*object)) {
            object->thread.routeEnd = ThreadState::RouteEnd::Fading;
        } else {
            leaveRoute(*object);
        }
        resetPersonData(*object, *type);
    }
    if (lead) {
        resetCreatedParts(parts);
    } else {
        resetCreated(*object, *type);
    }
}

void Vm::leaveRoute(SimObject& sim) {
    const bool fades = std::exchange(sim.thread.routeEnd, ThreadState::RouteEnd::None) != ThreadState::RouteEnd::AtOnce;
    // The person data that tells where a route started is the new start's by now.
    constexpr std::size_t kSlot = vm_detail::kRouteStartSlotPersonData, kObject = vm_detail::kRouteStartObjectPersonData;
    const std::int16_t slot = sim.personData[kSlot], object = sim.personData[kObject];
    Execution ex(code_, globals, sim.thread, world_, &sim, rng);
    connect(ex, sim.thread, &sim);
    ex.leaveRoute(sim, fades);
    sim.personData[kSlot] = slot;
    sim.personData[kObject] = object;
}

bool Vm::inOutermostRun(const SimObject& object) const {
    return std::ranges::count(running_, &object, [](const auto& run) { return run.second; }) == 1;
}

RunResult Vm::finishLeftReaches(SimObject& sim) {
    RunResult result;
    result.outcome = Outcome::True;
    Execution ex(code_, globals, sim.thread, world_, &sim, rng);
    connect(ex, sim.thread, &sim);
    // A tree run at an event can change the list, so it is looked through again after each.
    for (std::size_t i = 0; i < sim.leftReaches.size();) {
        Reaching& left = sim.leftReaches[i];
        const auto event = left.lost ? std::nullopt : ex.nextReachEvent(left);
        if (!event) {
            if (left.lost || (left.transferred && world_->clockMs() >= left.endMs)) {
                sim.leftReaches.erase(sim.leftReaches.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
            continue;
        }
        const Reaching reach = left;
        i = 0;
        try {
            ex.tellReachEvent(sim, reach, *event);
        } catch (const Stop& stop) {
            result.outcome = stop.outcome;
            result.reason = stop.reason;
            result.detail = stop.detail;
        }
    }
    return result;
}

// The interactions still waiting in the queue stay there.
void Vm::endRunningInteraction(SimObject& sim) {
    if (sim.runningSub) {
        dropLinkedInteractions(*world_, *sim.runningSub, &sim, {});
        sim.runningSub.reset();
    }
    if (sim.running) {
        dropLinkedInteractions(*world_, *sim.running, &sim, {});
        sim.leaveInteraction();
        sim.running.reset();
    }
    sim.currentInteraction = SimObject::CurrentInteraction::Blank;
}

SimObject* Vm::create(std::uint32_t guid, bool inNoRoom) {
    const ObjectType* type = code_.objectType(guid);
    if (type == nullptr || world_ == nullptr) {
        return nullptr;
    }
    SimObject& created = world_->create(type->group, type->definition, containerSlotsOf(code_, *type));
    created.data[kTargetSlotCountField] = targetSlotCount(*type);
    created.data[kSemiAttributeCountField] = semiAttributeCount(code_, *type);
    if (inNoRoom) {
        created.data[kRoomDataField] = -1;
    }
    vm_detail::stampBirth(created, globals);
    startCreated(created, *type);
    vm_detail::giveValue(created);
    return &created;
}

SimObject* Vm::createMultiTile(std::uint32_t guid) {
    const ObjectType* master = code_.objectType(guid);
    if (master == nullptr || world_ == nullptr) {
        return nullptr;
    }
    const std::vector<SimObject*> parts = vm_detail::makeParts(*world_, code_, *master, globals);
    if (parts.empty()) {
        return nullptr;
    }
    startCreatedParts(parts);
    return parts.front();
}

std::int16_t Vm::objectFromToken(std::uint32_t guid, std::uint32_t archive, std::span<const std::int16_t> params) {
    if (world_ == nullptr) {
        return 0;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    ex.startCreated = std::bind_front(&Vm::startCreated, this);
    ex.startCreatedParts = std::bind_front(&Vm::startCreatedParts, this);
    ex.runOnObject = [this](SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args) { return runOnTop(who.thread, &who, codeGroup, tree, stackObject, args); };
    try {
        return archive != 0 ? ex.restoreArchive(archive, params) : ex.createOutOfWorld(guid);
    } catch (const Stop&) {
        return 0;
    }
}

std::optional<std::uint32_t> Vm::copyToArchive(const SimObject& object, InventoryKind kind, std::int16_t owner) {
    if (world_ == nullptr) {
        return std::nullopt;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    return ex.archiveObject(object, static_cast<int>(kind), owner, false, true);
}

std::int16_t newCharacterAge(int flag) {
    switch (flag) {
    case 0x20: return 1;
    case 0x01: return 2;
    case 0x02: return 3;
    case 0x04: return 16;
    case 0x08: return 19;
    case vm_detail::kYoungAdultAgeFlag: return 19;
    default: return 51;
    }
}

void Vm::sendMessage(std::uint32_t message, const World::MessageValues& values) {
    if (world_ == nullptr) {
        return;
    }
    const MessageSubscriptions& subscriptions = world_->messageSubscriptions();
    for (auto at = subscriptions.next(message, std::nullopt); at; at = subscriptions.next(message, at)) {
        SimObject* object = world_->find(at->object);
        const auto tree = object != nullptr ? code_.treeNamed(object->group, at->tree) : std::nullopt;
        if (!tree) {
            continue;
        }
        const RunResult r = runOnObjectNow(*object, object->group, *tree, 0, values);
        if ((object = world_->find(at->object)) != nullptr) {
            noteFailure(*object, r);
        }
    }
}

void Vm::fulfilWant(std::int16_t neighbor, const swaf::Want& want) {
    const content::WantDefinition* def = world_ != nullptr && world_->neighbors() ? world_->wantDefinition(want.guid) : nullptr;
    if (def == nullptr) {
        return;
    }
    // The tree of a want about a Sim lists who has such a want, so it starts from that Sim.
    const bool aboutSim = want.argument > 0 && want.argument <= INT16_MAX && world_->neighbor(static_cast<std::int16_t>(want.argument)) != nullptr;
    const std::int16_t target = !def->simArrayTree.empty() && aboutSim ? static_cast<std::int16_t>(want.argument) : neighbor;
    swaf::Want request;
    request.guid = want.guid;
    request.type = want.type;
    request.argument = want.argument;
    request.value = want.value;
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    connect(ex, scratch, nullptr);
    try {
        (void)ex.satisfyWants(*def, target, request, want.value);
    } catch (const Stop&) {
        // The points are given before the feedback tree that stopped.
    }
}

void Vm::queueInteraction(SimObject& sim, const QueuedInteraction& interaction) {
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    ex.runOnObject = [this](SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args) { return runOnTop(who.thread, &who, codeGroup, tree, stackObject, args); };
    try {
        ex.queueLast(sim, interaction);
    } catch (const Stop& stop) {
        diag::warnOnce("simulation: a waiting interaction was dropped without its Queue Skipped: " + stop.reason + " " + stop.detail);
        ex.queueLast(sim, interaction);
    }
}

bool Vm::cancelInteraction(SimObject& sim, std::uint32_t id) {
    if (world_ == nullptr) {
        return false;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    connect(ex, scratch, nullptr);
    return ex.cancelInteraction(sim, id);
}

void Vm::removeObject(SimObject& object) {
    if (world_ == nullptr || object.removed) {
        return;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    ex.runNow = std::bind_front(&Vm::runNow, this);
    ex.runOnObject = [this](SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args) { return runOnTop(who.thread, &who, codeGroup, tree, stackObject, args); };
    try {
        ex.takeAway(object, true);
    } catch (const Stop&) {
        world_->remove(object);
    }
}

std::optional<std::int16_t> Vm::addNewCharacter(int age, int gender) {
    if (world_ == nullptr) {
        return std::nullopt;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    try {
        return ex.addNewCharacter({.age = age, .gender = gender});
    } catch (const Stop&) {
        return std::nullopt;
    }
}

std::optional<std::int16_t> Vm::addNewPet(int species, int age, int gender, std::uint32_t templateGuid, std::uint32_t outfit) {
    if (world_ == nullptr) {
        return std::nullopt;
    }
    ThreadState scratch;
    Execution ex(code_, globals, scratch, world_, nullptr, rng);
    try {
        return ex.addNewCharacter({.species = species, .age = age, .gender = gender, .outfit = outfit, .templateGuid = templateGuid});
    } catch (const Stop&) {
        return std::nullopt;
    }
}

RunResult Vm::checkFromTree(SimObject& who, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> callArgs, const ttab::Interaction& line, ttab::Interaction& changed,
                            InteractionIcon* icon, std::vector<OfferedAction>* offeredOut) {
    // A check tree that pushes its own interaction would run its check tree again without end.
    if (nestedRuns_ >= kMaxNestedRuns) {
        return tooManyNestedChecks();
    }
    const NestedRun counted(nestedRuns_);
    struct Restore {
        std::optional<ttab::Interaction>& tested;
        std::optional<ttab::Interaction> outerTested;
        ~Restore() { tested = std::move(outerTested); }
    } restore{testedLine_, std::move(testedLine_)};
    std::vector<OfferedAction> offered;
    RunResult r = runCheck(who, codeOwner, tree, stackObject, callArgs, line, offered, icon);
    if (offeredOut != nullptr) {
        std::move(offered.begin(), offered.end(), std::back_inserter(*offeredOut));
    }
    if (testedLine_) {
        changed = std::move(*testedLine_);  // the outer line is put back next
    }
    return r;
}

RunResult Vm::runOnTop(ThreadState& thread, SimObject* me, std::uint32_t codeGroup, std::uint16_t tree,
                       std::int16_t stackObject, std::span<const std::int16_t> callArgs) {
    if (nestedRuns_ >= kMaxNestedRuns) {
        throw Stop{Outcome::DepthLimit, "too many nested runs", ""};
    }
    if (me != nullptr && me->failedRun) {
        return refusedRun();
    }
    ThreadState nested;
    nested.temps = thread.temps;
    nested.stackObjectId = stackObject;
    nested.codeGroup = codeGroup;
    nested.stepsAtRaise = thread.stepsAtRaise;
    RunResult r;
    {
        const NestedRun counted(nestedRuns_);
        const OwnStepCount own(stepsUsed_);
        r = execute(nested, codeGroup, me, &tree, callArgs);
    }
    releaseWaiting(nested);
    thread.temps = nested.temps;
    thread.stepsAtRaise = nested.stepsAtRaise;
    return r;
}

RunResult Vm::runNow(SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                     std::span<const std::int16_t> callArgs) {
    if (nestedRuns_ >= kMaxNestedRuns) {
        return tooManyNestedChecks();
    }
    ThreadState scratch;
    scratch.stackObjectId = stackObject;
    scratch.codeGroup = codeGroup;
    const NestedRun counted(nestedRuns_);
    const OwnStepCount own(stepsUsed_);
    return execute(scratch, codeGroup, &who, &tree, callArgs);
}

// A nested thread is dropped after its run, so the objects a waiting run still uses are let go now,
// as the reset of the object it ran as would.
void Vm::releaseWaiting(ThreadState& nested) {
    if (world_ != nullptr) {
        world_->releaseUses(nested.frames);
    }
    nested.frames.clear();
}

// One call of Vm::execute: its thread's frames as trees are called and return, and the run's result.
class Vm::RunState {
public:
    // What follows an instruction: the next one, the end of the run, or a wait until the thread resumes.
    enum class Next { Continue, Ended, Sleep };

    RunState(Vm& vm, ThreadState& thread, SimObject* me, Execution& ex, RunResult& result)
        : vm_(vm), thread_(thread), frames_(thread.frames), me_(me), ex_(ex), result_(result) {}

    // Pushes the entry tree, or for a resumed thread follows the result it was waiting for.
    Next start(const std::uint16_t* entry, std::span<const std::int16_t> args, std::uint32_t objectGroup,
               std::optional<std::uint32_t> entryGroup);
    // Runs the current instruction.
    void countStep();
    Next step();
    // Whether what just ran started my object over, so this run's frames are gone.
    bool startedOver() const { return me_ != nullptr && me_->thread.restarts != restarts_; }
    // My own thread goes on with the new Main at once.
    Next goOnStartedOver(Next next);
    bool failedAtOnce() const { return me_ != nullptr && !failedBefore_ && me_->failedRun; }
    Next stopAfterFailedRun(Next next);

private:
    void checkDepth();
    std::pair<std::uint32_t, std::shared_ptr<const bhav::Behavior>> resolve(std::uint16_t instance, std::uint32_t codeOwner);
    void push(std::uint32_t group, std::shared_ptr<const bhav::Behavior> code, std::uint16_t instance,
              std::span<const std::int16_t> callArgs, std::uint32_t codeOwner);
    void pushCall(Execution::NamedCall& call);
    // A tree just pushed as a run of its own on a Sim's own stack, and a frame just returned there.
    void noteRunStarted();
    void startWalkTree(std::int16_t object);
    void noteFrameReturned();
    std::size_t simStackDepth() const;
    bool followBranch(bool branch);
    bool leaveTo(std::uint16_t target, bool emptyTree);
    bool runAtOnce(const Execution::NamedCall& call);

    // After a failed run no exit is followed, so an error exit is no second error.
    Next branch(bool result) {
        if (startedOver() || failedAtOnce()) {
            return Next::Continue;
        }
        return followBranch(result) ? Next::Ended : Next::Continue;
    }
    // Waits a tick: the same instruction runs again when the thread resumes.
    Next waitTick() {
        thread_.sleepTicks = 1;
        result_.outcome = Outcome::Sleeping;
        return Next::Sleep;
    }
    // A primitive that isn't done yet (a dialog waiting for its answer, a camera move, an animation
    // still playing) has no result and runs again next tick.
    Next branchOrWait(std::optional<bool> done) { return done ? branch(*done) : waitTick(); }

    Next runTreeByName(const bhav::Instruction& in, Frame& f);
    Next gosubFoundAction(const bhav::Instruction& in);
    Next runFunctionalTree(const bhav::Instruction& in, Frame& f);
    Next idleForInput(const bhav::Instruction& in, Frame& f);
    Next reachPut(const bhav::Instruction& in, Frame& f);
    Next walk(const bhav::Instruction& in, Frame& f);
    Next turn(const bhav::Instruction& in, Frame& f);
    Next sleep(const bhav::Instruction& in, Frame& f);

    Vm& vm_;
    ThreadState& thread_;
    std::vector<Frame>& frames_;
    SimObject* me_;
    Execution& ex_;
    RunResult& result_;
    std::uint32_t restarts_ = me_ != nullptr ? me_->thread.restarts : 0;
    bool failedBefore_ = me_ != nullptr && me_->failedRun;
    Next endNested();
};

void Vm::RunState::checkDepth() {
    if (frames_.size() > vm_.limits_.maxDepth) {
        throw Stop{Outcome::DepthLimit, "call depth limit reached",
                   std::to_string(vm_.limits_.maxDepth)};
    }
}

std::pair<std::uint32_t, std::shared_ptr<const bhav::Behavior>> Vm::RunState::resolve(std::uint16_t instance,
                                                                                       std::uint32_t codeOwner) {
    checkDepth();
    const std::uint32_t group = ex_.groupFor(instance, codeOwner);
    auto code = vm_.code_.behavior(group, instance);
    if (!code) {
        throw Stop{Outcome::MissingCode, "BHAV not found", hex(group, 8) + " " + hex(instance, 4)};
    }
    return std::pair{group, std::move(code)};
}

void Vm::RunState::push(std::uint32_t group, std::shared_ptr<const bhav::Behavior> code, std::uint16_t instance,
                        std::span<const std::int16_t> callArgs, std::uint32_t codeOwner) {
    Frame frame;
    frame.group = group;
    frame.codeOwner = codeOwner;
    frame.instance = instance;
    frame.params = vm_.spares_.take();
    frame.locals = vm_.spares_.take();
    frame.params.assign(std::max<std::size_t>(4, code->argCount), 0);
    std::copy_n(callArgs.begin(), std::min(callArgs.size(), frame.params.size()),
                frame.params.begin());
    frame.locals.assign(code->localCount, 0);
    frame.stackObjectId = frames_.empty() ? thread_.stackObjectId : frames_.back().stackObjectId;
    if (!frames_.empty()) {
        frame.runningOnId = frames_.back().runningOnId;
    } else if (me_ != nullptr) {
        frame.runningOnId = codeOwner != me_->group && thread_.stackObjectId != 0 ? thread_.stackObjectId : me_->id;
    }
    frame.code = std::move(code);
    frames_.push_back(std::move(frame));
}

void Vm::RunState::pushCall(Execution::NamedCall& call) {
    checkDepth();
    push(call.group, std::move(call.code), call.instance, call.args, call.codeOwner);
}

// How deep a Sim's own stack is. A tree the game runs at once for a Sim (an object function, a
// timer) runs on top of the Sim's own frames, so it counts them too.
std::size_t Vm::RunState::simStackDepth() const {
    return frames_.size() + (&thread_ == &me_->thread ? 0 : me_->thread.frames.size());
}

void Vm::RunState::noteRunStarted() {
    if (me_ != nullptr && me_->isPerson()) {
        me_->runDepths.push_back(simStackDepth());
    }
}

// The tree a walk or a turn just pushed runs on `object`, which is also its stack object, and has it in
// use until it returns. The instruction runs again after it.
void Vm::RunState::startWalkTree(std::int16_t object) {
    noteRunStarted();
    Frame& tree = frames_.back();
    tree.stackObjectId = object;
    tree.runningOnId = object;
    tree.callerReruns = true;
    if (me_ != nullptr && me_->isPerson() && vm_.world_ != nullptr) {
        tree.inUseList = true;
        vm_.world_->countUse(tree);
    }
}

// The game checks each return on a Sim's own stack: once the Sim's runs have all returned, a blank
// current interaction gives way to a new one with the next id, and any other turns blank.
void Vm::RunState::noteFrameReturned() {
    if (me_ == nullptr || !me_->isPerson() || me_->runDepths.empty()) {
        return;
    }
    if (simStackDepth() < me_->runDepths.back()) {
        me_->runDepths.pop_back();
    }
    if (!me_->runDepths.empty()) {
        return;
    }
    if (me_->currentInteraction == SimObject::CurrentInteraction::Blank) {
        me_->blankId = nextSimulatorId(vm_.globals);
        me_->personData[kCurrentLinkPersonData] = static_cast<std::int16_t>(me_->blankId);
    } else {
        me_->currentInteraction = SimObject::CurrentInteraction::Blank;
    }
}

// Follows the exit of the current instruction, unwinding returns. True when the run ended.
bool Vm::RunState::followBranch(bool branch) {
    const bhav::Instruction& done = frames_.back().code->instructions[frames_.back().pc];
    std::uint16_t target = branch ? done.trueTarget : done.falseTarget;
    thread_.lastResult = branch;
    return leaveTo(target, false);
}

// Goes to node `target` of the top tree, unwinding returns. A tree without instructions (`emptyTree`) makes
// its caller return true too. True when the run ended.
bool Vm::RunState::leaveTo(std::uint16_t target, bool emptyTree) {
    while (true) {
        if (target == bhav::kTargetError) {
            const bhav::Instruction& at = frames_.back().code->instructions[frames_.back().pc];
            std::string line = "of " + hex(at.opcode, 4);
            for (const std::uint8_t operand : at.operands) {
                line += std::format(" {:02X}", operand);
            }
            throw Stop{Outcome::Error, "reached an error exit", line};
        }
        if (target != bhav::kTargetTrue && target != bhav::kTargetFalse) {
            frames_.back().pc = target;
            return false;
        }
        const bool returned = target == bhav::kTargetTrue || frames_.back().callerContinuesTrue;
        const bool callerReruns = frames_.back().callerReruns;
        const bool callerIdlesAgain = frames_.back().callerIdlesAgain;
        if (frames_.back().inUseList && vm_.world_ != nullptr) {
            vm_.world_->releaseUse(frames_.back());
        }
        if (frames_.back().runsInteraction && me_ != nullptr) {
            const std::uint32_t ended = frames_.back().interactionId;
            if (me_->runningSub && me_->runningSub->id == ended) {
                // The running pair names the interaction again.
                me_->runningSub.reset();
                me_->personData[kSubQueueObjectPersonData] = 0;
                me_->personData[kRunningIndexPersonData] = me_->personData[kCurrentIndexPersonData];
                me_->personData[kRunningObjectPersonData] = me_->personData[kCurrentObjectPersonData];
            } else {
                noteCurrentInteraction(*me_, 0, 0);
                if (me_->running && me_->running->id == ended) {
                    ex_.dropLinked(*me_->running, me_);
                    if (startedOver()) {
                        return false;
                    }
                    me_->leaveInteraction();
                    me_->running.reset();
                    notePriority(*me_, nullptr);
                }
            }
        }
        if (frames_.size() == 1) {
            thread_.stackObjectId = frames_.back().stackObjectId;
        }
        vm_.spares_.keep(std::move(frames_.back().params));
        vm_.spares_.keep(std::move(frames_.back().locals));
        frames_.pop_back();
        noteFrameReturned();
        thread_.lastResult = target == bhav::kTargetTrue;
        if (frames_.empty()) {
            result_.outcome = returned ? Outcome::True : Outcome::False;
            return true;
        }
        if (callerIdlesAgain) {
            return false;
        }
        if (callerReruns) {
            if (me_ != nullptr && me_->turning && me_->turning->frame == frames_.size() - 1) {
                if (me_->turning->turned) {
                    me_->turning->postRouteReturned = true;
                } else {
                    me_->turning->preRoute = returned;
                }
            }
            if (me_ != nullptr && me_->walking && me_->walking->checking && !me_->walking->goalCheck) {
                me_->walking->goalCheck = returned;
            } else if (me_ != nullptr && me_->walking && !me_->walking->started && !me_->walking->preRoute) {
                me_->walking->preRoute = returned;
            }
            if (me_ != nullptr && me_->walking && me_->walking->alongRunning && !me_->walking->alongResult &&
                me_->walking->frame == frames_.size() - 1) {
                me_->walking->alongResult = returned;
            }
            if (me_ != nullptr && me_->walking && me_->walking->climbing && !me_->walking->climbed &&
                me_->walking->frame == frames_.size() - 1) {
                me_->walking->climbed = returned;
            }
            if (me_ != nullptr && me_->walking && me_->walking->block.step != RouteBlock::Step::None && !me_->walking->block.returned &&
                me_->walking->frame == frames_.size() - 1) {
                me_->walking->block.returned = returned;
            }
            if (me_ != nullptr && me_->postRoute && !me_->postRoute->result && me_->postRoute->frame == frames_.size() - 1) {
                me_->postRoute->result = returned;
            }
            return false;
        }
        if (std::exchange(emptyTree, false)) {
            target = bhav::kTargetTrue;
            continue;
        }
        const Frame& caller = frames_.back();
        const bhav::Instruction& callSite = caller.code->instructions[caller.pc];
        target = returned ? callSite.trueTarget : callSite.falseTarget;
    }
}

// Run Tree by Name modes 0 and 1: the tree runs to its end at once, as me on my temps (mode 0) or as
// the stack object on its temps with itself as stack object (mode 1), and its result is the
// instruction's. A tree that waits, or fails, leaves the object it ran as to be reset (game error
// 0x451 for waiting) and is false here, which also ends my run when it ran as me. What the engine
// can't run yet stops the caller as before.
// A stack object removed this tick still runs it, as the game finds objects waiting to be deleted.
bool Vm::RunState::runAtOnce(const Execution::NamedCall& call) {
    SimObject* target = me_;
    ThreadState* owner = &thread_;
    if (call.onStackObject) {
        target = vm_.world_ ? vm_.world_->findIncludingRemoved(*call.stackObject) : nullptr;
        if (target == nullptr) {
            throw Stop{Outcome::Error, "stack object does not exist", std::to_string(*call.stackObject)};
        }
        // The stack object may be me, running on a nested thread.
        owner = target == me_ ? &thread_ : &target->thread;
    }
    if (target == nullptr) {
        throw Stop{Outcome::Error, "Run Tree by Name needs an object to run as", ""};
    }
    // An object whose run at once failed earlier runs nothing more until it is reset.
    if (target->failedRun) {
        return false;
    }
    if (vm_.nestedRuns_ >= kMaxNestedRuns) {
        throw Stop{Outcome::DepthLimit, "too many nested runs", ""};
    }
    ThreadState nested;
    nested.temps = owner->temps;
    nested.stackObjectId = *call.stackObject;
    nested.codeGroup = call.codeOwner;
    nested.stepsAtRaise = owner->stepsAtRaise;
    RunResult r;
    {
        const NestedRun counted(vm_.nestedRuns_);
        const OwnStepCount own(vm_.stepsUsed_);
        const std::uint16_t tree = call.instance;
        r = vm_.execute(nested, call.codeOwner, target, &tree, call.args, call.group);
    }
    vm_.releaseWaiting(nested);
    owner->temps = nested.temps;
    owner->stepsAtRaise = nested.stepsAtRaise;
    switch (r.outcome) {
    case Outcome::True:
        return true;
    case Outcome::False:
        return false;
    case Outcome::Unsupported:
    case Outcome::MissingCode:
        throw Stop{r.outcome, r.reason, r.detail};
    default:
        target->failedRun = FailedRun{r.outcome == Outcome::Sleeping ? kCheckTreeBlocked : r.reason, false, r.group, r.instance, r.pc};
        return false;
    }
}

Vm::RunState::Next Vm::RunState::start(const std::uint16_t* entry, std::span<const std::int16_t> args,
                                       std::uint32_t objectGroup, std::optional<std::uint32_t> entryGroup) {
    if (entry != nullptr) {
        if (thread_.isRunning()) {
            throw Stop{Outcome::Error, "thread is already running a behavior", ""};
        }
        thread_.codeGroup = objectGroup;
        if (entryGroup) {
            auto code = vm_.code_.behavior(*entryGroup, *entry);
            if (!code) {
                throw Stop{Outcome::MissingCode, "BHAV not found", hex(*entryGroup, 8) + " " + hex(*entry, 4)};
            }
            push(*entryGroup, std::move(code), *entry, args, objectGroup);
        } else {
            auto [group, code] = resolve(*entry, objectGroup);
            push(group, std::move(code), *entry, args, objectGroup);
        }
    } else if (!thread_.isRunning()) {
        throw Stop{Outcome::Error, "nothing to resume", ""};
    } else if (thread_.pendingResult) {
        const bool pending = *thread_.pendingResult;
        thread_.pendingResult.reset();
        ex_.noteAwake(frames_.back());
        thread_.sleepTicks = 0;
        return branch(pending);
    }
    return Next::Continue;
}

// Counts the step about to run and stops the run when the count reaches the step limit, as the
// game does before each primitive. Global 0x33 flag 1 raises the limit, and clearing it lowers the
// limit and puts the count back to where it was raised.
void Vm::RunState::countStep() {
    ++result_.steps;
    ++vm_.stepsUsed_;
    const Limits& limits = vm_.limits_;
    if ((vm_.globals[global::kScriptSwitches] & 1) != 0) {
        if (vm_.stepLimit_ < limits.maxRaisedSteps) {
            vm_.stepLimit_ = limits.maxRaisedSteps;
            thread_.stepsAtRaise = vm_.stepsUsed_;
        }
    } else if (vm_.stepLimit_ > limits.maxSteps) {
        vm_.stepLimit_ = limits.maxSteps;
        vm_.stepsUsed_ = thread_.stepsAtRaise;
    }
    if (vm_.stepsUsed_ >= vm_.stepLimit_) {
        throw Stop{Outcome::StepLimit, "step limit reached", std::to_string(vm_.stepLimit_)};
    }
}

Vm::RunState::Next Vm::RunState::step() {
    countStep();
    Frame& f = frames_.back();
    if (f.code->instructions.empty()) {
        return leaveTo(bhav::kTargetTrue, true) ? Next::Ended : Next::Continue;
    }
    if (f.pc >= f.code->instructions.size()) {
        throw Stop{Outcome::Error, "jump to a missing instruction", std::to_string(f.pc)};
    }
    const bhav::Instruction& in = f.code->instructions[f.pc];
    if (vm_.onStep) {
        vm_.onStep({frames_.size() - 1, f.group, f.instance, f.pc, in, f.code->name, me_ != nullptr ? me_->id : std::int16_t{0}, f.stackObjectId});
    }

    if (in.opcode >= 0x0100) {
        const std::uint32_t codeOwner = f.codeOwner;
        auto [group, code] = resolve(in.opcode, codeOwner);
        const auto callArgs = ex_.callArgs(in, f, code->argCount);
        push(group, std::move(code), in.opcode, callArgs, codeOwner);
        return Next::Continue;
    }
    switch (in.opcode) {
    case kRunTreeByNameOpcode:
        return runTreeByName(in, f);
    case kGosubFoundActionOpcode:
        return gosubFoundAction(in);
    case kRunFunctionalTreeOpcode:
        return runFunctionalTree(in, f);
    case kIdleForInputOpcode:
        return idleForInput(in, f);
    case kReachPutOpcode:
        return reachPut(in, f);
    case kGoToRoutingSlotOpcode:
    case kGoToRelativePositionOpcode:
        return walk(in, f);
    case kTurnBodyTowardsOpcode:
        return turn(in, f);
    case kDialogOpcode:
        return branchOrWait(ex_.dialog(in, f));
    case kCameraControlOpcode:
        return branchOrWait(ex_.cameraControl(in, f));
    case kChangeMaterialOpcode:
        return branchOrWait(ex_.changeMaterial(in, f));
    case kAnimateSimOpcode:
        return branchOrWait(ex_.animateSim(in, f));
    case kMakeNewCharacterOpcode:
        return branchOrWait(ex_.makeNewCharacter(in, f));
    case kGenericSimsCallOpcode:
        if (in.operands[0] == kLoadCharacterGenericCall) {
            return branchOrWait(ex_.loadCharacter(f));
        }
        if (in.operands[0] == kAddToFamilyGenericCall) {
            return branchOrWait(ex_.addToFamily());
        }
        // The game speed can't change while a cutscene plays.
        if (in.operands[0] == kSetGameSpeedGenericCall && vm_.world_ != nullptr && vm_.world_->cutscene() && vm_.world_->cutscene()->playing) {
            return waitTick();
        }
        return branch(ex_.primitive(in, f));
    case kSleepOpcode:
        return sleep(in, f);
    default:
        return branch(ex_.primitive(in, f));
    }
}

Vm::RunState::Next Vm::RunState::runTreeByName(const bhav::Instruction& in, Frame& f) {
    auto call = ex_.namedTree(in, f);
    if (startedOver()) {
        return Next::Continue;
    }
    if (!call) {
        return branch(false);
    }
    if (call->atOnce) {
        return branch(runAtOnce(*call));
    }
    pushCall(*call);
    noteRunStarted();
    if (call->stackObject) {
        frames_.back().stackObjectId = *call->stackObject;
    }
    // The pushed tree runs on its stack object: the object it was taken from, or for a type's tree
    // the stack object or me. A Sim then has that object in use, as for an interaction.
    frames_.back().runningOnId = frames_.back().stackObjectId;
    if (me_ != nullptr && me_->isPerson() && vm_.world_ != nullptr) {
        frames_.back().inUseList = true;
        vm_.world_->countUse(frames_.back());
    }
    return Next::Continue;
}

Vm::RunState::Next Vm::RunState::gosubFoundAction(const bhav::Instruction& in) {
    if (ex_.foundActionStays(in)) {
        return waitTick();
    }
    auto call = ex_.foundAction(in);
    if (startedOver()) {
        return Next::Continue;
    }
    if (!call) {
        return branch(false);
    }
    pushCall(*call);
    noteRunStarted();
    me_->currentInteraction = SimObject::CurrentInteraction::Started;
    frames_.back().stackObjectId = *call->stackObject;
    frames_.back().runningOnId = *call->runningOn;
    frames_.back().runsInteraction = true;
    frames_.back().inUseList = true;
    vm_.world_->countUse(frames_.back());
    noteCurrentInteraction(*me_, me_->data[kTreeTableEntryField], *call->stackObject);
    notePriority(*me_, &*call->interaction);
    call->interaction->id = ++me_->nextInteractionId;
    me_->interactionPartner = call->interaction->iconObject != 0 ? call->interaction->iconObject : call->interaction->object;
    if (vm_.onInteractionStart) {
        vm_.onInteractionStart(*me_, *call->interaction);
    }
    startRunning(*me_, *call->interaction, vm_.globals);
    frames_.back().interactionId = me_->running->id;
    ex_.noteOwnership(*me_, *me_->running);
    return Next::Continue;
}

Vm::RunState::Next Vm::RunState::runFunctionalTree(const bhav::Instruction& in, Frame& f) {
    auto call = ex_.functionalTree(in, f);
    if (startedOver()) {
        return Next::Continue;
    }
    if (!call) {
        return branch(false);
    }
    pushCall(*call);
    noteRunStarted();
    frames_.back().stackObjectId = *call->stackObject;
    // The tree runs on the object it belongs to. A Sim then has that object in use, as for an
    // interaction.
    frames_.back().runningOnId = *call->stackObject;
    if (me_ != nullptr && me_->isPerson() && vm_.world_ != nullptr) {
        frames_.back().inUseList = true;
        vm_.world_->countUse(frames_.back());
    }
    return Next::Continue;
}

Vm::RunState::Next Vm::RunState::idleForInput(const bhav::Instruction& in, Frame& f) {
    const auto idle = ex_.idleForInput(in, f);
    if (idle.kind == Execution::IdleResult::Kind::Wait) {
        return waitTick();
    }
    if (startedOver()) {
        return Next::Continue;
    }
    if (idle.kind == Execution::IdleResult::Kind::True) {
        f.idleStarted = false;
        return branch(true);
    }
    const QueuedInteraction& started = idle.interaction;
    if (vm_.onInteractionStart && me_ != nullptr) {
        vm_.onInteractionStart(*me_, started);
    }
    auto [group, code] = resolve(started.action, started.group);
    push(group, std::move(code), started.action, started.args, started.group);
    noteRunStarted();
    frames_.back().stackObjectId = started.object;
    frames_.back().runningOnId = started.object;
    if (me_ != nullptr) {
        me_->interactionPartner = started.partner != 0 ? started.partner : started.object;
        ex_.noteOwnership(*me_, started);
        if (idle.sub) {
            // The current interaction stays named, the running pair names the sub-interaction.
            // One still running before it drops its links, on this Sim too.
            if (me_->runningSub) {
                ex_.dropLinked(*me_->runningSub, nullptr);
                if (startedOver()) {
                    return Next::Continue;
                }
            }
            me_->runningSub = started;
            if (started.object != 0) {
                me_->personData[kOnRoutePersonData] = 0;
            }
            if ((started.lineFlags & kEndsMotiveChangesFlag) != 0) {
                me_->motiveChanges.clear();
            }
            me_->personData[kHoldInterruptsPersonData] = 0;
            me_->personData[kLinkedDeletedPersonData] = 0;
            me_->personData[kSubQueueObjectPersonData] = started.object;
            noteSubQueue(*me_);
        } else {
            me_->currentInteraction = SimObject::CurrentInteraction::Started;
            noteCurrentInteraction(*me_, static_cast<std::int16_t>(started.index), started.object);
            notePriority(*me_, &started);
            startRunning(*me_, started, vm_.globals);
        }
        frames_.back().interactionId = started.id;
        frames_.back().runsInteraction = true;
        frames_.back().inUseList = true;
        vm_.world_->countUse(frames_.back());
    }
    if (idle.sub) {
        frames_.back().callerContinuesTrue = true;
    } else {
        frames_[frames_.size() - 2].idleStarted = true;
        frames_.back().callerIdlesAgain = true;
    }
    return Next::Continue;
}

Vm::RunState::Next Vm::RunState::reachPut(const bhav::Instruction& in, Frame& f) {
    const auto reach = ex_.reachPut(in, f);
    if (reach.kind == Execution::ReachStep::Kind::Wait) {
        return waitTick();
    }
    return branch(reach.result);
}

// Go To Routing Slot and Go To Relative Position. A walk's pre-route, post-route, stair, goal-check
// and blocked route trees run on top of it, and the instruction runs again after them.
Vm::RunState::Next Vm::RunState::walk(const bhav::Instruction& in, Frame& f) {
    auto walk = in.opcode == kGoToRoutingSlotOpcode ? ex_.goToRoutingSlot(in, f) : ex_.goToRelativePosition(in, f);
    if (walk.kind == Execution::WalkStep::Kind::Wait) {
        return waitTick();
    }
    if (startedOver()) {
        return Next::Continue;
    }
    if (walk.kind == Execution::WalkStep::Kind::PreRoute || walk.kind == Execution::WalkStep::Kind::PostRoute) {
        checkDepth();
        push(walk.group, std::move(walk.code), walk.instance, walk.args, me_->group);
        startWalkTree(me_->id);
        return Next::Continue;
    }
    if (walk.kind == Execution::WalkStep::Kind::Stair || walk.kind == Execution::WalkStep::Kind::Door ||
        walk.kind == Execution::WalkStep::Kind::GoalCheck || walk.kind == Execution::WalkStep::Kind::AlongRoute ||
        walk.kind == Execution::WalkStep::Kind::RouteTree) {
        checkDepth();
        push(walk.group, std::move(walk.code), walk.instance, walk.args, walk.codeOwner);
        if (walk.kind == Execution::WalkStep::Kind::Door) {
            // A door walked through is not in use, and its tree is not one of the Sim's runs.
            frames_.back().stackObjectId = walk.stackObject;
            frames_.back().runningOnId = walk.stackObject;
            frames_.back().callerReruns = true;
        } else {
            startWalkTree(walk.stackObject);
        }
        return Next::Continue;
    }
    if (me_ != nullptr) {
        ex_.routeEnded(*me_);
    }
    return branch(walk.result);
}

Vm::RunState::Next Vm::RunState::turn(const bhav::Instruction& in, Frame& f) {
    auto step = ex_.turnBodyTowards(in, f);
    if (step.kind == Execution::TurnStep::Kind::Wait) {
        return waitTick();
    }
    if (startedOver()) {
        return Next::Continue;
    }
    if (step.kind == Execution::TurnStep::Kind::PreRoute || step.kind == Execution::TurnStep::Kind::PostRoute) {
        // What the game passes a turn's pre- and post-route trees. The instruction runs again after them.
        constexpr std::array<std::int16_t, 7> kPreRouteArgs{0, -1, 0, 0, -1, 0, 0};
        constexpr std::array<std::int16_t, 4> kPostRouteArgs{0, 1, 0, 0};
        checkDepth();
        const bool pre = step.kind == Execution::TurnStep::Kind::PreRoute;
        push(step.group, std::move(step.code), step.instance,
             pre ? std::span<const std::int16_t>(kPreRouteArgs) : std::span<const std::int16_t>(kPostRouteArgs), me_->group);
        startWalkTree(me_->id);
        return Next::Continue;
    }
    return branch(step.result);
}

// A Sleep of 0 ticks is true at once, without yielding, and one below 0 counts as 0. Otherwise the
// thread waits and Sleep is true when it resumes (see noteAwake).
Vm::RunState::Next Vm::RunState::sleep(const bhav::Instruction& in, Frame& f) {
    const std::int32_t ticks = ex_.sleepTicks(in, f);
    if (ticks <= 0) {
        ex_.noteAwake(f);
        return branch(true);
    }
    thread_.sleepTicks = ticks;
    thread_.pendingResult = true;
    result_.outcome = Outcome::Sleeping;
    return Next::Sleep;
}

// A tree run at once shares the object's own stack in the game, so the new Main runs in its place. Such
// a run may not wait, so the object is left with an error and is reset.
Vm::RunState::Next Vm::RunState::goOnStartedOver(Next next) {
    restarts_ = me_->thread.restarts;
    if (me_->thread.routeEnd != ThreadState::RouteEnd::None && vm_.inOutermostRun(*me_)) {
        vm_.leaveRoute(*me_);
    }
    if (&thread_ == &me_->thread) {
        if (next == Next::Continue && frames_.empty()) {
            result_.outcome = Outcome::True;
            return Next::Ended;
        }
        return next == Next::Continue && me_->failedRun ? waitTick() : next;
    }
    const Next ended = endNested();
    if (!me_->failedRun) {
        if (me_->thread.isRunning()) {
            noteFailure(*me_, vm_.resume(*me_));
        }
        if (!me_->failedRun) {
            me_->failedRun = FailedRun{kCheckTreeBlocked};
        }
    }
    thread_.temps = me_->thread.temps;  // the caller hands them back to the object
    return ended;
}

Vm::RunState::Next Vm::RunState::endNested() {
    vm_.releaseWaiting(thread_);
    thread_.pendingResult.reset();
    thread_.sleepTicks = 0;
    result_.outcome = Outcome::False;
    return Next::Ended;
}

// In the game the failed tree stays on top of my stack, so the script that ran it never goes on.
Vm::RunState::Next Vm::RunState::stopAfterFailedRun(Next next) {
    if (&thread_ != &me_->thread) {
        return endNested();
    }
    return next == Next::Continue ? waitTick() : next;
}

void Vm::connect(Execution& ex, ThreadState& thread, SimObject* me) {
    ex.vm = this;
    ex.offered = offered_;
    ex.candidateIcon = candidateIcon_;
    if (!autonomyTunings_) {
        autonomyTunings_ = AutonomyTunings::from(code_.tunings());
    }
    ex.autonomyTunings = &*autonomyTunings_;
    ex.checkTreeKinds = &checkTreeKinds_;
    ex.testedLine = testedLine_ ? &*testedLine_ : nullptr;
    ex.runCheck = std::bind_front(&Vm::checkFromTree, this);
    ex.startCreated = std::bind_front(&Vm::startCreated, this);
    ex.startCreatedParts = std::bind_front(&Vm::startCreatedParts, this);
    ex.startOver = std::bind_front(&Vm::startOver, this);
    ex.tellSimsObjectGoes = std::bind_front(&Vm::tellSimsObjectGoes, this);
    ex.runOnMe = std::bind_front(&Vm::runOnTop, this, std::ref(thread), me);
    ex.runNow = std::bind_front(&Vm::runNow, this);
    ex.runOnObject = [this](SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args) { return runOnTop(who.thread, &who, codeGroup, tree, stackObject, args); };
    ex.sendMessage = std::bind_front(&Vm::sendMessage, this);
}

RunResult Vm::execute(ThreadState& thread, std::uint32_t objectGroup, SimObject* me,
                      const std::uint16_t* entry, std::span<const std::int16_t> args,
                      std::optional<std::uint32_t> entryGroup) {
    const RunResult result = runThread(thread, objectGroup, me, entry, args, entryGroup);
    if (me != nullptr && me->thread.resetWaits && !inNestedRun(*me)) {
        me->thread.resetWaits = false;
        if (resetSim && !me->removed) {
            resetSim(*me);
            thread.temps = me->thread.temps;  // the caller hands them back to the object
        }
    }
    return result;
}

RunResult Vm::runThread(ThreadState& thread, std::uint32_t objectGroup, SimObject* me, const std::uint16_t* entry,
                        std::span<const std::int16_t> args, std::optional<std::uint32_t> entryGroup) {
    if (activeRuns_++ == 0) {
        stepsUsed_ = 0;
    }
    running_.emplace_back(&thread, me);
    struct EndRun {
        int& runs;
        std::vector<std::pair<const ThreadState*, const SimObject*>>& running;
        std::vector<std::vector<Frame>>& replaced;
        ~EndRun() {
            running.pop_back();
            if (--runs == 0) {
                replaced.clear();
            }
        }
    } endRun{activeRuns_, running_, replacedFrames_};
    Execution ex(code_, globals, thread, world_, me, rng);
    connect(ex, thread, me);

    std::vector<Frame>& frames = thread.frames;
    if (frames.capacity() == 0) {
        frames = spares_.takeFrames();
    }
    // A finished run's frame list goes back for the next run, however the run ends.
    struct KeepFrames {
        Spares& spares;
        std::vector<Frame>& frames;
        ~KeepFrames() {
            if (frames.empty()) {
                spares.keepFrames(std::move(frames));
            }
        }
    } keepFrames{spares_, frames};

    RunResult result;
    RunState run(*this, thread, me, ex, result);
    try {
        const auto checked = [&run](RunState::Next next) {
            return run.startedOver() ? run.goOnStartedOver(next) : run.failedAtOnce() ? run.stopAfterFailedRun(next) : next;
        };
        RunState::Next next = checked(run.start(entry, args, objectGroup, entryGroup));
        while (next == RunState::Next::Continue) {
            next = checked(run.step());
        }
        if (next == RunState::Next::Ended) {
            return result;
        }
    } catch (const Stop& stop) {
        result.outcome = stop.outcome;
        result.reason = stop.reason;
        result.detail = stop.detail;
    } catch (const std::exception& ex2) {
        result.outcome = Outcome::Error;
        result.reason = "exception";
        result.detail = ex2.what();
    }
    if (me != nullptr && me->thread.routeEnd != ThreadState::RouteEnd::None && inOutermostRun(*me)) {
        leaveRoute(*me);
    }

    if (!frames.empty()) {
        result.group = frames.back().group;
        result.instance = frames.back().instance;
        result.pc = frames.back().pc;
    }
    if (result.outcome == Outcome::DepthLimit || result.outcome == Outcome::StepLimit) {
        result.calls = callChain(frames);
    }
    if (result.outcome != Outcome::Sleeping) {
        for (auto f = frames.rbegin(); f != frames.rend(); ++f) {
            if (f->inUseList && std::ranges::find(result.inUse, f->runningOnId) == result.inUse.end()) {
                result.inUse.push_back(f->runningOnId);
            }
        }
        if (world_ != nullptr) {
            world_->releaseUses(frames);
        }
        frames.clear();
        thread.pendingResult.reset();
        thread.sleepTicks = 0;
    }
    return result;
}

} // namespace ts2::sim