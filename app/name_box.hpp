#pragma once

#include "description_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <string>

namespace app {

// Create a Sim's box for a first, last or family name. While it has no name it shows its prompt and
// blinks orange. The biography's box shows its prompt the same way but doesn't blink.
class NameBox {
public:
    // The window's constants give the blink's times, and the text box's own text is the prompt.
    void attach(ts2::ui::Screen& screen, int frame, int box, std::size_t maxCharacters = 18);
    void attachBiography(ts2::ui::Screen& screen, int box, std::size_t maxCharacters, DescriptionBox::BarPictures bar);
    void showPrompt(ts2::ui::Screen& screen);
    void setName(ts2::ui::Screen& screen, const std::string& name);
    // Without the spaces around it. Empty while the prompt shows.
    std::string name() const;

    bool under(const ts2::ui::Screen& screen, int x, int y) const;
    void mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift);
    void mouseMove(ts2::ui::Screen& screen, int x, int y) { text_.mouseMove(screen, x, y); }
    void mouseUp(ts2::ui::Screen& screen, int x, int y) { text_.mouseUp(screen, x, y); }
    bool holdsMouse() const { return text_.holdsMouse(); }
    bool focused() const { return text_.focused(); }
    // Takes the keyboard, leaving the prompt until something is typed.
    void focus(ts2::ui::Screen& screen) { text_.focus(screen); }
    void unfocus(ts2::ui::Screen& screen);
    void endOnReturn() { endsOnReturn_ = true; }
    bool wheel(ts2::ui::Screen& screen, int x, int y, int delta) { return text_.wheel(screen, x, y, delta); }
    void type(ts2::ui::Screen& screen, const std::string& typed);
    void key(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift, bool ctrl);

    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void takePromptAway(ts2::ui::Screen& screen);

    int box_ = -1, plain_ = -1, orange_ = -1;
    std::string prompt_;
    DescriptionBox text_;
    bool prompting_ = true;
    bool biography_ = false;
    bool endsOnReturn_ = false;
    std::uint64_t orangeMs_ = 0, plainMs_ = 0;
    std::uint64_t turnedAt_ = 0;  // ms, 0 before the first blink
};

} // namespace app
