#pragma once

#include "cell_list.hpp"
#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "platform/platform.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

namespace app {

// "Give a Gift" (UI script 0xFEEDEABD): what the Sim can give on the left, the chosen gifts on the
// right, and between them two arrows that move the marked one across, under the receiver's portrait.
// Each side has a marked one of its own.
class GiftDialog {
public:
    struct Answer {
        bool accepted = false;
        std::vector<std::size_t> gifts;  // in the order they were chosen
    };
    // False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, std::size_t things);
    // Shows the receiver's portrait and the pages' pictures once they are ready. `pictureOf` gives a
    // thing's, null while it loads.
    void updatePictures(ts2::ui::Screen& screen, const ts2::tga::Pixels* portrait,
                        const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);
    // True when a scroll bar took the event.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    void tick(ts2::ui::Screen& screen);

private:
    struct Waiting {
        int cell = -1;
        std::size_t thing = 0;
    };
    struct Side {
        std::vector<std::size_t> things;
        std::optional<std::size_t> marked;
        std::vector<Waiting> waiting;  // the cells shown without their picture
        CellList cells;
        GameScrollBar bar;  // a step a page
    };
    void show(ts2::ui::Screen& screen, Side& side);
    void move(ts2::ui::Screen& screen, Side& from, Side& to);
    void turnToBar(ts2::ui::Screen& screen, Side& side);

    int root_ = -1, modalBefore_ = -1;
    bool portraitShown_ = false;
    ts2::tga::Pixels portraitShape_, cellShape_;
    std::array<Side, 2> sides_;  // the things left, then the gifts
};

} // namespace app
