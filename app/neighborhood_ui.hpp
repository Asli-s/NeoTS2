#pragma once

#include "content/ui_data.hpp"
#include "audio_options_panel.hpp"
#include "camera_options_panel.hpp"
#include "game_tips_panel.hpp"
#include "credits_panel.hpp"
#include "card_sims.hpp"
#include "decoration_bin.hpp"
#include "description_box.hpp"
#include "game_options_panel.hpp"
#include "game_scroll_bar.hpp"
#include "graphics_options_panel.hpp"
#include "household_info_page.hpp"
#include "sim/household_combine.hpp"
#include "sim/move_in_rules.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <future>
#include <initializer_list>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The game's tuning list for families and lots, none when it can't be read. It opens a large package,
// so it is for a thread that can wait.
std::optional<ts2::fcns::Tunings> familyTunings(const std::filesystem::path& install);

// The game's panels over a neighborhood: the puck in the bottom left corner, the top bar with the
// neighborhood's name, and the bins the puck opens (families without a home, lots to place), placed
// as the game places them.
class NeighborhoodUi {
public:
    NeighborhoodUi(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height);

    struct LotCard {
        struct Friends {
            bool any = false;
            std::set<std::uint32_t> lots;
        };
        struct Business {
            std::int32_t rank = 0;
            std::size_t employees = 0, customers = 0;
        };
        bool community = false;
        std::string address, name, text;
        ts2::tga::Pixels picture;
        bool forSale = false;  // also a hotel or a vacation home
        // A household's worth (its funds and its lot's value), or the price of a lot for sale. None
        // when it isn't known: the lot has no readable simulator state, or the lot isn't shown for sale.
        std::optional<std::int64_t> money;
        // A lot for sale's value, the price its card shows. Unlike the tag, the card shows it
        // whatever the lot's global 0x15 holds.
        std::optional<std::int64_t> value;
        std::optional<std::int64_t> ownedValue;  // with its business
        bool apartmentLot = false;  // lot type 8, an apartment building
        // An apartment lot's households in the neighborhood's order. A household is none when no
        // family has the apartment as its home.
        struct Tenant {
            std::string name, bio;
            std::int64_t funds = 0;
            bool atHome = false;  // its current lot is its home
            std::optional<std::string> visiting;  // as the card's
            std::uint32_t visitingLot = 0;
            std::uint32_t lot = 0;  // its apartment's own lot, which entering it loads
            std::uint32_t family = 0;
            ts2::sim::HouseholdCount count;  // as the card's
            std::vector<CardSim> sims;  // in the family's order
            Friends friends;
        };
        std::vector<std::optional<Tenant>> households;
        bool emptyApartment = false;  // one is still taken, but no family lives in it anymore
        // Its apartments, at most 4 while any is lived in, and its rent range, lowest first.
        int apartments = 0;
        std::pair<std::int64_t, std::int64_t> rent;
        std::uint32_t family = 0;  // the household living there, 0 for none
        // Counted only while the family bin holds a household.
        ts2::sim::HouseholdCount count;
        bool away = false;  // the household is visiting another lot
        std::optional<std::string> visiting;  // the lot it visits by name, empty for one elsewhere
        std::uint32_t visitingLot = 0;
        std::string owner;  // the owner's household
        std::int64_t worth = 0;  // the lived-in lot's part of `money`
        // On a lot nobody lives on only the owner its card names.
        // Their character files are read when the card first opens.
        std::vector<CardSim> sims;
        Friends friends;
        bool simsComplete = false;
        std::uint8_t lotType = 0;   // the lot description's type
        bool movedOutOf = false;    // a household moved out of it (lot flag 8)
        bool owned = false;         // a neighbor owns the lot, as with an owned business
        bool visited = false;       // a household is there now
        std::optional<Business> business;
        // From the top: the lot's season (0 spring to 3 winter), or each household's on a lived-in
        // apartment lot, then 4, an empty picture, when an apartment is free.
        std::vector<std::uint8_t> tagIcons;

        bool livedOn() const { return !community && !forSale; }
    };
    // An item a bin's strip shows: its picture and, for a lot, what its tile and description show.
    struct BinItem {
        ts2::tga::Pixels picture;   // in a strip, cut to the tile's shape
        ts2::tga::Pixels full;      // in a lot strip, the picture as read, for the description popup
        std::uint16_t product = 0;  // the pack it came with, numbered in the game's product order
        bool family = false;        // a lot that comes with its household
        std::int32_t funds = 0;     // that household's funds
        // And the kind of neighborhood whose bins offer the household (FAMI value 8): 1 a main
        // neighborhood, 2 a university.
        std::uint32_t familyKind = 0;
        std::uint8_t type = 0;      // the lot's type (0 a house, 1 a community lot, ...)
        std::uint32_t width = 0, depth = 0;  // the lot's size in the game's 10-tile steps, road included
        std::uint8_t roadSides = 0;          // the sides its road runs along
        std::uint32_t flags = 0;             // the lot info record's flags
        std::optional<std::int32_t> value;   // the lot's value, from the simulator state in its package
        std::string name, description;
        // A lot that comes with its household: the household's name and bio (entries 0 and 1 of the
        // string list whose instance is the family's id).
        std::string familyName, familyBio;
        ts2::tga::Pixels householdPicture;  // a lot catalog house's picture of its household
        std::uint32_t household = 0;  // in the family bin, the family's id
        std::filesystem::path file;   // a catalog lot's package
        std::int16_t friends = 0;     // and its family friends (see content::familyFriends)
        ts2::sim::HouseholdCount count;
    };
    // What the bins show from a neighborhood's files and the user folder's lot catalog. Reading it
    // takes a while, so it is read with the neighborhood, off the main thread.
    struct Content {
        std::vector<BinItem> families, catalogLots;
        std::vector<BinItem> specialtyLots;  // the lots the packs ship (apartments, hotels)
        std::vector<std::uint32_t> occupied;
        std::map<std::uint32_t, LotCard> cards;  // by lot id
        std::int32_t hoodType = 1;               // the neighborhood's type (1 a main neighborhood, 2 a college)
        std::vector<DecorationBin::Item> decorations;  // what the decorations bin lists
        std::shared_future<CharacterFiles> characters;
        std::filesystem::path user, install;
        bool houseInfo = false;
        ts2::sim::HouseholdLimits householdLimits;  // read only while the family bin holds a household
    };
    // Reads what a neighborhood shows from its own package (see scene::addNeighborhood) and the
    // main neighborhood's households beside it.
    static Content read(const std::filesystem::path& hoodPackage, const std::filesystem::path& user, const std::filesystem::path& install);
    // The households on lots and in the family bin whose family picture is missing.
    static std::vector<std::uint32_t> householdsWithoutPictures(const Content& content);

    // Shows the panels for a neighborhood (its folder in Neighborhoods and its name). In a
    // sub-neighborhood, `mainName` is the main neighborhood's, which its top bar's Return button
    // names.
    void open(const std::filesystem::path& folder, const std::string& name, Content content, const std::string& mainName = {});
    void setName(const std::string& name);
    // Shows each top bar sub-neighborhood chooser's version for whether the neighborhood in `folder`
    // has one of that kind, as after a college is made.
    void showSubNeighborhoodChoosers(const std::filesystem::path& folder);
    // Lets the family bin's Send Sims to College be clicked when there is a college.
    void enableSendToCollege(const std::filesystem::path& folder);
    // The households read again after a save or a bulldoze wrote the neighborhood: the family bin,
    // the lots' cards and which lots are lived in. The other bins stay as they are.
    void takeHouseholds(Content content);
    void close();

    enum class Bin { None, Families, Lots, Decorations };
    void showBin(Bin bin);
    // The key tables' tab numbers: 1 families, 2 lots and houses, 3 options, 5 decorations.
    void tabKey(std::int32_t tab);

    // Shows or hides the options menu the puck's options button opens.
    void showOptions(bool show);
    // Hides every neighborhood panel (under the neighborhood chooser), or shows them again as they were.
    void hideAll(bool hide);
    // Hides the puck and the bin or options it has open while the free camera is on, or shows them
    // again as they were. The top bar stays.
    void hideForFreeCamera(bool hide);
    GameOptionsPanel& gameOptions() { return gameOptions_; }
    GraphicsOptionsPanel& graphicsOptions() { return graphicsOptions_; }
    AudioOptionsPanel& audioOptions() { return audioOptions_; }
    CameraOptionsPanel& cameraOptions() { return cameraOptions_; }
    // The open neighborhood's type (1 a main neighborhood, 2 a university).
    std::int32_t hoodType() const { return hoodType_; }
    GameTipsPanel& gameTips() { return gameTips_; }
    CreditsPanel& credits() { return credits_; }
    // The screen has a new size: what sits at its bottom edge moves with it.
    void setSize(int width, int height);
    enum class Action { None, MainMenu, EnterLot, Quit, GameOptionChanged, GraphicsOptionChanged, AudioOptionChanged, CameraOptionChanged, DayNight, CollegeChooser, DowntownChooser, ShoppingChooser, VacationChooser, SeasonChooser, ReturnToMain, CreateFamily, SendToCollege, RenameLot, PackageLot, Story, Snapshot, JoinTenant, MoveTenant };
    // A button released: what the player asked for.
    Action clicked(int window);
    bool collegeOpen() const;
    std::shared_future<CharacterFiles> characterFiles() const { return characters_; }
    // The tool the mouse works as in the neighborhood: one of the lots bin's, the
    // decorations bin's placing or the family bin's Move Family.
    enum class Tool { None, MoveLot, Bulldoze, PlaceLot, Decorate, MoveFamily, MoveHouse };
    Tool tool() const { return tool_; }
    // Picks the tool, pressing its button in the bin and letting go of the others. Any tool
    // but PlaceLot lets go of the empty lot size chosen.
    void setTool(Tool tool);
    // What a click in the lots bin chose to place: a house's catalog package or a specialty lot's
    // template, or an empty lot size (the bin's index, see sim::emptyLotSize). Taken once.
    struct PlaceChoice {
        std::filesystem::path catalogLot;
        int emptySize = -1;
        bool specialty = false;
    };
    std::optional<PlaceChoice> takePlaceChoice() { return std::exchange(placeChoice_, std::nullopt); }
    // The decoration a click in the decorations bin chose to place, 0 for its Hand Tool. Taken once.
    std::optional<DecorationBin::Choice> takeDecorationChoice() { return std::exchange(decorationChoice_, std::nullopt); }
    // See DecorationBin::takeDelete and DecorationBin::removeCustom.
    std::filesystem::path takeDecorationDelete() { return decorations_.takeDelete(); }
    void removeCustomDecorations(const std::filesystem::path& package);
    void relistDecorations() { decorations_.relist(); }
    void setDecorationHistory(bool undo, bool redo) { decorations_.setHistory(undo, redo); }
    // The puck's story button looks pressed while the story album is open. The album closes the open
    // bin or options menu, which open again when it closes.
    void setStoryOpen(bool open);
    std::string decorationName(std::uint32_t guid) const { return decorations_.name(guid); }
    // The decorations bin's E or H key (see DecorationBin::toolKey).
    void decorationToolKey(bool eyedropper) {
        if (decorations_.toolKey(eyedropper)) {
            setTool(Tool::Decorate);
            decorationChoice_ = decorations_.takeChoice();
        }
    }
    // A decoration picture the game would draw itself (see DecorationBin::pictureToDraw), and the one drawn.
    std::optional<std::pair<std::uint32_t, std::string>> decorationPictureToDraw() { return decorations_.pictureToDraw(); }
    void setDrawnDecorationPicture(std::uint32_t guid, std::optional<ts2::tga::Pixels> picture) {
        decorations_.setDrawnPicture(guid, std::move(picture));
    }
    // The puck's camera button held down. They turn and zoom while held, as the lot puck's do.
    enum class CameraButton { None, RotateLeft, RotateRight, ZoomIn, ZoomOut };
    CameraButton heldCameraButton() const;

    // `home` is the household's lot and `lots` its friends' and relatives'.
    struct Friends {
        std::uint32_t home = 0;
        std::set<std::uint32_t> lots;
        bool operator==(const Friends&) const = default;
    };
    // None while the card's friends button isn't pressed.
    std::optional<Friends> shownFriends() const;

    bool clickable(std::uint32_t lot) const;
    // False while a bin is open or a household is out on the lot, when a click opens the card.
    bool showsEmptyLotMessage(std::uint32_t lot) const;
    // Whether nobody lives there or owns it.
    bool enterableEmpty(std::uint32_t lot) const;
    // The decorations bin doesn't count.
    bool binOpen() const { return bin_ == Bin::Families || bin_ == Bin::Lots; }
    bool familyBinOpen() const { return bin_ == Bin::Families; }
    bool decorationsBinOpen() const { return bin_ == Bin::Decorations; }
    // The household chosen in the family bin to move into a lot, with its name and funds. The game's
    // bin keeps it chosen until another tile, a tool or another bin is chosen. None while no family
    // tile is chosen.
    const BinItem* movingFamily() const {
        return bin_ == Bin::Families && chosenStrip_ == &familyStrip_ && chosenItem_ < familyStrip_.items.size() ? &familyStrip_.items[chosenItem_]
                                                                                                                 : nullptr;
    }
    // Why a household in the family bin can't move into a lot, and what it can do in an apartment building.
    ts2::sim::MoveInRefusal moveInRefusal(const LotCard& lot, const BinItem& family) const;
    ts2::sim::ApartmentChoice apartmentChoice(const LotCard& building, const BinItem& family) const;
    // The tenant chosen on a card shown to pick who the household joins, none when it can't join one.
    std::optional<LotCard::Tenant> tenantToJoin() const;
    // A household that can move out of its home, with the Move Family tool.
    struct Resident {
        std::uint32_t family = 0, home = 0;
        std::uint8_t lotType = 0;
        std::int64_t worth = 0;
        std::uint32_t building = 0;  // the apartment building it lives in, 0 for none
        std::string name;
        std::optional<std::string> visiting;
    };
    // The household living on a lot, or the only one in an apartment building.
    std::optional<Resident> resident(std::uint32_t lot) const;
    // Shows an apartment building's card to pick the tenant that moves out.
    void showTenants(std::uint32_t lot, int lotX, int lotY);
    std::optional<Resident> chosenTenant() const;
    // Shows the household chosen in the family bin at the mouse, as the game does: its family picture
    // 86 pixels square, with its bottom left corner at (`x`, `y`). Hidden when `shown` is false or no
    // household is chosen.
    void showMovingFamily(bool shown, int x, int y);
    // Lets go of the household chosen in the family bin and hides its picture, as it moves into a lot.
    void dropMovingFamily();
    // The family bin's households that have no family picture, in the bin's order.
    std::vector<std::uint32_t> familiesWithoutPictures() const;
    // Gives a family bin household its family picture, drawn after the bin was read.
    void setFamilyPicture(std::uint32_t family, const ts2::tga::Pixels& picture);
    // Shows a lot's card beside the lot, whose centre is at (`lotX`, `lotY`) on screen. With `join` an
    // apartment building's card picks the tenant the household chosen in the family bin joins.
    void showCard(std::uint32_t lot, int lotX, int lotY, bool join = false);
    // The lot's centre on screen moved: the glow behind the card follows it.
    void setCardPoint(int x, int y);
    void hideCard();
    std::uint32_t cardLot() const { return cardLot_; }
    // The lot Enter Lot loads: the card's lot, or on an apartment lot's card the chosen household's
    // apartment. 0 when there is none to enter.
    std::uint32_t lotToEnter() const;
    struct Visit {
        std::uint32_t lot = 0;
        std::string household, lotName;
    };
    std::optional<Visit> visitOfChosen() const;
    DescriptionBox* cardBio() { return cardLot_ != 0 ? shownBio_ : nullptr; }
    // Call it after each event the text box took.
    void followTypedText();
    // Not in the neighborhood's files yet.
    struct TypedTexts {
        std::map<std::uint32_t, std::string> bios;          // by family id
        std::map<std::uint32_t, std::string> descriptions;  // by lot id
        // By character GUID.
        std::map<std::uint32_t, std::int16_t> aspirations;
        bool empty() const { return bios.empty() && descriptions.empty() && aspirations.empty(); }
    };
    const TypedTexts& typedTexts() const { return typed_; }
    void forgetTypedTexts() { typed_ = {}; }
    // The text box that takes the mouse and keyboard now: the lot card's text box, else the description
    // or bio of the lot description popup shown.
    DescriptionBox* textBox() { return cardBio() ? cardBio() : popupShown_ ? popupBox_ : nullptr; }

    // Shows the tag of the lot under the mouse (0: none) over the lot's centre, at (x, y) on screen.
    void showTag(std::uint32_t lot, int x, int y);
    void setSeasonsInstalled(bool installed) { seasonsInstalled_ = installed; }

    int root() const { return panel_; }
    // The lots a household lives on: those that can be played.
    const std::vector<std::uint32_t>& occupiedLots() const { return occupied_; }
    const ts2::sim::HouseholdLimits& householdLimits() const { return householdLimits_; }
    bool anyApartmentEmpty() const;
    // A placed lot's card, nullptr for a lot the neighborhood has none of.
    const LotCard* card(std::uint32_t lot) const {
        const auto it = cards_.find(lot);
        return it == cards_.end() ? nullptr : &it->second;
    }
    // An open card shows the new name at once.
    void setLotName(std::uint32_t lot, const std::string& name);
    // Gives a lot's card its household's family picture, drawn after the card was read.
    void setCardPicture(std::uint32_t lot, ts2::tga::Pixels picture) {
        if (const auto it = cards_.find(lot); it != cards_.end()) {
            it->second.picture = std::move(picture);
        }
    }
    // True once after the cards learn of new Sims, some of whom may have no portrait.
    bool takeNewCardSims() { return std::exchange(newCardSims_, false); }
    // The Sims the cards have no portrait of, by GUID, with their character files.
    std::map<std::uint32_t, PortraitSim> simsWithoutPortraits() const;
    // Gives a Sim on the cards the portrait drawn for it (256 pixels square, straight
    // alpha), as its thumbnail. An open card shows it at once.
    void setSimPortrait(std::uint32_t guid, const ts2::tga::Pixels& portrait);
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
    // Shows or hides the windows of `window`, loaded from script `instance`, by the scripts'
    // neighborhood type conditions for the open neighborhood's type.
    void applyScriptTypes(int window, std::uint32_t instance);
    // Sets up a strip in `holder` for its items and shows its first page collapsed.
    void openStrip(Strip& strip, int holder, std::vector<BinItem> items, bool lots);
    // Puts new items in a strip already open, on its first page and one row, keeping the row shapes
    // openStrip read from the script before any layout resized the rows.
    void refillStrip(Strip& strip, std::vector<BinItem> items);
    // Fits the items' pictures to the bin's tile shape (see openStrip).
    void tilePictures(std::vector<BinItem>& items);
    // The lot bin's views (Lots & Houses, Empty Lots, Beach Lots, Specialty Lots) and the Lots & Houses
    // filter (all, occupied, unoccupied), as the bin's tabs and filter buttons pick them.
    enum class LotView { Lots, EmptyLots, BeachLots, Specialty };
    enum class LotFilter { All, Occupied, Unoccupied };
    void showLotView(LotView view);
    void filterLots(LotFilter filter);
    struct LotsOffered {
        bool occupied = false, unoccupied = false, any = false;
    };
    LotsOffered lotsOffered() const;
    // Without any catalog lot the bin moves to the empty lots.
    void offerLotViews();
    // Handles the lot bin's tabs and filter buttons. Returns whether it was one of them.
    bool lotBinClicked(int window);
    // Presses the empty lot size button `chosen` (0 for none) and lets go of the others.
    void checkLotSize(std::uint32_t chosen);
    // Makes item `item` of `strip` the chosen lot (none when `strip` is null) and checks the tile
    // showing it, letting go of every other tile, as the game marks the lot being placed.
    void chooseTile(const Strip* strip, std::size_t item);
    void markChosenTiles(const Strip& strip);
    // Shows the strip's page in its row or rows, sized to the screen.
    void layoutStrip(Strip& strip);
    // Handles Previous, Next, Expand and Collapse on a strip. Returns whether it was one of them.
    bool stripClicked(Strip& strip, int window);
    // Turns the strip to the page its scroll bar shows.
    void followBar(Strip& strip);
    // The description popup a lot or family tile's click opens.
    bool popupClicked(int window);
    // Makes the family bin's popup or the lot bin's the one shown, hiding the other.
    void usePopup(bool family);
    void fillPopup(const BinItem& item);
    void fillFamilyPopup(const BinItem& item);
    void placePopup(const Strip& strip);
    void showPopup(bool show);
    void tickPopup(std::uint64_t ms);
    // Puts a glow picture in its window at (x, y) on screen, or hides the window for an empty one.
    void showGlow(int window, ts2::tga::Pixels picture, int x, int y);
    // Returns the shown layout's id.
    std::uint32_t fillCard(const LotCard& card);
    std::uint32_t showHousehold(const LotCard& card);
    // Not for an apartment building.
    std::uint32_t showEmptyLot(const LotCard& card);
    void showOwner(const LotCard& card);
    void showBusiness(const LotCard& card);
    // Without a value the whole line is empty.
    void setLotLine(std::uint32_t layout, std::uint32_t line, const std::optional<std::string>& value);
    // The card's place on the screen goes by its size.
    void sizeCard(std::uint32_t layout);
    // The id the layout with a bio has for the same button.
    std::uint32_t cardButton(int window) const;
    void watchCardText(DescriptionBox& box, bool hint);
    void keepTypedTexts();
    void followFamilyPopupText();
    void giveAspiration(std::uint32_t guid, std::int16_t aspiration);
    void surroundCard(std::uint32_t layout);
    void refillCard();
    void showInfo(const LotCard& card);
    // Also saves the choice.
    void setHouseInfo(bool info);
    // Null without a household.
    std::pair<const LotCard::Friends*, std::uint32_t> cardFriends() const;
    void setFriendsShown(bool shown);
    // The friends button can't be pressed for a household without friends or relatives.
    void enableFriendsButton();
    // The script has two in each layout, a college's and any other neighborhood's.
    std::vector<int> friendsButtons() const;
    void readCardSims();
    // Fills the Apartment Info layout for an apartment lot's card.
    void showApartments(const LotCard& card);
    // Shows the thumbnails of the Sims of the household in apartment row `n`.
    void showApartmentSims(int n, const LotCard::Tenant& household);
    // Whether a lot's tag shows the lot's own name, lived in or not: ordinary community lots (type 1),
    // dorms, Greek houses, hotels, and houses a Sim owns in a vacation neighborhood.
    bool tagShowsLotName(const LotCard& card) const;
    // Fills the Unoccupied Lot layout for a lot for sale's card.
    void showForSale(const LotCard& card);
    // The card of an apartment lot no household lives in.
    void showSpaceAvailable(const LotCard& card);
    // Shows apartment row `row` (1 to 4) chosen and the others not.
    void chooseApartment(int row);
    static Resident residentOf(std::uint32_t building, const LotCard::Tenant& tenant);
    bool canJoin(const LotCard::Tenant& tenant) const;
    // Hides every apartment row's Sim thumbnails, as the game does when the card is loaded or
    // closed. Filling the card sets them only on rows with a household, so an unoccupied row, or
    // a row whose household is missing, keeps what it had.
    void clearApartmentSims();

    ts2::ui::Screen& screen_;
    ts2::content::UiData& data_;
    int width_, height_;
    int panel_ = -1, families_ = -1, lots_ = -1, card_ = -1, options_ = -1;
    int cityName_ = -1;
    DecorationBin decorations_;
    // The soft glow behind the card: its box round the panel picture, drawn with the card, and its
    // reach to the lot, drawn over the box whenever the lot's point moves.
    int glow_ = -1, glowTail_ = -1;
    int movingPicture_ = -1;               // the chosen household's picture at the mouse
    std::uint32_t movingPictureFamily_ = 0;  // whose picture it holds
    int glowPanel_ = -1;  // the panel picture it surrounds
    std::array<float, 4> glowPanelRect_{};  // the panel on screen
    ts2::tga::Pixels glowBoxPicture_;  // the box's picture, which the reach is drawn over
    std::array<int, 2> glowBoxAt_{};  // where that picture is on screen
    std::array<int, 2> glowPoint_{};  // the lot's point the reach was drawn for
    OptionsMenu optionsMenu_{screen_};
    GameOptionsPanel gameOptions_{screen_, optionsMenu_};
    GraphicsOptionsPanel graphicsOptions_{screen_, optionsMenu_};
    AudioOptionsPanel audioOptions_{screen_, optionsMenu_};
    CameraOptionsPanel cameraOptions_{screen_, optionsMenu_};
    GameTipsPanel gameTips_{screen_, optionsMenu_};
    CreditsPanel credits_{screen_, optionsMenu_};
    using HiddenWindows = std::vector<std::pair<int, bool>>;  // windows hidden for a while, and whether each was shown
    void hideWindows(HiddenWindows& hidden, std::initializer_list<int> windows);
    void showHidden(HiddenWindows& hidden);
    HiddenWindows hidden_, hiddenForCamera_;  // by hideAll, and by hideForFreeCamera
    std::set<int> scriptShown_;                  // the top bar's windows its script shows
    int tag_ = -1;
    std::vector<std::array<int, 2>> tagLines_;  // each line's text in the name font and in the price font
    std::vector<int> tagIcons_;
    bool seasonsInstalled_ = true;
    std::uint32_t tagLot_ = 0;
    int puck_ = -1;
    std::int32_t hoodType_ = 1;  // the open neighborhood's type (Neighborhood ID)
    Strip familyStrip_, lotStrip_, specialtyStrip_;
    const Strip* chosenStrip_ = nullptr;
    std::size_t chosenItem_ = 0;
    // The lot description popup: its window and pointer, the strip and item it is for, the tile a
    // click is waiting on, and its fade.
    int popup_ = -1, popupPointer_ = -1;
    // The two popups this one is: the lot bin's and the family bin's, each with its pointer.
    std::array<int, 2> lotPopup_{-1, -1}, familyPopup_{-1, -1};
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
    Bin binBeforeCard_ = Bin::None;  // the bin a lot card closed as it opened, open again when it closes
    Bin binBeforeStory_ = Bin::None;  // and the bin and options menu the story album closed
    bool optionsBeforeStory_ = false;
    Tool tool_ = Tool::None;
    std::optional<PlaceChoice> placeChoice_;
    std::optional<DecorationBin::Choice> decorationChoice_;
    std::vector<std::uint32_t> occupied_;
    std::map<std::uint32_t, LotCard> cards_;
    ts2::sim::HouseholdLimits householdLimits_;
    std::optional<ts2::sim::HouseholdCount> joining_;
    bool pickingTenant_ = false;
    std::uint32_t cardLot_ = 0;
    DescriptionBox bio_;
    DescriptionBox popupBio_, popupDescription_;  // the lot description popup's household bio and community description
    DescriptionBox familyPopupBio_;               // the family bin popup's bio
    std::uint32_t popupHousehold_ = 0;
    std::string popupTextSeen_;
    DescriptionBox* popupBox_ = nullptr;  // the one of them the popup shows, if any
    std::array<DescriptionBox, 4> lotTexts_;  // by sim::EmptyLotCard
    std::string lotTextHint_;
    std::map<std::uint32_t, std::string> lotLines_;
    DescriptionBox* shownBio_ = nullptr;
    bool cardHint_ = false;
    std::string cardTextSeen_;
    TypedTexts typed_;
    HouseholdInfoPage infoPage_;
    bool houseInfo_ = false;      // the saved lotInfoAdvancedMode
    bool friendsShown_ = false;
    bool apartmentInfo_ = false;
    std::filesystem::path user_, install_;
    std::shared_future<CharacterFiles> characters_;
    std::future<std::vector<CardSim>> simsReading_;
    std::uint32_t simsReadingLot_ = 0;  // whose Sims it reads, 0 when they are no longer wanted
    bool newCardSims_ = false;
    int apartmentRow_ = 0;  // the apartment card's chosen row, 0 for none
    std::optional<std::uint64_t> apartmentRowClicked_;  // when a household's row was last clicked, in ns
};

} // namespace app
