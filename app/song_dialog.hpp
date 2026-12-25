#pragma once

#include "description_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace app {

// The window that names a song composed on the synthesizer. Accept needs a name that a file could have.
class SongDialog {
public:
    // False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True when the click answers the window. `answer` then holds the name, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<std::string>& answer);
    // True when the name box took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    // The name when Return may accept it.
    std::optional<std::string> returned() const { return accepts_ ? std::optional(name_.text()) : std::nullopt; }

private:
    void updateAccept(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    DescriptionBox name_;
    bool accepts_ = false;
};

} // namespace app
