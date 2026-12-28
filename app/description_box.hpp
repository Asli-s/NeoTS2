#pragma once

#include "edit_history.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace app {

struct DescriptionBoxBar {
    std::uint32_t track = 0x0DDD0150, thumb = 0xCCC30015;
};

// A script's editable text box (IGZWinTextEdit), as the neighborhood preview's description and the
// chooser's neighborhood names use them. A wrapped box comes with its upright scroll bar
// (IGZWinScrollbar2), shown only while the text has more lines than the box shows: its value is the
// line at the top. A press on the track above or below the thumb moves a page (the lines shown less
// one), held it repeats every 300 ms while the mouse stays on that part of the track, and the thumb
// follows a drag. The wheel over the text moves a line for each full 100 of its delta.
//
// A press on the text puts the caret there and takes the keyboard. Dragging selects up to the mouse,
// Shift with a press keeps the selection's other end, and a second press within 500 ms selects the
// word under it. Only spaces and line breaks end a word. Shift with a move key extends the
// selection, Ctrl moves by word, or with Home and End to the text's ends. Alt with Left goes to the
// line's start, and with Right to the place after its end. Typing, Backspace and Delete replace the
// selection. The selection and caret show only while the box has the keyboard, and the box keeps them
// when it loses it.
class DescriptionBox {
public:
    // Takes the text box and, for a box that isn't `singleLine`, the scroll bar inside it.
    // `maxCharacters` is the script's maxtext.
    using BarPictures = DescriptionBoxBar;
    void attach(ts2::ui::Screen& screen, int box, std::size_t maxCharacters, bool singleLine = false, BarPictures bar = {});
    // Shows `text` from its first line, with no caret until the box is clicked.
    void setText(ts2::ui::Screen& screen, const std::string& text);
    const std::string& text() const { return text_; }
    // Replaces the text and puts the caret after it, keeping the keyboard.
    void replaceText(ts2::ui::Screen& screen, const std::string& text);
    bool focused() const { return focused_; }
    // Takes the keyboard with the whole text selected, as a dialog shows its name box.
    void selectAll(ts2::ui::Screen& screen);
    // Sets the most characters the box takes.
    void setMaxCharacters(std::size_t maxCharacters) { maxCharacters_ = maxCharacters; }
    // Takes the keyboard with the caret after the text.
    void focus(ts2::ui::Screen& screen);
    void unfocus(ts2::ui::Screen& screen);
    // Enter starts a new line, as in the game's Sim and household bios and lot descriptions.
    void takeLineBreaks(bool take) { lineBreaks_ = take; }

    // A left press at screen (x, y) at time `ms`, `shift` when Shift is held: on the bar, or in the
    // box (which then takes the keyboard). True when it was either.
    bool mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift = false);
    bool barDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms);
    bool holdsMouse() const { return scroll_.holdsMouse() || selecting_; }
    // Every mouse move: drags a held thumb or the selection, otherwise updates which part of the bar
    // is under the mouse.
    void mouseMove(ts2::ui::Screen& screen, int x, int y);
    void mouseUp(ts2::ui::Screen& screen, int x, int y);
    // A wheel turn at screen (x, y), `delta` 120 a notch (positive: away from the player). True
    // when it was over the text.
    bool wheel(ts2::ui::Screen& screen, int x, int y, int delta);
    // Called each frame.
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

    void type(ts2::ui::Screen& screen, const std::string& typed);
    void key(ts2::ui::Screen& screen, ts2::platform::Key key, bool shift = false, bool ctrl = false);

private:
    void show(ts2::ui::Screen& screen);
    void showBar(ts2::ui::Screen& screen);
    void showCaretLine(ts2::ui::Screen& screen);
    void moveByLines(ts2::ui::Screen& screen, ts2::platform::Key key);
    void scrollDrag(ts2::ui::Screen& screen);
    // The box shows the lines from the bar's value.
    void followBar(ts2::ui::Screen& screen);
    bool inText(const ts2::ui::Screen& screen, int x, int y) const;
    // Takes out the selection. False when there is none.
    bool eraseSelection();
    void replaceRange(std::size_t begin, std::size_t end, const std::string& inserted);
    // Selects the word at the caret, or the word just before a space the caret is on.
    void selectWord();
    // The ends of the line the caret is on, without its line break.
    std::size_t lineStart(const ts2::ui::Screen& screen) const;
    std::size_t lineEnd(const ts2::ui::Screen& screen) const;

    int box_ = -1;
    GameScrollBar scroll_;
    std::size_t maxCharacters_ = 0;
    bool singleLine_ = false;
    bool lineBreaks_ = false;
    std::string text_;
    std::size_t caret_ = 0, anchor_ = 0;  // in bytes, the selection runs from the anchor to the caret
    edit_text::History history_;
    bool overwrite_ = false;
    bool focused_ = false;
    bool selecting_ = false;  // a press on the text is held
    struct Drag {
        int x = 0, y = 0;
        std::optional<std::uint64_t> scrolledAt;
    };
    std::optional<Drag> drag_;
    // Where along its line the caret was when Up or Down first moved it, in pixels.
    std::optional<int> aimX_;
    // When the last press on the text was, while a second one would select a word.
    std::uint64_t pressedAt_ = 0;
    bool timing_ = false;
};

} // namespace app
