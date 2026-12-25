#pragma once

#include "description_box.hpp"
#include "platform/platform.hpp"
#include "swatch_strip.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <array>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The window that names something a Sim made, a novel or sewn clothes (UI script 0x0BB40021, "Custom
// Crafting dialog"): a title, a name box, a description box, Accept and Cancel. Accept needs a name
// that a file could have. A product made to sell (script 0xABBA2000) also gets its colours here, in
// one or two strips. Any name will do for it, but with two strips Accept waits until it has a colour
// of its own.
class NamingDialog {
public:
    struct Texts {
        std::string name, description;
    };

    // A product's colour choices, each starting at its colour. `coloured` when it already has a colour
    // of its own.
    struct Colours {
        std::vector<SwatchStrip::Choices> strips;
        bool coloured = false;
    };

    // An empty `title` leaves the script's own. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, const std::string& title, const Texts& texts,
              const std::optional<Colours>& colours = std::nullopt);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }

    // True when the click answers the window. `answer` then holds the texts, or nothing for Cancel.
    bool clicked(ts2::ui::Screen& screen, int window, std::optional<Texts>& answer);
    // Whether a colour was just picked, once.
    bool takePicked() { return std::exchange(picked_, false); }
    // The choice picked in each strip, in the order given.
    std::vector<std::size_t> chosen() const;
    // Puts in pictures drawn since the window opened, for the strips in the order given.
    void showPictures(const std::vector<SwatchStrip::Choices>& strips);
    // True when the boxes took the event. Tab goes from one box to the other.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void updateAccept(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1, panel_ = -1;
    bool product_ = false, coloured_ = false, picked_ = false;
    std::array<SwatchStrip, 2> strips_;
    std::size_t stripCount_ = 0;
    DescriptionBox name_, description_;
    bool accepts_ = false;
};

} // namespace app
