#include "create_sim_cosmetics.hpp"

#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kFirstPartButton = 0x6C6E0000;
constexpr std::uint32_t kMakeupPart = 0x6C6E1002, kSharedBackground = 0x6C6E1000, kSharedRow = 0x6CA52066, kJewelryPart = 0x6C6E1006;
constexpr std::uint32_t kFirstTitle = 0x0DE60000;
// Blush, eyeliner, eye shadow and lipstick, then the shared row, whose kinds the open part sets.
const OverlayRows::Kinds kRows[] = {{0x6CA52068, {6}, {}}, {0xAD474C78, {7}, {6}}, {0x6CA52069, {7}, {7}},
                                    {0x6CA52067, {2}, {}}, {kSharedRow, {1}, {}}};
constexpr std::size_t kMakeupRows = 4, kShared = 4;
constexpr std::uint32_t kFacialHairKind = 0, kEyebrowsKind = 1, kCostumeKind = 4, kGlassesKind = 5, kStubbleBin = 1, kBeardsBin = 2;

} // namespace

void CreateSimCosmetics::attach(ts2::ui::Screen& screen, int page) {
    page_ = page;
    if (page_ >= 0) {
        rows_.attach(screen, page_, kRows, OverlayRows::kCreateSimBar);
        jewelry_.attach(screen, page_, JewelryPage::kCreateSim);
    }
}

void CreateSimCosmetics::detach() {
    page_ = -1;
    rows_.clear();
    jewelry_.clear();
    view_.reset();
    offered_ = {};
}

void CreateSimCosmetics::setSim(ts2::ui::Screen& screen, OverlayRows::Source source, std::vector<std::string> worn, std::string faceTone,
                                const std::array<bool, kPartCount>& offered, bool listsChanged) {
    if (page_ < 0) {
        return;
    }
    offered_ = offered;
    for (std::size_t i = 0; i < kPartCount; ++i) {
        screen.setEnabled(screen.find(page_, kFirstPartButton + static_cast<std::uint32_t>(i)), offered_[i]);
    }
    if (listsChanged || worn != rows_.worn()) {
        if (listsChanged) {
            rows_.forgetPictures();
        }
        rows_.setSource(std::move(source), std::move(worn), std::move(faceTone));
        if (screen.visible(page_)) {
            showPart(screen, offered_[static_cast<std::size_t>(part_)] ? part_ : Part::Makeup);
        }
    }
}

void CreateSimCosmetics::setJewelry(ts2::ui::Screen& screen, JewelryPage::Source source, ts2::scene::JewelryLists worn, bool listsChanged) {
    if (page_ < 0 || (!listsChanged && worn == jewelry_.worn())) {
        return;
    }
    if (listsChanged) {
        jewelry_.setSource(std::move(source), std::move(worn));
    } else {
        jewelry_.setWorn(std::move(worn));
    }
    if (screen.visible(page_) && part_ == Part::Jewelry) {
        jewelry_.show(screen);
    }
}

// On makeup when it is offered, else on the first part that is.
void CreateSimCosmetics::open(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    Part part = Part::Makeup;
    if (!offered_[static_cast<std::size_t>(Part::Makeup)]) {
        for (std::size_t i = 0; i < kPartCount; ++i) {
            if (offered_[i]) {
                part = static_cast<Part>(i);
                break;
            }
        }
    }
    showPart(screen, part);
}

void CreateSimCosmetics::showPart(ts2::ui::Screen& screen, Part part) {
    part_ = part;
    for (std::size_t i = 0; i < kPartCount; ++i) {
        screen.setChecked(screen.find(page_, kFirstPartButton + static_cast<std::uint32_t>(i)), static_cast<Part>(i) == part);
    }
    const bool shared = part != Part::Makeup && part != Part::Jewelry;
    screen.setVisible(screen.find(page_, kMakeupPart), part == Part::Makeup);
    screen.setVisible(screen.find(page_, kJewelryPart), part == Part::Jewelry);
    screen.setVisible(screen.find(page_, kSharedBackground), shared);
    const int row = screen.find(page_, kSharedRow);
    screen.setVisible(row, shared);
    for (std::size_t i = 0; i < kPartCount; ++i) {
        screen.setVisible(screen.find(row, kFirstTitle + static_cast<std::uint32_t>(i)), static_cast<Part>(i) == part);
    }
    switch (part) {
    case Part::Makeup:
        for (std::size_t i = 0; i < kMakeupRows; ++i) {
            rows_.fill(screen, i);
        }
        return;
    case Part::Eyebrows: rows_.setKinds(kShared, {kEyebrowsKind}, {}); break;
    case Part::Glasses: rows_.setKinds(kShared, {kGlassesKind}, {}); break;
    case Part::CostumeMakeup: rows_.setKinds(kShared, {kCostumeKind}, {}); break;
    case Part::Stubble: rows_.setKinds(kShared, {kFacialHairKind}, {kStubbleBin}); break;
    case Part::FacialHair: rows_.setKinds(kShared, {kFacialHairKind}, {kBeardsBin}); break;
    case Part::Jewelry: jewelry_.show(screen); return;
    }
    rows_.fill(screen, kShared);
}

CreateSimCosmetics::Change CreateSimCosmetics::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0) {
        return Change::None;
    }
    if (part_ == Part::Jewelry) {
        const std::uint32_t outfit = jewelry_.outfit();
        const std::size_t place = jewelry_.place();
        if (const auto redraw = jewelry_.clicked(screen, window)) {
            if (jewelry_.place() != place) {
                view_ = static_cast<std::int16_t>(jewelry_.place() + 1);
            }
            return jewelry_.outfit() != outfit ? Change::Outfit : *redraw ? Change::Jewelry : Change::None;
        }
    }
    if (const auto picked = rows_.clicked(screen, window)) {
        return *picked ? Change::Face : Change::None;
    }
    const std::uint32_t id = screen.id(window);
    if (id >= kFirstPartButton && id < kFirstPartButton + kPartCount && screen.find(page_, id) == window) {
        const Part part = static_cast<Part>(id - kFirstPartButton);
        showPart(screen, part);
        view_ = std::int16_t{0};
        if (part == Part::Jewelry) {
            jewelry_.openPlace(screen, 0);
            view_ = std::int16_t{1};
        }
    }
    return Change::None;
}

} // namespace app
