#include "rack_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x2CB242F6, kShopScript = 0xABBA9100, kCell = 0x2CB242F7;
constexpr std::uint32_t kOk = 0xA000, kCancel = 0xA001;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kArea = 0x1006, kBar = 0x1008;
constexpr std::uint32_t kImages = 0x499DB772, kBarTrack = 0xCF091020, kBarThumb = 0xCF091010;
constexpr std::uint32_t kStock = 0x507F4B5F, kStockText = 0x507F4B5E, kStockBar = 0x3;
constexpr std::uint32_t kStockFill = 0x8E900040, kStockGradient = 0x8E900055;
constexpr std::uint32_t kCellBackground = 1, kCellPicture = 2, kCellButton = 3;
constexpr int kCellSide = 44, kMargin = 5;
constexpr std::uint32_t kPopup = 0x49063005, kPopupBackground = 0x1, kPopupBottom = 0x2, kPopupName = 0x3000, kPopupText = 0x4000,
                        kPopupPicture = 0x8000, kPopupPictureImage = 0x8001;
constexpr std::uint32_t kPopupHidden[] = {kPopupBottom, 0x5000, 0x6000, 0x9000, 0xA000};
constexpr int kNameTop = 17, kBottomGap = 16, kBackgroundOverlap = 2;
constexpr const char* kPriceGap = "   ";

} // namespace

bool RackDialog::open(ts2::ui::Screen& screen, int width, int height, Goods goods) {
    close(screen);
    const std::uint32_t script = goods.shop ? kShopScript : kScript;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    goods_ = std::move(goods);
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, script);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    popup_ = screen.load(kScripts, kPopup, 0, 0);
    if (popup_ >= 0) {
        popupFade_.attach(screen, popup_);
        popupLeastHeight_ = screen.height(popup_);
        for (const std::uint32_t id : kPopupHidden) {
            screen.setVisible(screen.find(popup_, id), false);
        }
        screen.setWrapped(screen.find(popup_, kPopupText), true);
    }
    screen.raise(root_);
    screen.setModal(root_);
    bar_.attach(screen, screen.find(root_, kBar), kImages, kBarTrack, kBarThumb, true);
    stockFill_ = screen.data().image(kImages, kStockFill).value_or(ts2::tga::Pixels{});
    stockGradient_ = screen.data().image(kImages, kStockGradient).value_or(ts2::tga::Pixels{});
    // One row, with as many columns as fit.
    const int area = screen.find(root_, kArea);
    columns_ = static_cast<std::size_t>(std::max((screen.width(area) + kMargin) / (kCellSide + kMargin), 1));
    pageSize_ = columns_;
    page_ = 0;
    showPage(screen);
    showStock(screen);
    return true;
}

void RackDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    if (popup_ >= 0) {
        popupFade_ = {};
        screen.remove(popup_);
    }
    root_ = popup_ = modalBefore_ = -1;
    cells_.clear();
    picked_.clear();
    described_.reset();
    goods_ = {};
}

bool RackDialog::isPicked(std::size_t item) const {
    return std::ranges::find(picked_, item) != picked_.end();
}

// Several picks have to fit the funds together.
bool RackDialog::affordable(std::size_t item) const {
    if (!goods_.showsPrices) {
        return true;
    }
    std::int64_t left = goods_.funds;
    if (goods_.several) {
        for (const std::size_t i : picked_) {
            left -= goods_.items[i].cost;
        }
    }
    return goods_.items[item].cost <= left;
}

void RackDialog::showPage(ts2::ui::Screen& screen) {
    for (const Cell& cell : cells_) {
        screen.remove(cell.window);
    }
    cells_.clear();
    const int area = screen.find(root_, kArea), parent = area >= 0 ? screen.parent(area) : -1;
    const std::size_t count = goods_.items.size(), first = page_ * pageSize_, last = std::min(count, first + pageSize_);
    const int rowWidth = static_cast<int>(columns_) * (kCellSide + kMargin) - kMargin;
    for (std::size_t i = first; parent >= 0 && i < last; ++i) {
        const int cell = screen.load(kScripts, kCell, 0, 0, parent);
        if (cell < 0) {
            break;
        }
        const Item& item = goods_.items[i];
        screen.move(cell, screen.x(area) + (screen.width(area) - rowWidth) / 2 + static_cast<int>(i - first) * (kCellSide + kMargin),
                    screen.y(area) + (screen.height(area) - kCellSide) / 2);
        screen.setVisible(screen.find(cell, kCellPicture), false);
        screen.setTip(screen.find(cell, kCellButton), goods_.showsPrices ? item.name + ": " + item.price : item.name);
        cells_.push_back({cell});
    }
    const std::size_t pages = (count + pageSize_ - 1) / pageSize_;
    screen.setVisible(screen.find(root_, kPrevious), pages > 1);
    screen.setVisible(screen.find(root_, kNext), pages > 1);
    screen.setEnabled(screen.find(root_, kPrevious), page_ > 0);
    screen.setEnabled(screen.find(root_, kNext), page_ + 1 < pages);
    bar_.set(screen, static_cast<int>(pages), 1, static_cast<int>(page_));
    showPicks(screen);
}

void RackDialog::showPicks(ts2::ui::Screen& screen) {
    for (std::size_t c = 0; c < cells_.size(); ++c) {
        const std::size_t item = page_ * pageSize_ + c;
        const bool picked = isPicked(item), can = picked || affordable(item);
        const int button = screen.find(cells_[c].window, kCellButton);
        screen.setChecked(button, picked);
        screen.setEnabled(button, can);
        // The background's frame for what can't be bought comes first.
        const int left = can ? kCellSide : 0;
        screen.setImagePart(screen.find(cells_[c].window, kCellBackground), {left, 0, left + kCellSide, kCellSide});
    }
    screen.setEnabled(screen.find(root_, kOk), !picked_.empty());
}

void RackDialog::showStock(ts2::ui::Screen& screen) {
    const int stock = screen.find(root_, kStock);
    if (stock < 0) {
        return;
    }
    const int left = goods_.stock - static_cast<int>(picked_.size());
    screen.setText(screen.find(stock, kStockText), ts2::content::groupedNumber(left));
    if (const int bar = screen.find(stock, kStockBar); bar >= 0 && stockGradient_.width > 0 && goods_.mostStock > 0) {
        const int column = ts2::content::meterRow(left, 0, goods_.mostStock, static_cast<int>(stockGradient_.width));
        screen.setImage(bar, ts2::content::paintColumns(stockFill_, stockGradient_, column));
    }
}

// The description stands above the middle of the window.
void RackDialog::describe(ts2::ui::Screen& screen, std::size_t item) {
    described_ = item;
    describedPictured_ = false;
    if (popup_ < 0) {
        return;
    }
    const Item& shown = goods_.items[item];
    const int name = screen.find(popup_, kPopupName), text = screen.find(popup_, kPopupText);
    screen.setText(name, shown.name + kPriceGap + shown.price);
    screen.setText(text, shown.description);
    screen.setVisible(screen.find(popup_, kPopupPictureImage), false);
    screen.fitHeightToText(name);
    screen.fitHeightToText(text);
    screen.move(name, screen.x(name), kNameTop);
    screen.move(text, screen.x(text), screen.y(name) + screen.height(name));
    const int bottom = screen.height(screen.find(popup_, kPopupBottom));
    const int height = std::max(screen.y(text) + screen.height(text) + kBottomGap + bottom, popupLeastHeight_);
    const int background = screen.find(popup_, kPopupBackground), frame = screen.find(popup_, kPopupPicture);
    screen.resize(background, screen.width(background), height - bottom + kBackgroundOverlap);
    screen.move(frame, screen.x(frame), (screen.height(background) + kBackgroundOverlap - screen.height(frame)) / 2);
    screen.resize(popup_, screen.width(popup_), height);
    const auto at = screen.position(root_);
    screen.move(popup_, std::max(at[0] + (screen.width(root_) - screen.width(popup_)) / 2, 0), std::max(at[1] - height, 0));
    popupFade_.show(true);
    screen.raise(popup_);
}

void RackDialog::updatePictures(ts2::ui::Screen& screen,
                                const std::function<const ts2::tga::Pixels*(std::size_t, std::uint32_t)>& pictureOf) {
    const std::size_t first = page_ * pageSize_;
    const auto give = [&](int window, std::size_t item, std::uint32_t side) {
        const ts2::tga::Pixels* picture = window >= 0 ? pictureOf(item, side) : nullptr;
        if (picture != nullptr) {
            screen.setImage(window, *picture);
            screen.setVisible(window, true);
        }
        return picture != nullptr;
    };
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        if (!cells_[i].pictured) {
            cells_[i].pictured = give(screen.find(cells_[i].window, kCellPicture), first + i, kPictureSide);
        }
    }
    if (popup_ >= 0 && described_ && !describedPictured_) {
        describedPictured_ = give(screen.find(popup_, kPopupPictureImage), *described_, kDescriptionPictureSide);
    }
}

// A rack that sells one thing at a time swaps the pick. A shop sells no more than its stock.
void RackDialog::pick(ts2::ui::Screen& screen, std::size_t item) {
    if (isPicked(item)) {
        std::erase(picked_, item);
    } else {
        if (!goods_.several) {
            picked_.clear();
        }
        if ((!goods_.shop || static_cast<std::int64_t>(picked_.size()) < goods_.stock) && affordable(item)) {
            picked_.push_back(item);
            describe(screen, item);
        }
    }
    if (picked_.empty()) {
        popupFade_.show(false);
    }
    showPicks(screen);
    showStock(screen);
}

std::optional<RackDialog::Answer> RackDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kCancel || (id == kOk && !picked_.empty())) {
        return Answer{id == kOk, picked_};
    }
    const auto cell = std::ranges::find(cells_, screen.parent(window), &Cell::window);
    if (id == kCellButton && cell != cells_.end()) {
        pick(screen, page_ * pageSize_ + static_cast<std::size_t>(cell - cells_.begin()));
    } else if (id == kNext && (page_ + 1) * pageSize_ < goods_.items.size()) {
        ++page_;
        showPage(screen);
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage(screen);
    }
    return std::nullopt;
}

bool RackDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    if (root_ < 0) {
        return false;
    }
    const bool hit = e.type == ts2::platform::Event::Type::MouseDown && bar_.hit(screen, x, y) != GameScrollBar::Part::None;
    if (bar_.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
        page_ = static_cast<std::size_t>(std::max(bar_.value(), 0));
        showPage(screen);
    }
    return hit || bar_.holdsMouse();
}

void RackDialog::tick(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    popupFade_.tick();
    if (bar_.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
        page_ = static_cast<std::size_t>(std::max(bar_.value(), 0));
        showPage(screen);
    }
}

} // namespace app
