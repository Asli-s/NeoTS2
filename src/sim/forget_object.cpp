#include "sim/forget_object.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

// The event tree of an animation or a Look At that had the object as its stack object hears nothing
// more, though the animation plays on.
void forgetStackObject(std::int16_t& stackObject, std::uint16_t& eventTree, std::int16_t removed) {
    if (stackObject == removed) {
        stackObject = 0;
        eventTree = 0;
    }
}

void forgetInAnimations(SimObject& sim, std::int16_t removed) {
    constexpr std::int32_t kLetGo = -1;  // as a save names the holder of an animation that lost it
    const auto forgetIn = [&](auto& clip) {
        if (clip.ikTarget == removed) {
            clip.ikTarget = 0;
        }
        if (clip.savedAnchor && clip.savedAnchor->object == removed) {
            clip.savedAnchor = AnimationAnchor{kLetGo, 0};
        }
    };
    for (auto* clip : {sim.animation ? &*sim.animation : nullptr, sim.ending ? &*sim.ending : nullptr}) {
        if (clip != nullptr) {
            forgetStackObject(clip->eventStackObject, clip->eventTree, removed);
            forgetIn(*clip);
        }
    }
    for (PlayingOverlay& overlay : sim.overlays) {
        forgetStackObject(overlay.stackObject, overlay.eventTree, removed);
        forgetIn(overlay);
    }
    for (LookTarget& look : sim.lookTargets) {
        forgetStackObject(look.stackObject, look.eventTree, removed);
    }
    // A reach needs what it moves until its end, and where that goes or comes from until the hand-off.
    const auto forgetInReach = [removed](Reaching& reach) {
        const bool needsContainer = !reach.transferred && (reach.container == removed || reach.source == removed);
        reach.lost = reach.lost || reach.object == removed || needsContainer;
        if (reach.stackObject == removed) {
            reach.stackObject = 0;
        }
    };
    if (sim.reaching) {
        forgetInReach(*sim.reaching);
    }
    std::ranges::for_each(sim.leftReaches, forgetInReach);
}

} // namespace

bool forgetObject(SimObject& sim, std::int16_t removed) {
    forgetInAnimations(sim, removed);
    constexpr std::size_t kLockoutField = 0x19, kUseCountField = 0x3E;
    constexpr std::size_t kObjectRefFields[] = {0x5A, 0x5F};
    constexpr std::size_t kCurrentInteractionObject = 0x50, kSubQueueInteractionObject = 0x9D;
    for (const std::size_t field : kObjectRefFields) {
        if (sim.data[field] == removed) {
            sim.data[field] = 0;
        }
    }
    sim.data[kLockoutField] = 0;
    sim.data[kUseCountField] = 0;
    const bool runsOnIt = std::any_of(sim.thread.frames.begin(), sim.thread.frames.end(),
                                      [&](const Frame& f) { return f.inUseList && f.runningOnId == removed; });
    if (runsOnIt || sim.personData[kCurrentInteractionObject] == removed || sim.personData[kSubQueueInteractionObject] == removed) {
        return true;
    }
    std::erase_if(sim.queue, [&](const QueuedInteraction& q) {
        return q.object == removed || q.icon() == removed;
    });
    // The running interaction keeps running without its picture, whether it is the one it started
    // with or one Add/Change Action String gave it since. A new object that takes the id later is
    // not shown in its place.
    if (sim.running && (sim.running->icon() == removed || sim.actionIconObject == removed)) {
        sim.running->iconObject = 0;
        sim.running->noIconObject = true;
        sim.running->lostIcon = true;
        sim.actionIconObject = 0;
    }
    forgetInterrupted(sim, removed);
    return false;
}

void forgetInterrupted(SimObject& sim, std::int16_t removed) {
    if (!sim.interrupted) {
        return;
    }
    if (sim.interrupted->object == removed) {
        sim.interrupted.reset();
    } else if (sim.interrupted->icon() == removed) {
        sim.interrupted->iconObject = 0;
        sim.interrupted->noIconObject = true;
        sim.interrupted->lostIcon = true;
    }
}

} // namespace ts2::sim
