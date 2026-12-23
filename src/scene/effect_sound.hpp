#pragma once

#include "formats/effects.hpp"

#include <array>
#include <cstdint>

namespace ts2::scene {

// Where effects' sounds go. A player without one plays its effects in silence.
class EffectSoundOutput {
public:
    virtual ~EffectSoundOutput() = default;
    // Starts a track at a place in the world. Its id, 0 when it doesn't play.
    virtual std::uint32_t start(std::uint32_t track, const std::array<float, 3>& position) = 0;
    // False while sounds can't start yet but will be able to. An effect's sound then waits.
    virtual bool ready() const { return true; }
    virtual void move(std::uint32_t id, const std::array<float, 3>& position) = 0;
    // `hard` ends it at once, otherwise it fades out as its track says.
    virtual void stop(std::uint32_t id, bool hard) = 0;
};

// Plays one sound of an effect. It counts as playing from its start until it is stopped, even after its track
// has ended.
class EffectSound {
public:
    // Keeps a reference to `block` and `output`, which must outlive it.
    EffectSound(const effects::SoundBlock& block, EffectSoundOutput* output) : block_(block), output_(output) {}
    ~EffectSound() { stop(true); }
    EffectSound(const EffectSound&) = delete;
    EffectSound& operator=(const EffectSound&) = delete;

    void start();
    void stop(bool hard);
    // Ends the track but not the sound, which plays its track from the start at the next update.
    void suspend();
    void update(float seconds, const std::array<float, 3>& position);
    bool running() const { return running_; }

private:
    const effects::SoundBlock& block_;
    EffectSoundOutput* output_;
    std::uint32_t id_ = 0;
    float clock_ = 0, moveAt_ = 0;  // seconds
    bool running_ = false;
    bool waiting_ = false;  // for its first update, when its effect has been placed
};

} // namespace ts2::scene
