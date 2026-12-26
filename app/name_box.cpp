#include "name_box.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kPlain = 2, kOrange = 3;

std::string trimmed(const std::string& text) {
    constexpr const char* kSpaces = " \t\n";
    const auto first = text.find_first_not_of(kSpaces);
    return first == std::string::npos ? std::string() : text.substr(first, text.find_last_not_of(kSpaces) - first + 1);
}

} // namespace

void NameBox::attach(ts2::ui::Screen& screen, int frame, int box, std::size_t maxCharacters) {
    *this = {};
    if (frame < 0 || box < 0) {
        return;
    }
    box_ = box;
    plain_ = screen.find(frame, kPlain);
    orange_ = screen.find(frame, kOrange);
    const auto constants = screen.childTexts(frame);
    orangeMs_ = static_cast<std::uint64_t>(std::max(0, ts2::ui::Screen::constantOf(constants, "kBlinkOnTime", 0)));
    plainMs_ = static_cast<std::uint64_t>(std::max(0, ts2::ui::Screen::constantOf(constants, "kBlinkOffTime", 0)));
    prompt_ = screen.text(box);
    text_.attach(screen, box, maxCharacters, true);
    showPrompt(screen);
}

void NameBox::attachBiography(ts2::ui::Screen& screen, int box, std::size_t maxCharacters, DescriptionBox::BarPictures bar) {
    *this = {};
    if (box < 0) {
        return;
    }
    box_ = box;
    biography_ = true;
    prompt_ = screen.text(box);
    text_.attach(screen, box, maxCharacters, false, bar);
    text_.takeLineBreaks(true);
    showPrompt(screen);
}

bool NameBox::under(const ts2::ui::Screen& screen, int x, int y) const {
    int w = box_ >= 0 ? screen.mouseWindow(x, y) : -1;
    while (w >= 0 && w != box_) {
        w = screen.parent(w);
    }
    return w >= 0;
}

void NameBox::showPrompt(ts2::ui::Screen& screen) {
    prompting_ = true;
    text_.setText(screen, prompt_);
}

void NameBox::setName(ts2::ui::Screen& screen, const std::string& name) {
    if (name.empty()) {
        showPrompt(screen);
    } else if (prompting_ || text_.text() != name) {
        prompting_ = false;
        text_.setText(screen, name);
    }
}

std::string NameBox::name() const {
    return prompting_ ? std::string() : biography_ ? text_.text() : trimmed(text_.text());
}

void NameBox::takePromptAway(ts2::ui::Screen& screen) {
    if (prompting_) {
        prompting_ = false;
        text_.replaceText(screen, {});
    }
}

void NameBox::mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift) {
    takePromptAway(screen);
    text_.mouseDown(screen, x, y, ms, shift);
}

void NameBox::unfocus(ts2::ui::Screen& screen) {
    if (!text_.focused()) {
        return;
    }
    text_.unfocus(screen);
    if (biography_) {
        if (text_.text().empty()) {
            showPrompt(screen);
        }
    } else if (!prompting_) {
        text_.setText(screen, trimmed(text_.text()));
    }
}

void NameBox::type(ts2::ui::Screen& screen, const std::string& typed) {
    if (text_.focused()) {
        takePromptAway(screen);
        text_.type(screen, typed);
    }
}

void NameBox::key(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift, bool ctrl) {
    if (endsOnReturn_ && key == ts2::platform::Key::Return) {
        unfocus(screen);
    } else if (text_.focused()) {
        takePromptAway(screen);
        text_.key(screen, key, shift, ctrl);
    }
}

void NameBox::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    text_.tick(screen, ms);
    if (plain_ < 0 || orange_ < 0) {
        return;
    }
    const bool empty = text_.text().empty();
    bool orange = false;
    if (empty ? !text_.focused() : prompting_) {
        if (turnedAt_ == 0) {
            turnedAt_ = ms;
        }
        orange = screen.visible(orange_);
        if (ms - turnedAt_ > (orange ? orangeMs_ : plainMs_)) {
            orange = !orange;
            turnedAt_ = ms;
        }
    }
    screen.setVisible(orange_, orange);
    screen.setVisible(plain_, !orange);
}

} // namespace app
