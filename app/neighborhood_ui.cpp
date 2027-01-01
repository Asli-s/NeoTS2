#include "neighborhood_ui.hpp"

#include "first_load.hpp"
#include "neighborhood.hpp"
#include "popup_fade.hpp"

#include "content/family_friends.hpp"
#include "content/install.hpp"
#include "content/lot_bin.hpp"
#include "content/lot_snapshots.hpp"
#include "content/neighborhood.hpp"
#include "content/target_pictures.hpp"
#include "content/ui_meters.hpp"
#include "content/user_props.hpp"
#include "diag/log.hpp"
#include "formats/business.hpp"
#include "formats/dbpf.hpp"
#include "formats/fami.hpp"
#include "formats/fcns.hpp"
#include "formats/image.hpp"
#include "content/ui_text.hpp"
#include "formats/lot_description.hpp"
#include "formats/neighborhood_id.hpp"
#include "formats/ngbh.hpp"
#include "formats/resource_types.hpp"
#include "formats/sdsc.hpp"
#include "formats/simi.hpp"
#include "formats/srel.hpp"
#include "formats/str.hpp"
#include "formats/weather.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"
#include "platform/platform.hpp"
#include "sim/empty_lot.hpp"
#include "sim/lot_value.hpp"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <array>
#include <cmath>
#include <limits>
#include <cstdlib>
#include <format>
#include <fstream>
#include <map>
#include <optional>
#include <span>
#include <utility>

namespace app {

namespace {

namespace fs = std::filesystem;

constexpr std::uint32_t kScripts = 0xA99D8A11;
// The panel (the puck, the top bar) and its windows by id.
constexpr std::uint32_t kPanel = 0x49000000, kMainMenu = 0x00000002, kCityName = 0x00000003;
constexpr std::uint32_t kPuck = 0x4be6ed7d, kTopBar = 0x4be6ed7e, kTopBarBackground = 0x00000001;
constexpr std::uint32_t kPuckFamilies = 0x2be6f563, kPuckLots = 0x4be6f571, kPuckOptions = 0x2bf08bec, kPuckDecorations = 0x2d51756d;
// The puck's Students button, which takes the family button's place in a college.
constexpr std::uint32_t kPuckStudents = 0x8e9db60f;
constexpr std::uint32_t kPuckStory = 0xacd99323;
constexpr std::uint32_t kPuckSnapshot = 0xcd094d26;
// The puck's camera buttons in CameraButton's order, from the left Rotate.
constexpr std::uint32_t kCameraButtons[] = {0x2be6fb52, 0x2be6fb57, 0x2be6fb48, 0x2be6fb4e};
constexpr std::uint32_t kDayNight = 0x0fb31a16;
// The neighborhood's own options menu and its Main Menu and Quit buttons. A hidden 1x1 window in it
// is its anchor, whose caption names the puck window it goes on ("aabbccdd:tl").
constexpr std::uint32_t kOptionsMenu = 0x49001028, kOptionsMainMenu = 0x0000a221, kOptionsQuit = 0x0000a220;
constexpr std::uint32_t kOptionsButtons = 0x0000a200;  // the frame holding the menu's buttons
// The top bar's background ends this far past the neighborhood's name (its text's left edge, 2 in
// from the name's window, plus its width).
constexpr int kNameToBarEnd = 2 + 23;
constexpr std::uint32_t kSubNeighborhoodChoosers[] = {kVacationChooser, kShoppingChooser, kDowntownChooser, kUniversityChooser};
// The Return button of the top bar a sub-neighborhood shows, "Return to %s" in its tip.
constexpr std::uint32_t kReturn = 0x00000005, kReturnTip = 0x00ca000a;  // a string id, leakcheck: ok

// The bins: families without a home, and the lots to place. Each opens above the puck, 112 to its
// right and 33 above its top.
constexpr std::uint32_t kFamilyBin = 0x49001004, kLotBin = 0x49001003;
constexpr int kBinX = 112, kBinY = -33;
// Family bin windows.
constexpr std::uint32_t kFamilyStripHolder = 0x0000000b, kTallStrip = 0x00002000, kMoveFamily = 0x6d13dda1, kMoveStudents = 0x4ea5f9e3, kNewFamily = 0x0000000a, kNewStudents = 0x0e97e343,
                        kToCollege = 0x8ea600a9;
// Lot bin windows: the backgrounds and parts of each view (all lots, empty lots, specialty lots),
// its view buttons, and the filter of the lots view (occupied, unoccupied, all).
constexpr std::uint32_t kLotsBackground = 0x0000c200, kEmptyLotsBackground = 0x0000d200, kLotsView = 0x0000c000,
                        kEmptyLotsView = 0x0000d000, kEmptyLotsSizes = 0x1111d000, kSpecialtyView = 0x0000f000,
                        kLotsButton = 0x0000c100, kEmptyLotsButton = 0x0000d100, kAllLots = 0x0000c600;
// The lots bin's tool buttons: Move or Rotate Lot, Bulldoze and Move House.
constexpr std::uint32_t kMoveLotTool = 0x0000a000, kBulldozeTool = 0x0000b000, kMoveHouseTool = 0x0000e000;
// The other tabs and their backgrounds, the Empty Lots view's lot size panels (regular and beach) and
// its two kind buttons, the lot size buttons, the Lots & Houses filters, and each view's strip holder.
constexpr std::uint32_t kSpecialtyButton = 0x0000f100, kSpecialtyBackground = 0x0000f200, kRegularSizes = 0x0000d400,
                        kBeachSizes = 0x0000d500, kRegularLotsButton = 0x0000d600, kBeachLotsButton = 0x0000d700,
                        kFirstLotSize = 0x0000d001, kLotSizesEnd = 0x0000d015, kOccupiedLots = 0x0000c400,
                        kUnoccupiedLots = 0x0000c500, kLotStripHolder = 0x0000c300;
// A lot's type in its lot info record (resource 0x6C589723), after its 64-byte name, version, width
// and depth.
constexpr std::size_t kLotInfoTypeOffset = 64 + 2 + 4 + 4;
constexpr std::uint8_t kSecretSocietyLot = 4;
// A strip of tiles: its row, the row's parts, and the tile each item shows in.
constexpr std::uint32_t kStripRow = 0x00001000, kStripLeftCap = 0x00001001, kStripMiddle = 0x00001002, kStripRightCap = 0x00001003,
                        kStripBack = 0x00001004, kStripNext = 0x00001005, kStripArea = 0x00001006, kStripScroll = 0x00001008,
                        kStripTaller = 0x00001009, kStripCorner = 0x0000100a;
constexpr std::uint32_t kTile = 0x49001006, kTilePicture = 0x00000002, kTileButton = 0x00000003;
constexpr std::uint32_t kTallStripStep = 0x00001000;  // from a one-row strip part's id to its two-row one
// The tile picture window's own image, a rounded square. A picture shown in the window is cut to it.
// The lot description popup's picture windows have their own (194 x 194).
constexpr std::uint32_t kTileShapeGroup = 0x499db772, kTileShape = 0xa9600330, kLotPopupShape = 0xa9600345;
// Tiles are 95 apart (94 wide with a pixel between), rows 94 apart, from the top left of the strip's
// tile area. A row is as much wider than its script as its tiles less the last gap are wider than the
// script's tile area. A page holds at least 4 tiles a row and as many as fit before 63 from the
// screen's right edge, in one row or in two when expanded.
constexpr int kTileStep = 95, kTileMargin = 1, kTileRowStep = 94, kMinTiles = 4, kExpandedRows = 2, kScreenRightGap = 63;
// The lot description popup (UI script 0x49001011): its layouts for a lot with its household, one
// for sale, a community lot and a secret society lot, their windows, and the pointer under it.
constexpr std::uint32_t kLotPopup = 0x49001011, kPopupPointer = 0x00000002;
constexpr std::uint32_t kOccupiedLayout = 0xa000, kOccupiedFamily = 0xa001, kOccupiedLot = 0xa002, kOccupiedPrice = 0xa003,
                        kOccupiedSize = 0xa005, kOccupiedBio = 0xa006, kOccupiedPicture = 0xa007;
constexpr std::uint32_t kUnoccupiedLayout = 0xb000, kUnoccupiedLot = 0xb001, kUnoccupiedPrice = 0xb002, kUnoccupiedSize = 0xb003,
                        kUnoccupiedPicture = 0xb004;
constexpr std::uint32_t kCommunityPopupLayout = 0xc000, kCommunityLot = 0xc001, kCommunityPrice = 0xc002, kCommunitySize = 0xc003, kCommunityPicture = 0xc004,
                        kCommunityDescription = 0xc005;
// The family bin's popup (UI script 0x49001010): the family's name, funds, family friends, bio and
// picture, with the same pointer.
constexpr std::uint32_t kFamilyPopup = 0x49001010;
constexpr std::uint32_t kFamilyPopupName = 0xa1, kFamilyPopupFunds = 0xa2, kFamilyPopupFriends = 0xa3, kFamilyPopupBio = 0xa4,
                        kFamilyPopupPicture = 0xa5;
constexpr std::uint32_t kSecretLayout = 0xd000, kSecretLot = 0xd001, kSecretSize = 0xd003, kSecretPicture = 0xd004;
// The popup's text boxes' maxtext.
constexpr std::size_t kPopupTextCharacters = 1000;
// "Lot Size: (%d x %d)" (Neighborhood text 0x81, string 0x18).
constexpr std::uint32_t kLotSizeText = 0x00810018;  // a string id, leakcheck: ok
// The popup sits on its anchor (the strip's tile area, above its marker window 0x1007 or 0x2007) with
// its pointer under it: the pointer is the anchor's width and 10 more each side, kept 32 inside the
// popup's sides. An anchor wider than that has the popup centred on it with the pointer as wide as it
// can be.
constexpr std::uint32_t kStripMarker = 0x00001007;
constexpr int kPopupSideMargin = 32, kPointerMargin = 10;
// A click shows the popup once the mouse has stayed 500 ms on the tile. It fades in and out over
// 500 ms.
constexpr std::uint64_t kPopupDelayMs = 500;
constexpr float kPopupFadeMs = 500;
// The bins' scroll bars' track and thumb pictures.
constexpr std::uint32_t kBarImages = 0x499db772, kBarTrack = 0xa9600365, kBarThumb = 0xa9600360;
// The lot catalog's pictures, and where a lot's package header keeps the pack it came with.
constexpr std::uint32_t kImageType = 0x856DDBAC;
// The picture of its household a lot catalog house saved with one keeps.
constexpr std::uint32_t kHouseholdPicture = 0x6CD85218;
constexpr std::size_t kProductOffset = 0x40;
// A tile's pack logo window. Packs from Pets (7) on show the UI image kPackLogoBase + pack - 1 there,
// earlier packs and the base game none. Packs are numbered in the game's product order, base game 1.
constexpr std::uint32_t kTilePackLogo = 0x00000102, kPackLogoGroup = 0x499db772, kPackLogoBase = 0xabbb0000;
constexpr std::uint16_t kFirstLoggedPack = 7, kNoPack = 0xFFFF;
constexpr std::uint32_t kFamilyType = 0x46414D49, kFamilyPictureType = 0x8C3CE95A;
// Families from this id up are the game's own (townies, service people), not households.
using ts2::fami::kFirstGameFamily;
constexpr std::uint32_t kStringsType = 0x53545223;
// The lot card (Lot Info Dialog).
constexpr std::uint32_t kLotCard = 0x49001000;
// A language may have an ellipsis of its own, which isn't read yet.
constexpr const char* kCardEllipsis = "...";
constexpr std::uint32_t kFamilyLayout = 0xa000, kFamilyPicture = 0xa005, kFamilyName = 0xa006, kFamilyAddress = 0xa007,
                        kFamilyFunds = 0xa008, kFamilyBio = 0xa009, kFamilyEnter = 0xa002, kFamilyFriends = 0xa003, kFamilyInfo = 0xa004, kFamilyClose = 0xa00a;
// For a household without a bio. Its windows have the same low digits.
constexpr std::uint32_t kFamilyNoBioLayout = 0xb000;
// Rename Lot has one id on every card, Package Lot one of these.
constexpr std::uint32_t kRenameLot = 0xcfff;
constexpr std::uint32_t kPackageCommunityLot = 0xe006;
constexpr std::array<std::uint32_t, 5> kPackageLot{0xc00b, 0xd006, kPackageCommunityLot, 0xa0006, 0xc0006};

const std::string kHouseInfoKey = "lotInfoAdvancedMode";
// The bio box's maxtext.
constexpr std::size_t kBioCharacters = 1000;
// By sim::EmptyLotCard. These layouts share the ids of their panel picture, Enter Lot and Close.
constexpr std::uint32_t kOwnedCommunityLayout = 0xf000, kVacationHomeLayout = 0xa0000;
struct EmptyLotLayout {
    std::uint32_t layout, address, text;
    std::uint32_t value = 0;  // 0 for none
};
constexpr std::array<EmptyLotLayout, 4> kEmptyLotLayouts{{{0xe000, 0xe003, 0xe004},
                                                          {kOwnedCommunityLayout, 0xe003, 0xe004, 0xe008},
                                                          {kVacationHomeLayout, 0xa0003, 0xa0004, 0xa0008},
                                                          {0xb0000, 0xb0003, 0xe004}}};
constexpr std::uint32_t kEmptyLotPanel = 0xe001, kEmptyLotEnter = 0xe005, kEmptyLotClose = 0xe007;
constexpr std::uint32_t kBusinessOwner = 0xf009, kBusinessRank = 0xf00a, kBusinessEmployees = 0xf00b, kBusinessCustomers = 0xf00c,
                        kVacationHomeOwner = 0xa0009;
// Business rank 0 is string 6.
constexpr std::uint32_t kLiveText = 0x7F96C284, kRankNames = 0xD9;
constexpr std::int64_t kFirstRankName = 6;
// An apartment lot with households (Apartment Info): its name, rent range and buttons, then a row
// per apartment. Row n (1 to 4) is window 0xd0n00 with its family name 0xd0n21 and funds 0xd0n20,
// and beside it the button that chooses it, 0xd0n22.
constexpr std::uint32_t kApartmentLayout = 0xd0000, kApartmentName = 0xd0007, kApartmentRent = 0xd0008, kApartmentEnter = 0xd0002,
                        kApartmentFriends = 0xd0003, kApartmentInfo = 0xd0004, kApartmentMove = 0xd0009, kApartmentMerge = 0xd000b, kApartmentClose = 0xd000a;
// A lot for sale (Unoccupied Lot): its title, address, price and buttons. Rename Lot and Package
// Lot show but do nothing yet.
constexpr std::uint32_t kForSaleLayout = 0xd000, kForSaleTitle = 0xd002, kForSaleAddress = 0xd003, kForSalePrice = 0xd004,
                        kForSaleEnter = 0xd005, kForSaleClose = 0xd007;
// The card's title: "For Sale" (Neighborhood text 0x81, string 0x19), or "For Rent" (0xC9, string
// 0x1A) in a college. An empty apartment lot's tag says "For Rent" too.
constexpr std::uint32_t kForSaleTitleText = 0x00810019, kForRentTitleText = 0x00c9001a;  // string ids, leakcheck: ok
// An apartment lot no household lives in (Unoccupied Apartment), the For Sale card's layout for lot
// type 8: "Space Available", its address, its apartment count and rent range, Enter Lot and Close.
constexpr std::uint32_t kSpaceLayout = 0xc0000, kSpaceTitle = 0xc0002, kSpaceAddress = 0xc0003, kSpaceUnits = 0xc0004,
                        kSpaceRent = 0xc0009, kSpaceEnter = 0xc0005, kSpaceClose = 0xc0007;
// "Space Available" (Neighborhood text 0xC9, string 0x18) and "%d apartment units" (0xDF, string 2).
constexpr std::uint32_t kSpaceAvailable = 0x00c90018, kApartmentUnits = 0x00df0002;  // string ids, leakcheck: ok
constexpr std::uint32_t kRowStep = 0x100, kRowFunds = 0x20, kRowName = 0x21, kRowChoose = 0x22;
constexpr int kApartmentRows = 4;
constexpr std::uint32_t kRowSims = kMostCardSims;  // a row's Sim thumbnail buttons, 0xd0n01 to 0xd0n08
// Each Sim thumbnail is its portrait at its life stage, all of it scaled to its 36 x 36 picture
// window (window 1 of holder 0xd0n11 to 0xd0n18).
constexpr std::uint32_t kRowSimHolders = 0x11, kSimThumbPicture = 1;
// "%s to %s" (the rent range) and "Unoccupied Apartment" (Neighborhood text 0xDF, strings 1 and 3).
constexpr std::uint32_t kRentRange = 0x00df0001, kUnoccupied = 0x00df0003;  // string ids, leakcheck: ok
// A household's name and funds: dark blue while it is home, else grey.
constexpr std::array<float, 4> kAtHomeColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kAwayColor{160 / 255.0f, 160 / 255.0f, 160 / 255.0f, 1},
                               kCannotJoinColor{1, 6 / 255.0f, 56 / 255.0f, 1};
// The card sits this far beside its lot, on the side away from the screen's middle.
constexpr int kCardGap = 60;
// The tag over the lot under the mouse: a soft white box stretched around its content, 16 pixels
// round it. It holds the season icons on every lot but community lots, and the name in GenHeader, black.
constexpr std::uint32_t kTagImageGroup = 0x499db772, kTagBox = 0x14416193;
// Icon 4 is empty and keeps the households' icons beside their names when an apartment is free.
constexpr std::uint32_t kTagIcons = 0xdafe8500;
constexpr std::uint8_t kSummerIcon = 1, kFreeApartmentIcon = 4;
// The box is the top left 60 x 60 of its 75 x 75 image. The rest is empty.
constexpr std::uint32_t kTagBoxSize = 60;
constexpr int kTagAbove = 28;
constexpr int kTagPadding = 16, kTagTextGap = 4;  // the name has 4 pixels on each side
constexpr int kTagIconGap = 11;  // pixels between two icons
const std::string kTagFont = "0x4a809916";       // GenHeader
const std::string kTagPriceFont = "0x4a809917";  // GenBodyMedium, a lot for sale's price under its name
// "For Sale" (Neighborhood text 0x82, string 1).
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A, kForSale = 0x00820001;  // a string id, leakcheck: ok
// Lot types that are community lots.
constexpr std::uint8_t kCommunityTypes[] = {1, 7, 10};
constexpr std::uint8_t kOrdinaryCommunityLot = 1;
constexpr std::uint8_t kDormLot = 2;
// Neighborhood types (Neighborhood ID): a main neighborhood and a college.
constexpr std::int32_t kPrimary = 1, kUniversity = 2;
constexpr std::int32_t kFirstVacation = 5, kLastVacation = 7;

// The name a neighborhood type goes by in the scripts' type conditions. Types 5 to 7 are all
// vacation destinations. Empty for a type the game has no name for, which no condition matches.
std::string_view neighborhoodTypeName(std::int32_t type) {
    switch (type) {
    case kPrimary: return "primary";
    case kUniversity: return "university";
    case 3: return "downtown";
    case 4: return "suburb";
    case 5:
    case 6:
    case 7: return "vacation";
    default: return {};
    }
}

// Shows or hides each window from `window` down by its neighborhood type condition (wparam
// 0x030000f0 "currentNeighborhoodType=..." or "!=..."), whatever its script says, as the game does.
// The name's case doesn't matter: the panel's sub-neighborhood top bar spells it
// "currentNeighborhoodtype", and the game shows that bar in a college.
// `scripted` is the script the windows were loaded from, in the same order. A type without a name
// leaves the windows as they are.
void applyNeighborhoodTypes(ts2::ui::Screen& screen, int window, const ts2::ui::Window& scripted, std::int32_t type) {
    constexpr std::string_view kCondition = "0x030000f0,string,currentNeighborhoodType";
    const std::string_view current = neighborhoodTypeName(type);
    const auto isCondition = [&](std::string_view value) {
        return value.size() >= kCondition.size() && std::equal(kCondition.begin(), kCondition.end(), value.begin(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
               });
    };
    for (const auto& [name, value] : scripted.attributes) {
        if (current.empty() || name != "wparam" || !isCondition(value)) {
            continue;
        }
        // A condition can add a pack test after " and " (the Pets versions of the family bin's
        // buttons), which chooseVersions decides.
        std::string_view rest = std::string_view(value).substr(kCondition.size());
        rest = rest.substr(0, rest.find(" and "));
        if (rest.starts_with("!=")) {
            screen.setVisible(window, rest.substr(2) != current);
        } else if (rest.starts_with("=")) {
            screen.setVisible(window, rest.substr(1) == current);
        }
    }
    const auto children = screen.children(window);
    for (std::size_t i = 0; i < children.size() && i < scripted.children.size(); ++i) {
        applyNeighborhoodTypes(screen, children[i], scripted.children[i], type);
    }
}

// Of the windows in `window` that share an id (versions of one button), shows only the one the game
// shows. That is the first not hidden in the script, but a sub-neighborhood chooser's second (its
// plus) when the neighborhood has none of that kind attached. Of those in `pets` it is the Pets
// version (the first).
void chooseVersions(ts2::ui::Screen& screen, int window, const fs::path& folder, const std::vector<std::uint32_t>& pets = {}) {
    std::map<std::uint32_t, std::vector<int>> byId;
    for (const int c : screen.children(window)) {
        if (screen.id(c) != 0) {
            byId[screen.id(c)].push_back(c);
        }
    }
    std::optional<std::set<std::uint32_t>> withoutPlus;
    for (const auto& [id, versions] : byId) {
        if (versions.size() < 2) {
            continue;
        }
        if (std::find(pets.begin(), pets.end(), id) != pets.end()) {
            // A button whose versions the neighborhood's type hides all stays hidden.
            const bool any = std::any_of(versions.begin(), versions.end(), [&](int v) { return screen.visible(v); });
            for (std::size_t i = 0; i < versions.size(); ++i) {
                screen.setVisible(versions[i], any && i == 0);
            }
            continue;
        }
        std::vector<int> shown;
        for (const int v : versions) {
            if (screen.visible(v)) {
                shown.push_back(v);
            }
        }
        const bool chooser = std::ranges::find(kSubNeighborhoodChoosers, id) != std::end(kSubNeighborhoodChoosers);
        std::size_t pick = 0;
        if (chooser && shown.size() >= 2) {
            if (!withoutPlus) {
                withoutPlus = choosersWithoutPlus(folder);
            }
            pick = withoutPlus->contains(id) ? 0 : 1;
        }
        for (std::size_t i = 0; i < shown.size(); ++i) {
            screen.setVisible(shown[i], i == pick);
        }
    }
}

// The windows directly in `window` with an id.
// Where a window's top left is on the screen: its place in each of its parents added up.
std::array<int, 2> onScreen(const ts2::ui::Screen& screen, int window) {
    std::array<int, 2> at{0, 0};
    for (int w = window; w >= 0; w = screen.parent(w)) {
        at[0] += screen.x(w);
        at[1] += screen.y(w);
    }
    return at;
}

// A panel's anchor: the window inside it whose caption is a puck window's id and a corner
// (":tl" or ":bl"), or -1.
int anchorMark(const ts2::ui::Screen& screen, int window) {
    for (const int c : screen.children(window)) {
        const std::string& caption = screen.text(c);
        if (caption.size() > 3 && (caption.ends_with(":tl") || caption.ends_with(":bl"))) {
            return c;
        }
        if (const int found = anchorMark(screen, c); found >= 0) {
            return found;
        }
    }
    return -1;
}

std::vector<int> childrenWithId(const ts2::ui::Screen& screen, int window, std::uint32_t id) {
    std::vector<int> out;
    for (const int c : screen.children(window)) {
        if (screen.id(c) == id) {
            out.push_back(c);
        }
    }
    return out;
}

// The households without a home (ids 1 to 31999 with no lot) whose family value 8 is `kind`, with
// their names and bios (entries 0 and 1 of the string list whose instance is the family's id), funds
// and pictures (Thumbnails/<hood>_FamilyThumbnails). Every household is kept in the main
// neighborhood's package, and value 8 tells whose bin it is in: 1 the main neighborhood's, 2 a
// college's. They come in the game's family list order.
std::vector<NeighborhoodUi::BinItem> homelessFamilies(const fs::path& folder, std::uint32_t kind) {
    std::vector<std::pair<ts2::fami::Family, NeighborhoodUi::BinItem>> placed;
    try {
        ts2::dbpf::Package package{ts2::content::neighborhoodPackage(folder)};
        std::map<std::uint32_t, ts2::str::StringTable> strings;
        for (const auto& e : package.entries()) {
            if (e.key.type == kStringsType && e.key.instance != 0 && e.key.instance < kFirstGameFamily) {
                // A broken string list costs only its family's name and bio, not the whole bin.
                try {
                    strings[e.key.instance] = ts2::str::parse(package.read(e));
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::string("neighborhood: a family's names that can't be read are left out: ") + ex.what());
                }
            }
        }
        for (const auto& [id, family] : ts2::content::loadFamilies(package)) {
            if (id != 0 && id < kFirstGameFamily && family.lot < 1 && family.value8 == kind && !family.members.empty()) {
                NeighborhoodUi::BinItem item;
                item.household = id;
                item.funds = family.funds;
                placed.emplace_back(family, std::move(item));
            }
        }
        for (auto& [family, item] : placed) {
            if (const auto table = strings.find(item.household); table != strings.end()) {
                const auto texts = table->second.inLanguage(ts2::str::textLanguage());
                item.familyName = texts.size() > 0 ? texts[0]->value : std::string{};
                item.familyBio = texts.size() > 1 ? texts[1]->value : std::string{};
            }
        }
    } catch (const std::exception&) {
        return {};
    }
    std::sort(placed.begin(), placed.end(), [](const auto& a, const auto& b) {
        return ts2::fami::comesBefore(a.first, a.second.household, b.first, b.second.household);
    });
    std::vector<NeighborhoodUi::BinItem> out;
    for (auto& [family, item] : placed) {
        out.push_back(std::move(item));
    }
    const fs::path pictures = folder / "Thumbnails" / (folder.filename().u8string() + u8"_FamilyThumbnails.package");
    if (fs::is_regular_file(pictures)) {
        ts2::dbpf::Package package{pictures};
        for (const auto& e : package.entries()) {
            const auto at = std::find_if(out.begin(), out.end(), [&](const auto& item) { return item.household == e.key.instance; });
            if (e.key.type == kFamilyPictureType && at != out.end()) {
                if (auto picture = ts2::image::decode(package.read(e))) {
                    at->picture = std::move(*picture);
                }
            }
        }
    }
    return out;
}

// What the cards and tags need from a lot's own package: its value, its simulator state's global
// 0x15, and the season quadrant of its weather record, the first when it has none. A lot with no
// readable simulator state is worth its land and shows as for sale.
struct SavedLot {
    std::optional<std::int32_t> value;
    std::int16_t global15 = 0;
    std::int32_t quadrant = 0;
};

SavedLot savedPackage(const fs::path& folder, const ts2::nhood::LotDescription& lot) {
    const fs::path file = folder / "Lots" / (folder.filename().u8string() + u8"_Lot" + fs::path(std::to_string(lot.id)).u8string() + u8".package");
    SavedLot saved;
    std::error_code ec;
    if (!fs::is_regular_file(file, ec)) {
        return saved;
    }
    try {
        ts2::dbpf::Package package{file};
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::simi::kType && !saved.value) {
                if (const auto parts = ts2::simi::readLotValue(package.read(e))) {
                    constexpr std::uint32_t kLeaveOutSecond = 8;
                    saved.value = ts2::simi::lotValue(*parts, (lot.flags & kLeaveOutSecond) == kLeaveOutSecond);
                    saved.global15 = parts->global15;
                }
            } else if (e.key.type == ts2::weather::kType) {
                try {
                    saved.quadrant = ts2::weather::parse(package.read(e)).values[ts2::weather::Weather::kSeasonQuadrant];
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::string("neighborhood: a lot's season can't be read: ") + ex.what());
                }
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: a lot's value can't be read: ") + ex.what());
    }
    return saved;
}

SavedLot savedLot(const fs::path& folder, const ts2::nhood::LotDescription& lot) {
    SavedLot saved = savedPackage(folder, lot);
    if (!saved.value) {
        saved.value = ts2::sim::landValue(static_cast<std::int32_t>(lot.width), static_cast<std::int32_t>(lot.depth), lot.roadSides);
    }
    return saved;
}

} // namespace

std::optional<ts2::fcns::Tunings> familyTunings(const fs::path& install) {
    constexpr std::uint32_t kTunings = 0x46434E53, kGlobalGroup = 0x7FD46CD0, kFamilyTunings = 4;
    try {
        const auto packages = ts2::content::gameObjectPackages(ts2::content::findProducts(install));
        if (packages.empty()) {
            return std::nullopt;
        }
        ts2::dbpf::Package objects{packages.front()};
        for (const auto& e : objects.entries()) {
            if (e.key.type == kTunings && e.key.group == kGlobalGroup && e.key.instance == kFamilyTunings) {
                return ts2::fcns::parse(objects.read(e));
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: the family tunings can't be read: ") + ex.what());
    }
    return std::nullopt;
}

namespace {

// One that can't be read is left out.
std::map<std::uint32_t, ts2::business::Business> lotBusinesses(const fs::path& hoodPackage) {
    std::map<std::uint32_t, ts2::business::Business> out;
    ts2::dbpf::Package package{hoodPackage};
    for (const auto& e : package.entries()) {
        if (e.key.type != ts2::business::kType) {
            continue;
        }
        try {
            out[e.key.instance] = ts2::business::parse(package.read(e));
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a lot's business can't be read: ") + ex.what());
        }
    }
    return out;
}

// A limit the file doesn't hold is 0, which refuses every combine.
ts2::sim::HouseholdLimits readHouseholdLimits(const fs::path& install) {
    ts2::sim::HouseholdLimits limits;
    const auto file = ts2::content::newestDataFile(ts2::content::findProducts(install), "Res/Config/globalProps.xml");
    if (!file) {
        return limits;
    }
    const auto props = ts2::content::readPropsFile(*file);
    const auto value = [&](const char* key) {
        const auto it = props.values.find(key);
        int number = 0;
        if (it != props.values.end()) {
            std::from_chars(it->second.data(), it->second.data() + it->second.size(), number);
        }
        return std::max(0, number);
    };
    limits.humans = value("maxTotalHumans");
    limits.pets = value("maxTotalPets");
    limits.sims = value("maxTotalSims");
    return limits;
}

// The lots are those of `hoodPackage`, the households and Sims the main neighborhood's. A household's name is
// string 0 of its string table, its bio string 1.
std::map<std::uint32_t, NeighborhoodUi::LotCard> lotCards(const fs::path& folder, const fs::path& hoodPackage,
                                                          const ts2::nhoodid::NeighborhoodId& identity, const fs::path& install,
                                                          const std::shared_future<CharacterFiles>& characters) {
    const bool college = identity.type == kUniversity;
    std::map<std::uint32_t, NeighborhoodUi::LotCard> cards;
    std::map<std::uint32_t, std::uint32_t> familyOnLot;  // family id by lot
    try {
        const fs::path mainPackage = ts2::content::neighborhoodPackage(folder);
        ts2::dbpf::Package package{mainPackage};
        std::map<std::uint32_t, ts2::nhood::LotDescription> lots;
        auto families = ts2::content::loadFamilies(package);
        std::set<std::uint32_t> livedIn;
        for (const auto& [id, family] : families) {
            livedIn.insert(static_cast<std::uint32_t>(family.lot));
        }
        families.erase(families.lower_bound(kFirstGameFamily), families.end());
        std::map<std::uint32_t, ts2::str::StringTable> strings;
        std::map<std::int16_t, ts2::sdsc::SimDescription> sims;  // by neighbor id
        ts2::ngbh::Neighborhood record;
        ts2::content::RelationshipMap relationships;
        std::map<std::int16_t, std::vector<std::uint32_t>> listed;  // by neighbor id
        for (const auto& e : package.entries()) {
            if (e.key.type == ts2::nhood::kLotDescriptionType) {
                if (hoodPackage == mainPackage) {
                    lots[e.key.instance] = ts2::nhood::parseLotDescription(package.read(e));
                }
            } else if (e.key.type == kStringsType && e.key.instance < kFirstGameFamily) {
                strings[e.key.instance] = ts2::str::parse(package.read(e));
            } else if (e.key.type == ts2::sdsc::kType) {
                try {
                    const auto bytes = package.read(e);
                    auto sim = ts2::sdsc::parse(bytes);
                    if (auto whole = ts2::sdsc::readUpgradedRecord(bytes)) {
                        listed[sim.neighborId] = std::move(whole->relationships);
                    }
                    sims.insert_or_assign(sim.neighborId, std::move(sim));
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::string("neighborhood: a Sim description that can't be read is left out: ") + ex.what());
                }
            } else if (e.key.type == ts2::srel::kType) {
                try {
                    relationships[{static_cast<std::int16_t>(e.key.instance >> 16), static_cast<std::int16_t>(e.key.instance & 0xFFFF)}] =
                        ts2::srel::parse(package.read(e)).values;
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::string("neighborhood: a relationship that can't be read is left out: ") + ex.what());
                }
            } else if (e.key.type == ts2::ngbh::kType) {
                try {
                    record = ts2::ngbh::parse(package.read(e));
                } catch (const std::exception& ex) {
                    ts2::diag::warnOnce(std::string("neighborhood: without its record the cards show no secondary aspirations: ") + ex.what());
                }
            }
        }
        ts2::content::dropUnlistedRelationships(relationships, [&](std::int16_t from) -> const std::vector<std::uint32_t>* {
            const auto list = listed.find(from);
            return list != listed.end() ? &list->second : nullptr;
        });
        // Each Sim is the neighbor of its GUID with the highest id.
        const auto householdSims = [&](const ts2::fami::Family& family) {
            std::vector<CardSim> out;
            for (const std::uint32_t guid : family.members) {
                const auto sim = std::find_if(sims.rbegin(), sims.rend(), [&](const auto& s) { return s.second.guid == guid; });
                if (sim == sims.rend() || out.size() == kMostCardSims) {
                    continue;
                }
                const auto inventory = record.neighbors.find(sim->first);
                out.push_back(cardSim(sim->second, inventory != record.neighbors.end() ? &inventory->second : nullptr));
            }
            return out;
        };
        if (hoodPackage != mainPackage) {
            ts2::dbpf::Package own{hoodPackage};
            for (const auto& e : own.entries()) {
                if (e.key.type == ts2::nhood::kLotDescriptionType) {
                    lots[e.key.instance] = ts2::nhood::parseLotDescription(own.read(e));
                }
            }
        }
        // The lots a household's friends and relatives live on, each on the home of the first family it is in.
        std::vector<ts2::content::FriendNeighbor> neighbors;
        for (const auto& [id, sim] : sims) {
            constexpr std::size_t kFamilyPersonData = 0x3D;
            neighbors.push_back({id, sim.guid, sim.personData.size() > kFamilyPersonData ? sim.personData[kFamilyPersonData] : std::int16_t{0}});
        }
        std::map<std::uint32_t, std::uint32_t> homes;  // lot id by Sim GUID
        for (const auto& [id, family] : families) {
            for (const std::uint32_t guid : family.members) {
                homes.try_emplace(guid, static_cast<std::uint32_t>(family.lot));
            }
        }
        const auto householdFriends = [&](const ts2::fami::Family& family) {
            const auto friends = ts2::content::friendsAndRelatives(family.members, neighbors, relationships);
            NeighborhoodUi::LotCard::Friends out{!friends.empty(), {}};
            for (const std::uint32_t guid : friends) {
                if (const auto home = homes.find(guid); home != homes.end() && lots.contains(home->second)) {
                    out.lots.insert(home->second);
                }
            }
            return out;
        };
        const auto businesses = lotBusinesses(hoodPackage);
        const auto tunings = college || !businesses.empty() ? familyTunings(install) : std::nullopt;
        const ts2::fcns::Tunings* tuned = tunings ? &*tunings : nullptr;
        // In a college a lot is worth only its part, then its business's value.
        const auto worth = [&](std::int32_t value, std::uint32_t id, std::uint8_t lotType) {
            const auto business = businesses.find(id);
            return std::int64_t{college ? ts2::simi::collegeLotValue(value, lotType, tuned) : value} +
                   (business != businesses.end() ? ts2::business::value(business->second, tuned) : 0);
        };
        const auto visiting = [&](const ts2::fami::Family& family) -> std::optional<std::string> {
            if (family.currentLot == family.lot) {
                return std::nullopt;
            }
            const auto lot = lots.find(static_cast<std::uint32_t>(family.currentLot));
            return lot != lots.end() ? lot->second.name : std::string{};
        };
        const auto visitingLot = [&](const ts2::fami::Family& family) -> std::uint32_t {
            const auto lot = static_cast<std::uint32_t>(family.currentLot);
            return family.currentLot != family.lot && lots.contains(lot) ? lot : 0;
        };
        const auto familyName = [&](std::uint32_t family) -> std::string {
            const auto table = strings.find(family);
            if (table == strings.end()) {
                return {};
            }
            const auto texts = table->second.inLanguage(ts2::str::textLanguage());
            return texts.empty() ? std::string{} : texts[0]->value;
        };
        // An owner is saved as a neighbor. Its household is person data 0x3D.
        const auto ownerName = [&](std::uint32_t owner) -> std::string {
            constexpr std::size_t kFamilyPersonData = 0x3D;
            const auto sim = sims.find(static_cast<std::int16_t>(owner));
            return sim != sims.end() && sim->second.personData.size() > kFamilyPersonData
                       ? familyName(static_cast<std::uint16_t>(sim->second.personData[kFamilyPersonData]))
                       : std::string{};
        };
        const auto shownOwner = [&](const ts2::nhood::LotDescription& lot) -> std::vector<CardSim> {
            const auto kind = ts2::sim::emptyLotCard({lot.type, lot.owner != 0, identity.type});
            const auto owner = sims.find(static_cast<std::int16_t>(lot.owner));
            const bool shown = kind == ts2::sim::EmptyLotCard::OwnedCommunity || kind == ts2::sim::EmptyLotCard::VacationHome;
            return shown && lot.owner != 0 && owner != sims.end() ? std::vector{cardSim(owner->second, nullptr)} : std::vector<CardSim>{};
        };
        std::map<std::uint32_t, SavedLot> savedLots;
        const auto savedOf = [&](std::uint32_t id) -> const SavedLot& {
            const auto [at, added] = savedLots.try_emplace(id);
            if (added) {
                at->second = savedLot(folder, lots.at(id));
            }
            return at->second;
        };
        // A lot's season is the neighborhood's, at the quadrant the lot last had.
        const auto seasonIcon = [&](std::uint32_t id) {
            const auto quadrant = static_cast<std::uint32_t>(savedOf(id).quadrant);
            const std::int32_t season = quadrant < identity.seasons.size() ? identity.seasons[quadrant] : kSummerIcon;
            return season >= 0 && season < kFreeApartmentIcon ? static_cast<std::uint8_t>(season) : kSummerIcon;
        };
        constexpr std::uint32_t kMovedOutOf = 8;
        for (const auto& [id, lot] : lots) {
            if (std::find(std::begin(kCommunityTypes), std::end(kCommunityTypes), lot.type) != std::end(kCommunityTypes)) {
                cards[id] = {true, lot.name, {}, lot.description, {}};
                if (lot.type != kOrdinaryCommunityLot) {
                    if (const SavedLot& saved = savedOf(id); saved.value && saved.global15 == 0) {
                        cards[id].money = worth(*saved.value, id, lot.type);
                    }
                }
            } else {
                cards[id] = {false, lot.name, {}, lot.description, {}, true};  // unless a household lives there
                // Its tag's price shows unless its global 0x15 is set or it is an apartment lot.
                constexpr std::uint8_t kApartment = 8;
                cards[id].apartmentLot = lot.type == kApartment;
                if (lot.type == kApartment) {
                    cards[id].apartments = lot.apartments;
                    cards[id].rent = {lot.lowestRent, lot.highestRent};
                }
                if (const SavedLot& saved = savedOf(id); saved.value && lot.type != kApartment) {
                    cards[id].value = worth(*saved.value, id, lot.type);
                    if (saved.global15 == 0) {
                        cards[id].money = cards[id].value;
                    }
                }
            }
            cards[id].lotType = lot.type;
            cards[id].owned = lot.owner != 0;
            cards[id].owner = ownerName(lot.owner);
            cards[id].visited = (lot.flags & 0x40) != 0;
            cards[id].sims = shownOwner(lot);
            if (const auto business = businesses.find(id); business != businesses.end()) {
                const auto& kept = business->second;
                cards[id].business = NeighborhoodUi::LotCard::Business{kept.rank, kept.employees.size(), kept.customers.size()};
            }
            cards[id].movedOutOf = (lot.flags & kMovedOutOf) != 0;
            if (lot.type != kOrdinaryCommunityLot) {
                cards[id].tagIcons = {seasonIcon(id)};
            }
        }
        for (const auto& [id, family] : families) {
            const auto lot = lots.find(static_cast<std::uint32_t>(family.lot));
            if (family.lot <= 0 || family.members.empty() || lot == lots.end()) {
                continue;
            }
            if (const auto there = familyOnLot.find(lot->first);
                there != familyOnLot.end() && ts2::fami::comesBefore(families.at(there->second), there->second, family, id)) {
                continue;
            }
            NeighborhoodUi::LotCard card{false, lot->second.name, {}, {}, {}};
            if (const auto value = savedOf(lot->first).value) {
                card.worth = worth(*value, lot->first, lot->second.type);
                card.money = family.funds + card.worth;
            }
            if (const auto table = strings.find(id); table != strings.end()) {
                const auto texts = table->second.inLanguage(ts2::str::textLanguage());
                card.name = texts.size() > 0 ? texts[0]->value : std::string{};
                card.text = texts.size() > 1 ? texts[1]->value : std::string{};
            }
            card.family = id;
            card.visiting = visiting(family);
            card.visitingLot = visitingLot(family);
            card.sims = householdSims(family);
            card.friends = householdFriends(family);
            card.lotType = lot->second.type;
            card.owned = lot->second.owner != 0;
            card.owner = ownerName(lot->second.owner);
            card.visited = (lot->second.flags & 0x40) != 0;
            card.movedOutOf = (lot->second.flags & kMovedOutOf) != 0;
            card.tagIcons = std::move(cards[lot->first].tagIcons);
            cards[lot->first] = std::move(card);
            familyOnLot[lot->first] = id;
        }
        for (const auto& [id, lot] : lots) {
            if (lot.owner == 0) {
                continue;
            }
            if (const auto value = savedOf(id).value) {
                cards[id].ownedValue = worth(*value, id, lot.type);
            }
        }
        // An apartment lot lists its households, each the family whose home is the apartment. Lived
        // in, it has at most four apartments.
        constexpr std::uint8_t kApartmentLot = 8;
        constexpr int kMostLivedInApartments = 4;
        for (const auto& [id, lot] : lots) {
            if (lot.type != kApartmentLot || lot.tenants.empty()) {
                continue;
            }
            NeighborhoodUi::LotCard& card = cards[id];
            card.forSale = false;
            card.tagIcons.clear();
            for (const auto& tenant : lot.tenants) {
                if (lots.contains(tenant.lot)) {
                    card.tagIcons.push_back(seasonIcon(tenant.lot));
                }
                const auto family = std::find_if(families.begin(), families.end(), [&](const auto& f) {
                    return f.second.lot != 0 && static_cast<std::uint32_t>(f.second.lot) == tenant.lot;
                });
                if (family == families.end()) {
                    card.emptyApartment |= lots.contains(tenant.lot) && !livedIn.contains(tenant.lot);
                    card.households.emplace_back();
                    continue;
                }
                NeighborhoodUi::LotCard::Tenant household;
                if (const auto table = strings.find(family->first); table != strings.end()) {
                    const auto texts = table->second.inLanguage(ts2::str::textLanguage());
                    household.name = texts.empty() ? std::string{} : texts[0]->value;
                    household.bio = texts.size() > 1 ? texts[1]->value : std::string{};
                }
                household.funds = family->second.funds;
                household.atHome = family->second.currentLot == family->second.lot;
                household.visiting = visiting(family->second);
                household.visitingLot = visitingLot(family->second);
                household.lot = tenant.lot;
                household.family = family->first;
                household.sims = householdSims(family->second);
                household.friends = householdFriends(family->second);
                completeCardSims(household.sims, characters.get(), install);
                card.households.push_back(std::move(household));
            }
            card.apartments = std::min<int>(lot.apartments, kMostLivedInApartments);
            card.rent = {lot.lowestRent, lot.highestRent};
            if (static_cast<int>(lot.tenants.size()) < card.apartments) {
                card.tagIcons.push_back(kFreeApartmentIcon);
            }
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: the lots' cards can't be read: ") + ex.what());
        return {};
    }
    const fs::path pictures = folder / "Thumbnails" / (folder.filename().u8string() + u8"_FamilyThumbnails.package");
    if (fs::is_regular_file(pictures)) {
        try {
            ts2::dbpf::Package package{pictures};
            for (const auto& e : package.entries()) {
                for (const auto& [lot, family] : familyOnLot) {
                    if (e.key.type == kFamilyPictureType && e.key.instance == family) {
                        if (auto picture = ts2::image::decode(package.read(e))) {
                            cards[lot].picture = std::move(*picture);
                        }
                    }
                }
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: the family pictures can't be read: ") + ex.what());
        }
    }
    return cards;
}

ts2::sim::MoveInLot moveInLot(const NeighborhoodUi::LotCard& card) {
    ts2::sim::MoveInLot lot;
    lot.type = card.lotType;
    lot.movedOutOf = card.movedOutOf;
    lot.value = card.value;
    if (card.family != 0) {
        lot.household = ts2::sim::LivingThere{card.count, card.away};
    }
    for (const auto& tenant : card.households) {
        lot.tenants.push_back(tenant ? std::optional(ts2::sim::LivingThere{tenant->count, !tenant->atHome}) : std::nullopt);
    }
    lot.apartments = card.apartments;
    return lot;
}

// A window of the lot tag, placed by showTag.
ts2::ui::Window tagWindow(const std::string& kind, std::vector<std::pair<std::string, std::string>> more) {
    ts2::ui::Window window;
    window.attributes = {{"iid", kind}, {"paint", "yes"}, {"area", "(0,0,1,1)"}, {"winflag_visible", "yes"}};
    window.attributes.insert(window.attributes.end(), more.begin(), more.end());
    return window;
}

// The soft white glow the game draws behind the lot card, reaching out to its lot like a speech
// bubble. It covers a box rounded at the corners, 6 in from the card's panel picture, together with
// the point on screen of the lot's centre, and is white at alpha 0x70, fading to nothing 24 past its
// edge. The corners are rounded by the smaller of 30 and half the panel's shorter side.
constexpr float kGlowInset = 6, kGlowFade = 24, kGlowMostRadius = 30, kGlowAlpha = 0x70;
// The game rounds each corner with 16 points 6 degrees apart and draws the fade as a band pushed
// out along the outline's corners. The fade here is by distance, which is the same along the sides
// and the corners but rounds off the tip at the lot's point, where the game's band comes to a point.
constexpr int kGlowCornerPoints = 16;
constexpr float kGlowStep = 6.0f * 3.14159265f / 180.0f;

// A picture placed on screen.
struct CardGlow {
    ts2::tga::Pixels picture;
    int x = 0, y = 0;  // where the picture's top left corner goes on screen
};

// The glow's rounded box: its corner centres and the corners' radius. The radius is below zero when
// the panel is too small to hold the box.
struct GlowBox {
    float left = 0, top = 0, right = 0, bottom = 0, radius = -1;
};

GlowBox glowBox(const std::array<float, 4>& panel) {
    const float w = panel[2] - panel[0], h = panel[3] - panel[1];
    if (w <= 2 * kGlowInset || h <= 2 * kGlowInset) {
        return {};
    }
    const float radius = std::min(kGlowMostRadius, 0.5f * std::min(w, h));
    const float reach = radius + kGlowInset;
    return {panel[0] + reach, panel[1] + reach, panel[2] - reach, panel[3] - reach, radius};
}

// How far (x, y) is outside the box, below zero inside it.
float outsideBox(const GlowBox& box, float x, float y) {
    const float dx = std::max({box.left - x, 0.0f, x - box.right}), dy = std::max({box.top - y, 0.0f, y - box.bottom});
    return std::sqrt(dx * dx + dy * dy) - box.radius;
}

float glowShare(float outside) {
    return std::clamp(1.0f - outside / kGlowFade, 0.0f, 1.0f);
}

// An empty picture over the screen pixels from (x0, y0) to (x1, y1), cut to a `width` x `height`
// screen. Empty when nothing of it is on screen.
CardGlow glowPicture(float x0, float y0, float x1, float y1, int width, int height) {
    CardGlow out;
    const int ix0 = std::max(0, static_cast<int>(std::floor(x0))), iy0 = std::max(0, static_cast<int>(std::floor(y0)));
    const int ix1 = std::min(width, static_cast<int>(std::ceil(x1))), iy1 = std::min(height, static_cast<int>(std::ceil(y1)));
    if (ix1 <= ix0 || iy1 <= iy0) {
        return out;
    }
    out.x = ix0;
    out.y = iy0;
    out.picture.width = static_cast<std::uint32_t>(ix1 - ix0);
    out.picture.height = static_cast<std::uint32_t>(iy1 - iy0);
    out.picture.rgba.assign(std::size_t{out.picture.width} * out.picture.height * 4, 255);
    return out;
}

// The rounded box with its fade, on a `width` x `height` screen.
CardGlow boxGlow(const GlowBox& box, int width, int height) {
    if (box.radius < 0) {
        return {};
    }
    const float reach = box.radius + kGlowFade;
    CardGlow out = glowPicture(box.left - reach, box.top - reach, box.right + reach, box.bottom + reach, width, height);
    for (std::uint32_t y = 0; y < out.picture.height; ++y) {
        for (std::uint32_t x = 0; x < out.picture.width; ++x) {
            const float share = glowShare(outsideBox(box, static_cast<float>(out.x) + x + 0.5f, static_cast<float>(out.y) + y + 0.5f));
            out.picture.rgba[(std::size_t{y} * out.picture.width + x) * 4 + 3] = static_cast<std::uint8_t>(kGlowAlpha * share + 0.5f);
        }
    }
    return out;
}

// The reach from the box to the lot's point (px, py): the triangle from the point to where the lines
// from it touch the box, with its fade. It is drawn over `box`, the picture of boxGlow at (boxX, boxY)
// on screen. Where the two overlap, its alpha brings the pair to the higher of the two, the glow of
// the single shape.
// Empty when the point is inside the box or nothing of the reach is on screen.
CardGlow tailGlow(const GlowBox& shape, const ts2::tga::Pixels& box, int boxX, int boxY, float px, float py, int width, int height) {
    if (shape.radius < 0) {
        return {};
    }
    // The outline the game builds, corner by corner from the top right, then the two points where
    // the lines from the lot's point touch it: the ends of the run of edges that face the point.
    std::array<std::array<float, 2>, 4 * kGlowCornerPoints> outline{};
    float angle = 0;
    for (int c = 0, i = 0; c < 4; ++c) {
        const float cx = c == 1 || c == 2 ? shape.left : shape.right, cy = c >= 2 ? shape.bottom : shape.top;
        for (int k = 0; k < kGlowCornerPoints; ++k, ++i) {
            if (k > 0) {
                angle += kGlowStep;
            }
            outline[i] = {cx + std::cos(angle) * shape.radius, cy - std::sin(angle) * shape.radius};
        }
    }
    const int n = static_cast<int>(outline.size());
    auto faces = [&](int i) {
        const auto& a = outline[i];
        const auto& b = outline[(i + 1) % n];
        // A point beyond an edge of this outline gives a cross product above zero.
        return (b[0] - a[0]) * (py - a[1]) - (b[1] - a[1]) * (px - a[0]) > 0;
    };
    bool tail = false;
    std::array<float, 2> t1{}, t2{};
    for (int i = 0; i < n; ++i) {
        if (faces(i) && !faces((i + n - 1) % n)) {
            t1 = outline[i];
            tail = true;
        }
        if (faces(i) && !faces((i + 1) % n)) {
            t2 = outline[(i + 1) % n];
        }
    }
    if (!tail) {
        return {};
    }
    const std::array<std::array<float, 2>, 3> tri{{{px, py}, t1, t2}};
    CardGlow out = glowPicture(std::min({px, t1[0], t2[0]}) - kGlowFade, std::min({py, t1[1], t2[1]}) - kGlowFade,
                               std::max({px, t1[0], t2[0]}) + kGlowFade, std::max({py, t1[1], t2[1]}) + kGlowFade, width, height);
    // For each edge, from the point to t1, t1 to t2 and t2 back to the point: the distance outward
    // from its line, a + b x + c y, and how far along it the nearest point of the line is, from 0 at
    // its start to 1 at its end, ua + ub x + uc y. Being linear they step by b and ub along a row.
    struct Edge {
        float a = 0, b = 0, c = 0, ua = 0, ub = 0, uc = 0;
    };
    std::array<Edge, 3> edges{};
    for (int e = 0; e < 3; ++e) {
        const auto& from = tri[e];
        const auto& to = tri[(e + 1) % 3];
        const float ex = to[0] - from[0], ey = to[1] - from[1];
        const float squared = ex * ex + ey * ey, length = std::sqrt(squared);
        if (length > 0) {
            edges[e] = {(ex * from[1] - ey * from[0]) / length, ey / length, -ex / length,
                        -(ex * from[0] + ey * from[1]) / squared, ex / squared, ey / squared};
        }
    }
    // The distance from (x, y) to an edge's segment, for a point beyond its line by `beyond`.
    auto toSegment = [&](int e, float beyond, float along, float x, float y) {
        if (along > 0 && along < 1) {
            return beyond;
        }
        const auto& end = tri[along <= 0 ? e : (e + 1) % 3];
        const float dx = x - end[0], dy = y - end[1];
        return std::sqrt(dx * dx + dy * dy);
    };
    for (std::uint32_t y = 0; y < out.picture.height; ++y) {
        const int sy = out.y + static_cast<int>(y), by = sy - boxY;
        const float fy = static_cast<float>(sy) + 0.5f, fx = static_cast<float>(out.x) + 0.5f;
        std::array<float, 3> s{}, u{};
        for (int e = 0; e < 3; ++e) {
            s[e] = edges[e].a + edges[e].b * fx + edges[e].c * fy;
            u[e] = edges[e].ua + edges[e].ub * fx + edges[e].uc * fy;
        }
        for (std::uint32_t x = 0; x < out.picture.width; ++x) {
            if (x > 0) {
                for (int e = 0; e < 3; ++e) {
                    s[e] += edges[e].b;
                    u[e] += edges[e].ub;
                }
            }
            const int bx = out.x + static_cast<int>(x) - boxX;
            const bool inBox = bx >= 0 && by >= 0 && bx < static_cast<int>(box.width) && by < static_cast<int>(box.height);
            const float under = inBox ? box.rgba[(static_cast<std::size_t>(by) * box.width + bx) * 4 + 3] / 255.0f : 0.0f;
            float alpha = 0;
            // Past the line from t1 to t2 the box is nearer than the reach, so the reach adds nothing there.
            if (under < kGlowAlpha / 255.0f && s[1] <= 0) {
                // Inside both sides it is inside the reach. Outside, the nearest part is on a side it
                // is beyond.
                const float sx = fx + static_cast<float>(x);
                float outside = std::max(s[0], s[2]);
                // A segment is never nearer than its line, so a pixel past the fade from a line is clear.
                if (outside > 0 && outside < kGlowFade) {
                    outside = std::numeric_limits<float>::max();
                    for (const int e : {0, 2}) {
                        if (s[e] > 0) {
                            outside = std::min(outside, toSegment(e, s[e], u[e], sx, fy));
                        }
                    }
                }
                const float wanted = kGlowAlpha / 255.0f * glowShare(outside);
                alpha = std::max(0.0f, wanted - under) / (1.0f - under);
            }
            out.picture.rgba[(std::size_t{y} * out.picture.width + x) * 4 + 3] = static_cast<std::uint8_t>(255.0f * alpha + 0.5f);
        }
    }
    return out;
}

// A lot info record's (resource 0x6C589723) type, size, name and description: after its 64-byte name
// come its version, width and depth, type, road sides, facing and flags, then the lot's name and
// description, their lengths in 7-bit groups. A record cut short gives what it holds.
void readLotInfoFacts(std::span<const std::uint8_t> info, NeighborhoodUi::BinItem& item) {
    constexpr std::size_t kSize = 64 + 2, kTexts = kLotInfoTypeOffset + 3 + 4;
    // Texts longer than this aren't lot names or descriptions, and are left out.
    constexpr std::size_t kMaxText = 16384;
    const auto u32 = [&](std::size_t at) {
        return static_cast<std::uint32_t>(info[at] | info[at + 1] << 8 | info[at + 2] << 16 | static_cast<std::uint32_t>(info[at + 3]) << 24);
    };
    if (info.size() < kTexts) {
        return;
    }
    item.width = u32(kSize);
    item.depth = u32(kSize + 4);
    item.type = info[kLotInfoTypeOffset];
    item.roadSides = info[kLotInfoTypeOffset + 1];
    item.flags = u32(kLotInfoTypeOffset + 3);
    std::size_t at = kTexts;
    const auto text = [&](std::string& out) {
        std::size_t length = 0;
        for (int shift = 0; shift < 35; shift += 7) {
            if (at >= info.size()) {
                return false;
            }
            const std::uint8_t b = info[at++];
            length |= static_cast<std::size_t>(b & 0x7F) << shift;
            if ((b & 0x80) == 0) {
                break;
            }
        }
        if (length > kMaxText || length > info.size() - at) {
            return false;
        }
        out.assign(reinterpret_cast<const char*>(info.data() + at), length);
        at += length;
        return true;
    };
    if (text(item.name)) {
        text(item.description);
    }
}

// A lot package as a bin item: its picture, the pack it came with (the low half of the package
// header's word at 0x40, 1 for the base game), whether it holds a family, and its lot info record's
// type, size, name and description. Empty when the package can't be read.
std::optional<NeighborhoodUi::BinItem> readLotItem(const fs::path& file) {
    NeighborhoodUi::BinItem item;
    try {
        if (std::ifstream in{file, std::ios::binary}) {
            std::array<char, kProductOffset + 2> header{};
            if (in.read(header.data(), header.size())) {
                item.product = static_cast<std::uint16_t>(static_cast<unsigned char>(header[kProductOffset]) |
                                                          static_cast<unsigned char>(header[kProductOffset + 1]) << 8);
            }
        }
        ts2::dbpf::Package package{file};
        std::optional<ts2::simi::LotValue> parts;
        std::optional<std::uint32_t> familyId;
        for (const auto& e : package.entries()) {
            if (e.key.type == kFamilyType && !item.family) {
                item.family = true;
                const ts2::fami::Family family = ts2::fami::parse(package.read(e));
                item.funds = family.funds;
                item.familyKind = family.value8;
                familyId = e.key.instance;
            }
            if (e.key.type == ts2::nhood::kLotInfoType) {
                readLotInfoFacts(package.read(e), item);
            } else if (e.key.type == ts2::simi::kType && !parts) {
                parts = ts2::simi::readLotValue(package.read(e));
            } else if (e.key.type == kImageType && e.key.instance == ts2::content::kLotSnapshotWithRoof && item.picture.width == 0) {
                if (auto decoded = ts2::image::decode(package.read(e))) {
                    item.picture = std::move(*decoded);
                }
            } else if (e.key.type == kImageType && e.key.instance == kHouseholdPicture && item.householdPicture.width == 0) {
                if (auto decoded = ts2::image::decode(package.read(e))) {
                    item.householdPicture = std::move(*decoded);
                }
            }
        }
        if (familyId) {
            for (const auto& e : package.entries()) {
                if (e.key.type == kStringsType && e.key.instance == *familyId) {
                    const auto table = ts2::str::parse(package.read(e));
                    const auto texts = table.inLanguage(ts2::str::textLanguage());
                    item.familyName = texts.size() > 0 ? texts[0]->value : std::string{};
                    item.familyBio = texts.size() > 1 ? texts[1]->value : std::string{};
                    break;
                }
            }
        }
        // The value leaves out its second part when the lot's flags ask, as a placed lot's does.
        constexpr std::uint32_t kLeaveOutSecond = 8;
        if (parts) {
            item.value = ts2::simi::lotValue(*parts, (item.flags & kLeaveOutSecond) == kLeaveOutSecond);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("lot bin: a lot package that can't be read is left out: ") + ex.what());
        return std::nullopt;
    }
    return item;
}

// The lot catalog (LotCatalog/cx_NNNNNNNN.package, newest first).
std::vector<NeighborhoodUi::BinItem> catalogLots(const fs::path& user) {
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(user / "LotCatalog", ec), end; it != end; it.increment(ec)) {
        const std::string name = ts2::paths::utf8Text(it->path().filename());
        if (name.starts_with("cx_") && name.find("Character") == std::string::npos && it->path().extension() == ".package") {
            files.push_back(it->path());
        }
    }
    std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return a.filename() > b.filename(); });
    std::vector<NeighborhoodUi::BinItem> out;
    for (const auto& file : files) {
        if (auto item = readLotItem(file)) {
            item->file = file;
            out.push_back(std::move(*item));
        }
    }
    return out;
}

// The specialty lots: every pack's lot templates whose names end in "_Permanent"
// (TSData/Res/LotTemplates in each pack folder, which lies one or two folders below the install).
// Lots of a type the neighborhood's kind leaves out aren't listed. A college lists its secret society
// lots only while it has none placed (`secretSocietyPlaced`), so it never gets a second one.
std::vector<NeighborhoodUi::BinItem> specialtyLots(const fs::path& install, std::int32_t neighborhoodType, bool secretSocietyPlaced) {
    // A pack folder holds a few dozen entries. These caps guard against a wrong install folder.
    constexpr int kMaxFolders = 200, kMaxTemplates = 1000;
    std::vector<fs::path> folders;
    std::error_code ec;
    int seen = 0;
    for (fs::directory_iterator it(install, ec), end; it != end && ++seen <= kMaxFolders; it.increment(ec)) {
        if (!it->is_directory(ec)) {
            continue;
        }
        folders.push_back(it->path());
        int below = 0;
        for (fs::directory_iterator in(it->path(), ec), last; in != last && ++below <= kMaxFolders; in.increment(ec)) {
            if (in->is_directory(ec)) {
                folders.push_back(in->path());
            }
        }
    }
    std::vector<fs::path> files;
    for (const auto& folder : folders) {
        const fs::path templates = ts2::paths::anyCase(folder / "TSData" / "Res" / "LotTemplates");
        for (fs::directory_iterator it(templates, ec), end; it != end && files.size() < kMaxTemplates; it.increment(ec)) {
            if (ts2::paths::foldedName(it->path().filename()).ends_with("_permanent.package")) {
                files.push_back(it->path());
            }
        }
    }
    std::vector<std::pair<fs::path, NeighborhoodUi::BinItem>> kept;
    for (const auto& file : files) {
        auto item = readLotItem(file);
        if (!item || ts2::content::leftOutOfLotBin(neighborhoodType, item->type) ||
            (item->type == kSecretSocietyLot && secretSocietyPlaced)) {
            continue;
        }
        item->file = file;
        kept.emplace_back(file, std::move(*item));
    }
    // Later packs first, each pack's templates by name from last to first. A template whose package
    // names no pack (Bon Voyage's hotels) comes after the others.
    std::sort(kept.begin(), kept.end(), [](const auto& a, const auto& b) {
        return a.second.product != b.second.product ? a.second.product > b.second.product : a.first.filename() > b.first.filename();
    });
    std::vector<NeighborhoodUi::BinItem> out;
    for (auto& lot : kept) {
        out.push_back(std::move(lot.second));
    }
    return out;
}

// A neighborhood's identity from its own package. A main neighborhood's when it can't be read.
ts2::nhoodid::NeighborhoodId neighborhoodIdentity(const fs::path& hoodPackage) {
    try {
        if (auto identity = ts2::content::neighborhoodIdentity(hoodPackage)) {
            return *std::move(identity);
        }
    } catch (const std::exception& ex) {
        ts2::diag::warnOnce(std::string("neighborhood: its type can't be read, it shows as a main neighborhood: ") + ex.what());
    }
    ts2::nhoodid::NeighborhoodId main;
    main.type = kPrimary;
    return main;
}

} // namespace

std::map<std::uint32_t, PortraitSim> NeighborhoodUi::simsWithoutPortraits() const {
    std::map<std::uint32_t, PortraitSim> out;
    const auto add = [&](const std::vector<CardSim>& sims) {
        for (const CardSim& sim : sims) {
            if (sim.portrait.width == 0 && !sim.file.empty()) {
                out.emplace(sim.guid, PortraitSim{sim.file, sim.lifeStage, sim.bodyFlags, sim.lifeStates});
            }
        }
    };
    for (const auto& [lot, card] : cards_) {
        if (card.livedOn()) {
            add(card.sims);
        }
        for (const auto& household : card.households) {
            if (household) {
                add(household->sims);
            }
        }
    }
    return out;
}

void NeighborhoodUi::setSimPortrait(std::uint32_t guid, const ts2::tga::Pixels& portrait) {
    const ts2::tga::Pixels thumbnail = ts2::content::cubicScaled(portrait, kCardSimSide, kCardSimSide);
    const auto give = [&](std::vector<CardSim>& sims) {
        const auto sim = std::ranges::find(sims, guid, &CardSim::guid);
        if (sim == sims.end()) {
            return false;
        }
        sim->portrait = thumbnail;
        return true;
    };
    for (auto& [lot, card] : cards_) {
        if (give(card.sims) && lot == cardLot_ && houseInfo_) {
            infoPage_.setSims(card.sims);
        }
        for (std::size_t i = 0; i < card.households.size(); ++i) {
            auto& household = card.households[i];
            if (!household || !give(household->sims) || lot != cardLot_) {
                continue;
            }
            if (!apartmentInfo_ && i < static_cast<std::size_t>(kApartmentRows)) {
                showApartmentSims(static_cast<int>(i) + 1, *household);
            } else if (apartmentInfo_ && static_cast<int>(i) + 1 == apartmentRow_) {
                infoPage_.setSims(household->sims);
            }
        }
    }
}

NeighborhoodUi::NeighborhoodUi(ts2::ui::Screen& screen, ts2::content::UiData& data, int width, int height)
    : screen_(screen), data_(data), width_(width), height_(height) {}

NeighborhoodUi::Content NeighborhoodUi::read(const fs::path& hoodPackage, const fs::path& user, const fs::path& install) {
    const fs::path folder = hoodPackage.parent_path();
    const auto identity = neighborhoodIdentity(hoodPackage);
    const std::int32_t type = identity.type;
    // A college's bin holds the households of value 8 2, every other neighborhood's those of 1.
    std::vector<BinItem> families = homelessFamilies(folder, type == kUniversity ? 2 : 1);
    std::optional<ts2::content::Neighborhood> hood;
    if (!families.empty()) {
        try {
            hood = ts2::content::loadNeighborhood(ts2::content::neighborhoodPackage(folder));
            for (auto& item : families) {
                item.friends = ts2::content::familyFriends(*hood, item.household);
                item.count = ts2::sim::householdCount(*hood, item.household);
            }
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: the family friends can't be counted: ") + ex.what());
        }
    }
    const auto characters = charactersOnDemand(folder);
    auto cards = lotCards(folder, hoodPackage, identity, install, characters);
    if (hood) {
        for (auto& [lot, card] : cards) {
            const auto family = hood->families.find(card.family);
            if (card.family != 0 && family != hood->families.end()) {
                card.count = ts2::sim::householdCount(*hood, card.family);
                card.away = family->second.currentLot != family->second.lot;
            }
            for (auto& tenant : card.households) {
                if (tenant) {
                    tenant->count = ts2::sim::householdCount(*hood, tenant->family);
                }
            }
        }
    }
    const bool secretSocietyPlaced =
        std::ranges::any_of(cards, [](const auto& card) { return card.second.lotType == kSecretSocietyLot; });
    return {std::move(families), catalogLots(user), specialtyLots(install, type, secretSocietyPlaced), livedInLots(folder),
            std::move(cards), type, DecorationBin::read(user, install), characters, user, install,
            ts2::content::readUserProps(user).flag(kHouseInfoKey).value_or(false), hood ? readHouseholdLimits(install) : ts2::sim::HouseholdLimits{}};
}

// Sims can go to college when the neighborhood has one.
void NeighborhoodUi::enableSendToCollege(const fs::path& folder) {
    const bool any = hoodType_ == kUniversity || !subNeighborhoods(folder, kUniversity).empty();
    for (const int button : childrenWithId(screen_, families_, kToCollege)) {
        screen_.setEnabled(button, any);
    }
}

void NeighborhoodUi::showSubNeighborhoodChoosers(const fs::path& folder) {
    enableSendToCollege(folder);
    for (const int c : screen_.children(panel_)) {
        if (screen_.id(c) == kTopBar && screen_.visible(c)) {
            std::map<std::uint32_t, std::vector<int>> byId;
            for (const int v : screen_.children(c)) {
                byId[screen_.id(v)].push_back(v);
            }
            // The choosers' versions are shown again from scratch, as the script shows them.
            for (const std::uint32_t chooser : kSubNeighborhoodChoosers) {
                const auto versions = byId.find(chooser);
                for (std::size_t i = 0; versions != byId.end() && i < versions->second.size(); ++i) {
                    screen_.setVisible(versions->second[i], scriptShown_.contains(versions->second[i]));
                }
            }
            chooseVersions(screen_, c, folder);
        }
    }
}

void NeighborhoodUi::applyScriptTypes(int window, std::uint32_t instance) {
    if (window < 0) {
        return;
    }
    if (const auto script = data_.script(kScripts, instance); script && !script->empty()) {
        applyNeighborhoodTypes(screen_, window, script->front(), hoodType_);
    }
}

void NeighborhoodUi::setName(const std::string& name) {
    if (panel_ < 0 || cityName_ < 0) {
        return;
    }
    screen_.setText(cityName_, name);
    // The top bar's background is as long as the name needs.
    if (const int bar = screen_.parent(cityName_); bar >= 0) {
        const int background = screen_.find(bar, kTopBarBackground);
        screen_.resize(background, screen_.x(cityName_) + kNameToBarEnd + screen_.textWidth(cityName_) - screen_.x(background),
                       screen_.height(background));
    }
}

void NeighborhoodUi::open(const fs::path& folder, const std::string& name, Content content, const std::string& mainName) {
    close();
    // The panel covers the screen, and each time its size is set the game puts the puck in its
    // bottom left corner.
    panel_ = screen_.load(kScripts, kPanel, 0, 0);
    screen_.resize(panel_, width_, height_);
    puck_ = screen_.find(panel_, kPuck);
    screen_.move(puck_, 0, height_ - screen_.height(puck_));
    hoodType_ = content.hoodType;
    // A main neighborhood shows the primary top bar, any other the one with the Return button.
    applyScriptTypes(panel_, kPanel);
    if (const int back = screen_.findShown(panel_, kReturn); back >= 0) {
        std::string tip = data_.text(kNeighborhoodText, kReturnTip);
        if (const std::size_t at = tip.find("%s"); at != std::string::npos) {
            tip.replace(at, 2, mainName);
        }
        screen_.setTip(back, tip);
    }
    chooseVersions(screen_, puck_, folder);
    for (const int c : childrenWithId(screen_, puck_, kPuckFamilies)) {
        screen_.setVisible(c, screen_.visible(c) && hoodType_ != kUniversity);
    }
    for (const int c : childrenWithId(screen_, puck_, kPuckStudents)) {
        screen_.setVisible(c, hoodType_ == kUniversity);
    }
    scriptShown_.clear();
    for (const int c : screen_.children(panel_)) {
        if (screen_.id(c) == kTopBar && screen_.visible(c)) {
            for (const int v : screen_.children(c)) {
                if (screen_.visible(v)) {
                    scriptShown_.insert(v);
                }
            }
        }
    }
    showSubNeighborhoodChoosers(folder);
    cityName_ = screen_.findShown(panel_, kCityName);
    setName(name);

    // The bins, above the puck, hidden until the puck opens one.
    const int binX = screen_.x(puck_) + kBinX, binY = screen_.y(puck_) + kBinY;
    families_ = screen_.load(kScripts, kFamilyBin, binX, binY);
    applyScriptTypes(families_, kFamilyBin);
    chooseVersions(screen_, families_, folder, {kMoveFamily, kMoveStudents, kNewFamily});
    const auto college = childrenWithId(screen_, families_, kToCollege);
    for (std::size_t i = 0; i < college.size(); ++i) {
        screen_.setVisible(college[i], i == 0);
    }
    enableSendToCollege(folder);
    const int familyHolder = screen_.find(families_, kFamilyStripHolder);
    occupied_ = std::move(content.occupied);
    openStrip(familyStrip_, familyHolder, std::move(content.families), false);
    screen_.setVisible(families_, false);

    lots_ = screen_.load(kScripts, kLotBin, binX, binY);
    applyScriptTypes(lots_, kLotBin);
    // The bin opens on Lots & Houses showing all lots. The old lot size panel is never shown.
    chooseVersions(screen_, lots_, folder);
    for (const int c : childrenWithId(screen_, lots_, kEmptyLotsSizes)) {
        screen_.setVisible(c, false);
    }
    // The strips are set up before the views pick which shows, so that both have their tiles' shape.
    openStrip(lotStrip_, screen_.find(screen_.find(lots_, kLotsView), kLotStripHolder), std::move(content.catalogLots), true);
    catalog_ = lotStrip_.items;
    openStrip(specialtyStrip_, screen_.find(screen_.find(lots_, kSpecialtyView), kLotStripHolder), std::move(content.specialtyLots), true);
    lotFilter_ = LotFilter::All;
    showLotView(LotView::Lots);
    offerLotViews();
    screen_.setVisible(lots_, false);
    // The lot card, loaded with the neighborhood and hidden until a lot is clicked.
    glow_ = screen_.addWindows({tagWindow("IGZWinBMP", {})}, 0, 0);
    glowTail_ = screen_.addWindows({tagWindow("IGZWinBMP", {})}, 0, 0);
    movingPicture_ = screen_.addWindows({tagWindow("IGZWinBMP", {})}, 0, 0);
    screen_.setPassive(movingPicture_);
    screen_.setVisible(movingPicture_, false);
    movingPictureFamily_ = 0;
    // The lot description popup, loaded with the neighborhood and hidden until a lot tile is clicked.
    popup_ = screen_.load(kScripts, kLotPopup, 0, 0);
    if (popup_ >= 0) {
        applyScriptTypes(popup_, kLotPopup);
        popupPointer_ = screen_.find(popup_, kPopupPointer);
        // The pointer doesn't blend (winflag_alphablend no) inside the popup's buffer, so it takes
        // the place of the background's bottom edge it overlaps rather than showing it through.
        screen_.setCovers(popupPointer_, true);
        screen_.setVisible(popup_, false);
        popupBio_.attach(screen_, screen_.find(screen_.find(popup_, kOccupiedLayout), kOccupiedBio), kPopupTextCharacters);
        popupDescription_.attach(screen_, screen_.find(screen_.find(popup_, kCommunityPopupLayout), kCommunityDescription),
                                 kPopupTextCharacters);
        popupBio_.takeLineBreaks(true);
        popupDescription_.takeLineBreaks(true);
    }
    lotPopup_ = {popup_, popupPointer_};
    const int familyPopup = screen_.load(kScripts, kFamilyPopup, 0, 0);
    familyPopup_ = {familyPopup, familyPopup >= 0 ? screen_.find(familyPopup, kPopupPointer) : -1};
    if (familyPopup >= 0) {
        screen_.setCovers(familyPopup_[1], true);
        screen_.setVisible(familyPopup, false);
        familyPopupBio_.attach(screen_, screen_.find(familyPopup, kFamilyPopupBio), kPopupTextCharacters);
        familyPopupBio_.takeLineBreaks(true);
    }
    popupBox_ = nullptr;
    popupShown_ = false;
    popupOpacity_ = 0;
    popupStrip_ = pendingStrip_ = nullptr;
    pendingTile_ = -1;
    card_ = screen_.load(kScripts, kLotCard, 0, 0);
    for (const int c : screen_.children(card_)) {
        screen_.setVisible(c, false);
    }
    screen_.setVisible(card_, false);
    clearApartmentSims();
    for (const int w : {glow_, glowTail_}) {
        screen_.setPassive(w);
        screen_.setVisible(w, false);
    }
    bio_.attach(screen_, screen_.find(screen_.find(card_, kFamilyLayout), kFamilyBio), kBioCharacters);
    bio_.takeLineBreaks(true);
    lotTextHint_.clear();
    for (std::size_t i = 0; i < lotTexts_.size(); ++i) {
        const int text = screen_.find(screen_.find(card_, kEmptyLotLayouts[i].layout), kEmptyLotLayouts[i].text);
        if (lotTextHint_.empty() && text >= 0) {
            lotTextHint_ = screen_.text(text);
        }
        lotTexts_[i].attach(screen_, text, kBioCharacters);
        lotTexts_[i].takeLineBreaks(true);
    }
    lotLines_.clear();
    for (const std::uint32_t line : {kBusinessOwner, kBusinessRank, kBusinessEmployees, kBusinessCustomers, kVacationHomeOwner}) {
        if (const int window = screen_.find(card_, line); window >= 0) {
            lotLines_[line] = screen_.text(window);
        }
    }
    if (const auto script = data_.script(kScripts, kLotCard); script && !script->empty()) {
        const auto layouts = screen_.children(card_);
        for (std::size_t i = 0; i < layouts.size() && i < script->front().children.size(); ++i) {
            if (screen_.id(layouts[i]) == HouseholdInfoPage::kLayout) {
                applyNeighborhoodTypes(screen_, layouts[i], script->front().children[i], hoodType_);
            }
        }
    }
    infoPage_.attach(screen_, screen_.find(card_, HouseholdInfoPage::kLayout),
                     [this](std::uint32_t guid, std::int16_t aspiration) { giveAspiration(guid, aspiration); });
    shownBio_ = nullptr;
    houseInfo_ = content.houseInfo;
    characters_ = std::move(content.characters);
    user_ = std::move(content.user);
    install_ = std::move(content.install);
    simsReadingLot_ = 0;
    cards_ = std::move(content.cards);
    keepTypedTexts();
    householdLimits_ = content.householdLimits;
    cardLot_ = 0;
    binBeforeCard_ = Bin::None;
    tag_ = screen_.addWindows({tagWindow("IGZWinGen", {{"image", std::format("{{{:08x},{:08x}}}", kTagImageGroup, kTagBox)}, {"edgeimage", "yes"}})}, 0, 0);
    tagLines_.clear();
    tagIcons_.clear();
    if (auto box = data_.image(kTagImageGroup, kTagBox); box && box->width >= kTagBoxSize && box->height >= kTagBoxSize) {
        ts2::tga::Pixels used;
        used.width = used.height = kTagBoxSize;
        used.rgba.resize(std::size_t{kTagBoxSize} * kTagBoxSize * 4);
        for (std::uint32_t y = 0; y < kTagBoxSize; ++y) {
            std::copy_n(&box->rgba[std::size_t{y} * box->width * 4], kTagBoxSize * 4, &used.rgba[std::size_t{y} * kTagBoxSize * 4]);
        }
        screen_.setImage(tag_, std::move(used));
        screen_.setImageMargin(tag_, kTagPadding);
    }
    screen_.setPassive(tag_);
    screen_.setVisible(tag_, false);
    tagLot_ = 0;
    options_ = screen_.load(kScripts, kOptionsMenu, 0, 0);
    if (options_ >= 0) {
        const int mark = anchorMark(screen_, options_);
        if (mark >= 0) {
            const std::string& caption = screen_.text(mark);
            const int anchor = screen_.find(puck_, static_cast<std::uint32_t>(std::strtoul(caption.c_str(), nullptr, 16)));
            if (anchor >= 0) {
                const auto to = onScreen(screen_, anchor), from = onScreen(screen_, mark);
                screen_.move(options_, screen_.x(options_) + to[0] - from[0], screen_.y(options_) + to[1] - from[1]);
            }
        }
        screen_.setVisible(options_, false);
        // The script's area stops short of the buttons. The game shows the menu out to the right end
        // of the frame holding them, so they all take the mouse.
        if (const int buttons = screen_.find(options_, kOptionsButtons); buttons >= 0) {
            screen_.resize(options_, screen_.x(buttons) + screen_.width(buttons), screen_.height(options_));
        }
        optionsMenu_.setMenu(options_);
        gameOptions_.load(GameOptionsPanel::Place::Neighborhood);
        graphicsOptions_.load(GraphicsOptionsPanel::Place::Neighborhood);
        audioOptions_.load();
        cameraOptions_.load();
        gameTips_.load();
        credits_.load();
    }
    // The decorations bin is placed by its anchor, as the options menu is.
    if (const int bin = decorations_.load(screen_, data_, std::move(content.decorations)); bin >= 0) {
        const int mark = anchorMark(screen_, bin);
        const int anchor = mark >= 0 ? screen_.find(puck_, static_cast<std::uint32_t>(std::strtoul(screen_.text(mark).c_str(), nullptr, 16))) : -1;
        if (anchor >= 0) {
            const auto to = onScreen(screen_, anchor), from = onScreen(screen_, mark);
            screen_.move(bin, screen_.x(bin) + to[0] - from[0], screen_.y(bin) + to[1] - from[1]);
        }
    }
    // The puck and top bar are drawn over the bins and the options.
    screen_.raise(panel_);
    bin_ = Bin::None;
}

void NeighborhoodUi::setSize(int width, int height) {
    const int down = height - height_;
    width_ = width;
    height_ = height;
    if (panel_ < 0) {
        return;
    }
    screen_.resize(panel_, width_, height_);
    for (const int window : {puck_, families_, lots_, options_, decorations_.window()}) {
        if (window >= 0) {
            screen_.move(window, screen_.x(window), screen_.y(window) + down);
        }
    }
    // A strip holds as many columns as fit before the screen's right edge, so a new width or UI
    // scale lays its tiles out again.
    for (Strip* strip : {&familyStrip_, &lotStrip_, &specialtyStrip_}) {
        if (strip->rows[0] >= 0 || strip->rows[1] >= 0) {
            layoutStrip(*strip);
        }
    }
}

void NeighborhoodUi::close() {
    // Removed rather than hidden: the next neighborhood loads its own panel and bins.
    gameOptions_.remove();
    graphicsOptions_.remove();
    audioOptions_.remove();
    cameraOptions_.remove();
    gameTips_.remove();
    credits_.remove();
    optionsMenu_.setMenu(-1);
    decorations_.remove();
    for (const int w : {panel_, families_, lots_, glow_, glowTail_, movingPicture_, card_, tag_, options_, lotPopup_[0], familyPopup_[0]}) {
        screen_.remove(w);
    }
    popup_ = popupPointer_ = -1;
    lotPopup_ = familyPopup_ = {-1, -1};
    popupBox_ = nullptr;
    popupStrip_ = pendingStrip_ = nullptr;
    pendingTile_ = -1;
    popupShown_ = false;
    panel_ = families_ = lots_ = puck_ = glow_ = glowTail_ = movingPicture_ = card_ = tag_ = options_ = -1;
    tagLines_.clear();
    tagIcons_.clear();
    tagLot_ = 0;
    shownBio_ = nullptr;
    simsReadingLot_ = 0;
    cards_.clear();
    cardLot_ = 0;
    binBeforeCard_ = Bin::None;
    hidden_.clear();
    hiddenForCamera_.clear();
    scriptShown_.clear();
    familyStrip_ = {};
    lotStrip_ = {};
    specialtyStrip_ = {};
    chosenStrip_ = nullptr;
    catalog_.clear();
    bin_ = Bin::None;
}

// The puck shows one of its bins or its options at a time, as the game does: opening one closes
// the other.
void NeighborhoodUi::showBin(Bin bin) {
    bin_ = bin;
    if (bin != Bin::None) {
        showOptions(false);
    }
    screen_.setVisible(families_, bin == Bin::Families);
    screen_.setVisible(lots_, bin == Bin::Lots);
    decorations_.show(bin == Bin::Decorations);
    // The lots bin's tool goes with the bin (what the game does then is not known yet). Opening the
    // decorations bin picks its Hand Tool, and another tab lets go of it, so nothing stays in hand.
    if (bin == Bin::Decorations) {
        setTool(Tool::Decorate);
        decorationChoice_ = DecorationBin::Choice{};
    } else if (bin != Bin::Lots || tool_ == Tool::Decorate) {
        setTool(Tool::None);
    }
    for (const std::uint32_t button : {kPuckFamilies, kPuckStudents}) {
        for (const int c : childrenWithId(screen_, puck_, button)) {
            screen_.setChecked(c, bin == Bin::Families);
        }
    }
    screen_.setChecked(screen_.find(puck_, kPuckLots), bin == Bin::Lots);
    screen_.setChecked(screen_.find(puck_, kPuckDecorations), bin == Bin::Decorations);
}

void NeighborhoodUi::tabKey(std::int32_t tab) {
    if (puck_ < 0 || !screen_.visible(puck_)) {
        return;
    }
    std::uint32_t id = 0;
    switch (tab) {
    case 1: id = kPuckFamilies; break;
    case 2: id = kPuckLots; break;
    case 3: id = kPuckOptions; break;
    case 5: id = kPuckDecorations; break;
    default: return;
    }
    // A greyed button's key works too, as in the game. The Families button does what the Students one does.
    if (const int button = screen_.find(puck_, id); button >= 0) {
        (void)clicked(button);
    }
}

NeighborhoodUi::CameraButton NeighborhoodUi::heldCameraButton() const {
    if (puck_ < 0) {
        return CameraButton::None;
    }
    for (std::size_t i = 0; i < std::size(kCameraButtons); ++i) {
        if (const int button = screen_.find(puck_, kCameraButtons[i]); button >= 0 && screen_.held(button)) {
            return static_cast<CameraButton>(i + 1);
        }
    }
    return CameraButton::None;
}

bool NeighborhoodUi::collegeOpen() const { return hoodType_ == kUniversity; }

NeighborhoodUi::Action NeighborhoodUi::clicked(int window) {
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
    if (stripClicked(lotStrip_, window) || stripClicked(familyStrip_, window) || stripClicked(specialtyStrip_, window) || lotBinClicked(window) ||
        popupClicked(window)) {
        return Action::None;
    }
    if (decorations_.clicked(window)) {
        if (const auto choice = decorations_.takeChoice()) {
            setTool(Tool::Decorate);
            decorationChoice_ = choice;
        }
        return Action::None;
    }
    const std::uint32_t id = cardButton(window);
    if (id == kMainMenu) {
        return Action::MainMenu;
    }
    if (id == kUniversityChooser && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::CollegeChooser;
    }
    if (id == kDowntownChooser && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::DowntownChooser;
    }
    if (id == kShoppingChooser && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::ShoppingChooser;
    }
    if (id == kVacationChooser && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::VacationChooser;
    }
    // The season button is a pack button, and opens the Season Chooser in place of a chooser.
    constexpr std::uint32_t kSeasonChooser = 0x10000007;
    if (id == kSeasonChooser && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::SeasonChooser;
    }
    if (id == kReturn && screen_.id(screen_.parent(window)) == kTopBar) {
        return Action::ReturnToMain;
    }
    if ((id == kMoveFamily || id == kMoveStudents) && families_ >= 0 && screen_.parent(window) == families_) {
        // Unlike the lots bin's tools it is let go of with a second click.
        setTool(tool_ == Tool::MoveFamily ? Tool::None : Tool::MoveFamily);
        return Action::None;
    }
    if ((id == kNewFamily || id == kNewStudents) && families_ >= 0 && screen_.parent(window) == families_) {
        return Action::CreateFamily;
    }
    if (id == kToCollege && families_ >= 0 && screen_.parent(window) == families_) {
        return Action::SendToCollege;
    }
    if (screen_.parent(window) == puck_ && id == kPuckOptions) {
        showOptions(!screen_.visible(options_));
    } else if (screen_.parent(window) == puck_ && id == kDayNight) {
        return Action::DayNight;
    } else if (screen_.parent(window) == puck_ && id == kPuckStory) {
        return Action::Story;
    } else if (screen_.parent(window) == puck_ && id == kPuckSnapshot) {
        return Action::Snapshot;
    } else if (options_ >= 0 && window == screen_.find(options_, kOptionsQuit)) {
        return Action::Quit;
    } else if (options_ >= 0 && window == screen_.find(options_, kOptionsMainMenu)) {
        return Action::MainMenu;
    } else if (screen_.parent(window) == puck_ && (id == kPuckFamilies || id == kPuckStudents || id == kPuckLots || id == kPuckDecorations)) {
        // A bin button closes an open card first. The bin the card closed stays closed, as the
        // button picks the bin now.
        binBeforeCard_ = Bin::None;
        hideCard();
        const Bin bin = id == kPuckLots ? Bin::Lots : id == kPuckDecorations ? Bin::Decorations : Bin::Families;
        showBin(bin_ == bin ? Bin::None : bin);
    } else if (id == kFamilyClose || id == kEmptyLotClose || id == kApartmentClose || id == HouseholdInfoPage::kClose) {
        hideCard();
    } else if (card_ >= 0 && cardLot_ != 0 && (id == kFamilyFriends || id == kApartmentFriends || id == HouseholdInfoPage::kFriends)) {
        setFriendsShown(!friendsShown_);
    } else if (card_ >= 0 && cardLot_ != 0 && (id == kFamilyInfo || id == HouseholdInfoPage::kBackToHouse)) {
        setHouseInfo(id == kFamilyInfo);
    } else if (card_ >= 0 && cardLot_ != 0 && ((id == kApartmentInfo && apartmentRow_ > 0) || id == HouseholdInfoPage::kBackToApartments)) {
        apartmentInfo_ = id == kApartmentInfo;
        refillCard();
    } else if (card_ >= 0 && cardLot_ != 0 && infoPage_.clicked(id)) {
        return Action::None;
    } else if (card_ >= 0 && cardLot_ != 0 && id == kRenameLot) {
        return Action::RenameLot;
    } else if (card_ >= 0 && cardLot_ != 0 && std::find(kPackageLot.begin(), kPackageLot.end(), id) != kPackageLot.end()) {
        return Action::PackageLot;
    } else if (card_ >= 0 && id == kEmptyLotEnter && lotToEnter() != 0 &&
               std::ranges::any_of(kEmptyLotLayouts, [&](const EmptyLotLayout& l) { return screen_.parent(window) == screen_.find(card_, l.layout); })) {
        return Action::EnterLot;
    } else if (card_ >= 0 && ((screen_.parent(window) == screen_.find(card_, kForSaleLayout) && (id == kForSaleClose || id == kForSaleEnter)) ||
                              (screen_.parent(window) == screen_.find(card_, kSpaceLayout) && (id == kSpaceClose || id == kSpaceEnter)))) {
        if (id == kForSaleClose || id == kSpaceClose) {
            hideCard();
        } else if (lotToEnter() != 0) {
            return Action::EnterLot;
        }
    } else if (const int n = static_cast<int>((id - kApartmentLayout) / kRowStep);
               card_ >= 0 && screen_.parent(window) == screen_.find(card_, kApartmentLayout) && n >= 1 && n <= kApartmentRows &&
               id == kApartmentLayout + kRowStep * static_cast<std::uint32_t>(n) + kRowChoose) {
        // Only a household's row can be chosen. A second click on a household's row within 250 ms
        // enters the chosen apartment, as Enter Lot does.
        constexpr std::uint64_t kDoubleClickNs = 250'000'000;
        if (const auto card = cards_.find(cardLot_);
            card != cards_.end() && n <= static_cast<int>(card->second.households.size()) && card->second.households[static_cast<std::size_t>(n - 1)]) {
            chooseApartment(n);
            const std::uint64_t now = ts2::platform::ticksNs();
            const bool twice = apartmentRowClicked_ && now - *apartmentRowClicked_ <= kDoubleClickNs;
            apartmentRowClicked_ = now;
            if (twice && pickingTenant_) {
                return Action::MoveTenant;
            }
            if (twice && joining_) {
                return tenantToJoin() ? Action::JoinTenant : Action::None;
            }
            if (twice && lotToEnter() != 0) {
                return Action::EnterLot;
            }
        }
    } else if (pickingTenant_ && id == kApartmentMove) {
        return Action::MoveTenant;
    } else if (joining_ && (id == kApartmentMove || id == kApartmentMerge || id == HouseholdInfoPage::kEnter)) {
        return tenantToJoin() ? Action::JoinTenant : Action::None;
    } else if ((id == kFamilyEnter || id == kApartmentEnter || id == HouseholdInfoPage::kEnter) && lotToEnter() != 0) {
        return Action::EnterLot;
    }
    return Action::None;
}

void NeighborhoodUi::setLotName(std::uint32_t lot, const std::string& name) {
    const auto card = cards_.find(lot);
    if (card == cards_.end()) {
        return;
    }
    card->second.address = name;
    if (lot == cardLot_) {
        refillCard();
    }
}

void NeighborhoodUi::hideWindows(HiddenWindows& hidden, std::initializer_list<int> windows) {
    if (!hidden.empty()) {
        return;
    }
    for (const int w : windows) {
        if (w >= 0) {
            hidden.emplace_back(w, screen_.visible(w));
            screen_.setVisible(w, false);
        }
    }
}

void NeighborhoodUi::showHidden(HiddenWindows& hidden) {
    for (const auto& [w, shown] : hidden) {
        screen_.setVisible(w, shown);
    }
    hidden.clear();
}

void NeighborhoodUi::hideAll(bool hide) {
    if (hide) {
        hideWindows(hidden_, {panel_, families_, lots_, glow_, glowTail_, movingPicture_, card_, tag_, options_, decorations_.window()});
    } else {
        showHidden(hidden_);
    }
}

void NeighborhoodUi::hideForFreeCamera(bool hide) {
    if (hide) {
        decorations_.closeDescription();
        hideWindows(hiddenForCamera_, {puck_, families_, lots_, decorations_.window(), options_, movingPicture_});
    } else {
        showHidden(hiddenForCamera_);
    }
}

void NeighborhoodUi::showOptions(bool show) {
    if (options_ < 0) {
        return;
    }
    if (show) {
        showBin(Bin::None);
    } else {
        optionsMenu_.close();
    }
    screen_.setVisible(options_, show);
    screen_.setChecked(screen_.find(puck_, kPuckOptions), show);
}

bool NeighborhoodUi::clickable(std::uint32_t lot) const {
    return cards_.contains(lot);
}

bool NeighborhoodUi::showsEmptyLotMessage(std::uint32_t lot) const {
    const LotCard* clicked = card(lot);
    return clicked != nullptr && !binOpen() && !clicked->livedOn() && !clicked->visited;
}

bool NeighborhoodUi::enterableEmpty(std::uint32_t lot) const {
    const LotCard* clicked = card(lot);
    return clicked != nullptr && !clicked->livedOn() && !clicked->owned;
}

void NeighborhoodUi::setCardPoint(int x, int y) {
    if (glowTail_ < 0 || card_ < 0 || !screen_.visible(card_) || glowPanel_ < 0 || glowPoint_ == std::array<int, 2>{x, y}) {
        return;
    }
    glowPoint_ = {x, y};
    // Only the reach to the lot moves with the camera. The box under it was drawn with the card.
    CardGlow tail = tailGlow(glowBox(glowPanelRect_), glowBoxPicture_, glowBoxAt_[0], glowBoxAt_[1], static_cast<float>(x),
                             static_cast<float>(y), width_, height_);
    showGlow(glowTail_, std::move(tail.picture), tail.x, tail.y);
}

void NeighborhoodUi::showGlow(int window, ts2::tga::Pixels picture, int x, int y) {
    if (picture.width == 0) {
        screen_.setVisible(window, false);
        return;
    }
    screen_.move(window, x, y);
    screen_.resize(window, static_cast<int>(picture.width), static_cast<int>(picture.height));
    screen_.setImage(window, std::move(picture));
    screen_.setVisible(window, true);
}

void NeighborhoodUi::showCard(std::uint32_t lot, int lotX, int lotY, bool join) {
    const auto found = cards_.find(lot);
    if (card_ < 0 || found == cards_.end()) {
        return;
    }
    const LotCard& card = found->second;
    joining_.reset();
    if (const BinItem* family = movingFamily(); join && family != nullptr) {
        joining_ = family->count;
    }
    // The open bin closes while a card shows, as the game closes it.
    binBeforeCard_ = bin_;
    showBin(Bin::None);
    apartmentInfo_ = false;
    const std::uint32_t layout = fillCard(card);
    sizeCard(layout);
    // Beside the lot, on the side away from the screen's middle, and centred top to bottom. A card
    // that would run off the right edge keeps to the screen.
    const int w = screen_.width(card_), h = screen_.height(card_), half = width_ / 2;
    const int at = std::clamp(lotX, 0, width_);
    int x = 0;
    if (at < half) {
        x = at + kCardGap;
        if (x + w > width_) {
            x = w > half ? width_ - w : half;
        }
    } else {
        x = std::max(0, at - w - kCardGap);
    }
    screen_.move(card_, x, (height_ - h) / 2);
    screen_.setVisible(card_, true);
    surroundCard(layout);
    glowPoint_ = {std::numeric_limits<int>::min(), 0};
    setCardPoint(lotX, lotY);
    screen_.raise(glow_);
    screen_.raise(glowTail_);
    screen_.raise(card_);
    cardLot_ = lot;
    if (joining_) {
        screen_.setModalQuietly(card_);
    }
    setFriendsShown(false);
    enableFriendsButton();
}

std::pair<const NeighborhoodUi::LotCard::Friends*, std::uint32_t> NeighborhoodUi::cardFriends() const {
    const auto found = cards_.find(cardLot_);
    if (found == cards_.end()) {
        return {nullptr, 0};
    }
    const LotCard& card = found->second;
    if (card.households.empty()) {
        return {card.family != 0 ? &card.friends : nullptr, cardLot_};
    }
    if (apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(card.households.size())) {
        return {nullptr, 0};
    }
    const auto& household = card.households[static_cast<std::size_t>(apartmentRow_ - 1)];
    return {household ? &household->friends : nullptr, household ? household->lot : 0};
}

std::optional<NeighborhoodUi::Friends> NeighborhoodUi::shownFriends() const {
    const auto [friends, home] = cardFriends();
    return friendsShown_ && friends != nullptr ? std::optional(Friends{home, friends->lots}) : std::nullopt;
}

std::vector<int> NeighborhoodUi::friendsButtons() const {
    std::vector<int> out;
    for (const int layout : screen_.children(card_)) {
        for (const int window : screen_.children(layout)) {
            if (const std::uint32_t id = cardButton(window); id == kFamilyFriends || id == kApartmentFriends || id == HouseholdInfoPage::kFriends) {
                out.push_back(window);
            }
        }
    }
    return out;
}

void NeighborhoodUi::setFriendsShown(bool shown) {
    friendsShown_ = shown;
    for (const int button : friendsButtons()) {
        screen_.setChecked(button, shown);
    }
}

void NeighborhoodUi::enableFriendsButton() {
    const auto* friends = cardFriends().first;
    for (const int button : friendsButtons()) {
        screen_.setEnabled(button, friends != nullptr && friends->any);
    }
}

std::uint32_t NeighborhoodUi::fillCard(const LotCard& card) {
    for (const int c : screen_.children(card_)) {
        screen_.setVisible(c, false);
    }
    shownBio_ = nullptr;
    if (card.forSale && card.apartmentLot) {
        showSpaceAvailable(card);
        return kSpaceLayout;
    }
    if (!card.livedOn()) {
        return showEmptyLot(card);
    }
    if (!card.households.empty() && !apartmentInfo_) {
        showApartments(card);
        return kApartmentLayout;
    }
    if (!card.households.empty() || houseInfo_) {
        showInfo(card);
        return HouseholdInfoPage::kLayout;
    }
    return showHousehold(card);
}

std::uint32_t NeighborhoodUi::showEmptyLot(const LotCard& card) {
    const auto kind = ts2::sim::emptyLotCard({card.lotType, card.owned, hoodType_});
    if (kind == ts2::sim::EmptyLotCard::ForSale) {
        showForSale(card);
        return kForSaleLayout;
    }
    const auto at = static_cast<std::size_t>(kind);
    const EmptyLotLayout& shown = kEmptyLotLayouts[at];
    const int layout = screen_.find(card_, shown.layout);
    screen_.setVisible(layout, true);
    screen_.setText(screen_.find(layout, shown.address), card.address);
    lotTexts_[at].setText(screen_, card.text.empty() ? lotTextHint_ : card.text);
    watchCardText(lotTexts_[at], card.text.empty());
    if (shown.value != 0) {
        const auto& value = card.owned ? card.ownedValue : card.value;
        screen_.setText(screen_.find(layout, shown.value), value ? ts2::content::moneyText(*value) : std::string{});
    }
    showOwner(card);
    showBusiness(card);
    if (card.community) {
        screen_.setEnabled(screen_.find(layout, kPackageCommunityLot), !card.visited);
    }
    return shown.layout;
}

void NeighborhoodUi::setLotLine(std::uint32_t layout, std::uint32_t line, const std::optional<std::string>& value) {
    screen_.setText(screen_.find(screen_.find(card_, layout), line), value ? ts2::content::formatted(lotLines_[line], {*value}) : std::string{});
}

// An unknown owner leaves the line empty. A vacation home nobody owns has the line without a name.
void NeighborhoodUi::showOwner(const LotCard& card) {
    std::optional<std::string> name;
    if (!card.owned) {
        name.emplace();
    } else if (!card.sims.empty()) {
        name = card.sims.front().name;
    }
    setLotLine(kOwnedCommunityLayout, kBusinessOwner, name);
    setLotLine(kVacationHomeLayout, kVacationHomeOwner, name);
}

void NeighborhoodUi::showBusiness(const LotCard& card) {
    std::optional<std::string> rank, employees, customers;
    if (card.business) {
        const std::int64_t name = card.business->rank + kFirstRankName;
        const bool known = name > 0 && name <= 0xFFFF;
        rank = known ? data_.text(kLiveText, kRankNames << 16 | static_cast<std::uint32_t>(name)) : std::string{};
        employees = ts2::content::groupedNumber(static_cast<std::int64_t>(card.business->employees));
        customers = ts2::content::groupedNumber(static_cast<std::int64_t>(card.business->customers));
    }
    setLotLine(kOwnedCommunityLayout, kBusinessRank, rank);
    setLotLine(kOwnedCommunityLayout, kBusinessEmployees, employees);
    setLotLine(kOwnedCommunityLayout, kBusinessCustomers, customers);
}

void NeighborhoodUi::sizeCard(std::uint32_t layout) {
    if (const int shown = screen_.find(card_, layout); shown >= 0) {
        screen_.resize(card_, screen_.width(shown), screen_.height(shown));
    }
}

std::uint32_t NeighborhoodUi::showHousehold(const LotCard& card) {
    const std::uint32_t shown = card.text.empty() ? kFamilyNoBioLayout : kFamilyLayout;
    const int layout = screen_.find(card_, shown);
    const auto part = [&](std::uint32_t id) { return screen_.find(layout, shown + (id - kFamilyLayout)); };
    screen_.setVisible(layout, true);
    for (const auto& [id, text] : {std::pair{kFamilyName, &card.name}, std::pair{kFamilyAddress, &card.address}}) {
        const int window = part(id);
        screen_.setText(window, *text);
        screen_.fitText(window, kCardEllipsis);
    }
    screen_.setText(part(kFamilyFunds), card.money && card.lotType != kDormLot ? ts2::content::moneyText(*card.money) : std::string{});
    screen_.setChecked(part(kFamilyInfo), false);
    if (!card.text.empty()) {
        bio_.setText(screen_, card.text);
        watchCardText(bio_, false);
    }
    // A household without a picture shows none, not the last card's.
    screen_.setImage(part(kFamilyPicture),
                     card.picture.width > 0 ? card.picture : ts2::tga::Pixels{1, 1, std::vector<std::uint8_t>(4, 0)});
    return shown;
}

std::uint32_t NeighborhoodUi::cardButton(int window) const {
    const std::uint32_t id = screen_.id(window);
    const int layout = window >= 0 ? screen_.parent(window) : -1;
    const bool noBio = layout >= 0 && screen_.parent(layout) == card_ && screen_.id(layout) == kFamilyNoBioLayout;
    return noBio ? kFamilyLayout + (id - kFamilyNoBioLayout) : id;
}

void NeighborhoodUi::watchCardText(DescriptionBox& box, bool hint) {
    shownBio_ = &box;
    cardHint_ = hint;
    cardTextSeen_ = box.text();
}

void NeighborhoodUi::followTypedText() {
    if (cardBio() == nullptr) {
        followFamilyPopupText();
        return;
    }
    const auto found = cards_.find(cardLot_);
    if (shownBio_ == nullptr || found == cards_.end()) {
        return;
    }
    if (cardHint_) {
        if (!shownBio_->focused()) {
            return;
        }
        cardHint_ = false;
        shownBio_->replaceText(screen_, {});
        cardTextSeen_.clear();
        return;
    }
    const std::string& text = shownBio_->text();
    if (text == cardTextSeen_) {
        return;
    }
    cardTextSeen_ = text;
    LotCard& card = found->second;
    if (!card.livedOn()) {
        card.text = text;
        typed_.descriptions[cardLot_] = text;
    } else if (card.households.empty()) {
        card.text = text;
        typed_.bios[card.family] = text;
    } else if (apartmentRow_ >= 1 && apartmentRow_ <= static_cast<int>(card.households.size())) {
        if (auto& household = card.households[static_cast<std::size_t>(apartmentRow_ - 1)]) {
            household->bio = text;
            typed_.bios[household->family] = text;
        }
    }
}

void NeighborhoodUi::followFamilyPopupText() {
    if (!popupShown_ || popupBox_ != &familyPopupBio_ || familyPopupBio_.text() == popupTextSeen_) {
        return;
    }
    popupTextSeen_ = familyPopupBio_.text();
    typed_.bios[popupHousehold_] = popupTextSeen_;
    const auto item = std::ranges::find(familyStrip_.items, popupHousehold_, &BinItem::household);
    if (item != familyStrip_.items.end()) {
        item->familyBio = popupTextSeen_;
    }
}

void NeighborhoodUi::giveAspiration(std::uint32_t guid, std::int16_t aspiration) {
    typed_.aspirations[guid] = aspiration;
    keepTypedTexts();
}

void NeighborhoodUi::keepTypedTexts() {
    if (typed_.empty()) {
        return;
    }
    const auto takeAspirations = [this](std::vector<CardSim>& sims) {
        for (CardSim& sim : sims) {
            if (const auto given = typed_.aspirations.find(sim.guid); given != typed_.aspirations.end()) {
                sim.aspiration = given->second;
            }
        }
    };
    const auto take = [](const std::map<std::uint32_t, std::string>& texts, std::uint32_t id, std::string& text) {
        if (const auto typed = texts.find(id); typed != texts.end()) {
            text = typed->second;
        }
    };
    for (auto& [lot, card] : cards_) {
        takeAspirations(card.sims);
        if (!card.livedOn()) {
            take(typed_.descriptions, lot, card.text);
        } else if (card.family != 0) {
            take(typed_.bios, card.family, card.text);
        }
        for (auto& household : card.households) {
            if (household) {
                take(typed_.bios, household->family, household->bio);
                takeAspirations(household->sims);
            }
        }
    }
}

void NeighborhoodUi::showInfo(const LotCard& card) {
    bool noBio = false;
    if (card.households.empty()) {
        const std::string worth = card.money && card.lotType != kDormLot ? ts2::content::moneyText(*card.money) : std::string{};
        infoPage_.show({card.address, card.name, worth, card.text, false}, card.sims);
        noBio = card.text.empty();
    } else if (apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(card.households.size())) {
        return;
    } else if (const auto& household = card.households[static_cast<std::size_t>(apartmentRow_ - 1)]) {
        // An apartment adds nothing to its household's worth.
        infoPage_.show({card.address, household->name, ts2::content::moneyText(household->funds), household->bio, true}, household->sims);
        noBio = household->bio.empty();
    }
    watchCardText(infoPage_.bio(), noBio);
}

void NeighborhoodUi::refillCard() {
    const auto card = cards_.find(cardLot_);
    if (card == cards_.end()) {
        return;
    }
    if (shownBio_ != nullptr) {
        shownBio_->unfocus(screen_);
    }
    const std::uint32_t layout = fillCard(card->second);
    sizeCard(layout);
    surroundCard(layout);
    enableFriendsButton();
    const std::array<int, 2> point = glowPoint_;
    glowPoint_ = {std::numeric_limits<int>::min(), 0};
    setCardPoint(point[0], point[1]);
}

void NeighborhoodUi::setHouseInfo(bool info) {
    houseInfo_ = info;
    if (!ts2::content::saveUserProps(user_, {{kHouseInfoKey, {info ? "true" : "false", true}}})) {
        ts2::diag::warnOnce("neighborhood: the lot card's Info choice could not be saved to userProps.xml");
    }
    refillCard();
}

void NeighborhoodUi::readCardSims() {
    using namespace std::chrono_literals;
    if (simsReading_.valid()) {
        if (simsReading_.wait_for(0s) != std::future_status::ready) {
            return;
        }
        std::vector<CardSim> sims = simsReading_.get();
        // Cards read again meanwhile have their own Sims to complete.
        const auto card = cards_.find(std::exchange(simsReadingLot_, 0));
        if (card == cards_.end()) {
            return;
        }
        for (std::size_t i = 0; i < std::min(sims.size(), card->second.sims.size()); ++i) {
            sims[i].aspiration = card->second.sims[i].aspiration;
        }
        card->second.sims = std::move(sims);
        card->second.simsComplete = true;
        newCardSims_ = true;
        if (card->first == cardLot_ && !card->second.livedOn()) {
            showOwner(card->second);
        } else if (card->first == cardLot_ && houseInfo_) {
            infoPage_.setSims(card->second.sims);
        }
        return;
    }
    const auto card = cards_.find(cardLot_);
    if (card == cards_.end() || card->second.sims.empty() || card->second.simsComplete) {
        return;
    }
    simsReadingLot_ = cardLot_;
    simsReading_ = std::async(std::launch::async, [sims = card->second.sims, characters = characters_, install = install_]() mutable {
        try {
            completeCardSims(sims, characters.get(), install);
        } catch (const std::exception& ex) {
            ts2::diag::warnOnce(std::string("neighborhood: a card's Sims can't be read: ") + ex.what());
        }
        return std::move(sims);
    });
}

void NeighborhoodUi::surroundCard(std::uint32_t layout) {
    const int shown = screen_.find(card_, layout);
    glowPanel_ = screen_.find(shown, layout | 1);
    if (glowPanel_ < 0) {
        glowPanel_ = screen_.find(shown, kEmptyLotPanel);
    }
    if (glowPanel_ < 0) {
        showGlow(glow_, {}, 0, 0);
        showGlow(glowTail_, {}, 0, 0);
        return;
    }
    int px = 0, py = 0;
    for (int up = glowPanel_; up >= 0; up = screen_.parent(up)) {
        px += screen_.x(up);
        py += screen_.y(up);
    }
    const auto f = [](int v) { return static_cast<float>(v); };
    glowPanelRect_ = {f(px), f(py), f(px + screen_.width(glowPanel_)), f(py + screen_.height(glowPanel_))};
    CardGlow box = boxGlow(glowBox(glowPanelRect_), width_, height_);
    glowBoxPicture_ = box.picture;
    glowBoxAt_ = {box.x, box.y};
    showGlow(glow_, std::move(box.picture), box.x, box.y);
}

void NeighborhoodUi::showForSale(const LotCard& card) {
    const int layout = screen_.find(card_, kForSaleLayout);
    screen_.setVisible(layout, true);
    // A dorm has "Space Available" as an apartment lot does, and no price.
    const std::uint32_t title = card.lotType == kDormLot ? kSpaceAvailable : hoodType_ == kUniversity ? kForRentTitleText : kForSaleTitleText;
    screen_.setText(screen_.find(layout, kForSaleTitle), data_.text(kNeighborhoodText, title));
    screen_.setText(screen_.find(layout, kForSaleAddress), card.address);
    screen_.setText(screen_.find(layout, kForSalePrice), card.value && card.lotType != kDormLot ? ts2::content::moneyText(*card.value) : std::string{});
}

void NeighborhoodUi::showSpaceAvailable(const LotCard& card) {
    const int layout = screen_.find(card_, kSpaceLayout);
    screen_.setVisible(layout, true);
    screen_.setText(screen_.find(layout, kSpaceTitle), data_.text(kNeighborhoodText, kSpaceAvailable));
    screen_.setText(screen_.find(layout, kSpaceAddress), card.address);
    std::string units = data_.text(kNeighborhoodText, kApartmentUnits);
    if (const auto at = units.find("%d"); at != std::string::npos) {
        units.replace(at, 2, std::to_string(card.apartments));
    }
    screen_.setText(screen_.find(layout, kSpaceUnits), units);
    std::string rent = data_.text(kNeighborhoodText, kRentRange);
    for (const std::int64_t money : {card.rent.first, card.rent.second}) {
        if (const auto at = rent.find("%s"); at != std::string::npos) {
            rent.replace(at, 2, ts2::content::moneyText(money));
        }
    }
    screen_.setText(screen_.find(layout, kSpaceRent), rent);
}

void NeighborhoodUi::showApartments(const LotCard& card) {
    const int layout = screen_.find(card_, kApartmentLayout);
    screen_.setVisible(layout, true);
    screen_.setText(screen_.find(layout, kApartmentName), card.address);
    screen_.fitText(screen_.find(layout, kApartmentName), kCardEllipsis);
    std::string rent = data_.text(kNeighborhoodText, kRentRange);
    for (const std::int64_t money : {card.rent.first, card.rent.second}) {
        if (const auto at = rent.find("%s"); at != std::string::npos) {
            rent.replace(at, 2, ts2::content::moneyText(money));
        }
    }
    screen_.setText(screen_.find(layout, kApartmentRent), rent);
    // A row for each apartment: a household's name and funds, or "Unoccupied Apartment" in dark
    // blue with no funds. Only a household's row can be chosen, and the first is.
    const int lived = static_cast<int>(card.households.size());
    apartmentRow_ = 0;
    for (int n = 1; n <= kApartmentRows; ++n) {
        const std::uint32_t row = kApartmentLayout + kRowStep * static_cast<std::uint32_t>(n);
        const int rowWindow = screen_.find(layout, row), choose = screen_.find(layout, row | kRowChoose);
        const bool shown = n <= std::max(lived, card.apartments);
        screen_.setVisible(rowWindow, shown);
        screen_.setVisible(choose, shown);
        if (!shown) {
            continue;
        }
        // The buttons over the Sims' thumbnails only show them here.
        for (std::uint32_t k = 1; k <= kRowSims; ++k) {
            screen_.setEnabled(screen_.find(rowWindow, row | k), false);
        }
        const int name = screen_.find(rowWindow, row | kRowName), funds = screen_.find(rowWindow, row | kRowFunds);
        if (n > lived) {
            screen_.setText(name, data_.text(kNeighborhoodText, kUnoccupied));
            screen_.setTextColor(name, kAtHomeColor);
            screen_.setVisible(funds, false);
            screen_.setEnabled(choose, false);
            continue;
        }
        const auto& household = card.households[static_cast<std::size_t>(n - 1)];
        if (!household) {
            continue;
        }
        // While a household picks whom to join, a tenant it can't join is red and can't be chosen.
        const bool open = !joining_ || canJoin(*household);
        const auto& color = !open ? kCannotJoinColor : household->atHome ? kAtHomeColor : kAwayColor;
        screen_.setText(name, household->name);
        screen_.setTextColor(name, color);
        screen_.setText(funds, ts2::content::moneyText(household->funds));
        screen_.setTextColor(funds, color);
        screen_.setVisible(funds, true);
        showApartmentSims(n, *household);
        screen_.setEnabled(choose, open);
        if (open && apartmentRow_ == 0) {
            chooseApartment(n);
        }
    }
    screen_.setChecked(screen_.find(layout, kApartmentInfo), false);
    // From a lot click the card enters the lot. From the family bin it merges the family with a tenant,
    // or moves a tenant out.
    screen_.setVisible(screen_.find(layout, kApartmentEnter), !joining_ && !pickingTenant_);
    screen_.setVisible(screen_.find(layout, kApartmentMove), joining_ || pickingTenant_);
    screen_.setVisible(screen_.find(layout, kApartmentMerge), joining_.has_value());
}

bool NeighborhoodUi::canJoin(const LotCard::Tenant& tenant) const {
    return joining_ && ts2::sim::combineRefusal(tenant.count, *joining_, !tenant.atHome, householdLimits_) == ts2::sim::CombineRefusal::None;
}

std::optional<NeighborhoodUi::LotCard::Tenant> NeighborhoodUi::tenantToJoin() const {
    const auto card = cards_.find(cardLot_);
    if (!joining_ || card == cards_.end() || apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(card->second.households.size())) {
        return std::nullopt;
    }
    const auto& tenant = card->second.households[static_cast<std::size_t>(apartmentRow_ - 1)];
    return tenant && canJoin(*tenant) ? tenant : std::nullopt;
}

NeighborhoodUi::Resident NeighborhoodUi::residentOf(std::uint32_t building, const LotCard::Tenant& tenant) {
    return {tenant.family, tenant.lot, ts2::sim::lot_type::kApartment, 0, building, tenant.name, tenant.visiting};
}

std::optional<NeighborhoodUi::Resident> NeighborhoodUi::resident(std::uint32_t lot) const {
    const LotCard* shown = card(lot);
    if (shown == nullptr) {
        return std::nullopt;
    }
    if (shown->family != 0) {
        return Resident{shown->family, lot, shown->lotType, shown->worth, 0, shown->name, shown->visiting};
    }
    const auto lived = [](const auto& household) { return household.has_value(); };
    return std::ranges::count_if(shown->households, lived) == 1 ? std::optional(residentOf(lot, **std::ranges::find_if(shown->households, lived))) : std::nullopt;
}

void NeighborhoodUi::showTenants(std::uint32_t lot, int lotX, int lotY) {
    pickingTenant_ = true;
    showCard(lot, lotX, lotY);
    if (cardLot_ == lot) {
        screen_.setModalQuietly(card_);
    } else {
        pickingTenant_ = false;
    }
}

std::optional<NeighborhoodUi::Resident> NeighborhoodUi::chosenTenant() const {
    const LotCard* shown = card(cardLot_);
    if (!pickingTenant_ || shown == nullptr || apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(shown->households.size())) {
        return std::nullopt;
    }
    const auto& tenant = shown->households[static_cast<std::size_t>(apartmentRow_ - 1)];
    return tenant ? std::optional(residentOf(cardLot_, *tenant)) : std::nullopt;
}

void NeighborhoodUi::showApartmentSims(int n, const LotCard::Tenant& household) {
    const std::uint32_t row = kApartmentLayout + kRowStep * static_cast<std::uint32_t>(n);
    const int rowWindow = screen_.find(screen_.find(card_, kApartmentLayout), row);
    // A Sim without a portrait leaves its place empty.
    for (std::uint32_t k = 0; k < kRowSims; ++k) {
        const int holder = screen_.find(rowWindow, row | (kRowSimHolders + k));
        const bool sim = k < household.sims.size();
        screen_.setVisible(holder, sim);
        const int picture = screen_.find(holder, kSimThumbPicture);
        const bool drawn = sim && household.sims[k].portrait.width > 0;
        screen_.setVisible(picture, drawn);
        if (drawn) {
            screen_.setImage(picture, household.sims[k].portrait);
        }
    }
}

std::uint32_t NeighborhoodUi::lotToEnter() const {
    const auto card = cards_.find(cardLot_);
    if (card == cards_.end() || card->second.households.empty()) {
        return cardLot_;
    }
    const auto& households = card->second.households;
    if (apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(households.size())) {
        return 0;
    }
    const auto& household = households[static_cast<std::size_t>(apartmentRow_ - 1)];
    return household ? household->lot : 0;
}

std::optional<NeighborhoodUi::Visit> NeighborhoodUi::visitOfChosen() const {
    const auto card = cards_.find(cardLot_);
    if (card == cards_.end()) {
        return std::nullopt;
    }
    const auto visit = [](const auto& household) -> std::optional<Visit> {
        return household.visitingLot != 0 ? std::optional(Visit{household.visitingLot, household.name, household.visiting.value_or("")}) : std::nullopt;
    };
    const auto& households = card->second.households;
    if (households.empty()) {
        return visit(card->second);
    }
    if (apartmentRow_ < 1 || apartmentRow_ > static_cast<int>(households.size()) || !households[static_cast<std::size_t>(apartmentRow_ - 1)]) {
        return std::nullopt;
    }
    return visit(*households[static_cast<std::size_t>(apartmentRow_ - 1)]);
}

void NeighborhoodUi::chooseApartment(int row) {
    const int layout = screen_.find(card_, kApartmentLayout);
    for (int n = 1; n <= kApartmentRows; ++n) {
        screen_.setChecked(screen_.find(layout, kApartmentLayout + kRowStep * static_cast<std::uint32_t>(n) + kRowChoose), n == row);
    }
    apartmentRow_ = row;
    setFriendsShown(false);
    enableFriendsButton();
}

bool NeighborhoodUi::tagShowsLotName(const LotCard& card) const {
    constexpr std::uint8_t kHouse = 0, kGreekHouse = 3, kHotel = 5;
    const bool vacationHome = card.lotType == kHouse && card.owned && hoodType_ >= kFirstVacation && hoodType_ <= kLastVacation;
    return card.lotType == kOrdinaryCommunityLot || card.lotType == kDormLot || card.lotType == kGreekHouse || card.lotType == kHotel || vacationHome;
}

void NeighborhoodUi::showTag(std::uint32_t lot, int x, int y) {
    const auto found = cards_.find(lot);
    if (tag_ < 0 || found == cards_.end()) {
        if (tag_ >= 0) {
            screen_.setVisible(tag_, false);
        }
        tagLot_ = 0;
        return;
    }
    if (lot != tagLot_) {
        const LotCard& card = found->second;
        // The tag's lines: the name, or an apartment lot's households with an empty line between
        // each two, then a lot for sale's price or an apartment lot's rent range in the second font
        // (after an empty line when households are listed).
        struct Line {
            const std::string* font;
            std::string text;
        };
        std::vector<Line> lines;
        const std::string rentRange = ts2::content::moneyText(card.rent.first) + " - " + ts2::content::moneyText(card.rent.second);
        if (!card.households.empty()) {
            for (std::size_t i = 0; i < card.households.size(); ++i) {
                if (i > 0) {
                    lines.push_back({&kTagFont, {}});
                }
                lines.push_back({&kTagFont, card.households[i] ? card.households[i]->name : std::string{}});
            }
            if (static_cast<int>(card.households.size()) < card.apartments) {
                lines.push_back({&kTagPriceFont, {}});
                lines.push_back({&kTagPriceFont, rentRange});
            }
        } else if (tagShowsLotName(card)) {
            lines.push_back({&kTagFont, card.address});
        } else if (card.forSale || card.family == 0) {
            const bool rented = hoodType_ == kUniversity || card.apartmentLot;
            lines.push_back({&kTagFont, data_.text(kNeighborhoodText, rented ? kForRentTitleText : kForSale)});
            if (card.apartmentLot && card.apartments > 0) {
                lines.push_back({&kTagPriceFont, rentRange});
            } else if (card.money) {
                lines.push_back({&kTagPriceFont, ts2::content::moneyText(*card.money)});
            }
        } else {
            lines.push_back({&kTagFont, card.name});
        }
        int textWidth = 0, textHeight = 0;
        std::vector<std::array<int, 2>> sizes;
        for (const Line& line : lines) {
            sizes.push_back(screen_.textSize(*line.font, line.text.empty() ? std::string(" ") : line.text));
            textWidth = std::max(textWidth, line.text.empty() ? 0 : sizes.back()[0]);
            textHeight += sizes.back()[1];
        }
        // The box fits one icon and the lines with 16 pixels round them, both centred top to bottom.
        // More icons stand in a column about the middle and don't make the box taller.
        struct Icon {
            std::uint32_t image;
            int width, height;
        };
        std::vector<Icon> icons;
        for (const std::uint8_t icon : seasonsInstalled_ ? card.tagIcons : std::vector<std::uint8_t>{}) {
            if (const auto picture = data_.image(kTagImageGroup, kTagIcons + icon)) {
                icons.push_back({kTagIcons + icon, static_cast<int>(picture->width), static_cast<int>(picture->height)});
            }
        }
        const int left = kTagPadding + (icons.empty() ? 0 : icons.front().width) + kTagTextGap;
        const int w = left + textWidth + kTagTextGap + kTagPadding;
        const int h = 2 * kTagPadding + std::max(icons.empty() ? 0 : icons.front().height, textHeight);
        screen_.resize(tag_, w, h);
        while (tagIcons_.size() < icons.size()) {
            tagIcons_.push_back(screen_.addWindows({tagWindow("IGZWinBMP", {})}, 0, 0, tag_));
        }
        const int count = static_cast<int>(icons.size());
        for (int i = 0; i < static_cast<int>(tagIcons_.size()); ++i) {
            const int window = tagIcons_[static_cast<std::size_t>(i)];
            screen_.setVisible(window, i < count);
            if (i >= count) {
                continue;
            }
            // Each icon is placed as if the whole column were of its own height.
            const Icon& icon = icons[static_cast<std::size_t>(i)];
            screen_.setImage(window, kTagImageGroup, icon.image);
            screen_.resize(window, icon.width, icon.height);
            screen_.move(window, kTagPadding, (h - count * icon.height - (count - 1) * kTagIconGap) / 2 + i * (icon.height + kTagIconGap));
        }
        // Each line has a text window in each font, made as the tag first needs them.
        while (tagLines_.size() < lines.size()) {
            std::array<int, 2> made{};
            for (int k = 0; k < 2; ++k) {
                made[k] = screen_.addWindows({tagWindow("IGZWinText", {{"font", k == 0 ? kTagFont : kTagPriceFont}})}, 0, 0, tag_);
                screen_.setTextColor(made[k], {0, 0, 0, 1});
            }
            tagLines_.push_back(made);
        }
        int top = (h - textHeight) / 2;
        for (std::size_t i = 0; i < tagLines_.size(); ++i) {
            const bool used = i < lines.size();
            const bool second = used && lines[i].font == &kTagPriceFont;
            const int text = tagLines_[i][second ? 1 : 0];
            screen_.setVisible(tagLines_[i][second ? 0 : 1], false);
            screen_.setVisible(text, used && !lines[i].text.empty());
            if (!used) {
                continue;
            }
            screen_.setText(text, lines[i].text);
            screen_.resize(text, sizes[i][0] + 2, sizes[i][1]);
            screen_.move(text, left, top);
            top += sizes[i][1];
        }
        tagLot_ = lot;
    }
    // Centred across the point, its box's bottom 28 pixels above it.
    screen_.move(tag_, x - screen_.width(tag_) / 2, y - kTagAbove - screen_.height(tag_));
    screen_.setVisible(tag_, true);
}

void NeighborhoodUi::hideCard() {
    if (shownBio_ != nullptr) {
        shownBio_->unfocus(screen_);
        shownBio_ = nullptr;
    }
    if (card_ >= 0) {
        screen_.setVisible(card_, false);
        screen_.setVisible(glow_, false);
        screen_.setVisible(glowTail_, false);
        clearApartmentSims();
    }
    if (cardLot_ != 0 && binBeforeCard_ != Bin::None) {
        showBin(binBeforeCard_);
    }
    binBeforeCard_ = Bin::None;
    cardLot_ = 0;
    if (joining_ || pickingTenant_) {
        joining_.reset();
        pickingTenant_ = false;
        screen_.setModal(-1);
    }
    if (card_ >= 0) {
        setFriendsShown(false);
    }
}

void NeighborhoodUi::clearApartmentSims() {
    const int layout = screen_.find(card_, kApartmentLayout);
    for (int n = 1; n <= kApartmentRows; ++n) {
        const std::uint32_t row = kApartmentLayout + kRowStep * static_cast<std::uint32_t>(n);
        const int rowWindow = screen_.find(layout, row);
        for (std::uint32_t k = 0; k < kRowSims; ++k) {
            screen_.setVisible(screen_.find(rowWindow, row | (kRowSimHolders + k)), false);
        }
    }
}

std::vector<std::uint32_t> NeighborhoodUi::familiesWithoutPictures() const {
    std::vector<std::uint32_t> out;
    for (const auto& item : familyStrip_.items) {
        if (item.household != 0 && item.picture.width == 0) {
            out.push_back(item.household);
        }
    }
    return out;
}

std::vector<std::uint32_t> NeighborhoodUi::householdsWithoutPictures(const Content& content) {
    std::vector<std::uint32_t> out;
    for (const auto& [lot, card] : content.cards) {
        if (card.family != 0 && card.picture.width == 0) {
            out.push_back(card.family);
        }
    }
    for (const auto& item : content.families) {
        if (item.household != 0 && item.picture.width == 0 && std::find(out.begin(), out.end(), item.household) == out.end()) {
            out.push_back(item.household);
        }
    }
    return out;
}

ts2::sim::MoveInRefusal NeighborhoodUi::moveInRefusal(const LotCard& lot, const BinItem& family) const {
    return ts2::sim::moveInRefusal(moveInLot(lot), family.count, family.funds, householdLimits_);
}

ts2::sim::ApartmentChoice NeighborhoodUi::apartmentChoice(const LotCard& building, const BinItem& family) const {
    return ts2::sim::apartmentChoice(moveInLot(building), family.count, householdLimits_);
}

void NeighborhoodUi::dropMovingFamily() {
    if (chosenStrip_ == &familyStrip_) {
        chooseTile(nullptr, 0);
    }
    if (movingPicture_ >= 0) {
        screen_.setVisible(movingPicture_, false);
    }
}

void NeighborhoodUi::showMovingFamily(bool shown, int x, int y) {
    if (movingPicture_ < 0) {
        return;
    }
    const BinItem* family = movingFamily();
    if (!shown || family == nullptr || family->full.width == 0) {
        screen_.setVisible(movingPicture_, false);
        return;
    }
    constexpr int kSide = 86;
    if (movingPictureFamily_ != family->household) {
        movingPictureFamily_ = family->household;
        screen_.resize(movingPicture_, kSide, kSide);
        screen_.setImage(movingPicture_, ts2::content::scaled(family->full, kSide, kSide));
    }
    if (!screen_.visible(movingPicture_)) {
        screen_.raise(movingPicture_);
        screen_.setVisible(movingPicture_, true);
    }
    screen_.move(movingPicture_, x, y - kSide);
}

void NeighborhoodUi::setFamilyPicture(std::uint32_t family, const ts2::tga::Pixels& picture) {
    const auto tileShape = data_.image(kTileShapeGroup, kTileShape);
    for (auto& item : familyStrip_.items) {
        if (item.household != family || picture.width == 0) {
            continue;
        }
        item.full = picture;
        if (movingPictureFamily_ == family) {
            movingPictureFamily_ = 0;
        }
        item.picture = tileShape && tileShape->width > 0
                           ? ts2::content::masked(ts2::content::scaled(picture, tileShape->width, tileShape->height), *tileShape)
                           : picture;
        layoutStrip(familyStrip_);
        return;
    }
}

void NeighborhoodUi::tilePictures(std::vector<BinItem>& items) {
    // Each picture is scaled to the tile picture window's shape and cut to it once, so the corners
    // stay inside the tile's frame. Each keeps its whole picture too, for its description popup.
    const auto tileShape = data_.image(kTileShapeGroup, kTileShape);
    for (auto& item : items) {
        item.full = item.picture;
        if (tileShape && tileShape->width > 0 && item.picture.width > 0) {
            item.picture = ts2::content::masked(ts2::content::scaled(item.picture, tileShape->width, tileShape->height), *tileShape);
        }
    }
}

void NeighborhoodUi::openStrip(Strip& strip, int holder, std::vector<BinItem> items, bool lots) {
    strip = {};
    strip.rows = {screen_.find(holder, kStripRow), screen_.find(holder, kTallStrip)};
    tilePictures(items);
    strip.items = std::move(items);
    strip.lots = lots;
    for (int r = 0; r < 2; ++r) {
        const int row = strip.rows[r];
        if (row < 0) {
            continue;
        }
        const auto part = [&](std::uint32_t id) { return screen_.find(row, r == 1 ? id + kTallStripStep : id); };
        RowShape& shape = strip.shapes[r];
        shape.width = screen_.width(row);
        shape.areaLeft = screen_.x(part(kStripArea));
        shape.areaWidth = screen_.width(part(kStripArea));
        shape.middleLeft = screen_.x(part(kStripMiddle));
        shape.rightCapWidth = screen_.width(part(kStripRightCap));
        shape.barLeft = screen_.x(part(kStripScroll));
        shape.barGap = shape.width - shape.barLeft - screen_.width(part(kStripScroll));
        shape.nextFromRight = shape.width - screen_.x(part(kStripNext));
        shape.tallerFromRight = shape.width - screen_.x(part(kStripTaller));
        shape.cornerFromRight = shape.width - screen_.x(part(kStripCorner));
    }
    // BUGFIX: the Specialty Lots script hides its two-row strip's caps and starts its tiles 50 pixels
    // further in than its one-row strip, leaving a gap by the tabs and an empty column. Every other
    // bin strip shows both caps and starts both rows' tiles at the same place, so this one does too.
    if (strip.rows[0] >= 0 && strip.rows[1] >= 0) {
        strip.shapes[1].areaLeft = strip.shapes[0].areaLeft;
        screen_.setVisible(screen_.find(strip.rows[1], kStripLeftCap + kTallStripStep), true);
        screen_.setVisible(screen_.find(strip.rows[1], kStripRightCap + kTallStripStep), true);
    }
    for (int r = 0; r < 2; ++r) {
        if (strip.rows[r] >= 0) {
            strip.bars[r].attach(screen_, screen_.find(strip.rows[r], kStripScroll + (r == 1 ? kTallStripStep : 0)), kBarImages, kBarTrack, kBarThumb, true);
        }
    }
    layoutStrip(strip);
}

void NeighborhoodUi::refillStrip(Strip& strip, std::vector<BinItem> items) {
    tilePictures(items);
    strip.items = std::move(items);
    strip.expanded = false;
    strip.page = 0;
    layoutStrip(strip);
}

void NeighborhoodUi::layoutStrip(Strip& strip) {
    if (pendingStrip_ == &strip) {
        pendingTile_ = -1;  // its tiles are made again, so the handle could name another one
    }
    for (const int tile : strip.tiles) {
        screen_.remove(tile);
    }
    strip.tiles.clear();
    // An expanded strip collapses once its items fit the one-row strip's page.
    if (strip.expanded && strip.rows[0] >= 0) {
        int left = 0;
        for (int w = strip.rows[0]; w >= 0; w = screen_.parent(w)) {
            left += screen_.x(w);
        }
        const int count = static_cast<int>(strip.items.size());
        const RowShape& one = strip.shapes[0];
        const int fit = std::max(kMinTiles, (width_ - kScreenRightGap - left - (one.width - one.areaWidth - kTileMargin)) / kTileStep);
        if (count <= fit) {
            strip.expanded = false;
        }
    }
    const int row = strip.rows[strip.expanded ? 1 : 0];
    if (row < 0) {
        return;
    }
    screen_.setVisible(strip.rows[strip.expanded ? 0 : 1], false);
    screen_.setVisible(row, true);
    const auto part = [&](std::uint32_t id) { return screen_.find(row, strip.expanded ? id + kTallStripStep : id); };
    // A page holds as many columns as the items need, at least 4, at most what fits before the
    // screen's right edge, filled in whole rows.
    int rowLeft = 0;
    for (int w = row; w >= 0; w = screen_.parent(w)) {
        rowLeft += screen_.x(w);
    }
    const int rows = strip.expanded ? kExpandedRows : 1;
    const RowShape& shape = strip.shapes[strip.expanded ? 1 : 0];
    const int frame = shape.width - shape.areaWidth - kTileMargin;
    const int fit = std::max(kMinTiles, (width_ - kScreenRightGap - rowLeft - frame) / kTileStep);
    const int count = static_cast<int>(strip.items.size());
    const int columns = (std::min(fit * rows, std::max(count, kMinTiles * rows)) + rows - 1) / rows;
    const int slots = columns * rows;
    strip.columns = columns;
    // A page past the end moves back until it holds an item.
    int first = strip.page * slots;
    while (first != 0 && first >= count) {
        --strip.page;
        first -= slots;
    }
    const int rowWidth = frame + columns * kTileStep;
    const bool moreThanARow = count > columns * (strip.expanded ? kExpandedRows : 1);
    screen_.resize(row, rowWidth, screen_.height(row));
    // Every window holding the strip, up to the bin, ends where the strip ends, so clicks reach it.
    const int rowRight = rowLeft + rowWidth;
    for (int w = screen_.parent(row); w >= 0; w = screen_.parent(w)) {
        int left = 0;
        for (int up = w; up >= 0; up = screen_.parent(up)) {
            left += screen_.x(up);
        }
        screen_.resize(w, rowRight - left, screen_.height(w));
    }
    // The right cap ends at the row's right edge and the middle stretches up to it, whatever the
    // script's places for them.
    screen_.resize(part(kStripMiddle), rowWidth - shape.middleLeft - shape.rightCapWidth, screen_.height(part(kStripMiddle)));
    screen_.move(part(kStripRightCap), rowWidth - shape.rightCapWidth, 0);
    // Previous and Next are hidden when there is no page that way.
    screen_.setVisible(part(kStripBack), strip.page != 0);
    const int next = part(kStripNext);
    screen_.move(next, rowWidth - shape.nextFromRight, screen_.y(next));
    screen_.setVisible(next, first + slots < count);
    // Expand shows only when the items fill more than the row. Collapse always shows.
    const int taller = part(kStripTaller);
    screen_.move(taller, rowWidth - shape.tallerFromRight, screen_.y(taller));
    screen_.setVisible(taller, strip.expanded || moreThanARow);
    const int corner = part(kStripCorner);
    screen_.move(corner, rowWidth - shape.cornerFromRight, screen_.y(corner));
    for (const int c : screen_.children(corner)) {
        screen_.setEnabled(c, false);  // nothing chosen in the strip
    }
    // The scroll bar runs between the strip's ends, a page a step, and shows only with more than one page.
    const int bar = part(kStripScroll);
    screen_.resize(bar, rowWidth - shape.barLeft - shape.barGap, screen_.height(bar));
    strip.bars[strip.expanded ? 1 : 0].set(screen_, (count + slots - 1) / slots, 1, strip.page);
    const int area = part(kStripArea);
    const int top = screen_.y(area);
    screen_.setVisible(area, false);
    // A tile per item on the page, row by row, its picture and pack logo inside it.
    for (int i = 0; i < slots && first + i < count; ++i) {
        const std::size_t item = static_cast<std::size_t>(first + i);
        const int tile = screen_.load(kScripts, kTile, shape.areaLeft + i % columns * kTileStep, top + i / columns * kTileRowStep, row);
        if (tile < 0) {
            break;
        }
        const BinItem& shown = strip.items[item];
        if (shown.picture.width > 0) {
            screen_.setImage(screen_.find(tile, kTilePicture), shown.picture);
        }
        if (strip.lots) {
            // A lot's tile shows its name as its tip, under its household's name when it has one.
            screen_.setTip(screen_.find(tile, kTileButton), shown.family ? shown.familyName + "\n" + shown.name : shown.name);
            const std::uint16_t pack = shown.product;
            const int logo = screen_.find(tile, kTilePackLogo);
            // Hidden too when the pack has no logo image.
            screen_.setVisible(logo, pack >= kFirstLoggedPack && pack != kNoPack && screen_.setImage(logo, kPackLogoGroup, kPackLogoBase + pack - 1));
        }
        strip.tiles.push_back(tile);
    }
    markChosenTiles(strip);
    // A popup open for this strip moves with it, as when it is expanded.
    if (popupShown_ && popupStrip_ == &strip) {
        placePopup(strip);
    }
}

void NeighborhoodUi::followBar(Strip& strip) {
    const int value = strip.bars[strip.expanded ? 1 : 0].value();
    if (value != strip.page) {
        strip.page = value;
        layoutStrip(strip);
    }
}

bool NeighborhoodUi::mouseButton(int x, int y, bool down) {
    const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
    decorations_.mouseButton(x, y, down);
    for (Strip* strip : {&lotStrip_, &familyStrip_, &specialtyStrip_}) {
        auto& bar = strip->bars[strip->expanded ? 1 : 0];
        if (down ? bar.mouseDown(screen_, x, y, ms) : bar.holdsMouse()) {
            if (!down) {
                bar.mouseUp(screen_, x, y);
            }
            followBar(*strip);
            return true;
        }
    }
    return false;
}

bool NeighborhoodUi::mouseMove(int x, int y) {
    mouseX_ = x;
    mouseY_ = y;
    decorations_.mouseAt(x, y);
    bool held = false;
    for (Strip* strip : {&lotStrip_, &familyStrip_, &specialtyStrip_}) {
        auto& bar = strip->bars[strip->expanded ? 1 : 0];
        held = held || bar.holdsMouse();
        bar.mouseMove(screen_, x, y);
        followBar(*strip);
    }
    return held;
}

void NeighborhoodUi::tick() {
    const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
    for (Strip* strip : {&lotStrip_, &familyStrip_, &specialtyStrip_}) {
        if (strip->bars[strip->expanded ? 1 : 0].tick(screen_, ms)) {
            followBar(*strip);
        }
    }
    tickPopup(ms);
    decorations_.tick();
    readCardSims();
}

namespace {

// The screen rectangle (left, top, right, bottom) of a window.
std::array<int, 4> screenRect(const ts2::ui::Screen& screen, int window) {
    int x = 0, y = 0;
    for (int w = window; w >= 0; w = screen.parent(w)) {
        x += screen.x(w);
        y += screen.y(w);
    }
    return {x, y, x + screen.width(window), y + screen.height(window)};
}

bool shownOnScreen(const ts2::ui::Screen& screen, int window) {
    for (int w = window; w >= 0; w = screen.parent(w)) {
        if (!screen.visible(w)) {
            return false;
        }
    }
    return window >= 0;
}

bool inside(const std::array<int, 4>& r, int x, int y) { return x >= r[0] && y >= r[1] && x < r[2] && y < r[3]; }

} // namespace

// A lot or family tile's click: the popup shows for it once the mouse has stayed on the tile for the delay,
// or at once, refilled, when it is already showing.
bool NeighborhoodUi::popupClicked(int window) {
    if (popup_ < 0 || window < 0 || screen_.id(window) != kTileButton) {
        return false;
    }
    const int tile = screen_.parent(window);
    for (const Strip* strip : {&lotStrip_, &specialtyStrip_, &familyStrip_}) {
        const auto at = std::find(strip->tiles.begin(), strip->tiles.end(), tile);
        if (at == strip->tiles.end()) {
            continue;
        }
        const int slots = strip->columns * (strip->expanded ? kExpandedRows : 1);
        const std::size_t item = static_cast<std::size_t>(strip->page * slots + (at - strip->tiles.begin()));
        if (item >= strip->items.size()) {
            return true;
        }
        // A house's or specialty lot's tile starts placing it. A specialty lot is placed from its
        // template, which stays in the bin. A household's tile chooses it to move into the lot clicked next.
        if ((strip == &lotStrip_ || strip == &specialtyStrip_) && !strip->items[item].file.empty()) {
            setTool(Tool::PlaceLot);
            placeChoice_ = PlaceChoice{strip->items[item].file, -1, strip == &specialtyStrip_};
            chooseTile(strip, item);
        } else if (strip == &familyStrip_ && strip->items[item].household != 0) {
            setTool(Tool::None);
            chooseTile(strip, item);
        }
        if (popupShown_) {
            popupStrip_ = strip;
            usePopup(strip == &familyStrip_);
            fillPopup(strip->items[item]);
            placePopup(*strip);
            return true;
        }
        if (pendingTile_ != tile) {
            pendingSince_ = ts2::platform::ticksNs() / 1'000'000;
        }
        pendingTile_ = tile;
        pendingStrip_ = strip;
        pendingItem_ = item;
        return true;
    }
    return false;
}

// Fills the popup's layout for the lot: one with its household, a community lot, a secret society
// lot, or one for sale.
void NeighborhoodUi::fillPopup(const BinItem& item) {
    if (item.household != 0) {
        fillFamilyPopup(item);
        return;
    }
    constexpr std::uint8_t kCommunity = 1, kSecretSociety = 4, kDorm = 2;
    const std::uint32_t layoutId = item.family ? kOccupiedLayout : item.type == kCommunity ? kCommunityPopupLayout
                                 : item.type == kSecretSociety ? kSecretLayout : kUnoccupiedLayout;
    for (const std::uint32_t id : {kOccupiedLayout, kUnoccupiedLayout, kCommunityPopupLayout, kSecretLayout}) {
        screen_.setVisible(screen_.find(popup_, id), id == layoutId);
    }
    // A household's bio and a community lot's description are text boxes that can be scrolled and
    // typed in. What is typed isn't kept, as in the game.
    if (popupBox_ != nullptr) {
        popupBox_->unfocus(screen_);
        popupBox_ = nullptr;
    }
    const int layout = screen_.find(popup_, layoutId);
    // The size leaves out the road: a step off the width for a road along its left or right (sides 1
    // and 4), off the depth for one along its front (side 2).
    const std::uint32_t width = item.width - ((item.roadSides & 5) != 0 && item.width > 0 ? 1 : 0);
    const std::uint32_t depth = item.depth - ((item.roadSides & 2) != 0 && item.depth > 0 ? 1 : 0);
    std::string size = data_.text(kNeighborhoodText, kLotSizeText);
    for (const std::uint32_t n : {width, depth}) {
        if (const auto at = size.find("%d"); at != std::string::npos) {
            size.replace(at, 2, std::to_string(n));
        }
    }
    const auto set = [&](std::uint32_t id, const std::string& text) { screen_.setText(screen_.find(layout, id), text); };
    // A picture shown in a window is cut to the window's own image.
    const auto picture = [&](std::uint32_t id) {
        const int window = screen_.find(layout, id);
        if (window < 0 || item.full.width == 0) {
            return;
        }
        const auto shape = data_.image(kTileShapeGroup, kLotPopupShape);
        screen_.setImage(window, shape && shape->width > 0 ? ts2::content::masked(ts2::content::scaled(item.full, shape->width, shape->height), *shape)
                                                           : item.full);
    };
    const std::int64_t value = item.value ? *item.value : 0;
    if (layoutId == kOccupiedLayout) {
        // A lot with its household is priced at its value and the household's funds.
        set(kOccupiedFamily, item.familyName);
        set(kOccupiedLot, item.name);
        set(kOccupiedPrice, ts2::content::moneyText(value + item.funds));
        set(kOccupiedSize, size);
        if (const int window = screen_.find(layout, kOccupiedPicture); window >= 0) {
            screen_.setImage(window, item.householdPicture.width > 0
                                         ? ts2::content::scaled(item.householdPicture, screen_.width(window), screen_.height(window))
                                         : ts2::tga::Pixels{});
        }
        popupBox_ = &popupBio_;
        popupBox_->setText(screen_, item.familyBio);
    } else if (layoutId == kCommunityPopupLayout) {
        // A community lot shows no price.
        screen_.setVisible(screen_.find(layout, kCommunityPrice), false);
        set(kCommunityLot, item.name);
        set(kCommunitySize, size);
        popupBox_ = &popupDescription_;
        popupBox_->setText(screen_, item.description);
        picture(kCommunityPicture);
    } else if (layoutId == kSecretLayout) {
        set(kSecretLot, item.name);
        set(kSecretSize, size);
        picture(kSecretPicture);
    } else {
        set(kUnoccupiedLot, item.name);
        set(kUnoccupiedPrice, item.type == kDorm ? std::string{} : ts2::content::moneyText(value));
        set(kUnoccupiedSize, size);
        picture(kUnoccupiedPicture);
    }
}

// The two popups share one fade: the one not used hides at once.
void NeighborhoodUi::usePopup(bool family) {
    const auto& [window, pointer] = family ? familyPopup_ : lotPopup_;
    if (window < 0 || window == popup_) {
        return;
    }
    if (popupBox_ != nullptr) {
        popupBox_->unfocus(screen_);
        popupBox_ = nullptr;
    }
    if (popup_ >= 0) {
        screen_.setVisible(popup_, false);
    }
    popup_ = window;
    popupPointer_ = pointer;
    if (popupShown_) {
        screen_.setVisible(popup_, true);
        screen_.setOpacity(popup_, popupOpacity_);
    }
}

// The family bin's popup: the family's name, funds, family friends and picture, fitted to the
// picture's window, and its bio, a text box that can be scrolled and typed in.
void NeighborhoodUi::fillFamilyPopup(const BinItem& item) {
    if (popupBox_ != nullptr) {
        popupBox_->unfocus(screen_);
    }
    screen_.setText(screen_.find(popup_, kFamilyPopupName), item.familyName);
    screen_.setText(screen_.find(popup_, kFamilyPopupFunds), ts2::content::moneyText(item.funds));
    screen_.setText(screen_.find(popup_, kFamilyPopupFriends), std::to_string(item.friends));
    if (const int picture = screen_.find(popup_, kFamilyPopupPicture); picture >= 0 && item.full.width > 0) {
        screen_.setImage(picture, ts2::content::scaled(item.full, screen_.width(picture), screen_.height(picture)));
    }
    popupBox_ = &familyPopupBio_;
    popupHousehold_ = item.household;
    const auto typed = typed_.bios.find(item.household);
    popupBox_->setText(screen_, typed != typed_.bios.end() ? typed->second : item.familyBio);
    popupTextSeen_ = popupBox_->text();
}

// Places the popup on its strip's tile area with its pointer under it, kept on the screen.
void NeighborhoodUi::placePopup(const Strip& strip) {
    const int row = strip.rows[strip.expanded ? 1 : 0];
    if (row < 0 || popupPointer_ < 0) {
        return;
    }
    const auto rowRect = screenRect(screen_, row);
    const RowShape& shape = strip.shapes[strip.expanded ? 1 : 0];
    const int marker = screen_.find(row, strip.expanded ? kStripMarker + kTallStripStep : kStripMarker);
    const int anchorLeft = rowRect[0] + shape.areaLeft;
    const int anchorWidth = strip.columns * kTileStep - kTileMargin;
    const int anchorTop = screenRect(screen_, marker)[3];
    const int width = screen_.width(popup_), height = screen_.height(popup_);
    const int inner = width - 2 * kPopupSideMargin;
    int left = anchorLeft, pointerWidth = 0, pointerLeft = 0;
    if (inner - 2 * kPointerMargin < anchorWidth) {
        left = anchorLeft + (2 * kPointerMargin - inner + anchorWidth) / 2;
        pointerWidth = inner;
        pointerLeft = kPopupSideMargin;
    } else {
        pointerWidth = anchorWidth + 2 * kPointerMargin;
        pointerLeft = width - kPopupSideMargin - pointerWidth;
    }
    screen_.resize(popupPointer_, pointerWidth, screen_.height(popupPointer_));
    int x = left - kPointerMargin - pointerLeft, y = anchorTop - height;
    // Kept inside the screen, the pointer staying on its anchor.
    int dx = 0, dy = 0;
    if (x < 0) {
        dx = -x;
    } else if (x + width > width_) {
        dx = width_ - (x + width);
    }
    if (y < 0) {
        dy = -y;
    } else if (y + height > height_) {
        dy = height_ - (y + height);
    }
    screen_.move(popup_, x + dx, y + dy);
    screen_.move(popupPointer_, pointerLeft - dx, screen_.y(popupPointer_) - dy);
}

void NeighborhoodUi::showPopup(bool show) {
    if (popup_ < 0 || popupShown_ == show) {
        return;
    }
    popupShown_ = show;
    screen_.queueSound(show ? PopupFade::kOpenSound : PopupFade::kCloseSound);
    if (!show && popupBox_ != nullptr) {
        popupBox_->unfocus(screen_);
    }
    if (show) {
        screen_.setVisible(popup_, true);
        screen_.setOpacity(popup_, popupOpacity_);
    }
}

// Each frame: a waiting click shows the popup once its delay has passed with the mouse still on the
// tile, and drops it when the mouse leaves first. A shown popup hides when its strip is hidden or
// the mouse leaves both the row shown and the popup. The fade moves on.
void NeighborhoodUi::tickPopup(std::uint64_t ms) {
    if (popup_ < 0) {
        return;
    }
    if (!popupShown_ && pendingTile_ >= 0) {
        if (!shownOnScreen(screen_, pendingTile_) || !inside(screenRect(screen_, pendingTile_), mouseX_, mouseY_)) {
            pendingTile_ = -1;
        } else if (ms - pendingSince_ >= kPopupDelayMs && pendingItem_ < pendingStrip_->items.size()) {
            popupStrip_ = pendingStrip_;
            pendingTile_ = -1;
            usePopup(popupStrip_ == &familyStrip_);
            fillPopup(popupStrip_->items[pendingItem_]);
            placePopup(*popupStrip_);
            showPopup(true);
        }
    }
    if (popupShown_ && popupStrip_ != nullptr) {
        // The popup hides when the mouse leaves both the row shown and the popup.
        const int row = popupStrip_->rows[popupStrip_->expanded ? 1 : 0];
        if (!shownOnScreen(screen_, row) ||
            (!inside(screenRect(screen_, row), mouseX_, mouseY_) && !inside(screenRect(screen_, popup_), mouseX_, mouseY_))) {
            showPopup(false);
        }
    }
    const float step = ms > fadeTick_ ? static_cast<float>(ms - fadeTick_) / kPopupFadeMs : 0.0f;
    fadeTick_ = ms;
    const float target = popupShown_ ? 1.0f : 0.0f;
    if (popupOpacity_ != target) {
        popupOpacity_ = popupShown_ ? std::min(1.0f, popupOpacity_ + step) : std::max(0.0f, popupOpacity_ - step);
        screen_.setOpacity(popup_, popupOpacity_);
        if (popupOpacity_ == 0) {
            screen_.setVisible(popup_, false);
        }
    }
}

void NeighborhoodUi::showLotView(LotView view) {
    if (lots_ < 0) {
        return;
    }
    lotView_ = view;
    const bool lots = view == LotView::Lots, regular = view == LotView::EmptyLots, beach = view == LotView::BeachLots,
               specialty = view == LotView::Specialty, empty = regular || beach;
    const auto check = [&](std::uint32_t id, bool on) {
        for (const int c : childrenWithId(screen_, lots_, id)) {
            screen_.setChecked(c, on);
        }
    };
    check(kEmptyLotsButton, empty);
    check(kLotsButton, lots);
    // The empty lot views put the mouse back to no tool, as the game's do.
    if (empty) {
        setTool(Tool::None);
    }
    check(kSpecialtyButton, specialty);
    // Each view's background, the first of its versions.
    const auto show = [&](std::uint32_t id, bool on) {
        const auto windows = childrenWithId(screen_, lots_, id);
        for (std::size_t i = 0; i < windows.size(); ++i) {
            screen_.setVisible(windows[i], on && i == 0);
        }
    };
    show(kEmptyLotsBackground, empty);
    show(kLotsBackground, lots);
    show(kSpecialtyBackground, specialty);
    show(kEmptyLotsView, empty);
    show(kLotsView, lots);
    show(kSpecialtyView, specialty);
    if (const int emptyView = screen_.find(lots_, kEmptyLotsView); emptyView >= 0) {
        screen_.setChecked(screen_.find(emptyView, kRegularLotsButton), regular);
        screen_.setChecked(screen_.find(emptyView, kBeachLotsButton), beach);
        screen_.setVisible(screen_.find(emptyView, kRegularSizes), regular);
        screen_.setVisible(screen_.find(emptyView, kBeachSizes), beach);
    }
    if (lots) {
        filterLots(lotFilter_);
    } else if (specialty) {
        layoutStrip(specialtyStrip_);
    }
}

NeighborhoodUi::LotsOffered NeighborhoodUi::lotsOffered() const {
    // Occupied is offered when a catalog lot's household is of the open neighborhood's kind (2 in a
    // university, 1 anywhere else), never in a vacation destination, and Unoccupied when a lot has no
    // household. The Lots & Houses tab counts the occupied ones in a vacation destination too.
    const std::uint32_t kind = hoodType_ == kUniversity ? 2 : 1;
    const bool vacation = hoodType_ >= kFirstVacation && hoodType_ <= kLastVacation;
    const bool occupied = std::ranges::any_of(catalog_, [&](const BinItem& lot) { return lot.family && lot.familyKind == kind; });
    const bool unoccupied = std::ranges::any_of(catalog_, [](const BinItem& lot) { return !lot.family; });
    return {occupied && !vacation, unoccupied, occupied || unoccupied};
}

void NeighborhoodUi::offerLotViews() {
    const bool any = lotsOffered().any;
    for (const auto& [id, on] : {std::pair{kLotsButton, any}, std::pair{kSpecialtyButton, !specialtyStrip_.items.empty()}}) {
        for (const int c : childrenWithId(screen_, lots_, id)) {
            screen_.setEnabled(c, on);
        }
    }
    if (!any && lotView_ != LotView::EmptyLots) {
        showLotView(LotView::EmptyLots);
    }
}

void NeighborhoodUi::filterLots(LotFilter filter) {
    // A filter whose button is off falls back to All.
    const auto [occupied, unoccupied, any] = lotsOffered();
    if ((filter == LotFilter::Occupied && !occupied) || (filter == LotFilter::Unoccupied && !unoccupied)) {
        filter = LotFilter::All;
    }
    lotFilter_ = filter;
    if (const int view = screen_.find(lots_, kLotsView); view >= 0) {
        screen_.setEnabled(screen_.find(view, kOccupiedLots), occupied);
        screen_.setEnabled(screen_.find(view, kUnoccupiedLots), unoccupied);
        screen_.setEnabled(screen_.find(view, kAllLots), any);
        screen_.setChecked(screen_.find(view, kOccupiedLots), filter == LotFilter::Occupied);
        screen_.setChecked(screen_.find(view, kUnoccupiedLots), filter == LotFilter::Unoccupied);
        screen_.setChecked(screen_.find(view, kAllLots), filter == LotFilter::All);
    }
    // The page is kept, moved back if the list is now shorter.
    using ts2::content::LotBinView;
    const LotBinView view = filter == LotFilter::Occupied ? LotBinView::Occupied : filter == LotFilter::Unoccupied ? LotBinView::Unoccupied : LotBinView::All;
    lotStrip_.items.clear();
    for (const BinItem& lot : catalog_) {
        if (ts2::content::inLotBin(view, hoodType_, lot.type, lot.family ? std::optional(lot.familyKind) : std::nullopt)) {
            lotStrip_.items.push_back(lot);
        }
    }
    layoutStrip(lotStrip_);
}

void NeighborhoodUi::setTool(Tool tool) {
    tool_ = tool;
    if (lots_ < 0) {
        return;
    }
    for (const auto [id, on] : {std::pair{kMoveLotTool, tool == Tool::MoveLot}, std::pair{kBulldozeTool, tool == Tool::Bulldoze}, std::pair{kMoveHouseTool, tool == Tool::MoveHouse}}) {
        for (const int c : childrenWithId(screen_, lots_, id)) {
            screen_.setChecked(c, on);
        }
    }
    for (const std::uint32_t id : {kMoveFamily, kMoveStudents}) {
        for (const int c : childrenWithId(screen_, families_, id)) {
            screen_.setChecked(c, tool == Tool::MoveFamily);
        }
    }
    if (tool != Tool::PlaceLot) {
        checkLotSize(0);
        chooseTile(nullptr, 0);
    }
}

bool NeighborhoodUi::anyApartmentEmpty() const {
    return std::ranges::any_of(cards_, [](const auto& card) { return card.second.emptyApartment; });
}

void NeighborhoodUi::takeHouseholds(Content content) {
    if (families_ < 0) {
        return;
    }
    // The chosen household may have moved in, and the items it pointed at are replaced.
    if (chosenStrip_ == &familyStrip_) {
        chooseTile(nullptr, 0);
    }
    if (pendingStrip_ == &familyStrip_) {
        pendingTile_ = -1;
    }
    occupied_ = std::move(content.occupied);
    cards_ = std::move(content.cards);
    keepTypedTexts();
    householdLimits_ = content.householdLimits;
    characters_ = std::move(content.characters);
    simsReadingLot_ = 0;
    newCardSims_ = true;
    tagLot_ = 0;  // a tag already shown is drawn again from its new card
    refillStrip(familyStrip_, std::move(content.families));
    // A house placed with its household leaves the lot catalog, so its tiles are read again when
    // the catalog's files changed.
    const bool catalogChanged = !std::ranges::equal(catalog_, content.catalogLots, {}, &BinItem::file, &BinItem::file);
    if (lots_ >= 0 && catalogChanged) {
        if (chosenStrip_ == &lotStrip_) {
            chooseTile(nullptr, 0);
        }
        tilePictures(content.catalogLots);
        catalog_ = std::move(content.catalogLots);
        filterLots(lotFilter_);
    }
    // A college's secret society lots leave the specialty lots once one is placed.
    if (lots_ >= 0 && !std::ranges::equal(specialtyStrip_.items, content.specialtyLots, {}, &BinItem::file, &BinItem::file)) {
        if (chosenStrip_ == &specialtyStrip_) {
            chooseTile(nullptr, 0);
        }
        tilePictures(content.specialtyLots);
        specialtyStrip_.items = std::move(content.specialtyLots);
        layoutStrip(specialtyStrip_);
    }
    if (lots_ >= 0) {
        offerLotViews();
    }
}

void NeighborhoodUi::chooseTile(const Strip* strip, std::size_t item) {
    chosenStrip_ = strip;
    chosenItem_ = item;
    for (const Strip* s : {&lotStrip_, &specialtyStrip_, &familyStrip_}) {
        markChosenTiles(*s);
    }
}

void NeighborhoodUi::markChosenTiles(const Strip& strip) {
    const int slots = strip.columns * (strip.expanded ? kExpandedRows : 1);
    for (std::size_t i = 0; i < strip.tiles.size(); ++i) {
        const std::size_t item = static_cast<std::size_t>(strip.page * slots) + i;
        screen_.setChecked(screen_.find(strip.tiles[i], kTileButton), chosenStrip_ == &strip && item == chosenItem_);
    }
}

void NeighborhoodUi::checkLotSize(std::uint32_t chosen) {
    const int emptyView = screen_.find(lots_, kEmptyLotsView);
    if (emptyView < 0) {
        return;
    }
    for (std::uint32_t id = kFirstLotSize; id < kLotSizesEnd; ++id) {
        for (const int sizes : {screen_.find(emptyView, kRegularSizes), screen_.find(emptyView, kBeachSizes)}) {
            screen_.setChecked(screen_.find(sizes, id), id == chosen);
        }
    }
}

bool NeighborhoodUi::lotBinClicked(int window) {
    bool inBin = false;
    for (int w = window; w >= 0 && !inBin; w = screen_.parent(w)) {
        inBin = w == lots_;
    }
    if (!inBin) {
        return false;
    }
    switch (screen_.id(window)) {
    // A pressed tool's button stays pressed when clicked again, as in the game.
    case kMoveLotTool: setTool(Tool::MoveLot); return true;
    case kBulldozeTool: setTool(Tool::Bulldoze); return true;
    case kMoveHouseTool: setTool(Tool::MoveHouse); return true;
    case kLotsButton: showLotView(LotView::Lots); return true;
    case kEmptyLotsButton:
    case kRegularLotsButton: showLotView(LotView::EmptyLots); return true;
    case kBeachLotsButton: showLotView(LotView::BeachLots); return true;
    case kSpecialtyButton: showLotView(LotView::Specialty); return true;
    case kOccupiedLots: filterLots(LotFilter::Occupied); return true;
    case kUnoccupiedLots: filterLots(LotFilter::Unoccupied); return true;
    case kAllLots: filterLots(LotFilter::All); return true;
    default: break;
    }
    // An empty lot size is chosen like a radio button and starts placing a lot of that size.
    const std::uint32_t id = screen_.id(window);
    if (id >= kFirstLotSize && id < kLotSizesEnd) {
        checkLotSize(id);
        setTool(Tool::PlaceLot);
        placeChoice_ = PlaceChoice{{}, static_cast<int>(id - kFirstLotSize)};
        return true;
    }
    return false;
}

bool NeighborhoodUi::stripClicked(Strip& strip, int window) {
    const int row = strip.rows[strip.expanded ? 1 : 0];
    if (row < 0 || window < 0 || screen_.parent(window) != row) {
        return false;
    }
    const std::uint32_t id = screen_.id(window) - (strip.expanded ? kTallStripStep : 0);
    if (id == kStripBack && strip.page > 0) {
        --strip.page;
    } else if (id == kStripNext) {
        ++strip.page;
    } else if (id == kStripTaller) {
        // Expand and Collapse keep the page number, moved back if the new page size runs past the end.
        strip.expanded = !strip.expanded;
    } else {
        return false;
    }
    layoutStrip(strip);
    return true;
}

void NeighborhoodUi::setStoryOpen(bool open) {
    if (puck_ >= 0) {
        screen_.setChecked(screen_.find(puck_, kPuckStory), open);
    }
    if (open) {
        binBeforeStory_ = bin_;
        optionsBeforeStory_ = options_ >= 0 && screen_.visible(options_);
        showBin(Bin::None);
        showOptions(false);
        return;
    }
    if (binBeforeStory_ != Bin::None) {
        showBin(std::exchange(binBeforeStory_, Bin::None));
    }
    if (std::exchange(optionsBeforeStory_, false)) {
        showOptions(true);
    }
}

void NeighborhoodUi::removeCustomDecorations(const std::filesystem::path& package) {
    decorations_.removeCustom(package);
    decorationChoice_ = decorations_.takeChoice();
}

} // namespace app
