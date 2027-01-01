#include "destination_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kTripScript = 0xCAFE0090, kLotScript = 0xABBA4500;
constexpr std::uint32_t kTitle = 0x7000, kGraveTitle = 0x8000, kMessage = 0xC000;
constexpr std::uint32_t kHoodList = 0x3000, kLotHeader = 0x9000, kLotList = 0x4000, kNoLots = 0xB000;
constexpr std::uint32_t kPickedName = 0xA000, kPickedDescription = 0x6000, kPicture = 0x5000, kMissingPicture = 0x500A;
constexpr std::uint32_t kOk = 0xAAAA, kCancel = 0xBBBB;
constexpr std::uint32_t kPickTitle = 0x7002, kTransferTitle = 0x7001, kPurchaseTitle = 0x7003, kLotSize = 0xD000, kLotPrice = 0xC001;
// The rows, from the script's constants table: row height and the normal and picked text colours.
constexpr int kRowHeight = 20, kRowTextX = 4;
constexpr std::uint32_t kFirstRowId = 0x00C20000, kFirstHoodRowId = 0x00C28000, kLaterRowId = 0x00C27FFF;  // window ids, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1}, kOwnedRowColor{84 / 255.0f, 85 / 255.0f, 105 / 255.0f, 1};

int addRow(ts2::ui::Screen& screen, int list, std::uint32_t id, int width, const std::string& text) {
    ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", id)},
                         {"area", std::format("(0,0,{},{})", width, kRowHeight)}, {"showcaption", "yes"}, {"font", "PhoneBooksListBox"},
                         {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)},
                         {"align", "left"}},
                        {}};
    const int made = screen.addWindows({row}, 0, 0, list);
    screen.setText(made, text);
    return made;
}

} // namespace

bool DestinationDialog::open(ts2::ui::Screen& screen, int width, int height, std::vector<Hood> hoods, LotsOf lotsOf, PriceOf priceOf, Purpose purpose,
                             Texts texts) {
    close(screen);
    const bool trip = purpose == Purpose::Trip || purpose == Purpose::Grave || purpose == Purpose::Anywhere;
    const std::uint32_t script = trip ? kTripScript : kLotScript;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    purpose_ = purpose;
    texts_ = std::move(texts);
    hoods_ = std::move(hoods);
    lotsOf_ = std::move(lotsOf);
    priceOf_ = std::move(priceOf);
    paintFills(screen, root_, kScripts, script);
    if (trip) {
        screen.setVisible(screen.find(root_, kTitle), purpose != Purpose::Grave);
        screen.setVisible(screen.find(root_, kGraveTitle), purpose == Purpose::Grave);
        screen.setText(screen.find(root_, kMessage), texts_.message);
    } else {
        screen.setVisible(screen.find(root_, kPickTitle), purpose == Purpose::Lodging || purpose == Purpose::Own);
        screen.setVisible(screen.find(root_, kTransferTitle), purpose == Purpose::Transfer);
        screen.setVisible(screen.find(root_, kPurchaseTitle), purpose == Purpose::Buy);
        screen.setVisible(screen.find(root_, kLotPrice), namesPrice());
        priceLine_ = screen.text(screen.find(root_, kLotPrice));
    }
    lotHeader_ = screen.text(screen.find(root_, kLotHeader));
    const int hoodList = screen.find(root_, kHoodList + 1);
    hoodList_.attach(screen, hoodList, kRowHeight, kBar);
    for (std::size_t i = 0; i < hoods_.size(); ++i) {
        hoodRows_.push_back(addRow(screen, hoodList, kFirstHoodRowId + static_cast<std::uint32_t>(i), hoodList_.width(),
                                   hoods_[i].listName.empty() ? hoods_[i].name : hoods_[i].listName));
    }
    hoodList_.setRows(hoodRows_);
    list_.attach(screen, screen.find(root_, kLotList + 1), kRowHeight, kBar);
    if (!hoods_.empty()) {
        pickHood(screen, 0);
    } else {
        screen.setText(screen.find(root_, kLotHeader), ts2::content::formatted(lotHeader_, {std::string{}}));
        screen.setVisible(screen.find(root_, kNoLots), true);
        showPicked(screen);
    }
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void DestinationDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    lots_.clear();
    rows_.clear();
    laterRow_ = -1;
    later_ = false;
    hoods_.clear();
    hoodRows_.clear();
    lotsOf_ = {};
    priceOf_ = {};
    hood_.reset();
    picked_.reset();
}

void DestinationDialog::pickHood(ts2::ui::Screen& screen, std::size_t index) {
    hood_ = index;
    picked_.reset();
    later_ = false;
    for (const int row : rows_) {
        screen.remove(row);
    }
    rows_.clear();
    const bool lodging = purpose_ == Purpose::Lodging;
    lots_ = lotsOf_(index);
    screen.setText(screen.find(root_, kLotHeader), ts2::content::formatted(lotHeader_, {hoods_[index].name}));
    screen.setVisible(screen.find(root_, kNoLots), lots_.empty() && !lodging);
    const int list = screen.find(root_, kLotList + 1);
    if (lodging && laterRow_ < 0) {
        laterRow_ = addRow(screen, list, kLaterRowId, list_.width(), texts_.later);
    }
    for (std::size_t i = 0; i < lots_.size(); ++i) {
        rows_.push_back(addRow(screen, list, kFirstRowId + static_cast<std::uint32_t>(i), list_.width(), lots_[i].name));
    }
    std::vector<int> shown = rows_;
    if (lodging) {
        shown.insert(shown.begin(), laterRow_);
    }
    list_.setRows(std::move(shown));
    showPicked(screen);
}

void DestinationDialog::showPicked(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < hoodRows_.size(); ++i) {
        screen.setTextColor(hoodRows_[i], i == hood_ ? kPickedRowColor : kRowColor);
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        const bool owned = purpose_ == Purpose::Buy && lots_[i].owned;
        screen.setTextColor(rows_[i], owned ? kOwnedRowColor : i == picked_ ? kPickedRowColor : kRowColor);
    }
    if (laterRow_ >= 0) {
        screen.setTextColor(laterRow_, later_ ? kPickedRowColor : kRowColor);
    }
    const Lot* lot = picked_ ? &lots_[*picked_] : nullptr;
    if (namesPrice()) {
        screen.setText(screen.find(root_, kLotPrice), lot && priceOf_ ? ts2::content::formatted(priceLine_, {priceOf_(lot->id)}) : std::string{});
    }
    if (namesPrice() || purpose_ == Purpose::Lodging) {
        screen.setText(screen.find(root_, kLotSize),
                       lot ? ts2::content::formatted(texts_.lotSize, {std::to_string(lot->width), std::to_string(lot->depth)}) : std::string{});
    }
    const Place* shown = picked_ ? static_cast<const Place*>(&lots_[*picked_]) : hood_ ? &hoods_[*hood_] : nullptr;
    screen.setText(screen.find(root_, kPickedName), shown ? shown->name : std::string{});
    screen.setText(screen.find(root_, kPickedDescription), shown ? shown->description : std::string{});
    const int picture = screen.find(root_, kPicture);
    const bool hasPicture = shown && shown->picture.width > 0 && picture >= 0 && screen.width(picture) > 0 && screen.height(picture) > 0;
    if (hasPicture) {
        screen.setImage(picture, ts2::content::scaled(shown->picture, static_cast<std::uint32_t>(screen.width(picture)),
                                                      static_cast<std::uint32_t>(screen.height(picture))));
    }
    screen.setVisible(picture, hasPicture);
    screen.setVisible(screen.find(root_, kMissingPicture), !hasPicture);
    screen.setEnabled(screen.find(root_, kOk), hood_ && (picked_ || !hoods_[*hood_].hidden));
}

// A trip can lead to the neighborhood itself while one of its lots is free. The rest needs a lot.
DestinationDialog::Answer DestinationDialog::accept() const {
    using Kind = Answer::Kind;
    Answer answer{Kind::Go, hoods_[*hood_].id, picked_ ? lots_[*picked_].id : 0};
    if (purpose_ != Purpose::Trip && purpose_ != Purpose::Lodging) {
        if (!picked_) {
            answer.kind = Kind::PickLot;
        } else if (purpose_ == Purpose::Buy && lots_[*picked_].owned) {
            answer.kind = Kind::LotOwned;
        }
    } else if (!picked_ && std::ranges::all_of(lots_, &Lot::busy)) {
        answer.kind = Kind::NoLots;
    } else if (picked_ && lots_[*picked_].busy) {
        answer.kind = Kind::LotBusy;
    }
    return answer;
}

std::optional<DestinationDialog::Answer> DestinationDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk && hood_) {
        return accept();
    }
    if (id == kCancel) {
        return Answer{};
    }
    if (const auto row = std::ranges::find(hoodRows_, window); row != hoodRows_.end()) {
        const auto index = static_cast<std::size_t>(row - hoodRows_.begin());
        hoodList_.playerPicked(index != hood_);
        if (index != hood_) {
            pickHood(screen, index);
        } else {
            picked_.reset();
            later_ = false;
            showPicked(screen);
        }
    } else if (window == laterRow_) {
        list_.playerPicked(!later_);
        picked_.reset();
        later_ = true;
        showPicked(screen);
    } else if (const auto lot = std::ranges::find(rows_, window); lot != rows_.end()) {
        const auto index = static_cast<std::size_t>(lot - rows_.begin());
        list_.playerPicked(index != picked_);
        picked_ = index;
        later_ = false;
        showPicked(screen);
    }
    return std::nullopt;
}

} // namespace app
