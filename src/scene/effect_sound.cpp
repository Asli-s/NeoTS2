#include "scene/effect_sound.hpp"

namespace ts2::scene {

void EffectSound::start() {
    if (running_) {
        return;
    }
    running_ = waiting_ = true;
    clock_ = moveAt_ = 0;
}

void EffectSound::stop(bool hard) {
    if (output_ != nullptr && id_ != 0) {
        output_->stop(id_, hard);
    }
    id_ = 0;
    running_ = waiting_ = false;
}

void EffectSound::suspend() {
    if (running_) {
        stop(true);
        start();
    }
}

void EffectSound::update(float seconds, const std::array<float, 3>& position) {
    if (!running_) {
        return;
    }
    if (waiting_ && output_ != nullptr && !output_->ready()) {
        return;
    }
    clock_ += seconds;
    if (waiting_) {
        waiting_ = false;
        id_ = output_ != nullptr ? output_->start(block_.track, position) : 0;
        moveAt_ = clock_ + block_.moveEvery;
    } else if (block_.moveEvery > 0 && clock_ > moveAt_) {
        moveAt_ = clock_ + block_.moveEvery;
        if (output_ != nullptr && id_ != 0) {
            output_->move(id_, position);
        }
    }
    if (block_.length > 0 && clock_ > block_.length) {
        stop(true);
    }
}

} // namespace ts2::scene
