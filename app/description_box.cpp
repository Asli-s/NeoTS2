#include "description_box.hpp"

#include "edit_text.hpp"

#include <algorithm>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
// A second press on the text within this long selects a word, wherever it is.
constexpr std::uint64_t kWordPressMs = 500;

using edit_text::characterBytes;
using edit_text::continuation;
using edit_text::next;
using edit_text::previous;

} // namespace

void DescriptionBox::attach(ts2::ui::Screen& screen, int box, std::size_t maxCharacters, bool singleLine, BarPictures pictures) {
    box_ = box;
    maxCharacters_ = maxCharacters;
    singleLine_ = singleLine;
    history_.clear();
    overwrite_ = false;
    if (box < 0 || singleLine || screen.children(box).empty()) {
        return;
    }
    // The bar is as wide as its widest picture, at the box's right edge.
    const int bar = screen.children(box).front();
    const int width = GameScrollBar::width(screen, kImages, pictures.track, pictures.thumb);
    screen.resize(bar, width, screen.height(bar));
    screen.move(bar, screen.width(box) - width, 0);
    scroll_.attach(screen, bar, kImages, pictures.track, pictures.thumb);
}

void DescriptionBox::replaceText(ts2::ui::Screen& screen, const std::string& text) {
    text_ = text;
    history_.clear();
    aimX_.reset();
    caret_ = anchor_ = text_.size();
    show(screen);
}

void DescriptionBox::setText(ts2::ui::Screen& screen, const std::string& text) {
    text_ = text;
    history_.clear();
    caret_ = anchor_ = text_.size();
    if (focused_) {
        focused_ = false;
        ts2::platform::stopTextInput();
    }
    selecting_ = timing_ = false;
    screen.setTopLine(box_, 0);
    show(screen);
}

void DescriptionBox::selectAll(ts2::ui::Screen& screen) {
    if (!focused_) {
        focused_ = true;
        ts2::platform::startTextInput();
    }
    anchor_ = 0;
    caret_ = text_.size();
    show(screen);
}

void DescriptionBox::focus(ts2::ui::Screen& screen) {
    if (box_ < 0 || focused_) {
        return;
    }
    focused_ = true;
    ts2::platform::startTextInput();
    caret_ = anchor_ = text_.size();
    show(screen);
}

void DescriptionBox::unfocus(ts2::ui::Screen& screen) {
    if (focused_) {
        focused_ = false;
        ts2::platform::stopTextInput();
    }
    show(screen);
}

void DescriptionBox::show(ts2::ui::Screen& screen) {
    if (box_ < 0) {
        return;
    }
    screen.setText(box_, text_);
    screen.setSelection(box_, focused_ ? anchor_ : 0, focused_ ? caret_ : 0);
    screen.setCaret(box_, focused_ ? std::optional<std::size_t>(caret_) : std::nullopt);
    showBar(screen);
}

void DescriptionBox::showBar(ts2::ui::Screen& screen) {
    if (singleLine_) {
        return;
    }
    // The bar's value is the top line, and with all the text fitting the box shows it from its first.
    const int lines = screen.lineCount(box_), visible = screen.visibleLines(box_);
    scroll_.set(screen, lines, visible, lines > visible ? screen.topLine(box_) : 0);
    followBar(screen);
}

void DescriptionBox::followBar(ts2::ui::Screen& screen) {
    if (!singleLine_ && screen.topLine(box_) != scroll_.value()) {
        screen.setTopLine(box_, scroll_.value());
    }
}

bool DescriptionBox::inText(const ts2::ui::Screen& screen, int x, int y) const {
    int ex = 0, ey = 0;
    for (int w = box_; w >= 0; w = screen.parent(w)) {
        if (!screen.visible(w)) {
            return false;
        }
        ex += screen.x(w);
        ey += screen.y(w);
    }
    return x >= ex && x < ex + screen.width(box_) && y >= ey && y < ey + screen.height(box_) &&
           scroll_.hit(screen, x, y) == GameScrollBar::Part::None;
}

bool DescriptionBox::barDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms) {
    if (box_ < 0 || !screen.visible(box_) || !scroll_.mouseDown(screen, x, y, ms)) {
        return false;
    }
    followBar(screen);
    return true;
}

bool DescriptionBox::mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift) {
    if (barDown(screen, x, y, ms)) {
        return true;
    }
    if (box_ < 0 || !screen.visible(box_)) {
        return false;
    }
    if (!inText(screen, x, y)) {
        return false;
    }
    caret_ = screen.textIndexAt(box_, x, y);
    if (!shift) {
        anchor_ = caret_;
    }
    if (timing_ && ms - pressedAt_ <= kWordPressMs) {
        // A third press is a plain one again.
        timing_ = false;
        selectWord();
    } else {
        timing_ = true;
        pressedAt_ = ms;
    }
    selecting_ = true;
    if (!focused_) {
        focused_ = true;
        ts2::platform::startTextInput();
    }
    show(screen);
    return true;
}

void DescriptionBox::selectWord() {
    edit_text::selectWord(text_, anchor_, caret_);
}

void DescriptionBox::mouseMove(ts2::ui::Screen& screen, int x, int y) {
    if (selecting_) {
        const std::size_t at = screen.textIndexAt(box_, x, y);
        if (at != caret_) {
            caret_ = at;
            show(screen);
        }
        return;
    }
    scroll_.mouseMove(screen, x, y);
    followBar(screen);
}

void DescriptionBox::mouseUp(ts2::ui::Screen& screen, int x, int y) {
    selecting_ = false;
    scroll_.mouseUp(screen, x, y);
}

bool DescriptionBox::wheel(ts2::ui::Screen& screen, int x, int y, int delta) {
    // The wheel works over the text only, not over the bar or while the bar holds the mouse. Each
    // full 100 of the wheel's delta (120 a notch) moves a line, and the rest is dropped.
    if (box_ < 0 || singleLine_ || holdsMouse() || !inText(screen, x, y)) {
        return false;
    }
    screen.setTopLine(box_, std::max(0, screen.topLine(box_) - delta / 100));
    showBar(screen);
    return true;
}

void DescriptionBox::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (scroll_.tick(screen, ms)) {
        followBar(screen);
    }
}

bool DescriptionBox::eraseSelection() {
    if (caret_ == anchor_) {
        return false;
    }
    replaceRange(std::min(anchor_, caret_), std::max(anchor_, caret_), {});
    return true;
}

void DescriptionBox::replaceRange(std::size_t begin, std::size_t end, const std::string& inserted) {
    history_.replace(text_, caret_, anchor_, begin, end, inserted);
}

void DescriptionBox::type(ts2::ui::Screen& screen, const std::string& typed) {
    if (!focused_) {
        return;
    }
    aimX_.reset();
    const std::size_t begin = std::min(anchor_, caret_);
    const std::size_t end = caret_ == anchor_ && overwrite_ ? next(text_, caret_) : std::max(anchor_, caret_);
    replaceRange(begin, end, edit_text::typedPart(typed, edit_text::roomFor(text_, begin, end, maxCharacters_)));
    show(screen);
}

std::size_t DescriptionBox::lineStart(const ts2::ui::Screen& screen) const {
    const auto starts = screen.lineStarts(box_);
    const auto after = std::upper_bound(starts.begin(), starts.end(), caret_);
    return after == starts.begin() ? 0 : *(after - 1);
}

std::size_t DescriptionBox::lineEnd(const ts2::ui::Screen& screen) const {
    const auto starts = screen.lineStarts(box_);
    const auto after = std::upper_bound(starts.begin(), starts.end(), caret_);
    std::size_t end = after == starts.end() ? text_.size() : *after;
    if (end > 0 && end <= text_.size() && text_[end - 1] == '\n') {
        --end;
    }
    return std::max(end, caret_);
}

void DescriptionBox::key(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift, bool ctrl) {
    using ts2::platform::Key;
    if (!focused_) {
        return;
    }
    switch (key) {
    case Key::Backspace:
        if (!eraseSelection() && caret_ > 0) {
            replaceRange(previous(text_, caret_), caret_, {});
        }
        break;
    case Key::Delete:
        if (!eraseSelection() && caret_ < text_.size()) {
            replaceRange(caret_, next(text_, caret_), {});
        }
        break;
    case Key::Insert: overwrite_ = !overwrite_; return;
    case Key::Z:
    case Key::Y:
        if (!ctrl || ts2::platform::altHeld() ||
            !(key == Key::Z ? history_.undo(text_, caret_, anchor_) : history_.redo(text_, caret_, anchor_))) {
            return;
        }
        aimX_.reset();
        break;
    case Key::Escape:
        anchor_ = caret_;
        show(screen);
        return;
    case Key::Return:
        if (lineBreaks_) {
            type(screen, "\n");
            return;
        }
        break;
    // A move key without Shift leaves no selection, the caret where the key took it.
    case Key::Left:
    case Key::Right:
    case Key::Home:
    case Key::End:
        if (key == Key::Left) {
            // Ctrl goes to the start of the word, or of the one before.
            if (ctrl) {
                caret_ = edit_text::wordLeft(text_, caret_);
            } else {
                caret_ = previous(text_, caret_);
            }
        } else if (key == Key::Right) {
            // Ctrl goes to the start of the next word.
            if (ctrl) {
                caret_ = edit_text::wordRight(text_, caret_);
            } else {
                caret_ = next(text_, caret_);
            }
        } else if (key == Key::Home) {
            caret_ = ctrl || singleLine_ ? 0 : lineStart(screen);
        } else {
            caret_ = ctrl || singleLine_ ? text_.size() : lineEnd(screen);
        }
        if (!shift) {
            anchor_ = caret_;
        }
        break;
    default: return;
    }
    show(screen);
}

} // namespace app
