#pragma once

#include "formats/tga.hpp"
#include "game_scroll_bar.hpp"
#include "popup_fade.hpp"
#include "ui/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace app {

// "Make Selection": what a magazine or video game rack sells, as pictures to pick from. A player's shop
// (UI script 0xABBA9100) shows the rack's stock too, any other rack uses 0x2CB242F6. The last thing
// picked is described above the window.
class RackDialog {
public:
    struct Item {
        std::string name, price, description;
        std::int32_t cost = 0;
    };
    struct Goods {
        std::vector<Item> items;
        bool showsPrices = false;  // prices are shown, and only what the funds reach can be picked
        bool several = false;      // more than one can be picked
        bool shop = false;
        std::int64_t funds = 0;
        std::int32_t stock = 0, mostStock = 0;
    };
    struct Answer {
        bool accepted = false;
        std::vector<std::size_t> picked;
    };
    static constexpr std::uint32_t kPictureSide = 40, kDescriptionPictureSide = 117;

    // Shows it in the middle of a `width` x `height` screen. False when the UI script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, Goods goods);
    // Gives the page's items and the description the pictures they don't have yet. `pictureOf` gives an
    // item's at a size, null while there is none.
    void updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::size_t, std::uint32_t)>& pictureOf);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    std::optional<Answer> clicked(ts2::ui::Screen& screen, int window);
    // Takes the mouse for the page bar. True when the bar used it.
    bool mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y);
    // Once a frame.
    void tick(ts2::ui::Screen& screen);

private:
    struct Cell {
        int window = -1;
        bool pictured = false;
    };
    bool isPicked(std::size_t item) const;
    bool affordable(std::size_t item) const;
    void pick(ts2::ui::Screen& screen, std::size_t item);
    void showPage(ts2::ui::Screen& screen);
    void showPicks(ts2::ui::Screen& screen);
    void showStock(ts2::ui::Screen& screen);
    void describe(ts2::ui::Screen& screen, std::size_t item);

    int root_ = -1, popup_ = -1, modalBefore_ = -1;
    PopupFade popupFade_;
    GameScrollBar bar_;
    Goods goods_;
    std::vector<Cell> cells_;
    std::vector<std::size_t> picked_;
    std::optional<std::size_t> described_;
    bool describedPictured_ = false;
    std::size_t page_ = 0, pageSize_ = 1, columns_ = 1;
    int popupLeastHeight_ = 0;
    ts2::tga::Pixels stockFill_, stockGradient_;
};

} // namespace app
