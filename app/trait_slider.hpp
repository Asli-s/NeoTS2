#pragma once

#include "meter_bar.hpp"
#include "ui/screen.hpp"

#include <cstdint>

namespace app {

// One of Create a Sim's five personality sliders, a bar of ten steps. Without a press a ring follows the
// mouse from step to step.
class TraitSlider {
public:
    static constexpr int kMost = 1000, kStep = 100;

    void attach(ts2::ui::Screen& screen, int window);
    // Shows `value`, with `most` the highest one the points left allow.
    void show(int value, int most);
    int value() const { return value_; }

    bool under(int x, int y) const;
    void mouseDown(int x);
    void mouseMove(int x, int y);
    void mouseUp() { held_ = false; }
    bool held() const { return held_; }

private:
    // The value that fills the bar up to the step under the mouse. On its left edge and left of it that is 0.
    int valueAt(int x) const;
    void pick(int value);
    void showRing(int value);
    void hideRing();

    ts2::ui::Screen* screen_ = nullptr;
    int window_ = -1, ring_ = -1;
    int trackX_ = 0, trackWidth_ = 1;
    int ringX_ = 0;  // where the ring stands at 0
    int value_ = 0, most_ = kMost;
    bool held_ = false;
    MeterBar bar_;
};

} // namespace app
