#pragma once

#include "swatch_strip.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The Design tool's dialog (UI script 0x3C605F85, "object design dialog"): the object's catalog name,
// one or two strips of its colour choices, the line "Cost to Update: §15", and Accept and Cancel.
class DesignDialog {
public:
    // Shows the dialog over everything with its top left at the mouse. It goes left of the mouse when
    // the mouse is further from the screen's left edge than the dialog is wide, and above it when
    // further from the top than the dialog is high. `strips` are the object's choices, each starting
    // at its current colour (at most two are shown). `cost` is the cost line. False when the script
    // is missing.
    bool open(ts2::ui::Screen& screen, int mouseX, int mouseY, const std::string& name, const std::string& cost,
              const std::vector<SwatchStrip::Choices>& strips);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    void setHidden(ts2::ui::Screen& screen, bool hidden) const {
        if (root_ >= 0) {
            screen.setVisible(root_, !hidden);
        }
    }
    // Moves the dialog while its bar at the top is held, and keeps all of it on the screen.
    enum class Hold { None, Over, Held };
    Hold drag(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    std::array<int, 2> place(const ts2::ui::Screen& screen) const { return screen.position(root_); }
    void moveTo(ts2::ui::Screen& screen, int x, int y);
    // A released button or a click on a strip. True when the dialog is answered: `accepted` then
    // tells Accept from Cancel. Accept is there however little was picked.
    bool clicked(ts2::ui::Screen& screen, int window, bool& accepted);
    void setBrushShown(bool shown) { brushShown_ = shown; }
    bool brushShown() const { return brushShown_; }
    // The strip whose picked swatch had its edit button pressed, once.
    std::optional<std::size_t> takeEdit() { return std::exchange(edit_, std::nullopt); }
    bool takeBrush() { return std::exchange(brush_, false); }
    void refuseBrush(ts2::ui::Screen& screen, const std::string& reason);
    // Whether a colour was just picked, once.
    bool takePicked() { return std::exchange(picked_, false); }
    // The choice picked in each strip, in the order given.
    std::vector<std::size_t> chosen() const;
    // Shows or hides the button that deletes the colour picked in strip `strip`, a custom one.
    void showDelete(ts2::ui::Screen& screen, std::size_t strip, bool show);
    std::optional<std::size_t> takeDelete() { return std::exchange(delete_, std::nullopt); }
    void showChoices(std::vector<SwatchStrip::Choices> strips, const std::vector<std::size_t>& chosen);
    // Puts in pictures drawn since the dialog opened, for the strips in the order given.
    void showPictures(const std::vector<SwatchStrip::Choices>& strips);

private:
    void addBrush(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    int brushButton_ = -1;
    std::optional<std::array<int, 2>> heldAt_;
    SwatchStrip strips_[2];
    std::size_t stripCount_ = 0;
    bool picked_ = false, brush_ = false, brushShown_ = false;
    std::optional<std::size_t> delete_, edit_;
};

} // namespace app
