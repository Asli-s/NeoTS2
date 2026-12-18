#include "buy_jewelry_dialog.hpp"

#include <algorithm>
#include <array>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScript = 0xACDC3000, kJewelryItem = 0x8C159254;
// The rack's list. The script has another one, for left and right pieces apart, which the game never shows.
constexpr std::uint32_t kJewelryList = 0x10006601;

// The buttons for where jewelry is worn, with the bins each one shows.
struct Area {
    std::uint32_t button, firstBin, lastBin;
};
constexpr std::array<Area, 5> kAreas{{
    {0x6600, 0x32, 0x33},  // earrings
    {0x6601, 0x34, 0x34},  // necklaces
    {0x6602, 0x35, 0x36},  // bracelets and watches
    {0x6603, 0x3A, 0x40},  // rings
    {0x6604, 0x37, 0x39},  // nose, lip and eyebrow rings
}};

constexpr std::uint32_t kToddler = 1, kChild = 2;
struct Outfit {
    std::uint32_t button, category;
    std::uint32_t missingAges;  // the ages whose window doesn't have the button
};
constexpr std::array<Outfit, 7> kOutfits{{
    {0x921BFDA1, 0x0001, 0},                  // everyday
    {0x921BFDA2, 0x0020, kToddler},           // formal
    {0x921BFDA3, 0x0040, 0},                  // underwear
    {0x921BFDA4, 0x0010, 0},                  // pajamas
    {0x921BFDA5, 0x0008, kToddler},           // swimwear
    {0x921BFDA6, 0x0200, kToddler | kChild},  // gym
    {0x921BFDA7, 0x1000, 0},                  // outerwear
}};

} // namespace

bool BuyJewelryDialog::open(ts2::ui::Screen& screen, int width, int height, Source source) {
    if (!openWindow(screen, width, height, kScript, std::move(source.goods))) {
        return false;
    }
    source_ = std::move(source);
    area_ = kAreas[0].button;
    outfit_ = kOutfits[0].button;
    screen.setVisible(screen.find(root_, kJewelryList), true);
    fillRack();
    showAll(screen);
    return true;
}

ShopDialog::Layout BuyJewelryDialog::rackLayout() const {
    return {"kJewelryNumCommonRows", "kJewelryNumCommonColumns", kJewelryItem, kTallShape};
}

ShopDialog::Layout BuyJewelryDialog::cartLayout() const {
    return {"kShoppingCartNumRows", "kShoppingCartNumColumns", kJewelryItem, kTallShape};
}

std::uint32_t BuyJewelryDialog::rackList() const {
    return kJewelryList;
}

void BuyJewelryDialog::fillRack() {
    offered_.clear();
    const auto area = std::ranges::find(kAreas, area_, &Area::button);
    for (const auto& j : source_.jewelry) {
        if (area != kAreas.end() && j.bin >= area->firstBin && j.bin <= area->lastBin && (j.age & age_) != 0 && (j.gender & gender_) != 0) {
            offered_.push_back(j.piece);
        }
    }
}

bool BuyJewelryDialog::sells(std::uint32_t age) {
    return std::ranges::any_of(source_.jewelry, [&](const Jewelry& j) { return (j.age & age) != 0; });
}

// The figure keeps a piece on until another is picked for the same place.
void BuyJewelryDialog::picked() {
    const auto piece = std::ranges::find_if(source_.jewelry, [&](const Jewelry& j) { return rackPick_ == j.piece; });
    if (piece != source_.jewelry.end()) {
        worn_[piece->bin] = piece->family;
    }
}

// The figure is back in its everyday outfit for another age or gender, with its jewelry on.
void BuyJewelryDialog::shopFor(ts2::ui::Screen& screen, std::uint32_t age, std::uint32_t gender) {
    age_ = age;
    gender_ = gender;
    outfit_ = kOutfits[0].button;
    fillRack();
    startList(screen);
    showAll(screen);
}

void BuyJewelryDialog::showRackButtons(ts2::ui::Screen& screen) {
    for (const auto& area : kAreas) {
        if (const int window = screen.find(root_, area.button); window >= 0) {
            screen.setChecked(window, area.button == area_);
        }
    }
    for (const auto& outfit : kOutfits) {
        if (const int window = screen.find(root_, outfit.button); window >= 0) {
            screen.setVisible(window, (outfit.missingAges & age_) == 0);
            screen.setChecked(window, outfit.button == outfit_);
        }
    }
}

bool BuyJewelryDialog::rackButton(ts2::ui::Screen& screen, std::uint32_t id) {
    if (std::ranges::find(kAreas, id, &Area::button) != kAreas.end()) {
        area_ = id;
        fillRack();
        openList(screen);
        return true;
    }
    if (std::ranges::find(kOutfits, id, &Outfit::button) != kOutfits.end()) {
        // BUGFIX: the game puts a child back in its everyday outfit when swimwear is picked. It tests
        // for that button where it means the gym one, which a child doesn't have.
        outfit_ = id;
        showRackButtons(screen);
        showSimView(screen);
        return true;
    }
    return false;
}

std::optional<ts2::tga::Pixels> BuyJewelryDialog::figure(unsigned width, unsigned height, float turn) {
    std::vector<std::string> families;
    for (const auto& [bin, family] : worn_) {
        families.push_back(family);
    }
    const auto outfit = std::ranges::find(kOutfits, outfit_, &Outfit::button);
    const std::uint32_t category = outfit != kOutfits.end() ? outfit->category : kOutfits[0].category;
    return source_.simView ? source_.simView(age_, gender_, families, category, width, height, turn) : std::nullopt;
}

} // namespace app
