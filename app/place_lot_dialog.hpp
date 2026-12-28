#pragma once

#include "description_box.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <string>

namespace app {

// The two dialogs the lots bin's placing asks with once a lot fits where it was dropped:
// - Rename (the game's "Place Lot Dialog", UI script 0x49001035) after a house: its name box holds
//   the house's name, all selected, and OK is open while the name, spaces trimmed, is not empty and
//   holds none of < > : \ / " | * ? [ ] or a semicolon.
// - Choose Lot Type (UI script 0x49001002) after an empty lot: Residential or Community, and a name
//   box holding "<Enter Lot Name>", all selected. A click or key in the box while that text shows
//   clears it. OK is open while the name, spaces trimmed, is not empty.
// Both are centred on the screen and modal. Enter in the box answers OK while OK is open, Escape
// answers Cancel.
class PlaceLotDialog {
public:
    enum class Kind { Rename, ChooseLotType };
    enum class Answer { None, Ok, Cancel };

    // Shows the dialog on a `width` x `height` screen with `text` in its name box. False when the
    // script is missing. `question` replaces the script's own, and the house beside it goes.
    bool open(ts2::ui::Screen& screen, int width, int height, Kind kind, const std::string& text, const std::string& question = {});
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    Kind kind() const { return kind_; }

    // A released button: the type buttons switch, OK (while open) and Cancel answer.
    Answer clicked(ts2::ui::Screen& screen, int window);
    // The left button going down: true when it was on the name box.
    bool mouseDown(ts2::ui::Screen& screen, int x, int y, std::uint64_t ms, bool shift);
    void mouseMove(ts2::ui::Screen& screen, int x, int y) { box_.mouseMove(screen, x, y); }
    void mouseUp(ts2::ui::Screen& screen, int x, int y) { box_.mouseUp(screen, x, y); }
    Answer type(ts2::ui::Screen& screen, const std::string& typed);
    Answer key(ts2::ui::Screen& screen, const ts2::platform::Event& e);

    // The name as typed, and the type chosen (0 residential, 1 community).
    const std::string& name() const { return box_.text(); }
    std::uint8_t lotType() const { return community_ ? 1 : 0; }
    // Closes OK after a name was refused, until the name changes.
    void refuseOk(ts2::ui::Screen& screen);

private:
    void updateOk(ts2::ui::Screen& screen);
    // Clears the box while it still shows its starting text, as Choose Lot Type does.
    void clearPrompt(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    Kind kind_ = Kind::Rename;
    DescriptionBox box_;
    bool prompt_ = false;  // the box still shows "<Enter Lot Name>"
    bool community_ = false;
    bool okOpen_ = false;
};

// Whether a name the Rename dialog's OK takes: not empty once spaces are trimmed, and none of
// < > : \ / " | * ? [ ] or a semicolon. Exposed for tests.
bool renameAllowed(const std::string& name);

// The characters Choose Lot Type's OK refuses a name for, with the game's message.
bool lotTypeNameAllowed(const std::string& name);

} // namespace app
