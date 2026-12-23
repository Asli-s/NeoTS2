#pragma once

#include "platform/platform.hpp"
#include "ui/screen.hpp"

namespace app {

// "What would you like to do?" (UI script 0xC11F0005), asked when a family moves into an apartment
// building where it could take an empty apartment or join a tenant.
class ApartmentChoiceDialog {
public:
    enum class Answer { None, Cancelled, TakeEmpty, JoinTenant };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return window_ >= 0; }
    // An answer closes the window.
    Answer clicked(ts2::ui::Screen& screen, int window);
    // Enter accepts once something is chosen, and Escape cancels.
    Answer key(ts2::ui::Screen& screen, ts2::platform::Key key);

private:
    void choose(ts2::ui::Screen& screen, Answer choice);
    Answer finish(ts2::ui::Screen& screen, Answer answer);

    int window_ = -1, modalBefore_ = -1;
    Answer chosen_ = Answer::None;
};

} // namespace app
