#pragma once

#include "game_options_panel.hpp"
#include "graphics_options_panel.hpp"
#include "audio_options_panel.hpp"
#include "camera_options_panel.hpp"
#include "game_tips_panel.hpp"
#include "credits_panel.hpp"
#include "date_meter.hpp"
#include "build_panel.hpp"
#include "business_panel.hpp"
#include "business_perks_dialog.hpp"
#include "buy_panel.hpp"
#include "collection_windows.hpp"
#include "dialog_box.hpp"
#include "design_dialog.hpp"
#include "live_panel.hpp"
#include "major_dialog.hpp"
#include "season_indicator.hpp"
#include "pet_panel.hpp"
#include "lot_life.hpp"
#include "notification_stack.hpp"
#include "pause_frame.hpp"
#include "popup_fade.hpp"

#include "queue_panel.hpp"
#include "skewer.hpp"
#include "content/covering_catalog.hpp"
#include "content/object_thumbnails.hpp"
#include "content/target_pictures.hpp"
#include "scene/buy_collections.hpp"
#include "sim/clock.hpp"
#include "ui/screen.hpp"

#include <array>
#include <chrono>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <future>
#include <optional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace app {

// Whether two lists hold the same wants, and whether a want's picture is still loading.
bool sameWants(const std::vector<ts2::swaf::Want>& a, const std::vector<ts2::swaf::Want>& b);
bool wantPicturesLoading(const std::vector<WantsPanel::Want>& wants);

// The live panel's portrait windows as its script describes them (see portraitWindows).
struct PortraitWindows {
    ts2::tga::Pixels shape, shadowShape;
    int shadowX = 5, shadowY = 5;
};

// The game's live-mode panels over a lot, placed as the game places them: the puck bottom left with the
// household's thumbnails above it, the live panel beside it (selected Sim, clock, speed buttons) and the
// options menu the puck's Options button opens in its place. The puck's wall button opens a menu of the
// four wall modes, which closes on a pick or when the mouse leaves the area around it.
class LotUi {
public:
    static constexpr std::uint32_t kSwatchSide = 44;  // a colour swatch picture

    LotUi(ts2::ui::Screen& screen, int width, int height);

    // Loads the panels, hidden, a part per call. open() loads what is left. Loading them all takes a
    // while, so it is spread over the frames a lot loads in rather than done in the frame it shows.
    void load();
    // Where Game Options reads its settings and saves its choices.
    // `products` are the install's, kept so that Build mode's catalog needn't look for them again.
    void setFolders(ts2::content::UiData& data, const std::filesystem::path& install, std::vector<ts2::content::Product> products,
                    const std::filesystem::path& userFolder) {
        gameOptions_.readSettings(install, userFolder);
        graphicsOptions_.readSettings(data, install, userFolder);
        audioOptions_.readSettings(install, userFolder);
        cameraOptions_.readSettings(install, userFolder);
        gameTips_.readTips(install);
        credits_.readCredits(install);
        install_ = install;
        products_ = std::move(products);
        coveringPictures_.reset();
        coveringsAhead_ = {};
        fencesAhead_ = {};
        coveringImages_.clear();
        groundPaintImages_.clear();
        fenceImages_.clear();
        coveringThumbnailsFile_ = userFolder / "Thumbnails" / "BuildModeThumbnails.package";
        collectionsFolder_ = userFolder / "Collections";
    }
    // The base texture of a floor (`wall` false) or wall covering's material by its catalog GUID, for
    // the catalog pictures that aren't cached.
    void setCoveringTextures(std::function<std::optional<ts2::tga::Pixels>(std::uint32_t guid, bool wall)> textures) {
        coveringTextures_ = std::move(textures);
    }
    // The same for a terrain paint's texture by its name.
    void setGroundTextures(std::function<std::optional<ts2::tga::Pixels>(const std::string& texture)> textures) {
        groundTextures_ = std::move(textures);
    }
    GraphicsOptionsPanel& graphicsOptions() { return graphicsOptions_; }
    AudioOptionsPanel& audioOptions() { return audioOptions_; }
    CameraOptionsPanel& cameraOptions() { return cameraOptions_; }
    const CameraOptionsPanel& cameraOptions() const { return cameraOptions_; }
    const GameTipsPanel& gameTips() const { return gameTips_; }
    CreditsPanel& credits() { return credits_; }
    std::string takePanelSound() { return panel_.takeSound(); }
    std::vector<std::string> takeDateSounds() { return dateMeter_.takeSounds(); }
    NotificationStack::Sounds takeNotificationSounds() { return notifications_.takeSounds(); }
    // The live panel's right edge and the top of the part that opens above it. None without the panel.
    std::optional<std::array<int, 2>> livePanelCorner() const;
    // The screen has a new size: what sits at its bottom and right edges moves with them.
    void setSize(int width, int height);
    // The name of the neighborhood the lot is in, for the Advanced Neighborhood Options panel the
    // options menu shows in the top left corner. Its Return button names the main neighborhood, `mainName`.
    void setNeighborhood(const std::string& name, const std::string& mainName);
    void setChoosersWithoutPlus(const std::set<std::uint32_t>& choosers);
    const GameOptionsPanel& gameOptions() const { return gameOptions_; }
    GameOptionsPanel& gameOptions() { return gameOptions_; }
    bool takeMementos() { return panel_.takeMementos(); }
    std::optional<bool> takeFreeWill() { return gameOptions_.takeFreeWill(); }
    void setFreeWill(bool on) { gameOptions_.setFreeWill(on); }
    // A balloon's picture of an object, using its image `index`. None when the object has no picture.
    std::optional<ts2::tga::Pixels> balloonObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t index);
    // A balloon's picture of a memory, its object's own picture. None when the GUID isn't a memory's.
    std::optional<ts2::tga::Pixels> balloonMemoryPicture(LotLife& life, std::uint32_t guid);
    // What a want or fear shows in a balloon: a picture's name and either the picture or the Sim whose portrait it
    // is, and its badge. No name when the want shows nothing.
    struct BalloonWant {
        std::string name;
        std::int16_t neighbor = 0;
        ts2::tga::Pixels picture, badge;
    };
    BalloonWant balloonWant(LotLife& life, const ts2::swaf::Want& want);
    // A balloon's portrait of a Sim, cut to the balloon's shape. None until its character file is read, and none at all
    // for a Sim without a portrait.
    std::optional<ts2::tga::Pixels> balloonPortrait(LotLife& life, std::int16_t neighbor);
    // A catalog picture to draw because none is cached: an object type's (`guid`, its model at list
    // 0x85 entry `named` when that isn't 0), or else a colour choice's (`model` with `material` on
    // `subset`), filed under object group `group` and `key`.
    struct PictureToDraw {
        std::uint32_t guid = 0, named = 0;
        std::string model, subset, material;
        std::uint32_t group = 0, key = 0;
        // A description picture in more than one colour: the further colours (material, subset). It
        // isn't cached.
        std::vector<std::pair<std::string, std::string>> also;
        bool preview = false;
        // An awning's id in awnings.txt, with its end piece as `model`.
        std::optional<std::int32_t> awning;
        // A dormer's id in roofs.txt, with its shape as `model`.
        std::optional<std::uint32_t> dormer;
        // A foundation, deck or stage kind's catalog key.
        std::optional<std::int32_t> platform;
    };
    // The next such picture asked for, objects first.
    std::optional<PictureToDraw> pictureToDraw();
    // The picture drawn for `asked`, none when it couldn't be drawn. It goes into the user folder's
    // cache, as the game's drawn pictures do.
    void setDrawnPicture(const PictureToDraw& asked, std::optional<ts2::tga::Pixels> picture);
    // The user folder's cache of object pictures the game drew (Thumbnails/ObjectThumbnails.package).
    void setObjectThumbnails(std::filesystem::path file) {
        objectThumbnailsFile_ = std::move(file);
        objectThumbnails_.reset();
        objectPictures_.clear();
        refreshWantPictures();
        careerIcons_.clear();
        rewardObjects_.reset();
    }
    void open();
    void close();
    // Whether testingCheatsEnabled is on. The version text only looks at it while the panels load.
    void setTestingCheats(bool on) { testingCheats_ = on; }
    static constexpr std::uint32_t kBalloonPictureSide = 128;
    // Hides every panel but the pause frame while the free camera is on, and brings them back as
    // they were.
    void hideForFreeCamera(bool hide);
    void hideForScripts(bool hide);
    // F10. The next lot starts with the panels shown.
    void togglePanels();
    bool panelsHidden() const { return hidden_; }

    // What a released button asks for.
    enum class Action { None, Neighborhood, ReturnToNeighborhood, Quit, Save, Pause, Resume, Normal, High, Ultra, LeftLiveMode, BackToLiveMode, GameOptionChanged, GraphicsOptionChanged, AudioOptionChanged, CameraOptionChanged, RewardsOpened, RewardsClosed, NewDateWants, FulfilWant, FulfilDateWant, SelectSim, TrackSim, CentreOnNeighbor, CentreOnObject, CloseNotification, SellHeld, HandTool, DesignTool, EyedropperTool, SledgehammerTool, DayNight, TopDownView, CeilingView, Undo, Redo, FloorUp, FloorDown, WallMode, ToggleCeiling, Snapshot, StoryEditor, MainMenu, CollegeChooser, DowntownChooser, ShoppingChooser, VacationChooser };
    Action clicked(int window);
    // The window `id` in the top window `top`, by the ids scripts name them with, or -1.
    int scriptWindow(std::uint32_t top, std::uint32_t id) const;
    // The puck's camera button held down under the mouse.
    enum class CameraButton { None, RotateLeft, RotateRight, ZoomIn, ZoomOut };
    CameraButton heldCameraButton() const;
    bool changesView(int window) const;
    // A right click on one of the panels' buttons: on a want or fear it puts a hold on it or takes it
    // off, on a Sim's thumbnail it asks to track the Sim. With `ctrl` held on a catalog item, its
    // picture is drawn again.
    Action rightClicked(int window, LotLife& life, bool ctrl);
    // Whether the live panel's portrait is at a point. Its Sim is then the one clicked (clickedSim).
    bool portraitAt(int x, int y);
    // Marks the Sim the camera tracks (0: none) with a star on its thumbnail, and on the live
    // panel's portrait while it is the selected Sim.
    void showTracked(std::int16_t sim);
    bool trackedCardLeft() const { return trackedCardLeft_; }
    // The Sim whose thumbnail was clicked (for SelectSim and TrackSim).
    std::int16_t clickedSim() const { return clickedSim_; }
    // Shows Buy or Build mode again from its start, with its wholesale look while the business panel buys
    // at wholesale.
    void reopenMode();
    void relistCatalogs();
    // The wall mode picked (for WallMode): 0 walls down, 1 cutaway, 2 walls up, 3 roofs.
    int pickedWallMode() const { return pickedWallMode_; }

    // Lights the queue icon under the mouse, and closes the wall menu once the mouse leaves its area.
    void mouseMoved(int x, int y);
    void actionChosen(std::uint32_t id, int x, int y);
    // A left button press or release: releasing it on the queue icon it was pressed on cancels
    // that interaction of the selected Sim.
    void mouseButton(int x, int y, bool down, LotLife& life);
    // A wheel turn at (x, y), down for a `delta` below 0. Returns whether a list of the panels took it.
    bool wheel(int x, int y, int delta);
    ts2::sim::WantText wantText(LotLife& life, const ts2::swaf::Want& want);
    DescriptionBox* textBox() { return petShown_ ? petPanel_.textBox() : panel_.textBox(); }
    // The roof angle's, with its panel (see BuildPanel::angleTyped).
    BuildPanel& buildPanel() { return buildPanel_; }
    BusinessPanel& businessPanel() { return businessPanel_; }
    // "Business Information" from a computer: the business panel's pages in a window of their own. False
    // when the UI script is missing.
    bool openBusinessWindow();
    bool businessWindowOpen() const { return businessWindow_ >= 0; }
    // Call it every frame.
    void updateBusinessWindow(LotLife& life, std::int32_t lot);
    // True when the click closes the window.
    bool businessWindowClicked(int window);
    void businessWindowMouseAt(int x, int y) { businessPages_.mouseAt(x, y); }
    void closeBusinessWindow();
    BusinessPerksDialog& businessPerks() { return businessPerks_; }
    const BusinessPerksDialog& businessPerks() const { return businessPerks_; }
    // Gives the business's owner the perks chosen in the open dialog when `accepted`, and closes it.
    void answerBusinessPerks(LotLife& life, bool accepted);
    // Puts wholesale buying and its look off in both modes' panels.
    void endWholesale();
    // Shows the wall mode in use on the puck's wall button.
    void showWallMode(int mode);
    // Greys the puck's storey buttons when the view can't go further that way.
    void showStoreyLimits(bool canGoUp, bool canGoDown);
    // Shows the puck's Toggle Ceiling button lit while the ceilings are on.
    void showCeilings(bool on);
    // Disables the puck's Buy and Build buttons and their keys while an object blocks Build/Buy.
    void allowBuildBuy(bool allowed);
    // Greys what Buy and Build mode's panels don't offer on the lot's type.
    void setLimits(const ts2::sim::BuildLimits& limits);
    void allowSaving(bool save, bool hoodOptions);

    // The puck's modes. Each but Live shows its own panel in the live panel's place.
    enum class Mode { Live, Buy, Build, Options };
    // F1, F2, F3 or F5: what the puck's Live, Buy, Build or Options button does when clicked.
    Action modeKey(Mode mode);
    Mode mode() const { return mode_; }
    bool liveMode() const { return mode_ == Mode::Live; }
    // Whether live mode's inventory and rewards panel is open, which gives the lot Buy mode's hand.
    // Selecting a pet closes the panel.
    bool inventoryHand() const { return liveMode() && !petShown_ && panel_.sub() == LivePanel::Sub::Rewards; }
    bool handMode() const { return buyOrBuild() || (inventoryHand() && buildBuyAllowed_); }
    bool handOff() const { return inventoryHand() && (!buildBuyAllowed_ || panel_.cartTab()); }
    // A thumbnail of the inventory panel that was clicked, taken once.
    std::optional<RewardsPanel::Picked> takeRewardPicked() { return panel_.takeRewardPicked(); }
    bool rewardsInventoryTab() const { return panel_.rewardsInventoryTab(); }
    bool cartTab() const { return inventoryHand() && panel_.cartTab(); }
    bool takeRewardsTabChanged() { return panel_.rewards().takeTabChanged(); }
    std::optional<std::size_t> takeCartRemoved() { return panel_.rewards().takeCartRemoved(); }
    void selectNoReward() { panel_.rewards().selectNone(); }
    void showCartItem(LotLife& life, const RewardsPanel::Picked& picked);
    void setInventoryHolding(bool holding) { panel_.setInventoryHolding(holding); }
    void inventoryItemPutDown() { panel_.inventoryItemPutDown(); }
    void inventoryItemSold() { panel_.inventoryItemSold(); }
    bool takeInventoryHandClicked() { return panel_.takeInventoryHandClicked(); }
    bool takeInventoryDeleteClicked() { return panel_.takeInventoryDeleteClicked(); }
    bool takeLifetimeTreeClicked() { return panel_.takeLifetimeTreeClicked(); }
    // Either Relationships panel's Family Tree button, the Sim's or the pet's.
    bool takeFamilyTreeClicked() { return panel_.takeFamilyTreeClicked() | petPanel_.takeFamilyTreeClicked(); }
    // A neighbor's portrait for the family tree, whole: a household Sim's as drawn, anyone else's from
    // its character file once read. Null until it is ready.
    const ts2::tga::Pixels* familyTreePicture(LotLife& life, std::int16_t neighbor) {
        familyTreePictures_.collect();
        return targetPicture(familyTreePictures_, life, neighbor);
    }
    void clearFamilyTreePictures() { familyTreePictures_.clear(); }
    std::optional<bool> takeInventoryHistoryClicked() { return panel_.takeInventoryHistoryClicked(); }
    void setInventoryHistory(bool undo, bool redo) { panel_.setInventoryHistory(undo, redo); }
    // The inventory panel's offer to take `object`, the hand's: its catalog name and picture.
    void offerToInventory(LotLife& life, std::uint32_t guid);
    // An object's name (line 0) or description (line 1) as shown for it (see LotLife::shownObjectText).
    std::string objectText(LotLife& life, std::uint32_t object, std::uint16_t line) const;
    void showReward(LotLife& life, const RewardsPanel::Picked& picked);
    bool takeRewardColourPicked() { return panel_.rewards().takeRewardColourPicked(); }
    std::vector<ts2::content::RecolourChoice> rewardColours();
    void showInventoryItem(LotLife& life, std::uint32_t object, const RewardsPanel::Picked& picked);
    void withdrawInventoryOffer() {
        panel_.rewards().hideAdd();
        offered_ = 0;
    }
    bool inventoryOffered() { return panel_.rewards().adding(); }
    bool takeInventoryOfferClicked() { return panel_.rewards().takeAddClicked(); }
    // Buy and Build mode share the hand, the tools, the views and the undo history.
    bool takeFirstSubsortOpened() { return buyPanel_.takeFirstSubsortOpened(); }
    bool buyOrBuild() const { return mode_ == Mode::Buy || mode_ == Mode::Build; }
    // `way` is 1 for the next page, -1 for the previous one.
    void turnCatalogPage(int way) {
        if (buyOrBuild()) {
            (mode_ == Mode::Buy ? buyPanel_.grid() : buildPanel_.grid()).pageKey(way);
        }
    }
    void setMode(Mode mode);
    // Whether a family with anyone in it lives on the lot. Without one the puck's album is greyed.
    void setFamily(bool family);
    // The object Buy or Build mode's hand holds (0 for none). While it holds one, the held object's
    // panel takes the mode panel's place.
    void setHeld(std::uint32_t object) {
        offerStale_ = offerStale_ || object != heldObject_;  // the offer names the held object
        heldObject_ = object;
    }
    // Whether the hand holds a catalog item not bought yet. Its catalog cell stays chosen until it stops.
    void setBuying(bool buying) {
        if (buying_ && !buying) {
            buyPanel_.grid().closeDescription();
        }
        buying_ = buying;
    }
    enum class Tool { Hand, Design, Eyedropper, Sledgehammer, Wall, Floor, WallPaint, Stairs, Railing, Platform, GardenPlot, Awning, Roof, RoofPattern, AutoRoof, RoofAngle, Level, Sculpt, GroundPaint, ForSale };
    // The tool in use, whose button shows pressed.
    void setTool(Tool tool) { tool_ = tool; }
    // Build mode's wall tool category, or Miscellaneous on Fences: whether it is open, and whether the
    // wall tool was just picked there (once a call).
    bool wallCategoryOpen() const { return mode_ == Mode::Build && (buildPanel_.wallCategoryOpen() || buildPanel_.fencesOpen() || greenhouseWall() != nullptr); }
    bool takeWallPicked() { return buildPanel_.takeWallPicked(); }
    // Build mode's Flooring category: whether it is open, the floor clicked in its catalog (once a
    // call), which picks the floor tool, and that floor's pattern name and catalog price. A floor
    // picked from one of Buy mode's collections counts as the category open too, until something else
    // is picked there.
    bool floorCategoryOpen() const { return mode_ == Mode::Build ? buildPanel_.floorCategoryOpen() : mode_ == Mode::Buy && collectionCovering_ == false; }
    bool takeFloorPicked() { return std::exchange(floorPicked_, false); }
    struct FloorChoice {
        std::string pattern;
        int price = 0;
    };
    std::optional<FloorChoice> floorChoice() const;
    // The same for Build mode's Wall Coverings category and the wall paint tool.
    bool wallCoveringCategoryOpen() const {
        return mode_ == Mode::Build ? buildPanel_.wallCoveringCategoryOpen() : mode_ == Mode::Buy && collectionCovering_ == true;
    }
    bool takeWallCoveringPicked() { return std::exchange(wallCoveringPicked_, false); }
    std::optional<FloorChoice> wallCoveringChoice() const;
    // The Stairs category's staircase list: the staircase clicked (once a call) and the id of the
    // one chosen, none when none is.
    bool takeStaircasePicked() { return std::exchange(staircasePicked_, false); }
    bool staircaseListOpen() const { return mode_ == Mode::Build && buildPanel_.staircaseListOpen(); }
    bool takeRailingsPicked() { return buildPanel_.takeRailingsPicked(); }
    bool stairsCategoryOpen() const { return mode_ == Mode::Build && buildPanel_.stairsCategoryOpen(); }
    // A staircase's price for each step, from its catalog text.
    std::optional<std::int32_t> staircasePrice(std::int32_t id) const;
    std::optional<std::int32_t> staircaseChoice() const {
        return staircaseChosen_ >= 0 ? std::optional<std::int32_t>(staircaseChosen_) : std::nullopt;
    }
    // Build mode's Foundations & Decks category: whether it is open, the kind picked in it (once a
    // call), which picks the platform tool, and the kind chosen with its catalog price. Null when the
    // category lists nothing. The kinds of pool to dig are the same in Pools, where picking an object
    // puts the tool away.
    bool platformCategoryOpen() const {
        return mode_ == Mode::Build && (buildPanel_.listing() == BuildPanel::Listing::Platforms || (poolsOpen() && poolChosen_ != 0));
    }
    bool takePlatformPicked() { return std::exchange(platformPicked_, false); }
    struct PlatformChoice {
        ts2::content::BuildScripts::PlatformEntry kind;
        std::int32_t price = 0;
    };
    std::optional<PlatformChoice> platformChoice() const;
    // The same for Awnings in Miscellaneous and the awning tool: the awnings.txt id of the kind chosen and
    // its price per tile.
    bool awningsOpen() const { return mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Awnings; }
    bool takeAwningPicked() { return std::exchange(awningPicked_, false); }
    struct AwningChoice {
        std::int32_t id = 0, price = 0;
    };
    std::optional<AwningChoice> awningChoice() const;
    // The price per tile of an awnings.txt id, 0 for -1 or one without a price.
    std::int32_t awningPrice(std::int32_t id) const;
    // The same for Roof Types in the Roofs category and the Roof tool: the roofs.txt id of the kind
    // chosen, its price per tile, its own slope, if any, and the floor of its flat top.
    bool roofTypesOpen() const { return mode_ == Mode::Build && (buildPanel_.listing() == BuildPanel::Listing::Roofs || greenhouseRoof()); }
    // Whether the garden center is open, or about to be for an eyedropped plot.
    bool gardenOpen() const { return mode_ == Mode::Build && (buildPanel_.gardenCategoryOpen() || eyedropShown_ != 0); }
    bool takeRoofPicked() { return std::exchange(roofPicked_, false); }
    // The tool of the Roofs category's other buttons, while one of them is open, and whether one was
    // opened since the last call.
    std::optional<Tool> roofOptionOpen() const;
    bool takeRoofOptionOpened() { return buildPanel_.takeRoofOptionOpened(); }
    // The roof pattern clicked in its catalog, once.
    std::optional<std::uint32_t> takeRoofPattern() { return std::exchange(roofPatternPicked_, std::nullopt); }
    // The Auto Roof button clicked, once.
    std::optional<BuildPanel::AutoRoofPick> takeAutoRoof() { return buildPanel_.takeAutoRoof(); }
    // Terrain's Flatten Lot button clicked, once.
    bool takeFlattenLot() { return buildPanel_.takeFlattenLot(); }
    // The angle the roof angle slider shows, in degrees.
    int roofAngle() const { return buildPanel_.roofAngle(); }
    struct RoofChoice {
        std::uint32_t style = 0;
        std::int32_t price = 0;
        std::optional<float> slope;
        std::string floorPattern;
        std::string previewModel;  // a dormer's shape
    };
    std::optional<RoofChoice> roofChoice() const;
    // The price per tile of a roofs.txt id, 0 for one not listed.
    std::int32_t roofPrice(std::uint32_t style) const;
    // Build mode's Elevation and Water catalogs: whether one is open, and a tool picked in it (once a
    // call), which picks the level terrain tool or the sculpt brush tool.
    bool elevationOpen() const {
        return mode_ == Mode::Build && (buildPanel_.listing() == BuildPanel::Listing::Elevation || buildPanel_.listing() == BuildPanel::Listing::Water);
    }
    bool takeElevationPicked() { return std::exchange(elevationPicked_, false); }
    // The tool chosen in Elevation or Water: a sculpt brush, or none for the level terrain tool, with its catalog
    // price. The level tool's price is paid per terrain step a corner moves, a brush's per world unit.
    struct ElevationChoice {
        std::optional<ts2::content::BuildScripts::SculptBrush> brush;
        std::int32_t price = 0;
    };
    std::optional<ElevationChoice> elevationChoice() const;
    // The first sculpt brush with `operation`, listed or not, as the Shift swap of raise and lower takes it.
    std::optional<ElevationChoice> sculptBrush(ts2::content::BuildScripts::SculptBrush::Operation operation) const;
    std::int32_t levelPrice() const;
    // The terrain paints in Terrain's Grass catalog: whether it is open, a paint picked in it (once a
    // call), which picks the paint tool, and the one chosen. Null when there are none.
    bool groundPaintsOpen() const { return mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::GroundPaints; }
    bool takeGroundPaintPicked() { return std::exchange(groundPaintPicked_, false); }
    const ts2::content::CatalogGroundPaint* groundPaintChoice() const {
        return groundPaintChosen_ < groundPaints_.size() ? &groundPaints_[groundPaintChosen_] : nullptr;
    }
    // Terrain's brush size buttons: the size clicked (0 to 2, once a call), and the size shown pressed.
    std::optional<int> takeBrushSize() { return buildPanel_.takeBrushSize(); }
    void setBrushSize(int size) { buildPanel_.setBrushSize(size); }
    const std::vector<ts2::content::Product>& products() const { return products_; }
    std::optional<int> wallCoveringPrice(const std::string& pattern) const;
    // A floor pattern's catalog price, by the name the lot's pattern map holds it under (the covering's
    // GUID in hex, or its file name without "floor_"). None for a pattern the catalog doesn't have.
    std::optional<int> floorPrice(const std::string& pattern) const;
    // The catalog's floor or wall covering by the name the lot's pattern map holds it under (the
    // covering's GUID in hex, with or without leading zeros, or its file name with or without "floor_"
    // or "wall_"), or null.
    const ts2::content::Covering* covering(const std::string& pattern, ts2::content::CoveringKind kind) const;
    // The eyedropper's pick of a covering: Build mode opens on it in the Flooring or Wall Coverings
    // catalog, and it goes to the floor or wall paint tool.
    void eyedropCovering(const ts2::content::Covering& covering);
    // The eyedropper's pick of an object: Build mode for a Build catalog item, else Buy mode, opens
    // on the item's category and page once its catalog is read.
    void eyedropItem(std::uint32_t guid, bool build);
    // The eyedropper's pick of a staircase piece: Build mode opens on the staircase `id` (listed
    // under its top step `topStep`) and the stairs tool takes it.
    void eyedropStaircase(std::int32_t id, std::uint32_t topStep);
    // The eyedropper's pick of a fence or fence arch by its GUID or id: Build mode opens on it in
    // Fences once the fences are read, and the wall tool takes it.
    void eyedropFence(std::uint32_t guid);
    // The same for an awning by its awnings.txt id, with its name for the tip. A kind the catalog
    // doesn't list has no name here and can't be picked.
    void eyedropAwning(std::int32_t id);
    std::string awningName(std::int32_t id) const;
    // A fence's or fence arch's catalog name, empty for one not listed.
    std::string fenceName(std::uint32_t guid) const;
    // A wall tool entry of the catalog (Wall Tool, Room Tool and so on): its wall style, its clone
    // (the tool's sub-mode) and what each wall segment costs.
    struct WallToolChoice {
        std::uint32_t style = 0;
        int clone = 0;
        std::int32_t price = 0;
    };
    // The wall tool entry chosen in the catalog, the first one until another is clicked. With 1/2
    // Walls or Fences shown, the half wall or fence chosen there: its GUID as the style, drawn as walls
    // are. Empty before the catalog is read.
    std::optional<WallToolChoice> wallToolChoice() const;
    // What a wall section of `style` (a wall style or a fence or half wall's GUID) costs in the
    // catalog, 0 for a style it doesn't list.
    std::int32_t wallStylePrice(std::uint32_t style) const;
    // A foundation, deck, pool or stage product's catalog price per tile, 0 when it has none.
    std::int32_t platformPrice(std::int32_t product) const;
    // Whether a wall tool entry was just clicked, once.
    bool takeWallToolClicked() { return std::exchange(wallToolClicked_, false); }
    // Whether the top-down or the 45 degree view is on, for their buttons.
    void setViews(bool topDown, bool ceiling) {
        topDownView_ = topDown;
        ceilingView_ = ceiling;
    }
    // Opens the Design tool's dialog for `object` at UI point (x, y), its cost line showing `cost`.
    // False when the object has no colour choices or the script is missing.
    bool openDesign(LotLife& life, std::uint32_t object, int x, int y, std::int32_t cost);
    // The object must wear its own colours.
    void refreshDesign(LotLife& life, const std::filesystem::path& picked, std::int32_t cost);
    std::vector<std::size_t> designOf(LotLife& life, std::uint32_t object, const std::filesystem::path& picked);
    DesignDialog& designDialog() { return designDialog_; }
    const DesignDialog& designDialog() const { return designDialog_; }
    // The windows that make, change, organize and choose Buy mode's collections, one of which may be
    // open. They take the mouse at (x, y) in UI pixels, released buttons and the keyboard.
    bool collectionWindowOpen() const;
    void collectionWindowEvent(const ts2::platform::Event& e, int x, int y);
    void collectionWindowClicked(int window, LotLife& life);
    // Whether one of them asks a yes or no question, and its answer.
    bool collectionQuestionOpen() const { return collectionWindows_.ask.isOpen(); }
    void answerCollectionQuestion(bool yes, LotLife& life);
    // A click on the Delete Custom Content button of Buy or Build mode's (`building`) catalog, once.
    struct CustomClick {
        bool building = false;
        std::uint32_t item = 0;
    };
    std::optional<CustomClick> takeCustomClick();
    // Asks whether to delete the item for good, or tells that it is in use on the lot.
    void askDeleteCustom(LotLife& life, const CustomClick& click);
    // The same for the colour picked in a strip of the Design tool's dialog.
    void askDeleteColour(std::size_t strip);
    // Not in the original game: takes the unsaved colour picked in a strip off it. The object keeps wearing it
    // until the dialog is accepted, and so may others.
    bool takeOffUnsaved(LotLife& life, std::size_t strip);
    // Picks the colours of the recolour picked in `strip` in every strip that has one of them, and gives its file.
    std::filesystem::path pickWholeRecolour(LotLife& life, std::size_t strip);
    void redrawColours(LotLife& life, const std::filesystem::path& file);
    const std::set<std::string>& unsavedTakenOff() const { return takenOff_; }
    void replaceUnsaved(LotLife& life, const std::filesystem::path& had, const std::filesystem::path& made);
    // Shows each strip's delete button for the colour picked in it, and notes whether an object on the
    // lot has that colour. Called before the object being recoloured shows it.
    void checkDesignColours(LotLife& life);
    bool customQuestionOpen() const { return customDelete_.ask.isOpen(); }
    // A click on the question, or the answer the keyboard gave. A yes deletes the file. True when the
    // Design tool's colours changed, so the object needs to show the one now picked.
    bool customQuestionClicked(int window, LotLife& life);
    bool answerCustomQuestion(bool yes, LotLife& life);
    // `names` stay the same when the list changes.
    struct DesignList {
        std::vector<SwatchStrip::Choices> strips;
        std::vector<std::vector<std::string>> names;
        std::vector<std::vector<std::filesystem::path>> files;
    };
    DesignList designList(LotLife& life);
    std::vector<std::string> designPicks() const;
    void pickDesign(LotLife& life, const std::vector<std::string>& names);
    // The object must have its own colours.
    void relistDesign(LotLife& life);
    // The colours picked in the Design tool's dialog that differ from the object's own, and the
    // object's own colours they replace.
    std::vector<ts2::content::RecolourChoice> designedColours(bool replaced = false) const;
    // The same for the window of a product just made, opened with `productColours` and showing `chosen`.
    std::vector<ts2::content::RecolourChoice> designedColours(const std::vector<std::size_t>& chosen, bool replaced = false) const;
    // The strips of colours for the product `object`, with square pictures, and again with the pictures drawn by now.
    std::vector<SwatchStrip::Choices> productColours(LotLife& life, std::uint32_t object, std::uint32_t side = kSwatchSide);
    std::vector<SwatchStrip::Choices> productPictures(LotLife& life, std::uint32_t side = kSwatchSide) {
        auto strips = designSwatches(life, side);
        for (auto& strip : strips) {
            strip.editable.clear();
        }
        return strips;
    }
    // True once after colour pictures were drawn.
    bool takeColoursDrawn() { return std::exchange(newColours_, false); }
    // The colours picked in the Buy catalog item's strips that differ from the item's default ones.
    std::vector<ts2::content::RecolourChoice> boughtColours();
    // Whether a colour of the Buy catalog item was just picked, once.
    bool takeColourPicked() { return boughtFrom_ != nullptr && boughtFrom_->takeColourPicked(); }
    // The Buy or Build catalog item just clicked, once, for the hand to pick up.
    std::optional<std::uint32_t> takeBought() { return std::exchange(bought_, std::nullopt); }
    bool takePickRefused() { return std::exchange(pickRefused_, false); }
    // Whether Buy mode's history has a change to undo and one to redo, for the panel's arrows.
    void setHistory(bool undo, bool redo) {
        canUndo_ = undo;
        canRedo_ = redo;
    }
    // Shows or hides the options menu (it replaces the live panel while open).
    void showOptions(bool show) { setMode(show ? Mode::Options : Mode::Live); }
    bool optionsShown() const { return mode_ == Mode::Options; }

    // Shows the simulation's clock, speed and funds.
    void show(const std::string& clock, ts2::sim::Speed speed, bool paused, std::int32_t funds);
    void blinkClock(bool frozen);
    // Puts up the household's thumbnails.
    void showHousehold(std::vector<Skewer::Member> members);
    // Puts a household Sim's newly drawn portrait on its thumbnail and the live panel.
    void setPortrait(std::int16_t sim, const ts2::tga::Pixels& portrait);
    // The eleven college majors by ID, for the window that picks one.
    std::array<MajorDialog::Major, MajorDialog::kMajors> majors(LotLife& life);
    // A household Sim's portrait as drawn, null before it is.
    const ts2::tga::Pixels* portrait(std::int16_t sim) const {
        const auto it = portraits_.find(sim);
        return it != portraits_.end() ? &it->second : nullptr;
    }
    // The neighbors outside the household whose pictures are wanted but whose characters hold none,
    // and whose Sims are on the lot to be drawn, as the game draws a portrait then.
    const std::vector<std::int16_t>& portraitsWanted() const { return portraitsWanted_; }
    // Wants a neighbor's portrait drawn again, as its look changed. The new one goes before its file's.
    void askPortrait(std::int16_t neighbor);
    // That neighbor's drawn portrait, or nullopt when it couldn't be drawn.
    void setDrawnPortrait(std::int16_t neighbor, std::optional<ts2::tga::Pixels> portrait);
    // A Sim's name as its tips show it: first and last name with a space between, either alone when
    // the other is empty, and a witch's title round it (Live text 0x336). Only English order is
    // done. The game puts the last name first in some languages.
    std::string fullName(LotLife& life, std::int16_t sim) const;
    // `name` with the witch's title `title` round it, or as it is for title 0.
    std::string titledName(std::int16_t title, const std::string& name) const;
    AspirationPopup::Content aspirationPopupContent(LotLife& life, std::int16_t sim);
    LtaPopup::Content ltaPopupContent(LotLife& life, std::int16_t sim);
    MajorPopup::Content majorPopupContent(LotLife& life, std::int16_t sim);
    MajorPopup::Content majorContent(LotLife& life, const ts2::sim::SimObject& major);
    InfluencePopup::Content influencePopupContent(LotLife& life, std::int16_t sim);
    // The Sims that are contacts of the selected Sim without being friends or best friends.
    int contactsNotFriends(LotLife& life, std::int16_t sim);
    JobPanel::Friends jobFriends(LotLife& life, std::int16_t sim);
    std::optional<AgeMeter::College> collegeTimer(LotLife& life, std::int16_t sim);
    bool showVacationDays(LotLife& life, std::int16_t sim);
    // Shows the lot's life: the clock, speed and funds, the selected Sim (its aspiration and needs)
    // and every household Sim's mood.
    void showLife(LotLife& life);

    // Shows the simulation's text notifications at the top right, and removes those whose time ran out.
    void showNotifications(LotLife& life, double realSeconds);
    // The neighbor whose notification picture was clicked (for CentreOnNeighbor).
    std::int16_t clickedNeighbor() const { return clickedNeighbor_; }
    WantsPanel::SlotRef clickedWant() const { return clickedWant_; }
    Action takeRewardsSwitched() { return std::exchange(rewardsSwitched_, Action::None); }
    std::int16_t datePartner() const { return dateMeter_.partner(); }
    // The object of the notification picture that was clicked and its type (for CentreOnObject). The
    // object is 0 when the notification names none.
    std::pair<std::int16_t, std::uint32_t> clickedObject() const { return clickedObject_; }
    // Removes the notification whose X was clicked.
    void closeClickedNotification(LotLife& life);

    // A neighbor's portrait as the Personal Phonebook shows it, null while it loads.
    const ts2::tga::Pixels* phoneBookPicture(LotLife& life, std::int16_t neighbor) { return targetPicture(phoneBookPortraits_, life, neighbor); }
    // The same at the size of an adoption window's cell.
    const ts2::tga::Pixels* adoptionPicture(LotLife& life, std::int16_t neighbor) { return targetPicture(adoptionPortraits_, life, neighbor); }
    // A neighbor's talent badges. Its Sim needn't be on the lot.
    static std::vector<ts2::sim::TalentBadge> talentBadges(LotLife& life, std::int16_t neighbor);
    const ts2::tga::Pixels* badgePicture(LotLife& life, const ts2::sim::TalentBadge& badge);
    // What a pet has learned, by its neighbor id: the names of its commands, and its behaviors.
    static std::vector<std::string> petCommandNames(LotLife& life, std::int16_t neighbor);
    static std::vector<BehaviorPage::Behavior> petBehaviors(LotLife& life, std::int16_t neighbor);
    // An object's picture (a want's object, a memory's subject) `width` x `height` (`height` 0:
    // square), made once. Null when none. `named`: the picture a caller names instead of the
    // object's usual one (0: none).
    const ts2::tga::Pixels* objectPicture(LotLife& life, std::uint32_t guid, std::uint32_t width, std::uint32_t height = 0,
                                          std::uint32_t named = 0);
    // The picture an object's type brings with it, at its own size. None for one the game draws.
    std::optional<ts2::tga::Pixels> ownImage(LotLife& life, std::uint32_t guid);
    // A message box's picture, 40 x 40: the middle of a neighbor's portrait, else an object type's
    // picture. None while it loads or when there is none.
    std::optional<ts2::tga::Pixels> messagePicture(LotLife& life, std::int16_t neighbor, std::uint32_t objectType);

private:
    // jobFriends for the live panel, counted again once a simulation tick and once a second while
    // paused, as counting walks every neighbor's relationships.
    JobPanel::Friends shownJobFriends(LotLife& life, std::int16_t sim);
    struct KeptJobFriends {
        const LotLife* life = nullptr;
        std::int16_t sim = 0;
        std::uint64_t tick = 0, atNs = 0;
        JobPanel::Friends friends;
    };
    KeptJobFriends keptJobFriends_;
    // Shows the business panel while the lot being played has the player's business, and fills its
    // open page.
    void showBusiness(LotLife& life);
    void placeBusinessPanel();
    void openBusinessPerks(LotLife& life, std::int16_t owner);
    BusinessPanel::Info businessInfo(LotLife& life, const ts2::business::Business& business, std::int32_t value, std::int32_t lot) const;
    // The business the information was last worked out from, as that runs a script.
    struct SeenBusiness {
        std::optional<ts2::business::Business> business;
        std::int32_t lot = 0;
    };
    // Fills the page of `panel` that is open for the business on `lot`.
    void fillBusinessPanel(BusinessPanel& panel, SeenBusiness& seen, LotLife& life, const ts2::business::Business& business, std::int32_t lot);
    BusinessPanel::Employee businessEmployee(LotLife& life, const ts2::business::Business& business, std::int16_t neighbor) const;
    // Sets the Sims' names, and where they are away, as the tips of their thumbnails and the live panel's portrait.
    void showNames(LotLife& life, std::int16_t sim);
    // The Sims' live panel and the pets' for the selected Sim and pet.
    void showSimPanel(LotLife& life, std::int16_t sim);
    void showInventoryButton(LotLife& life, std::int16_t sim);
    void showPetPanel(LotLife& life, std::int16_t sim);
    // The live panel shown for the selected Sim, the pets' one for a pet.
    int shownPanel() const { return petShown_ ? petLive_ : live_; }
    // Shows or hides the live panel, the one for the selected Sim's kind.
    void showLivePanel(bool show);
    void updateHidden();
    void hidePanels(bool hide);
    void showPetsBackground(bool pets);
    // Moves a panel so that its anchor (a hidden window captioned "<window id>:bl") sits on that
    // window of the puck.
    void anchor(int panel);
    int left(int window) const;
    void openWallMenu();
    void closeWallMenu();
    std::vector<WantsPanel::Want> panelWants(LotLife& life, const std::vector<ts2::swaf::Want>& saved);
    std::string wantName(LotLife& life, const ts2::swaf::Want& want, const ts2::content::WantDefinition& definition);
    void wantPopupTexts(LotLife& life, const ts2::swaf::Want& want, const ts2::content::WantDefinition& definition, WantsPanel::Want& out);
    void showQueue(LotLife& life, std::int16_t sim);
    // The portrait of a Sim known only by its object (see LotLife::characterObjectPortrait) at
    // `size`, else the object's picture.
    const ts2::tga::Pixels* characterObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t size);
    // The same picture with more of its detail when the UI is enlarged, for a window that stretches
    // it to its size. The usual picture when it has no more detail to show.
    const ts2::tga::Pixels* sharpObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t width, std::uint32_t height = 0);
    // The icon of the career a career reward comes from. Null when none.
    const ts2::tga::Pixels* careerIcon(LotLife& life, std::uint32_t guid);
    // An object's picture at its own size, the image `named` when not 0.
    std::optional<ts2::tga::Pixels> objectImage(LotLife& life, std::uint32_t guid, std::uint32_t named);
    // Draws the picture of object type `guid` again, over the one the cache has (a ctrl + right click
    // on its catalog cell). An object with a picture of its own keeps it.
    void redrawPicture(std::uint32_t guid);
    ts2::content::TargetPictures balloonPortraits_{ts2::content::readCharacterPortrait, kBalloonPictureSide};
    std::optional<ts2::tga::Pixels> balloonShape_;  // read when first needed
    // The rewards panel's view of the selected Sim.
    RewardsPanel::Sim rewardsOf(LotLife& life, std::int16_t sim);
    // Gives the Buy and Build panels their catalogs once, and the pictures and description of the
    // catalog shown.
    void showCatalogs(LotLife& life);
    // Reads the player's collections in the background and gives Buy mode's panel those for the lot.
    void listCollections(LotLife& life);
    void takeCoverings(std::vector<ts2::content::Covering> coverings);
    // The covering with this GUID among those the open collection lists, null for anything else.
    const ts2::content::Covering* collectionCovering(std::uint32_t guid) const;
    const ts2::content::Covering* coveringOf(std::uint32_t guid) const;
    // The goods of a collection that are installed, with each one's place among its items.
    struct CollectionGood {
        std::uint32_t guid = 0;
        std::size_t place = 0;
    };
    std::vector<CollectionGood> collectionGoods(LotLife& life, const ts2::scene::BuyCollection& collection);
    struct CollectionWindows {
        MakeCollectionWindow make;
        OrganizeWindow organize;
        ChooseCollectionWindow choose;
        DialogBox ask;
        std::optional<std::uint64_t> changing;  // the collection `make` changes, none for a new one
        std::vector<ts2::tga::Pixels> icons;
        std::optional<std::uint64_t> organizing;  // the collection whose items are put in order, none for the collections
        std::vector<std::size_t> order;           // the places of the collections `organize` lists
        std::vector<CollectionGood> goods;        // the items it lists
        struct Adding {
            ts2::scene::CollectionItem::Kind kind = ts2::scene::CollectionItem::Kind::Object;
            std::uint32_t id = 0;
        };
        std::optional<Adding> adding;  // the item `choose` finds a collection for
        enum class Question { Delete, Remove } question = Question::Delete;
        std::uint64_t asked = 0;      // the collection asked about
        std::uint32_t askedGood = 0;  // the item to remove from it
        // What a button asked for, until the collections are read.
        std::optional<std::function<void(LotUi&, LotLife&)>> waiting;
    };
    void showCollectionWindows(LotLife& life);
    void closeCollectionWindows();
    void collectionButtonClicked(LotLife& life, const CatalogGrid::CollectionClick& click);
    ts2::scene::BuyCollection* collectionBy(std::optional<std::uint64_t> id);
    void relistCollections(LotLife& life, std::optional<std::uint64_t> open);
    void openMakeCollection(LotLife& life, std::optional<std::uint64_t> changing);
    void makeOrChangeCollection(LotLife& life, const MakeCollectionWindow::Answer& answer);
    void askCollection(CollectionWindows::Question question, std::uint64_t collection, std::uint32_t guid = 0);
    void showCollectionChoice(LotLife& life, std::optional<std::uint64_t> chosen);
    void openOrganize(LotLife& life, std::optional<std::uint64_t> collection);
    void showOrganized(LotLife& life, std::optional<std::size_t> chosen);
    void moveOrganized(LotLife& life, ts2::scene::CollectionMove move);
    void describeCovering(CatalogGrid& grid, const ts2::content::Covering& covering);
    void showHeld(LotLife& life);
    // The window ids of the buttons Buy and Build mode's panels share, each panel having its own.
    struct SharedButtons {
        std::uint32_t hand, design, eyedropper, sledgehammer, dayNight, topDown, ceiling, undo, redo;
    };
    // The shown panel's, or none outside Buy and Build mode.
    const SharedButtons* sharedButtons() const;
    void showBuyTools();
    void showCatalog(LotLife& life, CatalogGrid& grid);
    bool isFireplaceItem(bool building, std::uint32_t item) const;
    // Null for a fireplace, a connecting staircase and one a tool builds or paints.
    const ts2::objd::ObjectDefinition* catalogObject(LotLife& life, bool building, std::uint32_t item) const;
    // Before wholesale and the household's discount.
    std::optional<std::int32_t> catalogItemPrice(LotLife& life, bool building, std::uint32_t item) const;
    CatalogGrid::CellLook catalogCellLook(LotLife& life, bool building, std::uint32_t item);
    bool catalogAllows(LotLife& life, bool building, std::uint32_t item);
    // The same for a catalog of wall or floor coverings.
    void showCoveringCatalog(CatalogGrid& grid, bool walls);
    // The 1/2 Walls or Fences catalog: `fences` listed, `chosen` the GUID of the one chosen.
    void showFenceCatalog(CatalogGrid& grid, const std::vector<ts2::content::CatalogFence>& fences, std::uint32_t& chosen);
    // A fence or half wall's cached catalog picture at this size, null when none is cached.
    const ts2::tga::Pixels* fencePicture(std::uint32_t guid, std::uint32_t side);
    // Shows their pictures in the grid, as many as a frame has time to read.
    void showFencePictures(CatalogGrid& grid);
    // The roof patterns, shown in the same way.
    void loadRoofPatterns(const ts2::content::BuildScripts& scripts);
    void showRoofPatternCatalog(CatalogGrid& grid);
    // What reads the cached picture of a fence, fence arch or roof pattern.
    using CachedPicture = std::optional<ts2::tga::Pixels> (ts2::content::CoveringColors::*)(std::uint32_t, std::uint32_t);
    CachedPicture cachedPicture(std::uint32_t guid) const;
    // The wall tool's entries, read from the catalog scripts and the build texts the first time.
    void loadWallTools();
    // The fireplaces of the catalog scripts: each one's mantle by its object name, with the name
    // and description of its catalog texts and its cached picture, listed cheapest first.
    void loadFireplaces(ts2::sim::CodeSource& code);
    // The staircases of the catalog scripts, each listed by its top step's GUID with its catalog
    // texts and cached picture.
    void loadStaircases(ts2::sim::CodeSource& code);
    void showWallToolCatalog(CatalogGrid& grid);
    // The platform tool's kinds that Foundations & Decks lists, with their catalog texts and cached
    // pictures, read with the wall tool's entries.
    void loadPlatformKinds(const ts2::content::BuildScripts& scripts);
    void showPlatformCatalog(CatalogGrid& grid);
    // The awning tool's kinds, in the same way, the cheapest first.
    void loadAwningKinds(const ts2::content::BuildScripts& scripts);
    void showAwningCatalog(CatalogGrid& grid);
    // The Roof tool's kinds, listed and shown in the same way.
    void loadRoofKinds(const ts2::content::BuildScripts& scripts);
    void showRoofCatalog(CatalogGrid& grid);
    // The terrain tools Elevation lists, the sculpt brushes and the level terrain tool in the order of
    // their catalog text, with their texts and pictures.
    void loadElevationTools(const ts2::content::BuildScripts& scripts);
    void showElevationCatalog(CatalogGrid& grid);
    void loadGroundPaints();
    void listGroundPaints();
    std::vector<BuildPanel::CoveringEntry> coveringEntries() const;
    void leaveOutTakenOff();
    bool canEdit(const ts2::content::RecolourChoice& choice) const;
    struct CustomDelete {
        DialogBox ask;
        bool allowed = false;
        std::filesystem::path file;  // the package it asks about
        CustomClick asked;
        std::optional<std::size_t> strip;  // the Design tool's strip it was asked for, none for a catalog
        std::vector<bool> coloursUsed;     // by strip, whether the lot has the colour picked in it
    };
    // The Downloads package a catalog's item came from, empty for the game's own.
    std::filesystem::path customFile(LotLife& life, bool building, std::uint32_t item) const;
    bool usedOnLot(LotLife& life, bool building, std::uint32_t item) const;
    void openCustomQuestion(bool allowed);
    // Puts a roof covering on all of the lot's roofs, as a click on it does.
    void pickRoofPattern(std::uint32_t guid);
    // Takes everything a deleted package holds out of the catalogs and the Design tool's strips.
    void unlistCustom(LotLife& life, const std::filesystem::path& file);
    // The colour picked in a strip of the Design tool's dialog, null for none.
    const ts2::content::RecolourChoice* designChoice(std::size_t strip) const;
    void showGroundPaintCatalog(CatalogGrid& grid);
    // A terrain paint's catalog picture `side` pixels square, made once. Null when it has no texture.
    const ts2::tga::Pixels* groundPaintPicture(std::size_t paint, std::uint32_t side);
    // A covering's catalog picture `side` pixels square, made once. Null when none is cached.
    const ts2::tga::Pixels* coveringPicture(std::uint32_t guid, bool wall, std::uint32_t side);
    // An item's ratings as the Buy catalog's description shows them, a line each.
    std::string catalogRatings(const ts2::objd::ObjectDefinition& definition);
    // The selected Sim's memories as the memories page shows them.
    std::vector<MemoriesPage::Memory> panelMemories(LotLife& life, std::int16_t sim);
    std::string petFirstName(LotLife& life, std::int16_t sim);
    // The commands a pet has learned and those its next promotion needs.
    static NeedsPanel::Needs needsOf(LotLife& life, std::int16_t sim);
    // Gives the Sim the values its need bars were dragged to.
    static void takeNeedEdits(LotLife& life, std::int16_t sim, const std::vector<NeedsPanel::Edit>& edits);
    PetJobPage::Commands petCommands(LotLife& life, std::int16_t sim);
    // The pets' commands by number, read once (see pet_learning::commandTypes).
    std::map<std::int16_t, std::uint32_t> petCommandTypes_;
    // The selected Sim's relationships as the relationships panel lists them.
    std::vector<RelationshipsPanel::Person> panelRelationships(LotLife& life, std::int16_t sim);
    void showSeasons(LotLife& life);
    // The bottom of the business panel while it shows, else 0.
    int businessPanelBottom() const;
    void showDateMeter(LotLife& life, std::int16_t sim);
    void showDateWants(LotLife& life, std::int16_t partner);
    // The selected Sim's wants and the date partner's are made again on the next frame. Call it whenever
    // pictures of Sims or objects are dropped, as the wants point at them.
    void refreshWantPictures();
    // The middle of a neighbor's portrait at the size `pictures` makes, made once. Null when it has none.
    const ts2::tga::Pixels* targetPicture(ts2::content::TargetPictures& pictures, LotLife& life, std::int16_t neighbor);
    int top(int window) const;
    // Puts the build's version in the screen's top right corner, as the game shows its own.
    void setUpVersion();

    ts2::ui::Screen& screen_;
    int width_, height_;
    bool testingCheats_ = false;
    int puck_ = -1, live_ = -1, options_ = -1;
    // The puck's Live button in use: the script has a version for colleges, and the type
    // conditions of the neighborhood the lot is in choose one.
    int liveButton_ = -1;
    std::int32_t puckHoodType_ = -1;
    void showNeighborhoodType(std::int32_t type);
    int buy_ = -1, build_ = -1;  // the Buy and Build mode panels
    int held_ = -1;              // the held object's panel (UI script 0x49060007)
    std::uint32_t heldObject_ = 0, heldFilled_ = 0;  // the object held, and the one the panel tells of
    bool heldInBuild_ = false;
    std::uint32_t offered_ = 0;  // the object type the inventory's offer shows
    bool offerStale_ = false;    // its picture was drawn after the offer was filled
    bool canUndo_ = false, canRedo_ = false;
    std::optional<std::uint32_t> bought_;  // see takeBought
    bool pickRefused_ = false;
    CatalogGrid* boughtFrom_ = nullptr;  // the catalog bought_ was clicked in
    bool buying_ = false;                  // see setBuying
    Tool tool_ = Tool::Hand;               // see setTool
    bool topDownView_ = false, ceilingView_ = false;  // see setViews
    DesignDialog designDialog_;
    CustomDelete customDelete_;
    std::filesystem::path coloursChanged_;
    std::set<std::string> takenOff_;  // families of unsaved colours
    std::set<std::uint32_t> deletedTypes_;      // the object types of deleted packages
    std::vector<std::size_t> chosenStrips_;     // the colour now picked in each strip after a delete
    std::vector<std::size_t> pickedFrom(const std::filesystem::path& place) const;
    std::vector<ts2::content::RecolourStrip> designStrips_;  // the strips the dialog opened with
    // A catalog item's colour strips as last shown, with each subset's own model, for the picture of
    // the colours picked in all of them.
    struct ShownStrips {
        std::vector<ts2::content::RecolourStrip> strips;
        std::map<std::string, std::string> models;  // by lowercase subset
    };
    std::map<std::uint32_t, ShownStrips> shownStrips_;
    std::uint32_t rewardDescribed_ = 0;
    std::optional<PictureToDraw> previewToDraw_;
    CatalogGrid* previewGrid_ = nullptr;
    std::optional<ts2::tga::Pixels> previewPicture_;
    std::uint32_t designObject_ = 0;                          // the object the dialog recolours
    std::array<int, 2> designAt_{};
    bool newColours_ = false;
    // The swatches of the Design dialog's strips, with the pictures drawn so far.
    std::vector<SwatchStrip::Choices> designSwatches(LotLife& life, std::uint32_t side = kSwatchSide);
    Mode mode_ = Mode::Live;
    int petLive_ = -1;  // the pets' live panel
    bool petShown_ = false;  // whether the selected Sim is a pet, which has its own live panel
    int version_ = -1;  // the version text, -1 when it isn't shown
    int loaded_ = 0;  // parts of the panels loaded (see load), 2 when all are
    int funds_ = -1, wallMenu_ = -1, clock_ = -1;
    PopupFade wallMenuFade_;
    // The pause, normal, high and ultra speed buttons, set each frame.
    std::array<int, 4> speedButtons_{-1, -1, -1, -1};
    // The pets' live panel has its own clock and speed buttons.
    int petClock_ = -1;
    std::array<int, 4> petSpeedButtons_{-1, -1, -1, -1};
    std::array<int, 4> cameraButtons_{-1, -1, -1, -1};  // in CameraButton's order, from RotateLeft
    int wallMode_ = 2, pickedWallMode_ = 2;
    // The Advanced Neighborhood Options panel, its strip of neighborhood buttons and the window
    // holding the button that opens and closes the strip.
    int hoodPanel_ = -1, hoodStrip_ = -1, hoodButtonHolder_ = -1;
    std::map<std::uint32_t, std::vector<int>> hoodChoosers_;  // each chooser's two versions, the plus second
    std::string hoodReturnTip_;  // the Return button's tip as loaded, with %s for the neighborhood
    void showHoodPanel(bool show);
    void showHoodStrip(bool show);
    LivePanel panel_;
    PetPanel petPanel_;
    SeasonIndicator seasons_, petSeasons_;  // the season meters of the Sims' and pets' panels
    OptionsMenu optionsMenu_{screen_};
    GameOptionsPanel gameOptions_{screen_, optionsMenu_};
    GraphicsOptionsPanel graphicsOptions_{screen_, optionsMenu_};
    AudioOptionsPanel audioOptions_{screen_, optionsMenu_};
    CameraOptionsPanel cameraOptions_{screen_, optionsMenu_};
    GameTipsPanel gameTips_{screen_, optionsMenu_};
    CreditsPanel credits_{screen_, optionsMenu_};
    BuyPanel buyPanel_;
    BuildPanel buildPanel_;
    std::uint8_t buyCatalogLot_ = 0, buildCatalogLot_ = 0;
    Skewer skewer_;
    PauseFrame pauseFrame_;
    BusinessPanel businessPanel_;
    DateMeter dateMeter_;
    // The date partner's wants as last read, and the panel's form of them.
    struct DateWants {
        std::int16_t partner = 0;
        std::uint32_t names = 0;
        bool pending = false;
        std::vector<ts2::swaf::Want> wants, fears;
        std::vector<WantsPanel::Want> wantsShown, fearsShown;
    };
    DateWants dateWants_;
    BusinessPerksDialog businessPerks_;
    std::map<int, std::optional<ts2::tga::Pixels>> perkPictures_;  // by perk number
    SeenBusiness businessSeen_, businessPagesSeen_;
    BusinessPanel businessPages_;  // in the Business Information window
    int businessWindow_ = -1, modalBeforeBusiness_ = -1;
    QueuePanel queue_;
    std::optional<std::uint32_t> queuePressed_;  // the queue icon the left button went down on
    // The pause button blinks while paused: whether it shows pressed, and since when.
    bool pauseLit_ = false, wasPaused_ = false;
    bool clockShown_ = true;
    std::chrono::steady_clock::time_point clockBlink_;
    std::chrono::steady_clock::time_point pauseBlink_;
    // The inventory and rewards panel pauses the game while it is open. Unpausing closes it.
    bool rewardsPaused_ = false;
    bool hidden_ = false;
    bool freeCameraHides_ = false, scriptsHide_ = false, playerHides_ = false;
    bool businessBeforeHide_ = false;
    bool stripBeforeHide_ = false;
    bool hasMembers_ = false;  // the household is known and has anyone in it
    bool buildBuyAllowed_ = true;
    bool dormLimit_ = false;  // a dorm or hotel, which has no eyedropper and sledgehammer
    std::int16_t clickedSim_ = 0;
    std::int16_t clickedNeighbor_ = 0;
    WantsPanel::SlotRef clickedWant_;
    Action rewardsSwitched_ = Action::None;
    std::pair<std::int16_t, std::uint32_t> clickedObject_{};
    std::optional<std::int16_t> closedNotification_;
    NotificationStack notifications_;
    ts2::content::TargetPictures notificationPortraits_{ts2::content::readCharacterPortrait, 0};  // whole portraits
    ts2::content::TargetPictures notificationSmallPortraits_{ts2::content::readCharacterPortrait, 40};
    // Each household Sim's portrait, and whose the live panel shows (-1: none yet).
    std::map<std::int16_t, ts2::tga::Pixels> portraits_;
    // Portraits drawn for neighbors outside the household (see portraitsWanted), and those waiting.
    std::map<std::int16_t, std::optional<ts2::tga::Pixels>> drawnPortraits_;
    std::map<std::pair<std::uint32_t, int>, std::optional<ts2::tga::Pixels>> characterPictures_;  // by object type and UI Size
    std::vector<std::int16_t> portraitsWanted_;
    int portraitShown_ = -1;
    PortraitWindows portraitWindows_;
    std::int16_t tracked_ = 0;
    std::int16_t trackedCard_ = 0;
    bool trackedCardLeft_ = false;
    std::optional<bool> starShown_;  // whether the live panel's star shows, none until it is set
    // What the names shown were made from (see showNames), and the same for this frame.
    std::vector<std::int32_t> namesShown_, namesScratch_;
    // The wants and fears the wants panel was made from, and what it shows (see showLife).
    std::vector<ts2::swaf::Want> wantsSaved_, fearsSaved_;
    std::vector<WantsPanel::Want> wantsShown_, fearsShown_;
    std::int16_t wantsSim_ = 0;
    std::uint32_t wantsNames_ = 0;
    bool wantsPending_ = true;
    float portraitDetail_ = 1;  // the UI Size the Sims' pictures were last made for
    ts2::content::TargetPictures targets_;
    // Relationship thumbnails' pictures, at their portrait window's size.
    ts2::content::TargetPictures relationshipPictures_{ts2::content::readCharacterPortrait, 56};
    ts2::content::TargetPictures customerPictures_{ts2::content::readCharacterPortrait, 56}, employeePictures_{ts2::content::readCharacterPortrait, 36};
    ts2::content::TargetPictures familyTreePictures_{ts2::content::readCharacterPortrait, 0};
    // Memory objects' pictures by group (nullopt: none).
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> memoryPictures_;
    // Portraits of the Sims memories are about, at the memory popup's portrait size.
    ts2::content::TargetPictures memoryPortraits_{ts2::content::readCharacterPortrait, 64};
    ts2::content::TargetPictures wantPopupPortraits_{ts2::content::readCharacterPortrait, 46};  // the want popup's picture size
    ts2::content::TargetPictures queuePortraits_{ts2::content::readCharacterPortrait, 40};  // a queue icon's picture size
    ts2::content::TargetPictures phoneBookPortraits_{ts2::content::readCharacterPortrait, 46};  // a phone book cell's picture size
    ts2::content::TargetPictures adoptionPortraits_{ts2::content::readCharacterPortrait, 101};
    // By GUID, width << 16 | height and the picture named.
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> objectPictures_;
    std::map<std::uint32_t, PictureToDraw> picturesToDraw_;  // objects asked for that the game would draw, by GUID
    std::set<std::uint32_t> redraw_;  // GUIDs of objects whose cached picture is drawn again
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> drawnPictures_;  // by GUID, at their own size
    // An object's other models asked for and drawn (see objectImage), by group and key.
    std::map<std::pair<std::uint32_t, std::uint32_t>, PictureToDraw> modelsToDraw_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> drawnModels_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, PictureToDraw> coloursToDraw_;  // by group and key
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> drawnColours_;  // by group and key
    std::map<const CatalogGrid*, std::uint32_t> described_;  // the item each catalog's description shows
    bool coloursDrawn_ = false;  // a colour picture was drawn since the descriptions were last shown
    std::set<std::uint32_t> drawnNow_;  // GUIDs of objects drawn since the catalogs were last shown
    std::map<std::uint32_t, std::optional<ts2::tga::Pixels>> careerIcons_;  // by the reward's GUID
    // The aspiration and career rewards (by GUID) in the order the panel lists them, made once.
    std::optional<std::pair<std::vector<std::uint32_t>, std::vector<std::uint32_t>>> rewardObjects_;
    std::filesystem::path objectThumbnailsFile_;
    // Build mode's wall and floor coverings, their cached pictures (opened when first needed) and the
    // pictures made from them, by GUID and size.
    std::filesystem::path install_, coveringThumbnailsFile_;
    std::vector<ts2::content::Product> products_;  // see setFolders
    std::vector<ts2::content::Covering> coverings_;
    std::filesystem::path collectionsFolder_;
    // The player's collections, and the coverings when they weren't read before, read together as a
    // collection names a covering by its hash.
    struct ReadCollections {
        std::vector<ts2::scene::BuyCollection> collections;
        std::vector<ts2::content::Covering> coverings;
    };
    std::future<ReadCollections> collectionsAhead_;
    std::optional<std::vector<ts2::scene::BuyCollection>> collections_;
    std::optional<std::uint8_t> collectionsLot_;    // the lot type the collections were listed for
    std::set<std::uint32_t> collectionCoverings_;   // the GUIDs of the coverings in them
    std::optional<bool> collectionCovering_;        // see floorCategoryOpen: true for a wall covering
    std::optional<std::uint64_t> collectionToOpen_;  // the one the next listing opens
    CollectionWindows collectionWindows_;
    // The coverings by kind and hash, as a collection names them, and how many there were when hashed.
    std::map<std::pair<bool, std::uint32_t>, std::size_t> coveringByHash_;
    std::size_t coveringsHashed_ = 0;
    // The coverings by kind and GUID, and by kind and lowercase file name, for covering().
    std::map<std::pair<bool, std::uint32_t>, std::size_t> coveringByGuid_;
    std::map<std::pair<bool, std::string>, std::size_t> coveringByFile_;
    std::uint32_t eyedropShown_ = 0;  // the item eyedropItem opens the panel on, 0 once shown
    bool eyedropStaircase_ = false;   // eyedropShown_ is a staircase, which the stairs tool takes once shown
    std::vector<ts2::content::CatalogFence> halfWalls_, fences_;
    // The greenhouse walls, and the greenhouse wall's GUID or roof's id (see setRoofs) last chosen in the
    // garden center's list, 0 after an object of it.
    std::vector<ts2::content::CatalogFence> greenhouseWalls_;
    std::uint32_t greenhouseChosen_ = 0;
    bool poolsOpen() const { return mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Pools; }
    // Whether an item of Pools is a kind of pool, by its id in setPools.
    bool isPoolKind(std::uint32_t id) const { return poolsOpen() && id >= 1 && id <= platformKinds_.size(); }
    void showPoolCatalog(LotLife& life, CatalogGrid& grid);
    void listGreenhouse();
    void showGreenhouseCatalog(LotLife& life, CatalogGrid& grid);
    // The greenhouse wall or roof kind chosen while that list shows, none for anything else.
    const ts2::content::CatalogFence* greenhouseWall() const;
    std::optional<std::size_t> greenhouseRoof() const;
    // A listed greenhouse wall's or roof's catalog picture, null for anything else.
    const ts2::tga::Pixels* greenhousePicture(std::uint32_t id);
    bool isGreenhousePart(std::uint32_t id) const;
    bool halfWallsLoaded_ = false;  // with the fences
    bool wallToolsLoaded_ = false;
    bool coveringsLoaded_ = false;
    std::uint32_t halfWallChosen_ = 0;  // the GUID of the half wall chosen, 0 before one is
    std::uint32_t fenceChosen_ = 0;     // the same for fences
    std::uint32_t fenceEyedropped_ = 0; // see eyedropFence, 0 once shown
    std::set<std::uint32_t> archIds_;   // the fence arches among fences_, listed by their ids
    // Fence and half wall pictures by GUID and size.
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> fenceImages_;
    std::optional<ts2::content::CoveringColors> coveringPictures_;
    std::function<std::optional<ts2::tga::Pixels>(std::uint32_t, bool)> coveringTextures_;
    std::map<std::pair<std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> coveringImages_;
    // The coverings' cached catalog pictures at button size, read on another thread as Build mode opens.
    std::future<std::map<std::uint32_t, ts2::tga::Pixels>> coveringsAhead_;
    // The fences', half walls' and arches' catalog pictures, read in the background once listed.
    std::future<std::map<std::uint32_t, ts2::tga::Pixels>> fencesAhead_;
    // The wall tool's catalog entries (see loadWallTools), listed under their index + 1, and the one chosen.
    struct WallToolEntry {
        WallToolChoice choice;
        std::string name, description;
        std::optional<ts2::tga::Pixels> picture, bigPicture;
    };
    std::vector<WallToolEntry> wallTools_;
    // The fireplaces' catalog texts by mantle GUID and the staircases' by top step GUID (see
    // loadFireplaces and loadStaircases).
    struct ScriptedItemText {
        std::string name, description;
        std::int32_t price = 0;
        std::optional<ts2::tga::Pixels> picture, bigPicture;  // cached pictures at button and description size
    };
    static void setItemPicture(ScriptedItemText& text, const ts2::tga::Pixels& image);
    std::map<std::uint32_t, ScriptedItemText> scriptedItems_;
    std::string withBuildingTip(const std::string& description, int tip);
    // A catalog entry's price, name and description from its text, with its building tip (counted from
    // 1, 0 for none) and its picture. None without the text.
    std::optional<ScriptedItemText> scriptedText(const std::string& file, std::uint32_t table, int index, int tip, std::uint32_t pictureGroup,
                                                 std::uint32_t pictureInstance);
    bool fireplacesLoaded_ = false;
    std::map<std::uint32_t, std::int32_t> staircases_;  // staircase id by top step GUID
    bool staircasesLoaded_ = false;
    std::int32_t staircaseChosen_ = -1;
    bool staircasePicked_ = false;
    std::map<std::int32_t, std::int32_t> platformPrices_;  // by product, see platformPrice
    // Foundations & Decks' kinds and then the pools' by platform catalog key, listed under their index + 1,
    // and the one of the first chosen.
    std::vector<std::pair<ts2::content::BuildScripts::PlatformEntry, ScriptedItemText>> platformKinds_;
    std::size_t platformChosen_ = 0;
    std::uint32_t poolChosen_ = 0;  // the kind of pool chosen in Pools, listed the same way, 0 after an object of it
    bool platformPicked_ = false;  // see takePlatformPicked
    // Awnings' kinds, listed under their index + 1, and the one chosen.
    std::vector<std::pair<AwningChoice, ScriptedItemText>> awningKinds_;
    std::map<std::uint32_t, std::string> dormersToDraw_;  // those without a cached picture, with their models
    std::map<std::int32_t, std::int32_t> awningPrices_;  // by id, also of those not listed
    std::set<std::int32_t> platformsToDraw_;  // the keys of the kinds without a picture, drawn once listed
    std::map<std::int32_t, std::string> awningsToDraw_;  // the end pieces of those without a picture, drawn once listed
    std::size_t awningChosen_ = 0;
    bool awningPicked_ = false;  // see takeAwningPicked
    std::optional<std::int32_t> awningEyedropped_;  // see eyedropAwning, until shown
    // Roof Types' kinds, listed under their index + 1, and the one chosen.
    std::vector<std::pair<RoofChoice, ScriptedItemText>> roofKinds_;
    std::size_t roofChosen_ = 0;
    bool roofPicked_ = false;  // see takeRoofPicked
    std::vector<ts2::content::CatalogFence> roofPatterns_;
    std::uint32_t roofPatternChosen_ = 0;             // the one last clicked, 0 for none yet
    std::optional<std::uint32_t> roofPatternPicked_;  // see takeRoofPattern
    // Elevation's tools and then Water's, listed under their index + 1: a sculpt brush (its index in sculptBrushes_) or the
    // level terrain tool.
    struct ElevationTool {
        std::optional<std::size_t> brush;
        ScriptedItemText text;
    };
    std::vector<ElevationTool> elevationTools_;
    std::vector<ElevationChoice> sculptBrushes_;
    std::size_t elevationChosen_ = 0;
    bool elevationPicked_ = false;  // see takeElevationPicked
    std::vector<ts2::content::CatalogGroundPaint> groundPaints_;  // listed under their index + 1
    std::size_t groundPaintChosen_ = 0;
    bool groundPaintPicked_ = false;  // see takeGroundPaintPicked
    std::function<std::optional<ts2::tga::Pixels>(const std::string&)> groundTextures_;
    std::map<std::pair<std::size_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> groundPaintImages_;
    std::size_t wallToolChosen_ = 0;
    bool wallToolClicked_ = false;
    bool floorPicked_ = false;           // see takeFloorPicked
    std::uint32_t floorChosen_ = 0;      // the floor's GUID, see floorChoice
    bool wallCoveringPicked_ = false;    // see takeWallCoveringPicked
    std::uint32_t wallCoveringChosen_ = 0;  // the wall covering's GUID, see wallCoveringChoice
    std::optional<ts2::content::ObjectThumbnails> objectThumbnails_;  // opened when first needed
    // The game's cache of colour choice pictures (Thumbnails/DesignModeThumbnails.package), opened when
    // first needed, and the pictures made from it.
    std::optional<ts2::content::ObjectThumbnails> colourThumbnails_;
    std::map<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>, std::optional<ts2::tga::Pixels>> colourPictures_;  // by group, key and size
    // The cached picture of a colour choice (see ObjectThumbnails::colourKey) fitted to width x height,
    // null when the game has none cached.
    const ts2::tga::Pixels* colourPicture(std::uint32_t group, const std::string& model, const std::string& subset, const std::string& material,
                                          std::uint32_t width, std::uint32_t height);
    // The colour strips of catalog item `guid` with a picture for each choice. Those of the item
    // being bought are kept for the purchase (see boughtColours).
    std::vector<CatalogGrid::Strip> colourStrips(LotLife& life, std::uint32_t guid, bool forBuying);
    std::vector<ts2::content::RecolourStrip> buyStrips_;
};

} // namespace app
