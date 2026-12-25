#pragma once
// Rules for an object's turn in a tick.

#include "sim/world.hpp"

#include <cstddef>

namespace ts2::sim {

// Whether scripts have switched the object off (object data 0x38, the object disable flags). It gets
// no turn then: its script, sleep and timers all stand still.
inline bool isSwitchedOff(const SimObject& object) {
    constexpr std::size_t kDisableFlags = 0x38;
    constexpr int kAnyReason = 0x07;
    return (object.data[kDisableFlags] & kAnyReason) != 0;
}

// Object data 0x19, the lockout, and 0x57, Disable All Interactions, are counts of ticks. They go
// down after each tick the object's script runs in.
inline void countTicksDown(SimObject& object) {
    constexpr std::size_t kLockout = 0x19, kDisableInteractions = 0x57;
    for (const std::size_t field : {kLockout, kDisableInteractions}) {
        if (object.data[field] != 0) {
            --object.data[field];
        }
    }
}

// Whether those counts go down while the object's script sleeps. A Sim's do, and those of an object
// with a lockout. Any other object's wait until its script runs again.
inline bool countsWhileAsleep(const SimObject& object) {
    constexpr std::size_t kLockout = 0x19;
    return object.isPerson() || object.data[kLockout] != 0;
}

} // namespace ts2::sim
