#include "sim/overlay_events.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace ts2::sim {

namespace {
// Clips mark a handful of events. More than this in one clip is a broken file.
constexpr std::size_t kMaxEventsPerClip = 64;
const std::vector<AnimationEvent> kNoEvents;

constexpr double kNever = std::numeric_limits<double>::infinity();

double clipMs(const World& world, const std::string& name) {
    const auto& lengths = world.animationLengths();
    const std::optional<float> ms = lengths ? lengths(name) : std::nullopt;
    return ms && *ms > 0 ? *ms : 0;
}

class ClipMarks {
public:
    ClipMarks(const World& world, const std::string& name, float speed)
        : marks_(world.animationEvents() ? world.animationEvents()(name) : kNoEvents), backwardsMs_(speed < 0 ? clipMs(world, name) : 0) {}

    bool empty() const { return marks_.empty(); }
    std::size_t size() const { return marks_.size(); }
    const AnimationEvent& operator[](std::size_t n) const {
        const std::size_t i = n % marks_.size();
        return marks_[backwardsMs_ > 0 ? marks_.size() - 1 - i : i];
    }
    double timeMs(std::size_t n) const {
        const double at = (*this)[n].timeMs;
        return backwardsMs_ > 0 ? backwardsMs_ - at : at;
    }

private:
    const std::vector<AnimationEvent>& marks_;
    double backwardsMs_;
};

// When a clip's n-th event comes: mark n % count of play n / count. `playMs` is one play's length as
// authored, 0 for a clip whose marks come once.
double markTime(const ClipMarks& marks, std::size_t n, double startMs, double speed, double playMs) {
    if (marks.empty()) {
        return kNever;
    }
    const std::size_t play = n / marks.size();
    if (play > 0 && !(playMs > 0)) {
        return kNever;
    }
    return startMs + (static_cast<double>(play) * playMs + marks.timeMs(n)) / speed;
}

// Counts as told the marks a clip restored from a save had played past before it was loaded.
void skipRestoredEvents(std::optional<double>& restoredAtMs, std::size_t& told, const ClipMarks& marks,
                        double startMs, double speed, double playMs = 0) {
    if (!restoredAtMs) {
        return;
    }
    // Whole plays first, so a clip that played for hours is not walked mark by mark.
    if (playMs > 0 && !marks.empty()) {
        const double played = std::floor((*restoredAtMs - startMs) * speed / playMs);
        if (played > 1 && played < 1e9) {
            told = std::max(told, static_cast<std::size_t>(played - 1) * marks.size());
        }
    }
    while (markTime(marks, told, startMs, speed, playMs) <= *restoredAtMs) {
        ++told;
    }
    restoredAtMs.reset();
}

double repeatedPlayMs(const World& world, const std::string& name, bool repeats) {
    return repeats ? clipMs(world, name) : 0;
}

template <class Clip>
std::int16_t clipPlaysLeft(const World& world, const Clip& clip, double now) {
    const double playMs = clip.plays > 1 ? repeatedPlayMs(world, clip.name, true) : 0;
    if (!(playMs > 0)) {
        return clip.plays;
    }
    const double over = std::ceil((now - clip.clipStartMs()) * std::abs(clip.speed) / playMs) - 1;
    return static_cast<std::int16_t>(std::clamp(clip.plays - over, 1.0, static_cast<double>(clip.plays)));
}

std::int16_t percentOf(double played, double length) {
    return static_cast<std::int16_t>(length > 0 ? std::clamp(100.0 * played / length, 0.0, 100.0) : 100.0);
}

// kBlendedOutEvent comes only when the clip reaches its own end before the fade does.
struct FadingEvent {
    std::int16_t id = 0;
    std::string sound;  // a mark that plays a sound instead of telling the tree
    double atMs = 0;
};
std::optional<FadingEvent> nextFadingEvent(const World& world, PlayingOverlay& overlay, double now) {
    PlayingOverlay::Stopped& stop = *overlay.stop;
    if (!stop.toldKilled) {
        stop.toldKilled = true;
        return FadingEvent{kKilledEvent, {}, now};
    }
    const bool fades = overlay.blendOutMs.value_or(kOverlayBlendMs) > 0;
    if (!overlay.blendingOut && fades) {
        overlay.blendingOut = true;
        return FadingEvent{kBlendingOutEvent, {}, now};
    }
    const ClipMarks marks(world, overlay.name, overlay.speed);
    const double speed = std::abs(overlay.speed) > 0 ? std::abs(overlay.speed) : 1.0;
    const double start = overlay.clipStartMs();
    const double until = std::min(now, overlay.startMs + overlay.lengthMs);
    const double onePlayMs = clipMs(world, overlay.name);
    const double playMs = stop.repeats ? onePlayMs : 0;
    skipRestoredEvents(overlay.restoredAtMs, overlay.eventsTold, marks, start, speed, playMs);
    double endAt = kNever;
    if (onePlayMs > 0) {
        endAt = start + (std::floor(stop.clipMs / onePlayMs) + 1) * onePlayMs / speed;
    }
    const double markAt = markTime(marks, overlay.eventsTold, start, speed, playMs);
    if (markAt <= until && (stop.toldClipEnd || markAt <= endAt)) {
        const auto& mark = marks[overlay.eventsTold];
        ++overlay.eventsTold;
        return FadingEvent{static_cast<std::int16_t>(mark.id), mark.sound, markAt};
    }
    if (!stop.toldClipEnd && endAt <= until) {
        stop.toldClipEnd = true;
        return FadingEvent{kBlendedOutEvent, {}, endAt};
    }
    return std::nullopt;
}
} // namespace

ClipStart startAtEvent(const World& world, const std::string& name, float speed, int event) {
    const double length = clipMs(world, name);
    const ClipMarks marks(world, name, speed);
    ClipStart start;
    if (!(length > 0) || speed == 0) {
        return start;
    }
    std::size_t n = 0;
    while (n < marks.size() && (marks[n].id != event || !marks[n].sound.empty())) {
        ++n;
    }
    if (n == marks.size()) {
        return start;
    }
    // In floats, as the game reckons it: the rounding decides whether the event it starts at is told.
    const auto share = static_cast<float>(marks.timeMs(n) / length);
    const auto at = static_cast<float>((speed < 0 ? 1.0 - share : share) * length);
    const double passed = speed < 0 ? length - at : at;
    start.skippedMs = passed / std::abs(speed);
    while (start.eventsTold < marks.size() && marks.timeMs(start.eventsTold) < passed) {
        ++start.eventsTold;
    }
    return start;
}

std::size_t eventsPassed(const World& world, const std::string& name, float speed, double playedMs) {
    const ClipMarks marks(world, name, speed);
    std::size_t told = 0;
    while (markTime(marks, told, 0, std::abs(speed), 0) <= playedMs) {
        ++told;
    }
    return told;
}

std::int16_t playsLeft(const World& world, const PlayingOverlay& overlay, double nowMs) { return clipPlaysLeft(world, overlay, nowMs); }

void tellOverlayEvents(World& world, Vm& vm, std::int16_t id, const std::function<void(const RunResult&)>& onStop, double now, bool ends) {
    SimObject* object = world.find(id);
    if (object == nullptr) {
        return;
    }
    // The tree runs at the moment of the event, which a tick only notices after it.
    auto tell = [&](const PlayingOverlay& o, std::int16_t event, std::int16_t percent, double atMs) {
        // A stopped one tells nothing more once its tree's stack object is gone.
        if (o.eventTree == 0 || (o.stopped && o.stackObject != 0 && world.find(o.stackObject) == nullptr)) {
            return;
        }
        SimObject* who = world.find(id);
        if (who == nullptr) {
            return;
        }
        const std::array<std::int16_t, 5> args{event, o.stackObject, percent, playsLeft(world, o, now), o.stopped ? std::int16_t{1} : std::int16_t{0}};
        world.setEventClock(std::min(atMs, now));
        const RunResult r = vm.runEvent(*who, o.codeOwner, o.eventTree, o.stackObject, args, true);
        world.setEventClock(std::nullopt);
        if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
            onStop(r);
        }
    };
    // Events can start or drop overlays, so each overlay playing now is numbered and looked up again by
    // its number before anything is done with it. Overlays started by an event are numbered 0.
    // Kept between calls so it reuses its storage. Event trees don't tell events themselves.
    thread_local std::vector<std::uint32_t> playing;
    playing.clear();
    for (auto& o : object->overlays) {
        o.serial = static_cast<std::uint32_t>(playing.size() + 1);
        playing.push_back(o.serial);
    }
    auto find = [&](std::uint32_t key) -> PlayingOverlay* {
        object = world.find(id);
        if (object == nullptr) {
            return nullptr;
        }
        const auto it = std::find_if(object->overlays.begin(), object->overlays.end(), [&](const PlayingOverlay& p) { return p.serial == key; });
        return it != object->overlays.end() ? &*it : nullptr;
    };
    for (const auto& key : playing) {
        PlayingOverlay* found = find(key);
        if (found == nullptr) {
            continue;
        }
        const double played = now - found->startMs;
        if (found->stopped && found->stop) {
            const std::int16_t percent = percentOf(played, found->stop->lengthMs);
            for (std::size_t told = 0; found != nullptr && told < kMaxEventsPerClip; ++told) {
                const auto next = nextFadingEvent(world, *found, now);
                if (!next) {
                    break;
                }
                if (next->sound.empty()) {
                    tell(PlayingOverlay(*found), next->id, percent, next->atMs);
                } else if (const auto& play = world.animationSound()) {
                    play(id, next->sound);
                }
                found = find(key);
            }
            if (found != nullptr && ends && played >= found->lengthMs) {
                const PlayingOverlay ended = *found;
                object->overlays.erase(object->overlays.begin() + (found - object->overlays.data()));
                tell(ended, kEndEvent, percent, ended.startMs + ended.lengthMs);
            }
            continue;
        }
        const bool endless = found->plays < 0;
        const double length = found->lengthMs;
        const std::int16_t percent = percentOf(played, length);
        const double blendOut = found->blendOutMs.value_or(kOverlayBlendMs);
        // The clip's own SimAntics events and the blending-out event, in the order they come, the clip's
        // own first where two come at once.
        const ClipMarks marks(world, found->name, found->speed);
        const double speed = std::abs(found->speed) > 0 ? std::abs(found->speed) : 1.0;
        const double start = found->clipStartMs();
        const double playMs = repeatedPlayMs(world, found->name, found->plays != 1);
        const double endAt = endless || !(playMs > 0) ? kNever : found->startMs + length;
        skipRestoredEvents(found->restoredAtMs, found->eventsTold, marks, start, speed, playMs);
        for (std::size_t told = 0; found != nullptr && told < kMaxEventsPerClip; ++told) {
            double markAt = markTime(marks, found->eventsTold, start, speed, playMs);
            if (markAt > endAt) {
                markAt = kNever;
            }
            const double blendOutAt = found->blendingOut || endless ? kNever : found->startMs + length - blendOut;
            if (std::min(markAt, blendOutAt) > now) {
                break;
            }
            if (markAt <= blendOutAt) {
                const auto& mark = marks[found->eventsTold];
                const auto event = static_cast<std::int16_t>(mark.id);
                ++found->eventsTold;
                if (!mark.sound.empty()) {
                    if (const auto& play = world.animationSound()) {
                        play(id, mark.sound);
                    }
                } else {
                    tell(PlayingOverlay(*found), event, percent, markAt);
                }
            } else {
                found->blendingOut = true;
                tell(PlayingOverlay(*found), kBlendingOutEvent, percent, blendOutAt);
            }
            found = find(key);
        }
        if (found == nullptr) {
            continue;
        }
        if (ends && !endless && played >= length) {
            const PlayingOverlay ended = *found;
            object->overlays.erase(object->overlays.begin() + (found - object->overlays.data()));
            tell(ended, kBlendedOutEvent, 100, ended.startMs + length);
            tell(ended, kEndEvent, 100, ended.startMs + length);
        }
    }
}

void hurryAnimations(SimObject& object, double nowMs) {
    constexpr std::size_t kHurrySpeed = 0x55;
    const std::optional<float> rate = hurriedRate(object.data[kHurrySpeed]);
    if (!rate) {
        return;
    }
    if (object.animation) {
        hurryClip(*object.animation, *rate, nowMs);
    }
    if (object.ending) {
        hurryClip(*object.ending, *rate, nowMs);
    }
    for (PlayingOverlay& overlay : object.overlays) {
        hurryClip(overlay, *rate, nowMs);
    }
    object.look.hurry(*rate);
}

void tellAnimateSimEvents(World& world, Vm& vm, std::int16_t id, const std::function<void(const RunResult&)>& onStop, double now) {
    // An event tree can start another animation or remove the object, so each event looks again.
    for (std::size_t told = 0; told < kMaxEventsPerClip; ++told) {
        SimObject* object = world.find(id);
        if (object == nullptr || !world.animationEvents()) {
            return;
        }
        // The clip that ended its wait plays on as it fades out, and its last events still come.
        PlayingAnimation* clip = nullptr;
        bool replaced = false;
        std::int16_t event = 0;
        std::string sound;
        double at = 0;
        for (auto* candidate : {object->ending ? &*object->ending : nullptr, object->animation ? &*object->animation : nullptr}) {
            if (candidate == nullptr) {
                continue;
            }
            // Its next event, the clip's own marks first where two come at once.
            const ClipMarks marks(world, candidate->name, candidate->speed);
            const double speed = std::abs(candidate->speed) > 0 ? std::abs(candidate->speed) : 1.0;
            const double end = candidate->startMs + candidate->lengthMs;
            // Walks keep to the first play, as their time goes by the distance walked, not the clock.
            const double playMs = repeatedPlayMs(world, candidate->name, candidate->loops && candidate->tellsEnd);
            skipRestoredEvents(candidate->restoredAtMs, candidate->eventsTold, marks, candidate->clipStartMs(), speed, playMs);
            std::int16_t next = 0;
            bool replacedNext = false;
            std::string nextSound;
            double when = markTime(marks, candidate->eventsTold, candidate->clipStartMs(), speed, playMs);
            if ((playMs > 0 || candidate->interrupted) && when > end) {
                when = kNever;
            } else if (std::isfinite(when)) {
                const auto& mark = marks[candidate->eventsTold];
                next = static_cast<std::int16_t>(mark.id);
                nextSound = mark.sound;
            }
            if (candidate->tellsEnd && candidate->endEventsTold == 0 && candidate->skipsBlendingOut) {
                candidate->endEventsTold = 1;
            }
            if (candidate->tellsEnd && candidate->endEventsTold == 0 && end - candidate->fadeOutMs < when) {
                next = kBlendingOutEvent;
                nextSound.clear();
                when = end - candidate->fadeOutMs;
            } else if (candidate->tellsEnd && candidate->endEventsTold == 1 && end < when) {
                next = kBlendedOutEvent;
                nextSound.clear();
                when = end;
            }
            // Replaced after its fade began, so after any 9997 and before its end.
            if (candidate->replacedAtMs && !candidate->replacedTold && *candidate->replacedAtMs < when) {
                next = kKilledEvent;
                replacedNext = true;
                nextSound.clear();
                when = *candidate->replacedAtMs;
            }
            if (when <= now) {
                clip = candidate;
                event = next;
                replaced = replacedNext;
                sound = std::move(nextSound);
                at = when;
                break;
            }
        }
        if (clip == nullptr) {
            return;
        }
        PlayingAnimation& a = *clip;
        if (replaced) {
            a.replacedTold = true;
        } else if (event == kBlendingOutEvent) {
            a.endEventsTold = 1;
        } else if (event == kBlendedOutEvent) {
            a.endEventsTold = 2;
        } else {
            ++a.eventsTold;
        }
        if (!sound.empty()) {
            if (const auto& play = world.animationSound()) {
                play(id, sound);
            }
            continue;
        }
        const double played = now - a.startMs;
        const auto percent = static_cast<std::int16_t>(a.lengthMs > 0 ? std::clamp(100.0 * played / a.lengthMs, 0.0, 100.0) : 100.0);
        const std::uint32_t owner = a.eventCodeOwner;
        const std::uint16_t tree = a.eventTree;
        const std::int16_t stackObject = a.eventStackObject;
        const std::int16_t left = clipPlaysLeft(world, a, now);
        const std::int16_t endedEarly = a.replacedTold ? 1 : 0;
        if (tree == 0) {
            continue;
        }
        // The end comes as two events, one after the other. Once the tree's stack object is deleted,
        // the clip tells its tree nothing more, not even its end.
        for (const std::int16_t sent : {event, event == kBlendedOutEvent ? kEndEvent : std::int16_t{0}}) {
            object = world.find(id);
            if (sent == 0 || object == nullptr || (stackObject != 0 && world.find(stackObject) == nullptr)) {
                break;
            }
            const std::array<std::int16_t, 5> args{sent, stackObject, percent, left, endedEarly};
            world.setEventClock(std::min(at, now));
            const RunResult r = vm.runEvent(*object, owner, tree, stackObject, args, true);
            world.setEventClock(std::nullopt);
            if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
                onStop(r);
            }
        }
    }
}

void tellLookStates(World& world, Vm& vm, std::int16_t id, std::span<const LookController::Change> changes,
                    const std::function<void(const RunResult&)>& onStop) {
    for (const auto& change : changes) {
        SimObject* sim = world.find(id);
        if (sim == nullptr) {
            return;
        }
        const auto t = std::find_if(sim->lookTargets.begin(), sim->lookTargets.end(),
                                    [&](const LookTarget& l) { return l.request == change.request; });
        if (t == sim->lookTargets.end() || t->eventTree == 0) {
            continue;
        }
        const LookTarget target = *t;
        const auto flag = static_cast<std::int16_t>(change.state == kLookEndedEarly || change.state == kLookCancelled ? 1 : 0);
        for (const int event : {change.state, change.state >= kLookDone ? kEndEvent : 0}) {
            SimObject* who = world.find(id);
            if (event == 0 || who == nullptr) {
                break;
            }
            const std::array<std::int16_t, 5> args{static_cast<std::int16_t>(event), target.stackObject,
                                                   static_cast<std::int16_t>(change.percent), static_cast<std::int16_t>(std::clamp(change.holdMs, -1, 32767)), flag};
            const RunResult r = vm.runEvent(*who, target.codeOwner, target.eventTree, target.stackObject, args, true);
            if (r.outcome != Outcome::True && r.outcome != Outcome::False) {
                onStop(r);
            }
        }
    }
    if (SimObject* sim = world.find(id)) {
        // A look started by an event tree is followed next, but the look the head is on still
        // needs its target until it ends.
        const LookRequest* current = sim->look.current();
        const int following = sim->look.following();
        const int keep = current ? std::min(current->id, following) : following;
        std::erase_if(sim->lookTargets, [&](const LookTarget& l) { return l.request < keep; });
    }
}

void noteLook(SimObject& sim) {
    const LookRequest* r = sim.look.current();
    const auto t = r ? std::find_if(sim.lookTargets.begin(), sim.lookTargets.end(), [&](const LookTarget& l) { return l.request == r->id; })
                     : sim.lookTargets.end();
    if (t == sim.lookTargets.end()) {
        sim.personData[kLookTargetPersonData] = 0;
        sim.personData[kLookPointPersonData] = 0;
        sim.personData[kLookStatePersonData] = static_cast<std::int16_t>(kLookNone);
        sim.personData[kLookHoldPersonData] = 0;
        return;
    }
    sim.personData[kLookTargetPersonData] = t->object;
    sim.personData[kLookPointPersonData] = static_cast<std::int16_t>(t->slot | t->pointKind << 12);
    sim.personData[kLookStatePersonData] = static_cast<std::int16_t>(r->state);
    sim.personData[kLookHoldPersonData] = r->untilStopped ? std::int16_t{-1} : static_cast<std::int16_t>(std::clamp(r->remainingMs, 0.0f, 32767.0f));
}

} // namespace ts2::sim
