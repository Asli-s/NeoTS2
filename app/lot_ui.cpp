#include "lot_ui.hpp"

#include "lifetime_wants.hpp"
#include "platform/platform.hpp"
#include "aspiration_names.hpp"
#include "away_tips.hpp"
#include "content/recolour_package.hpp"
#include "content/build_scripts.hpp"
#include "content/catalog_sort.hpp"
#include "content/college_marks.hpp"
#include "content/text_tokens.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_queue.hpp"
#include "content/ui_text.hpp"
#include "content/wants.hpp"
#include "diag/timing.hpp"
#include "diagnostics.hpp"
#include "formats/hash.hpp"
#include "formats/objd.hpp"
#include "names.hpp"
#include "scene/roof_plan.hpp"
#include "neighborhood.hpp"
#include "sim/business_perks.hpp"
#include "sim/lot_businesses.hpp"
#include "sim/pet_learning.hpp"
#include "sim/want_refill.hpp"
#include "sim/selection.hpp"
#include "sim/sim_kinds.hpp"
#include "ui/edge_upscale.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <functional>
#include <map>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kPuck = 0x4905F85B, kLivePanel = 0x49060005, kOptionsMenu = 0x49060001;
// The live panel for a selected pet.
constexpr std::uint32_t kPetPanel = 0xFEED2000;
// The puck's windows.
constexpr std::uint32_t kLiveMode = 0x37D97B25, kBuyMode = 0x67D97B2A, kBuildMode = 0x77D97B28, kOptions = 0x67D97B2F, kFunds = 0x00003000;
constexpr std::uint32_t kAlbum = 0x27D97B2D;
constexpr std::uint32_t kBuyPanel = 0x49060004, kBuildPanel = 0x49060003, kHeldPanel = 0x49060007;
constexpr std::uint32_t kFloorUp = 0x00002001, kFloorDown = 0x00002000, kToggleCeiling = 0x00007000, kSnapshot = 0x00006000;
// The camera buttons: rotate left and right, zoom in and out.
constexpr std::uint32_t kCameraButtons[] = {0x00001001, 0x00001000, 0x00001002, 0x00001003};
// One wall button per wall mode, in the same place. The one for the mode in use shows.
constexpr std::uint32_t kWallButtons = 0x00001100;
constexpr int kWallModes = 4;
// The wall menu: buttons 1 to 4 pick walls down, cutaway, walls up and roofs. It closes once the
// mouse leaves its hidden area window. Its script turns fade effects on, so it fades in and out.
constexpr std::uint32_t kWallMenu = 0x00004000, kWallMenuArea = 0x00000005;
// Advanced Neighborhood Options: a panel at (0, 40) with a button that opens and closes a strip of
// neighborhood buttons ending in the neighborhood's name. The name takes the first of its three
// texts (large, medium, small) no wider than 200, the small one when none is, at least 50 wide, and
// the strip's background ends 20 past it.
constexpr std::uint32_t kHoodOptions = 0x0BB40010, kHoodStrip = 0x46BE0001, kHoodButtonHolder = 0x46BE0000, kHoodButton = 0x46000005;
constexpr std::uint32_t kHoodBackground = 0x00000001, kHoodReturn = 0x00000005, kHoodMainMenu = 0x00000002;
// The open and close button's tip: Advanced Neighborhood Options while the strip is closed, Minimize
// while it is open (UI Text 0xBB41).
constexpr std::uint32_t kUiText = 0x7FA7DC7C, kHoodOpenTip = 0xBB41004B, kHoodCloseTip = 0xBB41004C;  // string ids, leakcheck: ok
constexpr std::uint32_t kHoodNames[] = {0x00000003, 0x000000b3, 0x000000a3};
constexpr int kHoodPanelY = 40, kHoodNameWidest = 200, kHoodNameNarrowest = 50, kHoodNameToEnd = 20;
// The puck script's second top window: the version text, hidden until set up (see setUpVersion).
constexpr std::uint32_t kVersionText = 0x12345678;
// It sits this far in from the screen's top right corner.
constexpr int kVersionInset = 5;
// The live panel's windows.
constexpr std::uint32_t kClock = 0x37D82A93, kPause = 0x27D7258F, kNormal = 0x57E01CC1, kHigh = 0x37E01CC3,
                        kUltra = 0x47E01CC5;
constexpr std::uint32_t kNoPetsBackground = 0xA94E97E4, kPetsBackground = 0xA94E97E3;
// The season meter. The pet panel's isn't inside its frame as the Sims' panel's is.
constexpr std::uint32_t kSeasonIndicator = 0x7235F4C7;
constexpr std::uint32_t kPortraitHolder = 0x4BDEFFA4;
// In the portrait holder: the selected Sim's whole portrait, its shadow, and a small picture whose use isn't known.
// A saved want's argument kind for a Sim: its argument is the Sim's neighbor id.
// Want icons and the memory popup's portrait are this big.
constexpr std::uint32_t kWantIconSize = 44, kWantPopupPictureSize = 46, kMemoryPortraitSize = 64;
// A held want (the player's right click) keeps bit 0x01 of its flags.
constexpr std::uint8_t kHeldWant = 0x01;
// Person data: the lifetime aspiration's happiness (0..30000), shown on the bar behind the aspiration bar.
constexpr std::size_t kLifetimeHappiness = 0xD8;
// How long the blinking pause button and frozen clock stay in each state.
constexpr auto kPauseBlink = std::chrono::milliseconds(500);
// Person data: the influence level (0..4, which influence bar picture shows) and influence points.
constexpr std::size_t kInfluenceLevel = 0xB0, kInfluencePoints = 0xB2;
// Person data for the age tooltip: the stage's length and days left, the days lived before
// becoming an elder, and the flags whose bit 0x100 marks a PlantSim.
constexpr std::size_t kAgeDuration = 0x9C, kAgeDaysLeft = 0x5B, kDaysBeforeElder = 0x5C, kPersonFlags = 0x54;
constexpr std::int16_t kPlantSim = 0x100;
// For the rewards panel: the Sim's age and whether it is a young adult, and the token that changes
// which aspiration's button shows.
constexpr std::size_t kAge = 0x3A, kYoungAdult = 0xAF;
constexpr std::uint32_t kAspirationToken = 0x53D08989;
// The token whose values list the hobbies (by person data index) whose Secret Lot the Sim has found.
constexpr std::uint32_t kSecretLotToken = 0x53F9DF4E;
// The sizes of the rewards panel's pictures: inventory and aspiration rewards, career rewards.
constexpr std::uint32_t kSmallRewardPicture = 60, kLargeRewardWidth = 80, kLargeRewardHeight = 72;
// The career icon on career rewards (window 0xA006).
constexpr std::uint32_t kCareerIconSide = 24;
// The reward objects: OBJD field 0x28's bits, the points (person data 0xA1, in tens), Free Time's
// pack bit and the lifetime aspiration levels earned and spent.
constexpr std::size_t kRewardKind = 0x28;
constexpr std::uint16_t kAspirationReward = 0x400, kCareerReward = 0x800;
constexpr std::size_t kRewardPoints = 0xA1, kLifetimeLevels = 0xD9, kLifetimeLevelsSpent = 0xDA;
constexpr std::uint32_t kFreeTime = 0x2000;
constexpr std::uint32_t kPanelPortrait = 0x00000001, kPanelShadow = 0x00000002, kPortraitConstants = 0x00000004, kPanelStar = 0x4BDEFFAA;
// The options menu's windows.
constexpr std::uint32_t kNeighborhood = 0x0000A210, kExitTutorial = 0x0000A211, kQuit = 0x0000A220, kSave = 0x0000A230;

// A window's own child with an id (the puck's skewer thumbnails reuse some of the puck's ids).
int child(const ts2::ui::Screen& screen, int parent, std::uint32_t id) {
    if (parent < 0) {
        return -1;
    }
    for (const int c : screen.children(parent)) {
        if (screen.id(c) == id) {
            return c;
        }
    }
    return -1;
}

// A to Z folded to lower case and other bytes kept, for the C library's case-blind order.
std::string foldedCase(std::string text) {
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return text;
}

// Funds as the puck shows them, in the game's language.
std::string fundsText(std::int32_t funds) { return ts2::content::moneyText(funds); }

// The covering catalog's buttons show pictures this many pixels on a side.
constexpr std::uint32_t kCoveringPictureSide = 40;
// The catalogs' description popup shows its picture this many pixels on a side.
constexpr std::uint32_t kDescriptionPictureSide = 117;
// The game's building tips (Build text table 0x91). A catalog entry's tip, counted from 1, ends its
// description.
constexpr std::uint32_t kBuildingTips = 0x91;
constexpr int kFenceTip = 6, kFloorTip = 14, kRoofPatternTip = 17, kGroundPaintTip = 21, kWallCoveringTip = 25, kFenceArchTip = 27, kGreenhouseWallTip = 36;

// A picture in a window: at its own size centred when it fits, else scaled to the window by area.
ts2::tga::Pixels fitted(const ts2::tga::Pixels& image, std::uint32_t width, std::uint32_t height) {
    if (image.width <= width && image.height <= height) {
        return ts2::content::placed(image, width, height, static_cast<int>(width - image.width) / 2,
                                    static_cast<int>(height - image.height) / 2);
    }
    return ts2::content::scaled(image, width, height);
}

constexpr std::uint32_t kLargestImageSide = 512;

std::uint32_t modelIndex(const ts2::objd::ObjectDefinition& d) {
    constexpr std::size_t kModelIndexLow = 0x48, kModelIndexHigh = 0x49;
    return d.field(kModelIndexLow) | static_cast<std::uint32_t>(d.field(kModelIndexHigh)) << 16;
}

// The image of its group an object's type brings as its picture.
std::uint32_t pictureInstance(const ts2::objd::ObjectDefinition& d) {
    constexpr std::size_t kThumbnailField = 0x32;
    const std::uint32_t model = modelIndex(d);
    return d.field(kThumbnailField) != 0 ? d.field(kThumbnailField) : model != 0 ? model : 1;
}

// Marks the key of an object's sharper picture among its usual ones.
constexpr std::uint32_t kSharpKey = 0x80000000;

// The live panel's portrait windows as its script describes them: the portrait's picture (the shape
// the selected Sim's portrait is cut to, with rounded corners and a curve at the bottom left by the
// puck), its shadow's picture and how far the shadow is moved from the portrait, in the portrait's
// pixels. The game moves it 5 and 5 when the script doesn't say.
PortraitWindows portraitWindows(ts2::ui::Screen& screen) {
    PortraitWindows out;
    const auto script = screen.data().script(kScripts, kLivePanel);
    if (!script) {
        return out;
    }
    const std::function<const ts2::ui::Window*(const std::vector<ts2::ui::Window>&, std::uint32_t)> find =
        [&](const std::vector<ts2::ui::Window>& windows, std::uint32_t id) -> const ts2::ui::Window* {
        for (const auto& w : windows) {
            if (w.number("id") == id) {
                return &w;
            }
            if (const auto* inner = find(w.children, id)) {
                return inner;
            }
        }
        return nullptr;
    };
    const auto* holder = find(*script, kPortraitHolder);
    if (holder == nullptr) {
        return out;
    }
    const auto picture = [&](std::uint32_t id) {
        const auto* window = find(holder->children, id);
        const auto image = window ? window->list("image") : std::vector<std::int64_t>{};
        if (image.size() < 2) {
            return ts2::tga::Pixels{};
        }
        return screen.data()
            .image(static_cast<std::uint32_t>(image[image.size() - 2]), static_cast<std::uint32_t>(image.back()))
            .value_or(ts2::tga::Pixels{});
    };
    out.shape = picture(kPanelPortrait);
    out.shadowShape = picture(kPanelShadow);
    if (const auto* constants = find(holder->children, kPortraitConstants)) {
        std::vector<std::string> lines;
        for (const auto& w : constants->children) {
            lines.push_back(w.text("caption"));
        }
        out.shadowX = ts2::content::uiConstant(lines, "kShadowOffsetX").value_or(out.shadowX);
        out.shadowY = ts2::content::uiConstant(lines, "kShadowOffsetY").value_or(out.shadowY);
    }
    return out;
}

} // namespace

bool sameWants(const std::vector<ts2::swaf::Want>& a, const std::vector<ts2::swaf::Want>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const ts2::swaf::Want& x, const ts2::swaf::Want& y) {
        return x.version == y.version && x.id == y.id && x.guid == y.guid && x.type == y.type && x.argument == y.argument &&
               x.value == y.value && x.tail == y.tail && x.flags == y.flags;
    });
}

bool wantPicturesLoading(const std::vector<WantsPanel::Want>& wants) {
    return std::any_of(wants.begin(), wants.end(), [](const WantsPanel::Want& w) { return w.hasTarget && (!w.targetPicture || !w.popupTargetPicture); });
}

LotUi::LotUi(ts2::ui::Screen& screen, int width, int height) : screen_(screen), width_(width), height_(height) {}

void LotUi::load() {
    if (loaded_ == 0) {
        puck_ = screen_.load(kScripts, kPuck, 0, 0);
        live_ = screen_.load(kScripts, kLivePanel, 0, 0);
        petLive_ = screen_.load(kScripts, kPetPanel, 0, 0);
        options_ = screen_.load(kScripts, kOptionsMenu, 0, 0);
        buy_ = screen_.load(kScripts, kBuyPanel, 0, 0);
        build_ = screen_.load(kScripts, kBuildPanel, 0, 0);
        held_ = screen_.load(kScripts, kHeldPanel, 0, 0);
        hoodPanel_ = screen_.load(kScripts, kHoodOptions, 0, kHoodPanelY);
        hoodStrip_ = screen_.find(hoodPanel_, kHoodStrip);
        hoodButtonHolder_ = screen_.find(hoodPanel_, kHoodButtonHolder);
        hoodReturnTip_ = screen_.tip(screen_.find(hoodStrip_, kHoodReturn));
        if (hoodStrip_ >= 0) {
            for (const int button : screen_.children(hoodStrip_)) {
                const std::uint32_t id = screen_.id(button);
                const bool chooser = id == kUniversityChooser || id == kDowntownChooser || id == kVacationChooser || id == kShoppingChooser;
                if (chooser && screen_.visible(button)) {
                    hoodChoosers_[id].push_back(button);
                }
            }
        }
        close();
        // Without all three there is nothing more to set up.
        loaded_ = puck_ < 0 || live_ < 0 || options_ < 0 ? 2 : 1;
    } else if (loaded_ == 1) {
        loaded_ = 2;
        // The puck sits in the bottom left corner and the panels hang off it.
        screen_.move(puck_, 0, height_ - screen_.height(puck_));
        anchor(live_);
        anchor(petLive_);
        anchor(options_);
        anchor(buy_);
        anchor(build_);
        anchor(held_);
        buyPanel_.attach(screen_, buy_);
        buildPanel_.attach(screen_, build_);
        screen_.raise(puck_);
        // The clock and speed buttons, and the frame the live panel lays out. The rest (portrait,
        // influence and aspiration meters) isn't built yet.
        const int clock = screen_.find(live_, kClock), pause = screen_.find(live_, kPause);
        const int speeds = screen_.parent(screen_.find(live_, kNormal));
        clock_ = clock;
        speedButtons_ = {pause, screen_.find(live_, kNormal), screen_.find(live_, kHigh), screen_.find(live_, kUltra)};
        for (const int part : screen_.children(live_)) {
            screen_.setVisible(part, part == clock || part == pause || part == speeds);
        }
        panel_.attach(screen_, live_);
        seasons_.attach(screen_, screen_.find(live_, kSeasonIndicator));
        // The pets' panel the same way, its frame laid out by the pet panel.
        if (petLive_ >= 0) {
            petClock_ = screen_.find(petLive_, kClock);
            petSpeedButtons_ = {screen_.find(petLive_, kPause), screen_.find(petLive_, kNormal), screen_.find(petLive_, kHigh),
                                screen_.find(petLive_, kUltra)};
            const int petSpeeds = screen_.parent(petSpeedButtons_[1]);
            for (const int part : screen_.children(petLive_)) {
                screen_.setVisible(part, part == petSpeeds || screen_.id(part) == kSeasonIndicator);
            }
            petPanel_.attach(screen_, petLive_);
            petSeasons_.attach(screen_, screen_.find(petLive_, kSeasonIndicator));
            screen_.setVisible(screen_.find(petLive_, kPortraitHolder), false);
        }
        portraitWindows_ = portraitWindows(screen_);
        skewer_.attach(screen_, puck_);
        pauseFrame_.attach(screen_, width_, height_);
        businessPanel_.attach(screen_);
        placeBusinessPanel();
        queue_.attach(screen_);
        screen_.setVisible(screen_.find(live_, kPortraitHolder), false);
        // A household without pets shows the plain background.
        showPetsBackground(false);
        liveButton_ = screen_.find(puck_, kLiveMode);
        puckHoodType_ = -1;
        screen_.setChecked(liveButton_, true);
        // Exit Tutorial shares the Neighborhood button's place. It only shows in the tutorial.
        screen_.setVisible(screen_.find(options_, kExitTutorial), false);
        funds_ = child(screen_, puck_, kFunds);
        for (std::size_t i = 0; i < cameraButtons_.size(); ++i) {
            cameraButtons_[i] = child(screen_, puck_, kCameraButtons[i]);
        }
        wallMenu_ = child(screen_, puck_, kWallMenu);
        wallMenuFade_.attachPopup(screen_, wallMenu_);
        optionsMenu_.setMenu(options_, OptionsMenu::kNarrowLotButtons);
        gameOptions_.load(GameOptionsPanel::Place::Lot);
        graphicsOptions_.load(GraphicsOptionsPanel::Place::Lot);
        audioOptions_.load();
        cameraOptions_.load();
        gameTips_.load();
        credits_.load();
        setUpVersion();
    }
}

void LotUi::setSize(int width, int height) {
    const int down = height - height_;
    width_ = width;
    height_ = height;
    if (loaded_ < 2) {
        return;
    }
    for (const int panel : {puck_, live_, petLive_, options_, buy_, build_, held_}) {
        if (panel >= 0) {
            screen_.move(panel, screen_.x(panel), screen_.y(panel) + down);
        }
    }
    pauseFrame_.layout(width, height);
    placeBusinessPanel();
    if (version_ >= 0) {
        screen_.move(version_, width_ - screen_.width(version_) - kVersionInset, kVersionInset);
    }
}

void LotUi::placeBusinessPanel() {
    if (const int panel = businessPanel_.window(); panel >= 0) {
        screen_.move(panel, width_ - screen_.width(panel), 0);
    }
}

void LotUi::setUpVersion() {
    // The game shows its version here only with testingCheatsEnabled on as the puck is set up. Turning
    // it on later doesn't show it. Any build but a release shows it always.
    if (releaseBuild() && !testingCheats_) {
        return;
    }
    version_ = screen_.findTop(kVersionText);
    if (version_ < 0) {
        return;
    }
    // A release shows only its number, as each number is released from one commit. Other builds show
    // the commit too.
    std::string version = buildVersion();
    if (releaseBuild()) {
        version = version.substr(0, version.find('+'));
    }
    screen_.setText(version_, "v" + version);
    screen_.fitToText(version_);
    screen_.move(version_, width_ - screen_.width(version_) - kVersionInset, kVersionInset);
}

void LotUi::open() {
    while (loaded_ < 2) {
        load();
    }
    for (const int panel : {puck_, live_, version_}) {
        if (panel >= 0) {
            screen_.setVisible(panel, true);
        }
    }
    // The last lot's household goes. This one's comes with its simulation, and until then Live
    // can't be used.
    hasMembers_ = false;
    freeCameraHides_ = scriptsHide_ = playerHides_ = hidden_ = false;
    skewer_.setHidden(false);
    skewer_.setHousehold({});
    queue_.show({});
    showOptions(false);
}

void LotUi::close() {
    optionsMenu_.close();
    buyPanel_.grid().setDeletable({});
    buildPanel_.grid().setDeletable({});
    notifications_.clear(screen_);
    closeWallMenu();
    pauseFrame_.show(false);
    businessPanel_.enableBuildTools(false);
    businessPanel_.show(false);
    businessPanel_.forgetSims();
    endWholesale();
    businessPerks_.close(screen_);
    queue_.setVisible(false);
    for (const int panel : {puck_, live_, petLive_, options_, buy_, build_, held_, version_}) {
        if (panel >= 0) {
            screen_.setVisible(panel, false);
        }
    }
    // The skewer isn't in the puck, so hiding the puck leaves it up.
    hasMembers_ = false;
    skewer_.setHousehold({});
    // The date's meter is a window of its own too.
    dateMeter_.hide();
    dateWants_ = {};
    // The next lot's Sims can have the same object ids.
    panel_.forgetSim();
    panel_.closePopups();
    petPanel_.closeBio();
    showHoodPanel(false);
    closeCollectionWindows();
}

void LotUi::setNeighborhood(const std::string& name, const std::string& mainName) {
    if (hoodStrip_ < 0) {
        return;
    }
    // Return to %s names the main neighborhood.
    if (std::string tip = hoodReturnTip_; tip.find("%s") != std::string::npos) {
        screen_.setTip(screen_.find(hoodStrip_, kHoodReturn), tip.replace(tip.find("%s"), 2, mainName));
    }
    int picked = -1, smallest = -1;
    for (const std::uint32_t id : kHoodNames) {
        const int text = screen_.find(hoodStrip_, id);
        if (text < 0) {
            continue;
        }
        smallest = text;
        screen_.setText(text, name);
        screen_.fitToText(text);
        if (picked < 0 && screen_.width(text) <= kHoodNameWidest) {
            picked = text;
        }
    }
    if (picked < 0) {
        picked = smallest;
    }
    for (const std::uint32_t id : kHoodNames) {
        const int text = screen_.find(hoodStrip_, id);
        screen_.setVisible(text, text == picked);
    }
    if (picked < 0) {
        return;
    }
    screen_.resize(picked, std::max(screen_.width(picked), kHoodNameNarrowest), screen_.height(picked));
    const int background = screen_.find(hoodStrip_, kHoodBackground);
    screen_.resize(background, screen_.x(picked) + screen_.width(picked) + kHoodNameToEnd - screen_.x(background), screen_.height(background));
}

void LotUi::setChoosersWithoutPlus(const std::set<std::uint32_t>& choosers) {
    for (const auto& [id, versions] : hoodChoosers_) {
        if (versions.size() == 2) {
            screen_.setVisible(versions[0], choosers.contains(id));
            screen_.setVisible(versions[1], !choosers.contains(id));
        }
    }
}

// The panel shows while the options menu and the puck do, and it always opens with its strip closed.
void LotUi::showHoodPanel(bool show) {
    if (hoodPanel_ < 0) {
        return;
    }
    screen_.setVisible(hoodPanel_, show);
    screen_.setVisible(hoodButtonHolder_, true);
    showHoodStrip(false);
}

void LotUi::showHoodStrip(bool show) {
    screen_.setVisible(hoodStrip_, show);
    screen_.setTip(screen_.find(hoodButtonHolder_, kHoodButton), screen_.data().text(kUiText, show ? kHoodCloseTip : kHoodOpenTip));
}

void LotUi::hideForFreeCamera(bool hide) {
    freeCameraHides_ = hide;
    updateHidden();
}

void LotUi::hideForScripts(bool hide) {
    scriptsHide_ = hide;
    updateHidden();
}

void LotUi::togglePanels() {
    playerHides_ = !playerHides_;
    updateHidden();
}

void LotUi::updateHidden() {
    hidePanels(freeCameraHides_ || scriptsHide_ || playerHides_);
}

void LotUi::hidePanels(bool hide) {
    if (hide == hidden_) {
        return;
    }
    hidden_ = hide;
    skewer_.setHidden(hide);
    if (hide) {
        stripBeforeHide_ = hoodStrip_ >= 0 && screen_.visible(hoodStrip_);
        closeWallMenu();
        buyPanel_.grid().closeDescription();
        buildPanel_.grid().closeDescription();
        businessBeforeHide_ = businessPanel_.shown();
        businessPanel_.show(false);
        queue_.setVisible(false);
        for (const int panel : {puck_, live_, petLive_, options_, buy_, build_, held_, version_}) {
            if (panel >= 0) {
                screen_.setVisible(panel, false);
            }
        }
        showHoodPanel(false);
        return;
    }
    for (const int panel : {puck_, version_}) {
        if (panel >= 0) {
            screen_.setVisible(panel, true);
        }
    }
    showLivePanel(true);
    setMode(mode_);
    businessPanel_.show(businessBeforeHide_);
    if (stripBeforeHide_ && optionsShown()) {
        showHoodStrip(true);
    }
}

std::optional<std::array<int, 2>> LotUi::livePanelCorner() const {
    constexpr std::uint32_t kOpenPart = 0xA94E97EA;
    const int open = live_ >= 0 ? screen_.find(live_, kOpenPart) : -1;
    if (open < 0) {
        return std::nullopt;
    }
    return std::array<int, 2>{left(live_) + screen_.width(live_), top(open)};
}

int LotUi::left(int window) const {
    int x = 0;
    for (int w = window; w >= 0; w = screen_.parent(w)) {
        x += screen_.x(w);
    }
    return x;
}

int LotUi::top(int window) const {
    int y = 0;
    for (int w = window; w >= 0; w = screen_.parent(w)) {
        y += screen_.y(w);
    }
    return y;
}

void LotUi::anchor(int panel) {
    // The anchor is a direct or nested child. Its caption names the puck window it belongs on.
    auto find = [&](auto&& self, int window) -> int {
        for (const int c : screen_.children(window)) {
            const std::string& caption = screen_.text(c);
            if (caption.size() > 3 && caption.ends_with(":bl")) {
                return c;
            }
            if (const int found = self(self, c); found >= 0) {
                return found;
            }
        }
        return -1;
    };
    const int mark = find(find, panel);
    if (mark < 0) {
        return;
    }
    const std::string& caption = screen_.text(mark);
    const auto target = screen_.find(puck_, static_cast<std::uint32_t>(std::stoul(caption.substr(0, caption.size() - 3), nullptr, 16)));
    if (target < 0) {
        return;
    }
    screen_.move(panel, left(target) - (left(mark) - screen_.x(panel)), top(target) - (top(mark) - screen_.y(panel)));
}

LotUi::Action LotUi::modeKey(Mode mode) {
    // The Design dialog and the collections' windows hold the mouse, and the mode keys with it.
    if (designDialog_.isOpen() || collectionWindowOpen()) {
        return Action::None;
    }
    const std::uint32_t id = mode == Mode::Live ? kLiveMode : mode == Mode::Buy ? kBuyMode : mode == Mode::Build ? kBuildMode : kOptions;
    const int button = id == kLiveMode ? liveButton_ : screen_.find(puck_, id);
    if ((mode == Mode::Buy || mode == Mode::Build) && !buildBuyAllowed_) {
        return Action::None;
    }
    return button >= 0 ? clicked(button) : Action::None;
}

void LotUi::setLimits(const ts2::sim::BuildLimits& limits) {
    dormLimit_ = limits.dorm;
    buildPanel_.setLimits(limits.dorm, limits.apartment, limits.building);
}

// Set every frame, as the puck may not be loaded yet when the block starts.
void LotUi::allowBuildBuy(bool allowed) {
    buildBuyAllowed_ = allowed;
    screen_.setEnabled(child(screen_, puck_, kBuyMode), allowed);
    screen_.setEnabled(child(screen_, puck_, kBuildMode), allowed);
}

void LotUi::allowSaving(bool save, bool hoodOptions) {
    screen_.setEnabled(screen_.find(options_, kSave), save);
    // A small options panel lies over the neighborhood strip.
    const bool covered = optionsMenu_.smallOpen();
    if (covered && screen_.visible(hoodStrip_)) {
        showHoodStrip(false);
    }
    screen_.setEnabled(screen_.find(hoodButtonHolder_, kHoodButton), hoodOptions && !covered);
}

void LotUi::setMode(Mode mode) {
    const bool live = mode == Mode::Live;
    mode_ = mode;
    const bool shown = !hidden_;
    // The queue goes with the live panel.
    queue_.setVisible(live && shown);
    if (options_ < 0) {
        return;
    }
    screen_.setVisible(options_, mode == Mode::Options && shown);
    if (mode != Mode::Options) {
        optionsMenu_.close();
    }
    screen_.setVisible(buy_, mode == Mode::Buy && shown);
    if (mode != Mode::Buy) {
        buyPanel_.grid().closeDescription();
    }
    if (mode != Mode::Build) {
        buildPanel_.grid().closeDescription();
    }
    screen_.setVisible(build_, mode == Mode::Build && shown);
    if (mode == Mode::Buy) {
        buyPanel_.open();
    } else if (mode == Mode::Build) {
        buildPanel_.open();
    }
    showHoodPanel(mode == Mode::Options && puck_ >= 0 && screen_.visible(puck_));
    // With nobody in the household, Live can't be used: its button is disabled and the live panel
    // stays hidden.
    showLivePanel(live && hasMembers_ && shown);
    skewer_.setLiveMode(live);
    screen_.setChecked(screen_.find(puck_, kOptions), mode == Mode::Options);
    screen_.setChecked(child(screen_, puck_, kBuyMode), mode == Mode::Buy);
    screen_.setChecked(child(screen_, puck_, kBuildMode), mode == Mode::Build);
    screen_.setEnabled(liveButton_, hasMembers_);
    screen_.setChecked(liveButton_, live && hasMembers_);
    screen_.setEnabled(child(screen_, puck_, kBuyMode), buildBuyAllowed_);
    screen_.setEnabled(child(screen_, puck_, kBuildMode), buildBuyAllowed_);
}

void LotUi::endWholesale() {
    businessPanel_.endWholesale();
    buyPanel_.setWholesale(false);
    buildPanel_.setWholesale(false);
}

void LotUi::reopenMode() {
    if (buyOrBuild()) {
        buyPanel_.setWholesale(businessPanel_.wholesale());
        buildPanel_.setWholesale(businessPanel_.wholesale());
        setMode(mode_);
    }
}

// The puck's windows follow their neighborhood type conditions (wparam 0x030000f0, as
// "currentNeighborhoodtype=university" or "!=university"), as the game applies them when it loads the
// puck. Of the Live buttons, the one whose condition holds is the button in use, as the game drops
// the other from the puck.
void LotUi::showNeighborhoodType(std::int32_t type) {
    if (type == puckHoodType_ || puck_ < 0) {
        return;
    }
    puckHoodType_ = type;
    std::string_view name;
    switch (type) {
    case 1: name = "primary"; break;
    case 2: name = "university"; break;
    case 3: name = "downtown"; break;
    case 4: name = "suburb"; break;
    case 5:
    case 6:
    case 7: name = "vacation"; break;
    default: return;
    }
    const auto script = screen_.data().script(kScripts, kPuck);
    if (!script || script->empty()) {
        return;
    }
    constexpr std::string_view kCondition = "0x030000f0,string,currentneighborhoodtype";
    const auto lower = [](std::string_view text) {
        std::string out(text);
        std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    };
    // The loaded puck's windows are not in the script's order, so a script window is found by its id
    // and how many windows of that id come before it.
    const auto& children = screen_.children(puck_);
    const auto& scripted = script->front().children;
    std::map<std::uint32_t, int> seen;
    int live = -1;
    for (const auto& w : scripted) {
        const std::uint32_t id = w.number("id").value_or(0);
        int window = -1;
        for (int n = seen[id]++; const int c : children) {
            if (screen_.id(c) == id && n-- == 0) {
                window = c;
                break;
            }
        }
        if (window < 0) {
            continue;
        }
        std::optional<bool> holds;
        for (const auto& [key, value] : w.attributes) {
            const std::string text = lower(value);
            if (key != "wparam" || !text.starts_with(kCondition)) {
                continue;
            }
            const std::string_view rest = std::string_view(text).substr(kCondition.size());
            if (rest.starts_with("!=")) {
                holds = rest.substr(2) != name;
            } else if (rest.starts_with("=")) {
                holds = rest.substr(1) == name;
            }
        }
        if (holds) {
            screen_.setVisible(window, *holds);
        }
        if (id == kLiveMode && holds.value_or(true) && live < 0) {
            live = window;
        }
    }
    if (live >= 0 && live != liveButton_) {
        screen_.setEnabled(live, hasMembers_);
        screen_.setChecked(live, liveMode() && hasMembers_);
        liveButton_ = live;
    }
}

void LotUi::setFamily(bool family) {
    screen_.setEnabled(child(screen_, puck_, kAlbum), family);
}

// The Sims' live panel shows its background with the pets' branch while the skewer has one.
void LotUi::showPetsBackground(bool pets) {
    screen_.setVisible(screen_.find(live_, kPetsBackground), pets);
    screen_.setVisible(screen_.find(live_, kNoPetsBackground), !pets);
}

void LotUi::showLivePanel(bool show) {
    screen_.setVisible(live_, show && !petShown_);
    screen_.setVisible(petLive_, show && petShown_);
}

void LotUi::openWallMenu() {
    if (wallMenu_ < 0 || wallMenuFade_.shown()) {
        return;
    }
    for (int mode = 0; mode < kWallModes; ++mode) {
        screen_.setChecked(child(screen_, wallMenu_, static_cast<std::uint32_t>(mode + 1)), mode == wallMode_);
    }
    wallMenuFade_.show(true);
    screen_.setModalQuietly(wallMenu_);  // its fade plays the sounds
}

void LotUi::closeWallMenu() {
    if (wallMenu_ >= 0 && wallMenuFade_.shown()) {
        wallMenuFade_.show(false);
        screen_.setModal(-1);
    }
}

void LotUi::mouseMoved(int x, int y) {
    panel_.mouseMoved(x, y);
    petPanel_.mouseMoved(x, y);
    businessPanel_.mouseAt(x, y);
    dateMeter_.mouseAt(x, y);
    buyPanel_.grid().mouseAt(x, y);
    buyPanel_.collectionPage().mouseAt(x, y);
    buildPanel_.mouseAt(x, y);
    queue_.mouseAt(x, y);
    if (wallMenu_ < 0 || !wallMenuFade_.shown()) {
        return;
    }
    const int area = child(screen_, wallMenu_, kWallMenuArea);
    if (area < 0) {
        return;
    }
    const int x0 = left(area), y0 = top(area);
    if (x < x0 || y < y0 || x >= x0 + screen_.width(area) || y >= y0 + screen_.height(area)) {
        closeWallMenu();
    }
}

void LotUi::showWallMode(int mode) {
    if (puck_ < 0 || mode == wallMode_) {
        return;
    }
    wallMode_ = mode;
    for (int m = 0; m < kWallModes; ++m) {
        screen_.setVisible(child(screen_, puck_, kWallButtons + static_cast<std::uint32_t>(m)), m == mode);
    }
}

void LotUi::showStoreyLimits(bool canGoUp, bool canGoDown) {
    if (puck_ >= 0) {
        screen_.setEnabled(child(screen_, puck_, kFloorUp), canGoUp);
        screen_.setEnabled(child(screen_, puck_, kFloorDown), canGoDown);
    }
}

void LotUi::showCeilings(bool on) {
    if (puck_ >= 0) {
        screen_.setChecked(child(screen_, puck_, kToggleCeiling), on);
    }
}

LotUi::CameraButton LotUi::heldCameraButton() const {
    for (std::size_t i = 0; i < cameraButtons_.size(); ++i) {
        if (screen_.held(cameraButtons_[i])) {
            return static_cast<CameraButton>(i + 1);
        }
    }
    return CameraButton::None;
}

bool LotUi::changesView(int window) const {
    const int parent = screen_.parent(window);
    if (std::ranges::find(cameraButtons_, window) != cameraButtons_.end() || (wallMenu_ >= 0 && parent == wallMenu_)) {
        return true;
    }
    const std::uint32_t id = screen_.id(window);
    if (parent == puck_) {
        return (id >= kWallButtons && id < kWallButtons + kWallModes) || id == kFloorUp || id == kFloorDown || id == kToggleCeiling;
    }
    const SharedButtons* b = sharedButtons();
    return b != nullptr && window == screen_.find(mode_ == Mode::Buy ? buy_ : build_, id) && (id == b->dayNight || id == b->topDown || id == b->ceiling);
}

int LotUi::scriptWindow(std::uint32_t top, std::uint32_t id) const {
    // The main window is the puck. The live panel's parts are top windows of their own in the game.
    constexpr std::uint32_t kMainWindow = 0x480E8304;
    return screen_.find(top == kMainWindow ? puck_ : screen_.find(live_, top), id);
}

LotUi::Action LotUi::clicked(int window) {
    constexpr std::uint32_t kSellButton = 2;
    const std::uint32_t id = screen_.id(window);
    // The held object's panel is one button: a click sells the object, as Delete does.
    if (id == kSellButton && held_ >= 0 && screen_.visible(held_) && screen_.parent(screen_.parent(window)) == held_) {
        return Action::SellHeld;
    }
    if (const auto click = notifications_.clicked(screen_, window)) {
        if (click->close) {
            closedNotification_ = click->close;
            return Action::CloseNotification;
        }
        if (click->neighbor) {
            clickedNeighbor_ = *click->neighbor;
            return Action::CentreOnNeighbor;
        }
        if (click->objectType) {
            clickedObject_ = {click->object.value_or(0), *click->objectType};
            return Action::CentreOnObject;
        }
        return Action::None;
    }
    if (wallMenu_ >= 0 && screen_.parent(window) == wallMenu_) {
        if (id >= 1 && id <= static_cast<std::uint32_t>(kWallModes)) {
            pickedWallMode_ = static_cast<int>(id) - 1;
            closeWallMenu();
            return Action::WallMode;
        }
        return Action::None;
    }
    if (screen_.parent(window) == puck_) {
        if (id >= kWallButtons && id < kWallButtons + kWallModes) {
            openWallMenu();
            return Action::None;
        }
        if (id == kFloorUp) {
            return Action::FloorUp;
        }
        if (id == kFloorDown) {
            return Action::FloorDown;
        }
        if (id == kToggleCeiling) {
            return Action::ToggleCeiling;
        }
        if (id == kSnapshot) {
            return Action::Snapshot;
        }
        if (id == kAlbum) {
            return Action::StoryEditor;
        }
    }
    // Advanced Neighborhood Options opens and closes its strip. In the strip, Return goes back to the
    // neighborhood, asking to save first as the Neighborhood button does, Main Menu opens the
    // neighborhood chooser, and the University, Downtown, shopping district and vacation buttons
    // their choosers.
    if (id == kHoodButton && hoodButtonHolder_ >= 0 && screen_.parent(window) == hoodButtonHolder_) {
        showHoodStrip(!screen_.visible(hoodStrip_));
        return Action::None;
    }
    if (hoodStrip_ >= 0 && screen_.parent(window) == hoodStrip_) {
        switch (id) {
        case kHoodReturn: return Action::ReturnToNeighborhood;
        case kHoodMainMenu: return Action::MainMenu;
        case kUniversityChooser: return Action::CollegeChooser;
        case kDowntownChooser: return Action::DowntownChooser;
        case kShoppingChooser: return Action::ShoppingChooser;
        case kVacationChooser: return Action::VacationChooser;
        default: return Action::None;
        }
    }
    if (id == kOptions && screen_.parent(window) == puck_) {
        // As in the game, a second press stays there.
        if (optionsShown()) {
            return Action::None;
        }
        const bool wasLive = liveMode();
        showOptions(true);
        return wasLive ? Action::LeftLiveMode : Action::None;
    }
    // Buy and Build show their panels in the live panel's place.
    if ((id == kBuyMode || id == kBuildMode) && screen_.parent(window) == puck_) {
        const Mode mode = id == kBuyMode ? Mode::Buy : Mode::Build;
        if (mode == mode_) {
            return Action::None;
        }
        const bool wasLive = liveMode();
        setMode(mode);
        return wasLive ? Action::LeftLiveMode : Action::None;
    }
    // The hand button, while the hand holds a catalog item or another tool is in use, goes back to lifting.
    if (const SharedButtons* b = sharedButtons(); b != nullptr && window == screen_.find(mode_ == Mode::Buy ? buy_ : build_, id)) {
        if (id == b->hand && (buying_ || tool_ != Tool::Hand)) {
            return Action::HandTool;
        }
        if (id == b->design || id == b->eyedropper || id == b->sledgehammer) {
            return id == b->design ? Action::DesignTool : id == b->eyedropper ? Action::EyedropperTool : Action::SledgehammerTool;
        }
        if (id == b->dayNight) {
            return Action::DayNight;
        }
        if (id == b->topDown || id == b->ceiling) {
            return id == b->topDown ? Action::TopDownView : Action::CeilingView;
        }
        if (id == b->undo || id == b->redo) {
            return id == b->undo ? Action::Undo : Action::Redo;
        }
    }
    if (buyPanel_.clicked(window)) {
        // An object lifted by the bare hand stays.
        const bool letsGo = buying_ || (tool_ != Tool::Hand && tool_ != Tool::ForSale);
        return buyPanel_.takeListOpened() && letsGo ? Action::HandTool : Action::None;
    }
    if (buildPanel_.clicked(window)) {
        return Action::None;
    }
    if (optionsMenu_.backClicked(window)) {
        return Action::None;
    }
    if (graphicsOptions_.clicked(window)) {
        return graphicsOptions_.takeChanged() ? Action::GraphicsOptionChanged : Action::None;
    }
    if (audioOptions_.clicked(window)) {
        return audioOptions_.takeChanged() ? Action::AudioOptionChanged : Action::None;
    }
    if (credits_.clicked(window) || gameTips_.clicked(window)) {
        return Action::None;
    }
    if (cameraOptions_.clicked(window)) {
        return cameraOptions_.takeChanged() ? Action::CameraOptionChanged : Action::None;
    }
    if (gameOptions_.clicked(window)) {
        return gameOptions_.takeChanged() ? Action::GameOptionChanged : Action::None;
    }
    if (id == kLiveMode && screen_.parent(window) == puck_ && !liveMode() && hasMembers_) {
        setMode(Mode::Live);
        return Action::BackToLiveMode;
    }
    if (pauseFrame_.clicked(window)) {
        return Action::Resume;
    }
    if (businessPanel_.clicked(window)) {
        if (const auto neighbor = businessPanel_.takeClicked()) {
            clickedNeighbor_ = *neighbor;
            return Action::CentreOnNeighbor;
        }
        return Action::None;
    }
    if (testingCheats_ && ts2::platform::ctrlHeld() && dateMeter_.isAspiration(window)) {
        return Action::NewDateWants;
    }
    if (testingCheats_ && ts2::platform::ctrlHeld()) {
        if (const auto want = dateMeter_.wantAt(window)) {
            clickedWant_ = *want;
            return Action::FulfilDateWant;
        }
    }
    if (dateMeter_.clicked(window)) {
        return Action::None;
    }
    if (petShown_ && petPanel_.clicked(window)) {
        return Action::None;
    }
    if (testingCheats_ && !petShown_ && ts2::platform::ctrlHeld()) {
        if (const auto want = panel_.wantAt(window)) {
            clickedWant_ = *want;
            return Action::FulfilWant;
        }
    }
    const bool rewardsWereOpen = panel_.sub() == LivePanel::Sub::Rewards;
    if (!petShown_ && panel_.clicked(window)) {
        const bool rewardsOpen = panel_.sub() == LivePanel::Sub::Rewards;
        if (rewardsOpen != rewardsWereOpen) {
            rewardsPaused_ = false;
            return rewardsOpen ? Action::RewardsOpened : Action::RewardsClosed;
        }
        return Action::None;
    }
    if (const auto sim = skewer_.clicked(window)) {
        clickedSim_ = *sim;
        return Action::SelectSim;
    }
    if (id == kNeighborhood && optionsShown()) {
        return Action::Neighborhood;
    }
    if (id == kQuit && optionsShown()) {
        return Action::Quit;
    }
    if (id == kSave && optionsShown()) {
        return Action::Save;
    }
    switch (id) {
    case kPause: return Action::Pause;
    case kNormal: return Action::Normal;
    case kHigh: return Action::High;
    case kUltra: return Action::Ultra;
    default: return Action::None;
    }
}

void LotUi::showTracked(std::int16_t sim) {
    if (sim != tracked_) {
        trackedCard_ = 0;
        trackedCardLeft_ = false;
    }
    tracked_ = sim;
    skewer_.setTracked(sim);
    // The live panel's portrait has the star too, while its Sim is the one tracked.
    const bool star = sim != 0 && sim == portraitShown_;
    if (live_ >= 0 && starShown_ != star) {
        starShown_ = star;
        screen_.setVisible(screen_.find(screen_.find(shownPanel(), kPortraitHolder), kPanelStar), star);
    }
}

bool LotUi::portraitAt(int x, int y) {
    const int holder = live_ >= 0 ? screen_.find(shownPanel(), kPortraitHolder) : -1;
    if (holder < 0 || portraitShown_ <= 0) {
        return false;
    }
    for (int window = screen_.mouseWindow(x, y); window >= 0; window = screen_.parent(window)) {
        if (window == holder) {
            clickedSim_ = static_cast<std::int16_t>(portraitShown_);
            return true;
        }
    }
    return false;
}

LotUi::Action LotUi::rightClicked(int window, LotLife& life, bool ctrl) {
    if (ctrl) {
        for (const CatalogGrid* grid : {&buyPanel_.grid(), &buildPanel_.grid()}) {
            if (const auto guid = grid->itemAt(window)) {
                redrawPicture(*guid);
                return Action::None;
            }
        }
    }
    if (const auto want = panel_.wantAt(window)) {
        life.toggleHold(life.neighborId(life.selected()), want->index, want->fear);
    }
    if (const auto want = dateMeter_.wantAt(window)) {
        life.toggleHold(dateMeter_.partner(), want->index, want->fear);
        return Action::None;
    }
    if (const auto sim = skewer_.clicked(window)) {
        clickedSim_ = *sim;
        return Action::TrackSim;
    }
    if (const auto neighbor = businessPanel_.cardSim(window)) {
        if (const auto sim = life.simulation().world().neighborData(*neighbor, 0)) {
            clickedSim_ = *sim;
            return Action::TrackSim;
        }
    }
    return Action::None;
}

void LotUi::blinkClock(bool frozen) {
    const auto now = std::chrono::steady_clock::now();
    const bool flips = frozen && now - clockBlink_ >= kPauseBlink;
    const bool shown = !frozen || (flips ? !clockShown_ : clockShown_);
    if (shown == clockShown_) {
        return;
    }
    clockShown_ = shown;
    clockBlink_ = now;
    screen_.setVisible(clock_, shown);
    screen_.setVisible(petClock_, shown);
}

void LotUi::show(const std::string& clock, ts2::sim::Speed speed, bool paused, std::int32_t funds) {
    if (live_ < 0) {
        return;
    }
    screen_.setText(clock_, clock);
    screen_.setText(petClock_, clock);
    screen_.setText(funds_, fundsText(funds));
    using ts2::sim::Speed;
    // The chosen speed stays pressed while paused. The pause button flips every half second.
    const auto now = std::chrono::steady_clock::now();
    if (paused && (!wasPaused_ || now - pauseBlink_ >= kPauseBlink)) {
        pauseLit_ = !wasPaused_ || !pauseLit_;
        pauseBlink_ = now;
    }
    wasPaused_ = paused;
    for (const auto& buttons : {speedButtons_, petSpeedButtons_}) {
        screen_.setChecked(buttons[0], paused && pauseLit_);
        screen_.setChecked(buttons[1], speed == Speed::Normal);
        screen_.setChecked(buttons[2], speed == Speed::High);
        screen_.setChecked(buttons[3], speed == Speed::Ultra);
    }
    pauseFrame_.show(paused);
    // The game enables the pause sign in live mode only: not in the options menu, Buy or Build, nor
    // while the inventory and rewards panel holds the game paused.
    pauseFrame_.setEnabled(liveMode() && (petShown_ || panel_.sub() != LivePanel::Sub::Rewards));
    // Unpausing while the inventory and rewards panel has the game paused closes the panel.
    if (panel_.sub() == LivePanel::Sub::Rewards) {
        if (paused) {
            rewardsPaused_ = true;
        } else if (rewardsPaused_) {
            rewardsPaused_ = false;
            panel_.closeSub();
        }
    }
}

void LotUi::showNotifications(LotLife& life, double realSeconds) {
    notificationPortraits_.collect();
    notificationSmallPortraits_.collect();
    NotificationStack::Look look;
    look.portrait = [&](std::int16_t neighbor, int side) {
        return targetPicture(side == 0 ? notificationPortraits_ : notificationSmallPortraits_, life, neighbor);
    };
    look.objectPicture = [&](std::uint32_t guid, int side) { return objectPicture(life, guid, static_cast<std::uint32_t>(side)); };
    look.neighborName = [&](std::int16_t neighbor) {
        const auto name = life.neighborName(neighbor);
        if (!name) {
            return std::string();
        }
        return app::fullName(name->first, name->last);
    };
    look.objectName = [&](std::uint32_t guid) { return life.objectName(guid); };
    look.neighborOf = [&](std::int16_t object) { return life.neighborId(object); };
    look.typeOf = [&](std::int16_t object) {
        const auto* o = life.simulation().world().find(object);
        return o != nullptr ? o->definition.guid() : 0u;
    };
    auto& world = life.simulation().world();
    for (const std::int16_t id : notifications_.update(screen_, world.notifications(), realSeconds, life.paused(), look, std::max(businessPanelBottom(), dateMeter_.bottom()))) {
        world.hideNotification(id);
    }
}

std::optional<ts2::tga::Pixels> LotUi::messagePicture(LotLife& life, std::int16_t neighbor, std::uint32_t objectType) {
    constexpr std::uint32_t kSide = 40;
    const ts2::tga::Pixels* found = neighbor != 0 ? targetPicture(notificationSmallPortraits_, life, neighbor)
                                    : objectType != 0 ? objectPicture(life, objectType, kSide)
                                                      : nullptr;
    if (found == nullptr || found->width == 0 || found->height == 0) {
        return std::nullopt;
    }
    return found->width == kSide && found->height == kSide ? *found : ts2::content::scaled(*found, kSide, kSide);
}

void LotUi::closeClickedNotification(LotLife& life) {
    if (closedNotification_) {
        life.simulation().world().hideNotification(*closedNotification_);
        closedNotification_.reset();
    }
}

const ts2::tga::Pixels* LotUi::targetPicture(ts2::content::TargetPictures& pictures, LotLife& life, std::int16_t neighbor) {
    if (!pictures.known(neighbor)) {
        // A household Sim on the lot has its fresh portrait. Anyone else has its character file's,
        // read in the background (asked for again next frame while too many are loading), or an
        // NPC without one its object's own. A file without the portrait of the Sim's life stage gets
        // one drawn.
        const auto drawn = std::find_if(portraits_.begin(), portraits_.end(), [&](const auto& p) { return life.neighborId(p.first) == neighbor; });
        if (drawn != portraits_.end()) {
            pictures.make(neighbor, drawn->second);
        } else if (const auto remade = drawnPortraits_.find(neighbor); remade != drawnPortraits_.end() && remade->second) {
            pictures.make(neighbor, *remade->second);
        } else if (const auto file = life.neighborPortrait(neighbor)) {
            pictures.load(neighbor, file->file, file->instance);
        } else if (const auto npc = life.npcPortrait(neighbor)) {
            // A memory shows the NPC's whole portrait turned over left to right, as the game shows
            // the Grim Reaper's.
            pictures.make(neighbor, &pictures == &memoryPortraits_ ? ts2::content::mirrored(*npc) : *npc, false);
        } else if (const auto drawnHere = drawnPortraits_.find(neighbor); drawnHere != drawnPortraits_.end()) {
            pictures.make(neighbor, drawnHere->second.value_or(ts2::tga::Pixels{}));
        } else if (life.simulation().world().nextAfter(0, [&](const ts2::sim::SimObject& o) {
                       return o.isPerson() && life.simulation().world().neighborIdOf(o) == neighbor;
                   }) != nullptr || life.simulation().characterFile(neighbor) || life.isMadeHuman(neighbor)) {
            askPortrait(neighbor);  // looked for again once it is drawn
        } else {
            pictures.make(neighbor, {});
        }
    }
    return pictures.find(neighbor);
}

// What the wants panel shows for each want, as the game's want icon picks it: the portrait of the
// Sim it is aimed at, the picture of the object (career, badge) it is about, or else its icon (a
// category's own icon first), and its badge.
std::vector<WantsPanel::Want> LotUi::panelWants(LotLife& life, const std::vector<ts2::swaf::Want>& saved) {
    using ts2::content::WantArgument;
    std::vector<WantsPanel::Want> out;
    for (const auto& w : saved) {
        WantsPanel::Want p;
        p.guid = w.guid;
        p.argument = w.argument;
        p.held = (w.flags & kHeldWant) != 0;
        if (const auto* d = life.wantDefinition(w.guid)) {
            wantPopupTexts(life, w, *d, p);
            const auto kind = static_cast<WantArgument>(w.type);
            p.primaryIcon = d->primaryIcon;
            p.power = d->level == ts2::content::WantLevel::Power;
            p.influence = d->influence != 0;
            p.secondaryIcon = ts2::content::wantBadge(kind, w.argument, w.value, d->secondaryIcon);
            if (kind == WantArgument::Category) {
                if (const auto* category = life.wantCategory(static_cast<std::uint32_t>(w.argument))) {
                    p.primaryIcon = category->primaryIcon != 0 ? category->primaryIcon : p.primaryIcon;
                    p.secondaryIcon = category->secondaryIcon != 0 ? category->secondaryIcon : p.secondaryIcon;
                }
            } else if (kind == WantArgument::Sim && w.argument >= 1 && w.argument <= INT16_MAX && life.knowsNeighbor(static_cast<std::int16_t>(w.argument))) {
                p.hasTarget = true;
                p.targetPicture = targetPicture(targets_, life, static_cast<std::int16_t>(w.argument));
                p.popupTargetPicture = targetPicture(wantPopupPortraits_, life, static_cast<std::int16_t>(w.argument));
            } else if (kind == WantArgument::Object || kind == WantArgument::Career || kind == WantArgument::Badge) {
                if (const auto* picture = sharpObjectPicture(life, static_cast<std::uint32_t>(w.argument), kWantIconSize)) {
                    p.hasTarget = true;
                    p.targetPicture = picture;
                    p.popupTargetPicture = sharpObjectPicture(life, static_cast<std::uint32_t>(w.argument), kWantPopupPictureSize);
                }
            }
        }
        out.push_back(p);
    }
    return out;
}

// A want's name, as the game's want text builder makes it: from the want's string
// set (row 1, or 2 for a female Sim, with the target, $Value and $Money put in, a skill want's skill and
// level, a career want's track, job title and level, and row 3 when there is no target, nothing to put in
// or a token not put in yet). A badge want is named by the badge itself.
std::string LotUi::wantName(LotLife& life, const ts2::swaf::Want& w, const ts2::content::WantDefinition& d) {
    using ts2::content::WantArgument;
    const std::uint32_t texts = ts2::hash::groupId("Wants");
    auto row = [&](std::uint32_t n) { return screen_.data().text(texts, d.stringSet << 16 | n); };
    // Row 1 about an object or a category of them. A category's string set has its own number: row 1 is
    // its name with the article ("a Painting") and row 2 its plural.
    auto aboutObject = [&](std::uint32_t category, const std::string& object) {
        auto typeName = [&](std::uint32_t n) { return category != 0 ? screen_.data().text(texts, category << 16 | n) : std::string(); };
        return ts2::content::nameWithObject(row(1), typeName(1), typeName(2), object);
    };
    using ts2::content::replaceToken;
    constexpr std::uint32_t kLiveText = 0x7F96C284;
    std::string name;
    const auto kind = static_cast<WantArgument>(w.type);
    // $Value is the want's value times its definition's multiplier.
    const std::string valueText = ts2::content::groupedNumber(std::int64_t{w.value} * d.integerMultiplier);
    // $Money is the same as an amount of simoleons.
    auto withValue = [&](std::string text) {
        return replaceToken(replaceToken(std::move(text), "$Value", valueText), "$Money", ts2::content::moneyText(std::int64_t{w.value} * d.integerMultiplier));
    };
    if (kind == WantArgument::Sim && w.argument >= 1 && w.argument <= INT16_MAX) {
        if (const auto neighbor = life.neighborName(static_cast<std::int16_t>(w.argument))) {
            name = row(neighbor->female ? 2 : 1);
            name = name.empty() ? row(1) : name;
            name = withValue(replaceToken(name, "$Neighbor", neighbor->first));
        }
    } else if (kind == WantArgument::Object) {
        const auto guid = static_cast<std::uint32_t>(w.argument);
        const auto* type = life.simulation().code().objectType(guid);
        name = withValue(aboutObject(type != nullptr ? type->definition.field(ts2::objd::field::kWantCategory) : 0, life.objectName(guid)));
    } else if (kind == WantArgument::Category && w.argument >= 1 && w.argument <= UINT16_MAX) {
        // A category without a name of its own leaves row 3.
        const auto category = static_cast<std::uint32_t>(w.argument);
        name = screen_.data().text(texts, category << 16 | 1).empty() ? std::string() : withValue(aboutObject(category, {}));
    } else if (kind == WantArgument::Career && life.knowsNeighbor(static_cast<std::int16_t>(w.id))) {
        // The career object the argument names and the level the value holds. The job title is line
        // level x 2 of the career's job titles (string table 0x93), 20 lines on for a want of a
        // female Sim (person data 0x41), whose titles follow the male ones.
        constexpr std::uint16_t kJobTitles = 0x93;
        constexpr int kFemaleTitles = 20;
        auto& simulation = life.simulation();
        if (const auto* career = simulation.code().objectType(static_cast<std::uint32_t>(w.argument))) {
            const bool female = simulation.world().neighborPersonValue(static_cast<std::int16_t>(w.id), ts2::sim::kGenderPersonData) != 0;
            const int line = w.value * 2 + (female ? kFemaleTitles : 0);
            const std::string title = line >= 1 ? simulation.code().string(career->group, kJobTitles, static_cast<std::size_t>(line - 1)).value_or("") : "";
            name = replaceToken(row(1), "$CareerTrack", life.objectName(static_cast<std::uint32_t>(w.argument)));
            name = replaceToken(replaceToken(name, "$JobTitle", title), "$Level", ts2::content::groupedNumber(w.value));
        }
    } else if (kind == WantArgument::Skill) {
        // An argument that is no skill leaves row 3.
        constexpr std::uint32_t kSkillNames = 0x88;
        const std::uint32_t line = ts2::content::skillNameLine(w.argument);
        const std::string skill = line != 0 ? screen_.data().text(kLiveText, kSkillNames << 16 | line) : std::string();
        if (!skill.empty()) {
            name = replaceToken(replaceToken(row(1), "$Skill", skill), "$Level", ts2::content::groupedNumber(w.value));
        }
    } else if (kind == WantArgument::Badge) {
        // The badge object's catalog text has a line for each level.
        constexpr std::uint16_t kCatalogTexts = 0x7D0;
        auto& code = life.simulation().code();
        const auto* badge = code.objectType(static_cast<std::uint32_t>(w.argument));
        if (badge != nullptr && w.value >= 1) {
            name = code.catalogString(badge->group, kCatalogTexts, static_cast<std::size_t>(w.value - 1)).value_or("");
        }
    } else if (kind == WantArgument::None) {
        // Row 1 only when it has a value to put in.
        const std::string plain = row(1), filled = withValue(plain);
        name = filled != plain ? filled : std::string();
    }
    if (name.empty() || name.find('$') != std::string::npos) {
        name = row(3);
        name = name.empty() ? row(1) : name;
    }
    return name;
}

ts2::sim::WantText LotUi::wantText(LotLife& life, const ts2::swaf::Want& want) {
    const auto* definition = life.wantDefinition(want.guid);
    if (definition == nullptr) {
        return {};
    }
    return {wantName(life, want, *definition), screen_.data().text(ts2::hash::groupId("Wants"), definition->stringSet << 16 | 4)};
}

void LotUi::wantPopupTexts(LotLife& life, const ts2::swaf::Want& w, const ts2::content::WantDefinition& d, WantsPanel::Want& p) {
    constexpr std::uint32_t kLiveText = 0x7F96C284;
    auto [name, description] = wantText(life, w);
    // The values: entries 0xB "Aspiration Value" and 8 "Influence Value" of Live text table 0x9F.
    constexpr std::uint32_t kValues = 0x9F;
    auto value = [&](std::uint32_t label, std::int32_t v) {
        return "\n" + screen_.data().text(kLiveText, kValues << 16 | label) + (v < 0 ? " " : " +") + ts2::content::groupedNumber(v);
    };
    // Wants saved before version 6 have no aspiration value and those before version 9 no influence.
    // The game takes them from the want's score and influence.
    const std::int32_t aspiration = w.tail.size() > 1 ? w.tail[1] : d.score;
    const std::int32_t influence = w.tail.size() > 2 ? w.tail[2] : d.influence;
    p.tip = wantTip(screen_.data(), name, aspiration, influence);
    // (Rows 0xB and 8, counted from 0.)
    if (aspiration != 0) {
        name += value(0xC, aspiration);
    }
    if (influence != 0) {
        name += value(0x9, influence);
    }
    p.popupName = std::move(name);
    p.description = std::move(description);
}

std::optional<ts2::tga::Pixels> LotUi::ownImage(LotLife& life, std::uint32_t guid) {
    auto& code = life.simulation().code();
    const auto* type = code.objectType(guid);
    return type != nullptr ? code.image(type->group, pictureInstance(type->definition), kLargestImageSide) : std::nullopt;
}

std::optional<ts2::tga::Pixels> LotUi::objectImage(LotLife& life, std::uint32_t guid, std::uint32_t named) {
    // The game's thumbnail service: image (the one named, else OBJD field 0x32, else the model's
    // index, else 1) of the object's group. Objects without that image are rendered in 3D and
    // cached, filed by the object's model name (list 0x85 entry at the named index, else at the
    // model index, the 32-bit value in fields 0x48 and 0x49). Those the cache lacks are drawn here.
    constexpr std::uint16_t kModelNames = 0x85;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(guid);
    if (type == nullptr) {
        return std::nullopt;
    }
    const auto& d = type->definition;
    const std::uint32_t model = modelIndex(d);
    const std::uint32_t instance = named != 0 ? named : pictureInstance(d);
    auto image = code.image(type->group, instance, kLargestImageSide);
    if (image) {
        return image;
    }
    if (!objectThumbnails_) {
        objectThumbnails_.emplace(objectThumbnailsFile_);
    }
    const auto name = code.dataName(type->group, kModelNames, model);
    if (named != 0) {
        const auto namedModel = code.dataName(type->group, kModelNames, named);
        if (!namedModel) {
            return std::nullopt;
        }
        // A named picture of the object's own model is drawn as the unnamed one is. Another model,
        // as a part-eaten pizza slice's, is drawn and cached under its own name.
        const auto key = ts2::content::ObjectThumbnails::key(type->group, *namedModel);
        if (!name || !key || key != ts2::content::ObjectThumbnails::key(type->group, *name)) {
            if (!key) {
                return objectThumbnails_->picture(type->group, *namedModel, kLargestImageSide);
            }
            if (const auto drawn = drawnModels_.find({type->group, *key}); drawn != drawnModels_.end()) {
                return drawn->second;
            }
            image = objectThumbnails_->picture(type->group, *namedModel, kLargestImageSide);
            if (!image) {
                modelsToDraw_.try_emplace({type->group, *key}, PictureToDraw{guid, named, {}, {}, {}, type->group, *key});
            }
            return image;
        }
    }
    // A picture drawn this run is newer than the cache's, and one asked to be drawn again skips it.
    if (const auto drawn = drawnPictures_.find(guid); drawn != drawnPictures_.end()) {
        return drawn->second;
    }
    if (name && !redraw_.contains(guid)) {
        image = objectThumbnails_->picture(type->group, *name, kLargestImageSide);
    }
    // The game draws the picture of an object that has neither, and keeps it in the cache.
    if (!image) {
        const auto key = name ? ts2::content::ObjectThumbnails::key(type->group, *name) : std::nullopt;
        picturesToDraw_.try_emplace(guid, PictureToDraw{guid, 0, {}, {}, {}, type->group, key.value_or(0)});
    }
    return image;
}

void LotUi::refreshWantPictures() {
    wantsPending_ = dateWants_.pending = true;
    panel_.refreshWants();
    dateMeter_.wants().refresh();
}

void LotUi::redrawPicture(std::uint32_t guid) {
    drawnPictures_.erase(guid);
    std::erase_if(objectPictures_, [&](const auto& entry) { return std::get<0>(entry.first) == guid; });
    refreshWantPictures();
    redraw_.insert(guid);
}

std::optional<LotUi::PictureToDraw> LotUi::pictureToDraw() {
    if (previewToDraw_) {
        return std::exchange(previewToDraw_, std::nullopt);
    }
    if (!picturesToDraw_.empty()) {
        auto asked = std::move(picturesToDraw_.begin()->second);
        picturesToDraw_.erase(picturesToDraw_.begin());
        return asked;
    }
    if (!modelsToDraw_.empty()) {
        auto asked = std::move(modelsToDraw_.begin()->second);
        modelsToDraw_.erase(modelsToDraw_.begin());
        return asked;
    }
    if (!coloursToDraw_.empty()) {
        auto asked = std::move(coloursToDraw_.begin()->second);
        coloursToDraw_.erase(coloursToDraw_.begin());
        return asked;
    }
    if (platformCategoryOpen() && !platformsToDraw_.empty()) {
        PictureToDraw asked;
        asked.platform = *platformsToDraw_.begin();
        platformsToDraw_.erase(platformsToDraw_.begin());
        return asked;
    }
    if (roofTypesOpen() && !dormersToDraw_.empty()) {
        PictureToDraw asked;
        asked.dormer = dormersToDraw_.begin()->first;
        asked.model = std::move(dormersToDraw_.begin()->second);
        dormersToDraw_.erase(dormersToDraw_.begin());
        return asked;
    }
    if (awningsOpen() && !awningsToDraw_.empty()) {
        PictureToDraw asked;
        asked.awning = awningsToDraw_.begin()->first;
        asked.model = std::move(awningsToDraw_.begin()->second);
        awningsToDraw_.erase(awningsToDraw_.begin());
        return asked;
    }
    return std::nullopt;
}

void LotUi::setDrawnPicture(const PictureToDraw& asked, std::optional<ts2::tga::Pixels> picture) {
    if (asked.preview) {
        if (picture && previewGrid_ != nullptr) {
            previewPicture_ = fitted(*picture, kDescriptionPictureSide, kDescriptionPictureSide);
            previewGrid_->showDescriptionPicture(&*previewPicture_);
        }
        return;
    }
    if (asked.awning) {
        const auto kind = std::ranges::find_if(awningKinds_, [&](const auto& k) { return k.first.id == *asked.awning; });
        if (picture && kind != awningKinds_.end()) {
            setItemPicture(kind->second, *picture);
            if (!coveringPictures_) {
                coveringPictures_.emplace(coveringThumbnailsFile_);
            }
            coveringPictures_->storeAwning(*asked.awning, *picture);
        }
        return;
    }
    if (asked.dormer) {
        const auto kind = std::ranges::find_if(roofKinds_, [&](const auto& k) { return k.first.style == *asked.dormer; });
        if (picture && kind != roofKinds_.end()) {
            setItemPicture(kind->second, *picture);
            if (!coveringPictures_) {
                coveringPictures_.emplace(coveringThumbnailsFile_);
            }
            coveringPictures_->storeDormer(*asked.dormer, *picture);
        }
        return;
    }
    if (asked.platform) {
        const auto kind = std::ranges::find_if(platformKinds_, [&](const auto& k) { return k.first.key == *asked.platform; });
        if (picture && kind != platformKinds_.end()) {
            setItemPicture(kind->second, *picture);
            if (!coveringPictures_) {
                coveringPictures_.emplace(coveringThumbnailsFile_);
            }
            coveringPictures_->storePlatform(*asked.platform, *picture);
        }
        return;
    }
    // Its sizes made before it was drawn are made again.
    if (asked.guid != 0 && asked.named != 0) {
        if (picture && objectThumbnails_) {
            objectThumbnails_->store(asked.group, asked.key, *picture);
        }
        drawnModels_[{asked.group, asked.key}] = std::move(picture);
        std::erase_if(objectPictures_, [](const auto& entry) { return std::get<2>(entry.first) != 0; });
        heldFilled_ = 0;
        refreshWantPictures();
        return;
    }
    if (asked.guid != 0) {
        redraw_.erase(asked.guid);
        if (picture && asked.key != 0 && objectThumbnails_) {
            objectThumbnails_->store(asked.group, asked.key, *picture);
        }
        drawnPictures_[asked.guid] = std::move(picture);
        std::erase_if(objectPictures_, [&](const auto& entry) { return std::get<0>(entry.first) == asked.guid; });
        drawnNow_.insert(asked.guid);
        // The held object's panel, the inventory's offer and the wants are filled again with the picture.
        heldFilled_ = 0;
        refreshWantPictures();
        offerStale_ = offerStale_ || asked.guid == offered_;
        return;
    }
    if (picture && colourThumbnails_) {
        colourThumbnails_->store(asked.group, asked.key, *picture);
    }
    drawnColours_[{asked.group, asked.key}] = std::move(picture);
    std::erase_if(colourPictures_, [&](const auto& entry) {
        return std::get<0>(entry.first) == asked.group && std::get<1>(entry.first) == asked.key;
    });
    coloursDrawn_ = true;
}

const ts2::tga::Pixels* LotUi::objectPicture(LotLife& life, std::uint32_t guid, std::uint32_t width, std::uint32_t height,
                                             std::uint32_t named) {
    height = height == 0 ? width : height;
    const std::uint32_t key = width << 16 | height;
    auto it = objectPictures_.find({guid, key, named});
    if (it == objectPictures_.end()) {
        std::optional<ts2::tga::Pixels> picture;
        if (const auto image = objectImage(life, guid, named)) {
            picture = ts2::content::thumbnailFit(*image, width, height);
            if (const auto sharp = ts2::ui::sharperFit(*image, width, height, screen_.uiSize())) {
                objectPictures_.insert_or_assign(std::tuple{guid, key | kSharpKey, named}, sharp);
            }
        }
        it = objectPictures_.emplace(std::tuple{guid, key, named}, std::move(picture)).first;
    }
    return it->second ? &*it->second : nullptr;
}

const ts2::tga::Pixels* LotUi::characterObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t size) {
    const auto key = std::pair{guid, static_cast<int>(std::lround(screen_.uiSize() * 100))};
    auto it = characterPictures_.find(key);
    if (it == characterPictures_.end()) {
        const auto portrait = life.characterObjectPortrait(guid);
        it = characterPictures_.emplace(key, portrait ? ts2::content::targetPicture(*portrait, size, screen_.uiSize()) : std::nullopt).first;
    }
    return it->second ? &*it->second : objectPicture(life, guid, size);
}

const ts2::tga::Pixels* LotUi::sharpObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t width, std::uint32_t height) {
    const ts2::tga::Pixels* usual = objectPicture(life, guid, width, height);
    height = height == 0 ? width : height;
    const auto it = objectPictures_.find({guid, (width << 16 | height) | kSharpKey, 0});
    return it != objectPictures_.end() && it->second ? &*it->second : usual;
}

// Balloons turn on the thumbnail service's scaling, so their pictures fill the 128 pixels whatever their size.
std::optional<ts2::tga::Pixels> LotUi::balloonObjectPicture(LotLife& life, std::uint32_t guid, std::uint32_t index) {
    const auto image = objectImage(life, guid, index);
    return image ? std::optional(ts2::content::scaled(*image, kBalloonPictureSide, kBalloonPictureSide)) : std::nullopt;
}

std::optional<ts2::tga::Pixels> LotUi::balloonMemoryPicture(LotLife& life, std::uint32_t guid) {
    constexpr std::uint16_t kMemoryType = 0x0F;
    constexpr std::uint32_t kPicture = 1, kMaxPictureSide = 256;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(guid);
    if (type == nullptr || type->definition.field(ts2::objd::field::kType) != kMemoryType) {
        return std::nullopt;
    }
    const auto image = code.image(type->group, kPicture, kMaxPictureSide);
    return image ? std::optional(ts2::content::scaled(*image, kBalloonPictureSide, kBalloonPictureSide)) : std::nullopt;
}

LotUi::BalloonWant LotUi::balloonWant(LotLife& life, const ts2::swaf::Want& want) {
    using ts2::content::WantArgument;
    constexpr std::uint32_t kImages = 0x499DB772;
    const auto shown = panelWants(life, {want});
    if (shown.empty()) {
        return {};
    }
    const WantsPanel::Want& p = shown.front();
    BalloonWant out;
    const auto kind = static_cast<WantArgument>(want.type);
    if (kind == WantArgument::Sim && p.hasTarget) {
        out.neighbor = static_cast<std::int16_t>(want.argument);
        const auto* neighbor = life.simulation().world().neighbor(out.neighbor);
        out.name = std::format("BalloonEffectThumbnail_WantFear_0x{:08x}", neighbor != nullptr ? neighbor->guid : 0);
    } else if (p.hasTarget) {
        const auto guid = static_cast<std::uint32_t>(want.argument);
        if (const auto image = objectImage(life, guid, 0)) {
            out.picture = ts2::content::scaled(*image, kBalloonPictureSide, kBalloonPictureSide);
        }
        out.name = std::format("BalloonEffectThumbnail_WantFear_0x{:08x}", guid);
    } else {
        if (const auto image = screen_.data().image(kImages, p.primaryIcon)) {
            out.picture = ts2::content::scaled(*image, kBalloonPictureSide, kBalloonPictureSide);
        }
        out.name = std::format("BalloonEffectThumbnail_WantFear_0x{:08x}_0x{:08x}", kImages, p.primaryIcon);
    }
    if (const auto badge = screen_.data().image(kImages, p.secondaryIcon)) {
        out.badge = *badge;
        out.name += std::format("_0x{:08x}_0x{:08x}", kImages, p.secondaryIcon);
    }
    return out;
}

std::optional<ts2::tga::Pixels> LotUi::balloonPortrait(LotLife& life, std::int16_t neighbor) {
    constexpr std::uint32_t kImages = 0x499DB772, kBalloonShape = 0x4BBD01B6;
    const auto* picture = targetPicture(balloonPortraits_, life, neighbor);
    if (picture == nullptr) {
        return std::nullopt;
    }
    if (!balloonShape_) {
        balloonShape_ = screen_.data().image(kImages, kBalloonShape).value_or(ts2::tga::Pixels{});
    }
    return ts2::content::fadedToShape(*picture, *balloonShape_);
}

const ts2::tga::Pixels* LotUi::careerIcon(LotLife& life, std::uint32_t guid) {
    // A career reward names its career (OBJD fields 0x34 and 0x35, its GUID). The icon is the
    // career's picture 5.
    constexpr std::size_t kCareerLow = 0x34, kCareerHigh = 0x35;
    constexpr std::uint32_t kIconPicture = 5, kMaxPictureSide = 256;
    auto it = careerIcons_.find(guid);
    if (it == careerIcons_.end()) {
        std::optional<ts2::tga::Pixels> picture;
        auto& code = life.simulation().code();
        if (const auto* reward = code.objectType(guid)) {
            const std::uint32_t careerGuid = static_cast<std::uint32_t>(reward->definition.field(kCareerLow)) |
                                             static_cast<std::uint32_t>(reward->definition.field(kCareerHigh)) << 16;
            const auto* career = careerGuid != 0 ? code.objectType(careerGuid) : nullptr;
            if (career != nullptr) {
                if (auto image = code.image(career->group, kIconPicture, kMaxPictureSide)) {
                    picture = fitted(*image, kCareerIconSide, kCareerIconSide);
                }
            }
        }
        it = careerIcons_.emplace(guid, std::move(picture)).first;
    }
    return it->second ? &*it->second : nullptr;
}

std::string LotUi::catalogRatings(const ts2::objd::ObjectDefinition& d) {
    // A rating's text (UI text table 0xA0 or Live text table 0x82, by row) and where its value comes
    // from: an object data field, or one bit of a field (the line shows when the bit is set).
    struct Rating {
        std::uint32_t text;
        std::size_t field;
        std::uint16_t bit;  // 0: the field's value itself
    };
    constexpr std::uint32_t kLiveText = 0x7F96C284;
    constexpr std::uint32_t kRatings = 0xA0, kPets = 0x82, kPanelText = 0x91, kRewardNote = 0x23;
    auto row = [](std::uint32_t table, std::uint32_t n) { return table << 16 | (n + 1); };
    // In the game's order: the needs (hunger to fun, OBJD 0x52-0x57), the pets' scratch and chew
    // (0x67, 0x68), environment (0x58), the skills and cleaning (OBJD 0x59 bits) and who can use it
    // (OBJD 0x11 bits).
    static constexpr Rating kList[] = {
        {0, 0x52, 0},  {1, 0x53, 0},  {2, 0x54, 0},  {3, 0x55, 0},  {4, 0x56, 0},  {5, 0x57, 0},
        {0x22, 0x67, 0}, {0x24, 0x68, 0}, {6, 0x58, 0},
        {7, 0x59, 0x01},  {8, 0x59, 0x02},  {9, 0x59, 0x04},  {0xA, 0x59, 0x08}, {0xB, 0x59, 0x10}, {0xC, 0x59, 0x20}, {0xD, 0x59, 0x40},
        {0x10, 0x11, 0x01}, {0xF, 0x11, 0x02}, {0xE, 0x11, 0x04}, {0x11, 0x11, 0x08}, {0x12, 0x11, 0x10}, {0x13, 0x11, 0x20},
        {0x14, 0x59, 0x80},
    };
    std::string out;
    for (const auto& r : kList) {
        const auto raw = d.field(r.field);
        const int value = r.bit != 0 ? ((raw & r.bit) != 0 ? 1 : 0) : static_cast<std::int16_t>(raw);
        if (value == 0) {
            continue;
        }
        // The pets' two lines are a label with the value after it. The others are a format with
        // the value in place of %d, or none.
        const bool pet = r.field == 0x67 || r.field == 0x68;
        std::string line = screen_.data().text(pet ? kLiveText : kUiText, row(pet ? kPets : kRatings, r.text));
        if (pet) {
            line += ": " + std::to_string(value) + " ";
        } else if (const auto at = line.find("%d"); at != std::string::npos) {
            line.replace(at, 2, std::to_string(value));
        }
        out += line + "\n";
    }
    // Aspiration rewards (function sort 0x400) add a warning after a blank line.
    if ((d.field(kRewardKind) & kAspirationReward) != 0) {
        if (!out.empty()) {
            out += "\n";
        }
        out += screen_.data().text(kLiveText, row(kPanelText, kRewardNote));
    }
    return out;
}

namespace {

// A part of a multi-tile object, not its master.
bool isPart(const ts2::sim::ObjectType& type) {
    return type.definition.field(ts2::objd::field::kMultiTileMasterId) != 0 && type.definition.field(ts2::objd::field::kMultiTileSubIndex) != 0xFFFF;
}

} // namespace

void LotUi::showCatalogs(LotLife& life) {
    // Buy's sort fields are those of BuySorts. Build's: build type (0x45) and build subsort (0x4A).
    // An item with field 0x10 set is listed only when its GUID is in a list not known yet.
    constexpr std::size_t kRooms = 0x27, kFunctions = 0x28, kSubsort = 0x5E, kCommunities = 0x64, kBuildType = 0x45, kBuildSubsort = 0x4A,
                          kListedField = 0x10, kHiddenLotTypes = 0x69;
    auto& code = life.simulation().code();
    const std::uint8_t lotType = life.simulation().world().lotType();
    if (mode_ == Mode::Buy && (!buyPanel_.hasCatalog() || buyCatalogLot_ != lotType)) {
        buyCatalogLot_ = lotType;
        // Parts of larger objects aren't listed, even those with sort fields of their own.
        std::vector<BuyPanel::Entry> entries;
        for (const std::uint32_t guid : code.objectTypeGuids()) {
            const auto* type = code.objectType(guid);
            if (type == nullptr || isPart(*type) || deletedTypes_.contains(guid)) {
                continue;
            }
            const auto& d = type->definition;
            const ts2::sim::BuySorts sorts{d.field(kRooms), d.field(kFunctions), d.field(kSubsort), d.field(kCommunities)};
            if ((sorts.rooms != 0 || sorts.communities != 0) && d.field(kListedField) == 0 && !ts2::sim::hiddenOnLot(d.field(kHiddenLotTypes), lotType)) {
                entries.push_back({guid, sorts, d.field(ts2::objd::field::kPrice)});
            }
        }
        // Cheapest first, as the game lists. Items of the same price may come in another order than the game's.
        std::stable_sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.price < b.price; });
        buyPanel_.setCatalog(std::move(entries), ts2::sim::sortsByCommunity(lotType));
    }
    if (mode_ == Mode::Buy) {
        listCollections(life);
    }
    if (mode_ == Mode::Build && (!buildPanel_.hasCatalog() || buildCatalogLot_ != lotType)) {
        buildCatalogLot_ = lotType;
        std::vector<std::pair<int, BuildPanel::Entry>> priced;
        for (const std::uint32_t guid : code.objectTypeGuids()) {
            const auto* type = code.objectType(guid);
            if (type == nullptr || isPart(*type) || deletedTypes_.contains(guid)) {
                continue;
            }
            const auto& d = type->definition;
            if (d.field(kBuildType) != 0 && d.field(kListedField) == 0 && !ts2::sim::hiddenOnLot(d.field(kHiddenLotTypes), lotType)) {
                priced.push_back({d.field(ts2::objd::field::kPrice), {guid, d.field(kBuildType), d.field(kBuildSubsort)}});
            }
        }
        // Cheapest first, as the game lists.
        std::stable_sort(priced.begin(), priced.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<BuildPanel::Entry> entries;
        for (const auto& [price, entry] : priced) {
            entries.push_back(entry);
        }
        buildPanel_.setCatalog(std::move(entries));
    }
    // Each is read once, so an install without them doesn't read every package again each frame.
    // Fireplaces are read in either mode, as Buy mode's eyedropper opens Build mode on one.
    if (!fireplacesLoaded_ && !products_.empty()) {
        fireplacesLoaded_ = true;
        loadFireplaces(code);
    }
    if (mode_ == Mode::Build && !staircasesLoaded_ && !products_.empty()) {
        staircasesLoaded_ = true;
        loadStaircases(code);
    }
    if (mode_ == Mode::Build && !wallToolsLoaded_ && !buildPanel_.hasTools() && !products_.empty()) {
        wallToolsLoaded_ = true;
        loadWallTools();
    }
    // Buy mode's eyedropper names floors and walls too, and its collections list some.
    const bool coveringsWanted = mode_ == Mode::Build || (mode_ == Mode::Buy && (tool_ == Tool::Eyedropper || (buyPanel_.collectionsOpen() && collections_)));
    if (coveringsWanted && !coveringsLoaded_ && !buildPanel_.hasCoverings() && !install_.empty()) {
        coveringsLoaded_ = true;
        if (coverings_.empty()) {
            takeCoverings(ts2::content::loadCoverings(products_));
        }
        if (!coveringsAhead_.valid()) {
            std::vector<std::pair<std::uint32_t, ts2::content::CoveringKind>> wanted;
            for (const auto& c : coverings_) {
                wanted.emplace_back(c.guid, c.kind);
            }
            coveringsAhead_ = std::async(std::launch::async, [file = coveringThumbnailsFile_, wanted = std::move(wanted)] {
                constexpr std::uint32_t kMaxPictureSide = 512;
                std::map<std::uint32_t, ts2::tga::Pixels> out;
                ts2::content::CoveringColors cache{file};
                for (const auto& [guid, kind] : wanted) {
                    if (const auto image = cache.picture(kind, ts2::content::coveringPictureName(guid), kMaxPictureSide)) {
                        out.emplace(guid, fitted(*image, kCoveringPictureSide, kCoveringPictureSide));
                    }
                }
                return out;
            });
        }
        buildPanel_.setCoverings(coveringEntries());
    }
    if (mode_ == Mode::Build && !halfWallsLoaded_ && !install_.empty()) {
        halfWallsLoaded_ = true;
        halfWalls_ = ts2::content::loadHalfWalls(products_);
        // The script fences' prices are in their catalog texts, string 3N, none without a text index.
        const auto scripts = ts2::content::loadBuildScripts(products_);
        std::map<ts2::content::CatalogTextTable, std::vector<std::string>> tables;
        const auto textsOf = [&](const ts2::content::CatalogTextTable& table) -> const std::vector<std::string>& {
            const auto [kept, isNew] = tables.try_emplace(table);
            if (isNew && !table.file.empty()) {
                kept->second = screen_.data().texts(ts2::hash::groupId(table.file), table.table);
            }
            return kept->second;
        };
        std::vector<ts2::content::CatalogFence> scriptFences;
        for (const auto& f : scripts.fences) {
            ts2::content::CatalogFence fence;
            fence.guid = f.id;
            fence.listed = f.inCatalog;
            const auto& texts = textsOf(f.texts);
            const auto at = static_cast<std::size_t>(f.textIndex) * 3;
            if (f.textIndex >= 0 && at + 2 < texts.size()) {
                fence.price = static_cast<int>(std::strtol(texts[at].c_str(), nullptr, 10));
                fence.name = texts[at + 1];
                fence.description = texts[at + 2];
            }
            scriptFences.push_back(std::move(fence));
        }
        fences_ = ts2::content::loadFences(products_, std::move(scriptFences));
        for (auto& fence : fences_) {
            fence.description = withBuildingTip(fence.description, kFenceTip);
        }
        // The fence arches come after the fences, sorted the same way when there are more than two.
        std::vector<ts2::content::CatalogFence> arches;
        for (const auto& a : scripts.arches) {
            if (!a.inCatalog) {
                continue;
            }
            ts2::content::CatalogFence arch;
            arch.guid = a.id;
            const auto& archTexts = textsOf(a.texts);
            const auto at = static_cast<std::size_t>(a.textIndex) * 3;
            if (a.textIndex >= 0 && at + 2 < archTexts.size()) {
                arch.price = static_cast<int>(std::strtol(archTexts[at].c_str(), nullptr, 10));
                arch.name = archTexts[at + 1];
                arch.description = archTexts[at + 2];
            }
            arch.description = withBuildingTip(arch.description, kFenceArchTip);
            archIds_.insert(a.id);
            arches.push_back(std::move(arch));
        }
        if (arches.size() > 2) {
            ts2::content::catalogSort(arches, [](const ts2::content::CatalogFence& f) { return f.price; });
        }
        fences_.insert(fences_.end(), arches.begin(), arches.end());
        const auto guids = [](const auto& list) {
            std::vector<std::uint32_t> out;
            for (const auto& f : list) {
                out.push_back(f.guid);
            }
            return out;
        };
        buildPanel_.setHalfWalls(guids(halfWalls_));
        buildPanel_.setFences(guids(fences_));
        const auto glass = ts2::content::loadGreenhouseFences(products_);
        greenhouseWalls_ = ts2::content::loadFences(products_, {}, true);
        std::erase_if(greenhouseWalls_, [&](const auto& f) { return !glass.contains(f.guid); });
        for (auto& wall : greenhouseWalls_) {
            wall.description = withBuildingTip(wall.description, kGreenhouseWallTip);
        }
        listGreenhouse();
        // Their catalog pictures are read in the background, as the coverings' are.
        loadRoofPatterns(scripts);
        std::vector<std::pair<std::uint32_t, CachedPicture>> wanted;
        for (const auto* list : {&halfWalls_, &fences_, &greenhouseWalls_, &roofPatterns_}) {
            for (const auto& f : *list) {
                wanted.emplace_back(f.guid, cachedPicture(f.guid));
            }
        }
        fencesAhead_ = std::async(std::launch::async, [file = coveringThumbnailsFile_, wanted = std::move(wanted)] {
            constexpr std::uint32_t kMaxPictureSide = 512;
            std::map<std::uint32_t, ts2::tga::Pixels> out;
            ts2::content::CoveringColors cache{file};
            for (const auto& [guid, read] : wanted) {
                if (const auto image = (cache.*read)(guid, kMaxPictureSide)) {
                    out.emplace(guid, fitted(*image, kCoveringPictureSide, kCoveringPictureSide));
                }
            }
            return out;
        });
    }
    if (fenceEyedropped_ != 0 && mode_ == Mode::Build && halfWallsLoaded_) {
        (isGreenhousePart(fenceEyedropped_) ? greenhouseChosen_ : fenceChosen_) = fenceEyedropped_;
        buildPanel_.showFence(fenceEyedropped_);
        fenceEyedropped_ = 0;
    } else if (fenceEyedropped_ != 0 && mode_ != Mode::Build) {
        fenceEyedropped_ = 0;
    }
    if (awningEyedropped_ && mode_ == Mode::Build && !awningKinds_.empty()) {
        const auto kind = std::ranges::find(awningKinds_, *awningEyedropped_, [](const auto& k) { return k.first.id; });
        if (kind != awningKinds_.end()) {
            awningChosen_ = static_cast<std::size_t>(kind - awningKinds_.begin());
            awningPicked_ = true;
            buildPanel_.showAwning(static_cast<std::uint32_t>(awningChosen_ + 1));
        }
        awningEyedropped_.reset();
    } else if (awningEyedropped_ && mode_ != Mode::Build) {
        awningEyedropped_.reset();
    }
    if (eyedropShown_ != 0 && !buyOrBuild()) {
        eyedropShown_ = 0;
    } else if (eyedropShown_ != 0 && (mode_ == Mode::Buy ? buyPanel_.hasCatalog() : buildPanel_.hasCatalog())) {
        if (mode_ == Mode::Buy) {
            buyPanel_.showItem(eyedropShown_);
        } else if (buildPanel_.showItem(eyedropShown_) && eyedropStaircase_) {
            // The stairs tool takes the eyedropped staircase once its list is open.
            staircasePicked_ = true;
        }
        eyedropShown_ = 0;
        eyedropStaircase_ = false;
    }
    if (buyOrBuild()) {
        const bool building = mode_ == Mode::Build;
        (building ? buildPanel_.grid() : buyPanel_.grid()).showLooks([&](std::uint32_t item) { return catalogCellLook(life, building, item); });
    }
    if (mode_ == Mode::Buy) {
        if (buyPanel_.takeRelisted()) {
            collectionCovering_.reset();
        }
        showCatalog(life, buyPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Tools) {
        showWallToolCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::HalfWalls) {
        showFenceCatalog(buildPanel_.grid(), halfWalls_, halfWallChosen_);
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Fences) {
        showFenceCatalog(buildPanel_.grid(), fences_, fenceChosen_);
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Greenhouse) {
        showGreenhouseCatalog(life, buildPanel_.grid());
    } else if (poolsOpen()) {
        showPoolCatalog(life, buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Awnings) {
        showAwningCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Platforms) {
        showPlatformCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Roofs) {
        showRoofCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::RoofPatterns) {
        showRoofPatternCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build &&
               (buildPanel_.listing() == BuildPanel::Listing::AutoRoof || buildPanel_.listing() == BuildPanel::Listing::RoofAngle)) {
        // A panel and no catalog.
    } else if (mode_ == Mode::Build && elevationOpen()) {
        showElevationCatalog(buildPanel_.grid());
    } else if (groundPaintsOpen()) {
        showGroundPaintCatalog(buildPanel_.grid());
    } else if (mode_ == Mode::Build && buildPanel_.listing() == BuildPanel::Listing::Objects) {
        showCatalog(life, buildPanel_.grid());
    } else if (mode_ == Mode::Build) {
        showCoveringCatalog(buildPanel_.grid(), buildPanel_.listing() == BuildPanel::Listing::Walls);
    }
    // Colour pictures drawn since the Design dialog opened take the place of its empty swatches.
    if (coloursDrawn_ && designDialog_.isOpen()) {
        designDialog_.showPictures(designSwatches(life));
    }
    if (coloursDrawn_ && rewardDescribed_ != 0 && panel_.rewards().describesReward()) {
        panel_.rewards().showRewardPictures(colourStrips(life, rewardDescribed_, false));
    }
    newColours_ |= coloursDrawn_;
    coloursDrawn_ = false;
    drawnNow_.clear();
}

void LotUi::loadWallTools() {
    constexpr std::uint32_t kPictureSide = 40;
    const auto scripts = ts2::content::loadBuildScripts(products_);
    auto& data = screen_.data();
    for (const auto& [product, platform] : scripts.platforms) {
        if (const auto text = scriptedText(platform.texts.file, platform.texts.table, platform.textIndex, 0, 0, 0)) {
            platformPrices_[product] = text->price;
        }
    }
    loadPlatformKinds(scripts);
    loadAwningKinds(scripts);
    loadRoofKinds(scripts);
    loadElevationTools(scripts);
    loadGroundPaints();
    std::map<ts2::content::CatalogTextTable, std::array<std::vector<std::string>, 2>> tables;
    for (const auto& [id, style] : scripts.wallStyles) {
        if (style.clones.empty() || style.texts.file.empty()) {
            continue;
        }
        const auto [table, isNew] = tables.try_emplace(style.texts);
        if (isNew) {
            const std::uint32_t group = ts2::hash::groupId(style.texts.file);
            table->second = {data.texts(group, style.texts.table), data.texts(group, kBuildingTips)};
        }
        const auto& [texts, tips] = table->second;
        for (std::size_t c = 0; c < style.clones.size(); ++c) {
            const auto& clone = style.clones[c];
            const auto at = static_cast<std::size_t>(clone.textIndex) * 3;
            if (clone.textIndex < 0 || at + 2 >= texts.size()) {
                continue;
            }
            WallToolEntry entry;
            entry.choice = {id, static_cast<int>(c), static_cast<std::int32_t>(std::strtol(texts[at].c_str(), nullptr, 10))};
            entry.name = texts[at + 1];
            entry.description = texts[at + 2];
            if (clone.tip > 0 && static_cast<std::size_t>(clone.tip) <= tips.size()) {
                entry.description += "\n\n" + tips[static_cast<std::size_t>(clone.tip) - 1];
            }
            if (const auto image = data.image(clone.thumbnailGroup, clone.thumbnailInstance)) {
                entry.picture = fitted(*image, kPictureSide, kPictureSide);
                entry.bigPicture = fitted(*image, kDescriptionPictureSide, kDescriptionPictureSide);
            }
            wallTools_.push_back(std::move(entry));
        }
    }
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < wallTools_.size(); ++i) {
        ids.push_back(static_cast<std::uint32_t>(i + 1));
    }
    buildPanel_.setTools(std::move(ids));
}

void LotUi::loadPlatformKinds(const ts2::content::BuildScripts& scripts) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    using Kind = ts2::content::BuildScripts::Platform::Kind;
    ts2::content::CoveringColors pictures{coveringThumbnailsFile_};
    // Pools have a list of their own. In each list the square kinds come first and the diagonal ones
    // after, as the game's catalog shows them, each in key order.
    platformKinds_.clear();
    platformsToDraw_.clear();
    std::size_t pools = 0;
    for (const auto& [pool, variant] : {std::pair{false, 0}, {false, 1}, {true, 0}, {true, 1}}) {
        for (const auto& kind : scripts.platformCatalog) {
            if (kind.variant != variant || (kind.kind == Kind::Pool) != pool) {
                continue;
            }
            const auto& table = scripts.platforms.at(kind.product).texts;
            auto text = scriptedText(table.file, table.table, kind.textIndex, kind.tip, 0, 0);
            if (!text) {
                continue;
            }
            if (const auto image = pictures.platformPicture(kind.key, kMaxPictureSide)) {
                setItemPicture(*text, *image);
            } else {
                platformsToDraw_.insert(kind.key);
            }
            platformKinds_.emplace_back(kind, std::move(*text));
            pools += pool ? 1 : 0;
        }
    }
    std::vector<std::uint32_t> ids, poolIds;
    for (std::size_t i = 0; i < platformKinds_.size(); ++i) {
        (i + pools < platformKinds_.size() ? ids : poolIds).push_back(static_cast<std::uint32_t>(i + 1));
    }
    buildPanel_.setPlatforms(std::move(ids));
    buildPanel_.setPools(std::move(poolIds));
}

std::string LotUi::withBuildingTip(const std::string& description, int tip) {
    const auto tips = screen_.data().texts(ts2::hash::groupId("build"), kBuildingTips);
    if (tip < 1 || static_cast<std::size_t>(tip) > tips.size() || tips[static_cast<std::size_t>(tip) - 1].empty()) {
        return description;
    }
    return description + "\n\n" + tips[static_cast<std::size_t>(tip) - 1];
}

std::optional<LotUi::ScriptedItemText> LotUi::scriptedText(const std::string& file, std::uint32_t table, int index, int tip,
                                                           std::uint32_t pictureGroup, std::uint32_t pictureInstance) {
    constexpr std::uint32_t kPictureSide = 40;
    auto& data = screen_.data();
    const std::uint32_t textGroup = ts2::hash::groupId(file);
    const auto texts = data.texts(textGroup, table);
    const auto at = static_cast<std::size_t>(index) * 3;
    if (index < 0 || at + 2 >= texts.size()) {
        return std::nullopt;
    }
    ScriptedItemText text{texts[at + 1], texts[at + 2], static_cast<std::int32_t>(std::strtol(texts[at].c_str(), nullptr, 10))};
    const auto tips = data.texts(textGroup, kBuildingTips);
    if (tip > 0 && static_cast<std::size_t>(tip) <= tips.size()) {
        text.description += "\n\n" + tips[static_cast<std::size_t>(tip) - 1];
    }
    if (const auto image = data.image(pictureGroup, pictureInstance)) {
        text.picture = fitted(*image, kPictureSide, kPictureSide);
        text.bigPicture = fitted(*image, kDescriptionPictureSide, kDescriptionPictureSide);
    }
    return text;
}

void LotUi::loadAwningKinds(const ts2::content::BuildScripts& scripts) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    awningKinds_.clear();
    awningsToDraw_.clear();
    awningPrices_.clear();
    awningChosen_ = 0;
    ts2::content::CoveringColors pictures{coveringThumbnailsFile_};
    for (const auto& kind : scripts.awningKinds) {
        auto text = scriptedText(kind.texts.file, kind.texts.table, kind.textIndex, kind.tip, 0, 0);
        if (!text) {
            continue;
        }
        awningPrices_[kind.id] = text->price;
        if (!kind.inCatalog) {
            continue;
        }
        if (const auto image = pictures.awningPicture(kind.id, kMaxPictureSide)) {
            setItemPicture(*text, *image);
        } else {
            awningsToDraw_[kind.id] = scripts.awnings.at(kind.id)[static_cast<std::size_t>(ts2::content::AwningModel::HCapPole)];
        }
        const AwningChoice choice{kind.id, text->price};
        awningKinds_.emplace_back(choice, std::move(*text));
    }
    ts2::content::catalogSort(awningKinds_, [](const auto& k) { return k.first.price; });
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < awningKinds_.size(); ++i) {
        ids.push_back(static_cast<std::uint32_t>(i + 1));
    }
    buildPanel_.setAwnings(std::move(ids));
}

void LotUi::setItemPicture(ScriptedItemText& text, const ts2::tga::Pixels& image) {
    constexpr std::uint32_t kPictureSide = 40;
    text.picture = fitted(image, kPictureSide, kPictureSide);
    text.bigPicture = fitted(image, kDescriptionPictureSide, kDescriptionPictureSide);
}

void LotUi::showAwningCatalog(CatalogGrid& grid) {
    const auto valid = [&](std::uint32_t id) { return id >= 1 && id <= awningKinds_.size(); };
    // A kind picked on opening the catalog, or clicked, starts the awning tool with it.
    if (const auto first = grid.takeFirstPicked(); first && valid(*first)) {
        awningChosen_ = *first - 1;
        awningPicked_ = true;
    }
    if (const auto chosen = grid.takeChosen(); chosen && valid(*chosen)) {
        awningChosen_ = *chosen - 1;
        awningPicked_ = true;
        const auto& e = awningKinds_[awningChosen_].second;
        grid.showDescription({e.name, fundsText(e.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
    }
    grid.choose(static_cast<std::uint32_t>(awningChosen_ + 1));
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        return valid(id) && awningKinds_[id - 1].second.picture ? &*awningKinds_[id - 1].second.picture : nullptr;
    });
}

std::optional<LotUi::AwningChoice> LotUi::awningChoice() const {
    return awningChosen_ < awningKinds_.size() ? std::optional(awningKinds_[awningChosen_].first) : std::nullopt;
}

std::int32_t LotUi::awningPrice(std::int32_t id) const {
    const auto found = awningPrices_.find(id);
    return found != awningPrices_.end() ? found->second : 0;
}

void LotUi::loadRoofKinds(const ts2::content::BuildScripts& scripts) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    ts2::content::CoveringColors pictures{coveringThumbnailsFile_};
    roofKinds_.clear();
    dormersToDraw_.clear();
    roofChosen_ = 0;
    std::vector<std::uint32_t> ids, dormers;
    for (const std::uint32_t id : scripts.roofKindOrder) {
        const auto& kind = scripts.roofKinds.at(id);
        const bool dormer = ts2::scene::dormerWidth(id) > 0;
        // Only the dormers and the kinds the Roof tool can draw, whatever their size.
        if (!dormer && !ts2::scene::roofTypeFor(id, 1, 1)) {
            continue;
        }
        if (auto text = scriptedText(kind.texts.file, kind.texts.table, kind.textIndex, kind.tip, kind.thumbnailGroup, kind.thumbnailInstance)) {
            // The game draws the dormers' pictures itself and keeps them.
            if (const auto image = dormer ? pictures.dormerPicture(id, kMaxPictureSide) : std::nullopt) {
                setItemPicture(*text, *image);
            } else if (dormer) {
                dormersToDraw_[id] = kind.model;
            }
            const RoofChoice choice{id, text->price, kind.slope, kind.floorPattern, kind.model};
            roofKinds_.emplace_back(choice, std::move(*text));
            // The greenhouse roofs are listed with the greenhouse walls instead.
            if (dormer) {
                dormers.push_back(static_cast<std::uint32_t>(roofKinds_.size()));
            } else if (ts2::scene::roofTypeFor(id, 1, 1) != ts2::scene::kGreenhouseRoof) {
                ids.push_back(static_cast<std::uint32_t>(roofKinds_.size()));
            }
        }
    }
    buildPanel_.setRoofs(std::move(ids), std::move(dormers));
    listGreenhouse();
}

void LotUi::listGreenhouse() {
    std::vector<std::uint32_t> items;
    for (const auto& wall : greenhouseWalls_) {
        items.push_back(wall.guid);
    }
    for (std::size_t i = 0; i < roofKinds_.size(); ++i) {
        if (ts2::scene::roofTypeFor(roofKinds_[i].first.style, 1, 1) == ts2::scene::kGreenhouseRoof) {
            items.push_back(static_cast<std::uint32_t>(i + 1));
        }
    }
    buildPanel_.setGreenhouse(std::move(items));
}

bool LotUi::isGreenhousePart(std::uint32_t id) const {
    return (id >= 1 && id <= roofKinds_.size()) || std::ranges::find(greenhouseWalls_, id, &ts2::content::CatalogFence::guid) != greenhouseWalls_.end();
}

const ts2::content::CatalogFence* LotUi::greenhouseWall() const {
    if (buildPanel_.listing() != BuildPanel::Listing::Greenhouse) {
        return nullptr;
    }
    const auto wall = std::ranges::find(greenhouseWalls_, greenhouseChosen_, &ts2::content::CatalogFence::guid);
    return wall != greenhouseWalls_.end() ? &*wall : nullptr;
}

std::optional<std::size_t> LotUi::greenhouseRoof() const {
    const bool roof = buildPanel_.listing() == BuildPanel::Listing::Greenhouse && greenhouseChosen_ >= 1 && greenhouseChosen_ <= roofKinds_.size();
    return roof ? std::optional<std::size_t>(greenhouseChosen_ - 1) : std::nullopt;
}

const ts2::tga::Pixels* LotUi::greenhousePicture(std::uint32_t id) {
    if (id >= 1 && id <= roofKinds_.size()) {
        const auto& picture = roofKinds_[id - 1].second.picture;
        return picture ? &*picture : nullptr;
    }
    return fencePicture(id, kCoveringPictureSide);
}

void LotUi::showGreenhouseCatalog(LotLife& life, CatalogGrid& grid) {
    // Its objects are bought as in any list, while its walls and roofs start their tools.
    if (const auto picked = grid.picked()) {
        greenhouseChosen_ = isGreenhousePart(*picked) ? *picked : 0;
        if (greenhouseChosen_ != 0) {
            (void)grid.takeFirstPicked();
            const bool clicked = grid.takeChosen().has_value();
            described_.erase(&grid);
            if (const auto* wall = greenhouseWall()) {
                wallToolClicked_ = true;
                if (clicked) {
                    grid.showDescription({wall->name, fundsText(wall->price), wall->description, "", fencePicture(wall->guid, kDescriptionPictureSide)});
                }
            } else if (const auto roof = greenhouseRoof()) {
                roofPicked_ = true;
                const auto& text = roofKinds_[*roof].second;
                if (clicked) {
                    grid.showDescription({text.name, fundsText(text.price), text.description, "", text.bigPicture ? &*text.bigPicture : nullptr});
                }
            }
        }
    }
    if (greenhouseChosen_ != 0) {
        grid.choose(greenhouseChosen_);
    }
    showCatalog(life, grid);
}

void LotUi::showRoofCatalog(CatalogGrid& grid) {
    const auto valid = [&](std::uint32_t id) { return id >= 1 && id <= roofKinds_.size(); };
    // A kind picked on opening the catalog, or clicked, starts the Roof tool with it.
    if (const auto first = grid.takeFirstPicked(); first && valid(*first)) {
        roofChosen_ = *first - 1;
        roofPicked_ = true;
    }
    if (const auto chosen = grid.takeChosen(); chosen && valid(*chosen)) {
        roofChosen_ = *chosen - 1;
        roofPicked_ = true;
        const auto& e = roofKinds_[roofChosen_].second;
        grid.showDescription({e.name, fundsText(e.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
    }
    grid.choose(static_cast<std::uint32_t>(roofChosen_ + 1));
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        return valid(id) && roofKinds_[id - 1].second.picture ? &*roofKinds_[id - 1].second.picture : nullptr;
    });
}

std::optional<LotUi::RoofChoice> LotUi::roofChoice() const {
    const std::size_t chosen = greenhouseRoof().value_or(roofChosen_);
    return chosen < roofKinds_.size() ? std::optional(roofKinds_[chosen].first) : std::nullopt;
}

std::int32_t LotUi::roofPrice(std::uint32_t style) const {
    const auto found = std::ranges::find_if(roofKinds_, [&](const auto& k) { return k.first.style == style; });
    return found != roofKinds_.end() ? found->first.price : 0;
}

void LotUi::loadElevationTools(const ts2::content::BuildScripts& scripts) {
    constexpr std::uint32_t kLevelTool = 0xAAE62C5B, kWaterTool = 0x8B71A04C;
    // Every brush is kept for the Shift swap of raise and lower, listed or not. The listed tools go by
    // their catalog text index.
    sculptBrushes_.clear();
    std::vector<std::pair<int, ElevationTool>> listed;
    for (const auto& brush : scripts.sculptBrushes) {
        auto text = scriptedText(brush.textFile, brush.textTable, brush.textIndex, brush.tip, brush.thumbnailGroup, brush.thumbnailInstance);
        sculptBrushes_.push_back({brush, text ? text->price : 0});
        if (brush.inCatalog && text) {
            listed.push_back({brush.textIndex, {sculptBrushes_.size() - 1, std::move(*text)}});
        }
    }
    if (const auto found = scripts.toolProxies.find(kLevelTool); found != scripts.toolProxies.end()) {
        const auto& proxy = found->second;
        if (auto text = scriptedText(proxy.textFile, proxy.textTable, proxy.textIndex, proxy.tip, proxy.thumbnailGroup, proxy.thumbnailInstance)) {
            listed.push_back({proxy.textIndex, {std::nullopt, std::move(*text)}});
        }
    }
    std::stable_sort(listed.begin(), listed.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    elevationTools_.clear();
    std::vector<std::uint32_t> ids;
    for (auto& entry : listed) {
        elevationTools_.push_back(std::move(entry.second));
        ids.push_back(static_cast<std::uint32_t>(elevationTools_.size()));
    }
    elevationChosen_ = 0;
    buildPanel_.setElevation(std::move(ids));
    std::vector<std::uint32_t> water;
    if (const auto found = scripts.toolProxies.find(kWaterTool); found != scripts.toolProxies.end()) {
        const auto& proxy = found->second;
        if (auto text = scriptedText(proxy.textFile, proxy.textTable, proxy.textIndex, proxy.tip, proxy.thumbnailGroup, proxy.thumbnailInstance)) {
            ts2::content::BuildScripts::SculptBrush brush;
            brush.operation = ts2::content::BuildScripts::SculptBrush::Operation::Pond;
            brush.profile = 0x8B731811;
            brush.strength = 1e-5f;
            sculptBrushes_.push_back({brush, text->price});
            elevationTools_.push_back({sculptBrushes_.size() - 1, std::move(*text)});
            water.push_back(static_cast<std::uint32_t>(elevationTools_.size()));
        }
    }
    buildPanel_.setWater(std::move(water));
}

void LotUi::showElevationCatalog(CatalogGrid& grid) {
    const auto valid = [&](std::uint32_t id) { return id >= 1 && id <= elevationTools_.size(); };
    // The tool picked on opening the catalog, or clicked, starts it.
    if (const auto first = grid.takeFirstPicked(); first && valid(*first)) {
        elevationChosen_ = *first - 1;
        elevationPicked_ = true;
    }
    if (const auto chosen = grid.takeChosen(); chosen && valid(*chosen)) {
        elevationChosen_ = *chosen - 1;
        elevationPicked_ = true;
        const auto& e = elevationTools_[elevationChosen_].text;
        grid.showDescription({e.name, fundsText(e.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
    }
    grid.choose(static_cast<std::uint32_t>(elevationChosen_ + 1));
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        return valid(id) && elevationTools_[id - 1].text.picture ? &*elevationTools_[id - 1].text.picture : nullptr;
    });
}

void LotUi::loadGroundPaints() {
    groundPaints_ = ts2::content::loadGroundPaints(products_);
    groundPaintChosen_ = 0;
    listGroundPaints();
}

void LotUi::listGroundPaints() {
    std::vector<std::uint32_t> ids;
    for (std::size_t i = 0; i < groundPaints_.size(); ++i) {
        ids.push_back(static_cast<std::uint32_t>(i + 1));
    }
    buildPanel_.setGroundPaints(std::move(ids));
}

void LotUi::showGroundPaintCatalog(CatalogGrid& grid) {
    constexpr int kPicturesPerFrame = 4;
    const auto valid = [&](std::uint32_t id) { return id >= 1 && id <= groundPaints_.size(); };
    // The paint picked on opening the catalog, or clicked, starts the tool.
    if (const auto first = grid.takeFirstPicked(); first && valid(*first)) {
        groundPaintChosen_ = *first - 1;
        groundPaintPicked_ = true;
    }
    if (const auto chosen = grid.takeChosen(); chosen && valid(*chosen)) {
        groundPaintChosen_ = *chosen - 1;
        groundPaintPicked_ = true;
        const auto& paint = groundPaints_[groundPaintChosen_];
        grid.showDescription({paint.name, fundsText(paint.price), withBuildingTip(paint.description, kGroundPaintTip), "", groundPaintPicture(groundPaintChosen_, kDescriptionPictureSide)});
    }
    grid.choose(static_cast<std::uint32_t>(groundPaintChosen_ + 1));
    int budget = kPicturesPerFrame;
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        if (!valid(id) || (!groundPaintImages_.contains({id - 1, kCoveringPictureSide}) && budget-- <= 0)) {
            return nullptr;
        }
        return groundPaintPicture(id - 1, kCoveringPictureSide);
    });
}

const ts2::tga::Pixels* LotUi::groundPaintPicture(std::size_t paint, std::uint32_t side) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    auto it = groundPaintImages_.find({paint, side});
    if (it == groundPaintImages_.end()) {
        if (!coveringPictures_) {
            coveringPictures_.emplace(coveringThumbnailsFile_);
        }
        const std::string& name = groundPaints_[paint].texture;
        std::optional<ts2::tga::Pixels> picture;
        if (const auto image = coveringPictures_->groundPaintPicture(name, kMaxPictureSide)) {
            picture = fitted(*image, side, side);
        } else if (const auto texture = groundTextures_ ? groundTextures_(name) : std::nullopt) {
            const auto drawn = ts2::content::coveringThumbnail(*texture, ts2::content::CoveringKind::Floor);
            coveringPictures_->storeGroundPaint(name, drawn);
            picture = fitted(drawn, side, side);
        }
        it = groundPaintImages_.emplace(std::pair{paint, side}, std::move(picture)).first;
    }
    return it->second ? &*it->second : nullptr;
}

std::optional<LotUi::ElevationChoice> LotUi::elevationChoice() const {
    if (elevationChosen_ >= elevationTools_.size()) {
        return std::nullopt;
    }
    const auto& tool = elevationTools_[elevationChosen_];
    if (!tool.brush) {
        return ElevationChoice{std::nullopt, tool.text.price};
    }
    return sculptBrushes_[*tool.brush];
}

std::optional<LotUi::ElevationChoice> LotUi::sculptBrush(ts2::content::BuildScripts::SculptBrush::Operation operation) const {
    for (const auto& brush : sculptBrushes_) {
        if (brush.brush && brush.brush->operation == operation) {
            return brush;
        }
    }
    return std::nullopt;
}

std::int32_t LotUi::levelPrice() const {
    for (const auto& tool : elevationTools_) {
        if (!tool.brush) {
            return tool.text.price;
        }
    }
    return 0;
}

std::optional<LotUi::PlatformChoice> LotUi::platformChoice() const {
    const std::size_t chosen = poolsOpen() && poolChosen_ != 0 ? poolChosen_ - 1 : platformChosen_;
    if (chosen >= platformKinds_.size()) {
        return std::nullopt;
    }
    const auto& [kind, text] = platformKinds_[chosen];
    return PlatformChoice{kind, text.price};
}

void LotUi::showPlatformCatalog(CatalogGrid& grid) {
    const auto valid = [&](std::uint32_t id) { return id >= 1 && id <= platformKinds_.size(); };
    // A kind picked on opening the category, or clicked, starts the platform tool with it.
    if (const auto first = grid.takeFirstPicked(); first && valid(*first)) {
        platformChosen_ = *first - 1;
        platformPicked_ = true;
    }
    if (const auto chosen = grid.takeChosen(); chosen && valid(*chosen)) {
        platformChosen_ = *chosen - 1;
        platformPicked_ = true;
        const auto& e = platformKinds_[platformChosen_].second;
        grid.showDescription({e.name, fundsText(e.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
    }
    grid.choose(static_cast<std::uint32_t>(platformChosen_ + 1));
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        return valid(id) && platformKinds_[id - 1].second.picture ? &*platformKinds_[id - 1].second.picture : nullptr;
    });
}

void LotUi::showPoolCatalog(LotLife& life, CatalogGrid& grid) {
    // Its objects are bought as in any list, while a kind of pool starts the platform tool.
    if (const auto picked = grid.picked()) {
        poolChosen_ = isPoolKind(*picked) ? *picked : 0;
        if (poolChosen_ != 0) {
            (void)grid.takeFirstPicked();
            const bool clicked = grid.takeChosen().has_value();
            described_.erase(&grid);
            platformPicked_ = true;
            const auto& e = platformKinds_[poolChosen_ - 1].second;
            if (clicked) {
                grid.showDescription({e.name, fundsText(e.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
            }
        }
    }
    if (poolChosen_ != 0) {
        grid.choose(poolChosen_);
    }
    showCatalog(life, grid);
}

void LotUi::loadFireplaces(ts2::sim::CodeSource& code) {
    constexpr std::uint32_t kPictureSide = 40, kMaxPictureSide = 512;
    const auto scripts = ts2::content::loadBuildScripts(products_);
    std::map<std::string, std::int32_t> wanted;  // lowercase mantle name: fireplace id
    for (const auto& [id, fireplace] : scripts.fireplaces) {
        if (!fireplace.mantle.empty()) {
            wanted.emplace(ts2::scene::lower(fireplace.mantle), id);
        }
    }
    std::map<std::int32_t, std::uint32_t> mantles;  // by fireplace id
    for (const std::uint32_t guid : code.objectTypeGuids()) {
        const auto* type = code.objectType(guid);
        if (type == nullptr) {
            continue;
        }
        if (const auto it = wanted.find(ts2::scene::lower(type->definition.name)); it != wanted.end()) {
            mantles.try_emplace(it->second, guid);
        }
    }
    auto& data = screen_.data();
    ts2::content::CoveringColors pictures{coveringThumbnailsFile_};
    std::vector<std::pair<std::int32_t, std::uint32_t>> priced;
    for (const auto& [id, guid] : mantles) {
        const auto& fireplace = scripts.fireplaces.at(id);
        const std::uint32_t group = ts2::hash::groupId(fireplace.textFile);
        const auto texts = data.texts(group, fireplace.textTable);
        const auto at = static_cast<std::size_t>(fireplace.textIndex) * 3;
        if (fireplace.textIndex < 0 || at + 2 >= texts.size()) {
            continue;
        }
        // The catalog lists and charges the mantle's own price (OBJD 0x12). The text's price differs
        // for some (the Shoddy Fireplace's text says 417, its mantle 100), and the game's red cells
        // and order follow the mantle's.
        ScriptedItemText text{texts[at + 1], texts[at + 2], code.objectType(guid)->definition.field(ts2::objd::field::kPrice)};
        // The game's own picture of the whole fireplace, cached as it draws one. The mantle's
        // picture stands in when none is cached, as drawing one isn't done yet.
        if (const auto image = pictures.fireplacePicture(id, kMaxPictureSide)) {
            text.picture = fitted(*image, kPictureSide, kPictureSide);
            text.bigPicture = fitted(*image, kDescriptionPictureSide, kDescriptionPictureSide);
        }
        const auto tips = data.texts(group, kBuildingTips);
        if (fireplace.tip > 0 && static_cast<std::size_t>(fireplace.tip) <= tips.size()) {
            text.description += "\n\n" + tips[static_cast<std::size_t>(fireplace.tip) - 1];
        }
        priced.emplace_back(text.price, guid);
        scriptedItems_[guid] = std::move(text);
    }
    // Cheapest first, as the game lists. Fireplaces of the same price may come in another order than the game's.
    std::stable_sort(priced.begin(), priced.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::uint32_t> listed;
    for (const auto& [price, guid] : priced) {
        listed.push_back(guid);
    }
    buildPanel_.setFireplaces(std::move(listed));
}

std::optional<std::int32_t> LotUi::staircasePrice(std::int32_t id) const {
    for (const auto& [guid, staircase] : staircases_) {
        if (staircase == id) {
            const auto text = scriptedItems_.find(guid);
            return text != scriptedItems_.end() ? std::optional<std::int32_t>(text->second.price) : std::nullopt;
        }
    }
    return std::nullopt;
}

void LotUi::loadStaircases(ts2::sim::CodeSource& code) {
    constexpr std::uint32_t kPictureSide = 40, kMaxPictureSide = 512;
    const auto scripts = ts2::content::loadBuildScripts(products_);
    auto& data = screen_.data();
    ts2::content::CoveringColors pictures{coveringThumbnailsFile_};
    std::vector<std::pair<std::int32_t, std::uint32_t>> priced;
    for (const auto& [id, staircase] : scripts.staircases) {
        if (!staircase.inCatalog || code.objectType(staircase.topStep) == nullptr || staircases_.contains(staircase.topStep)) {
            continue;
        }
        const std::uint32_t group = ts2::hash::groupId(staircase.textFile);
        const auto texts = data.texts(group, staircase.textTable);
        const auto at = static_cast<std::size_t>(staircase.textIndex) * 3;
        if (staircase.textIndex < 0 || at + 2 >= texts.size()) {
            continue;
        }
        ScriptedItemText text{texts[at + 1], texts[at + 2], static_cast<std::int32_t>(std::strtol(texts[at].c_str(), nullptr, 10))};
        if (const auto image = pictures.staircasePicture(id, kMaxPictureSide)) {
            text.picture = fitted(*image, kPictureSide, kPictureSide);
            text.bigPicture = fitted(*image, kDescriptionPictureSide, kDescriptionPictureSide);
        }
        const auto tips = data.texts(group, kBuildingTips);
        if (staircase.tip > 0 && static_cast<std::size_t>(staircase.tip) <= tips.size()) {
            text.description += "\n\n" + tips[static_cast<std::size_t>(staircase.tip) - 1];
        }
        priced.emplace_back(text.price, staircase.topStep);
        staircases_[staircase.topStep] = id;
        scriptedItems_[staircase.topStep] = std::move(text);
    }
    // Cheapest first, as the game lists, and of one price the higher id first.
    std::stable_sort(priced.begin(), priced.end(), [&](const auto& a, const auto& b) {
        return a.first != b.first ? a.first < b.first : staircases_.at(a.second) > staircases_.at(b.second);
    });
    std::vector<std::uint32_t> listed;
    for (const auto& [price, guid] : priced) {
        listed.push_back(guid);
    }
    buildPanel_.setStaircases(std::move(listed));
}

std::optional<LotUi::WallToolChoice> LotUi::wallToolChoice() const {
    if (const auto* wall = mode_ == Mode::Build ? greenhouseWall() : nullptr) {
        return WallToolChoice{wall->guid, 0, wall->price};
    }
    const bool halfWalls = buildPanel_.listing() == BuildPanel::Listing::HalfWalls;
    if (mode_ == Mode::Build && (halfWalls || buildPanel_.listing() == BuildPanel::Listing::Fences)) {
        const auto& list = halfWalls ? halfWalls_ : fences_;
        const std::uint32_t chosen = halfWalls ? halfWallChosen_ : fenceChosen_;
        const auto it = std::find_if(list.begin(), list.end(), [&](const auto& h) { return h.guid == chosen; });
        if (it == list.end()) {
            return std::nullopt;
        }
        return WallToolChoice{it->guid, 0, it->price};
    }
    if (wallToolChosen_ >= wallTools_.size()) {
        return std::nullopt;
    }
    return wallTools_[wallToolChosen_].choice;
}

std::int32_t LotUi::platformPrice(std::int32_t product) const {
    const auto found = platformPrices_.find(product);
    return found != platformPrices_.end() ? found->second : 0;
}

std::int32_t LotUi::wallStylePrice(std::uint32_t style) const {
    for (const auto* list : {&halfWalls_, &fences_, &greenhouseWalls_}) {
        for (const auto& h : *list) {
            if (h.guid == style) {
                return h.price;
            }
        }
    }
    for (const auto& e : wallTools_) {
        if (e.choice.style == style) {
            return e.choice.price;
        }
    }
    return 0;
}

void LotUi::showWallToolCatalog(CatalogGrid& grid) {
    if (const auto first = grid.takeFirstPicked(); first && *first >= 1 && *first <= wallTools_.size()) {
        wallToolChosen_ = *first - 1;
    }
    if (const auto chosen = grid.takeChosen(); chosen && *chosen >= 1 && *chosen <= wallTools_.size()) {
        wallToolChosen_ = *chosen - 1;
        wallToolClicked_ = true;
        const auto& e = wallTools_[wallToolChosen_];
        grid.showDescription({e.name, fundsText(e.choice.price), e.description, "", e.bigPicture ? &*e.bigPicture : nullptr});
    }
    grid.choose(static_cast<std::uint32_t>(wallToolChosen_ + 1));
    grid.showPictures([&](std::uint32_t id) -> const ts2::tga::Pixels* {
        return id >= 1 && id <= wallTools_.size() && wallTools_[id - 1].picture ? &*wallTools_[id - 1].picture : nullptr;
    });
}

std::vector<BuildPanel::CoveringEntry> LotUi::coveringEntries() const {
    std::vector<BuildPanel::CoveringEntry> entries;
    for (const auto& c : coverings_) {
        entries.push_back({c.guid, c.kind == ts2::content::CoveringKind::Wall, c.subsort});
    }
    return entries;
}

void LotUi::takeCoverings(std::vector<ts2::content::Covering> coverings) {
    coverings_ = std::move(coverings);
    for (std::size_t i = 0; i < coverings_.size(); ++i) {
        const auto& c = coverings_[i];
        const bool wall = c.kind == ts2::content::CoveringKind::Wall;
        std::string file = c.filename;
        std::transform(file.begin(), file.end(), file.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
        coveringByGuid_.try_emplace({wall, c.guid}, i);
        coveringByFile_.try_emplace({wall, std::move(file)}, i);
    }
}

void LotUi::describeCovering(CatalogGrid& grid, const ts2::content::Covering& covering) {
    const bool wall = covering.kind == ts2::content::CoveringKind::Wall;
    grid.showDescription({covering.name, fundsText(covering.cost), withBuildingTip(covering.description, wall ? kWallCoveringTip : kFloorTip), "",
                          coveringPicture(covering.guid, wall, kDescriptionPictureSide), {}, true});
    (wall ? wallCoveringChosen_ : floorChosen_) = covering.guid;
    (wall ? wallCoveringPicked_ : floorPicked_) = true;
}

void LotUi::showCoveringCatalog(CatalogGrid& grid, bool walls) {
    constexpr std::uint32_t kPictureSide = kCoveringPictureSide;
    constexpr int kPicturesPerFrame = 4;
    if (coveringsAhead_.valid() && coveringsAhead_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        for (auto& [guid, picture] : coveringsAhead_.get()) {
            coveringImages_.try_emplace({guid, kPictureSide}, std::move(picture));
        }
    }
    // A covering picked on opening the category starts the floor or wall paint tool with it.
    if (const auto first = grid.takeFirstPicked()) {
        (walls ? wallCoveringChosen_ : floorChosen_) = *first;
        (walls ? wallCoveringPicked_ : floorPicked_) = true;
    }
    if (const auto chosen = grid.takeChosen()) {
        const auto it = std::find_if(coverings_.begin(), coverings_.end(), [&](const auto& c) { return c.guid == *chosen; });
        if (it != coverings_.end()) {
            describeCovering(grid, *it);
        }
    }
    int budget = kPicturesPerFrame;
    grid.showPictures([&](std::uint32_t guid) -> const ts2::tga::Pixels* {
        if (!coveringImages_.contains({guid, kPictureSide}) && budget-- <= 0) {
            return nullptr;
        }
        return coveringPicture(guid, walls, kPictureSide);
    });
}

const ts2::tga::Pixels* LotUi::coveringPicture(std::uint32_t guid, bool wall, std::uint32_t side) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    auto it = coveringImages_.find({guid, side});
    if (it == coveringImages_.end()) {
        if (!coveringPictures_) {
            coveringPictures_.emplace(coveringThumbnailsFile_);
        }
        std::optional<ts2::tga::Pixels> picture;
        const auto kind = wall ? ts2::content::CoveringKind::Wall : ts2::content::CoveringKind::Floor;
        const std::string name = ts2::content::coveringPictureName(guid);
        if (const auto image = coveringPictures_->picture(kind, name, kMaxPictureSide)) {
            picture = fitted(*image, side, side);
        } else if (const auto texture = coveringTextures_ ? coveringTextures_(guid, wall) : std::nullopt) {
            // The game keeps a picture it draws in the cache, where the room light finds its colour.
            const auto drawn = ts2::content::coveringThumbnail(*texture, kind);
            coveringPictures_->store(kind, name, drawn);
            picture = fitted(drawn, side, side);
        }
        it = coveringImages_.emplace(std::pair{guid, side}, std::move(picture)).first;
    }
    return it->second ? &*it->second : nullptr;
}

std::optional<LotUi::Tool> LotUi::roofOptionOpen() const {
    if (mode_ != Mode::Build) {
        return std::nullopt;
    }
    switch (buildPanel_.listing()) {
    case BuildPanel::Listing::RoofPatterns: return Tool::RoofPattern;
    case BuildPanel::Listing::AutoRoof: return Tool::AutoRoof;
    case BuildPanel::Listing::RoofAngle: return Tool::RoofAngle;
    default: return std::nullopt;
    }
}

void LotUi::loadRoofPatterns(const ts2::content::BuildScripts& scripts) {
    std::vector<ts2::content::CatalogFence> fromScript;
    for (const auto& [id, p] : scripts.roofPatterns) {
        ts2::content::CatalogFence pattern;
        pattern.guid = id;
        pattern.listed = p.inCatalog;
        if (auto text = scriptedText(p.texts.file, p.texts.table, p.textIndex, 0, 0, 0)) {
            pattern.price = text->price;
            pattern.name = std::move(text->name);
            pattern.description = std::move(text->description);
        }
        fromScript.push_back(std::move(pattern));
    }
    roofPatterns_ = ts2::content::loadRoofPatterns(products_, std::move(fromScript));
    for (auto& pattern : roofPatterns_) {
        pattern.description = withBuildingTip(pattern.description, kRoofPatternTip);
    }
    std::vector<std::uint32_t> guids;
    for (const auto& p : roofPatterns_) {
        guids.push_back(p.guid);
    }
    buildPanel_.setRoofPatterns(std::move(guids));
}

// Opening the list changes no roof. A click puts its pattern on all of the lot's.
void LotUi::showRoofPatternCatalog(CatalogGrid& grid) {
    (void)grid.takeFirstPicked();
    if (const auto clicked = grid.takeChosen()) {
        const auto it = std::ranges::find(roofPatterns_, *clicked, &ts2::content::CatalogFence::guid);
        if (it != roofPatterns_.end()) {
            roofPatternChosen_ = it->guid;
            roofPatternPicked_ = it->guid;
            grid.showDescription({it->name, fundsText(it->price), it->description, "", fencePicture(it->guid, kDescriptionPictureSide)});
        }
    }
    grid.choose(roofPatternChosen_);
    showFencePictures(grid);
}

LotUi::CachedPicture LotUi::cachedPicture(std::uint32_t guid) const {
    using Colors = ts2::content::CoveringColors;
    if (std::ranges::find(roofPatterns_, guid, &ts2::content::CatalogFence::guid) != roofPatterns_.end()) {
        return &Colors::roofPatternPicture;
    }
    return archIds_.contains(guid) ? &Colors::fenceArchPicture : &Colors::fencePicture;
}

void LotUi::showFenceCatalog(CatalogGrid& grid, const std::vector<ts2::content::CatalogFence>& fences, std::uint32_t& chosen) {
    if (const auto first = grid.takeFirstPicked()) {
        chosen = *first;
    }
    if (const auto clicked = grid.takeChosen()) {
        const auto it = std::find_if(fences.begin(), fences.end(), [&](const auto& h) { return h.guid == *clicked; });
        if (it != fences.end()) {
            chosen = it->guid;
            wallToolClicked_ = true;
            grid.showDescription({it->name, fundsText(it->price), it->description, "", fencePicture(it->guid, kDescriptionPictureSide)});
        }
    }
    // Until one is picked the first is chosen.
    if (chosen == 0 && !fences.empty()) {
        chosen = fences.front().guid;
    }
    grid.choose(chosen);
    showFencePictures(grid);
}

void LotUi::showFencePictures(CatalogGrid& grid) {
    constexpr std::uint32_t kPictureSide = kCoveringPictureSide;
    // Until the background read is done, the shown cells' pictures are read within a frame's time.
    constexpr auto kShownBudget = std::chrono::milliseconds(12);
    if (fencesAhead_.valid() && fencesAhead_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        for (auto& [guid, picture] : fencesAhead_.get()) {
            fenceImages_.try_emplace({guid, kPictureSide}, std::move(picture));
        }
    }
    const auto start = std::chrono::steady_clock::now();
    grid.showPictures([&](std::uint32_t guid) -> const ts2::tga::Pixels* {
        if (!fenceImages_.contains({guid, kPictureSide}) && std::chrono::steady_clock::now() - start > kShownBudget) {
            return nullptr;
        }
        return fencePicture(guid, kPictureSide);
    });
}

const ts2::tga::Pixels* LotUi::fencePicture(std::uint32_t guid, std::uint32_t side) {
    constexpr std::uint32_t kMaxPictureSide = 512;
    auto it = fenceImages_.find({guid, side});
    if (it == fenceImages_.end()) {
        if (!coveringPictures_) {
            coveringPictures_.emplace(coveringThumbnailsFile_);
        }
        std::optional<ts2::tga::Pixels> picture;
        if (const auto image = ((*coveringPictures_).*cachedPicture(guid))(guid, kMaxPictureSide)) {
            picture = fitted(*image, side, side);
        }
        it = fenceImages_.emplace(std::pair{guid, side}, std::move(picture)).first;
    }
    return it->second ? &*it->second : nullptr;
}

void LotUi::showCatalog(LotLife& life, CatalogGrid& grid) {
    constexpr std::uint32_t kPictureSide = 40;
    // The shown cells' pictures are read within one frame where they can be, then time left reads ahead
    // so other pages open ready.
    constexpr auto kShownBudget = std::chrono::milliseconds(12), kAheadBudget = std::chrono::milliseconds(2);
    auto& code = life.simulation().code();
    const bool buying = &grid == &buyPanel_.grid();
    // An item picked on opening a Build mode category goes into the hand without its description.
    if (const auto first = grid.takeFirstPicked()) {
        // The first staircase of the Stairs list picks the stairs tool, as a click on it does.
        if (const auto staircase = staircases_.find(*first); staircase != staircases_.end()) {
            staircaseChosen_ = staircase->second;
            staircasePicked_ = true;
        } else {
            boughtFrom_ = &grid;
            if (catalogAllows(life, !buying, *first)) {
                bought_ = *first;
            }
        }
    }
    // A collection's floor or wall covering picks the tool that paints it, as Build mode's does.
    const auto* covering = buying && grid.picked() ? collectionCovering(*grid.picked()) : nullptr;
    if (buying && grid.picked()) {
        collectionCovering_ = covering != nullptr ? std::optional(covering->kind == ts2::content::CoveringKind::Wall) : std::nullopt;
    }
    if (covering != nullptr) {
        grid.takeChosen();
        described_.erase(&grid);
        describeCovering(grid, *covering);
        if (!catalogAllows(life, false, covering->guid)) {
            (covering->kind == ts2::content::CoveringKind::Wall ? wallCoveringPicked_ : floorPicked_) = false;
            collectionCovering_.reset();
            pickRefused_ = true;
        }
    }
    // A clicked item's description: its catalog name and text (catalog strings 0 and 1) and price.
    if (const auto chosen = grid.takeChosen()) {
        // Build mode's catalog buys its doors, windows and other objects as Buy mode's does. A
        // staircase is built by its own tool.
        if (const auto staircase = staircases_.find(*chosen); staircase != staircases_.end()) {
            staircaseChosen_ = staircase->second;
            staircasePicked_ = true;
        } else {
            boughtFrom_ = &grid;
            if (catalogAllows(life, !buying, *chosen)) {
                bought_ = *chosen;
            } else {
                pickRefused_ = true;
            }
        }
        if (const auto fireplace = scriptedItems_.find(*chosen); fireplace != scriptedItems_.end() && code.objectType(*chosen) != nullptr) {
            // A fireplace shows the texts of its catalog script, not its mantle's own.
            const auto& text = fireplace->second;
            described_[&grid] = *chosen;
            grid.showDescription({text.name, fundsText(life.catalogPrice(text.price)), text.description, catalogRatings(code.objectType(*chosen)->definition),
                                  text.bigPicture ? &*text.bigPicture : sharpObjectPicture(life, *chosen, kDescriptionPictureSide),
                                  colourStrips(life, *chosen, &grid == boughtFrom_)});
        } else if (const auto* type = code.objectType(*chosen)) {
            const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
            described_[&grid] = *chosen;
            grid.showDescription({code.catalogString(type->group, set, 0).value_or(""), 
                                  fundsText(life.catalogPrice(type->definition.field(ts2::objd::field::kPrice))),
                                  code.catalogString(type->group, set, 1).value_or(""), catalogRatings(type->definition),
                                  sharpObjectPicture(life, *chosen, kDescriptionPictureSide), colourStrips(life, *chosen, &grid == boughtFrom_), true});
        }
    }
    // With two strips, the description picture shows the colours picked in both.
    if (grid.takePreviewPicked()) {
        const auto shown = described_.find(&grid);
        const auto strips = shown != described_.end() ? shownStrips_.find(shown->second) : shownStrips_.end();
        const auto chosen = grid.chosenColours();
        if (strips != shownStrips_.end() && strips->second.strips.size() == 2 && chosen.size() == 2) {
            PictureToDraw asked;
            asked.preview = true;
            for (std::size_t k = 0; k < 2; ++k) {
                const auto& strip = strips->second.strips[k];
                if (chosen[k] >= strip.choices.size()) {
                    break;
                }
                const auto& choice = strip.choices[chosen[k]];
                const auto own = strips->second.models.find(strip.subset);
                const std::string model = own != strips->second.models.end() ? own->second : choice.model;
                if (k == 0) {
                    asked.model = model;
                    asked.subset = choice.subset;
                    asked.material = choice.material;
                } else if (ts2::scene::lower(model) == ts2::scene::lower(asked.model)) {
                    asked.also.emplace_back(choice.material, choice.subset);
                }
            }
            if (!asked.model.empty()) {
                previewToDraw_ = std::move(asked);
                previewGrid_ = &grid;
            }
        }
    }
    // Colour pictures drawn since the description was shown take the place of the empty ones.
    if (coloursDrawn_) {
        if (const auto shown = described_.find(&grid); shown != described_.end()) {
            grid.showStripPictures(colourStrips(life, shown->second, &grid == boughtFrom_));
        }
    }
    // A drawn picture of the item described takes the place of the one it opened with.
    if (const auto shown = described_.find(&grid); shown != described_.end() && drawnNow_.contains(shown->second) && !scriptedItems_.contains(shown->second)) {
        grid.showDescriptionPicture(sharpObjectPicture(life, shown->second, kDescriptionPictureSide));
    }
    for (const std::uint32_t guid : drawnNow_) {
        grid.pictureChanged(guid);
    }
    const auto start = std::chrono::steady_clock::now();
    const bool building = &grid == &buildPanel_.grid();
    const bool greenhouse = building && buildPanel_.listing() == BuildPanel::Listing::Greenhouse;
    const auto read = [&](std::uint32_t guid) {
        return objectPictures_.contains({guid, kPictureSide << 16 | kPictureSide, 0}) || (greenhouse && isGreenhousePart(guid)) ||
               (building && isPoolKind(guid)) || (buying && collectionCovering(guid) != nullptr);
    };
    grid.showPictures([&](std::uint32_t guid) -> const ts2::tga::Pixels* {
        if (const auto* listed = buying ? collectionCovering(guid) : nullptr) {
            if (!coveringImages_.contains({guid, kCoveringPictureSide}) && std::chrono::steady_clock::now() - start > kShownBudget) {
                return nullptr;
            }
            return coveringPicture(guid, listed->kind == ts2::content::CoveringKind::Wall, kCoveringPictureSide);
        }
        if (const auto fireplace = scriptedItems_.find(guid); fireplace != scriptedItems_.end() && fireplace->second.picture) {
            return &*fireplace->second.picture;
        }
        if (greenhouse && isGreenhousePart(guid)) {
            return greenhousePicture(guid);
        }
        if (building && isPoolKind(guid)) {
            const auto& picture = platformKinds_[guid - 1].second.picture;
            return picture ? &*picture : nullptr;
        }
        if (!read(guid) && std::chrono::steady_clock::now() - start > kShownBudget) {
            return nullptr;
        }
        return sharpObjectPicture(life, guid, kPictureSide);
    });
    const auto ahead = std::chrono::steady_clock::now();
    for (const std::uint32_t guid : grid.items()) {
        if (std::chrono::steady_clock::now() - ahead > kAheadBudget) {
            break;
        }
        if (!read(guid)) {
            objectPicture(life, guid, kPictureSide);
        }
    }
}

const ts2::tga::Pixels* LotUi::colourPicture(std::uint32_t group, const std::string& model, const std::string& subset, const std::string& material,
                                             std::uint32_t width, std::uint32_t height) {
    constexpr std::uint32_t kMaxPictureSide = 128;
    if (!colourThumbnails_) {
        colourThumbnails_.emplace(objectThumbnailsFile_.empty() ? objectThumbnailsFile_ : objectThumbnailsFile_.parent_path() / "DesignModeThumbnails.package");
    }
    const std::uint32_t key = ts2::content::ObjectThumbnails::colourKey(group, model, subset, material);
    auto it = colourPictures_.find({group, key, width << 16 | height});
    if (it == colourPictures_.end()) {
        std::optional<ts2::tga::Pixels> made;
        if (const auto image = colourThumbnails_->pictureAt(group, key, kMaxPictureSide)) {
            made = fitted(*image, width, height);
        } else if (const auto drawn = drawnColours_.find({group, key}); drawn != drawnColours_.end()) {
            // The game draws the picture of a colour it hasn't cached.
            if (drawn->second) {
                made = fitted(*drawn->second, width, height);
            }
        } else {
            coloursToDraw_.try_emplace({group, key}, PictureToDraw{0, 0, model, subset, material, group, key});
        }
        it = colourPictures_.emplace(std::tuple{group, key, width << 16 | height}, std::move(made)).first;
    }
    return it->second ? &*it->second : nullptr;
}

// Players merge packages, and two recolours of an object in one file can't be told apart by it.
bool LotUi::canEdit(const ts2::content::RecolourChoice& choice) const {
    const std::string token = ts2::content::recolourToken(choice.material);
    const auto isOther = [&](const ts2::content::RecolourChoice& other) {
        return other.custom == choice.custom && ts2::content::recolourToken(other.material) != token;
    };
    return !choice.custom.empty() && !token.empty() &&
           (choice.unsaved || std::ranges::none_of(designStrips_, [&](const auto& strip) { return std::ranges::any_of(strip.choices, isOther); }));
}

std::vector<SwatchStrip::Choices> LotUi::designSwatches(LotLife& life, std::uint32_t side) {
    const auto lower = [](std::string m) {
        std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (m.ends_with("_cres")) {
            m.resize(m.size() - 5);
        }
        return m;
    };
    // Each model's object group, which files its pictures. A choice filed under another model (a
    // subset's materials mesh) takes the object's own.
    std::map<std::string, std::uint32_t> groups;
    std::uint32_t own = 0;
    for (const auto& [model, group] : life.designModels(designObject_)) {
        groups.emplace(lower(model), group);
        own = own != 0 ? own : group;
    }
    // A swatch shows the object's own model in the colour, also when the colour is filed under another.
    std::map<std::string, std::string> drawn;  // by lowercase subset
    for (const auto& d : life.designSubsets(designObject_)) {
        drawn.emplace(lower(d.subset), d.model);
    }
    std::vector<SwatchStrip::Choices> strips;
    for (const auto& strip : designStrips_) {
        SwatchStrip::Choices shown{{}, {}, strip.chosen};
        for (const auto& choice : strip.choices) {
            const auto mine = drawn.find(lower(choice.subset));
            const std::string& model = mine != drawn.end() ? mine->second : choice.model;
            const auto owner = groups.find(lower(model));
            const std::uint32_t group = owner != groups.end() ? owner->second : own;
            shown.pictures.push_back(colourPicture(group, model, choice.subset, choice.material, side, side));
            shown.editable.push_back(designDialog_.brushShown() && canEdit(choice));
            if (!coloursChanged_.empty() && choice.custom == coloursChanged_) {
                const std::uint32_t key = ts2::content::ObjectThumbnails::colourKey(group, model, choice.subset, choice.material);
                coloursToDraw_.insert_or_assign({group, key}, PictureToDraw{0, 0, model, choice.subset, choice.material, group, key});
            }
        }
        strips.push_back(std::move(shown));
    }
    return strips;
}

bool LotUi::openDesign(LotLife& life, std::uint32_t object, int x, int y, std::int32_t cost) {
    constexpr std::uint32_t kCostLine = 0x00930015;  // string id, leakcheck: ok
    const auto sale = life.handSale(object);
    designStrips_ = life.designStrips(object);
    ts2::content::leaveOutCustomColours(designStrips_);
    if (!sale || designStrips_.empty()) {
        return false;
    }
    designObject_ = object;
    designAt_ = {x, y};
    takenOff_.clear();
    const auto strips = designSwatches(life);
    std::string line = screen_.data().text(kUiText, kCostLine);
    if (const auto at = line.find("%s"); at != std::string::npos) {
        line.replace(at, 2, fundsText(cost));
    }
    if (!designDialog_.open(screen_, x, y, life.objectName(sale->guid), line, strips)) {
        return false;
    }
    checkDesignColours(life);
    return true;
}

void LotUi::refreshDesign(LotLife& life, const std::filesystem::path& picked, std::int32_t cost) {
    std::vector<std::pair<std::string, ts2::content::RecolourChoice>> before;
    for (std::size_t k = 0; k < designStrips_.size(); ++k) {
        if (const auto* choice = designChoice(k)) {
            before.emplace_back(designStrips_[k].subset, *choice);
        }
    }
    const auto place = designDialog_.place(screen_);
    auto takenOff = takenOff_;
    designDialog_.close(screen_);
    if (!openDesign(life, designObject_, designAt_[0], designAt_[1], cost)) {
        return;
    }
    designDialog_.moveTo(screen_, place[0], place[1]);
    takenOff_ = std::move(takenOff);
    leaveOutTakenOff();
    auto chosen = pickedFrom(picked);
    for (std::size_t k = 0; k < designStrips_.size(); ++k) {
        const auto& strip = designStrips_[k];
        const auto had = std::ranges::find(before, strip.subset, [](const auto& b) { return b.first; });
        if (had == before.end() || (chosen[k] < strip.choices.size() && !picked.empty() && ts2::content::recolourPlace(strip.choices[chosen[k]]) == picked)) {
            continue;
        }
        const auto same = std::ranges::find_if(strip.choices, [&](const auto& c) { return c.material == had->second.material && c.own == had->second.own; });
        if (same != strip.choices.end()) {
            chosen[k] = static_cast<std::size_t>(same - strip.choices.begin());
        }
    }
    designDialog_.showChoices(designSwatches(life), chosen);
    checkDesignColours(life);
}

namespace {

std::string choiceName(const ts2::content::RecolourChoice& choice) { return choice.material + (choice.own ? "*" : ""); }

} // namespace

LotUi::DesignList LotUi::designList(LotLife& life) {
    DesignList out{designSwatches(life), {}, {}};
    for (const auto& strip : designStrips_) {
        auto& names = out.names.emplace_back();
        auto& files = out.files.emplace_back();
        for (const auto& choice : strip.choices) {
            names.push_back(choiceName(choice));
            files.push_back(ts2::content::recolourPlace(choice));
        }
    }
    return out;
}

std::vector<std::string> LotUi::designPicks() const {
    std::vector<std::string> out;
    for (std::size_t k = 0; k < designStrips_.size(); ++k) {
        const auto* choice = designChoice(k);
        out.push_back(choice != nullptr ? choiceName(*choice) : std::string());
    }
    return out;
}

void LotUi::pickDesign(LotLife& life, const std::vector<std::string>& names) {
    std::vector<std::size_t> chosen;
    for (std::size_t k = 0; k < designStrips_.size(); ++k) {
        const auto& choices = designStrips_[k].choices;
        const auto found = std::ranges::find_if(choices, [&](const auto& c) { return k < names.size() && choiceName(c) == names[k]; });
        chosen.push_back(static_cast<std::size_t>(found - choices.begin()));
    }
    designDialog_.showChoices(designSwatches(life), chosen);
}

void LotUi::relistDesign(LotLife& life) {
    const auto picks = designPicks();
    auto strips = life.designStrips(designObject_);
    ts2::content::leaveOutCustomColours(strips);
    if (strips.size() == designStrips_.size()) {
        designStrips_ = std::move(strips);
        leaveOutTakenOff();
        pickDesign(life, picks);
    }
}

std::vector<std::size_t> LotUi::pickedFrom(const std::filesystem::path& place) const {
    std::vector<std::size_t> out;
    for (const auto& strip : designStrips_) {
        const auto made = std::ranges::find_if(strip.choices, [&](const auto& c) { return !place.empty() && ts2::content::recolourPlace(c) == place; });
        out.push_back(made != strip.choices.end() ? static_cast<std::size_t>(made - strip.choices.begin()) : strip.chosen);
    }
    return out;
}

std::vector<std::size_t> LotUi::designOf(LotLife& life, std::uint32_t object, const std::filesystem::path& picked) {
    designStrips_ = life.designStrips(object);
    designObject_ = object;
    return pickedFrom(picked);
}

std::vector<SwatchStrip::Choices> LotUi::productColours(LotLife& life, std::uint32_t object, std::uint32_t side) {
    designStrips_ = life.designStrips(object);
    ts2::content::leaveOutCustomColours(designStrips_);
    designObject_ = object;
    return designSwatches(life, side);
}

std::vector<ts2::content::RecolourChoice> LotUi::designedColours(bool replaced) const { return designedColours(designDialog_.chosen(), replaced); }

std::vector<ts2::content::RecolourChoice> LotUi::designedColours(const std::vector<std::size_t>& chosen, bool replaced) const {
    std::vector<ts2::content::RecolourChoice> out;
    for (std::size_t k = 0; k < designStrips_.size() && k < chosen.size(); ++k) {
        const auto& strip = designStrips_[k];
        if (chosen[k] != strip.chosen && chosen[k] < strip.choices.size()) {
            const std::size_t at = replaced ? strip.chosen : chosen[k];
            out.push_back(at < strip.choices.size() ? strip.choices[at] : strip.unlisted);
        }
    }
    return out;
}

std::optional<LotUi::FloorChoice> LotUi::floorChoice() const {
    const auto it = std::find_if(coverings_.begin(), coverings_.end(), [&](const auto& c) {
        return c.guid == floorChosen_ && c.kind == ts2::content::CoveringKind::Floor;
    });
    if (floorChosen_ == 0 || it == coverings_.end()) {
        return std::nullopt;
    }
    return FloorChoice{ts2::content::coveringPictureName(it->guid), it->cost};
}

std::optional<LotUi::FloorChoice> LotUi::wallCoveringChoice() const {
    const auto it = std::find_if(coverings_.begin(), coverings_.end(), [&](const auto& c) {
        return c.guid == wallCoveringChosen_ && c.kind == ts2::content::CoveringKind::Wall;
    });
    if (wallCoveringChosen_ == 0 || it == coverings_.end()) {
        return std::nullopt;
    }
    return FloorChoice{ts2::content::coveringPictureName(it->guid), it->cost};
}

std::optional<int> LotUi::wallCoveringPrice(const std::string& pattern) const {
    const auto* found = covering(pattern, ts2::content::CoveringKind::Wall);
    return found != nullptr ? std::optional<int>(found->cost) : std::nullopt;
}

std::optional<int> LotUi::floorPrice(const std::string& pattern) const {
    const auto* found = covering(pattern, ts2::content::CoveringKind::Floor);
    return found != nullptr ? std::optional<int>(found->cost) : std::nullopt;
}

void LotUi::eyedropCovering(const ts2::content::Covering& covering) {
    if (mode_ != Mode::Build) {
        setMode(Mode::Build);
    }
    const bool wall = covering.kind == ts2::content::CoveringKind::Wall;
    buildPanel_.showCovering(covering.guid, wall);
    (wall ? wallCoveringChosen_ : floorChosen_) = covering.guid;
    (wall ? wallCoveringPicked_ : floorPicked_) = true;
}

void LotUi::eyedropItem(std::uint32_t guid, bool build) {
    // Fireplaces have no build type but are listed in Build mode.
    const Mode mode = build || scriptedItems_.contains(guid) ? Mode::Build : Mode::Buy;
    if (mode_ != mode) {
        setMode(mode);
    }
    eyedropShown_ = guid;
}

void LotUi::eyedropFence(std::uint32_t guid) {
    if (mode_ != Mode::Build) {
        setMode(Mode::Build);
    }
    fenceEyedropped_ = guid;
}

void LotUi::eyedropAwning(std::int32_t id) {
    if (!awningKinds_.empty() && awningName(id).empty()) {
        return;
    }
    if (mode_ != Mode::Build) {
        setMode(Mode::Build);
    }
    awningEyedropped_ = id;
}

std::string LotUi::awningName(std::int32_t id) const {
    const auto kind = std::ranges::find(awningKinds_, id, [](const auto& k) { return k.first.id; });
    return kind != awningKinds_.end() ? kind->second.name : std::string{};
}

std::string LotUi::fenceName(std::uint32_t guid) const {
    for (const auto* list : {&fences_, &halfWalls_, &greenhouseWalls_}) {
        for (const auto& f : *list) {
            if (f.guid == guid) {
                return f.name;
            }
        }
    }
    return {};
}

void LotUi::eyedropStaircase(std::int32_t id, std::uint32_t topStep) {
    if (mode_ != Mode::Build) {
        setMode(Mode::Build);
    }
    staircaseChosen_ = id;
    eyedropShown_ = topStep;
    eyedropStaircase_ = true;
}

const ts2::content::Covering* LotUi::covering(const std::string& pattern, ts2::content::CoveringKind kind) const {
    std::string name = pattern;
    std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const bool wall = kind == ts2::content::CoveringKind::Wall;
    // A name of up to 8 hex digits is the covering's GUID, leading zeros or not.
    if (!name.empty() && name.size() <= 8 && name.find_first_not_of("0123456789abcdef") == std::string::npos) {
        if (const auto it = coveringByGuid_.find({wall, static_cast<std::uint32_t>(std::stoul(name, nullptr, 16))}); it != coveringByGuid_.end()) {
            return &coverings_[it->second];
        }
    }
    for (const std::string& file : {name, std::string(wall ? "wall_" : "floor_") + name}) {
        if (const auto it = coveringByFile_.find({wall, file}); it != coveringByFile_.end()) {
            return &coverings_[it->second];
        }
    }
    return nullptr;
}

namespace {

std::vector<ts2::content::RecolourChoice> changedColours(const std::vector<ts2::content::RecolourStrip>& strips, const std::vector<std::size_t>& chosen) {
    std::vector<ts2::content::RecolourChoice> out;
    for (std::size_t k = 0; k < strips.size() && k < chosen.size(); ++k) {
        if (chosen[k] != strips[k].chosen && chosen[k] < strips[k].choices.size()) {
            out.push_back(strips[k].choices[chosen[k]]);
        }
    }
    return out;
}

} // namespace

std::vector<ts2::content::RecolourChoice> LotUi::boughtColours() {
    return boughtFrom_ != nullptr ? changedColours(buyStrips_, boughtFrom_->chosenColours()) : std::vector<ts2::content::RecolourChoice>{};
}

std::vector<ts2::content::RecolourChoice> LotUi::rewardColours() {
    const auto shown = shownStrips_.find(rewardDescribed_);
    return shown != shownStrips_.end() ? changedColours(shown->second.strips, panel_.rewards().rewardColours())
                                       : std::vector<ts2::content::RecolourChoice>{};
}

std::vector<CatalogGrid::Strip> LotUi::colourStrips(LotLife& life, std::uint32_t guid, bool forBuying) {
    constexpr std::uint16_t kModelNames = 0x85;
    constexpr std::size_t kModelIndexLow = 0x48, kModelIndexHigh = 0x49;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(guid);
    if (type == nullptr) {
        return {};
    }
    // A multi-tile object's colours are its parts' models'.
    std::vector<const ts2::sim::ObjectType*> types{type};
    if (type->definition.isMultiTileMaster()) {
        types = code.multiTileParts(*type);
    }
    // A model name as the recolours and the models' string tables may each write it.
    const auto bare = [](std::string m) {
        std::transform(m.begin(), m.end(), m.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (m.ends_with("_cres")) {
            m.resize(m.size() - 5);
        }
        return m;
    };
    std::vector<std::string> models;
    std::map<std::string, std::uint32_t> groups;  // each model's object group, which files its pictures
    for (const auto* t : types) {
        const auto& d = t->definition;
        const std::uint32_t index = d.field(kModelIndexLow) | static_cast<std::uint32_t>(d.field(kModelIndexHigh)) << 16;
        if (auto name = code.dataName(t->group, kModelNames, index); name && !name->empty()) {
            groups.emplace(bare(*name), t->group);
            models.push_back(std::move(*name));
        }
    }
    std::vector<CatalogGrid::Strip> strips;
    const auto subsets = life.designSubsetsOf(models, guid);
    std::map<std::string, std::string> drawn;  // each subset's own model, which its swatches show
    for (const auto& d : subsets) {
        drawn.emplace(bare(d.subset), d.model);
    }
    auto found = ts2::content::recolourStrips(life.simulation().recolours(), subsets);
    ts2::content::leaveOutCustomColours(found);
    shownStrips_[guid] = {found, drawn};
    if (forBuying) {
        buyStrips_ = found;
    }
    for (const auto& strip : found) {
        CatalogGrid::Strip shown{{}, {}, strip.chosen};
        for (const auto& choice : strip.choices) {
            const auto mine = drawn.find(bare(choice.subset));
            const std::string& model = mine != drawn.end() ? mine->second : choice.model;
            const auto owner = groups.find(bare(model));
            const std::uint32_t group = owner != groups.end() ? owner->second : type->group;
            shown.pictures.push_back(colourPicture(group, model, choice.subset, choice.material, kSwatchSide, kSwatchSide));
            shown.large.push_back(colourPicture(group, model, choice.subset, choice.material, kDescriptionPictureSide, kDescriptionPictureSide));
        }
        strips.push_back(std::move(shown));
    }
    return strips;
}

// While the hand holds an object, the held object's panel takes the place of the Buy or Build
// panel. Its Buy or Build half shows the object's picture, and its catalog name over the line telling
// what it sells for (UI text 0x88 line 5).
void LotUi::showHeld(LotLife& life) {
    constexpr std::uint32_t kBuyHalf = 0xA, kBuildHalf = 0xB, kText = 1, kPicture = 3;
    constexpr std::uint32_t kSellLine = 0x00880005;  // string id, leakcheck: ok
    if (held_ < 0 || loaded_ < 2) {
        return;
    }
    const bool shown = heldObject_ != 0 && (mode_ == Mode::Buy || mode_ == Mode::Build) && !hidden_;
    const bool build = mode_ == Mode::Build;
    const auto showPanel = [&](int panel, bool show) {
        if (panel >= 0) {
            screen_.setVisible(panel, show);
        }
    };
    if (shown) {
        showPanel(buy_, false);
        showPanel(build_, false);
    } else if (screen_.visible(held_)) {
        showPanel(buy_, mode_ == Mode::Buy && !hidden_);
        showPanel(build_, build && !hidden_);
        heldFilled_ = 0;
    }
    screen_.setVisible(held_, shown);
    if (!shown || (heldFilled_ == heldObject_ && heldInBuild_ == build)) {
        return;
    }
    const auto sale = life.handSale(heldObject_);
    if (!sale) {
        return;
    }
    heldFilled_ = heldObject_;
    heldInBuild_ = build;
    const int buyHalf = child(screen_, held_, kBuyHalf), buildHalf = child(screen_, held_, kBuildHalf);
    screen_.setVisible(buyHalf, !build);
    screen_.setVisible(buildHalf, build);
    const int half = build ? buildHalf : buyHalf;
    std::string line = screen_.data().text(kUiText, kSellLine);
    if (const auto at = line.find("%s"); at != std::string::npos) {
        line.replace(at, 2, fundsText(sale->value));
    }
    // The line breaks before "(press ESC to cancel)" with a carriage return alone.
    for (std::size_t at = line.find('\r'); at != std::string::npos; at = line.find('\r', at)) {
        if (at + 1 < line.size() && line[at + 1] == '\n') {
            line.erase(at, 1);
        } else {
            line[at] = '\n';
        }
    }
    // A diagonal door or window isn't in the catalog and shows its straight version.
    const std::uint32_t shownItem = life.eyedropGuid(heldObject_).value_or(sale->guid);
    screen_.setText(child(screen_, half, kText), (shownItem == sale->guid ? objectText(life, heldObject_, 0) : life.objectName(shownItem)) + "\n\n" + line);
    const int picture = child(screen_, half, kPicture);
    if (picture >= 0) {
        const auto w = static_cast<std::uint32_t>(screen_.width(picture)), h = static_cast<std::uint32_t>(screen_.height(picture));
        // A recoloured object shows its colour's picture.
        const ts2::tga::Pixels* pixels = nullptr;
        if (const auto colour = shownItem == sale->guid ? life.handRecolourOf(heldObject_) : std::nullopt) {
            pixels = colourPicture(colour->second, colour->first.model, colour->first.subset, colour->first.material, w, h);
        }
        if (const std::uint32_t graphic = shownItem == sale->guid ? life.changedGraphic(heldObject_) : 0; pixels == nullptr && graphic != 0) {
            pixels = objectPicture(life, shownItem, w, h, graphic);
        }
        if (pixels == nullptr) {
            pixels = objectPicture(life, shownItem, w, h);
        }
        screen_.setImage(picture, pixels != nullptr ? *pixels : ts2::tga::Pixels{});
    }
}

const LotUi::SharedButtons* LotUi::sharedButtons() const {
    static constexpr SharedButtons kBuy{0xCC607031, 0xCC607030, 0xCC607032, 0xAE, 0xCC607035, 0xCC607036, 0xCC6070AF, 0xCC607033, 0xCC607034};
    static constexpr SharedButtons kBuild{0xA5, 0xAB, 0xA4, 0xAE, 0xAA, 0xA3, 0xAF, 0xA1, 0xA2};
    return mode_ == Mode::Buy ? &kBuy : mode_ == Mode::Build ? &kBuild : nullptr;
}

// The shown panel's tool buttons: the tool in use shows pressed (the hand only while it holds no
// catalog item), and the undo and redo arrows can be pressed while the history has a change for them.
void LotUi::showBuyTools() {
    const SharedButtons* b = sharedButtons();
    const int panel = mode_ == Mode::Buy ? buy_ : build_;
    if (b == nullptr || panel < 0) {
        return;
    }
    screen_.setChecked(screen_.find(panel, b->hand), !buying_ && tool_ == Tool::Hand);
    screen_.setChecked(screen_.find(panel, b->design), tool_ == Tool::Design);
    screen_.setChecked(screen_.find(panel, b->eyedropper), tool_ == Tool::Eyedropper);
    screen_.setChecked(screen_.find(panel, b->sledgehammer), tool_ == Tool::Sledgehammer);
    screen_.setEnabled(screen_.find(panel, b->eyedropper), !dormLimit_);
    screen_.setEnabled(screen_.find(panel, b->sledgehammer), !dormLimit_);
    screen_.setChecked(screen_.find(panel, b->topDown), topDownView_);
    screen_.setChecked(screen_.find(panel, b->ceiling), ceilingView_);
    screen_.setEnabled(screen_.find(panel, b->undo), canUndo_);
    screen_.setEnabled(screen_.find(panel, b->redo), canRedo_);
    if (mode_ == Mode::Build) {
        buildPanel_.setWallTool(tool_ == Tool::Wall);
        buildPanel_.setRailingTool(tool_ == Tool::Railing);
    }
}

void LotUi::offerToInventory(LotLife& life, std::uint32_t guid) {
    constexpr std::uint32_t kOfferPicture = 120;  // the offer's picture window is this size
    offered_ = guid;
    offerStale_ = false;
    const auto* held = heldObject_ != 0 ? life.simulation().world().find(static_cast<std::int16_t>(heldObject_)) : nullptr;
    const bool isHeld = held != nullptr && held->definition.guid() == guid;
    panel_.rewards().showAdd(isHeld ? objectText(life, heldObject_, 0) : life.objectName(guid), objectPicture(life, guid, kOfferPicture));
}

void LotUi::showReward(LotLife& life, const RewardsPanel::Picked& picked) {
    constexpr std::uint32_t kPictureSide = 117;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(picked.guid);
    if (type == nullptr) {
        return;
    }
    const auto& d = type->definition;
    const auto set = d.field(ts2::objd::field::kCatalogStringsId);
    RewardPopup::Item item;
    item.name = life.objectName(picked.guid);
    item.text = code.catalogString(type->group, set, 1).value_or("");
    item.ratings = catalogRatings(d);
    if (picked.from == RewardsPanel::From::Aspiration) {
        item.price = ts2::content::groupedNumber(d.field(ts2::objd::field::kPrice));
    }
    item.canHave = picked.canHave;
    if (const auto* picture = objectPicture(life, picked.guid, kPictureSide)) {
        item.picture = *picture;
    }
    // Only a career reward in the hand can be swapped for another colour yet.
    rewardDescribed_ = picked.from == RewardsPanel::From::Career ? picked.guid : 0;
    if (rewardDescribed_ != 0) {
        item.strips = colourStrips(life, picked.guid, false);
    }
    panel_.rewards().startRewardPopup(std::move(item), picked.slot);
}

void LotUi::showInventoryItem(LotLife& life, std::uint32_t object, const RewardsPanel::Picked& picked) {
    constexpr std::size_t kGiver = 0x63;               // object data: the neighbor who gave it
    constexpr std::uint32_t kItemPictureSide = 117;    // the popup's picture window is this size
    constexpr const char* kWorthGap = "   ";            // the name and its worth are one line, three spaces apart
    auto& code = life.simulation().code();
    const auto* o = life.simulation().world().find(static_cast<std::int16_t>(object));
    const auto* type = o != nullptr ? code.objectType(o->definition.guid()) : nullptr;
    if (type == nullptr) {
        return;
    }
    if (picked.count > 1) {
        StackPopup::Item one{objectText(life, object, 0), objectText(life, object, 1), std::nullopt};
        if (const auto* picture = objectPicture(life, o->definition.guid(), kItemPictureSide)) {
            one.picture = *picture;
        }
        const auto count = static_cast<std::size_t>(picked.count);
        if (picked.handedOver) {
            panel_.rewards().refillStackPopup(std::move(one), o->definition.guid(), count);
        } else if (picked.stackPlace) {
            panel_.rewards().showStackItem(one, *picked.stackPlace);
        } else {
            panel_.rewards().startStackPopup(std::move(one), o->definition.guid(), count, count - 1, picked.slot);
        }
        return;
    }
    RewardsPanel::ItemPopup item;
    item.name = objectText(life, object, 0);
    if (const auto worth = life.saleValue(object); worth && *worth > 0 && !life.isAspirationReward(object)) {
        item.name += kWorthGap + fundsText(*worth);
    }
    item.text = objectText(life, object, 1);
    if (const std::int16_t giver = o->data[kGiver]; giver != 0) {
        if (const auto name = life.neighborName(giver)) {
            item.giver = name->first;
        }
    }
    if (const auto* picture = objectPicture(life, o->definition.guid(), kItemPictureSide)) {
        item.picture = *picture;
    }
    panel_.rewards().startItemPopup(std::move(item), picked.slot);
}

namespace {

constexpr std::uint32_t kCartClothes = 0x1085F757, kCartFood = 0x708F26ED;
constexpr std::uint16_t kCartTexts = 2000;

std::string cartItemName(LotLife& life, const ts2::sim::InventoryToken& token) {
    constexpr std::size_t kPriceHigh = 1, kPriceLow = 2, kOutfit = 10, kFirstPiece = 13, kPieceValues = 8;
    static constexpr std::array<std::pair<int, std::size_t>, 5> kOutfitLines{{{2, 5}, {3, 7}, {4, 3}, {5, 4}, {11, 6}}};
    constexpr std::size_t kOtherClothes = 2, kGroceries = 2;
    auto& code = life.simulation().code();
    const auto* type = code.objectType(token.guid);
    if (type == nullptr) {
        return {};
    }
    const auto line = [&](std::size_t at) { return code.catalogString(type->group, kCartTexts, at).value_or(""); };
    const std::string price = fundsText(ts2::sim::propertyOf(token, kPriceHigh) * 10000 + ts2::sim::propertyOf(token, kPriceLow));
    if (token.guid == kCartClothes) {
        const auto found = std::ranges::find(kOutfitLines, ts2::sim::propertyOf(token, kOutfit), [](const auto& o) { return o.first; });
        const std::size_t pieces = (std::max(token.properties.size(), kFirstPiece) - kFirstPiece) / kPieceValues;
        return ts2::content::formatted(line(found != kOutfitLines.end() ? found->second : kOtherClothes), {std::to_string(pieces), price});
    }
    return token.guid == kCartFood ? ts2::content::formatted(line(kGroceries), {price}) : life.objectName(token.guid);
}

} // namespace

void LotUi::showCartItem(LotLife& life, const RewardsPanel::Picked& picked) {
    constexpr std::uint32_t kPictureSide = 117;
    const auto& items = life.cart().items();
    if (!picked.stackPlace || *picked.stackPlace >= items.size()) {
        return;
    }
    const auto& token = *items[*picked.stackPlace];
    auto& code = life.simulation().code();
    const auto* type = code.objectType(token.guid);
    if (type == nullptr) {
        return;
    }
    RewardsPanel::ItemPopup item;
    item.name = cartItemName(life, token);
    item.text = token.guid == kCartClothes || token.guid == kCartFood ? code.catalogString(type->group, kCartTexts, 1).value_or("")
                                                                      : life.objectDescription(token.guid);
    if (const auto* picture = objectPicture(life, token.guid, kPictureSide)) {
        item.picture = *picture;
    }
    panel_.rewards().startItemPopup(std::move(item), picked.slot);
}

RewardsPanel::Sim LotUi::rewardsOf(LotLife& life, std::int16_t sim) {
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    RewardsPanel::Sim rewards;
    rewards.id = sim;
    rewards.aspiration = life.aspiration();
    if (const auto token = life.inventoryValue(sim, kAspirationToken); token && *token > 0) {
        rewards.aspiration = static_cast<std::int16_t>(rewards.aspiration ^ *token);
    }
    rewards.careerTab = value(kAge) > 15 && value(kYoungAdult) == 0;
    rewards.aspirationTab = value(kAge) >= 2;
    const auto titled = [this](std::int16_t title, const std::string& name) { return titledName(title, name); };
    for (auto& object : life.inventoryObjects(sim, titled)) {
        rewards.inventory.push_back(
            {sharpObjectPicture(life, object.guid, kSmallRewardPicture), object.count, true, 0, nullptr, object.guid, std::move(object.name)});
    }
    life.openCart(panel_.cartTab() ? sim : std::int16_t{0});
    for (const auto& token : life.cart().items()) {
        rewards.cart.push_back(
            {sharpObjectPicture(life, token->guid, kSmallRewardPicture), 1, true, 0, nullptr, token->guid, cartItemName(life, *token)});
    }
    rewards.canBuild = buildBuyAllowed_;
    rewards.careerTab = rewards.careerTab && buildBuyAllowed_;
    rewards.aspirationTab = rewards.aspirationTab && buildBuyAllowed_;
    rewards.cartTab = life.carriesPurchases(sim) || life.cart().canUndo();

    // The reward objects are the catalog's with OBJD field 0x28 bit 0x400 (aspiration) or 0x800
    // (career), cheapest first. Parts of larger objects aren't in the catalog.
    auto& code = life.simulation().code();
    if (!rewardObjects_) {
        rewardObjects_.emplace();
        std::vector<const ts2::sim::ObjectType*> aspiration, career;
        for (const std::uint32_t guid : code.objectTypeGuids()) {
            const auto* type = code.objectType(guid);
            if (type == nullptr || (type->definition.field(ts2::objd::field::kMultiTileMasterId) != 0 &&
                                    type->definition.field(ts2::objd::field::kMultiTileSubIndex) != 0xFFFF)) {
                continue;
            }
            const std::uint16_t kind = type->definition.field(kRewardKind);
            if (kind & kAspirationReward) {
                aspiration.push_back(type);
            } else if (kind & kCareerReward) {
                career.push_back(type);
            }
        }
        for (auto [types, out] : {std::pair{&aspiration, &rewardObjects_->first}, std::pair{&career, &rewardObjects_->second}}) {
            std::stable_sort(types->begin(), types->end(), [](const auto* a, const auto* b) {
                return a->definition.field(ts2::objd::field::kPrice) < b->definition.field(ts2::objd::field::kPrice);
            });
            for (const auto* type : *types) {
                out->push_back(type->definition.guid());
            }
        }
    }
    // Aspiration rewards cost points (person data 0xA1 times 10). Career rewards are the ones the
    // Sim's career has given it.
    rewards.points = std::max(0, value(kRewardPoints) * 10);
    for (const std::uint32_t guid : rewardObjects_->first) {
        const auto* type = code.objectType(guid);
        const int price = type ? type->definition.field(ts2::objd::field::kPrice) : 0;
        rewards.aspirationRewards.push_back({sharpObjectPicture(life, guid, kSmallRewardPicture), 1, price <= rewards.points, price, nullptr, guid, {}});
    }
    for (const std::uint32_t guid : rewardObjects_->second) {
        rewards.careerRewards.push_back(
            {sharpObjectPicture(life, guid, kLargeRewardWidth, kLargeRewardHeight), 1, life.hasCountedToken(sim, guid), 0, careerIcon(life, guid), guid,
             life.objectName(guid)});
    }
    // The lifetime aspiration tree comes with Free Time. It has levels to spend when person data
    // 0xD9 is above 0xDA.
    rewards.lifetimeTree = (life.simulation().installedPacks() & kFreeTime) != 0;
    rewards.lifetimeLevels = value(kLifetimeLevels) > value(kLifetimeLevelsSpent);
    return rewards;
}

std::vector<MemoriesPage::Memory> LotUi::panelMemories(LotLife& life, std::int16_t sim) {
    // A memory's picture is image 1 of its object's group, as the game's thumbnail service takes it.
    constexpr std::uint32_t kPicture = 1, kMaxPictureSide = 256;
    std::vector<MemoriesPage::Memory> out;
    for (const auto& m : life.memories(sim)) {
        auto picture = memoryPictures_.find(m.pictureGroup);
        if (picture == memoryPictures_.end()) {
            picture = memoryPictures_.emplace(m.pictureGroup, life.simulation().code().image(m.pictureGroup, kPicture, kMaxPictureSide)).first;
        }
        MemoriesPage::Memory shown;
        shown.name = m.name;
        shown.description = m.description;
        shown.subjectName = m.subjectFullName;
        shown.good = m.good;
        shown.picture = picture->second ? &*picture->second : nullptr;
        // A Sim's portrait, or the picture of the object (career, ...) the memory is about.
        shown.subjectPicture = m.subjectNeighbor != 0 ? targetPicture(memoryPortraits_, life, m.subjectNeighbor)
                               : m.subject != 0       ? characterObjectPicture(life, m.subject, kMemoryPortraitSize)
                                                      : nullptr;
        out.push_back(std::move(shown));
    }
    return out;
}

// The season meters show the neighborhood's weather record: its current quadrant and the season's
// days, against the standard length of the current quadrant's season (Controller - Climate's
// constants 0x1016, 5 days when missing), and each quadrant's season from the neighborhood's record.
void LotUi::showSeasons(LotLife& life) {
    constexpr std::uint32_t kClimateController = 0x322E8B61;
    constexpr std::uint16_t kSeasonLengths = 0x1016;
    constexpr int kDefaultLength = 5;
    auto& world = life.simulation().world();
    const auto id = world.neighborhoodId();
    const auto* hood = id ? world.neighborhoodById(*id) : nullptr;
    if (hood == nullptr) {
        return;
    }
    using W = ts2::weather::Weather;
    const auto& values = world.weather().values;
    SeasonIndicator::State state;
    state.quadrant = values[W::kSeasonQuadrant];
    state.daysLeft = values[W::kSeasonDaysStandard];
    state.daysAdded = values[W::kSeasonDaysAdditional];
    std::copy(hood->seasons.begin(), hood->seasons.end(), state.seasons.begin());
    state.seasonLength = kDefaultLength;
    if (state.quadrant >= 0 && state.quadrant < 4) {
        const int season = state.seasons[static_cast<std::size_t>(state.quadrant)];
        auto& code = life.simulation().code();
        const auto* type = code.objectType(kClimateController);
        const auto* lengths = type ? code.constants(type->group, kSeasonLengths) : nullptr;
        if (lengths != nullptr && season >= 0 && static_cast<std::size_t>(season) < lengths->size()) {
            state.seasonLength = (*lengths)[static_cast<std::size_t>(season)];
        }
    }
    seasons_.show(state);
    petSeasons_.show(state);
}

std::vector<RelationshipsPanel::Person> LotUi::panelRelationships(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kFuriousToken = 0xCF505AB0, kContactToken = 0x8FCD5705;
    // Only the first singular token whose value 0 is the neighbor counts.
    // BUGFIX: the game reads past the end of a token with only two values. That counts as 0 here.
    const auto furious = life.inventoryTokenValues(sim, kFuriousToken, true);
    const auto contacts = life.inventoryTokenValues(sim, kContactToken, true);
    auto amount = [](const std::vector<std::vector<std::int16_t>>& tokens, std::int16_t neighbor) {
        const auto it = std::find_if(tokens.begin(), tokens.end(), [&](const auto& v) { return v.size() >= 2 && v[0] == neighbor; });
        if (it == tokens.end() || (*it)[1] == 0) {
            return 0.0f;
        }
        const std::int16_t left = it->size() > 2 ? (*it)[2] : std::int16_t{0};
        return static_cast<float>(left) / static_cast<float>((*it)[1]);
    };
    std::vector<RelationshipsPanel::Person> out;
    for (const auto& r : life.relationships(sim)) {
        if (!life.simulation().world().hasOwnCharacter(r.neighbor)) {
            continue;
        }
        RelationshipsPanel::Person p;
        p.neighbor = r.neighbor;
        p.daily = r.daily;
        p.lifetime = r.lifetime;
        p.flags = r.flags;
        p.family = r.familyTie;
        p.household = r.household;
        p.pet = r.species != 0;
        p.species = r.species;
        p.female = r.female;
        p.enemy = amount(furious, r.neighbor);
        p.contact = amount(contacts, r.neighbor);
        p.coins = r.coins;
        p.skip = r.skip;
        p.chemistry = r.chemistry;
        p.chemistryKey = r.chemistryKey;
        p.sortGroup = r.rank;
        p.picture = targetPicture(relationshipPictures_, life, r.neighbor);
        if (const auto name = life.neighborName(r.neighbor)) {
            p.name = app::fullName(name->first, name->last);
            p.sortName = foldedCase(name->last);
            p.sortName2 = foldedCase(name->first);
        }
        out.push_back(std::move(p));
    }
    return out;
}

// The Aspiration Meter popup's texts, as the game fills them: the lines with the Sim's first name,
// the level's name by age, aspiration, level and gender with "(Gold)" or "(Platinum)" when the
// meter is that high, and the lifetime want the neighborhood saved for the Sim.
AspirationPopup::Content LotUi::aspirationPopupContent(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kLiveText = 0x7F96C284, kPanelText = 0x91, kValues = 0x9F;
    constexpr std::uint32_t kLevelLine = 0x18, kGold = 0x26, kPlatinum = 0x27, kLifetimeLine = 8;
    constexpr std::size_t kLifeStage = 0x3A, kGender = 0x41, kAspiration = 0x2E, kScore = 0xA2;
    auto text = [&](std::uint32_t table, std::uint32_t n) { return screen_.data().text(kLiveText, table << 16 | n); };
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    AspirationPopup::Content content;
    const std::string first = life.simName(sim).first;
    content.levelLine = ts2::content::formatted(text(kPanelText, kLevelLine), {first});
    content.lifetimeLine = ts2::content::formatted(text(kValues, kLifetimeLine), {first});

    std::int16_t aspiration = value(kAspiration);
    if (const auto secondary = life.inventoryValue(sim, kAspirationToken); secondary && *secondary > 0) {
        aspiration = static_cast<std::int16_t>(aspiration ^ *secondary);
    }
    const std::int16_t stage = value(kLifeStage);
    const std::array<std::int32_t, 7>* levels = nullptr;
    if (const auto* definitions = life.simulation().world().wantDefinitions()) {
        if (const auto it = definitions->aspirationLevels.find(ts2::sim::wantAgeCode(stage)); it != definitions->aspirationLevels.end()) {
            levels = &it->second;
        }
    }
    const std::int32_t score = value(kScore) * 10;
    // Without its age's levels a Sim counts as normal.
    const std::int32_t band = levels != nullptr ? ts2::sim::aspirationBand(*levels, score) : 2;
    if (const std::uint32_t name = aspirationLevelName(stage, value(kGender) != 0, aspiration, band)) {
        content.level = screen_.data().text(kAspirationTextGroup, name);
    }
    const std::int32_t meter = levels != nullptr ? ts2::sim::aspirationLevel(*levels, score) : 0;
    if (meter >= 75) {
        content.level += " " + text(kPanelText, kPlatinum);
    } else if (meter >= 50) {
        content.level += " " + text(kPanelText, kGold);
    }

    // The lifetime want: its name with its values on the line under it, its blurb and its icon.
    if (const auto* want = life.simulation().world().lifetimeWant(life.neighborId(sim))) {
        if (const auto* d = life.wantDefinition(want->guid)) {
            WantsPanel::Want p;
            wantPopupTexts(life, *want, *d, p);
            AspirationPopup::Lifetime lifetime;
            // The tooltip is the name and a line for each value. Here the values share one line.
            lifetime.name = p.tip;
            if (const auto firstBreak = lifetime.name.find('\n'); firstBreak != std::string::npos) {
                std::replace(lifetime.name.begin() + static_cast<std::ptrdiff_t>(firstBreak) + 1, lifetime.name.end(), '\n', ' ');
            }
            lifetime.blurb = p.description;
            lifetime.icon = d->primaryIcon;
            lifetime.fulfilled = !want->tail.empty() && want->tail[0] != 0;
            content.lifetime = std::move(lifetime);
        }
    }
    return content;
}

// A contact is a Sim named in value 0 of a contact token whose value 2 over value 1 is above 0.001.
int LotUi::contactsNotFriends(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kContactToken = 0x8FCD5705;
    constexpr std::int16_t kFriend = 0x10, kBestFriend = 0x20;
    const auto contacts = life.inventoryTokenValues(sim, kContactToken);
    int count = 0;
    for (const auto& r : life.relationships(sim)) {
        if ((r.flags & (kFriend | kBestFriend)) != 0) {
            continue;
        }
        const auto contact = std::find_if(contacts.begin(), contacts.end(),
                                          [&](const auto& v) { return v.size() > 2 && v[0] == r.neighbor && v[1] != 0; });
        if (contact != contacts.end() && static_cast<float>((*contact)[2]) / static_cast<float>((*contact)[1]) > 0.001f) {
            ++count;
        }
    }
    return count;
}

JobPanel::Friends LotUi::shownJobFriends(LotLife& life, std::int16_t sim) {
    constexpr std::uint64_t kPausedRefreshNs = 1'000'000'000;
    const std::uint64_t tick = life.simulation().world().ticks(), now = ts2::platform::ticksNs();
    KeptJobFriends& kept = keptJobFriends_;
    if (kept.life != &life || kept.sim != sim || kept.tick != tick || now - kept.atNs >= kPausedRefreshNs) {
        kept = {&life, sim, tick, now, jobFriends(life, sim)};
    }
    return kept.friends;
}

std::vector<ts2::sim::TalentBadge> LotUi::talentBadges(LotLife& life, std::int16_t neighbor) {
    const auto* inventory = neighbor != 0 ? life.simulation().world().inventory(ts2::sim::InventoryKind::Neighbor, neighbor) : nullptr;
    return inventory != nullptr ? ts2::sim::talentBadges(*inventory) : std::vector<ts2::sim::TalentBadge>();
}

const ts2::tga::Pixels* LotUi::badgePicture(LotLife& life, const ts2::sim::TalentBadge& badge) {
    constexpr std::uint32_t kSide = 60;
    return objectPicture(life, badge.token, kSide, kSide, static_cast<std::uint32_t>(badge.level));
}

BusinessPanel::Info LotUi::businessInfo(LotLife& life, const ts2::business::Business& business, std::int32_t value, std::int32_t lot) const {
    constexpr std::uint32_t kGlobalGroup = 0x7FD46CD0;
    constexpr std::uint16_t kShopConstants = 0x157;
    constexpr std::size_t kHighestRank = 18;
    auto& sim = life.simulation();
    BusinessPanel::Info info;
    info.rank = business.rank;
    info.value = value;
    info.review = ts2::business::review(business);
    if (const auto* constants = sim.code().constants(kGlobalGroup, kShopConstants); constants != nullptr && kHighestRank < constants->size()) {
        info.highestRank = (*constants)[kHighestRank];
    }
    // The script leaves the stars still needed in temp 0 and those the customers have in temp 1.
    const std::array<std::int16_t, 4> args{static_cast<std::int16_t>(lot), 0, 0, 0};
    if (const auto temps = sim.askGlobalTree("CT - Shop Rank Values", args)) {
        info.stars = {(*temps)[1], (*temps)[0]};
    }
    return info;
}

BusinessPanel::Employee LotUi::businessEmployee(LotLife& life, const ts2::business::Business& business, std::int16_t neighbor) const {
    constexpr std::size_t kGender = 0x41, kWage = 0xC4, kAssignment = 0xC6;
    const auto& world = life.simulation().world();
    const std::int16_t sim = world.neighborData(neighbor, 0).value_or(0);
    std::span<const std::int16_t> data = sim > 0 ? life.personData(sim) : std::span<const std::int16_t>();
    if (const auto* away = world.livePersonData(neighbor); data.empty() && away != nullptr) {
        data = *away;
    }
    const auto value = [&](std::size_t index) { return index < data.size() ? data[index] : std::int16_t{0}; };
    BusinessPanel::Employee out;
    if (const auto name = life.neighborName(neighbor)) {
        out.name = app::fullName(name->first, name->last);
    }
    out.title = JobPanel::jobTitle(data, life.simulation().code());
    out.wage = value(kWage);
    if (const auto employee = business.employees.find(neighbor); employee != business.employees.end()) {
        out.wageLevel = employee->second.wageLevel;
    }
    out.assignment = value(kAssignment);
    out.male = value(kGender) == 0;
    for (std::size_t i = 0; i < out.skills.size(); ++i) {
        out.skills[i] = value(BusinessPanel::kSkills[i]);
    }
    out.badges = talentBadges(life, neighbor);
    return out;
}

void LotUi::openBusinessPerks(LotLife& life, std::int16_t owner) {
    namespace bp = ts2::sim::business_perks;
    constexpr std::uint16_t kTexts = 0x93;
    constexpr std::uint32_t kMostPictureSide = 256;
    auto& world = life.simulation().world();
    auto& code = life.simulation().code();
    const auto name = life.neighborName(owner);
    auto tables = world.scripts() != nullptr ? bp::loadTables(code, *world.scripts()) : std::nullopt;
    if (!name || !tables) {
        return;
    }
    BusinessPerksDialog::Looks looks;
    looks.picture = [this, &code](int perk) {
        auto it = perkPictures_.find(perk);
        if (it == perkPictures_.end()) {
            it = perkPictures_.emplace(perk, code.image(bp::kGroup, static_cast<std::uint32_t>(perk), kMostPictureSide)).first;
        }
        return it->second ? &*it->second : nullptr;
    };
    looks.text = [&code](int perk) { return code.string(bp::kGroup, kTexts, static_cast<std::size_t>(perk - 1)).value_or(""); };
    auto state = bp::load(world, *tables, owner);
    const auto [width, height] = screen_.size();
    businessPerks_.open(screen_, width, height, std::move(state), std::move(*tables), app::fullName(name->first, name->last), std::move(looks));
}

void LotUi::answerBusinessPerks(LotLife& life, bool accepted) {
    namespace bp = ts2::sim::business_perks;
    if (accepted) {
        const bp::State state = businessPerks_.state();
        auto& sim = life.simulation();
        // The game's script gives what comes with a perk: money, influence or its interactions.
        bp::accept(sim.world(), businessPerks_.tables(), state, [&](std::int16_t perk) {
            sim.askGlobalTree("CT - Business Rewards Callback", std::array<std::int16_t, 4>{state.neighbor, perk, 0, 0});
        });
    }
    businessPerks_.close(screen_);
    perkPictures_.clear();
}

void LotUi::showBusiness(LotLife& life) {
    using Page = BusinessPanel::Page;
    using Total = ts2::business::ProfitAndLoss::Total;
    if (businessPanel_.window() < 0) {
        return;
    }
    auto& sim = life.simulation();
    const auto& world = sim.world();
    const ts2::business::Business* business = ts2::sim::seenBusiness(world, sim.globals());
    businessPanel_.enableBuildTools(mode_ != Mode::Options);
    businessPanel_.show(business != nullptr && !hidden_ && mode_ != Mode::Options);
    businessPanel_.tick();
    businessPerks_.tick();
    if (!businessPanel_.shown()) {
        return;
    }
    if (businessPanel_.takePerksClicked()) {
        openBusinessPerks(life, static_cast<std::int16_t>(world.placedLotOwner(world.lotNumber().value_or(0))));
    }
    const std::int32_t value = ts2::business::value(*business, sim.code().familyTunings());
    businessPanel_.showSummary(business->rank, value, business->total(Total::Profit));
    const Page page = businessPanel_.page();
    if (page == Page::BuildTools) {
        businessPanel_.showBuildTools(tool_ == Tool::ForSale && buyOrBuild(),
                                      ts2::sim::shop::percentOverCost(life.shopPrices(), businessPanel_.priceLevel(), business->wholesaleMultiplier));
    }
    fillBusinessPanel(businessPanel_, businessSeen_, life, *business, world.lotNumber().value_or(0));
}

// The family friends a job's promotion counts. Those the Sim has are its family friends and its
// contacts that aren't friends. The next level needs its career's constants 0x1003 entry, one more for
// each Secret Network token saying so, and fewer for each token saying one less friend: one for a
// token whose value 0 is 0 or 1, and one more (or, for value 0 being 2, only one) when values 1 and 2
// name the Sim's career. It is never below 0, and Bigfoot needs none.
JobPanel::Friends LotUi::jobFriends(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kOneMoreFriend = 0x74BF3B69, kOneLessFriend = 0x53FEA775;
    constexpr std::uint16_t kFriendsNeeded = 0x1003;
    constexpr std::size_t kJobLevel = 0x39, kCareerLow = 0x59, kCareerHigh = 0x5A;
    constexpr int kBigfoot = 0x200;
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    JobPanel::Friends friends;
    friends.have = life.familyFriends(sim) + contactsNotFriends(life, sim);
    const auto career = static_cast<std::uint32_t>(static_cast<std::uint16_t>(value(kCareerHigh))) << 16 | static_cast<std::uint16_t>(value(kCareerLow));
    auto& code = life.simulation().code();
    const auto* type = career != 0 ? code.objectType(career) : nullptr;
    if (type == nullptr) {
        return friends;
    }
    int bonus = -static_cast<int>(life.inventoryTokenValues(sim, kOneMoreFriend).size());
    for (const auto& v : life.inventoryTokenValues(sim, kOneLessFriend)) {
        const std::int16_t kind = v.size() > 0 ? v[0] : 0, low = v.size() > 1 ? v[1] : 0, high = v.size() > 2 ? v[2] : 0;
        if (kind < 0 || kind > 2) {
            continue;
        }
        if (kind <= 1) {
            ++bonus;
        }
        if (low != 0 && high != 0 && low == value(kCareerLow) && high == value(kCareerHigh)) {
            ++bonus;
        }
    }
    const auto* needs = code.constants(type->group, kFriendsNeeded);
    const auto next = static_cast<std::size_t>(value(kJobLevel) + 1);
    const int table = needs != nullptr && next < needs->size() ? (*needs)[next] : 0;
    friends.need = (value(kPersonFlags) & kBigfoot) != 0 ? 0 : std::max(0, table - bonus);
    return friends;
}

// The Influence Meter popup's texts. The level is person data 0xB0 kept to 0..4, named by Live text
// table 0x9E (a male and a female line a level). Points are person data 0xB2. The friends still
// needed are the global constants 0x143 entry for the next level, less the Sim's mutual friends,
// and less the friends the business perk Simply Influential counts for, kept at 0 or more, less its
// contacts that aren't friends, again kept at 0 or more.
InfluencePopup::Content LotUi::influencePopupContent(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kLiveText = 0x7F96C284, kLevelNames = 0x9E, kValues = 0x9F;
    constexpr std::uint32_t kLevelLine = 4, kPointsLine = 0xB, kFriendsPlural = 6, kFriendsSingular = 7, kTopLevel = 10;
    constexpr std::uint32_t kInfluenceGroup = 0x7FD46CD0, kInfluenceTuning = 0x143;
    constexpr std::size_t kGender = 0x41;
    constexpr int kTop = 4;
    auto text = [&](std::uint32_t table, std::uint32_t n) { return screen_.data().text(kLiveText, table << 16 | n); };
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    InfluencePopup::Content content;
    const std::string first = life.simName(sim).first;
    content.levelLine = ts2::content::formatted(text(kValues, kLevelLine), {first});
    const std::int16_t rawLevel = value(kInfluenceLevel);
    const int level = std::clamp<int>(rawLevel, 0, kTop);
    content.level = text(kLevelNames, static_cast<std::uint32_t>(level * 2 + 1 + (value(kGender) != 0 ? 1 : 0)));
    content.points = ts2::content::formatted(text(kValues, kPointsLine), {ts2::content::groupedNumber(value(kInfluencePoints))});
    if (rawLevel >= kTop) {
        content.friends = ts2::content::formatted(text(kValues, kTopLevel), {first});
        return content;
    }
    int needed = 0;
    const auto* tuning = life.simulation().code().constants(kInfluenceGroup, kInfluenceTuning);
    if (const auto next = static_cast<std::size_t>(std::max<int>(rawLevel, 0) + 1); tuning != nullptr && next < tuning->size()) {
        namespace perks = ts2::sim::business_perks;
        int friends = life.mutualFriends(sim);
        const auto* perk = life.simulation().code().constants(kInfluenceGroup, perks::kTuning);
        if (perk != nullptr && perk->size() > perks::kInfluenceFriends &&
            perks::has(life.simulation().world(), life.neighborId(sim), "Simply Influential")) {
            friends += (*perk)[perks::kInfluenceFriends];
        }
        needed = std::max(0, (*tuning)[next] - friends);
    }
    needed = std::max(needed - contactsNotFriends(life, sim), 0);
    content.friends = ts2::content::formatted(text(kValues, needed < 2 ? kFriendsSingular : kFriendsPlural), {first, std::to_string(needed)});
    return content;
}

// The Sim's major is a global object whose init stores its major ID in semi-attribute 0 and its focused
// skills (constant 0x102A, flags) in semi-attribute 3. Its ideal careers are the global career
// objects whose "Tuning - Flags" constant 0x1056 entry 2 has bit ID - 1 set, in object list order.
// Majors and careers set object data 0x3B to 0x61 and 0x20.
constexpr std::size_t kObjectKind = 0x3B, kMajorId = 0;
constexpr std::int16_t kMajorKind = 0x61;

MajorPopup::Content LotUi::majorPopupContent(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kMajorLow = 0xAA, kMajorHigh = 0xAB;
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::uint16_t { return index < data.size() ? static_cast<std::uint16_t>(data[index]) : 0; };
    const std::uint32_t guid = static_cast<std::uint32_t>(value(kMajorHigh)) << 16 | value(kMajorLow);
    auto& world = life.simulation().world();
    for (const std::int16_t id : world.listOrder()) {
        const auto* o = world.find(id);
        if (o != nullptr && o->data[kObjectKind] == kMajorKind && o->definition.guid() == guid) {
            return majorContent(life, *o);
        }
    }
    return {};
}

std::array<MajorDialog::Major, MajorDialog::kMajors> LotUi::majors(LotLife& life) {
    std::array<MajorDialog::Major, MajorDialog::kMajors> majors;
    auto& world = life.simulation().world();
    auto& code = life.simulation().code();
    for (const std::int16_t id : world.listOrder()) {
        const auto* o = world.find(id);
        if (o == nullptr || o->data[kObjectKind] != kMajorKind) {
            continue;
        }
        const int number = o->semiAttributes[kMajorId];
        const ts2::sim::ObjectType* type = code.objectType(o->definition.guid());
        if (number < 1 || number > MajorDialog::kMajors || type == nullptr) {
            continue;
        }
        MajorDialog::Major& major = majors[static_cast<std::size_t>(number - 1)];
        if (major.guid == 0) {
            const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
            major = {o->definition.guid(), code.catalogString(type->group, set, 0).value_or(""), majorContent(life, *o)};
        }
    }
    return majors;
}

MajorPopup::Content LotUi::majorContent(LotLife& life, const ts2::sim::SimObject& major) {
    constexpr std::size_t kFocusedSkills = 3;
    constexpr std::int16_t kCareerKind = 0x20;
    constexpr std::uint16_t kCareerFlags = 0x1056;
    constexpr std::size_t kMajorsEntry = 2;
    constexpr std::uint32_t kLiveText = 0x7F96C284, kCollegeTexts = 0xC8, kMajorTitle = 0x16;
    constexpr std::uint32_t kCareerPicture = 1, kMaxPictureSide = 256;
    // The order the game lists a major's focused skills in.
    constexpr int kSkillOrder[] = {0x40, 0x01, 0x04, 0x02, 0x20, 0x08, 0x10};
    MajorPopup::Content content;
    auto& world = life.simulation().world();
    auto& code = life.simulation().code();
    const auto catalog = [&](const ts2::sim::SimObject& o, std::size_t entry) {
        const ts2::sim::ObjectType* type = code.objectType(o.definition.guid());
        if (type == nullptr) {
            return std::string();
        }
        const auto set = static_cast<std::uint16_t>(type->definition.field(ts2::objd::field::kCatalogStringsId));
        return code.catalogString(type->group, set, entry).value_or("");
    };
    content.title = ts2::content::formatted(screen_.data().text(kLiveText, kCollegeTexts << 16 | kMajorTitle), {catalog(major, 0)});
    content.description = catalog(major, 1);
    const int majorId = major.semiAttributes[kMajorId];
    for (const int flag : kSkillOrder) {
        if ((major.semiAttributes[kFocusedSkills] & flag) != 0) {
            content.skills.push_back(flag);
        }
    }
    if (majorId >= 1 && majorId <= 11) {
        for (const std::int16_t id : world.listOrder()) {
            const auto* o = world.find(id);
            const ts2::sim::ObjectType* type = o != nullptr && o->data[kObjectKind] == kCareerKind ? code.objectType(o->definition.guid()) : nullptr;
            const auto* flags = type ? code.constants(type->group, kCareerFlags) : nullptr;
            if (flags == nullptr || flags->size() <= kMajorsEntry || ((*flags)[kMajorsEntry] & (1 << (majorId - 1))) == 0) {
                continue;
            }
            content.careers.push_back({code.image(type->group, kCareerPicture, kMaxPictureSide), catalog(*o, 0)});
        }
    }
    return content;
}

// The Lifetime Aspiration Meter popup's texts. The level is the last of UI text table 0x2C1's
// thresholds (its first line, numbers split at commas) that lifetime happiness (person data 0xD8,
// taken unsigned as the game does) reaches. Its name and description are the table's lines after
// them. Benefit points are person data 0xD9 less 0xDA. The secondary aspiration is value 0 of the
// aspiration token, named from Live text table 0x91. For Grow Up the game shows Romance's
// description.
LtaPopup::Content LotUi::ltaPopupContent(LotLife& life, std::int16_t sim) {
    constexpr std::uint32_t kLtaText = 0x2C1, kPopupText = 0xBB41;
    constexpr std::uint32_t kLiveText = 0x7F96C284, kAspirationText = 0x91;
    constexpr std::uint32_t kLevelLine = 0x19, kPointsLine = 0x16, kSecondaryLine = 0x18, kNoSecondary = 0x2E, kNoSecondaryText = 0x2F;
    constexpr std::size_t kHappiness = 0xD8, kPointsEarned = 0xD9, kPointsSpent = 0xDA;
    struct Secondary {
        std::int16_t flag;
        std::uint32_t name, description;
    };
    constexpr Secondary kSecondaries[] = {{0x20, 0xC, 4},  {1, 0xD, 6},       {2, 9, 1},        {4, 0xB, 3},
                                          {0x10, 10, 2},   {0x40, 0xE, 6},    {0x80, 0x28, 0x2A}, {0x100, 0x29, 0x2B}};
    auto text = [&](std::uint32_t group, std::uint32_t table, std::uint32_t n) { return screen_.data().text(group, table << 16 | n); };
    const auto data = life.personData(sim);
    const auto value = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    LtaPopup::Content content;
    content.freeTime = (life.simulation().installedPacks() & kFreeTime) != 0;

    const std::string thresholds = text(kUiText, kLtaText, 1);
    const auto happiness = static_cast<std::uint32_t>(static_cast<std::int32_t>(value(kHappiness)));
    std::uint32_t level = 0, index = 0;
    for (std::size_t at = 0; at <= thresholds.size(); ++index) {
        const std::size_t comma = std::min(thresholds.find(',', at), thresholds.size());
        if (comma == at) {
            break;  // an empty field ends the list
        }
        const auto threshold = static_cast<std::uint32_t>(std::strtoul(thresholds.substr(at, comma - at).c_str(), nullptr, 0));
        if (happiness < threshold) {
            break;
        }
        level = index;
        at = comma + 1;
    }
    content.level = ts2::content::formatted(text(kUiText, kPopupText, kLevelLine), {text(kUiText, kLtaText, level * 2 + 2)});
    content.description = text(kUiText, kLtaText, level * 2 + 3);
    content.points = ts2::content::formatted(text(kUiText, kPopupText, kPointsLine),
                                             {std::to_string(value(kPointsEarned) - value(kPointsSpent))});

    const std::int16_t secondary = life.inventoryValue(sim, kAspirationToken).value_or(-1);
    if (secondary < 0) {
        content.secondary = text(kUiText, kPopupText, kNoSecondary);
        content.secondaryDescription = text(kUiText, kPopupText, kNoSecondaryText);
    } else {
        for (const Secondary& s : kSecondaries) {
            if (s.flag == secondary) {
                content.secondary = ts2::content::formatted(text(kUiText, kPopupText, kSecondaryLine), {text(kLiveText, kAspirationText, s.name)});
                content.secondaryDescription = text(kLiveText, kAspirationText, s.description);
            }
        }
    }
    return content;
}

std::string LotUi::titledName(std::int16_t title, const std::string& name) const {
    constexpr std::uint32_t kLiveText = 0x7F96C284, kTitles = 0x336;
    if (title > 0) {
        if (const std::string text = screen_.data().text(kLiveText, kTitles << 16 | static_cast<std::uint32_t>(title)); !text.empty()) {
            return ts2::content::formatted(text, {name});
        }
    }
    return name;
}

std::string LotUi::fullName(LotLife& life, std::int16_t sim) const {
    const LotLife::SimName parts = life.simName(sim);
    return titledName(parts.title, ts2::content::fullName(parts.first, parts.last));
}

std::string LotUi::objectText(LotLife& life, std::uint32_t object, std::uint16_t line) const {
    return life.shownObjectText(object, line, [&](std::int16_t title, const std::string& name) { return titledName(title, name); });
}

void LotUi::showHousehold(std::vector<Skewer::Member> members) {
    namesShown_.clear();  // the new thumbnails have no names yet
    portraits_.clear();
    targets_.clear();
    relationshipPictures_.clear();
    customerPictures_.clear();
    employeePictures_.clear();
    businessSeen_ = {};
    businessPanel_.forgetSims();
    phoneBookPortraits_.clear();
    adoptionPortraits_.clear();
    memoryPortraits_.clear();
    wantPopupPortraits_.clear();
    balloonPortraits_.clear();
    // A newborn's file holds no portrait, so a picture asked for before the household's were drawn
    // was kept empty.
    queuePortraits_.clear();
    notificationPortraits_.clear();
    notificationSmallPortraits_.clear();
    drawnPortraits_.clear();
    portraitsWanted_.clear();
    refreshWantPictures();
    portraitShown_ = -1;
    for (auto& m : members) {
        // A broken character file could hold a huge picture. Portraits are 256 pixels.
        if (m.portrait && (m.portrait->width > ts2::content::kMaxPortraitSide || m.portrait->height > ts2::content::kMaxPortraitSide)) {
            m.portrait.reset();
        }
        if (m.portrait) {
            portraits_[m.sim] = *m.portrait;
        }
    }
    hasMembers_ = !members.empty();
    skewer_.setHousehold(std::move(members));
    showPetsBackground(skewer_.hasBranch());
    if (!hidden_) {
        setMode(mode_);
    }
}

void LotUi::setDrawnPortrait(std::int16_t neighbor, std::optional<ts2::tga::Pixels> portrait) {
    std::erase(portraitsWanted_, neighbor);
    if (portrait && (portrait->width > ts2::content::kMaxPortraitSide || portrait->height > ts2::content::kMaxPortraitSide)) {
        portrait.reset();
    }
    drawnPortraits_[neighbor] = std::move(portrait);
    queuePortraits_.clear();
    notificationPortraits_.clear();
    notificationSmallPortraits_.clear();
}

void LotUi::askPortrait(std::int16_t neighbor) {
    if (neighbor > 0 && std::ranges::find(portraitsWanted_, neighbor) == portraitsWanted_.end()) {
        portraitsWanted_.push_back(neighbor);
    }
}

void LotUi::setPortrait(std::int16_t sim, const ts2::tga::Pixels& portrait) {
    if (!portraits_.contains(sim)) {
        return;
    }
    portraits_[sim] = portrait;
    skewer_.setPortrait(sim, portrait);
    queuePortraits_.clear();
    notificationPortraits_.clear();
    notificationSmallPortraits_.clear();
    if (sim == portraitShown_) {
        portraitShown_ = -1;  // the live panel shows it again
    }
}

void LotUi::showLife(LotLife& life) {
    if (offerStale_ && inventoryOffered()) {
        offerToInventory(life, offered_);
    }
    ts2::diag::Timer timer("lot ui");
    // The days' short names are Live texts 0x8A lines 17 to 22, Monday to Saturday, then line 16.
    constexpr std::uint32_t kLiveText = 0x7F96C284, kDays = 0x8A;
    std::array<std::string, 7> days;
    for (std::uint32_t day = 0; day < days.size(); ++day) {
        days[day] = screen_.data().text(kLiveText, kDays << 16 | (day < 6 ? 0x11 + day : 0x10));
    }
    show(life.clockText(days), life.speed(), life.paused(), life.funds());
    blinkClock(life.timeFrozen());
    const std::int16_t sim = life.selected();
    skewer_.select(sim);
    buyPanel_.grid().tick();
    buyPanel_.collectionPage().tick();
    buildPanel_.tick();
    wallMenuFade_.tick();
    for (const bool building : {false, true}) {
        (building ? buildPanel_.grid() : buyPanel_.grid()).setDeletable([this, &life, building](std::uint32_t item) { return !customFile(life, building, item).empty(); });
    }
    showCatalogs(life);
    showCollectionWindows(life);
    showHeld(life);
    showBuyTools();
    showBusiness(life);
    // A pet has its own live panel.
    constexpr std::size_t kSpecies = 0xBA;
    const auto selectedData = life.personData(sim);
    const bool pet = selectedData.size() > kSpecies && selectedData[kSpecies] != 0;
    if (pet != petShown_ && petLive_ >= 0) {
        const bool shown = screen_.visible(live_) || screen_.visible(petLive_);
        petShown_ = pet;
        panel_.forgetSim();
        showLivePanel(shown);
        portraitShown_ = -1;
    }
    if (petShown_ && liveMode() && panel_.sub() == LivePanel::Sub::Rewards) {
        panel_.closeSub();
        rewardsPaused_ = false;
        rewardsSwitched_ = Action::RewardsClosed;
    }
    // Portraits are made with as much detail as the UI Size shows.
    for (auto* pictures : {&targets_, &relationshipPictures_, &customerPictures_, &employeePictures_, &memoryPortraits_, &wantPopupPortraits_, &queuePortraits_, &phoneBookPortraits_,
                           &notificationSmallPortraits_, &adoptionPortraits_}) {
        pictures->setDetail(screen_.uiSize());
    }
    if (portraitDetail_ != screen_.uiSize()) {
        portraitDetail_ = screen_.uiSize();
        refreshWantPictures();
    }
    targets_.collect();
    relationshipPictures_.collect();
    customerPictures_.collect();
    employeePictures_.collect();
    memoryPortraits_.collect();
    wantPopupPortraits_.collect();
    queuePortraits_.collect();
    phoneBookPortraits_.collect();
    adoptionPortraits_.collect();
    balloonPortraits_.collect();
    // The live panel shows the selected Sim's portrait over its shadow.
    if (sim != portraitShown_ && live_ >= 0) {
        portraitShown_ = sim;
        const int holder = screen_.find(shownPanel(), kPortraitHolder);
        const auto it = portraits_.find(sim);
        screen_.setVisible(holder, it != portraits_.end());
        if (it != portraits_.end()) {
            // The portrait is scaled to the window's picture and cut to its shape.
            const auto& w = portraitWindows_;
            screen_.setImage(screen_.find(holder, kPanelPortrait),
                             w.shape.width > 0 ? ts2::ui::cutToShape(it->second, w.shape, screen_.uiSize()) : it->second);
            // The shadow is the portrait's silhouette moved down and right, then scaled and cut the same way.
            const int shadow = screen_.find(holder, kPanelShadow);
            const auto silhouette = ts2::content::portraitSilhouette(it->second);
            const bool shadowShown = w.shadowShape.width > 0 && silhouette.width > 0;
            if (shadowShown) {
                const auto moved = ts2::content::placed(silhouette, silhouette.width, silhouette.height, w.shadowX, w.shadowY);
                screen_.setImage(shadow, ts2::ui::cutToShape(moved, w.shadowShape, screen_.uiSize()));
            }
            screen_.setVisible(shadow, shadowShown);
        }
        starShown_.reset();
        showTracked(tracked_);
    }
    // The Aspiration Meter popup moves on under a pet's panel too, which hides it.
    panel_.updatePopups([&] { return aspirationPopupContent(life, sim); });
    panel_.updateLtaPopup([&] { return ltaPopupContent(life, sim); });
    panel_.updateInfluencePopup([&] { return influencePopupContent(life, sim); });
    panel_.updateMajorPopup([&] { return majorPopupContent(life, sim); });
    panel_.tickPopups();
    petPanel_.tick();
    if (auto edit = petPanel_.takeBioEdit()) {
        life.simulation().world().setNeighborBio(edit->first, std::move(edit->second));
    }
    if (petShown_) {
        showPetPanel(life, sim);
    } else {
        showSimPanel(life, sim);
    }
    showDateMeter(life, sim);
    showSeasons(life);
    // Global 0x36 holds the type of the neighborhood that places the lot.
    constexpr std::size_t kNeighborhoodTypeGlobal = 0x36;
    if (const auto globals = life.simulation().globals(); globals.size() > kNeighborhoodTypeGlobal) {
        showNeighborhoodType(globals[kNeighborhoodTypeGlobal]);
    }
    constexpr std::size_t kRoommateFlags = 0x54;
    for (const std::int16_t member : life.selectableSims()) {
        skewer_.setMood(member, life.mood(member));
        const auto data = life.personData(member);
        const auto memberPersonData = [&](std::size_t index) {
            return index < data.size() ? static_cast<std::uint16_t>(data[index]) : std::uint16_t{0};
        };
        skewer_.setPlatinum(member, memberPersonData(kSpecies) == 0 && ts2::content::isPlatinum(life.aspirationScore(member)));
        skewer_.setAwayIcons(member, awayFlagsOf(life, member), (memberPersonData(kRoommateFlags) & 0x800) != 0);
        const auto* who = life.simulation().world().find(member);
        skewer_.setPressable(member, who == nullptr || !ts2::sim::passedOver(*who));
    }
    showNames(life, sim);
    showQueue(life, sim);
}

// The pet panel's needs, mood, age and relationships for the selected pet.
void LotUi::showPetPanel(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kSpecies = 0xBA;
    const auto personData = life.personData(sim);
    const auto person = [&](std::size_t index) -> std::int16_t { return index < personData.size() ? personData[index] : 0; };
    const std::int16_t species = person(kSpecies);
    takeNeedEdits(life, sim, petPanel_.takeNeedEdits());
    petPanel_.setNeedsDrag(life.testingCheats());
    petPanel_.setNeeds(needsOf(life, sim));
    petPanel_.setMood(life.mood(sim));
    if (ts2::sim::isSpectralCat(personData, life.simulation().globals())) {
        petPanel_.setSpectralAge();
    } else {
        const auto age = life.ageProgress(sim);
        petPanel_.setAge(species, life.lifeStage(sim), age.lived, age.length,
                         ts2::content::petAgeTip(species, life.lifeStage(sim), person(kAgeDuration), person(kAgeDaysLeft), person(kDaysBeforeElder)));
    }
    if (petPanel_.showsRelationships()) {
        for (const auto& e : petPanel_.takeRelationshipEdits()) {
            life.setRelationshipValue(sim, e.neighbor, e.index, e.value);
        }
        petPanel_.setRelationshipMeterDrag(life.testingCheats());
        petPanel_.setRelationships(panelRelationships(life, sim), species);
    }
    if (petPanel_.sub() == PetPanel::Sub::Job) {
        petPanel_.setJob(personData, life.simulation().globals(), life.simulation().code(), petFirstName(life, sim), petCommands(life, sim));
    } else if (petPanel_.sub() == PetPanel::Sub::Petology) {
        petPanel_.setPetology(personData, {life.neighborId(sim), petFirstName(life, sim), life.bio(sim), true});
        if (petPanel_.showsBehaviors()) {
            petPanel_.setBehaviors(petBehaviors(life, life.neighborId(sim)), petFirstName(life, sim),
                                   [&](std::uint32_t type, std::uint32_t side) { return objectPicture(life, type, side, side); });
        } else if (petPanel_.showsMemories()) {
            petPanel_.setMemories(panelMemories(life, sim));
        }
    }
}

std::string LotUi::petFirstName(LotLife& life, std::int16_t sim) {
    const auto name = life.neighborName(life.neighborId(sim));
    return name ? name->first : std::string();
}

namespace {

std::vector<std::string> commandNames(ts2::sim::CodeSource& code, const std::vector<ts2::sim::pet_learning::Item>& learned) {
    std::vector<std::string> out;
    for (const auto& item : learned) {
        out.push_back(ts2::sim::pet_learning::texts(code, item.type).name);
    }
    return out;
}

} // namespace

std::vector<std::string> LotUi::petCommandNames(LotLife& life, std::int16_t neighbor) {
    auto& code = life.simulation().code();
    return commandNames(code, ts2::sim::pet_learning::learnedCommands(life.simulation().world(), code, neighbor));
}

PetJobPage::Commands LotUi::petCommands(LotLife& life, std::int16_t sim) {
    namespace learning = ts2::sim::pet_learning;
    constexpr std::size_t kJobLevel = 0x39, kCareerLow = 0x59, kCareerHigh = 0x5A;
    auto& code = life.simulation().code();
    if (petCommandTypes_.empty()) {
        petCommandTypes_ = learning::commandTypes(code);
    }
    const auto learned = learning::learnedCommands(life.simulation().world(), code, life.neighborId(sim));
    PetJobPage::Commands out;
    out.learned = commandNames(code, learned);
    const auto data = life.personData(sim);
    const auto person = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    const auto guid = static_cast<std::uint32_t>(static_cast<std::uint16_t>(person(kCareerHigh))) << 16 | static_cast<std::uint16_t>(person(kCareerLow));
    if (const auto* career = code.objectType(guid); career != nullptr) {
        for (const std::uint32_t type : learning::commandsForPromotion(code, *career, person(kJobLevel), petCommandTypes_, learned)) {
            out.needed.push_back(learning::texts(code, type).name);
        }
    }
    return out;
}

NeedsPanel::Needs LotUi::needsOf(LotLife& life, std::int16_t sim) {
    using Kind = ts2::content::NeedsKind;
    constexpr std::size_t kSpecies = 0xBA, kPower = 0x68, kSunlight = 0x6F;
    const auto data = life.personData(sim);
    const auto person = [&](std::size_t index) -> std::int16_t { return index < data.size() ? data[index] : 0; };
    auto& simulation = life.simulation();
    const auto* object = simulation.world().find(sim);
    const auto* type = object != nullptr ? simulation.code().objectType(object->definition.guid()) : nullptr;
    Kind kind = Kind::Usual;
    if (type != nullptr && ts2::sim::isServo(*type, simulation.globals())) {
        kind = Kind::Servo;
    } else if ((person(kPersonFlags) & kPlantSim) != 0) {
        kind = Kind::PlantSim;
    } else if (ts2::sim::isSpectralCat(data, simulation.globals())) {
        kind = Kind::SpectralCat;
    }
    NeedsPanel::Needs needs;
    needs.sim = sim;
    needs.species = person(kSpecies);
    needs.layout = ts2::content::needsLayout(life.lifeStage(sim), needs.species, kind);
    needs.motives = life.motives(sim);
    needs.power = person(kPower);
    needs.sunlight = person(kSunlight);
    return needs;
}

void LotUi::takeNeedEdits(LotLife& life, std::int16_t sim, const std::vector<NeedsPanel::Edit>& edits) {
    for (const auto& e : edits) {
        if (e.need >= NeedsPanel::kPersonData) {
            life.setPersonData(sim, e.need - NeedsPanel::kPersonData, static_cast<std::int16_t>(e.value));
        } else {
            life.setMotive(sim, e.need, e.value);
        }
    }
}

std::vector<BehaviorPage::Behavior> LotUi::petBehaviors(LotLife& life, std::int16_t neighbor) {
    namespace learning = ts2::sim::pet_learning;
    auto& code = life.simulation().code();
    std::vector<BehaviorPage::Behavior> out;
    for (const auto& item : learning::items(life.simulation().world(), code, neighbor, learning::Kind::Behavior)) {
        auto [name, description] = learning::texts(code, item.type);
        auto [opposite, oppositeDescription] = learning::oppositeTexts(code, item.type);
        out.push_back({item.type, item.value, std::move(name), std::move(description), std::move(opposite), std::move(oppositeDescription)});
    }
    return out;
}

bool LotUi::wheel(int x, int y, int delta) { return petShown_ && petPanel_.wheel(x, y, delta); }

bool LotUi::showVacationDays(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kVacationDaysLeft = 0xC8, kFlags = 0x9E;
    constexpr std::int16_t kGuest = 0x8;
    constexpr std::uint32_t kLiveText = 0x7F96C284, kTips = 0xC8;
    if (!ts2::sim::inVacationPlace(life.simulation().globals())) {
        return false;
    }
    const auto data = life.personData(sim);
    const auto person = [&](std::size_t i) -> std::int16_t { return i < data.size() ? data[i] : std::int16_t{0}; };
    auto& world = life.simulation().world();
    const auto lot = world.lotNumber();
    const auto* inventory = lot ? world.inventory(ts2::sim::InventoryKind::Lot, *lot) : nullptr;
    const auto days = ts2::sim::vacationDays(person(kVacationDaysLeft), inventory != nullptr ? ts2::sim::bookedVacationDays(*inventory) : std::int16_t{0},
                                             (person(kFlags) & kGuest) != 0);
    panel_.setVacationDays(days, ts2::content::formatted(screen_.data().text(kLiveText, kTips << 16 | days.tip), {std::to_string(days.left)}));
    return true;
}

// The college timer of a young adult with a major, or none for any other Sim.
std::optional<AgeMeter::College> LotUi::collegeTimer(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kSpecies = 0xBA, kLifeStage = 0x3A, kHoursLeft = 0xAC, kCollegeFlags = 0xAD, kSemester = 0xAE;
    constexpr std::size_t kMajorLow = 0xAA, kMajorHigh = 0xAB;
    constexpr std::int16_t kAdultFrom = 19, kAdultTo = 50, kProbation = 0x20, kGraduated = 0x40;
    constexpr std::uint32_t kMajorGlobals = 0x7F17E3A4, kLiveText = 0x7F96C284;
    constexpr std::uint16_t kClassGenerals = 0x2002, kCollegeTexts = 0xC8;
    const auto data = life.personData(sim);
    const auto pd = [&](std::size_t i) -> std::int16_t { return i < data.size() ? data[i] : 0; };
    const std::int16_t stage = pd(kLifeStage);
    const auto major = static_cast<std::uint32_t>(static_cast<std::uint16_t>(pd(kMajorHigh))) << 16 | static_cast<std::uint16_t>(pd(kMajorLow));
    auto& code = life.simulation().code();
    if (pd(kSpecies) != 0 || pd(kYoungAdult) == 0 || stage < kAdultFrom || stage > kAdultTo || major == 0 || code.objectType(major) == nullptr) {
        return std::nullopt;
    }
    const auto* generals = code.constants(kMajorGlobals, kClassGenerals);
    const auto general = [&](std::size_t i) { return generals && i < generals->size() ? (*generals)[i] : 0; };
    AgeMeter::College college;
    college.semester = std::clamp<int>(pd(kSemester), 1, 8);
    college.year = (college.semester + 1) / 2;
    college.hoursLeft = std::max<int>(0, pd(kHoursLeft));
    college.graduated = (pd(kCollegeFlags) & kGraduated) != 0;
    college.probation = (pd(kCollegeFlags) & kProbation) != 0;
    college.semesterHours = general(0);
    college.stayHours = general(4);
    // Before the final exam the hours are counted down, and after graduation the hours until the
    // Sim must leave campus, the Sim named where the text has a place for it.
    const int hours = std::min(college.hoursLeft, college.graduated ? college.stayHours : college.semesterHours);
    const auto timer = ts2::content::collegeTimerText(hours, college.graduated);
    const std::string pattern = screen_.data().text(kLiveText, static_cast<std::uint32_t>(kCollegeTexts) << 16 | timer.entry);
    const std::string count = std::to_string(hours);
    if (!timer.withHours) {
        college.tip = pattern;
    } else if (!college.graduated) {
        college.tip = ts2::content::formatted(pattern, {count});
    } else {
        const std::string name = life.simName(sim).first;
        college.tip = pattern.find("%d") < pattern.find("%s") ? ts2::content::formatted(pattern, {count, name})
                                                                : ts2::content::formatted(pattern, {name, count});
    }
    return college;
}

void LotUi::showInventoryButton(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kFlags9E = 0x9E, kFlags54 = 0x54, kSatisfaction = 37;
    const auto data = life.personData(sim);
    const auto person = [&](std::size_t index) { return index < data.size() ? data[index] : std::int16_t{0}; };
    const bool rewardsWereOpen = panel_.sub() == LivePanel::Sub::Rewards;
    panel_.setInventoryButton(sim, person(kFlags9E), person(kFlags54));
    const bool rewardsOpen = panel_.sub() == LivePanel::Sub::Rewards;
    if (rewardsOpen != rewardsWereOpen) {
        rewardsPaused_ = false;
        rewardsSwitched_ = rewardsOpen ? Action::RewardsOpened : Action::RewardsClosed;
    }
    if (panel_.sub() == LivePanel::Sub::Roommate) {
        const auto* object = life.simulation().world().find(sim);
        panel_.setSatisfaction(object != nullptr && kSatisfaction < object->attributes.size() ? object->attributes[kSatisfaction] : 0);
    }
}

// The Sims' live panel for the selected Sim: aspiration, needs, mood, age, the open sub-panel and
// the wants.
void LotUi::showSimPanel(LotLife& life, std::int16_t sim) {
    panel_.setAspiration(life.aspiration());
    showInventoryButton(life, sim);
    if (panel_.sub() == LivePanel::Sub::Rewards) {
        panel_.setRewards(rewardsOf(life, sim));
    }
    takeNeedEdits(life, sim, panel_.takeNeedEdits());
    // The game allows dragging the bars only from the next lot load after the cheat. Ours allows it
    // at once on purpose.
    panel_.setNeedsDrag(life.testingCheats());
    const NeedsPanel::Needs needs = needsOf(life, sim);
    panel_.setNeeds(needs);
    panel_.setMood(life.mood(sim), life.aspirationScore(sim));
    const auto personData = life.personData(sim);
    const auto person = [&](std::size_t index) -> std::int16_t { return index < personData.size() ? personData[index] : 0; };
    panel_.setAspirationBars(sim, life.aspirationScore(sim), person(kLifetimeHappiness),
                             ts2::content::influenceMeterValue(life.influenceLevels(), person(kInfluencePoints)),
                             std::clamp<int>(person(kInfluenceLevel), 0, 4), ts2::platform::ticksNs() / 1000000);
    const auto age = life.ageProgress(sim);
    const bool servo = needs.layout == ts2::content::NeedsLayout::Servo, plantSim = (person(kPersonFlags) & kPlantSim) != 0;
    const auto tip = servo ? ts2::content::kServoAgeTip
                         : ts2::content::ageTip(life.lifeStage(sim), plantSim, person(kAgeDuration),
                                                person(kAgeDaysLeft), person(kDaysBeforeElder));
    const bool vacation = showVacationDays(life, sim);
    const auto college = vacation ? std::nullopt : collegeTimer(life, sim);
    if (college) {
        panel_.setCollegeAge(*college);
    } else if (!vacation) {
        constexpr std::size_t kFinalGrade = 0x53, kCollegeFlags = 0xAD;
        constexpr std::uint32_t kMajorGlobals = 0x7F17E3A4;
        constexpr std::uint16_t kHonors = 0x2004;
        using ts2::content::NeedsKind;
        const auto window = ts2::content::ageWindow(life.lifeStage(sim), servo ? NeedsKind::Servo : plantSim ? NeedsKind::PlantSim : NeedsKind::Usual,
                                                    person(kCollegeFlags));
        const auto* honors = life.simulation().code().constants(kMajorGlobals, kHonors);
        panel_.setAge(window,
                      ts2::content::collegeMarks(person(kCollegeFlags), person(kFinalGrade),
                                                 honors ? std::span<const std::int16_t>(*honors) : std::span<const std::int16_t>{}),
                      age.lived, age.length, tip);
    }
    constexpr std::uint32_t kGlobalGroup = 0x7FD46CD0;
    constexpr std::uint16_t kTemperatureThresholds = 0x17F;
    constexpr std::size_t kTemperature = 0x14;
    const auto* thresholds = life.simulation().code().constants(kGlobalGroup, kTemperatureThresholds);
    panel_.setTemperature(person(kTemperature), thresholds ? std::span<const std::int16_t>(*thresholds) : std::span<const std::int16_t>{});
    // The Secret Lot token, the name and the bio are only read while Simology is open, as they are
    // copied. A bio edited in Simology is kept for its Sim.
    const bool simology = panel_.sub() == LivePanel::Sub::Simology;
    const auto secretLots = simology ? life.inventoryValues(sim, kSecretLotToken) : std::vector<std::int16_t>{};
    if (auto edit = panel_.takeBioEdit()) {
        life.simulation().world().setNeighborBio(edit->first, std::move(edit->second));
    }
    PersonalityPage::Sim shown;
    if (simology) {
        auto& world = life.simulation().world();
        const auto* object = world.find(sim);
        shown.neighbor = object != nullptr ? world.neighborIdOf(*object) : 0;
        shown.firstName = life.simName(sim).first;
        shown.bio = life.bio(sim);
        constexpr std::size_t kZodiac = 0x46;
        if (const auto sign = ts2::content::missingZodiacSign(life.personData(sim))) {
            life.setPersonData(sim, kZodiac, *sign);
        }
    }
    panel_.setSimology(life.lifeStage(sim), life.personData(sim), secretLots, shown);
    // Within 5 hours of the final exam the class line shows the college timer's text.
    constexpr std::uint32_t kGpaToken = 0xAE82B295;
    constexpr std::size_t kHoursLeft = 0xAC;
    CollegePage::Sim student;
    student.gpaToken = life.hasInventoryToken(sim, kGpaToken);
    if (college && person(kHoursLeft) <= 5) {
        student.finalText = college->tip;
    }
    constexpr std::size_t kEmployersLot = 0xC3;
    panel_.setJob(life.personData(sim), life.simulation().globals(), life.simulation().code(), shownJobFriends(life, sim),
                  life.simulation().world().shownLotName(person(kEmployersLot)), student);
    if (panel_.sub() == LivePanel::Sub::Job) {
        panel_.setBadges(life.personData(sim), talentBadges(life, life.neighborId(sim)),
                         [&](const ts2::sim::TalentBadge& badge) { return badgePicture(life, badge); });
    }
    if (panel_.showsMemories()) {
        panel_.setMemories(panelMemories(life, sim));
    }
    if (panel_.showsRelationships()) {
        for (const auto& e : panel_.takeRelationshipEdits()) {
            life.setRelationshipValue(sim, e.neighbor, e.index, e.value);
        }
        panel_.setRelationshipMeterDrag(life.testingCheats());
        const auto data = life.personData(sim);
        panel_.setRelationships(panelRelationships(life, sim), data.size() > 0xBA ? data[0xBA] : 0);
    }
    // The wants panel's texts and pictures are made again only when the wants change, a name may have
    // changed or a target's portrait is still loading.
    const auto& wants = life.wants(sim);
    const auto& fears = life.fears(sim);
    if (wantsPending_ || sim != wantsSim_ || life.namesVersion() != wantsNames_ || !sameWants(wants, wantsSaved_) ||
        !sameWants(fears, fearsSaved_)) {
        wantsShown_ = panelWants(life, wants);
        fearsShown_ = panelWants(life, fears);
        wantsSaved_ = wants;
        fearsSaved_ = fears;
        wantsSim_ = sim;
        wantsNames_ = life.namesVersion();
        wantsPending_ = wantPicturesLoading(wantsShown_) || wantPicturesLoading(fearsShown_);
    }
    const auto slots = life.wantSlots(sim);
    panel_.setWants(wantsShown_, fearsShown_, slots.wants, slots.fears, {sim, life.wantsRefilling(sim), &life.satisfiedWantPlaces(sim)});
}

// The tips over the household's thumbnails and over the live panel's portrait, whose script marks it to
// show its caption as a tip. They are made again only when they may have changed, so the hours a
// thumbnail's tip tells don't count down on their own.
void LotUi::showNames(LotLife& life, std::int16_t sim) {
    constexpr std::size_t kTitle = 0xE6;
    const auto title = [&](std::int16_t s) {
        const auto data = life.personData(s);
        return kTitle < data.size() ? data[kTitle] : std::int16_t{0};
    };
    const std::uint16_t away = sim != 0 ? uiIconFlags(life, sim) : std::uint16_t{0};
    namesScratch_.assign({static_cast<std::int32_t>(life.namesVersion()), sim, title(sim), away});
    bool refresh = false;
    for (const std::int16_t member : life.selectableSims()) {
        namesScratch_.push_back(member);
        namesScratch_.push_back(title(member));
        namesScratch_.push_back(awayFlagsOf(life, member));
        refresh = takeTipRefresh(life, member) || refresh;
    }
    if (!refresh && namesScratch_ == namesShown_) {
        return;
    }
    namesShown_.swap(namesScratch_);
    for (const std::int16_t member : life.selectableSims()) {
        skewer_.setName(member, fullName(life, member) + awayText(screen_.data(), life, member, awayFlagsOf(life, member), true) +
                                    moodTimeText(life, member));
    }
    if (live_ >= 0) {
        screen_.setTip(screen_.find(shownPanel(), kPortraitHolder),
                       sim != 0 ? fullName(life, sim) + awayText(screen_.data(), life, sim, away, false) : std::string());
    }
}

// The queue's icons: an object type's picture, or a Sim's portrait.
void LotUi::showQueue(LotLife& life, std::int16_t sim) {
    const std::uint32_t size = queue_.iconSize();
    const bool greyed = !life.mayCancelActions(sim);
    std::vector<QueuePanel::Item> items;
    for (const auto& action : life.queue(sim)) {
        QueuePanel::Item item{action.id, nullptr, action.running, action.cancelled, action.nested, action.name, greyed};
        if (action.neighbor != 0) {
            item.picture = targetPicture(queuePortraits_, life, action.neighbor);
        } else if (action.guid != 0 && size > 0) {
            item.picture = action.index == 0 ? sharpObjectPicture(life, action.guid, size) : objectPicture(life, action.guid, size, 0, action.index);
        }
        items.push_back(item);
    }
    queue_.show(items);
}

void LotUi::actionChosen(std::uint32_t id, int x, int y) {
    screen_.queueSound("ui_queue");
    if (id != 0) {
        queue_.startAt(id, x, y);
    }
}

void LotUi::mouseButton(int x, int y, bool down, LotLife& life) {
    // With the wall menu open, a press outside it only closes the menu, as the game's does.
    if (down && wallMenu_ >= 0 && wallMenuFade_.shown()) {
        const int x0 = left(wallMenu_), y0 = top(wallMenu_);
        if (x < x0 || y < y0 || x >= x0 + screen_.width(wallMenu_) || y >= y0 + screen_.height(wallMenu_)) {
            closeWallMenu();
            return;
        }
    }
    buyPanel_.grid().mouseButton(x, y, down);
    buyPanel_.collectionPage().mouseButton(x, y, down);
    buildPanel_.mouseButton(x, y, down);
    panel_.mouseButton(x, y, down);
    petPanel_.mouseButton(x, y, down);
    const auto at = queue_.itemAt(x, y);
    if (down) {
        queuePressed_ = at;
        return;
    }
    if (at && at == queuePressed_) {
        const auto actions = life.queue(life.selected());
        const auto clicked = std::ranges::find(actions, *at, &LotLife::QueuedAction::id);
        const bool stopping = clicked != actions.end() && clicked->cancelled;
        if (life.cancelInteraction(life.selected(), *at)) {
            if (!stopping) {
                screen_.queueSound("ui_queue_delete");
            }
            showQueue(life, life.selected());
        }
    }
    queuePressed_.reset();
}

} // namespace app
