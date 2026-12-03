#pragma once

#include "click_popup.hpp"
#include "meter_bar.hpp"
#include "ui/screen.hpp"

#include <string>

namespace app {

// Simology's reputation popup, opened by the personality page's Reputation button: the Sim's
// reputation (person data 0xE4, -100 to 100) as its level's name and a bar that fills right from
// the middle for a good one and left for a bad one.
class ReputationPopup {
public:
    // `page` is the Simology script's personality window.
    void attach(ts2::ui::Screen& screen, int page);

    // `button` is the Reputation button.
    void show(int button, int reputation, const std::string& firstName);
    void mouseAt(int x, int y) { popup_.mouseAt(x, y); }
    void tick() { popup_.tick(); }

private:
    void fill(int popup, int reputation, const std::string& firstName);

    ts2::ui::Screen* screen_ = nullptr;
    ClickPopup popup_;
    bool barsMade_ = false;
    MeterBar good_, bad_;
};

} // namespace app
