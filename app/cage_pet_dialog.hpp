#pragma once

#include "cell_list.hpp"
#include "name_box.hpp"
#include "platform/platform.hpp"
#include "swatch_strip.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

// "Choose a Pet" (Dialog type 0x3E, UI script 0xFEEDBAAF): the looks a bird or womrat bought for a
// cage can have, and a box for its name. OK waits until it has a name.
class CagePetDialog {
public:
    enum class Click { None, Ok, Cancel };
    static constexpr std::uint32_t kPictureSide = 70;

    // Opens on the first look. False when the script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, SwatchStrip::Choices looks);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // Puts in pictures drawn since the window opened.
    void showPictures(ts2::ui::Screen& screen, const SwatchStrip::Choices& looks);

    Click clicked(ts2::ui::Screen& screen, int window);
    std::size_t chosen() const { return chosen_; }
    std::string name() const { return name_.name(); }
    // The mouse and keys of the name box. True when it took the event.
    bool event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen, std::uint64_t ms);

private:
    void showLooks(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1;
    CellList cells_;
    std::vector<const ts2::tga::Pixels*> looks_;
    std::size_t chosen_ = 0;
    NameBox name_;
};

} // namespace app
