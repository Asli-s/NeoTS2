#pragma once

#include "edit_history.hpp"
#include "platform/platform.hpp"
#include "sim/cheats.hpp"
#include "ui/scroll_bar.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The game's cheat window, toggled with Ctrl+Shift+C. Enter runs the line and writes it after a ">"
// to the output part above the text field, which opens after an unknown command, bad arguments or
// help. After any other line the window closes, unless the output was open already. Escape closes it,
// Up and Down recall earlier lines, Tab completes a command's name, and a press elsewhere takes the
// keyboard until a press in its field.
class CheatConsole {
public:
    explicit CheatConsole(ts2::sim::CheatProperties& properties) : properties_(properties) {}
    ~CheatConsole() { saveHistory(); }
    CheatConsole(const CheatConsole&) = delete;
    CheatConsole& operator=(const CheatConsole&) = delete;

    void setHistoryFolder(std::filesystem::path folder) { historyFolder_ = std::move(folder); }

    void toggle(ts2::ui::Screen& screen, int width);
    // Follows a new screen width while open. The typed line and the output stay.
    void fit(ts2::ui::Screen& screen, int width);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return open_; }
    // Whether typing goes to the window. Then the camera's keys are left alone.
    bool takesKeys() const { return open_ && focused_; }
    // A mouse button pressed at (x, y) in UI units at time `ms`. The window stays open, and it takes
    // the keyboard only when the press is in its text field. True when the press is on the window's bar.
    bool mouseDown(ts2::ui::Screen& screen, int x, int y, bool left, std::uint64_t ms, bool shift = false);
    bool holdsMouse() const { return selecting_ || scroll_.pressed() != ts2::ui::ScrollBar::Part::None; }
    void mouseMove(ts2::ui::Screen& screen, int x, int y);
    void mouseUp(ts2::ui::Screen& screen, int x, int y);
    // Called each frame: a held scroll arrow or track press repeats.
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);
    // The mouse wheel at (x, y): over the open output it scrolls `lines` back (up) or on (down), and
    // is true.
    bool scroll(ts2::ui::Screen& screen, int x, int y, int lines);

    // Typing into the line and the keys the window uses while it is open. Enter runs the line on
    // `lot`, null outside a lot.
    void text(ts2::ui::Screen& screen, const std::string& typed);
    // A file of cheats may ask several times.
    std::vector<ts2::sim::CheatResult> takeAsked() { return std::exchange(asked_, {}); }
    void key(ts2::ui::Screen& screen, ts2::platform::Key key, ts2::sim::CheatLot* lot, bool shift = false, bool ctrl = false);
    // The game completes a name as Tab is let go, and any other key let go starts the matches over.
    void keyUp(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift);

private:
    void build(ts2::ui::Screen& screen, int width);
    void focus(ts2::ui::Screen& screen, bool on);
    // Sizes the panel and places the field for the output being open or not.
    void layout(ts2::ui::Screen& screen);
    void run(ts2::ui::Screen& screen, ts2::sim::CheatLot* lot);
    void showLine(ts2::ui::Screen& screen);
    void showOutput(ts2::ui::Screen& screen);
    void addOutput(std::string line);
    void act(ts2::sim::CheatResult& result);
    bool openHistory(const std::string& name);
    void addHistory(std::string line);
    void shortenHistory();
    void saveHistory() noexcept;
    // Leaves out control characters and broken UTF-8, and stops at the line's limit.
    void insert(const std::string& typed);
    bool eraseSelection();
    void replaceRange(std::size_t begin, std::size_t end, const std::string& inserted);
    void setLine(std::string line);

    ts2::sim::CheatProperties& properties_;
    std::vector<ts2::sim::CheatResult> asked_;
    bool open_ = false;
    bool expanded_ = false;  // the output part is shown
    bool focused_ = false;   // typing goes to the text field
    std::array<int, 4> fieldArea_{};  // the text field: x, y, width, height
    // Whether (x, y) is on the scroll bar, and y from the bar's top.
    bool onScrollBar(int x, int y) const;
    int scrollY(int y) const;
    void showScrollBar(ts2::ui::Screen& screen);

    int bar_ = -1, edge_ = -1, lineText_ = -1, pane_ = -1;
    int scrollUp_ = -1, scrollTrack_ = -1, scrollDown_ = -1, scrollThumb_ = -1;
    ts2::ui::ScrollBar scroll_;  // its position is the output's top line
    std::vector<int> paneLines_;  // the output part's rows, top first
    int width_ = 0;
    std::string line_;
    std::size_t caret_ = 0, anchor_ = 0;  // in bytes, the selection runs from the anchor to the caret
    edit_text::History edits_;
    bool overwrite_ = false;
    bool selecting_ = false;
    std::uint64_t pressedAt_ = 0;
    bool timing_ = false;
    std::deque<std::string> output_;
    std::vector<std::string> history_;
    std::size_t mostHistory_ = 100;
    std::filesystem::path historyFolder_, historyFile_;
    bool historyChanged_ = false;
    ts2::sim::CheatCompletion completion_;
    std::size_t historyAt_ = 0;  // the line shown from the history, history_.size() for a new one
};

} // namespace app
