#include "change_appearance_dialog.hpp"

#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"
#include "scene/outfit_catalog.hpp"

#include <algorithm>
#include <cstdint>
#include <tuple>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x8C159280;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001;
// Each colour swatch's colour picture (window 1 beside its button) and the mask picture beside it,
// whose shape cuts the colour to fit the swatch's frame.
constexpr std::uint32_t kImages = 0x499DB772, kSwatchMask = 0xCA200870, kSwatchColour = 0x1;
constexpr std::uint32_t kSimView = 0xACB91188;
// The overlay rows: the makeup page's (blush, eyeliner, eye shadow, lipstick) with the overlay
// subtypes and bins their constants tables name, then the glasses and costume page's and the facial
// hair page's, whose kinds the open tab sets.
const OverlayRows::Kinds kOverlayRows[] = {{0x6CA52068, {6}, {}}, {0xAD474C78, {7}, {6}}, {0x6CA52069, {7}, {7}},
                                           {0x6CA52067, {2}, {}}, {0x6CA52066, {4}, {}},  {0x8D4F1FEB, {1}, {}}};
// Each tab's overlay kinds: costume makeup and glasses on their page's row, eyebrows, stubble and
// beards on the facial hair row.
constexpr std::uint32_t kCostumeKind = 4, kGlassesKind = 5, kFacialHairKind = 0, kEyebrowsKind = 1, kStubbleBin = 1, kBeardsBin = 2;
// The facial hair page's colour swatches (Black, Brown, Blond, Red, then Grey, shown only to elders).
constexpr std::uint32_t kFacialColours = 0x2D4F258C;
constexpr std::pair<std::uint32_t, const char*> kFacialSwatches[] = {{0x8800, "00000001-0000-0000-0000-000000000000"},
                                                                    {0x8801, "00000002-0000-0000-0000-000000000000"},
                                                                    {0x8802, "00000003-0000-0000-0000-000000000000"},
                                                                    {0x8803, "00000004-0000-0000-0000-000000000000"},
                                                                    {0x8804, "00000005-0000-0000-0000-000000000000"}};
constexpr std::uint32_t kGreySwatch = 0x8804;
constexpr std::pair<std::uint32_t, std::uint32_t> kFacialSwatchColours[] = {
    {0x8800, 0xCA2A0015}, {0x8801, 0xCA2A0010}, {0x8802, 0xCA2A0000}, {0x8803, 0xCA2A0005}, {0x8804, 0xCA2A0017}};
// Each tab's button and the page it opens, in Tab order.
constexpr std::pair<std::uint32_t, std::uint32_t> kTabs[ChangeAppearanceDialog::kTabCount] = {
    {0x4CEDF125, 0x2CEDF326}, {0x4CEDF132, 0x2CEDF329}, {0x4CEDF126, 0x2CEDF327}, {0x4CEDF128, 0x2CEDF328},
    {0x4CEDF127, 0x2CEDF328}, {0x4CEDF130, 0xAD4F1B1C}, {0x4CEDF131, 0xAD4F1B1C}, {0x4CEDF129, 0xAD4F1B1C}};

} // namespace

bool ChangeAppearanceDialog::open(ts2::ui::Screen& screen, int width, int height) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, kScript);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    cutSwatches(screen);
    screen.setModal(root_);
    overlayRows_.attach(screen, root_, kOverlayRows);
    hair_.attach(screen, root_);
    jewelry_.attach(screen, root_);
    showTab(screen, Tab::Hair);
    return true;
}

void ChangeAppearanceDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    hair_.clear();
    simView_ = {};
    turn_ = 0;
    turnFrom_.reset();
    turned_ = false;
    tab_ = Tab::Hair;
    overlayRows_.clear();
    jewelry_.clear();
    elder_ = false;
    faceChanged_ = false;
}

void ChangeAppearanceDialog::setOverlays(ts2::ui::Screen& screen, OverlaySource source, std::vector<std::string> worn,
                                         const std::string& faceTone, bool elder) {
    overlayRows_.setSource(std::move(source), std::move(worn), faceTone);
    elder_ = elder;
    showFacialColours(screen);
}

// An elder sees only the grey swatch, the others only the four colours. The face's colour shows pressed.
void ChangeAppearanceDialog::showFacialColours(ts2::ui::Screen& screen) {
    const int colours = root_ >= 0 ? screen.find(root_, kFacialColours) : -1;
    if (colours < 0) {
        return;
    }
    for (const auto& [id, tone] : kFacialSwatches) {
        const int button = screen.find(colours, id);
        if (button < 0) {
            continue;
        }
        // The swatch's frame holds its colour picture, so the frame is what shows or hides.
        screen.setVisible(screen.parent(button), (id == kGreySwatch) == elder_);
        screen.setChecked(button, ts2::scene::catalogGuid(tone) == ts2::scene::catalogGuid(overlayRows_.faceTone()));
    }
}

// A colour colours the face's eyebrows and facial hair and lists the facial hair page's choices in it anew.
void ChangeAppearanceDialog::pickFacialColour(ts2::ui::Screen& screen, const std::string& tone) {
    overlayRows_.setFaceTone(tone);
    faceChanged_ = true;
    showFacialColours(screen);
    if (tab_ == Tab::Eyebrows || tab_ == Tab::Stubble || tab_ == Tab::Beards) {
        overlayRows_.fill(screen, kFacialHairRow);
    }
    showSimView(screen);
}

// The hair tab is always offered.
void ChangeAppearanceDialog::setTabs(ts2::ui::Screen& screen, const std::array<bool, kTabCount>& offered) {
    if (root_ < 0) {
        return;
    }
    for (std::size_t i = 0; i < kTabCount; ++i) {
        if (const int button = screen.find(root_, kTabs[i].first); button >= 0) {
            screen.setEnabled(button, i == static_cast<std::size_t>(Tab::Hair) || offered[i]);
        }
    }
    showTab(screen, Tab::Hair);
}

// Only the open tab's page shows, and its button shows pressed.
void ChangeAppearanceDialog::showTab(ts2::ui::Screen& screen, Tab tab) {
    tab_ = tab;
    const std::uint32_t page = kTabs[static_cast<std::size_t>(tab)].second;
    for (const auto& [button, tabPage] : kTabs) {
        if (const int w = screen.find(root_, button); w >= 0) {
            screen.setChecked(w, button == kTabs[static_cast<std::size_t>(tab)].first);
        }
        if (const int w = screen.find(root_, tabPage); w >= 0) {
            screen.setVisible(w, tabPage == page);
        }
    }
    // Opening the makeup tab fills each row, its list made the first time. The other face tabs set
    // the kinds their page's row lists. The glasses and costume tabs keep the row's bins as they are.
    switch (tab) {
    case Tab::Jewelry:
        jewelry_.show(screen);
        break;
    case Tab::Makeup:
        for (std::size_t i = 0; i < kMakeupRows; ++i) {
            overlayRows_.fill(screen, i);
        }
        break;
    case Tab::CostumeMakeup:
    case Tab::Glasses:
        overlayRows_.setKinds(kOverlayPageRow, {tab == Tab::Glasses ? kGlassesKind : kCostumeKind}, overlayRows_.bins(kOverlayPageRow));
        overlayRows_.fill(screen, kOverlayPageRow);
        break;
    case Tab::Eyebrows:
    case Tab::Stubble:
    case Tab::Beards: {
        if (const int colours = screen.find(root_, kFacialColours); colours >= 0) {
            screen.setVisible(colours, true);
        }
        if (tab == Tab::Eyebrows) {
            overlayRows_.setKinds(kFacialHairRow, {kEyebrowsKind}, {});
        } else {
            overlayRows_.setKinds(kFacialHairRow, {kFacialHairKind}, {tab == Tab::Stubble ? kStubbleBin : kBeardsBin});
        }
        overlayRows_.fill(screen, kFacialHairRow);
        break;
    }
    default:
        break;
    }
}

void ChangeAppearanceDialog::setHairs(ts2::ui::Screen& screen, const std::string& tone, const ts2::scene::HairSlots& slots, HairSource source) {
    simView_ = std::move(source.simView);
    hair_.setHairs(screen, tone, slots, {std::move(source.hairsOf), std::move(source.pictureOf), std::move(source.toneOf), std::move(source.outfitHair),
                                   {}, std::move(source.product), source.elder, source.hasOutfit});
    showSimView(screen);
}

// The game builds the Sim view's Sim anew after every change. It wears the outfit the open page shows.
void ChangeAppearanceDialog::showSimView(ts2::ui::Screen& screen) {
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !simView_ || screen.width(view) <= 0 || screen.height(view) <= 0) {
        return;
    }
    turned_ = false;
    const ts2::scene::AppearanceLook look{hair_.hairSlots(),       hair_.hairTone(),  overlayRows_.worn(),
                                          overlayRows_.faceTone(), jewelry_.worn(),
                                          tab_ == Tab::Hair ? hair_.outfit() : jewelry_.outfit()};
    if (auto picture = simView_(look, static_cast<unsigned>(screen.width(view)), static_cast<unsigned>(screen.height(view)), turn_)) {
        screen.setImage(view, std::move(*picture));
    }
}

namespace {

// A window's place on the screen, in UI units.
std::array<int, 2> placeOf(const ts2::ui::Screen& screen, int window) {
    std::array<int, 2> at{0, 0};
    for (int w = window; w >= 0; w = screen.parent(w)) {
        at[0] += screen.x(w);
        at[1] += screen.y(w);
    }
    return at;
}

} // namespace

bool ChangeAppearanceDialog::overSimView(const ts2::ui::Screen& screen, int x, int y) const {
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0 || !screen.visible(view)) {
        return false;
    }
    const auto [vx, vy] = placeOf(screen, view);
    return x >= vx && y >= vy && x < vx + screen.width(view) && y < vy + screen.height(view);
}

void ChangeAppearanceDialog::startTurn(int x) {
    turnFrom_ = x;
}

// The game turns the Sim 0.01 radians for every unit the pointer moves across.
void ChangeAppearanceDialog::turnTo(int x) {
    constexpr float kTurnPerUnit = 0.01f;
    if (turnFrom_ && x != *turnFrom_) {
        turn_ += static_cast<float>(x - *turnFrom_) * kTurnPerUnit;
        turnFrom_ = x;
        turned_ = true;
    }
}

std::array<int, 2> ChangeAppearanceDialog::endTurn(const ts2::ui::Screen& screen) {
    turnFrom_.reset();
    const int view = root_ >= 0 ? screen.find(root_, kSimView) : -1;
    if (view < 0) {
        return {0, 0};
    }
    const auto [vx, vy] = placeOf(screen, view);
    return {vx + screen.width(view) / 2, vy + screen.height(view) / 2};
}

void ChangeAppearanceDialog::update(ts2::ui::Screen& screen, bool swings) {
    if (turned_ || swings) {
        showSimView(screen);
    }
}

void ChangeAppearanceDialog::cutSwatches(ts2::ui::Screen& screen) {
    const auto mask = screen.data().image(kImages, kSwatchMask);
    if (!mask) {
        return;
    }
    if (const int colours = screen.find(root_, kFacialColours); colours >= 0) {
        for (const auto& [swatch, image] : kFacialSwatchColours) {
            const int button = screen.find(colours, swatch);
            const int colour = button >= 0 ? screen.find(screen.parent(button), kSwatchColour) : -1;
            if (auto picture = colour >= 0 ? screen.data().image(kImages, image) : std::nullopt) {
                screen.setImage(colour, ts2::content::masked(*picture, *mask));
            }
        }
    }
}

std::optional<bool> ChangeAppearanceDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk) {
        return true;
    }
    if (id == kCancel) {
        return false;
    }
    if (const auto picked = overlayRows_.clicked(screen, window)) {
        if (*picked) {
            faceChanged_ = true;
            showSimView(screen);
        }
        return std::nullopt;
    }
    if (const int colours = screen.find(root_, kFacialColours); colours >= 0 && screen.parent(window) >= 0 &&
                                                                 screen.parent(screen.parent(window)) == colours) {
        for (const auto& [swatch, tone] : kFacialSwatches) {
            if (id == swatch) {
                pickFacialColour(screen, tone);
                return std::nullopt;
            }
        }
    }
    for (std::size_t i = 0; i < kTabCount; ++i) {
        if (id == kTabs[i].first) {
            const bool outfitLeft = hair_.outfit() != JewelryPage::kOutfits[0];
            showTab(screen, static_cast<Tab>(i));
            if (outfitLeft && tab_ != Tab::Hair) {
                hair_.openEveryday(screen);
                showSimView(screen);
            }
            return std::nullopt;
        }
    }
    if (const auto redraw = jewelry_.clicked(screen, window)) {
        if (*redraw) {
            showSimView(screen);
        }
        return std::nullopt;
    }
    if (const auto changed = hair_.clicked(screen, window)) {
        if (*changed) {
            showSimView(screen);
        }
    }
    return std::nullopt;
}

} // namespace app
