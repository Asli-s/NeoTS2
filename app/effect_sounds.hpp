#pragma once

#include "audio/system.hpp"
#include "scene/effect_sound.hpp"

#include <memory>

namespace app {

// Plays effects' sounds through the game's audio, which can start after the effects do.
class EffectSounds final : public ts2::scene::EffectSoundOutput {
public:
    explicit EffectSounds(const std::unique_ptr<ts2::audio::System>& audio) : audio_(audio) {}

    std::uint32_t start(std::uint32_t track, const std::array<float, 3>& at) override {
        return audio_ ? audio_->playEffect(track, {at[0], at[1], at[2]}) : 0;
    }
    bool ready() const override { return !audio_ || audio_->ready(); }
    void move(std::uint32_t id, const std::array<float, 3>& at) override {
        if (audio_) {
            audio_->move(id, {at[0], at[1], at[2]});
        }
    }
    void stop(std::uint32_t id, bool hard) override {
        if (!audio_) {
            return;
        }
        if (hard) {
            audio_->stop(id);
        } else {
            audio_->end(id);
        }
    }

private:
    const std::unique_ptr<ts2::audio::System>& audio_;
};

} // namespace app
