#pragma once

#include "content/ui_data.hpp"
#include "audio_options_panel.hpp"
#include "description_box.hpp"
#include "game_options_panel.hpp"
#include "game_scroll_bar.hpp"
#include "graphics_options_panel.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace app {

// The game's panels over a neighborhood: the puck in the bottom left corner, the top bar with the
// neighborhood's name, and the bins the puck opens (families without a home, lots to place), placed
// as the game places them.
class NeighborhoodUi {
public:
    NeighborhoodUi(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height);

    // What a lot's card and tag show: a household's name, picture and bio, a community lot's
    // description, or a lot for sale's price, with the lot's name (its address).
    struct LotCard {
        bool community = false;
        std::string address, name, text;
        ts2::tga::Pixels picture;
        bool forSale = false;
        // A household's worth (its funds and its lot's value), or the price of a lot for sale. None
        // when it isn't known: the lot has no readable simulator state, or the lot isn't shown for sale.
        std::optional<std::int64_t> money;
        // A lot for sale's value, the price its card shows. Unlike the tag, the card shows it
        // whatever the lot's global 0x15 holds.
        std::optional<std::int64_t> value;
        bool apartmentLot = false;  // lot type 8, an apartment building
        // An apartment lot's households in the neighborhood's order. A household is none when no
        // family has the apartment as its home.
        struct Tenant {
            std::string name;
            std::int64_t funds = 0;
            bool atHome = false;  // its current lot is its home
            std::uint32_t lot = 0;  // its apartment's own lot, which entering it loads
            // Its Sims' portraits in the family's order, empty for a Sim without one.
            std::vector<ts2::tga::Pixels> sims;
        };
        std::vector<std::optional<Tenant>> households;
        // Its apartments, at most 4 while any is lived in, and its rent range, lowest first.
        int apartments = 0;
        std::pair<std::int64_t, std::int64_t> rent;
        std::uint32_t family = 0;  // the household living there, 0 for none
    };
    // An item a bin's strip shows: its picture and, for a lot, what its tile and description show.
    struct BinItem {
        ts2::tga::Pixels picture;   // in a strip, cut to the tile's shape
        ts2::tga::Pixels full;      // in a lot strip, the picture as read, for the description popup
        std::uint16_t product = 0;  // the pack it came with, numbered in the game's product order
        bool family = false;        // a lot that comes with its household
        std::int32_t funds = 0;     // that household's funds
        std::uint8_t type = 0;      // the lot's type (0 a house, 1 a community lot, ...)
        std::uint32_t width = 0, depth = 0;  // the lot's size in the game's 10-tile steps, road included
        std::uint8_t roadSides = 0;          // the sides its road runs along
        std::uint32_t flags = 0;             // the lot info record's flags
        std::optional<std::int32_t> value;   // the lot's value, from the simulator state in its package
        std::string name, description;
        // A lot that comes with its household: the household's name and bio (entries 0 and 1 of the
        // string list whose instance is the family's id).
        std::string familyName, familyBio;
        std::uint32_t household = 0;  // in the family bin, the family's id
    };
    // What the bins show from a neighborhood's files and the user folder's lot catalog. Reading it
    // takes a while, so it is read with the neighborhood, off the main thread.
    struct Content {
        std::vector<BinItem> families, catalogLots;
        std::vector<BinItem> specialtyLots;  // the lots the packs ship (apartments, hotels)
        std::vector<std::uint32_t> occupied;
        std::map<std::uint32_t, LotCard> cards;  // by lot id
    };
    static Content read(const std::filesystem::path& folder, const std::filesystem::path& user, const std::filesystem::path& install);

    // Shows the panels for a neighborhood (its folder in Neighborhoods and its name).
    void open(const std::filesystem::path& folder, const std::string& name, Content content);
    // The placed lots read again (after one was bulldozed): their cards and which are lived in. The
    // bins and what they show stay as they are.
    void takePlacedLots(Content content) {
        occupied_ = std::move(content.occupied);
        cards_ = std::move(content.cards);
    }
    void close();

    enum class Bin { None, Families, Lots };
    void showBin(Bin bin);

    // Shows or hides the options menu the puck's options button opens.
    void showOptions(bool show);
    // Hides every neighborhood panel (under the neighborhood chooser), or shows them again as they were.
    void hideAll(bool hide);
    // Hides the puck in the lower left corner while the free camera is on, or shows it again.
    void hidePuck(bool hide) {
        if (puck_ >= 0) {
            screen_.setVisible(puck_, !hide);
        }
    }
    GameOptionsPanel& gameOptions() { return gameOptions_; }
    GraphicsOptionsPanel& graphicsOptions() { return graphicsOptions_; }
    AudioOptionsPanel& audioOptions() { return audioOptions_; }
    // The screen has a new size: what sits at its bottom edge moves with it.
    void setSize(int width, int height);
    enum class Action { None, MainMenu, EnterLot, Quit, GameOptionChanged, GraphicsOptionChanged, AudioOptionChanged, DayNight };
    // A button released: what the player asked for.
    Action clicked(int window);
    // The lots bin's tool the mouse works as in the neighborhood. Only Bulldoze is ported.
    enum class Tool { None, Bulldoze };
    Tool tool() const { return tool_; }
    // Picks the tool, pressing its button in the lots bin and letting go of the others.
    void setTool(Tool tool);
    // The puck's camera button held down. They turn and zoom while held, as the lot puck's do.
    enum class CameraButton { None, RotateLeft, RotateRight, ZoomIn, ZoomOut };
    CameraButton heldCameraButton() const;

    // Whether a click on a lot does something: lived-in lots and lots for sale always, community
    // lots only while the lots bin is open.
    bool clickable(std::uint32_t lot) const;
    // Whether no family has the lot as its home. An empty apartment building isn't counted, as its
    // card isn't done yet.
    bool forSale(std::uint32_t lot) const;
    // Whether the families bin or the lots bin is open. Only then does a click on a lot for sale
    // open its card.
    bool binOpen() const { return bin_ != Bin::None; }
    bool familyBinOpen() const { return bin_ == Bin::Families; }
    // The family bin's households that have no family picture, in the bin's order.
    std::vector<std::uint32_t> familiesWithoutPictures() const;
    // Gives a family bin household its family picture, drawn after the bin was read.
    void setFamilyPicture(std::uint32_t family, const ts2::tga::Pixels& picture);
    // Shows a lot's card beside the lot, whose centre is at (`lotX`, `lotY`) on screen.
    void showCard(std::uint32_t lot, int lotX, int lotY);
    // The lot's centre on screen moved: the glow behind the card follows it.
    void setCardPoint(int x, int y);
    void hideCard();
    std::uint32_t cardLot() const { return cardLot_; }
    // The lot Enter Lot loads: the card's lot, or on an apartment lot's card the chosen household's
    // apartment. 0 when there is none to enter.
    std::uint32_t lotToEnter() const;
    // The household bio box of the card on screen, or null when no household card shows.
    DescriptionBox* cardBio() { return cardLot_ != 0 && bioShown_ ? &bio_ : nullptr; }
    // The text box that takes the mouse and keyboard now: the lot card's bio, else the description
    // or bio of the lot description popup shown.
    DescriptionBox* textBox() { return cardBio() ? cardBio() : popupShown_ ? popupBox_ : nullptr; }

    // Shows the tag of the lot under the mouse (0: none) over the lot's centre, at (x, y) on screen.
    void showTag(std::uint32_t lot, int x, int y);

    int root() const { return panel_; }
    // The lots a household lives on: those that can be played.
    const std::vector<std::uint32_t>& occupiedLots() const { return occupied_; }
    // A placed lot's card, nullptr for a lot the neighborhood has none of.
    const LotCard* card(std::uint32_t lot) const {
        const auto it = cards_.find(lot);
        return it == cards_.end() ? nullptr : &it->second;
    }
    // Gives a lot's card its household's family picture, drawn after the card was read.
    void setCardPicture(std::uint32_t lot, ts2::tga::Pixels picture) {
        if (const auto it = cards_.find(lot); it != cards_.end()) {
            it->second.picture = std::move(picture);
        }
    }
    // The left button went down (or up) at screen (x, y). True when a bin's scroll bar took it.
    bool mouseButton(int x, int y, bool down);
    // Every mouse move. True while a bin's scroll bar holds the mouse.
    bool mouseMove(int x, int y);
    // Called each frame: a press held on a scroll bar's track keeps paging.
    void tick();

private:
    // A strip row's parts as its script places them, for a row of the script's width: how far the
    // buttons that keep to the right edge sit from it, the scroll bar's ends, where the stretched
    // middle starts and how wide the right cap is.
    struct RowShape {
        int width = 0;
        int areaLeft = 0, areaWidth = 0;  // the tile area
        int middleLeft = 0, rightCapWidth = 0, barLeft = 0, barGap = 0;
        int nextFromRight = 0, tallerFromRight = 0, cornerFromRight = 0;
    };
    // A bin's strip of tiles: one row (window 0x1000) or, expanded, two (window 0x2000), a page at a
    // time.
    struct Strip {
        std::array<int, 2> rows{-1, -1};  // the one-row and two-row strips
        std::array<RowShape, 2> shapes;
        bool expanded = false;
        int page = 0;
        int columns = 0;  // the tiles a row holds on the page shown
        std::vector<int> tiles;             // the tiles placed in it
        std::vector<BinItem> items;         // pictures already cut to the tile's shape
        bool lots = false;                  // its items are lots, with pack logos and names
        std::array<GameScrollBar, 2> bars;  // each row's scroll bar, whose value is the page
    };
    // Sets up a strip in `holder` for its items and shows its first page collapsed.
    void openStrip(Strip& strip, int holder, std::vector<BinItem> items, bool lots);
    // The lot bin's views (Lots & Houses, Empty Lots, Beach Lots, Specialty Lots) and the Lots & Houses
    // filter (all, occupied, unoccupied), as the bin's tabs and filter buttons pick them.
    enum class LotView { Lots, EmptyLots, BeachLots, Specialty };
    enum class LotFilter { All, Occupied, Unoccupied };
    void showLotView(LotView view);
    void filterLots(LotFilter filter);
    // Handles the lot bin's tabs and filter buttons. Returns whether it was one of them.
    bool lotBinClicked(int window);
    // Shows the strip's page in its row or rows, sized to the screen.
    void layoutStrip(Strip& strip);
    // Handles Previous, Next, Expand and Collapse on a strip. Returns whether it was one of them.
    bool stripClicked(Strip& strip, int window);
    // Turns the strip to the page its scroll bar shows.
    void followBar(Strip& strip);
    // The lot description popup a lot tile's click opens.
    bool popupClicked(int window);
    void fillPopup(const BinItem& item);
    void placePopup(const Strip& strip);
    void showPopup(bool show);
    void tickPopup(std::uint64_t ms);
    // Puts a glow picture in its window at (x, y) on screen, or hides the window for an empty one.
    void showGlow(int window, ts2::tga::Pixels picture, int x, int y);
    // Fills the Apartment Info layout for an apartment lot's card.
    void showApartments(const LotCard& card);
    // Fills the Unoccupied Lot layout for a lot for sale's card.
    void showForSale(const LotCard& card);
    // Shows apartment row `row` (1 to 4) chosen and the others not.
    void chooseApartment(int row);
    // Hides every apartment row's Sim thumbnails, as the game does when the card is loaded or
    // closed. Filling the card sets them only on rows with a household, so an unoccupied row, or
    // a row whose household is missing, keeps what it had.
    void clearApartmentSims();

    ts2::ui::Screen& screen_;
    ts2::content::UiData& data_;
    int width_, height_;
    int panel_ = -1, families_ = -1, lots_ = -1, card_ = -1, options_ = -1;
    // The soft glow behind the card: its box round the panel picture, drawn with the card, and its
    // reach to the lot, drawn over the box whenever the lot's point moves.
    int glow_ = -1, glowTail_ = -1;
    int glowPanel_ = -1;  // the panel picture it surrounds
    std::array<float, 4> glowPanelRect_{};  // the panel on screen
    ts2::tga::Pixels glowBoxPicture_;  // the box's picture, which the reach is drawn over
    std::array<int, 2> glowBoxAt_{};  // where that picture is on screen
    std::array<int, 2> glowPoint_{};  // the lot's point the reach was drawn for
    OptionsMenu optionsMenu_{screen_};
    GameOptionsPanel gameOptions_{screen_, optionsMenu_};
    GraphicsOptionsPanel graphicsOptions_{screen_, optionsMenu_};
    AudioOptionsPanel audioOptions_{screen_, optionsMenu_};
    std::vector<std::pair<int, bool>> hidden_;  // the panels hideAll hid, and whether each was shown
    int tag_ = -1, tagIcon_ = -1;
    std::vector<std::array<int, 3>> tagLines_;  // each line's text in the name font, in the price font, and its sun
    std::uint32_t tagLot_ = 0;
    int puck_ = -1;
    Strip familyStrip_, lotStrip_, specialtyStrip_;
    // The lot description popup: its window and pointer, the strip and item it is for, the tile a
    // click is waiting on, and its fade.
    int popup_ = -1, popupPointer_ = -1;
    const Strip* popupStrip_ = nullptr;
    const Strip* pendingStrip_ = nullptr;
    int pendingTile_ = -1;
    std::size_t pendingItem_ = 0;
    std::uint64_t pendingSince_ = 0;
    bool popupShown_ = false;
    float popupOpacity_ = 0;
    std::uint64_t fadeTick_ = 0;
    int mouseX_ = -1, mouseY_ = -1;
    std::vector<BinItem> catalog_;  // every catalog lot, pictures cut to the tile's shape
    LotView lotView_ = LotView::Lots;
    LotFilter lotFilter_ = LotFilter::All;
    Bin bin_ = Bin::None;
    Tool tool_ = Tool::None;
    std::vector<std::uint32_t> occupied_;
    std::map<std::uint32_t, LotCard> cards_;
    std::uint32_t cardLot_ = 0;
    DescriptionBox bio_;
    DescriptionBox popupBio_, popupDescription_;  // the lot description popup's household bio and community description
    DescriptionBox* popupBox_ = nullptr;  // the one of them the popup shows, if any
    bool bioShown_ = false;
    int apartmentRow_ = 0;  // the apartment card's chosen row, 0 for none
};

} // namespace app
