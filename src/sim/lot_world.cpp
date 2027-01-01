#include "sim/lot_world.hpp"

#include "sim/ground_click.hpp"
#include "sim/object_reset.hpp"
#include "sim/pie_menu.hpp"
#include "sim/relationship_table.hpp"
#include "sim/route_destinations.hpp"
#include "sim/step_over.hpp"
#include "sim/type_signature.hpp"
#include "sim/vm_execution.hpp"

#include "content/animation_lists.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ts2::sim {

namespace {

constexpr std::uint32_t kPlaceholderGuid = 0x3C08965F;

// Whether a saved position fits the engine's 16.16 fixed point.
bool fitsFixedPoint(float v) { return std::isfinite(v) && std::fabs(v) < 32767.0f; }

std::string hex(std::uint32_t value) {
    char buffer[11];
    std::snprintf(buffer, sizeof(buffer), "0x%08X", value);
    return buffer;
}

template <std::size_t N>
bool copyInto(std::array<std::int16_t, N>& to, const std::vector<std::int16_t>& from) {
    std::copy_n(from.begin(), std::min(N, from.size()), to.begin());
    return from.size() <= N;
}

template <std::size_t N>
bool copyInto(LazyArray<std::int16_t, N>& to, const std::vector<std::int16_t>& from) {
    std::copy_n(from.begin(), std::min(N, from.size()), to.begin());
    return from.size() <= N;
}

bool startedByRoute(const std::vector<Frame>& frames, std::size_t frame) {
    const Frame& below = frames[frame - 1];
    const std::uint16_t opcode = below.code->instructions[below.pc].opcode;
    return opcode == vm_detail::kGoToRoutingSlotOpcode || opcode == vm_detail::kGoToRelativePositionOpcode ||
           opcode == vm_detail::kTurnBodyTowardsOpcode;
}

// A Sim's saved runs (the trees started on its stack as runs of their own) and whether its running
// interaction was a blank one, as the game loads them with the stack. The saved use count of the object
// each run is on includes that run, so the object is let go of when the run returns. Those of walks and
// turns are left to restoreRouteUses.
void restoreRuns(const xobj::PersonState& saved, SimObject& object) {
    std::vector<Frame>& frames = object.thread.frames;
    for (const auto& run : saved.runs) {
        // Only a broken save holds a negative depth. That run is left out.
        if (run.depth < 0) {
            continue;
        }
        const auto depth = static_cast<std::size_t>(run.depth);
        object.runDepths.push_back(depth);
        if (depth >= 2 && depth <= frames.size() && frames[depth - 1].runningOnId == run.object && !startedByRoute(frames, depth - 1)) {
            frames[depth - 1].inUseList = true;
        }
    }
    object.currentInteraction =
        xobj::isBlank(saved.running) ? SimObject::CurrentInteraction::Blank : SimObject::CurrentInteraction::Started;
    if (xobj::isBlank(saved.running)) {
        object.blankId = static_cast<std::uint16_t>(saved.running.id);
    }
    // The motive changes it was saved with go on (a Sim on the toilet keeps filling its bladder). A
    // broken save's change of a motive the Sim doesn't have, or of a value that isn't a number, is left
    // out, and at most 64 are kept, as Set Motive Change keeps.
    constexpr std::size_t kMaxMotiveChanges = 64;
    for (const auto& entry : saved.entries) {
        if (entry.key < 0 || static_cast<std::size_t>(entry.key) >= object.motives.size() || !std::isfinite(entry.value1) ||
            !std::isfinite(entry.value2) || object.motiveChanges.size() >= kMaxMotiveChanges) {
            continue;
        }
        object.motiveChanges.push_back({static_cast<std::uint8_t>(entry.key), entry.value1, entry.value2});
    }
}

// Which frame runs the saved sub-interaction, none when it has returned.
std::optional<std::size_t> savedSubFrame(const xobj::PersonState& saved, const std::vector<Frame>& frames) {
    const auto startedAtOnce = [&](const xobj::SavedRun& run) {
        if (run.depth < 2 || static_cast<std::size_t>(run.depth) > frames.size()) {
            return false;
        }
        const Frame& below = frames[static_cast<std::size_t>(run.depth) - 2];
        const auto& at = below.code->instructions[below.pc];
        return at.opcode == vm_detail::kIdleForInputOpcode && (at.operands[4] & 0x01) != 0;
    };
    if (const std::size_t first = saved.subStartCount; first > 0 && first < saved.runs.size() && startedAtOnce(saved.runs[first])) {
        return static_cast<std::size_t>(saved.runs[first].depth) - 1;
    }
    // BUGFIX: NeoTS2 up to 0.4.8 saved no count, so the last run on the sub-interaction's object is taken.
    for (auto run = saved.runs.rbegin(); run != saved.runs.rend(); ++run) {
        if (startedAtOnce(*run) && frames[static_cast<std::size_t>(run->depth) - 1].runningOnId == saved.runningSub->target) {
            return static_cast<std::size_t>(run->depth) - 1;
        }
    }
    return std::nullopt;
}

// An interaction a Sim was saved with, as the lot gives it back. The fields the save keeps that the
// engine does not work from yet are left out, so a restored interaction shows and links as the game
// had it. Nothing for a blank one, which stands for a Sim with nothing to do.
std::optional<QueuedInteraction> restoredInteraction(const xobj::SavedInteraction& saved, const World& world) {
    if (xobj::isBlank(saved)) {
        return std::nullopt;
    }
    QueuedInteraction out;
    out.object = saved.target;
    if (const SimObject* object = world.find(saved.target)) {
        out.group = object->group;
    }
    // A line of -1 means the interaction runs a tree of its own rather than one of the object's lines.
    out.index = saved.index >= 0 ? static_cast<std::uint16_t>(saved.index) : 0;
    out.ownTree = saved.index < 0;
    out.action = saved.tree;
    out.priority = static_cast<std::int16_t>(std::clamp(saved.priority, static_cast<std::int32_t>(INT16_MIN),
                                                        static_cast<std::int32_t>(INT16_MAX)));
    for (std::size_t i = 0; i < out.args.size(); ++i) {
        out.args[i] = static_cast<std::int16_t>(saved.values[i]);
    }
    out.name = saved.name;
    out.iconObject = saved.iconObject > 0 ? saved.iconObject : 0;
    out.noIconObject = saved.iconObject < 0;
    // The icon object is the interaction's second object, the Sim a social is with.
    out.partner = out.iconObject;
    out.iconGuid = static_cast<std::uint32_t>(saved.iconGuid);
    out.iconIndex = static_cast<std::uint32_t>(saved.iconIndex);
    out.nested = saved.lineFlag2 != 0;
    // The save gives an interaction its own number and the number of the one it is linked with, so
    // a social's two halves still drop together.
    out.linkId = static_cast<std::uint16_t>(saved.id);
    out.savedId = static_cast<std::uint16_t>(saved.id);
    out.linkedId = static_cast<std::uint16_t>(saved.linkId);
    constexpr std::int32_t kMarkedAutonomous = 0x400;
    out.markedAutonomous = (saved.flags & kMarkedAutonomous) != 0;
    constexpr std::int32_t kCancelled = 0x100;
    out.cancelled = (saved.flags & kCancelled) != 0;
    constexpr std::int32_t kHoldsContinuations = 0x4000;
    out.holdsContinuations = (saved.flags & kHoldsContinuations) != 0;
    return out;
}

// The interactions a Sim was saved running and waiting to run, given back to it.
void restoreQueue(const xobj::PersonState& saved, SimObject& object, World& world) {
    const auto take = [&](const xobj::SavedInteraction& from) -> Boxed<QueuedInteraction> {
        auto one = restoredInteraction(from, world);
        if (!one) {
            return {};
        }
        one->id = ++object.nextInteractionId;
        return Boxed<QueuedInteraction>(*one);
    };
    object.running = take(saved.running);
    if (saved.runningSub) {
        object.runningSub = take(*saved.runningSub);
    }
    for (const auto& from : saved.queue) {
        if (auto one = restoredInteraction(from, world)) {
            one->id = ++object.nextInteractionId;
            object.queue.push_back(std::move(*one));
        }
    }
    // The game keeps nested interactions waiting in a queue of their own.
    for (const auto& from : saved.subQueue) {
        if (auto one = restoredInteraction(from, world)) {
            one->id = ++object.nextInteractionId;
            one->nested = true;
            object.queue.push_back(std::move(*one));
        }
    }
    object.interrupted = take(saved.interrupted);
    // The interaction and the sub-interaction end when their frames return.
    std::vector<Frame>& frames = object.thread.frames;
    for (Frame& f : frames) {
        if (f.runsInteraction) {
            f.interactionId = object.running ? object.running->id : 0;
        }
    }
    if (object.runningSub && !frames.empty()) {
        if (const auto at = savedSubFrame(saved, frames)) {
            frames[*at].runsInteraction = true;
            frames[*at].interactionId = object.runningSub->id;
        } else {
            vm_detail::endSubInteraction(object);
        }
    }
    // A social animation is named for the second object of the running sub-interaction, else of the
    // running interaction, so a social saved halfway through plays on with the same Sim.
    if (const Boxed<QueuedInteraction>& with = object.runningSub ? object.runningSub : object.running) {
        object.interactionPartner = with->partner != 0 ? with->partner : with->object;
    }
    if (object.running) {
        // The queue shows the interaction it runs by the Sim's own action picture, which a script
        // can change while it runs, so the one the save held is put back there too.
        object.actionString = object.running->name;
        object.actionIconObject = object.running->icon();
        object.actionIconGuid = object.running->iconGuid;
        object.actionIconIndex = object.running->iconIndex;
    }
}

// A tree above a route's frame was pushed by the route, and the routing primitive runs again once it returns.
// BUGFIX: a step-aside names no frame. In the original its end counts as the Sim's arrival and the walk is
// lost. Here the walk goes on.
void resumeRoutes(const std::vector<lotrecords::RouteObject>& routes, const std::array<std::uint16_t, 4>* pause, std::vector<Frame>& frames) {
    auto above = frames.rbegin();
    for (auto route = routes.rbegin(); route != routes.rend(); ++route) {
        const auto f = std::find_if(above, frames.rend(), [&](const Frame& frame) {
            const std::uint16_t opcode = frame.code->instructions[frame.pc].opcode;
            return frame.instance == route->tree && frame.pc == route->node &&
                   (opcode == vm_detail::kGoToRoutingSlotOpcode || opcode == vm_detail::kGoToRelativePositionOpcode);
        });
        if (f == frames.rend()) {
            continue;
        }
        f->resumedRoute = *route;
        if (f != frames.rbegin()) {
            std::prev(f)->callerReruns = true;
        }
        if (pause != nullptr) {
            std::ranges::transform(*std::exchange(pause, nullptr), f->resumedPause.emplace().begin(),
                                   [](std::uint16_t w) { return static_cast<std::int16_t>(w); });
        }
        above = std::next(f);
    }
}

std::optional<std::string> restoreStack(const content::Lot& lot, const content::LotObject& saved,
                                        SimObject& object, CodeSource& code) {
    if (!saved.state.tail) {
        return std::nullopt;
    }
    std::vector<Frame> frames;
    // The frame below is an Idle for Input that started this one from the queue.
    bool startedBelow = false;
    for (const auto& s : saved.state.tail->stack) {
        const auto* ownerEntry = lot.types.find(static_cast<std::uint16_t>(s.codeOwner));
        const auto* owner = ownerEntry ? code.objectType(ownerEntry->guid) : nullptr;
        if (!owner) {
            return "stack frame's code owner has no definition";
        }
        const auto tree = static_cast<std::uint16_t>(s.treeId);
        const std::uint32_t group = tree < 0x1000   ? kGlobalGroup
                                    : tree < 0x2000 ? owner->group
                                                    : code.semiGlobalGroup(owner->group);
        auto bhav = code.behavior(group, tree);
        if (!bhav) {
            return "stack frame's tree not found: " + hex(group) + " " + std::to_string(tree);
        }
        if (s.node >= bhav->instructions.size()) {
            return "stack frame's node is past the end of its tree";
        }
        Frame f;
        f.group = group;
        f.codeOwner = owner->group;
        f.instance = tree;
        f.pc = s.node;
        f.params = s.params;
        f.params.resize(std::max<std::size_t>({4, bhav->argCount, f.params.size()}), 0);
        f.locals = s.locals;
        f.locals.resize(std::max<std::size_t>(bhav->localCount, f.locals.size()), 0);
        f.stackObjectId = s.objectId;
        f.runningOnId = s.value2 != 0 ? s.value2 : static_cast<std::int16_t>(object.id);
        // The value after the locals is the frame's waiting flag: 1 when the primitive at its node
        // has pushed the frame above it and runs again once that returns. For Idle for Input that
        // frame is the interaction it started. One that starts a sub-interaction doesn't wait.
        f.callerIdlesAgain = f.runsInteraction = f.inUseList = startedBelow;
        const auto& at = bhav->instructions[f.pc];
        startedBelow = f.idleStarted = s.value3 == 1 && at.opcode == vm_detail::kIdleForInputOpcode && (at.operands[4] & 0x01) == 0;
        f.code = std::move(bhav);
        frames.push_back(std::move(f));
    }
    if (!frames.empty()) {
        // A Sleep saved part way through goes on for the ticks the object map kept for it, then is true.
        // It doesn't start over.
        const auto& waits = lot.objectMap.waitTicks;
        const auto wait = static_cast<std::size_t>(object.id) - 1;
        const Frame& top = frames.back();
        if (wait < waits.size() && waits[wait] > 0 && top.code->instructions[top.pc].opcode == vm_detail::kSleepOpcode) {
            object.thread.pendingResult = true;
            object.thread.sleepTicks = waits[wait] + 1;
        }
        if (const auto routes = lot.savedRoutes.find(object.id); routes != lot.savedRoutes.end()) {
            const auto pause = lot.savedRoutePauses.find(object.id);
            resumeRoutes(routes->second, pause != lot.savedRoutePauses.end() ? &pause->second : nullptr, frames);
        }
        if (object.isPerson() && std::ranges::any_of(frames, [](const Frame& f) { return f.resumedRoute.has_value(); })) {
            object.personData[vm_detail::kOnRoutePersonData] = 1;
        }
        object.thread.frames = std::move(frames);
        object.thread.stackObjectId = saved.state.tail->stack.front().objectId;
    }
    return std::nullopt;
}

// 0 (never hurried) up to the largest Hurry Speed's rate, anything else 1.
float savedHurryRate(const cobject::SavedAnimation& a) {
    const float most = *hurriedRate(std::numeric_limits<std::int16_t>::max());
    return a.hurryRate >= 0 && a.hurryRate <= most ? a.hurryRate : 1.0f;
}

bool wasHurried(const cobject::SavedAnimation& a) {
    const float rate = savedHurryRate(a);
    return rate > 0 && rate != 1;
}

// Whether a saved clip's speed, before it was hurried, is one an Animate primitive's speed byte can give.
bool playableRate(const cobject::SavedAnimation& a) {
    constexpr float kMinRate = -128.0f / 32, kMaxRate = 127.0f / 32;
    const float hurry = savedHurryRate(a);
    const float rate = hurry > 0 ? a.rate / hurry : a.rate;
    // A hurried speed is rounded, so the limits have a little room.
    constexpr float kRoom = 0.001f;
    return std::isfinite(rate) && rate >= kMinRate - kRoom && rate <= kMaxRate + kRoom;
}

// Whether a clip played forwards is further in than it could have come since it started.
bool startedPartway(const cobject::SavedAnimation& a) {
    return a.atMs && a.rate > 0 && *a.atMs > (static_cast<double>(a.startedMsAgo) + 1) * a.rate;
}

// A clip played backwards goes by its start alone, as its length isn't known while the lot loads.
void restorePace(const cobject::SavedAnimation& a, ClipPace& pace, double nowMs) {
    pace.hurryRate = savedHurryRate(a);
    pace.fadesPast = a.fadesPast;
    if ((wasHurried(a) || startedPartway(a)) && a.atMs && a.rate > 0) {
        pace.fromMs = nowMs - msToReach(*a.atMs, 0, a.rate);
    }
}

// The walk sets pushed onto a Sim. A set's halves come in pairs, so a broken save's odd one is left
// out, and so are more than a Sim can have. An entry past the list leaves the Sim's own run in use,
// as a new Sim has it.
void restoreWalkSets(const content::Lot& lot, std::uint32_t id, SimObject& sim) {
    const auto found = lot.savedWalks.find(id);
    if (found == lot.savedWalks.end()) {
        return;
    }
    const cobject::SavedWalks& saved = found->second;
    const std::size_t pairs = std::min(saved.sets.size() / 2, kMostPushedWalkSets);
    sim.walkSets.clear();
    for (std::size_t i = 0; i < pairs; ++i) {
        PushedWalkSet& set = sim.walkSets.emplace_back();
        for (std::size_t half = 0; half < set.parts.size(); ++half) {
            for (const auto& [name, speed] : saved.sets[i * 2 + half].clips) {
                set.parts[half].saved.push_back({name, speed});
            }
        }
        set.staysInContainer = (saved.sets[i * 2 + 1].id & cobject::kWalkSetStays) != 0;
    }
    const auto entries = static_cast<std::uint32_t>(sim.newestWalkEntry()) + 2;
    sim.walkEntry = saved.entry < entries ? static_cast<std::int32_t>(saved.entry) : kOwnRunEntry;
}

// How many plays an overlay was started with. A save holds the plays left, while its length spans all of
// them. The saved number is kept when the times don't fit a whole number of plays. NeoTS2 up to 0.4.7
// saved all the plays, which can't always be told apart.
std::int16_t playsStartedWith(const cobject::SavedAnimation& a) {
    constexpr int kMostPlays = 0x7FFF;
    const auto left = static_cast<std::int16_t>(std::clamp(a.plays, -1, kMostPlays));
    if (left < 1 || !a.lengthMs || !a.atMs || a.fadesPast != 0 || !playableRate(a) || !(a.rate > 0)) {
        return left;
    }
    const double finishedMs = a.startedMsAgo - static_cast<double>(*a.atMs) / a.rate;
    const double leftMs = *a.lengthMs - finishedMs;
    const double finished = finishedMs > 0 && leftMs > 0 ? std::round(left * finishedMs / leftMs) : 0;
    const double playMs = *a.lengthMs / (left + finished);
    // Both saved times are cut to whole milliseconds, the one into the play at the clip's own speed.
    const double roomMs = 1 + 1 / static_cast<double>(a.rate);
    const bool fits = std::fabs(finishedMs - finished * playMs) <= roomMs && *a.atMs / static_cast<double>(a.rate) <= playMs + roomMs;
    return fits && left + finished <= kMostPlays ? static_cast<std::int16_t>(left + finished) : left;
}

// The overlays an object was playing when the lot was saved, carrying on from where they were. Only
// playing ("state 1") overlays come back. A Sim's Animate Sim clip comes back by restoreSimClip and
// an object's Animate Object clip by restoreObjectClip. A Sim's look comes back by restoreLook.
void restoreOverlays(const content::Lot& lot, std::uint32_t id, SimObject& object, CodeSource& code, double nowMs) {
    const auto saved = lot.savedAnimations.find(id);
    if (saved == lot.savedAnimations.end()) {
        return;
    }
    static constexpr std::array<int, 5> kPriorityLayers{1, 3, 5, 7, 0};
    for (const auto& a : saved->second) {
        const auto layer = std::find(kPriorityLayers.begin(), kPriorityLayers.end(), a.layer);
        // An Animate Object clip ("obj") is restoreObjectClip's, on whatever layer a broken save puts it.
        if (a.kind != cobject::SavedAnimation::Kind::Clip || a.state != 1 || layer == kPriorityLayers.end() ||
            a.type.size() != 3 || a.type[0] != 'o' || a.type == "obj") {
            continue;
        }
        // The save doesn't say where a hand's grip clip reaches, and the reach starts over with its own.
        std::string name = a.name;
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (name.ends_with("-iktransjig")) {
            continue;
        }
        PlayingOverlay o;
        o.name = a.name;
        o.flipped = a.flipped;
        if (playableRate(a) && a.rate != 0) {
            o.speed = a.rate;
        }
        restorePace(a, o.pace, nowMs);
        // Saved values out of range are read as Animate Overlay reads its own (a weight outside 0-1 is 1).
        const double played = a.startedMsAgo;
        o.startMs = nowMs - played;
        o.restoredAtMs = nowMs;
        o.lengthMs = a.lengthMs && !std::isnan(*a.lengthMs) ? std::max(*a.lengthMs, 0.0f) : 0.0f;
        o.plays = playsStartedWith(a);
        o.weight = a.weight >= 0 && a.weight <= 1 ? a.weight : 1.0f;
        o.priority = static_cast<std::uint8_t>(layer - kPriorityLayers.begin());
        // The saved kind lets Animate Stop by kind stop it, so a saved idle stops when the Sim walks.
        if (a.category && *a.category >= 0 && *a.category <= content::animation_category::kReceptivity) {
            o.category = static_cast<std::uint8_t>(*a.category);
        }
        o.stackObject = a.eventObject;
        o.ikTarget = a.ikObject > 0 ? a.ikObject : 0;
        o.savedAnchor = AnimationAnchor{a.anchorObject, a.anchorName};
        // Its events run its tree in the code of the type its event GUID names. A GUID that names no
        // installed type leaves it no code, so it plays without its events. The game always writes a
        // GUID with a tree, and older NeoTS2 saves wrote 0.
        if (const ObjectType* owner = code.objectType(a.eventObjectGuid)) {
            o.codeOwner = owner->group;
            o.eventTree = a.eventTree;
        }
        // Its saved blend curve gives its fades: a weight-shift pose held between its start and reverse
        // clips has none, so it hands over at full weight instead of fading out first.
        if (a.lengthMs) {
            o.blendsIn = a.fadeInMs > 0;
            o.blendsOut = a.fadeOutMs > 0;
            o.blendInMs = a.fadeInMs;
            o.blendOutMs = a.fadeOutMs;
        }
        o.blendingOut = o.plays >= 0 && played >= o.lengthMs - o.blendOutMs.value_or(kOverlayBlendMs);
        object.overlays.push_back(std::move(o));
    }
}

// A walking Sim's look at the point ahead (the game's "Routing - Eye Attractor") is left out, as a walk
// carried on here has no such point.
void restoreLook(const content::Lot& lot, std::uint32_t id, SimObject& sim, CodeSource& code, double nowMs) {
    constexpr float kMostTurn = 3.1416f;
    const auto saved = lot.savedAnimations.find(id);
    if (saved == lot.savedAnimations.end()) {
        return;
    }
    std::size_t entry = 0;
    for (const auto& a : saved->second) {
        if (!a.look) {
            continue;
        }
        const std::size_t at = entry++;
        const cobject::SavedLook& look = *a.look;
        const std::uint32_t kind = look.point >> 12, slot = look.point & 0xFFF;
        const auto target = std::ranges::find_if(lot.objects, [&](const content::LotObject& o) { return static_cast<std::int16_t>(o.id) == a.ikObject; });
        const bool usable = look.state >= kLookTurningTo && look.state < kLookDone && look.towards > 0 && look.away > 0 &&
                            std::isfinite(look.towards) && std::isfinite(look.away) && std::isfinite(look.leftMs) && kind <= 3 && slot <= 0xFF &&
                            std::ranges::all_of(look.angles, [&](float v) { return std::abs(v) <= kMostTurn; });
        const bool there = a.ikObject == -1 || (target != lot.objects.end() && !(target->type && target->type->guid == kEyeAttractorGuid));
        if (!usable || !there) {
            continue;
        }
        LookRequest r;
        r.id = ++sim.looksStarted;
        r.startMs = nowMs - a.startedMsAgo;
        r.towards = look.towards;
        r.away = look.away;
        r.untilStopped = r.forever = look.holdLeftMs == cobject::SavedLook::kUntilStopped;
        r.remainingMs = r.forever ? -1.0f : static_cast<float>(std::max(look.holdLeftMs, 0));
        r.noEarlyExit = look.noEarlyExit;
        r.state = look.state;
        r.weight = a.weight >= 0 && a.weight <= 1 ? a.weight : 1.0f;
        r.hurryRate = savedHurryRate(a);
        if (const auto& fade = look.fade; fade && fade->from >= 0 && fade->from <= 1 && fade->to >= 0 && fade->to <= 1 &&
                                          std::isfinite(fade->begin) && std::isfinite(fade->length)) {
            r.envelope = LookEnvelope{fade->from, fade->to, fade->begin, fade->length};
        }
        const ObjectType* owner = code.objectType(a.eventObjectGuid);
        sim.look.resume(r, look.angles, look.leftMs, nowMs);
        sim.lookTargets = {{r.id, a.ikObject, static_cast<std::uint8_t>(kind), static_cast<std::uint8_t>(slot), look.checksRoom,
                            owner != nullptr ? a.eventTree : std::uint16_t{0}, owner != nullptr ? owner->group : 0, a.eventObject}};
        sim.restoredLook = SimObject::RestoredLook{r.id, at, nowMs};
        return;
    }
}

// The Animate Sim clip a Sim was playing when the lot was saved. Its type names its priority: "sil"
// low, "sim" medium, "sih" high, "siu" underlay. A rate outside what Animate Sim's speed byte can
// give, or 0, is left out, and the clip then starts as the operands say.
void restoreSimClip(const content::Lot& lot, std::uint32_t id, SimObject& object) {
    const auto saved = lot.savedAnimations.find(id);
    if (saved == lot.savedAnimations.end()) {
        return;
    }
    const auto animateSim = [](const std::string& type) { return type == "sil" || type == "sim" || type == "sih" || type == "siu"; };
    for (const auto& a : saved->second) {
        if (a.kind == cobject::SavedAnimation::Kind::Clip && a.state == 1 && animateSim(a.type) && a.rate != 0 && playableRate(a)) {
            object.resumedClip = SimObject::ResumedClip{a.name, a.rate, static_cast<double>(a.startedMsAgo),
                                                        AnimationAnchor{a.anchorObject, a.anchorName}, savedHurryRate(a), a.fadesPast,
                                                        wasHurried(a) || startedPartway(a) ? a.atMs : std::nullopt, a.turn,
                                                        a.weight > 0 && a.weight <= 1 ? a.weight : 1.0f};
            return;
        }
    }
}

void restoreLastClip(const content::Lot& lot, std::uint32_t id, SimObject& sim, double nowMs) {
    const auto saved = lot.savedLastClips.find(id);
    if (saved == lot.savedLastClips.end()) {
        return;
    }
    const cobject::SavedLastClip& last = saved->second;
    if (last.foot >= 0 && last.foot <= 1) {
        sim.lastFoot = last.foot;
    }
    constexpr std::int32_t kNone = cobject::SavedLastClip::kNoTick;
    if (!lot.savedClock || last.endTick == kNone || last.fadeOutTick == kNone) {
        return;
    }
    const auto here = [&](std::int32_t tick) { return nowMs + (static_cast<double>(tick) - *lot.savedClock); };
    sim.lastClip = SimObject::LastClip{here(last.endTick), here(last.fadeOutTick), {}};
}

// The Animate Object clips an object was playing when the lot was saved ("obj"), carrying on from where
// they got to. Animate Object never waits, so no script starts them again. The game keeps each clip it
// starts in the list, in the order started. The engine keeps the latest, as a later Animate Object
// takes over the object, and the one before it plays on under it: the plumbob's turn, started after
// its default pose. Shipped saves only hold clips played once or until stopped. A clip saved with more
// plays is left out, as its length isn't known while the lot loads. So is a rate outside what the speed
// byte can give.
void restoreObjectClip(const content::Lot& lot, std::uint32_t id, SimObject& object, CodeSource& code, const World& world) {
    const double nowMs = world.clockMs();
    const auto saved = lot.savedAnimations.find(id);
    if (saved == lot.savedAnimations.end() || object.isPerson()) {
        return;
    }
    for (auto it = saved->second.rbegin(); it != saved->second.rend(); ++it) {
        const auto& a = *it;
        if (a.kind != cobject::SavedAnimation::Kind::Clip || a.state != 1 || a.type != "obj") {
            continue;
        }
        if ((a.plays != 1 && a.plays != -1) || !playableRate(a)) {
            return;
        }
        PlayingAnimation play;
        play.name = a.name;
        play.startMs = nowMs - a.startedMsAgo;
        play.restoredAtMs = nowMs;
        play.speed = a.rate;
        restorePace(a, play.pace, nowMs);
        play.flipped = a.flipped;
        play.loops = a.plays == -1;
        play.plays = static_cast<std::int16_t>(a.plays);
        // Its saved kind. One without a kind is Normal, or Carry for a carry pose, as the game makes it.
        namespace cat = content::animation_category;
        if (a.category && *a.category >= 0 && *a.category <= cat::kReceptivity) {
            play.category = static_cast<std::uint8_t>(*a.category);
        }
        if (play.category == cat::kNoCategory) {
            play.category = world.animationCarries() && world.animationCarries()(a.name) ? cat::kCarry : cat::kNormal;
        }
        play.lengthMs = std::numeric_limits<float>::infinity();
        if (const ObjectType* owner = code.objectType(a.eventObjectGuid); owner != nullptr && a.eventTree != 0) {
            play.eventTree = a.eventTree;
            play.eventCodeOwner = owner->group;
            play.eventStackObject = a.eventObject;
            play.tellsEnd = true;
            play.skipsBlendingOut = !(a.fadeOutMs > 0);
            if (!play.loops && a.lengthMs && std::isfinite(*a.lengthMs) && *a.lengthMs >= 0) {
                play.lengthMs = *a.lengthMs;
                play.fadeOutMs = a.fadeOutMs > 0 ? a.fadeOutMs : 0.0f;
            }
        }
        // The latest is found first, then the one it went over. That one is kept only when played
        // until stopped, as a clip played once can have no end here. It fades as Animate Object's
        // clips do, so it plays on under the latest.
        if (object.animation) {
            if (play.loops) {
                const AnimateFades fades = animateFades(play.lengthMs, play.blendsIn, play.blendsOut);
                play.fades = true;
                play.fadeInMs = fades.inMs;
                play.fadeOutMs = fades.outMs;
                object.ending = std::move(play);
            }
            return;
        }
        object.animation = std::move(play);
    }
}

} // namespace

World::PlatformRegion platformRegions(const content::Lot& lot) {
    const auto regions = lot.grids.find(content::kPlatformRegionGridInstance);
    constexpr std::size_t kCellSize = 16;  // four 32-bit regions
    if (regions == lot.grids.end() || regions->second.elementSize != kCellSize) {
        return {};
    }
    const int ground = content::groundGridLevel(lot);
    return [grid = std::make_shared<const array3d::Array3D>(regions->second), ground](int level, int x, int y,
                                                                                     int quarter) -> std::optional<std::int32_t> {
        constexpr int kQuarters = 4;
        const auto index = static_cast<std::int64_t>(level) + ground;
        if (quarter < 0 || quarter >= kQuarters || index < 0 || index > std::numeric_limits<std::int32_t>::max()) {
            return std::nullopt;
        }
        const auto cell = grid->at(static_cast<std::int32_t>(index), x, y);
        if (cell.size() != kCellSize) {
            return std::nullopt;
        }
        std::int32_t region = 0;
        std::memcpy(&region, cell.data() + static_cast<std::size_t>(quarter) * sizeof region, sizeof region);
        return region;
    };
}

World::LockedTile lockedTiles(const content::Lot& lot) {
    const auto locked = lot.grids.find(content::kLockedTileGridInstance);
    if (locked == lot.grids.end() || !lot.worldBounds) {
        return {};
    }
    // The game indexes the grid from the lot's first tile and lowest level.
    return [grid = std::make_shared<const array3d::Array3D>(locked->second), b = *lot.worldBounds](int level, int x, int y) -> std::optional<bool> {
        const std::int64_t l = static_cast<std::int64_t>(level) - b.minLevel, gx = static_cast<std::int64_t>(x) - b.minX,
                           gy = static_cast<std::int64_t>(y) - b.minY;
        constexpr std::int64_t kMax = std::numeric_limits<std::int32_t>::max(), kMin = std::numeric_limits<std::int32_t>::min();
        if (l < kMin || l > kMax || gx < kMin || gx > kMax || gy < kMin || gy > kMax || grid->elementSize == 0 ||
            !grid->contains(static_cast<std::int32_t>(l), static_cast<std::int32_t>(gx), static_cast<std::int32_t>(gy))) {
            return std::nullopt;
        }
        return grid->at(static_cast<std::int32_t>(l), static_cast<std::int32_t>(gx), static_cast<std::int32_t>(gy))[0] != 0;
    };
}

std::vector<std::string> applySavedState(SimObject& object, const xobj::SavedObject& state, CodeSource& code, const ObjectType& type) {
    std::vector<std::string> problems;
    object.attributes = state.attributes;
    if (!copyInto(object.semiAttributes, state.semiAttributes)) {
        problems.push_back("more saved semi-attributes than the engine keeps");
    }
    std::copy(state.data.begin(), state.data.end(), object.data.begin());
    object.takeDrawnOffset();
    notePausedRun(object);
    object.thread.temps = state.temps;
    const auto& s = state.tokenSource;
    object.tokenSource = {s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]};
    object.thread.codeGroup = type.group;
    if (state.tail) {
        // An object saved when its type had fewer arrays (an older pack's) gets the rest, empty,
        // as the game loads it.
        object.arrays = state.tail->arrays;
        if (const std::size_t count = object.definition.field(kObjectArrayCountField); object.arrays.size() < count) {
            object.arrays.resize(count);
        }
        object.materialNames = state.tail->strings;
        const auto& t = state.tail->token;
        object.token = InventoryToken{t.guid, t.flags, t.value1, t.value2, t.value3, t.properties};
        object.arrayIterators = state.tail->shorts;
        object.arrayIterators.resize(object.arrays.size(), 0);
        // The saved slots (one object id per container slot) win over the SLOT resource.
        object.slots = state.tail->slots.marker < 0 ? state.tail->slots.values
                                                    : std::vector<std::int16_t>(type.containerSlots, 0);
        for (const auto& e : state.tail->effects) {
            object.savedEffects.push_back({e.name, e.slot, static_cast<std::int32_t>(e.value1), static_cast<std::uint8_t>(e.value2), e.value3});
        }
        // A broken file could hold any number of timers.
        if (state.tail->timers.size() > kMaxObjectTimers) {
            problems.push_back("more saved timers than the engine keeps");
        }
        object.timers.clear();
        for (const auto& timer : state.tail->timers | std::views::take(kMaxObjectTimers)) {
            object.timers.push_back({timer.countdown, timer.interval, static_cast<std::uint16_t>(timer.tree), timer.flags,
                                     static_cast<std::uint16_t>(timer.id), static_cast<std::int16_t>(timer.setter), timer.args});
        }
    } else {
        object.slots.assign(type.containerSlots, 0);
    }
    if (const std::size_t slots = containerSlotsOf(code, type); object.slots.size() < slots) {
        object.slots.resize(slots, 0);
    }
    if (state.person) {
        object.motives = state.person->motives;
        object.motivesAtDecay = state.person->motives2;
        // A broken save can hold any float: levels that aren't numbers start at 0, others are kept
        // to the motive range, as every write to them is.
        for (auto* levels : {&object.motives, &object.motivesAtDecay}) {
            for (float& level : *levels) {
                level = std::isfinite(level) ? std::clamp(level, kMotiveMin, kMotiveMax) : 0.0f;
            }
        }
        copyInto(object.personData, state.person->personData);
        constexpr std::size_t kCurrentOutfit = 0x08;
        object.wornOutfit = object.personData[kCurrentOutfit];
    }
    return problems;
}

RoomMap lotRooms(const content::Lot& lot) {
    RoomMap rooms;
    if (const auto saved = lot.grids.find(content::kRoomGridInstance); saved != lot.grids.end()) {
        rooms = RoomMap(saved->second, lot.roomGraph ? lot.roomGraph->firstLevel : 0);
    } else if (lot.roomGraph) {
        rooms = RoomMap(*lot.roomGraph);
    }
    for (int layer = 0; layer < 2; ++layer) {
        if (const auto graph = lot.layerGraphs.find(content::kLayerGraphInstances[layer]);
            graph != lot.layerGraphs.end()) {
            rooms.assignLayer(layer, RoomMap(graph->second));
        }
    }
    return rooms;
}

namespace {

// The messages the objects wait for and the objects that keep build and buy mode closed. An id
// without an object is left out: the original doesn't check a subscriber's and crashes on it.
void restoreSubscriptions(const objm::ObjectMap& map, World& world) {
    const auto objectOf = [&](std::int32_t id) { return id > 0 && id <= INT16_MAX ? world.find(static_cast<std::int16_t>(id)) : nullptr; };
    for (const objm::Subscription& s : map.subscriptions) {
        for (const objm::Subscriber& sub : s.subscribers) {
            if (const SimObject* object = objectOf(sub.object)) {
                world.messageSubscriptions().subscribe(s.message, object->id, sub.tree);
            }
        }
    }
    for (const std::int32_t id : map.buildBuyBlockers) {
        if (const SimObject* object = objectOf(id)) {
            world.blockBuildBuy(object->id);
        }
    }
}

// An object's use count (object data 0x3E) is how many of the Sims' saved runs are on it. A higher
// count comes down to that, and one that comes down to 0 is noted for its reset.
void freeUnusedObjects(const content::Lot& lot, World& world, LotWorldReport& report) {
    constexpr std::size_t kUseCountField = 0x3E;
    std::unordered_map<std::int16_t, std::int16_t> runs;
    for (const content::LotObject& loaded : lot.objects) {
        const xobj::SavedObject& saved = loaded.state;
        // Without every Sim's runs the counts can't be told.
        if (saved.person && saved.person->stateUnread) {
            return;
        }
        if (saved.person) {
            for (const xobj::SavedRun& run : saved.person->state.runs) {
                std::int16_t& count = runs[run.object];
                count = static_cast<std::int16_t>(std::min(count + 1, static_cast<int>(INT16_MAX)));
            }
        }
    }
    world.nextAfter(0, [&](SimObject& o) {
        const auto found = runs.find(o.id);
        const std::int16_t users = found != runs.end() ? found->second : std::int16_t{0};
        if (o.data[kUseCountField] > users) {
            o.data[kUseCountField] = users;
            if (users == 0) {
                report.leftInUse.push_back(o.id);
            }
        }
        return false;
    });
}

// A walk's or a turn's tree lets go of the object it runs on when it returns. NeoTS2 up to 0.4.8 counted
// only those of stairs, so a tree the saved count doesn't include has nothing to give back.
void restoreRouteUses(const content::Lot& lot, World& world) {
    constexpr std::size_t kUseCountField = 0x3E;
    std::unordered_map<std::int16_t, int> given;
    world.nextAfter(0, [&](const SimObject& o) {
        for (const Frame& f : o.thread.frames) {
            given[f.runningOnId] += f.inUseList ? 1 : 0;
        }
        return false;
    });
    for (const content::LotObject& loaded : lot.objects) {
        const xobj::SavedObject& saved = loaded.state;
        SimObject* sim = loaded.id <= 0x7FFF ? world.find(static_cast<std::int16_t>(loaded.id)) : nullptr;
        if (sim == nullptr || !saved.person || saved.person->stateUnread) {
            continue;
        }
        std::vector<Frame>& frames = sim->thread.frames;
        for (const xobj::SavedRun& run : saved.person->state.runs) {
            if (run.depth < 2 || static_cast<std::size_t>(run.depth) > frames.size()) {
                continue;
            }
            const auto depth = static_cast<std::size_t>(run.depth);
            Frame& tree = frames[depth - 1];
            const SimObject* on = world.find(run.object);
            if (!tree.inUseList && tree.runningOnId == run.object && startedByRoute(frames, depth - 1) && on != nullptr &&
                on->data[kUseCountField] > given[run.object]) {
                tree.inUseList = true;
                ++given[run.object];
            }
        }
    }
}

// BUGFIX: NeoTS2 up to 0.4.4 saved tables that had forgotten the chairs bought into their slots. An
// object that names a slot its container has empty gets that slot back.
void refillForgottenSlots(World& world) {
    constexpr std::size_t kContainerField = 2, kSlotField = 3;
    world.nextAfter(0, [&](SimObject& o) {
        SimObject* container = o.data[kContainerField] > 0 ? world.find(o.data[kContainerField]) : nullptr;
        const auto slot = static_cast<std::size_t>(o.data[kSlotField]);
        // One elsewhere is a leftover of another object that had the container's id.
        const bool there = container != nullptr && container != &o && container->x == o.x && container->y == o.y;
        if (there && slot < container->slots.size() && container->slots[slot] == 0) {
            container->slots[slot] = o.id;
        }
        return false;
    });
}

// BUGFIX: NeoTS2 up to 0.4.7 left the genie out of a save but kept their place in the lamp, so nobody could
// rub it again. An object whose download is gone leaves its slot too, as the next object made gets its id.
void emptyLeftoverSlots(World& world) {
    constexpr std::size_t kContainerField = 2;
    world.nextAfter(0, [&](SimObject& o) {
        for (std::int16_t& held : o.slots) {
            const SimObject* object = held != 0 ? world.find(held) : nullptr;
            if (object == nullptr || object->data[kContainerField] != o.id) {
                held = 0;
            }
        }
        return false;
    });
}

// BUGFIX: NeoTS2 up to 0.4.7 saved a chair slid under its table in its old place but marked as slid in, so it
// never slid in again.
void slideForgottenChairs(const content::Lot& lot, CodeSource& code, World& world) {
    constexpr std::uint32_t kChairGlobals = 0x7F0B61F3;
    constexpr std::size_t kScootState = 11;  // semi-attribute: 0 out, 1 further out, 2 in
    constexpr std::int16_t kOut = 0, kIn = 2;
    for (const auto& [id, joints] : lot.savedJoints) {
        SimObject* chair = id <= 0x7FFF ? world.find(static_cast<std::int16_t>(id)) : nullptr;
        if (chair == nullptr || chair->semiAttributes[kScootState] != kIn || chair->animation ||
            code.semiGlobalGroup(chair->group) != kChairGlobals) {
            continue;
        }
        const auto slide = std::ranges::find(joints, "slot_chairdining_trans", &cobject::SavedJoint::name);
        if (slide != joints.end() && std::abs(slide->translation[1]) < 0.001f) {
            chair->semiAttributes[kScootState] = kOut;
        }
    }
}

// Objects listed on a wrong tile come after the others, and then those in no list, by id. Step over portals
// the lists leave out stay out of them.
void orderTiles(const content::Lot& lot, World& world) {
    const auto lists = lot.listGrids.find(content::kListGridInstance);
    const bool listed = lists != lot.listGrids.end() && lot.worldBounds;
    if (listed) {
        const array3d::ListGrid& grid = lists->second;
        const std::size_t height = grid.height, tiles = std::size_t{grid.width} * height;
        for (const bool onlyRight : {true, false}) {
            for (std::size_t cell = 0; tiles != 0 && cell < grid.cells.size(); ++cell) {
                // The lists are on the game's axes, whose x is a position's y.
                const auto level = static_cast<std::int64_t>(cell / tiles) + lot.worldBounds->minLevel + 1;
                const auto x = static_cast<std::int64_t>(cell % tiles % height) + lot.worldBounds->minY;
                const auto y = static_cast<std::int64_t>(cell % tiles / height) + lot.worldBounds->minX;
                for (const std::uint32_t id : grid.cells[cell]) {
                    SimObject* o = id > 0 && id <= 0x7FFF ? world.find(static_cast<std::int16_t>(id)) : nullptr;
                    if (o != nullptr && o->tileOrder == 0 && o->tile &&
                        (!onlyRight || (o->tile->x == x && o->tile->y == y && o->tile->level == level))) {
                        world.putOnTile(*o, *o->tile);
                    }
                }
            }
        }
    }
    world.nextAfter(0, [&](SimObject& o) {
        if (o.tile && o.tileOrder == 0 && !(listed && o.definition.guid() == kStepOverGuid)) {
            world.putOnTile(o, *o.tile);
        }
        return false;
    });
    world.tilesLoaded();
}

} // namespace

// Their ids stay taken until the load scripts have run.
static void removeTemplatesAndAbsentSims(World& world) {
    constexpr std::uint16_t kTemplateType = 0x10, kFamilyTreeOnlyType = 0x11;
    constexpr std::uint32_t kTemplatePersonGuid = 0x7FD96B54;
    constexpr std::size_t kPersonTypeField = 0x20;
    constexpr std::int16_t kAbsentType = 3;
    std::vector<std::int16_t> gone;
    world.nextAfter(0, [&](const SimObject& o) {
        const std::uint32_t guid = o.definition.guid();
        const std::uint16_t type = o.definition.field(objd::field::kType);
        const bool pattern = (type == kTemplateType || type == kFamilyTreeOnlyType) && guid != kPlaceholderGuid && guid != kTemplatePersonGuid;
        if (pattern || (o.isPerson() && o.personData[kPersonTypeField] == kAbsentType && !o.tile)) {
            gone.push_back(o.id);
        }
        return false;
    });
    for (const std::int16_t id : gone) {
        if (SimObject* object = world.find(id)) {
            world.remove(*object);
        }
    }
}

LotWorldReport buildWorld(const content::Lot& lot, CodeSource& code, World& world) {
    LotWorldReport report;
    world.setRooms(lotRooms(lot));
    if (lot.worldBounds) {
        const auto& b = *lot.worldBounds;
        world.setTileBounds(World::TileBounds{b.minX, b.minY, b.maxX, b.maxY, b.minLevel, b.maxLevel});
    }
    std::vector<std::int16_t> persons;
    for (const auto& saved : lot.objects) {
        const ObjectType* type = saved.type ? code.objectType(saved.type->guid) : nullptr;
        if (saved.id == 0 || saved.id > 0x7FFF) {
            report.problems.push_back({saved.id, "object id out of range"});
            continue;
        }
        if (!type) {
            report.problems.push_back(
                {saved.id, "no definition for " + (saved.type ? hex(saved.type->guid) + " " + saved.type->name
                                                               : std::string("an untyped object"))});
            // The game loads an object of a type it doesn't know and deletes it as the lot loads, and its
            // id is free again only after the lot's load scripts, so objects they make don't take it.
            // A deleted Placeholder holds the id here until the load scripts have run.
            const auto id = static_cast<std::int16_t>(saved.id);
            if (const ObjectType* placeholder = code.objectType(kPlaceholderGuid);
                placeholder && !world.findIncludingRemoved(id)) {
                world.remove(world.restore(id, placeholder->group, placeholder->definition));
            }
            continue;
        }
        SimObject& object = world.restore(static_cast<std::int16_t>(saved.id), type->group, type->definition);
        const auto& state = saved.state;
        for (std::string& problem : applySavedState(object, state, code, *type)) {
            report.problems.push_back({saved.id, std::move(problem)});
        }
        if (fitsFixedPoint(state.header.location[0]) && fitsFixedPoint(state.header.location[1])) {
            object.x = static_cast<std::int32_t>(state.header.location[0] * 65536.0f);
            object.y = static_cast<std::int32_t>(state.header.location[1] * 65536.0f);
        } else {
            report.problems.push_back({saved.id, "position out of range"});
        }
        object.level = std::clamp(state.header.value1, 0, 255);
        if (object.level != state.header.value1) {
            report.problems.push_back({saved.id, "level out of range"});
        }
        object.stepOver = state.header.stepOver;
        object.hangHeight = std::isfinite(state.header.value6) ? state.header.value6 : 0.0f;
        if (state.header.value4 >= 0) {
            object.staircase = state.header.value4;
            object.stairHeight = state.header.value3;
        } else if (!object.isPerson() && std::isfinite(state.header.value3)) {
            object.elevation = state.header.value3;
        }
        if (const auto& h = state.header;
            h.location[0] >= 0 && h.location[0] < 256 && h.location[1] >= 0 && h.location[1] < 256) {
            object.tile = Tile{static_cast<std::uint8_t>(h.location[0]), static_cast<std::uint8_t>(h.location[1]),
                               static_cast<std::uint8_t>(h.value1)};
        }
        if (auto problem = restoreStack(lot, saved, object, code)) {
            report.problems.push_back({saved.id, *problem});
        } else if (state.person && state.person->stateUnread) {
            object.currentInteraction = SimObject::CurrentInteraction::Blank;
            persons.push_back(object.id);
        } else if (state.person) {
            restoreRuns(state.person->state, object);
            restoreQueue(state.person->state, object, world);
            object.vacationCollectibles = {state.person->state.collectiblesLow, state.person->state.collectiblesHigh};
            persons.push_back(object.id);
        }
        if (object.isPerson()) {
            restoreWalkSets(lot, saved.id, object);
            restoreLastClip(lot, saved.id, object, world.clockMs());
            restoreLook(lot, saved.id, object, code, world.clockMs());
        }
        restoreOverlays(lot, saved.id, object, code, world.clockMs());
        restoreSimClip(lot, saved.id, object);
        restoreObjectClip(lot, saved.id, object, code, world);
        // An object or Sim whose type changed since the save (a patch, expansion or mod), or that has
        // its fallback type, will start over.
        // Its attributes first take the type's count, keeping the values that still fit. The game leaves
        // added ones unset, and they start at 0 here.
        object.fallbackType = saved.fallback;
        if (saved.fallback || (saved.type && typeChangedSinceSave(code, *type, *saved.type))) {
            object.attributes.resize(attributeCount(object.definition), 0);
            report.changedType.push_back(object.id);
        }
        ++report.objects;
        report.threads += object.thread.isRunning();
    }
    refillForgottenSlots(world);
    emptyLeftoverSlots(world);
    slideForgottenChairs(lot, code, world);
    freeUnusedObjects(lot, world, report);
    restoreRouteUses(lot, world);
    world.orderList(lot.objectMap.order);
    orderTiles(lot, world);
    restoreSubscriptions(lot.objectMap, world);
    // A step over portal whose id is now free or another type's is forgotten.
    world.nextAfter(0, [&](SimObject& o) {
        const SimObject* portal = o.stepOver != 0 ? world.find(o.stepOver) : nullptr;
        if (portal == nullptr || portal->definition.guid() != kStepOverGuid) {
            o.stepOver = 0;
        }
        return false;
    });
    for (const auto& [number, ids] : lot.objectGroups.objectsByKey) {
        world.staircases[static_cast<std::int32_t>(number)] = {ids.begin(), ids.end()};
    }
    // Only now that every object is back can an interaction get its object's code group and the flags
    // of its table line, which aren't saved.
    for (const std::int16_t id : persons) {
        SimObject* sim = world.find(id);
        const auto fill = [&](QueuedInteraction& q) {
            const SimObject* object = world.find(q.object);
            if (object == nullptr) {
                return;
            }
            if (q.group == 0) {
                q.group = object->group;
            }
            const auto table = q.ownTree ? nullptr : interactionsOf(code, *object).table;
            if (const auto* line = table != nullptr ? ttab::find(*table, q.index) : nullptr) {
                q.lineFlags = line->flags;
            }
        };
        if (sim == nullptr) {
            continue;
        }
        // A Sim saved in a slot hangs what it starts from now on from that slot's bone.
        constexpr std::size_t kContainerField = 2, kSlotField = 3;
        if (const SimObject* container = sim->data[kContainerField] > 0 ? world.find(sim->data[kContainerField]) : nullptr) {
            const ObjectType* type = code.objectType(container->definition.guid());
            sim->anchor = {container->id, type != nullptr ? slotAnchorName(code, *type, sim->data[kSlotField]) : 0};
            sim->anchoredAtMs = world.clockMs();
        }
        if (sim->running) {
            fill(*sim->running);
        }
        if (sim->runningSub) {
            fill(*sim->runningSub);
        }
        if (sim->interrupted) {
            fill(*sim->interrupted);
        }
        for (QueuedInteraction& q : sim->queue) {
            fill(q);
        }
    }
    for (const auto& [id, tables] : lot.dataTables) {
        SimObject* object = world.find(static_cast<std::int16_t>(id));
        if (object == nullptr) {
            ++report.staleDataTables;
            continue;
        }
        object->dataTables = toDataTables(tables);
    }
    // Each object reads the relationship records of the objects its list names, as the game does.
    // Records it doesn't list are left in the package unread.
    for (const auto& saved : lot.objects) {
        SimObject* object = world.find(static_cast<std::int16_t>(saved.id));
        if (object == nullptr || !saved.state.tail) {
            continue;
        }
        // A broken file can name an id twice or one that isn't an object here.
        std::vector<std::uint32_t> table = loadedRelationshipTable(saved.state.tail->relationshipIds);
        std::set<std::uint32_t> seen;
        std::erase_if(table, [&](std::uint32_t to) {
            return to == 0 || to > 0x7FFF || world.find(static_cast<std::int16_t>(to)) == nullptr || !seen.insert(to).second;
        });
        for (const std::uint32_t to : table) {
            auto& stored = world.relationship(object->id, static_cast<std::int16_t>(to));
            // The game stores 32-bit values but the Relationship primitive moves 16-bit ones.
            if (const auto values = lot.relationships.find({object->id, static_cast<std::int16_t>(to)}); values != lot.relationships.end()) {
                stored.resize(values->second.size());
                for (std::size_t i = 0; i < values->second.size(); ++i) {
                    stored[i] = static_cast<std::int16_t>(values->second[i]);
                }
            }
        }
        object->relationshipTable = std::move(table);
    }
    // A broken file can name an id twice or another object, which must not be removed.
    for (const auto& [id, made] : lot.savedDestinations) {
        SimObject* sim = id <= 0x7FFF ? world.find(static_cast<std::int16_t>(id)) : nullptr;
        if (sim == nullptr || !sim->isPerson()) {
            continue;
        }
        for (const std::uint16_t one : made) {
            const auto destinationId = static_cast<std::int16_t>(one);
            const SimObject* object = world.find(destinationId);
            if (object != nullptr && object->definition.guid() == destination::kGoHere && sim->destinations.size() < kMaxDestinations &&
                std::ranges::find(sim->destinations, destinationId) == sim->destinations.end()) {
                sim->destinations.push_back(destinationId);
            }
        }
    }
    removeTemplatesAndAbsentSims(world);
    // As the game reads the object map's wait table, a Placeholder or TemplatePerson among the ids it
    // covers is marked for delete instead. Scripts skip it from then on, but it stays until the lot
    // unloads.
    constexpr std::uint32_t kTemplatePersonGuid = 0x7FD96B54;
    for (std::size_t i = 0; i < lot.objectMap.waitTicks.size(); ++i) {
        SimObject* object = world.find(static_cast<std::int16_t>(i + 1));
        if (object != nullptr && (object->definition.guid() == kPlaceholderGuid || object->definition.guid() == kTemplatePersonGuid)) {
            world.keepUntilUnload(*object);
            ++report.keptUntilUnload;
        }
    }
    return report;
}

namespace {

constexpr std::array<std::uint8_t, 169> kNeighborPersonData = {
    2,   3,   4,   5,   6,   7,   70,  9,   10,  11,  12,  13,  14,  15,  16,  17,  18,  58,  60,  61,
    56,  57,  63,  65,  67,  68,  69,  74,  81,  82,  83,  84,  85,  86,  87,  88,  89,  90,  91,  93,
    94,  95,  96,  97,  98,  99,  101, 100, 106, 107, 108, 109, 110, 111, 112, 113, 114, 115, 116, 117,
    118, 119, 120, 121, 122, 123, 124, 125, 126, 127, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137,
    138, 139, 140, 141, 142, 143, 144, 145, 146, 147, 148, 149, 150, 151, 152, 153, 155, 156, 159, 46,
    47,  48,  49,  50,  51,  22,  23,  165, 162, 160, 161, 167, 168, 169, 92,  170, 171, 172, 173, 174,
    175, 176, 177, 178, 180, 181, 182, 183, 184, 185, 186, 188, 192, 195, 196, 197, 198, 199, 20,  200,
    201, 202, 203, 204, 205, 206, 207, 208, 209, 210, 211, 212, 213, 214, 215, 216, 217, 218, 219, 220,
    221, 222, 223, 224, 225, 226, 227, 228, 230};

// BUGFIX: NeoTS2 up to 0.4.7 saved cooking skill (0x0A), school grade (0x38), job level (0x39) and games
// enthusiasm (0xD0) only with the lot, so the next load took them away. When all other shared values match,
// the higher one is the Sim's own.
void bringBackLostValues(World& world, const SimObject& sim, std::int16_t id) {
    static constexpr std::array<std::size_t, 4> kLost{0x0A, 0x38, 0x39, 0xD0};
    constexpr std::size_t kTemperature = 0x14;  // not saved with the neighbor either
    const std::vector<std::int16_t>* saved = world.livePersonData(id);
    if (saved == nullptr || saved->size() < kNeighborPersonDataCount) {
        return;
    }
    const auto lost = [&](std::size_t index) { return index == kTemperature || std::ranges::find(kLost, index) != kLost.end(); };
    if (!std::ranges::all_of(kNeighborPersonData, [&](std::size_t i) { return lost(i) || sim.personData[i] == (*saved)[i]; })) {
        return;
    }
    for (const std::size_t index : kLost) {
        if (sim.personData[index] > (*world.livePersonData(id))[index]) {
            (*world.neighborPersonData(id))[index] = sim.personData[index];
        }
    }
}

} // namespace

bool sharedWithNeighbor(std::size_t index) {
    return std::ranges::find(kNeighborPersonData, index) != kNeighborPersonData.end();
}

bool passesOthers(const SimObject& object) {
    constexpr std::size_t kFlagsField = 8, kSimFlagsPersonData = 0x44;
    constexpr std::int16_t kPassFlags = 0x14, kPassesOthers = 0x08;
    return (object.data[kFlagsField] & kPassFlags) != 0 || (object.isPerson() && (object.personData[kSimFlagsPersonData] & kPassesOthers) != 0);
}

bool meetsNothing(const SimObject& sim) {
    constexpr std::size_t kSimFlagsPersonData = 0x44;
    constexpr std::int16_t kMeetsNothing = 0x02;
    return passesOthers(sim) || (sim.isPerson() && (sim.personData[kSimFlagsPersonData] & kMeetsNothing) != 0);
}

void giveToNeighbor(World& world, const SimObject& sim) {
    const std::int16_t id = world.neighborIdOf(sim);
    std::vector<std::int16_t>* kept = id != 0 ? world.neighborPersonData(id) : nullptr;
    if (kept == nullptr) {
        return;
    }
    for (const std::size_t index : kNeighborPersonData) {
        if (index < kept->size() && index < sim.personData.size()) {
            (*kept)[index] = sim.personData[index];
        }
    }
}

void addTypeNeighbors(World& world, CodeSource& code) {
    const std::set<std::int16_t>* ids = world.neighbors();
    if (ids == nullptr) {
        return;
    }
    std::unordered_set<std::uint32_t> withNeighbor;
    for (const std::int16_t id : *ids) {
        if (const SavedNeighbor* n = world.neighbor(id)) {
            withNeighbor.insert(n->guid);
        }
    }
    for (const std::uint32_t guid : code.objectDefinitionGuids()) {
        const ObjectType* type = code.objectType(guid);
        if (type == nullptr || type->definition.field(objd::field::kType) != kPersonType || !withNeighbor.insert(guid).second) {
            continue;
        }
        if (!addTypeNeighbor(world, guid)) {
            return;
        }
    }
}

std::optional<std::int16_t> addTypeNeighbor(World& world, std::uint32_t guid) {
    SavedNeighbor made;
    made.guid = guid;
    made.personData.assign(kNeighborPersonDataCount, 0);
    made.personData[kLifeStagePersonData] = kTypeNeighborLifeStage;
    made.forType = true;
    return world.addNeighbor(std::move(made));
}

void takeNeighborPersonData(SimObject& sim, std::int16_t id, std::span<const std::int16_t> data) {
    constexpr std::size_t kNeighborIdPersonData = 0x1F;
    sim.personData[kNeighborIdPersonData] = id;
    for (const std::uint8_t index : kNeighborPersonData) {
        if (index < data.size()) {
            sim.personData[index] = data[index];
        }
    }
}

void linkSimsToNeighbors(World& world) {
    for (SimObject* sim = world.nextAfter(0, [](const SimObject& o) { return o.isPerson(); }); sim != nullptr;
         sim = world.nextAfter(sim->id, [](const SimObject& o) { return o.isPerson(); })) {
        const std::int16_t id = world.neighborIdWithGuid(sim->definition.guid());
        if (id == 0 || world.livePersonData(id) == nullptr) {
            continue;
        }
        bringBackLostValues(world, *sim, id);
        takeNeighborPersonData(*sim, id, *world.livePersonData(id));
    }
}

namespace {

bool isNeighborSim(const ObjectType* type) {
    constexpr std::uint16_t kFamilyTreeOnlyType = 0x11;
    if (type == nullptr) {
        return false;
    }
    const std::uint16_t kind = type->definition.field(objd::field::kType);
    return kind == kPersonType || kind == kFamilyTreeOnlyType;
}

// A want saved by an older game, as the game reads it. Before version 4 its time was kept at half.
// Before version 6 it takes its aspiration points from its definition, and before version 9 its
// influence, both 0 for a want with no definition. Then a save writes it like any other.
void upgradeWant(swaf::Want& w, const content::WantDefinitions* defs) {
    if (w.tail.empty()) {
        return;
    }
    const content::WantDefinition* def = nullptr;
    if (defs != nullptr) {
        const auto it = defs->byGuid.find(w.guid);
        def = it != defs->byGuid.end() ? &it->second : nullptr;
    }
    if (w.version < 4) {
        w.tail[0] = static_cast<std::int32_t>(static_cast<std::uint32_t>(w.tail[0]) * 2u);
    }
    if (w.version < 6 && w.tail.size() == 1) {
        w.tail.push_back(def != nullptr ? def->score : 0);
    }
    if (w.version < 9 && w.tail.size() == 2) {
        w.tail.push_back(def != nullptr ? def->influence : 0);
    }
}

void upgradeWants(std::vector<swaf::Want>& list, const content::WantDefinitions* defs) {
    for (swaf::Want& w : list) {
        upgradeWant(w, defs);
    }
}

void dropNeighbor(SavedNeighborhood& hood, std::int16_t id) {
    hood.neighborIds.erase(id);
    hood.neighbors.erase(id);
    hood.familyTies.erase(id);
    std::erase_if(hood.relationships, [id](const auto& r) { return r.first.first == id || r.first.second == id; });
}

} // namespace

void repairFamilyNumbers(SavedNeighborhood& hood) {
    constexpr std::size_t kFamilyPersonData = 0x3D;
    std::map<std::uint32_t, SavedNeighbor*> byGuid;
    for (auto& [id, n] : hood.neighbors) {
        byGuid.try_emplace(n.guid, &n);
        if (n.personData.size() > kFamilyPersonData) {
            n.personData[kFamilyPersonData] = 0;
        }
    }
    for (const auto& [family, members] : hood.familyMembers) {
        for (const std::uint32_t guid : members) {
            const auto it = byGuid.find(guid);
            if (it != byGuid.end() && it->second->personData.size() > kFamilyPersonData) {
                it->second->personData[kFamilyPersonData] = static_cast<std::int16_t>(family);
            }
        }
    }
}

std::shared_ptr<const SavedNeighborhood> savedNeighborhood(const content::Neighborhood& hood, CodeSource& code,
                                                          std::vector<nhoodid::NeighborhoodId> all,
                                                          const content::WantDefinitions* wantDefs,
                                                          std::map<std::int32_t, std::string> names) {
    auto saved = std::make_shared<SavedNeighborhood>();
    saved->neighborhoodNames = std::move(names);
    std::map<std::int32_t, nhoodid::NeighborhoodId> byId;
    for (const auto& record : all) {
        byId.try_emplace(record.id, record);
    }
    if (hood.identity) {
        saved->id = hood.identity->id;
        if (byId.try_emplace(hood.identity->id, *hood.identity).second) {
            all.push_back(*hood.identity);
        }
    }
    if (hood.nextNeighborId && *hood.nextNeighborId >= 1 && *hood.nextNeighborId <= INT16_MAX) {
        saved->nextNeighborId = static_cast<std::int16_t>(*hood.nextNeighborId);
    }
    constexpr std::int32_t kMainType = 1;
    std::map<std::string, std::vector<std::int32_t>> lists;
    for (const auto& record : all) {
        auto [it, first] = lists.try_emplace(record.prefix);
        std::vector<std::int32_t>& list = it->second;
        if (first) {
            list.push_back(record.id);
        } else if (record.type == kMainType) {
            list.push_back(list.front());
            list.front() = record.id;
        } else {
            list.push_back(record.id);
        }
    }
    saved->allNeighborhoods = std::make_shared<const std::map<std::int32_t, nhoodid::NeighborhoodId>>(std::move(byId));
    saved->neighborhoodLists = std::make_shared<const std::map<std::string, std::vector<std::int32_t>>>(std::move(lists));
    saved->neighborIds = hood.neighborIds;
    saved->lotIds = hood.lotIds;
    saved->lotTypes = hood.lotTypes;
    saved->lotNames = hood.lotNames;
    saved->familyNames = hood.familyNames;
    saved->groupNames = hood.groupNames;
    saved->nextGroupNumber = hood.nextGroupNumber;
    saved->lotOwners = hood.lotOwners;
    saved->visitedLots = hood.visitedLots;
    saved->businesses = hood.businesses;
    saved->lotHobbies = hood.lotHobbies;
    saved->lotStandings = hood.lotStandings;
    saved->lotBuildings = hood.lotBuildings;
    saved->apartments = hood.apartments;
    saved->lotRoomLights = hood.lotRoomLights;
    saved->lotNeighborhoods = hood.lotNeighborhoods;
    saved->neighborhoodValues = hood.recordValues;
    for (const auto& [id, shape] : hood.lotShapes) {
        const bool turned = ((static_cast<unsigned>(shape.facing) - shape.ownFacing) & 1) != 0;
        const std::uint32_t w = turned ? shape.depth : shape.width, d = turned ? shape.width : shape.depth;
        saved->lotRects[id] = {static_cast<std::int32_t>(shape.x), static_cast<std::int32_t>(shape.y), static_cast<std::int32_t>(shape.x + w),
                               static_cast<std::int32_t>(shape.y + d)};
    }
    saved->emptyFamilies = hood.emptyFamilies;
    for (const auto& [instance, family] : hood.families) {
        saved->familyLots[instance] = family.lot;
        saved->familyCurrentLots[instance] = family.currentLot;
        saved->familyVacationLots[instance] = family.vacationLot;
        saved->familyFunds[instance] = family.funds;
        saved->familySavedFunds[instance] = family.funds2;
        saved->familyFlags[instance] = family.flags;
        saved->familyAlbums[instance] = family.id7;
        saved->familyRanks[instance] = family.value4;
        if (family.value8 == 2) {
            saved->studentFamilies.insert(instance);
        }
        saved->familyMembers[instance] = family.members;
    }
    if (hood.record) {
        saved->record = std::make_shared<const ngbh::Neighborhood>(*hood.record);
    }
    for (const auto& [id, tables] : hood.dataTables) {
        saved->dataTables[id] = toDataTables(tables);
    }
    for (const auto& [id, n] : hood.neighbors) {
        const auto dna = hood.dna.find(id);
        saved->neighbors[id] = SavedNeighbor{n.guid, n.personData, dna != hood.dna.end() ? genomeFromProperties(dna->second) : Genome{}};
        saved->neighbors[id].relationshipTable = loadedRelationshipTable(n.relationshipList);
    }
    repairFamilyNumbers(*saved);
    saved->familyTies = hood.familyTies;
    for (const auto& [id, w] : hood.wants) {
        const auto slots = swaf::slots(w);
        saved->wantSlots[id] = slots;
        // The game drops a lifetime want it doesn't know and those of records before version 6. The Sim
        // gets another when it next comes to a lot.
        constexpr std::uint32_t kFirstKeptLifetimeWant = 6;
        if (w.extra && w.version >= kFirstKeptLifetimeWant && (wantDefs == nullptr || wantDefs->byGuid.contains(w.extra->guid))) {
            saved->lifetimeWants[id] = *w.extra;
            upgradeWant(saved->lifetimeWants[id], wantDefs);
        }
        saved->wants[id].assign(w.wants.begin(), w.wants.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(w.wants.size(), slots.wants)));
        saved->fears[id].assign(w.fears.begin(), w.fears.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(w.fears.size(), slots.fears)));
        upgradeWants(saved->wants[id], wantDefs);
        upgradeWants(saved->fears[id], wantDefs);
        // History version 2 saves its clock. Older ones take the latest record's time.
        auto& history = saved->wantHistories[id];
        history.records = w.history;
        for (auto& [guid, records] : history.records) {
            upgradeWants(records, wantDefs);
        }
        history.time = w.historyValue;
        if (w.historyVersion < 2) {
            history.time = 0;
            for (const auto& [guid, records] : w.history) {
                for (const auto& r : records) {
                    history.time = std::max(history.time, recordTime(r));
                }
            }
        }
    }
    saved->relationships = hood.relationships;
    for (const std::int16_t id : hood.neighborIds) {
        const auto n = saved->neighbors.find(id);
        if (n == saved->neighbors.end() || !isNeighborSim(code.objectType(n->second.guid))) {
            dropNeighbor(*saved, id);
        }
    }
    return saved;
}

} // namespace ts2::sim
