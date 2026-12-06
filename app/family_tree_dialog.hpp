#pragma once

#include "formats/famt.hpp"
#include "game_scroll_bar.hpp"
#include "formats/tga.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The Family Tree dialog (UI script 0x49065190), opened from the Relationships panel's Family Tree
// button for the selected Sim. It shows the Sim with its spouse, its brothers and sisters, its
// parents and grandparents, and its children and grandchildren, joined by lines. Three dots under a
// portrait mean that Sim has family not shown. A click on a Sim shows that Sim's tree instead.
class FamilyTreeDialog {
public:
    // What the dialog knows of the neighborhood's Sims, by neighbor id.
    struct Family {
        // The Sim's family ties of a kind (family ties record), in their saved order.
        std::function<std::vector<std::int16_t>(std::int16_t, ts2::famt::TieType)> ties;
        // Whether the Sim has a family ties entry at all.
        std::function<bool(std::int16_t)> hasTies;
        // Whether a neighbor with that id exists.
        std::function<bool(std::int16_t)> exists;
        std::function<std::string(std::int16_t)> name;  // first name and surname
        // Whether the Sim has died, so its portrait is shown in grey.
        std::function<bool(std::int16_t)> grey;
        // The Sim's portrait, null while it isn't ready.
        std::function<const ts2::tga::Pixels*(std::int16_t)> picture;
    };

    // Shows the dialog for `sim` over everything, centred on a `width` x `height` screen. False
    // when the script is missing or the Sim isn't a neighbor.
    bool open(ts2::ui::Screen& screen, int width, int height, std::int16_t sim, Family family);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A released button. True when it closes the dialog (OK).
    bool clicked(ts2::ui::Screen& screen, int window);
    // The mouse at (x, y), the left button `down`: presses and drags the scroll bars. True while a
    // bar holds the mouse, so the press doesn't reach the windows under it.
    bool mouse(ts2::ui::Screen& screen, int x, int y, bool down);
    // Puts portraits on that have become ready and repeats a held press on a scroll bar. Call it
    // every frame.
    void tick(ts2::ui::Screen& screen);

public:
    struct Rect {
        int left = 0, top = 0, right = 0, bottom = 0;
        int width() const { return right - left; }
        int height() const { return bottom - top; }
    };

private:
    // A Sim in the tree: its node, and the room it takes with the line to its spouse.
    struct Record {
        bool placed = false;
        Rect node, rect;
    };
    // A line piece: a picture of group 0x499DB772 stretched over its rect.
    struct Piece {
        std::uint32_t image = 0;
        Rect rect;
    };

    void rebuild(ts2::ui::Screen& screen);
    void layout();

    Record* record(std::int16_t sim);
    bool hasRecord(std::int16_t sim) const { return records_.contains(sim); }
    std::int16_t firstTie(std::int16_t sim, ts2::famt::TieType type) const;
    std::vector<std::int16_t> tiesOf(std::int16_t sim, ts2::famt::TieType type) const;
    std::pair<std::int16_t, std::int16_t> parents(std::int16_t sim) const;
    bool areSpouses(std::int16_t a, std::int16_t b) const;
    std::vector<std::int16_t> children(std::int16_t a, std::int16_t b, int mode) const;

    Rect makeNode(std::int16_t sim, int x, int y);
    Rect placeAncestors(std::int16_t sim, int x, int y, int levels);
    Rect placeCouple(std::int16_t a, std::int16_t b, int x, int y, bool fullA, bool fullB);
    Rect placeChildren(std::int16_t a, std::int16_t b, int x, int y, int levels, bool toRight, int mode);

    Rect addPiece(std::uint32_t image, int x, int y, int w, int h);
    Rect verticalLine(Rect upper, Rect lower);
    Rect horizontalLine(Rect left, Rect right, bool up);
    Rect connect(std::int16_t a, std::int16_t b, bool siblings, bool fullA, bool fullB);

    void fillNode(ts2::ui::Screen& screen, int node, std::int16_t sim, bool isRoot);
    bool showPicture(ts2::ui::Screen& screen, int node, std::int16_t sim);
    void showMore(ts2::ui::Screen& screen, int node, std::int16_t sim);
    void scroll(ts2::ui::Screen& screen);
    void placeHighlight(ts2::ui::Screen& screen);

    int root_ = -1, modalBefore_ = -1, area_ = -1, canvas_ = -1, highlight_ = -1, title_ = -1;
    std::string titleFormat_;
    Family family_;
    std::int16_t sim_ = 0;
    // The script's constants and the node's size.
    int spacing_ = 30, ancestors_ = 2, descendants_ = 2, marginX_ = 5, marginY_ = 5, shadowX_ = 25, shadowY_ = 5;
    int nodeW_ = 70, nodeH_ = 48;
    // The line pictures' sizes.
    std::array<int, 2> vertical_{6, 6}, horizontalTop_{3, 3}, horizontalBottom_{3, 3}, elbow_{8, 13}, halfLine_{40, 15};
    std::map<std::int16_t, Record> records_;
    std::optional<std::int16_t> spouse_;
    std::vector<std::int16_t> siblings_;
    std::vector<Piece> pieces_;
    // The bars scroll the tree when it is larger than its area. Otherwise it stays centred there.
    GameScrollBar verticalBar_, horizontalBar_;
    int centreX_ = 0, centreY_ = 0, canvasDx_ = 0, canvasDy_ = 0;
    int canvasShiftX_ = 0, canvasShiftY_ = 0;  // from tree coordinates to the canvas'

    bool mouseDown_ = false;
    std::map<int, std::int16_t> buttons_;                // a node's button -> its Sim
    std::vector<std::pair<int, std::int16_t>> waiting_;  // nodes whose portraits aren't ready yet
};

} // namespace app
