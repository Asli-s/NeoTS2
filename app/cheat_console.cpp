#include "cheat_console.hpp"

#include "diag/log.hpp"
#include "edit_text.hpp"

#include <algorithm>
#include <cctype>
#include <exception>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

namespace app {

namespace {

const std::string kFont = "DefaultFont13";
// The game's window. Closed, a light panel 24 high across the screen's top holds a white field 16
// high with a dark 1-pixel edge, 4 in from the sides and the top. With the output open the panel is
// 200 high and the field 180 from the top. Above it the output runs from 4 in to 9 in from the right
// and from 4 to 175 down. It shows 13 rows 13 apart, and the scroll bar, 16 wide, stands 8 in from
// the screen's right over the output's height.
constexpr int kBarHeight = 24, kOpenHeight = 200, kFieldX = 4, kFieldY = 4, kOpenFieldY = 180, kFieldHeight = 16;
constexpr int kOutputX = 4, kOutputY = 4, kOutputRight = 9, kOutputBottom = 175;
constexpr int kLineHeight = 13, kPaneLines = 13, kTextX = 5;
constexpr int kScrollWidth = ts2::ui::ScrollBar::kCell, kScrollRight = 8, kScrollTop = kOutputY, kScrollBottom = kOutputBottom;
// The game's scroll bar picture: a row of 16-pixel cells, those across the screen first, then the
// upright ones: up arrow, up arrow pressed, thumb, track, down arrow, down arrow pressed.
const std::string kScrollImage = "{499db772,00001003}";
constexpr int kUpCell = 96, kUpPressedCell = 112, kThumbCell = 128, kTrackCell = 144, kDownCell = 160, kDownPressedCell = 176;
// The window's one font: the game's Letter Gothic at 11 pixels, or Lucida Console without it.
const std::string kOutputFont = "CheatConsole";
// In bytes.
constexpr std::size_t kMaxLine = 256;
constexpr std::size_t kMaxFileLine = 1024;
constexpr std::size_t kMaxOutput = 5000, kOutputDropped = 1000;

constexpr std::uint64_t kWordPressMs = 500;
constexpr std::array<float, 4> kHighlight{0, 0, 0, 1}, kSelectedText{1, 1, 1, 1};

using app::edit_text::next;
using app::edit_text::previous;

ts2::ui::Window window(const char* iid, int x, int y, int w, int h, const std::string& font = kFont) {
    ts2::ui::Window out;
    out.attributes = {{"iid", iid}, {"area", std::format("({},{},{},{})", x, y, x + w, y + h)}, {"winflag_visible", "yes"}};
    if (std::string_view(iid) == "IGZWinText") {
        out.attributes.emplace_back("font", font);
    } else {
        out.attributes.emplace_back("paint", "yes");  // a generic window draws its image only with paint
    }
    return out;
}

bool isTypable(const std::string& line) {
    if (line.empty() || line.size() > kMaxFileLine) {
        return false;
    }
    for (std::size_t at = 0; at < line.size();) {
        const std::size_t bytes = edit_text::characterBytes(line, at);
        if (bytes == 0 || static_cast<unsigned char>(line[at]) < 0x20) {
            return false;
        }
        at += bytes;
    }
    return true;
}

// One pixel of a colour, stretched over a window's area.
ts2::tga::Pixels shade(std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a) {
    return {1, 1, {r, g, b, a}};
}

} // namespace

void CheatConsole::build(ts2::ui::Screen& screen, int width) {
    width_ = width;
    bar_ = screen.addWindows({window("IGZWinGen", 0, 0, width, kBarHeight)}, 0, 0);
    screen.setImage(bar_, shade(236, 235, 248, 255));
    const int fieldW = width - 2 * kFieldX;
    edge_ = screen.addWindows({window("IGZWinGen", kFieldX, kFieldY, fieldW, kFieldHeight)}, kFieldX, kFieldY, bar_);
    screen.setImage(edge_, shade(52, 52, 60, 255));
    const int field = screen.addWindows({window("IGZWinGen", 1, 1, fieldW - 2, kFieldHeight - 2)}, 1, 1, edge_);
    screen.setImage(field, shade(255, 255, 255, 255));
    lineText_ = screen.addWindows({window("IGZWinText", kTextX, 0, fieldW - 2 * kTextX, kFieldHeight, kOutputFont)}, kTextX, 0, edge_);
    screen.setTextColor(lineText_, {0, 0, 0, 1});
    screen.setSelectionColors(lineText_, kHighlight, kSelectedText);
    pane_ = screen.addWindows({window("IGZWinGen", kOutputX, kOutputY, width - kOutputX - kOutputRight, kOutputBottom - kOutputY)}, kOutputX, kOutputY, bar_);
    screen.setImage(pane_, shade(232, 233, 255, 255));
    paneLines_.clear();
    for (int row = 0; row < kPaneLines; ++row) {
        const int y = row * kLineHeight;
        const auto line = window("IGZWinText", kTextX, y, width - kOutputX - kTextX - kScrollWidth - kScrollRight - 4, kLineHeight, kOutputFont);
        paneLines_.push_back(screen.addWindows({line}, kTextX, y, pane_));
        screen.setTextColor(paneLines_.back(), {0, 0, 0, 1});
    }
    const int scrollX = width - kScrollRight - kScrollWidth;
    const int scrollH = kScrollBottom - kScrollTop;
    scroll_.setHeight(scrollH);
    const auto cell = [&](int y, int h) {
        // The cells are inside the output, placed from its corner.
        auto w = window("IGZWinGen", scrollX - kOutputX, kScrollTop - kOutputY + y, kScrollWidth, h);
        w.attributes.emplace_back("image", kScrollImage);
        return screen.addWindows({w}, scrollX - kOutputX, kScrollTop - kOutputY + y, pane_);
    };
    const int cellSize = ts2::ui::ScrollBar::kCell;
    scrollTrack_ = cell(cellSize, scrollH - 2 * cellSize);
    screen.setImagePart(scrollTrack_, {kTrackCell, 0, kTrackCell + cellSize, cellSize});
    scrollUp_ = cell(0, cellSize);
    scrollDown_ = cell(scrollH - cellSize, cellSize);
    scrollThumb_ = cell(0, cellSize);
    screen.setImagePart(scrollThumb_, {kThumbCell, 0, kThumbCell + cellSize, cellSize});
    screen.setVisible(bar_, false);
}

void CheatConsole::layout(ts2::ui::Screen& screen) {
    screen.resize(bar_, width_, expanded_ ? kOpenHeight : kBarHeight);
    const int fieldY = expanded_ ? kOpenFieldY : kFieldY;
    screen.move(edge_, kFieldX, fieldY);
    fieldArea_ = {kFieldX, fieldY, width_ - 2 * kFieldX, kFieldHeight};
    screen.setVisible(pane_, expanded_);
}

bool CheatConsole::scroll(ts2::ui::Screen& screen, int x, int y, int lines) {
    if (!open_ || !expanded_ || y < 0 || y >= kOpenFieldY || x < 0 || x >= width_) {
        return false;
    }
    scroll_.setPosition(scroll_.position() - lines);
    showOutput(screen);
    return true;
}

void CheatConsole::toggle(ts2::ui::Screen& screen, int width) {
    if (open_) {
        close(screen);
        return;
    }
    if (bar_ < 0 || width != width_) {
        if (bar_ >= 0) {
            screen.remove(bar_);
        }
        build(screen, width);
    }
    open_ = true;
    layout(screen);
    screen.setVisible(bar_, true);
    screen.raise(bar_);
    focus(screen, true);
    showOutput(screen);
}

void CheatConsole::fit(ts2::ui::Screen& screen, int width) {
    if (!open_ || width == width_) {
        return;
    }
    screen.remove(bar_);
    build(screen, width);
    layout(screen);
    screen.setVisible(bar_, true);
    showLine(screen);
    showOutput(screen);
}

void CheatConsole::close(ts2::ui::Screen& screen) {
    if (!open_) {
        return;
    }
    focus(screen, false);
    open_ = false;
    screen.setVisible(bar_, false);
}

void CheatConsole::focus(ts2::ui::Screen& screen, bool on) {
    if (on != focused_) {
        focused_ = on;
        if (on) {
            ts2::platform::startTextInput();
        } else {
            ts2::platform::stopTextInput();
        }
    }
    showLine(screen);
}

bool CheatConsole::mouseDown(ts2::ui::Screen& screen, int x, int y, bool left, std::uint64_t ms, bool shift) {
    if (!open_) {
        return false;
    }
    const auto [fx, fy, fw, fh] = fieldArea_;
    const bool inField = x >= fx && x < fx + fw && y >= fy && y < fy + fh;
    if (inField && left) {
        caret_ = screen.textIndexAt(lineText_, x);
        if (!shift) {
            anchor_ = caret_;
        }
        if (timing_ && ms - pressedAt_ <= kWordPressMs) {
            timing_ = false;
            edit_text::selectWord(line_, anchor_, caret_);
        } else {
            timing_ = true;
            pressedAt_ = ms;
        }
        selecting_ = true;
    }
    focus(screen, inField);
    if (left && onScrollBar(x, y)) {
        scroll_.press(scrollY(y), ms);
        showOutput(screen);
    }
    return y < (expanded_ ? kOpenHeight : kBarHeight);
}

void CheatConsole::mouseMove(ts2::ui::Screen& screen, int x, int y) {
    if (selecting_) {
        const std::size_t at = screen.textIndexAt(lineText_, x);
        if (at != caret_) {
            caret_ = at;
            showLine(screen);
        }
        return;
    }
    if (scroll_.move(scrollY(y), onScrollBar(x, y))) {
        showOutput(screen);
    }
}

void CheatConsole::mouseUp(ts2::ui::Screen& screen, int, int y) {
    if (std::exchange(selecting_, false)) {
        return;
    }
    scroll_.release(scrollY(y));
    showOutput(screen);
}

void CheatConsole::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (scroll_.tick(ms)) {
        showOutput(screen);
    }
}

bool CheatConsole::onScrollBar(int x, int y) const {
    const int scrollX = width_ - kScrollRight - kScrollWidth;
    return open_ && expanded_ && x >= scrollX && x < scrollX + kScrollWidth && y >= kScrollTop && y < kScrollBottom;
}

int CheatConsole::scrollY(int y) const {
    return y - kScrollTop;
}

void CheatConsole::text(ts2::ui::Screen& screen, const std::string& typed) {
    if (!focused_) {
        return;
    }
    completion_.clear();
    insert(typed);
    showLine(screen);
}

bool CheatConsole::eraseSelection() {
    if (caret_ == anchor_) {
        return false;
    }
    replaceRange(std::min(anchor_, caret_), std::max(anchor_, caret_), {});
    return true;
}

// As in the game, pasted lines join into one, and text that starts with a line break puts in nothing.
void CheatConsole::insert(const std::string& typed) {
    if (typed.starts_with('\n')) {
        anchor_ = caret_;
        return;
    }
    const std::size_t begin = std::min(anchor_, caret_);
    const std::size_t end = caret_ == anchor_ && overwrite_ ? next(line_, caret_) : std::max(anchor_, caret_);
    const std::size_t kept = line_.size() - (end - begin);
    std::string inserted;
    for (std::size_t at = 0; at < typed.size();) {
        const std::size_t bytes = edit_text::characterBytes(typed, at);
        if (bytes == 0 || static_cast<unsigned char>(typed[at]) < 0x20) {
            at += std::max<std::size_t>(bytes, 1);
            continue;
        }
        if (kept + inserted.size() + bytes > kMaxLine) {
            break;
        }
        inserted.append(typed, at, bytes);
        at += bytes;
    }
    replaceRange(begin, end, inserted);
}

void CheatConsole::replaceRange(std::size_t begin, std::size_t end, const std::string& inserted) {
    edits_.replace(line_, caret_, anchor_, begin, end, inserted);
}

void CheatConsole::setLine(std::string line) {
    line_ = std::move(line);
    edits_.clear();
    caret_ = anchor_ = line_.size();
}

void CheatConsole::key(ts2::ui::Screen& screen, ts2::platform::Key key, ts2::sim::CheatLot* lot, bool shift, bool ctrl) {
    using ts2::platform::Key;
    if (!focused_) {
        return;
    }
    const std::pair before(anchor_, caret_);
    // The clipboard keys take Ctrl alone, so Ctrl+Shift+C still closes the window.
    const bool ctrlOnly = ctrl && !shift && !ts2::platform::altHeld();
    switch (key) {
    case Key::Return: run(screen, lot); return;
    case Key::Escape: close(screen); return;
    case Key::Backspace:
        if (!eraseSelection() && caret_ > 0) {
            replaceRange(previous(line_, caret_), caret_, {});
        }
        break;
    case Key::Delete:
        if (!eraseSelection() && caret_ < line_.size()) {
            replaceRange(caret_, next(line_, caret_), {});
        }
        break;
    case Key::Insert: overwrite_ = !overwrite_; return;
    case Key::Z:
    case Key::Y:
        if (!ctrl || ts2::platform::altHeld() ||
            !(key == Key::Z ? edits_.undo(line_, caret_, anchor_) : edits_.redo(line_, caret_, anchor_))) {
            return;
        }
        break;
    case Key::Left:
    case Key::Right:
    case Key::Home:
    case Key::End:
        if (key == Key::Left) {
            caret_ = ctrl ? edit_text::wordLeft(line_, caret_) : previous(line_, caret_);
        } else if (key == Key::Right) {
            caret_ = ctrl ? edit_text::wordRight(line_, caret_) : next(line_, caret_);
        } else {
            caret_ = key == Key::Home ? 0 : line_.size();
        }
        if (!shift) {
            anchor_ = caret_;
        }
        if (before != std::pair(anchor_, caret_)) {
            screen.showCaret(lineText_);
        }
        break;
    case Key::C:
    case Key::X:
        if (!ctrlOnly || caret_ == anchor_) {
            return;
        }
        ts2::platform::setClipboardText(line_.substr(std::min(anchor_, caret_), std::max(anchor_, caret_) - std::min(anchor_, caret_)));
        if (key == Key::X) {
            eraseSelection();
        }
        break;
    case Key::V:
        if (!ctrlOnly) {
            return;
        }
        if (const std::string pasted = ts2::platform::clipboardText(); !pasted.empty()) {
            insert(pasted);
        }
        break;
    // Up shows the line run before the one shown. Down the one after it, and past the last an empty line.
    case Key::Up:
        if (historyAt_ == 0) {
            return;
        }
        setLine(history_[--historyAt_]);
        break;
    case Key::Down:
        if (historyAt_ + 1 < history_.size()) {
            setLine(history_[++historyAt_]);
        } else if (historyAt_ + 1 == history_.size()) {
            historyAt_ = history_.size();
            setLine({});
        } else {
            return;
        }
        break;
    default: return;
    }
    showLine(screen);
}

void CheatConsole::keyUp(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift) {
    if (!focused_) {
        return;
    }
    if (key != ts2::platform::Key::Tab) {
        completion_.clear();
        return;
    }
    if (const auto name = completion_.next(line_, shift, properties_.script)) {
        setLine(std::string(*name));
        showLine(screen);
    }
    historyAt_ = history_.size();
}

void CheatConsole::act(ts2::sim::CheatResult& result) {
    switch (result.window) {
    case ts2::sim::CheatResult::Window::Expand: expanded_ = !expanded_; break;
    case ts2::sim::CheatResult::Window::Clear:
        output_.clear();
        scroll_.setLines(1, kPaneLines);
        scroll_.setPosition(0);
        break;
    case ts2::sim::CheatResult::Window::Hide: break;
    case ts2::sim::CheatResult::Window::None: break;
    }
    if (result.history) {
        mostHistory_ = result.history->most.value_or(mostHistory_);
        shortenHistory();
        if (result.history->file && !openHistory(*result.history->file)) {
            result.ok = false;
        }
    }
    if (result.familyFunds || result.request || result.terrainType) {
        asked_.push_back(result);
    }
}

bool CheatConsole::openHistory(const std::string& name) {
    const auto file = ts2::sim::historyFile(historyFolder_, name);
    if (!file) {
        addOutput("history -file takes a plain file name, without a folder.");
        return false;
    }
    auto lines = ts2::sim::readHistory(*file);
    if (!lines) {
        addOutput(ts2::diag::utf8(file->filename()) + " in the Config folder is not a history of this window. It is left alone.");
        return false;
    }
    for (auto& line : *lines) {
        if (isTypable(line)) {
            addHistory(std::move(line));
        }
    }
    historyFile_ = *file;
    historyChanged_ = true;
    return true;
}

void CheatConsole::addHistory(std::string line) {
    history_.push_back(std::move(line));
    shortenHistory();
    historyChanged_ = true;
}

void CheatConsole::shortenHistory() {
    if (history_.size() > mostHistory_) {
        history_.erase(history_.begin(), history_.end() - static_cast<std::ptrdiff_t>(mostHistory_));
        historyChanged_ = true;
    }
}

void CheatConsole::saveHistory() noexcept {
    if (historyFile_.empty() || !std::exchange(historyChanged_, false)) {
        return;
    }
    try {
        if (!ts2::sim::writeHistory(historyFile_, history_)) {
            ts2::diag::warnOnce("cheats: the history file cannot be written");
        }
    } catch (const std::exception&) {
        historyFile_.clear();
    }
}

void CheatConsole::run(ts2::ui::Screen& screen, ts2::sim::CheatLot* lot) {
    const bool wasExpanded = expanded_;
    const std::string line = line_;
    addOutput(">" + line);
    auto result = ts2::sim::runCheat(properties_, lot, ts2::sim::typedLine(line));
    asked_.clear();
    bool hides = result.window == ts2::sim::CheatResult::Window::Hide;
    for (auto& fileLine : result.lines) {
        act(fileLine);
        hides = hides || fileLine.window == ts2::sim::CheatResult::Window::Hide;
    }
    act(result);
    for (const auto& text : result.output) {
        addOutput(text);
    }
    ts2::diag::step(std::format("cheat \"{}\": {}", line, result.ok ? "done" : "failed"));
    // The output of other commands waits for expand.
    if (!expanded_ && (!result.ok || result.reported || ts2::sim::sameNoCase(std::string_view(line).substr(0, 4), "help"))) {
        expanded_ = true;
    }
    // The line itself comes into the file with the next one, or as the game quits.
    saveHistory();
    // A line the same as the last one run isn't kept twice.
    if (!line.empty() && (history_.empty() || history_.back() != line)) {
        addHistory(line);
    }
    historyAt_ = history_.size();
    setLine({});
    if (hides || (!expanded_ && !wasExpanded)) {
        close(screen);
        return;
    }
    layout(screen);
    showLine(screen);
    showOutput(screen);
}

void CheatConsole::showLine(ts2::ui::Screen& screen) {
    screen.setText(lineText_, line_);
    screen.setSelection(lineText_, focused_ ? anchor_ : 0, focused_ ? caret_ : 0);
    screen.setCaret(lineText_, focused_ ? std::optional<std::size_t>(caret_) : std::nullopt);
}

void CheatConsole::showOutput(ts2::ui::Screen& screen) {
    // The lines that fit, from the scroll bar's position.
    const std::size_t from = static_cast<std::size_t>(scroll_.position());
    for (std::size_t row = 0; row < paneLines_.size(); ++row) {
        const std::size_t at = from + row;
        screen.setText(paneLines_[row], at < output_.size() ? output_[at] : std::string());
    }
    showScrollBar(screen);
}

void CheatConsole::showScrollBar(ts2::ui::Screen& screen) {
    using Part = ts2::ui::ScrollBar::Part;
    const int cellSize = ts2::ui::ScrollBar::kCell;
    const int up = scroll_.pressed() == Part::Up ? kUpPressedCell : kUpCell;
    const int down = scroll_.pressed() == Part::Down ? kDownPressedCell : kDownCell;
    screen.setImagePart(scrollUp_, {up, 0, up + cellSize, cellSize});
    screen.setImagePart(scrollDown_, {down, 0, down + cellSize, cellSize});
    screen.move(scrollThumb_, width_ - kScrollRight - kScrollWidth - kOutputX, kScrollTop - kOutputY + scroll_.thumbTop());
}

void CheatConsole::addOutput(std::string line) {
    output_.push_back(std::move(line));
    if (output_.size() > kMaxOutput) {
        output_.erase(output_.begin(), std::next(output_.begin(), kOutputDropped));
    }
    // New output shows its end. Each output line ends with a line break, so the game's text holds one
    // empty line more, and the last row shows it.
    scroll_.setLines(static_cast<int>(output_.size()) + 1, kPaneLines);
    scroll_.setPosition(scroll_.lastPosition());
}

} // namespace app
