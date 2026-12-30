#pragma once

#include "sim/vm.hpp"
#include "sim/world.hpp"

#include <cstdint>
#include <functional>
#include <span>

namespace ts2::sim {

// Played backwards, a clip starts at the last event with that number. Without one it starts at its start.
struct ClipStart {
    double skippedMs = 0;
    std::size_t eventsTold = 0;
};
ClipStart startAtEvent(const World& world, const std::string& name, float speed, int event);

std::size_t eventsPassed(const World& world, const std::string& name, float speed, double playedMs);

// The play it is in counts. -1 when it plays until stopped.
std::int16_t playsLeft(const World& world, const PlayingOverlay& overlay, double nowMs);

// Runs each overlay's event tree on the object with (event, the overlay's stack object, percent
// played, its plays left, 0) for each "event=N" its clip passed, its blend-out start and its end, then drops
// finished overlays. One that fades out after Animate Stop tells -1 and its blend-out start at once,
// and its last parameter is 1. `onStop` hears of trees that end other than true or false. `nowMs` is on the
// animation clock, since the game tells events between simulation ticks. Only a pass with `ends`
// (a simulation tick) ends overlays: the game ends one in the same frame as the script that started it
// goes on, so a baby's feeding loop gives way to the next without a frame of the pose under it.
void tellOverlayEvents(World& world, Vm& vm, std::int16_t object, const std::function<void(const RunResult&)>& onStop, double nowMs,
                       bool ends = true);
inline void tellOverlayEvents(World& world, Vm& vm, std::int16_t object, const std::function<void(const RunResult&)>& onStop) {
    tellOverlayEvents(world, vm, object, onStop, world.clockMs());
}

// Runs the Animate Sim's event tree on the object with (N, its stack object, percent played, its plays left, 0)
// for each "event=N" its clip passed, in order, its temps put back after. A clip still fading out
// (SimObject::ending) tells its last events too. After -1, for a clip another replaced, the last parameter
// is 1. An Animate Object clip also tells its blend-out
// start and end, as an overlay does. `onStop` and `nowMs` as for tellOverlayEvents.
void tellAnimateSimEvents(World& world, Vm& vm, std::int16_t object, const std::function<void(const RunResult&)>& onStop, double nowMs);

// To the object's Hurry Speed (object data 0x55). Runs at the start of each tick.
void hurryAnimations(SimObject& object, double nowMs);

// Runs the look_state trees of a Sim's looks for each state they took, in order, as the game does:
// run on the Sim with (state, the stack object the Look At had, percent through, hold left, 1 for
// 9904 and 9906 else 0), its temps put back after, and once more with 9999 in place of the state
// for 9905 and 9906. Looks the Sim no longer follows drop out of SimObject::lookTargets.
void tellLookStates(World& world, Vm& vm, std::int16_t id, std::span<const LookController::Change> changes,
                    const std::function<void(const RunResult&)>& onStop);

// Puts a Sim's look into person data 0x29 to 0x2C, as the game does each frame: what the look it
// follows looks at, its state and its hold left, or no look (0, 0, 9900, 0).
void noteLook(SimObject& sim);

} // namespace ts2::sim
