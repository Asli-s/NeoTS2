#pragma once

#include "content/ui_data.hpp"
#include "dialog_box.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace app {

// The game's quit box, a dialog box with the game's title. It asks "Are you sure you want to quit?"
// with Yes and No, or, when there is something to save, "Do you want to save before quitting?" with
// Yes, No and Cancel. Leaving a lot with something to save asks "Do you want to save your game before
// exiting to the Neighborhood?" in the same box, with Yes, No and Cancel, or the question for a new
// neighborhood when it is left to make one. Escape answers No or Cancel.
class QuitBox {
public:
    enum class Answer { Yes, No, Cancel };

    // Shows the box over everything on a `width` x `height` screen, asking to save first when
    // `askSave`, or warning that progress will be lost when `unsaved`. Closing it makes the window
    // that was modal before modal again.
    void open(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, bool askSave = false, bool leaving = false,
              bool newNeighborhood = false, bool unsaved = false) {
        askSave_ = askSave || leaving;
        leaving_ = leaving;
        std::vector<DialogBox::Button> buttons{{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}};
        if (askSave_) {
            buttons.push_back({kCancel, data.text(kUiText, kCancelText)});
        }
        const std::uint32_t question = leaving ? (newNeighborhood ? kNewNeighborhoodQuestion : kLeaveQuestion)
                                       : askSave ? kSaveQuestion
                                       : unsaved ? kUnsavedQuestion
                                                 : kQuestion;
        box_.open(screen, width, height, data.text(kUiText, kTitle), data.text(kUiText, question), buttons);
    }

    // Asks string `text` (table and entry) of text package `group` with Yes and No. Yes leaves the
    // lot, or quits when not `leaving`, without saving.
    void openWithoutSaving(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height, std::uint32_t group,
                           std::uint32_t text, bool leaving) {
        askSave_ = false;
        leaving_ = leaving;
        const std::vector<DialogBox::Button> buttons{{kYes, data.text(kUiText, kYesText)}, {kNo, data.text(kUiText, kNoText)}};
        box_.open(screen, width, height, data.text(kUiText, kTitle), data.text(group, text), buttons);
    }

    void close(ts2::ui::Screen& screen) { box_.close(screen); }
    bool isOpen() const { return box_.isOpen(); }

    // Whether it asks to save first (Yes, No and Cancel).
    bool asksSave() const { return askSave_; }
    // Whether it asks about leaving the lot rather than quitting.
    bool leaving() const { return leaving_; }

    // A released button's answer, nothing for any other window.
    std::optional<Answer> clicked(const ts2::ui::Screen& screen, int window) const {
        switch (box_.clicked(screen, window).value_or(0)) {
        case kYes: return Answer::Yes;
        case kNo: return Answer::No;
        case kCancel: return Answer::Cancel;
        default: return std::nullopt;
        }
    }

private:
    // UIText strings, by string table and 1-based entry: the title (the product titles' entry for
    // the game itself, Mansion and Garden Stuff), the five questions, Yes, No and Cancel.
    static constexpr std::uint32_t kUiText = 0x7FA7DC7C;
    static constexpr std::uint32_t kTitle = 0x00010012, kQuestion = 0x00990003, kSaveQuestion = 0x00990007, kLeaveQuestion = 0x00990005,  // string ids, leakcheck: ok
                                   kNewNeighborhoodQuestion = 0x00990021, kUnsavedQuestion = 0x00990020;  // string ids, leakcheck: ok
    static constexpr std::uint32_t kYesText = 0x008E0003, kNoText = 0x008E0004, kCancelText = 0x008E0002;    // string ids, leakcheck: ok
    // The game's Yes, No and Cancel button ids.
    static constexpr std::uint32_t kYes = 0x5301814C, kNo = 0x53018149, kCancel = 0x53018147;

    DialogBox box_;
    bool askSave_ = false, leaving_ = false;
};

} // namespace app
