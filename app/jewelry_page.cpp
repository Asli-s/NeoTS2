#include "jewelry_page.hpp"

#include <algorithm>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kPairedRows = 0x10006600, kRow = 0x10006601, kJewelrySubtype = 8;
constexpr std::uint32_t kRowComponent = 0x6CA52070, kLeftComponent = 0x6CA52071, kRightComponent = 0x6CA52072;
constexpr std::size_t kSingle = 0, kLeft = 1, kRight = 2;
// The places' buttons and their jewelry bins: earrings, necklaces, bracelets, rings, and then the
// piercings of the rest of the face. Those worn on both sides have the bins of each.
struct Area {
    std::uint32_t button;
    std::vector<std::uint32_t> bins, left, right;
};
const std::array<Area, JewelryPage::kPlaceCount> kAreas = {
    {{0x6600, {0x32, 0x33}, {0x32}, {0x33}},
     {0x6601, {0x34}, {}, {}},
     {0x6602, {0x35, 0x36}, {0x35}, {0x36}},
     {0x6603, {0x3A, 0x3B, 0x3C, 0x3D, 0x3E, 0x3F, 0x40}, {0x3A, 0x3D, 0x3F}, {0x3B, 0x3C, 0x3E, 0x40}},
     {0x6604, {0x37, 0x38, 0x39}, {}, {}}}};
// The two share one place: the first shows while all outfits wear the same, the second otherwise.
constexpr std::uint32_t kPerOutfit = 0x921BFDB1, kForAll = 0x921BFDB2;
constexpr std::array<std::uint32_t, JewelryPage::kOutfitCount> kOutfitButtons = {0x921BFDA1, 0x921BFDA2, 0x921BFDA3, 0x921BFDA4,
                                                                                0x921BFDA5, 0x921BFDA6, 0x921BFDB0};

} // namespace

const std::vector<std::uint32_t>& JewelryPage::binsOf(std::size_t place) {
    return kAreas.at(place).bins;
}

bool JewelryPage::pairShown() const {
    return paired_ && !kAreas[area_].left.empty();
}

// The mirror's rows for pairs never show, and one of their buttons has the earrings button's id.
void JewelryPage::attach(ts2::ui::Screen& screen, int root, const Layout& layout) {
    clear();
    page_ = screen.find(root, layout.page);
    paired_ = layout.paired;
    if (page_ < 0) {
        return;
    }
    if (const int paired = paired_ ? -1 : screen.find(page_, kPairedRows); paired >= 0) {
        screen.remove(paired);
    }
    const std::array<OverlayRows::Kinds, 3> kinds = {
        {{kRowComponent, {kJewelrySubtype}, {}}, {kLeftComponent, {kJewelrySubtype}, {}}, {kRightComponent, {kJewelrySubtype}, {}}}};
    rows_.attach(screen, page_, {kinds.data(), paired_ ? kinds.size() : 1}, layout.bar);
}

void JewelryPage::clear() {
    page_ = -1;
    paired_ = false;
    source_ = {};
    worn_.clear();
    changed_ = false;
    allOutfits_ = true;
    outfit_ = kOutfits[0];
    area_ = 0;
    rows_.clear();
    listed_.clear();
}

void JewelryPage::setSource(Source source, ts2::scene::JewelryLists worn) {
    source_ = std::move(source);
    rows_.forgetPictures();
    setWorn(std::move(worn));
}

void JewelryPage::setWorn(ts2::scene::JewelryLists worn) {
    worn_ = std::move(worn);
    listPieces();
}

void JewelryPage::openPlace(ts2::ui::Screen& screen, std::size_t place) {
    area_ = place;
    listPieces();
    show(screen);
}

void JewelryPage::openEveryday() {
    if (outfit_ != kOutfits[0]) {
        outfit_ = kOutfits[0];
        listPieces();
    }
}

// Lists the open place's pieces for the open outfit anew, those it wears marked.
void JewelryPage::listPieces() {
    listed_.clear();
    OverlayRows::Source rows;
    rows.overlaysOf = [this](const std::vector<std::uint32_t>&, const std::vector<std::uint32_t>& bins, const std::string&) {
        std::vector<OverlayRows::Choice> choices;
        for (auto& piece : source_.piecesOf ? source_.piecesOf(bins, outfit_) : std::vector<Piece>{}) {
            choices.push_back(piece.choice);
            listed_.emplace(piece.choice.family, std::move(piece));
        }
        return choices;
    };
    rows.binOf = [this](const std::string& family) -> std::optional<std::uint32_t> {
        const auto piece = listed_.find(family);
        return piece != listed_.end() ? std::optional(piece->second.choice.bin) : std::nullopt;
    };
    rows.pictureOf = source_.pictureOf;
    std::vector<std::string> families;
    if (const auto worn = worn_.find(outfit_); worn != worn_.end() && source_.familyOf) {
        for (const auto& key : worn->second) {
            if (auto family = source_.familyOf(key); !family.empty()) {
                families.push_back(std::move(family));
            }
        }
    }
    if (page_ >= 0) {
        if (pairShown()) {
            rows_.setKinds(kLeft, {kJewelrySubtype}, kAreas[area_].left);
            rows_.setKinds(kRight, {kJewelrySubtype}, kAreas[area_].right);
        } else {
            rows_.setKinds(kSingle, {kJewelrySubtype}, kAreas[area_].bins);
        }
        rows_.setSource(std::move(rows), std::move(families), {});
    }
}

void JewelryPage::show(ts2::ui::Screen& screen) {
    if (page_ < 0) {
        return;
    }
    const bool pair = pairShown();
    if (const int row = screen.find(page_, kRow); row >= 0) {
        screen.setVisible(row, !pair);
    }
    showButtons(screen);
    if (pair) {
        screen.setVisible(screen.find(page_, kPairedRows), true);
        rows_.fill(screen, kLeft);
        rows_.fill(screen, kRight);
        return;
    }
    if (paired_) {
        screen.setVisible(screen.find(page_, kPairedRows), false);
    }
    rows_.fill(screen, kSingle);
}

void JewelryPage::showButtons(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < kAreas.size(); ++i) {
        if (const int button = screen.find(page_, kAreas[i].button); button >= 0) {
            screen.setChecked(button, i == area_);
            screen.setEnabled(button, source_.hasPlace[i]);
        }
    }
    if (const int button = screen.find(page_, kPerOutfit); button >= 0) {
        screen.setVisible(button, allOutfits_);
    }
    if (const int button = screen.find(page_, kForAll); button >= 0) {
        screen.setVisible(button, !allOutfits_);
    }
    for (std::size_t i = 0; i < kOutfitCount; ++i) {
        if (const int button = screen.find(page_, kOutfitButtons[i]); button >= 0) {
            screen.setChecked(button, kOutfits[i] == outfit_);
            screen.setEnabled(button, !allOutfits_ && source_.hasOutfit[i]);
        }
    }
}

// A click on a piece, `took` set when it was the list's. The list keeps the families it shows as
// worn, and what changed there changes the open outfit's jewelry, or every outfit's.
bool JewelryPage::pick(ts2::ui::Screen& screen, int window, bool& took) {
    const std::vector<std::string> before = rows_.worn();
    const auto picked = rows_.clicked(screen, window);
    took = picked.has_value();
    if (!picked || !*picked || !source_.wear) {
        return false;
    }
    const std::vector<std::string> after = rows_.worn();
    const std::uint32_t outfits = allOutfits_ ? ts2::scene::kJewelryOutfits : outfit_;
    const auto apply = [&](const std::vector<std::string>& families, const std::vector<std::string>& others, bool on) {
        for (const auto& family : families) {
            const auto piece = listed_.find(family);
            if (piece != listed_.end() && std::find(others.begin(), others.end(), family) == others.end()) {
                source_.wear(worn_, outfits, piece->second.choice.bin, on ? std::optional(piece->second.key) : std::nullopt);
            }
        }
    };
    // A new piece takes the old one's place by itself, and only in the outfits it has a version for.
    std::vector<std::string> keeps = after;
    for (const auto& family : after) {
        const auto piece = listed_.find(family);
        if (piece == listed_.end() || std::ranges::find(before, family) != before.end()) {
            continue;
        }
        for (const auto& old : before) {
            const auto other = listed_.find(old);
            if (other != listed_.end() && other->second.choice.bin == piece->second.choice.bin) {
                keeps.push_back(old);
            }
        }
    }
    apply(before, keeps, false);
    apply(after, before, true);
    changed_ = true;
    return true;
}

std::optional<bool> JewelryPage::clicked(ts2::ui::Screen& screen, int window) {
    if (page_ < 0 || window < 0 || !screen.within(window, page_)) {
        return std::nullopt;
    }
    bool took = false;
    if (const bool redraw = pick(screen, window, took); took) {
        return redraw;
    }
    const std::uint32_t id = screen.id(window);
    for (std::size_t i = 0; i < kAreas.size(); ++i) {
        if (id == kAreas[i].button) {
            openPlace(screen, i);
            return false;
        }
    }
    const auto showOutfit = [&](std::uint32_t category) {
        const bool other = outfit_ != category;
        outfit_ = category;
        listPieces();
        show(screen);
        return other;
    };
    if (id == kPerOutfit || id == kForAll) {
        allOutfits_ = !allOutfits_;
        return showOutfit(allOutfits_ ? kOutfits[0] : outfit_);
    }
    for (std::size_t i = 0; i < kOutfitCount; ++i) {
        if (id == kOutfitButtons[i]) {
            return showOutfit(kOutfits[i]);
        }
    }
    return std::nullopt;
}

} // namespace app
