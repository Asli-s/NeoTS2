#pragma once

#include "platform/platform.hpp"
#include "ui/screen.hpp"

namespace app {

// The lot card's Package Lot dialog (UI script 0xEFFF4500). The game's choice to send the lot to
// TheSims2.com is hidden, as that site is gone.
class PackageLotDialog {
public:
    enum class Answer { None, Ok, Cancel };

    // False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    Answer clicked(const ts2::ui::Screen& screen, int window) const;
    static Answer key(const ts2::platform::Event& e);

private:
    int root_ = -1;
    int modalBefore_ = -1;
};

} // namespace app
