#pragma once

#include "content/ui_data.hpp"
#include "formats/tga.hpp"
#include "sim/pie_menu.hpp"
#include "ui/pie_layout.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The pie menu on screen, as the game shows it: the choices round the mouse, clockwise from the
// top. A name with '/' opens a sub-menu ("Turn On.../This Light") centred on the item clicked, whose
// centre item goes back. A ring with more than 12 entries pages through them with "More..." (see
// pie::page). The Sim's head shows in the middle, behind the choices.
class PieMenuUi {
public:
    PieMenuUi(ts2::ui::Screen& screen, ts2::content::UiData& data);
    ~PieMenuUi() { close(); }
    PieMenuUi(const PieMenuUi&) = delete;
    PieMenuUi& operator=(const PieMenuUi&) = delete;

    void open(std::vector<ts2::sim::PieChoice> choices, int x, int y, int screenWidth, int screenHeight);
    void close();
    bool isOpen() const { return root_ >= 0; }
    // The choices offered, in the order they were given.
    const std::vector<ts2::sim::PieChoice>& choices() const { return choices_; }

    enum class Mouse { Move, LeftDown, LeftUp, RightDown };
    // The mouse while the menu is open: moving highlights an item. Releasing the left button after a
    // press on the menu picks the highlighted item. Pressing the left button away from the items, or
    // the right button anywhere, closes the menu. Once the mouse moved during the press and is off the
    // point the ring opened round both across and down, the release picks only a choice. Over
    // "More...", the way back or no item it does nothing.
    std::optional<ts2::sim::PieChoice> mouse(int x, int y, Mouse what);
    // Tab: the next page, as "More..." shows it. A ring without more pages closes the menu with
    // nothing chosen, as in the game.
    void tab();

    // Each ring and page shown gets a head of its own.
    unsigned shownPages() const { return shownPages_; }
    // Right and up from the head's centre, in its window's shorter sides. None beyond the menu.
    std::optional<std::array<float, 2>> mouseFromHead() const;
    static constexpr int kHeadWidth = 250, kHeadHeight = 370;
    // Stretched over the head's window.
    void setHead(ts2::tga::Pixels picture);

private:
    struct Node {
        std::string label;
        std::optional<std::size_t> choice;  // a leaf: which choice
        bool disabled = false;
        std::vector<Node> children;
        // Its icons. A sub-menu's item takes the ring from the choice that made it and the icon bits
        // of all its choices, as the game merges them.
        bool nested = false;
        std::uint16_t iconFlags = 0;
    };
    struct Shown {
        int knob = -1, litKnob = -1, text = -1;
        bool disabled = false;
    };

    // A ring of the menu: its items, the first one on the page shown, its centre and the item it
    // goes back with (sub-menus).
    struct Level {
        const std::vector<Node>* nodes = nullptr;
        std::size_t first = 0;
        int x = 0, y = 0;
        const Node* back = nullptr;
        int headX = 0, headY = 0;  // the head's centre before the ring is moved onto the screen
    };
    void show(const Level& level);
    void placeHead(const Level& level);
    void highlight(std::optional<std::size_t> item, bool back);
    std::optional<ts2::sim::PieChoice> choose(std::size_t item);
    // The entry an item shown stands for. None for "More...".
    std::optional<std::size_t> entryOf(std::size_t item) const;
    int addItem(const ts2::ui::pie::Item& item, int textWidth, std::uint32_t base, const std::string& label, bool disabled,
                const std::vector<std::uint32_t>& icons, Shown& shown);
    // A node's icon pictures, left to right. None for "More...".
    std::vector<std::uint32_t> iconsOf(const Node* node) const;
    int iconsWidth(const std::vector<std::uint32_t>& icons) const;

    ts2::ui::Screen& screen_;
    std::string moreText_;
    std::array<float, 4> textNormal_, textHighlighted_, textDisabled_;
    // The picture of each icon bit, from the pie menu script's kIcon constants. 0 for a bit it doesn't name.
    std::array<std::uint32_t, 16> iconPictures_{};
    std::vector<ts2::sim::PieChoice> choices_;
    std::vector<Node> top_;
    std::vector<Level> levels_;  // the top ring, then the sub-menus opened
    int screenWidth_ = 0, screenHeight_ = 0;
    int root_ = -1;
    ts2::ui::pie::Layout layout_;
    ts2::ui::pie::Rect head_;
    int headWindow_ = -1;
    unsigned shownPages_ = 0;
    int mouseX_ = 0, mouseY_ = 0;
    std::vector<Shown> shown_;
    ts2::ui::pie::Page page_;
    std::optional<ts2::ui::pie::Item> backItem_;
    Shown back_;
    std::optional<std::size_t> highlighted_;
    bool backHighlighted_ = false;
    bool pressed_ = false;  // the left button went down on the open menu
    bool dragged_ = false;
};

} // namespace app
