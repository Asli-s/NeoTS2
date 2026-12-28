#pragma once

#include "ui/screen.hpp"

#include <algorithm>
#include <cstdint>

namespace app {

// The game's "Saving Lot" box (UI script 0x49065010): its caption and a house picture, in the middle
// of the screen, over everything and taking the mouse while a lot saves. Other boxes the game shows
// while it works are built the same way from their own scripts, such as "Bulldozing Lot" (0x49001055).
class SavingPopup {
public:
    static constexpr std::uint32_t kSavingLot = 0x49065010, kBulldozingLot = 0x49001055, kCombiningHouseholds = 0xCE920EE0,
                                   kEvictingHousehold = 0x49001057, kMovingHouse = 0x49001056;
    explicit SavingPopup(std::uint32_t script = kSavingLot) : script_(script) {}

    // Shows the box in the middle of a `width` x `height` screen. Closing it makes the window that
    // was modal before modal again.
    void open(ts2::ui::Screen& screen, int width, int height) {
        close(screen);
        root_ = screen.load(kScripts, script_, 0, 0);
        if (root_ < 0) {
            return;
        }
        screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
        step_ = 1;
        showBar(screen, step_);
        modalBefore_ = screen.modal();
        screen.raise(root_);
        screen.setModal(root_);
    }

    void close(ts2::ui::Screen& screen) {
        if (root_ >= 0) {
            screen.remove(root_);
            screen.setModal(modalBefore_);
            root_ = -1;
            modalBefore_ = -1;
        }
    }

    bool isOpen() const { return root_ >= 0; }

    static constexpr int kSteps = 10;
    static constexpr int barWidth(int trackWidth, int step) { return trackWidth * std::clamp(step, 0, kSteps) / kSteps; }

    // When the other boxes' bars move is not known yet.
    void tick(ts2::ui::Screen& screen) {
        if (root_ >= 0 && script_ == kBulldozingLot && step_ < kSteps) {
            showBar(screen, ++step_);
        }
    }

private:
    void showBar(ts2::ui::Screen& screen, int step) {
        constexpr std::uint32_t kTrack = 0x6D900059, kBar = 0x6D90005A;
        const int track = screen.find(root_, kTrack), bar = screen.find(root_, kBar);
        if (track >= 0 && bar >= 0) {
            screen.resize(bar, barWidth(screen.width(track), step), screen.height(bar));
        }
    }

    static constexpr std::uint32_t kScripts = 0xA99D8A11;
    std::uint32_t script_;
    int step_ = 1;
    int root_ = -1;
    int modalBefore_ = -1;
};

} // namespace app
