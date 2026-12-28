#include "stack_popup.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kPopup = 0xDAFE6500, kCell = 0xDAFE6501;
constexpr std::uint32_t kName = 0x3000, kText = 0x4000, kDebug = 0x6000, kFrame = 0x8000, kPicture = 0x8001, kGrid = 0xA000;
constexpr std::uint32_t kArea = 0x1006, kPrevious = 0x1004, kNext = 0x1005, kConstants = 0x3000;
constexpr std::uint32_t kCellPicture = 2, kCellButton = 3;
// Capped so a broken script can't load an unbounded page of cells.
constexpr int kMostRows = 16, kMostColumns = 16;

} // namespace

bool StackPopup::load() {
    auto& s = *screen_;
    popup_ = s.load(kScripts, kPopup, 0, 0);
    if (popup_ < 0) {
        return false;
    }
    fade_.attachPopup(s, popup_);
    leastHeight_ = s.height(popup_);
    measures_ = measurePopup(s, popup_, kName);
    s.setWrapped(s.find(popup_, kText), true);
    s.setVisible(s.find(popup_, kDebug), false);
    const auto constants = s.childTexts(s.find(s.find(popup_, kGrid), kConstants));
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 2), 1, kMostRows));
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 8), 1, kMostColumns));
    return true;
}

void StackPopup::show(ts2::ui::Screen& screen, const Item& item, std::size_t count, std::size_t place, const Anchor& anchor) {
    screen_ = &screen;
    if (count == 0 || (popup_ < 0 && !load())) {
        return;
    }
    anchor_ = anchor;
    count_ = count;
    showItem(item, place);
    fade_.show(true);
    screen_->raise(popup_);
}

void StackPopup::showItem(const Item& item, std::size_t place) {
    if (popup_ < 0 || count_ == 0) {
        return;
    }
    place_ = std::min(place, count_ - 1);
    page_ = place_ / (rows_ * columns_);
    picture_ = item.picture;
    fill(item);
    showPage();
}

void StackPopup::fill(const Item& item) {
    auto& s = *screen_;
    const auto bottomOf = [&](int w) { return s.y(w) + s.height(w); };
    const int name = s.find(popup_, kName), text = s.find(popup_, kText), grid = s.find(popup_, kGrid);
    s.setText(name, item.name);
    s.fitHeightToText(name);
    s.move(text, s.x(text), bottomOf(name));
    s.setText(text, item.text);
    s.fitHeightToText(text);
    s.move(grid, s.x(grid), bottomOf(text));
    const int height = std::max(bottomOf(grid) + s.y(name) + measures_.pointerHeight - measures_.overlap, leastHeight_);
    const int picture = s.find(popup_, kPicture), frame = s.find(popup_, kFrame);
    s.setVisible(picture, item.picture.has_value());
    if (item.picture) {
        s.setImage(picture, *item.picture);
    }
    s.move(frame, s.x(frame), (height - measures_.pointerHeight - s.height(frame)) / 2 + 2);
    placePopup(s, popup_, measures_, height, measures_.pointerHeight, anchor_.left, anchor_.bottom, anchor_.width);
}

void StackPopup::showPage() {
    auto& s = *screen_;
    for (const int cell : cells_) {
        s.remove(cell);
    }
    cells_.clear();
    const int grid = s.find(popup_, kGrid), area = s.find(grid, kArea);
    const std::size_t size = rows_ * columns_;
    const std::size_t first = page_ * size, last = std::min(count_, first + size);
    for (std::size_t i = first; area >= 0 && i < last; ++i) {
        const int cell = s.load(kScripts, kCell, 0, 0, grid);
        if (cell < 0) {
            break;
        }
        const int w = s.width(cell), h = s.height(cell);
        const int left = s.x(area) + (s.width(area) - static_cast<int>(columns_) * w) / 2;
        const int top = s.y(area) + (s.height(area) - static_cast<int>(rows_) * h) / 2;
        s.move(cell, left + static_cast<int>((i - first) % columns_) * w, top + static_cast<int>((i - first) / columns_) * h);
        const int picture = s.find(cell, kCellPicture);
        s.setVisible(picture, picture_.has_value());
        if (picture_) {
            s.setImage(picture, *picture_);
        }
        s.setChecked(s.find(cell, kCellButton), i == place_);
        cells_.push_back(cell);
    }
    s.setVisible(s.find(grid, kPrevious), page_ > 0);
    s.setVisible(s.find(grid, kNext), last < count_);
}

bool StackPopup::clicked(int window) {
    if (screen_ == nullptr || !shown() || window < 0) {
        return false;
    }
    auto& s = *screen_;
    int root = window;
    while (root >= 0 && root != popup_) {
        root = s.parent(root);
    }
    if (root < 0) {
        return false;
    }
    const std::uint32_t id = s.id(window);
    if (const auto cell = std::ranges::find(cells_, s.parent(window)); id == kCellButton && cell != cells_.end()) {
        picked_ = page_ * rows_ * columns_ + static_cast<std::size_t>(cell - cells_.begin());
    } else if (id == kNext && (page_ + 1) * rows_ * columns_ < count_) {
        ++page_;
        showPage();
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage();
    }
    return true;
}

} // namespace app
