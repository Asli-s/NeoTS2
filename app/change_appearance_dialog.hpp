#pragma once

#include "formats/scenegraph.hpp"
#include "game_scroll_bar.hpp"
#include "hair_component.hpp"
#include "jewelry_page.hpp"
#include "overlay_rows.hpp"
#include "scene/jewelry.hpp"
#include "scene/outfit_hair.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The game's appearance editor (Dialog type 0x15, UI script 0x8C159280 "Change Appearance"), opened
// from a mirror or dresser: a view of the Sim beside tabs for hair, jewelry, makeup, glasses,
// costume makeup, eyebrows, stubble and beards, then OK and Cancel. The hair page lists the hairs
// of a hair colour, as many a page as the script sets (8 in the game's own), each with its
// picture. The colour swatches pick the colour, and a hair's item picks that hair for every outfit
// that has one. The Sim view shows the Sim with the colour and hair picked, and dragging it turns
// the Sim. A tab opens its page, and a tab with nothing to offer the Sim is greyed. The makeup page
// lists each kind's choices with their swatches (4 a page in the game's script), the glasses and
// costume makeup tabs share one page of pictured choices, and eyebrows, stubble and beards share
// another with the facial hair colours. The ones the Sim wears show marked, and a click picks or
// takes off a choice, which the Sim view shows and OK gives the Sim. The hair page's grey swatch is
// not done.
class ChangeAppearanceDialog {
public:
    // The tabs, each with its page. Glasses and costume makeup share one page, and so do eyebrows,
    // stubble and beards.
    enum class Tab { Hair, Jewelry, Makeup, Glasses, CostumeMakeup, Eyebrows, Stubble, Beards };
    static constexpr std::size_t kTabCount = 8;

    // Shows the dialog over everything, in the middle of a `width` x `height` screen. False when the
    // script is missing.
    bool open(ts2::ui::Screen& screen, int width, int height);
    void close(ts2::ui::Screen& screen);
    bool isOpen() const { return root_ >= 0; }
    // A hair's picture, asked for the first time its page is shown while the dialog is open. Nullopt
    // keeps the item's own picture.
    using PictureOf = HairComponent::PictureOf;
    // The hairs offered in a hair colour (a hair tone GUID), in the order shown. With `onlyTone`,
    // hairs of no colour of their own are left out.
    using HairsOf = HairComponent::HairsOf;
    // What the hair page asks of the Sim builder: the hairs and pictures above, a hair's own colour
    // (empty for none) and the version of a hair an outfit category wears in a colour.
    struct HairSource {
        HairsOf hairsOf;
        PictureOf pictureOf;
        std::function<std::string(const ts2::scenegraph::Link&)> toneOf;
        std::function<std::uint32_t(const ts2::scenegraph::Link&)> product;
        std::function<std::optional<ts2::scenegraph::Link>(const ts2::scenegraph::Link& hair, std::uint32_t category,
                                                           const std::string& tone, bool customTones)>
            outfitHair;
        bool elder = false;
        std::optional<std::array<bool, JewelryPage::kOutfitCount>> hasOutfit;  // see HairComponent::Source
        // The Sim view's picture, `width` x `height` pixels, the Sim turned `turn` radians.
        std::function<std::optional<ts2::tga::Pixels>(const ts2::scene::AppearanceLook& look, unsigned width, unsigned height, float turn)>
            simView;
    };
    // Fills the hair page for a Sim of hair colour `tone` with hairs `slots` in its outfits: its
    // colour's swatch is picked and its hairs listed from the first page, each with its picture, and
    // its everyday hair shows marked.
    void setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, HairSource source);
    using OverlayChoice = OverlayRows::Choice;
    using OverlaySource = OverlayRows::Source;
    // What the overlay rows list, the overlay families the Sim wears (as the catalog keeps GUIDs) and
    // the face's hair tone the facial hair page opens on. An elder is offered only the grey colour.
    void setOverlays(ts2::ui::Screen& screen, OverlaySource source, std::vector<std::string> worn, const std::string& faceTone, bool elder);
    void setJewelry(JewelryPage::Source source, ts2::scene::JewelryLists worn) { jewelry_.setSource(std::move(source), std::move(worn)); }
    // Greys the tabs the Sim isn't offered (by Tab order) and opens the hair page, as the dialog
    // does when it opens.
    void setTabs(ts2::ui::Screen& screen, const std::array<bool, kTabCount>& offered);
    Tab openTab() const { return tab_; }
    const std::vector<ts2::scenegraph::Link>& hairs() const { return hair_.hairs(); }
    std::size_t firstHair() const { return hair_.firstHair(); }
    // The hair colour and the outfits' hairs as picked, for OK to give the Sim.
    const std::string& hairTone() const { return hair_.hairTone(); }
    const ts2::scene::HairSlots& hairSlots() const { return hair_.hairSlots(); }
    // The face's overlay families and hair tone as picked, and whether a pick changed them.
    const std::vector<std::string>& faceFamilies() const { return overlayRows_.worn(); }
    const std::string& faceTone() const { return overlayRows_.faceTone(); }
    bool faceChanged() const { return faceChanged_; }
    const ts2::scene::JewelryLists& jewelry() const { return jewelry_.worn(); }
    bool jewelryChanged() const { return jewelry_.changed(); }
    // A released button. The answer once given: true for OK, false for Cancel. A tab opens its page,
    // the page arrows turn the hair page and a hair's item picks that hair.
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
    static constexpr std::size_t kMakeupRows = 4, kOverlayPageRow = 4, kFacialHairRow = 5;
    void showTab(ts2::ui::Screen& screen, Tab tab);
    void showFacialColours(ts2::ui::Screen& screen);
    void pickFacialColour(ts2::ui::Screen& screen, const std::string& tone);
    void cutSwatches(ts2::ui::Screen& screen);
    void showSimView(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    Tab tab_ = Tab::Hair;
    bool elder_ = false;
    bool faceChanged_ = false;
    // The makeup rows, then the glasses and costume row and the facial hair row.
    OverlayRows overlayRows_;
    HairComponent hair_;
    JewelryPage jewelry_;
    decltype(HairSource::simView) simView_;
    float turn_ = 0;           // the Sim view's turn, in radians, kept until the dialog closes
    std::optional<int> turnFrom_;  // the pointer's last x while dragging
    bool turned_ = false;      // the Sim view waits to be drawn again
};

} // namespace app
