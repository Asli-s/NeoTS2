#pragma once

#include "formats/scenegraph.hpp"
#include "game_scroll_bar.hpp"
#include "scene/outfit_hair.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The game's appearance editor (Dialog type 0x15, UI script 0x8C159280 "Change Appearance"), opened
// from a mirror or dresser: a view of the Sim beside tabs for hair, jewelry, makeup, glasses,
// costume makeup, eyebrows, stubble and beards, then OK and Cancel. The hair page lists the hairs
// of a hair colour, as many a page as the script sets (8 in the game's own), each with its
// picture. The colour swatches pick the colour, and a hair's item picks that hair for every outfit
// that has one. The Sim view shows the Sim with the colour and hair picked, and dragging it turns
// the Sim. A tab opens its page, and a tab with nothing to offer the Sim is greyed. The makeup page
// lists each kind's choices with their swatches (4 a page in the game's script), the one the Sim
// wears marked, and a click picks or takes off one per kind, which the Sim view shows and OK gives
// the Sim. The grey swatch and the other pages are not filled in yet.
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
    using PictureOf = std::function<std::optional<ts2::tga::Pixels>(const ts2::scenegraph::Link&)>;
    // The hairs offered in a hair colour (a hair tone GUID), in the order shown. With `onlyTone`,
    // hairs of no colour of their own are left out.
    using HairsOf = std::function<std::vector<ts2::scenegraph::Link>(const std::string& tone, bool onlyTone)>;
    // What the hair page asks of the Sim builder: the hairs and pictures above, a hair's own colour
    // (empty for none) and the version of a hair an outfit category wears in a colour.
    struct HairSource {
        HairsOf hairsOf;
        PictureOf pictureOf;
        std::function<std::string(const ts2::scenegraph::Link&)> toneOf;
        std::function<std::optional<ts2::scenegraph::Link>(const ts2::scenegraph::Link& hair, std::uint32_t category,
                                                           const std::string& tone, bool customTones)>
            outfitHair;
        // The Sim view's picture of the Sim with these hairs, face overlay families and hair colour,
        // `width` x `height` pixels, the Sim turned `turn` radians.
        std::function<std::optional<ts2::tga::Pixels>(const ts2::scene::HairSlots& slots, const std::vector<std::string>& faceFamilies,
                                                      const std::string& tone, unsigned width, unsigned height, float turn)>
            simView;
    };
    // Fills the hair page for a Sim of hair colour `tone` with hairs `slots` in its outfits: its
    // colour's swatch is picked and its hairs listed from the first page, each with its picture, and
    // its everyday hair shows marked.
    void setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, HairSource source);
    // A face overlay row's choice: an overlay family, its first overlay's product and catalog icon.
    struct OverlayChoice {
        std::string family;
        std::uint32_t product = 0xFFFF;
        std::optional<ts2::scenegraph::Link> icon;
    };
    // The choices of a row for overlay `subtypes` (and `bins` when it names any), in the order shown.
    using OverlaysOf = std::function<std::vector<OverlayChoice>(const std::vector<std::uint32_t>& subtypes,
                                                                const std::vector<std::uint32_t>& bins)>;
    // What the makeup rows list, and the overlay families the Sim wears (as the catalog keeps GUIDs).
    void setOverlays(OverlaysOf overlaysOf, std::vector<std::string> worn);
    // Greys the tabs the Sim isn't offered (by Tab order) and opens the hair page, as the dialog
    // does when it opens.
    void setTabs(ts2::ui::Screen& screen, const std::array<bool, kTabCount>& offered);
    Tab openTab() const { return tab_; }
    const std::vector<ts2::scenegraph::Link>& hairs() const { return hairs_; }
    std::size_t firstHair() const { return first_; }
    // The hair colour and the outfits' hairs as picked, for OK to give the Sim.
    const std::string& hairTone() const { return workingTone_; }
    const ts2::scene::HairSlots& hairSlots() const { return slots_; }
    // The face's overlay families as picked, and whether a makeup pick changed them.
    const std::vector<std::string>& faceFamilies() const { return worn_; }
    bool faceChanged() const { return faceChanged_; }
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
    // Once a frame: draws the Sim view again when it has turned.
    void update(ts2::ui::Screen& screen);

private:
    // A face overlay row (one of the makeup page's): its component window, the overlays it lists,
    // and whether its first choice is the none button.
    struct OverlayRow {
        std::uint32_t component = 0;
        std::vector<std::uint32_t> subtypes, bins;
        bool none = true;
        bool built = false;
        std::vector<OverlayChoice> choices;  // the none button's has no family
        std::size_t first = 0;
        std::size_t columns = 4, perPage = 4;  // as the row's constants table gives them
        std::vector<int> items;
        GameScrollBar bar;
    };
    void showTab(ts2::ui::Screen& screen, Tab tab);
    void fillOverlayRow(ts2::ui::Screen& screen, OverlayRow& row);
    void showOverlayRow(ts2::ui::Screen& screen, OverlayRow& row);
    OverlayRow* overlayRowOf(const ts2::ui::Screen& screen, int window);
    void pickOverlay(ts2::ui::Screen& screen, OverlayRow& row, const OverlayChoice& choice);
    void showHairPage(ts2::ui::Screen& screen);
    void pickColour(ts2::ui::Screen& screen, const std::string& tone);
    void pickCustom(ts2::ui::Screen& screen);
    void checkSwatch(ts2::ui::Screen& screen, std::uint32_t swatch);
    void cutSwatches(ts2::ui::Screen& screen);
    void markChosen(ts2::ui::Screen& screen);
    void setWorkingTone(const std::string& tone);
    void pickHair(ts2::ui::Screen& screen, const ts2::scenegraph::Link& hair);
    void showSimView(ts2::ui::Screen& screen);

    int root_ = -1;
    int modalBefore_ = -1;
    Tab tab_ = Tab::Hair;
    OverlaysOf overlaysOf_;
    std::vector<std::string> worn_;
    bool faceChanged_ = false;
    std::array<OverlayRow, 4> makeupRows_;
    // The swatch pictures already made, by family, kept until the dialog closes.
    std::map<std::string, std::optional<ts2::tga::Pixels>> swatches_;
    std::vector<ts2::scenegraph::Link> hairs_;
    HairSource source_;
    std::string tone_;  // the colour picked, as its swatch's tone
    std::vector<ts2::scenegraph::Link> customHairs_;
    std::size_t first_ = 0;
    std::size_t hairColumns_ = 2, hairPerPage_ = 8;  // as the hair page's constants give them
    std::vector<int> items_;
    std::string workingTone_;  // the Sim's hair colour as picked, a hair tone GUID
    float turn_ = 0;           // the Sim view's turn, in radians, kept until the dialog closes
    std::optional<int> turnFrom_;  // the pointer's last x while dragging
    bool turned_ = false;      // the Sim view waits to be drawn again
    ts2::scene::HairSlots slots_;
    // The pictures already drawn, by hair, kept until the dialog closes.
    std::map<std::array<std::uint32_t, 4>, std::optional<ts2::tga::Pixels>> pictures_;
};

} // namespace app
