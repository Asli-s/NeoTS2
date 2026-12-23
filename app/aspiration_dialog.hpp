#pragma once

#include "aspiration_panel.hpp"
#include "turn_on_dialog.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <string>

namespace app {

// "What will she aspire to?" (UI script 0xCC16A49E), shown when a child grows up or a Sim changes their
// aspiration. The aspirations stand round the Sim's portrait, the picked one's panel slides out on the
// right, and three slots below hold two turn-ons and a turn-off. Accept needs an aspiration and all
// three slots filled. With turn-ons only it is a smaller window (0xCAFE0045) with just the slots.
// Neither has a Cancel.
class AspirationDialog {
public:
    struct Inputs {
        bool turnOnsOnly = false;
        std::string question;
        int aspiration = 0;            // the primary aspiration's flag
        std::array<int, 3> turnOns{};  // two turn-ons and the turn-off, by number, 0 for none
        const ts2::tga::Pixels* portrait = nullptr;
        AspirationLists lists;
    };
    // Shows the window in the middle of a `width` x `height` screen. False when its script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Inputs inputs);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True for Accept.
    bool clicked(ts2::ui::Screen& screen, int window);
    int aspiration() const { return aspiration_; }
    const std::array<int, 3>& turnOns() const { return turnOns_; }
    TurnOnDialog& chooser() { return chooser_; }
    void tick(ts2::ui::Screen& screen);

private:
    void showSlot(ts2::ui::Screen& screen, std::size_t slot);
    void showAccept(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1, width_ = 0, height_ = 0;
    bool turnOnsOnly_ = false;
    int aspiration_ = 0;
    std::array<int, 3> turnOns_{};
    std::size_t slot_ = 0;  // the slot the chooser is open for
    AspirationPanel panel_;
    TurnOnDialog chooser_;
};

} // namespace app
