#include "cell_list.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11;
constexpr std::uint32_t kPrevious = 0x1004, kNext = 0x1005, kCells = 0x1006, kConstants = 0x3000;
constexpr int kMostColumns = 8, kMostRows = 4;  // no more cells than this from a broken script

} // namespace

void CellList::attach(ts2::ui::Screen& screen, int page, std::uint32_t cellScript, Place place) {
    screen_ = &screen;
    page_ = page;
    cells_.clear();
    first_ = count_ = 0;
    turned_ = true;
    const int area = screen.find(page, kCells);
    const auto constants = screen.childTexts(screen.find(page, kConstants));
    const int columns = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 1), 1, kMostColumns);
    const int rows = std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 1), 1, kMostRows);
    for (int i = 0; i < columns * rows && area >= 0; ++i) {
        const int cell = screen.load(kScripts, cellScript, 0, 0, area);
        if (cell < 0) {
            break;
        }
        const int width = screen.width(cell), height = screen.height(cell);
        const bool centred = place == Place::Centred;
        const int left = centred ? (screen.width(area) - columns * width) / 2 : 0;
        const int top = centred ? (screen.height(area) - rows * height) / 2 : 0;
        screen.move(cell, left + i % columns * width, top + i / columns * height);
        screen.setVisible(cell, false);
        cells_.push_back(cell);
    }
}

void CellList::show(std::size_t count, const Fill& fill) {
    if (screen_ == nullptr) {
        return;
    }
    count_ = count;
    if (first_ >= count_) {
        first_ = 0;
    }
    turned_ = false;
    auto& s = *screen_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const bool used = first_ + i < count_;
        s.setVisible(cells_[i], used);
        if (used) {
            fill(cells_[i], first_ + i);
        }
    }
    s.setVisible(s.find(page_, kPrevious), first_ > 0);
    s.setVisible(s.find(page_, kNext), first_ + cells_.size() < count_);
}

void CellList::toPage(std::size_t page) {
    const std::size_t first = page * cells_.size();
    turned_ = turned_ || first != first_;
    first_ = first;
}

std::optional<std::size_t> CellList::itemAt(int window) const {
    const auto cell = screen_ != nullptr && window >= 0 ? std::ranges::find(cells_, screen_->parent(window)) : cells_.end();
    const std::size_t index = first_ + static_cast<std::size_t>(cell - cells_.begin());
    return cell != cells_.end() && index < count_ ? std::optional(index) : std::nullopt;
}

bool CellList::clicked(int window) {
    if (screen_ == nullptr || screen_->parent(window) != page_) {
        return false;
    }
    const std::uint32_t id = screen_->id(window);
    if (id != kNext && id != kPrevious) {
        return false;
    }
    if (id == kPrevious) {
        first_ -= std::min(first_, cells_.size());
    } else if (first_ + cells_.size() < count_) {
        first_ += cells_.size();
    }
    turned_ = true;
    return true;
}

} // namespace app
