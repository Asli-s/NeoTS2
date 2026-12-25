#pragma once

#include "formats/bhav.hpp"
#include "formats/ttab.hpp"
#include "sim/code_source.hpp"
#include "sim/find_best_interaction.hpp"
#include "sim/world.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ts2::sim {

constexpr std::size_t kGlobalCount = 256;

namespace vm_detail {
class Execution;
}

// Where an instruction's operand reads or writes its value (its data owner). "My" is the object
// running the tree. The stack object is the object the tree works on: each frame keeps its own, and a
// called tree starts with its caller's. Temps are the thread's own values, shared by all its trees.
// Params are the values the calling tree passed. Globals are the simulator's. A literal is the number.
namespace owner {
constexpr std::uint8_t kMyAttribute = 0x00;
constexpr std::uint8_t kStackObjectAttribute = 0x01;
constexpr std::uint8_t kMySemiAttribute = 0x02;
constexpr std::uint8_t kMyData = 0x03;
constexpr std::uint8_t kStackObjectData = 0x04;
constexpr std::uint8_t kStackObjectSemiAttribute = 0x05;
constexpr std::uint8_t kGlobal = 0x06;
constexpr std::uint8_t kLiteral = 0x07;
constexpr std::uint8_t kTemp = 0x08;
constexpr std::uint8_t kParam = 0x09;
constexpr std::uint8_t kStackObjectId = 0x0A;
constexpr std::uint8_t kTempByTemp = 0x0B;
constexpr std::uint8_t kMyMotives = 0x0E;
constexpr std::uint8_t kRoomByTemp = 0x17;
constexpr std::uint8_t kStackObjectSlot = 0x10;
constexpr std::uint8_t kMySlot = 0x14;
constexpr std::uint8_t kNeighborInStackObject = 0x18;
constexpr std::uint8_t kNeighborPersonData = 0x20;
// Always an error in the game.
constexpr std::uint8_t kJobData = 0x21;
// Values saved with the neighborhood the lot stands in, which scripts can only read.
constexpr std::uint8_t kNeighborhoodData = 0x22;
// Attributes all objects of my or the stack object's type share. No script of the game uses them.
constexpr std::uint8_t kMyTypeAttribute = 0x24;
constexpr std::uint8_t kStackObjectTypeAttribute = 0x25;
constexpr std::uint8_t kNeighborObjectDefinition = 0x26;
constexpr std::uint8_t kTemporaryToken = 0x27;
constexpr std::uint8_t kStackObjectTemporaryToken = 0x28;
constexpr std::uint8_t kMyArrayIterator = 0x29;
constexpr std::uint8_t kStackObjectArrayIterator = 0x2A;
constexpr std::uint8_t kMyArrayAtIterator = 0x2B;
constexpr std::uint8_t kStackObjectArrayAtIterator = 0x2C;
// My or the stack object's array (data = which) at the index in temp 0.
constexpr std::uint8_t kMyArrayAtTemp = 0x2D;
constexpr std::uint8_t kStackObjectArrayAtTemp = 0x2E;
constexpr std::uint8_t kStackObjectMotives = 0x0F;
constexpr std::uint8_t kStackObjectMotiveByTemp = 0x11;
constexpr std::uint8_t kMyPersonData = 0x12;
constexpr std::uint8_t kStackObjectPersonData = 0x13;
constexpr std::uint8_t kStackObjectTemp = 0x0D;
constexpr std::uint8_t kStackObjectDefinition = 0x15;
// The stack object's attribute whose index is in a param of the frame (data = the param).
constexpr std::uint8_t kStackObjectAttributeByParam = 0x16;
// The same for the stack object's semi-attributes.
constexpr std::uint8_t kStackObjectSemiAttributeByParam = 0x32;
constexpr std::uint8_t kLocal = 0x19;
constexpr std::uint8_t kMyPersonDataByTemp = 0x1E;
// Table from data >> 3, index from temp [data & 7].
constexpr std::uint8_t kConstantByTemp = 0x2F;
// The advertisement of motive [data] for my age group in the interaction line a check tree tests:
// its minimum, its range and its personality type. Sims only.
constexpr std::uint8_t kCheckTreeAdRange = 0x0C;
constexpr std::uint8_t kCheckTreeAdPersonality = 0x1C;
constexpr std::uint8_t kCheckTreeAdMin = 0x1D;
// 1 when the stack object's function [data] (OBJf) has an action tree, else 0.
constexpr std::uint8_t kStackObjectHasFunction = 0x23;
// My or the stack object's container slot [temp [data]].
constexpr std::uint8_t kMySlotByTemp = 0x30;
constexpr std::uint8_t kStackObjectSlotByTemp = 0x31;
// Like 0x15, but a multi-tile object's parts read their master's definition.
constexpr std::uint8_t kStackObjectMasterDefinition = 0x33;
constexpr std::uint8_t kStackObjectPersonDataByTemp = 0x1F;
constexpr std::uint8_t kConstant = 0x1A;
} // namespace owner

namespace op {
constexpr std::uint8_t kGreater = 0x00;
constexpr std::uint8_t kLess = 0x01;
constexpr std::uint8_t kEquals = 0x02;
constexpr std::uint8_t kAdd = 0x03;
constexpr std::uint8_t kSubtract = 0x04;
constexpr std::uint8_t kAssign = 0x05;
constexpr std::uint8_t kMultiply = 0x06;
constexpr std::uint8_t kDivide = 0x07;
constexpr std::uint8_t kIsFlagSet = 0x08;
constexpr std::uint8_t kSetFlag = 0x09;
constexpr std::uint8_t kClearFlag = 0x0A;
constexpr std::uint8_t kIncrementAndLess = 0x0B;
constexpr std::uint8_t kModulo = 0x0C;
constexpr std::uint8_t kAnd = 0x0D;
constexpr std::uint8_t kGreaterOrEqual = 0x0E;
constexpr std::uint8_t kLessOrEqual = 0x0F;
constexpr std::uint8_t kNotEqual = 0x10;
constexpr std::uint8_t kDecrementAndGreater = 0x11;
constexpr std::uint8_t kOr = 0x12;
constexpr std::uint8_t kXor = 0x13;
constexpr std::uint8_t kAbs = 0x14;
// "Assign 32bit Value": the left word and the one after it take the right word and the one after it.
constexpr std::uint8_t kAssign32 = 0x15;
} // namespace op

enum class Outcome { True, False, Error, Unsupported, StepLimit, DepthLimit, MissingCode, Sleeping,
                     MeRemoved };

const char* outcomeName(Outcome outcome);

struct RunResult {
    Outcome outcome = Outcome::Error;
    std::string reason;
    std::string detail;
    std::size_t steps = 0;
    std::uint32_t group = 0;
    std::uint16_t instance = 0;
    std::uint16_t pc = 0;
    // For a depth stop, the trees on the stack from the bottom up, for the log.
    std::string calls;
    // For a run that stopped with frames left, the objects those frames had in use (see
    // Frame::inUseList), the top one first: the reset that follows resets them too.
    std::vector<std::int16_t> inUse;
};

// The error text when a tree run at once waits or fails, the game's error 0x451.
inline constexpr const char* kCheckTreeBlocked = "Check tree primitive blocked completion.";

struct Limits {
    // A run stops on reaching this many primitives, or maxRaisedSteps while global 0x33 "Object
    // Error Flags" has flag 1 set (trees doing heavy work set it, relationship decay among them).
    std::size_t maxSteps = 100000;
    // A tree call or a pushed interaction fails when the stack already holds more than this many
    // frames, the game's error 0x452 "Max stack depth exceeded."
    std::size_t maxDepth = 1000;
    std::size_t maxRaisedSteps = 300000;
};

struct StepInfo {
    std::size_t depth;
    std::uint32_t group;
    std::uint16_t instance;
    std::uint16_t pc;
    const bhav::Instruction& instruction;
    const std::string& treeName;
    std::int16_t object;
};

// A line a candidate's check tree offers with Add/Change the Action String: for the pie menu in
// place of its interaction's own line, or for autonomy to weigh beside it. It is a copy of the
// candidate as it was then: its queue icon and the line as the tree had changed it so far.
struct OfferedAction {
    std::string name;
    std::array<std::int16_t, 4> params{};
    enum class Disabled { No, Propagating, NonPropagating } disabled = Disabled::No;
    InteractionIcon icon;
    std::optional<ttab::Interaction> line;
};

// Puts an interaction at the end of a Sim's queue (a pie menu choice), as Push Interaction does.
void queueInteraction(SimObject& sim, const QueuedInteraction& interaction);
// The player's click on a queue icon: a waiting interaction leaves the queue at once. The running
// one is marked cancelled and the Sim's Priority (person data 0x21) drops to 0, which tells its
// scripts to finish. Either way the interactions linked with it are dropped. False when the Sim
// has no such interaction or it is cancelled already. The game also runs a waiting one's Queue
// Skipped function, which is not done here yet.
bool cancelInteraction(World& world, SimObject& sim, std::uint32_t id);

// Person data "age" (0x3A) of a new character from its age flag: baby 0x20, toddler 1, child 2, teen 4,
// adult 8, young adult 0x40, anything else an elder.
std::int16_t newCharacterAge(int flag);

class Vm {
public:
    explicit Vm(CodeSource& code, Limits limits = {}, World* world = nullptr);

    RunResult run(ThreadState& thread, std::uint32_t objectGroup, std::uint16_t entry,
                  std::span<const std::int16_t> args = {});
    RunResult run(SimObject& me, std::uint16_t entry, std::span<const std::int16_t> args = {});

    // Runs code owned by another object's group as "me", like an interaction: a Sim using
    // the fridge runs the fridge's private and semi-global BHAVs and constants in its own thread.
    RunResult run(SimObject& me, std::uint32_t codeGroup, std::uint16_t entry,
                  std::span<const std::int16_t> args = {});

    RunResult resume(ThreadState& thread, std::uint32_t objectGroup);
    RunResult resume(SimObject& me);

    // Runs tree `tree` of `codeGroup` for `me` on a thread of its own until it ends, leaving `me`'s
    // own thread alone: how the game runs an object's Load and Init functions while a lot loads.
    RunResult runOnce(SimObject& me, std::uint32_t codeGroup, std::uint16_t tree, std::span<const std::int16_t> args = {});
    // Whether `object`'s thread, or a tree run for it, is running right now.
    bool isRunning(const SimObject& object) const;
    // Whether a tree run at once for `object`, on top of its own thread, is running right now.
    bool inNestedRun(const SimObject& object) const;
    // Drops what `object`'s thread runs, for a reset. A run of it in progress goes on with what the
    // reset puts there instead.
    void dropFrames(SimObject& object);

    // Runs tree `tree` of `codeGroup` to its end at once as `who`, on top of its own thread and on
    // its temps, as a message handler runs: how the wants manager runs a want's checkTree on the
    // wants controller.
    RunResult runOnObjectNow(SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                             std::span<const std::int16_t> args) {
        return runOnTop(who.thread, &who, codeGroup, tree, stackObject, args);
    }
    // Moves the objects of a Sim's reaches that lost their script (see SimObject::leftReaches) once
    // the reach clip gets there. True unless a tree it ran stopped.
    RunResult finishLeftReaches(SimObject& sim);
    // Whether tree `tree` exists for code of `codeGroup` (global, the group's own or its semi-global).
    bool hasTree(std::uint32_t codeGroup, std::uint16_t tree);

    // Makes a new object of type `guid` out of the world, stamped with its birth and worth its price,
    // and starts it as Create New Object Instance does (its Init runs and its Main runs until it first
    // waits). Null when the type is unknown. `inNoRoom` puts it in room -1 (object data 0x1D) before
    // its Init, as an object kept out of the world is.
    SimObject* create(std::uint32_t guid, bool inNoRoom = false);
    // Makes the parts of the multi-tile object of master `guid` out of the world and starts them as
    // Create New Object Instance does. The lead, or null when the type is unknown or has no parts.
    SimObject* createMultiTile(std::uint32_t guid);
    // Makes an inventory token into an object again, out of the world, as the inventory panel and
    // Inventory:createObjectFromToken do: the objects of object archive `archive` when it names one
    // (their Load functions given `params`), else a new object of type `guid`. Returns its id, 0 when
    // nothing could be made, as when the archive is missing.
    std::int16_t objectFromToken(std::uint32_t guid, std::uint32_t archive, std::span<const std::int16_t> params);

    // Takes an object off the lot as Remove Object Instance does. It is deleted as the tick or load ends.
    void removeObject(SimObject& object);

    // As Make New Character does from the human template, or a large dog (species 1), small dog (2) or
    // cat (3) from the template type `templateGuid` in the outfit `outfit`. Nothing without a neighborhood.
    std::optional<std::int16_t> addNewCharacter(int age, int gender);
    std::optional<std::int16_t> addNewPet(int species, int age, int gender, std::uint32_t templateGuid, std::uint32_t outfit);

    // Runs an event tree for `me` as the game does, on top of whatever `me` is running: until it
    // ends, with `stackObject` as its stack object and sharing `me`'s temps. With `keepTemps` my
    // temps are put back as they were before it. It counts its own steps from 0 against the step
    // limit, and the run it interrupts gets its own count back after.
    RunResult runEvent(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                       std::span<const std::int16_t> args, bool keepTemps = false);

    // Runs an interaction's check tree as `me` on a thread of its own sharing `me`'s temps, on a copy
    // of `line` (see owner::kCheckTreeAdMin). With `icon` it checks a candidate (a pie menu line or one
    // autonomy weighs): Add/Change the Action String offers lines into `offered` and sets the queue icon
    // in `icon`. Without it, that primitive changes the Sim's running interaction as anywhere else.
    RunResult runCheck(SimObject& me, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                       std::span<const std::int16_t> args, const ttab::Interaction& line, std::vector<OfferedAction>& offered,
                       InteractionIcon* icon = nullptr);
    // That copy as the last check tree left it.
    const std::optional<ttab::Interaction>& testedLine() const { return testedLine_; }

    // The world the VM runs in. Null when it runs trees without one.
    const World* world() const { return world_; }

    std::array<std::int16_t, kGlobalCount> globals{};
    std::function<void(const StepInfo&)> onStep;
    // Called when a Sim takes an interaction from its queue and starts it, or starts autonomy's pick.
    std::function<void(const SimObject& sim, const QueuedInteraction& interaction)> onInteractionStart;
    // Resets a Sim that has to drop everything because an object it is using goes away (see
    // forgetObject), or an object whose reset waited for a tree run at once to return. Without it, a
    // call that needs such a reset stops as unsupported.
    std::function<void(SimObject& sim)> resetSim;
    // Seeded from the lot's saved state when it has one. What the game starts from without one is not
    // known yet.
    SimRandom rng{0x5132};

private:
    // entryGroup: where the entry tree is, when it isn't where its number says.
    RunResult execute(ThreadState& thread, std::uint32_t objectGroup, SimObject* me,
                      const std::uint16_t* entry, std::span<const std::int16_t> args,
                      std::optional<std::uint32_t> entryGroup = std::nullopt);
    RunResult runThread(ThreadState& thread, std::uint32_t objectGroup, SimObject* me, const std::uint16_t* entry,
                        std::span<const std::int16_t> args, std::optional<std::uint32_t> entryGroup);
    // Starts an object made by Create New Object Instance, before the primitive returns.
    void startCreated(SimObject& created, const ObjectType& type);
    // Sets the person data of a Sim just made or started over.
    void resetPersonData(SimObject& sim, const ObjectType& type);
    void markVisitor(SimObject& created);
    bool inLotHousehold(const SimObject& sim) const;
    // Starts the parts of a multi-tile object made the same way, lead first.
    void startCreatedParts(std::span<SimObject* const> parts);
    // The reset and Init both start with, before Main runs. `resetCreatedParts` does all parts.
    void resetCreated(SimObject& created, const ObjectType& type);
    void resetCreatedParts(std::span<SimObject* const> parts);
    // Starts an object over where it stands (Generic Sims Call 0x4F): the reset and Init of a new
    // object, its attributes cleared, Main from its next turn. A multi-tile lead takes its parts along
    // and another part is reset alone without Init. A Sim takes its person data from its neighbor
    // again, and its running interaction ends while its queue, clothes, needs and animations stay. It
    // stops walking or turning where it is, and an object it reaches for still changes hands. An
    // object whose own code runs right now goes on in its new Main at once.
    void startOver(std::int16_t object);
    void endRunningInteraction(SimObject& sim);
    // Ends the walk or turn of a Sim started over or reset.
    void leaveRoute(SimObject& sim);
    // Whether only one run of `object` is in progress.
    bool inOutermostRun(const SimObject& object) const;
    // Sets what a primitive needs from the VM to run trees and start objects.
    void connect(vm_detail::Execution& ex, ThreadState& thread, SimObject* me);
    // Every Sim but `object` forgets it at once (Generic Sims Call 0x0D). A Sim reset by this whose own
    // code runs right now goes on in its new Main.
    void tellSimsObjectGoes(std::int16_t object);
    // A check tree run by a primitive, as Vm::runCheck runs it, with the step limit to itself. The line
    // it tests is put back afterwards. `offered` (if set) receives the lines it offers.
    RunResult checkFromTree(SimObject& who, std::uint32_t codeOwner, std::uint16_t tree, std::int16_t stackObject,
                            std::span<const std::int16_t> args, const ttab::Interaction& line, ttab::Interaction& changed,
                            InteractionIcon* icon, std::vector<OfferedAction>* offered);
    // Lets go of what a nested thread's frames still use, and drops them, when its run waited.
    void releaseWaiting(ThreadState& nested);
    // A tree run to its end at once on top of `thread`'s own stack, as `me`, on its temps (a message handler).
    RunResult runOnTop(ThreadState& thread, SimObject* me, std::uint32_t codeGroup, std::uint16_t tree,
                       std::int16_t stackObject, std::span<const std::int16_t> args);
    // A tree run to its end at once on a scratch thread, as `who`, counting its own steps.
    RunResult runNow(SimObject& who, std::uint32_t codeGroup, std::uint16_t tree, std::int16_t stackObject,
                     std::span<const std::int16_t> args);

    class RunState;
    // Runs started by primitives (check trees and the like) nest at most this deep.
    static constexpr int kMaxNestedRuns = 8;

    CodeSource& code_;
    Limits limits_;
    World* world_;
    int nestedRuns_ = 0;  // synchronous runs started by primitives (check trees), in progress
    // Runs started inside a run share its step count, apart from those the game counts on their own
    // (check trees, Run Tree by Name on another object), which kMaxNestedRuns keeps few.
    int activeRuns_ = 0;
    std::size_t stepsUsed_ = 0;
    // The step limit now, one for every thread as the game's: raised by a step that sees global 0x33
    // flag 1 set, and lowered again by one that sees it clear.
    std::size_t stepLimit_ = limits_.maxSteps;
    std::vector<OfferedAction>* offered_ = nullptr;  // while a candidate's check tree runs
    InteractionIcon* candidateIcon_ = nullptr;       // that candidate's queue icon
    // A copy of the interaction line last tested. Like the game, it is kept after the check tree ends.
    // It starts as an empty line, so a check tree run with no interaction tested, like a function's
    // check tree in Find Best Object for Function, reads and writes advertisements that start at 0.
    std::optional<ttab::Interaction> testedLine_{std::in_place};
    // The thread and the object of each run in progress.
    std::vector<std::pair<const ThreadState*, const SimObject*>> running_;
    // The frames of objects started over or reset while their own code ran. Primitives still working
    // on them refer to them, so they stay until no run is in progress.
    std::vector<std::vector<Frame>> replacedFrames_;
    std::optional<AutonomyTunings> autonomyTunings_;  // read from the game's tunings on first use
    CheckTreeKinds checkTreeKinds_{code_};

    // Emptied frame lists and frame values, kept for the next tree call so that check trees, which
    // make and drop many frames each tick, don't allocate them again.
    class Spares {
    public:
        std::vector<std::int16_t> take() { return pop(values_); }
        void keep(std::vector<std::int16_t>&& v) { push(values_, std::move(v)); }
        std::vector<Frame> takeFrames() { return pop(frames_); }
        void keepFrames(std::vector<Frame>&& v) { push(frames_, std::move(v)); }

    private:
        static constexpr std::size_t kMax = 64;
        template <typename T>
        static T pop(std::vector<T>& from) {
            if (from.empty()) {
                return {};
            }
            T v = std::move(from.back());
            from.pop_back();
            return v;
        }
        template <typename T>
        static void push(std::vector<T>& to, T&& v) {
            if (to.size() < kMax && v.capacity() > 0) {
                v.clear();
                to.push_back(std::move(v));
            }
        }
        std::vector<std::vector<std::int16_t>> values_;
        std::vector<std::vector<Frame>> frames_;
    };
    Spares spares_;
};

} // namespace ts2::sim
