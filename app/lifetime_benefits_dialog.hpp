#pragma once

#include "formats/tga.hpp"
#include "benefit_popup.hpp"
#include "sim/lifetime_benefits.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// Free Time's "Choose Lifetime Aspiration Benefits" dialog (UI script 0x0BB40008), opened from the
// lifetime tree button of the aspiration rewards tab: four tracks of four benefit buttons (cells
// from script 0x0BB40016, level 4 at the top), the points left and Accept and Cancel. Clicks choose
// or take back levels by the rules in sim::lifetime_benefits.
class LifetimeBenefitsDialog {
public:
    struct Texts {
        std::string name;                 // the Sim's full name, for "Remaining Points To Spend For %s"
        std::string aspiration, secondary;  // the third and fourth tracks' headers
        // STR# 0x95 by line: each benefit's "title|body", for its popup.
        std::vector<std::string> benefits;
    };
    // Shows the dialog over everything, in the middle of a `width` x `height` screen. `pictureOf`
    // gives a benefit's picture by its index. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, ts2::sim::lifetime_benefits::State state,
              ts2::sim::lifetime_benefits::Tables tables, const Texts& texts,
              const std::function<const ts2::tga::Pixels*(int)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when the dialog is answered: then `accepted` says whether it was Accept.
    bool clicked(ts2::ui::Screen& screen, int window, bool& accepted);
    // Choosing the secondary track's first level asks for the secondary aspiration chooser
    // first. True once after such a click.
    bool takeSecondaryAsked() { return std::exchange(secondaryAsked_, false); }
    // The chooser's answer: the aspiration index chosen (the Sim already has it) with its header
    // text, which also chooses the first level, or -1 when it was cancelled.
    void secondaryChosen(ts2::ui::Screen& screen, int aspiration, const std::string& header);
    // Taking the secondary track's first level back drops the secondary aspiration from the Sim at
    // once. True once after that, and then the header shows `header`.
    bool takeSecondaryDropped(ts2::ui::Screen& screen, const std::string& header);
    // The mouse at (x, y) in screen pixels: a benefit's popup shows while the mouse is on its button.
    void mouseAt(ts2::ui::Screen& screen, int x, int y);
    // Moves the popup's fade on. Call it every frame.
    void tick() { popup_.tick(); }
    const ts2::sim::lifetime_benefits::State& state() const { return state_; }
    const ts2::sim::lifetime_benefits::Tables& tables() const { return tables_; }

private:
    void refresh(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    ts2::sim::lifetime_benefits::State state_;
    ts2::sim::lifetime_benefits::Tables tables_;
    // The cells by track and level (index 0 unused in both).
    std::array<std::array<int, ts2::sim::lifetime_benefits::kLevels + 1>, ts2::sim::lifetime_benefits::kTracks + 1> cells_{};
    std::function<const ts2::tga::Pixels*(int)> pictureOf_;
    ts2::tga::Pixels shape_;  // the benefit pictures' shape
    std::vector<std::string> benefits_;
    BenefitPopup popup_;
    bool secondaryAsked_ = false, secondaryDropped_ = false;
};

} // namespace app
