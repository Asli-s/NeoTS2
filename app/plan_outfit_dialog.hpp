#pragma once

#include "formats/scenegraph.hpp"
#include "game_scroll_bar.hpp"
#include "formats/tga.hpp"
#include "scene/age_data.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <tuple>
#include <vector>

namespace app {

// A drawn picture cut to an item's rounded `shape`. A picture wider than the shape keeps its full
// height and loses its sides.
ts2::tga::Pixels framedClothingPicture(ts2::tga::Pixels picture, const ts2::tga::Pixels& shape);

// The game's outfit planner (Dialog type 0x11, UI script 0x8C159250 "Plan Outfit"), opened from a
// dresser: a view of the Sim beside the Tops, Bottoms and Outfits tabs over a rack of the household
// wardrobe's pieces for one outfit category, then OK and Cancel. The rack shows the open tab's pieces
// a page at a time (2 across and 3 down in the game's script) with the pieces picked marked. A click
// picks a piece, which the Sim view shows: a top or bottom with the other picked, an outfit alone.
// Until a piece or another tab is clicked the view shows the Sim's own clothes, and OK changes
// nothing. Dragging the Sim view turns the Sim.
// Suggest an Outfit (type 0x31) is the same window over a shop's clothes for a shopper. It opens on
// Outfits with the first one on the Sim, and OK suggests what is picked.
class PlanOutfitDialog {
public:
    // Shows the dialog over everything, in the middle of a `width` x `height` screen. False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height, bool suggests = false);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // What the dialog asks of the Sim builder: a piece's picture (asked the first time it is shown,
    // nullopt keeps the item's own), and the Sim view's picture of the Sim wearing an outfit (by part,
    // see ts2::scene::plannedOutfit) at `width` x `height` pixels, turned `turn` radians.
    struct Source {
        std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>> worn;  // the Sim's own outfit (see ts2::scene::wornOutfit)
        std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link& piece, bool tall)> pictureOf;
        std::function<std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>(const ts2::scene::OutfitPick& pick)> planned;
        std::function<std::optional<ts2::tga::Pixels>(const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned,
                                                      unsigned width, unsigned height, float turn)>
            simView;
    };
    // Fills the rack for a Sim that wears `top`, `bottom` and `body` in the category (none for a part it
    // hasn't): each tab's pick is the piece it wears when the rack has it, else the first. It opens on
    // Outfits when the Sim wears a body there, else on Tops when it wears a top, else on Outfits.
    // Tops and Bottoms are offered only when both have pieces, Outfits when it has any.
    void setRack(ts2::ui::Screen& screen, ts2::scene::OutfitRack rack, const std::optional<ts2::scenegraph::Link>& top,
                 const std::optional<ts2::scenegraph::Link>& bottom, const std::optional<ts2::scenegraph::Link>& body, Source source);
    // The outfit as planned, by part, for OK to give the Sim.
    const std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>>& planned() const { return planned_; }
    // The pieces picked on the open tab: a top and a bottom, or a body.
    std::vector<ts2::scenegraph::Link> picked() const;
    // A released button. The answer once given: true for OK, false for Cancel.
    std::optional<bool> clicked(ts2::ui::Screen& screen, int window);
    // Whether a point (in UI units) is over the Sim view.
    bool overSimView(const ts2::ui::Screen& screen, int x, int y) const;
    // Dragging the Sim view: from where the drag starts, to where the pointer is now, and its end,
    // which gives the middle of the view.
    void startTurn(int x);
    void turnTo(int x);
    std::array<int, 2> endTurn(const ts2::ui::Screen& screen);
    bool turning() const { return turnFrom_.has_value(); }
    // Once a frame: draws the Sim view again when it has turned, or while the Sim's hair `swings`.
    void update(ts2::ui::Screen& screen, bool swings);

private:
    // The tabs by their part flag, in the order of their buttons.
    enum class Tab : std::uint32_t { Tops = 0x04, Bottoms = 0x10, Outfits = 0x08 };
    const std::vector<ts2::scenegraph::Link>& shown() const;
    std::size_t& pickOf(Tab tab);
    ts2::scene::OutfitPick pick() const;
    void markTab(ts2::ui::Screen& screen, Tab tab);
    void showTab(ts2::ui::Screen& screen, Tab tab);
    void showPage(ts2::ui::Screen& screen);
    void showSimView(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    bool suggests_ = false;
    ts2::scene::OutfitRack rack_;
    Source source_;
    std::map<std::uint32_t, std::vector<ts2::scenegraph::Link>> planned_;
    Tab tab_ = Tab::Outfits;
    std::size_t topPick_ = 0, bottomPick_ = 0, bodyPick_ = 0;
    std::size_t first_ = 0;  // the first piece of the page shown
    std::size_t rows_ = 3, columns_ = 2;
    GameScrollBar bar_;
    std::vector<int> items_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, bool>, std::optional<ts2::tga::Pixels>> pictures_;
    float turn_ = 0;
    std::optional<int> turnFrom_;
    bool turned_ = false;
};

} // namespace app
