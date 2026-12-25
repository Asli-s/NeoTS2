#include "leftovers_dialog.hpp"

#include "dialog_fills.hpp"

#include <algorithm>
#include <cstdint>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kLeftovers = 0xDAFE6502, kFoodContest = 0x0BB4001C, kCell = 0xDAFE6503;
constexpr std::uint32_t kOk = 0x11111111, kCancel = 0x22222222;
constexpr std::uint32_t kGrid = 0x1006, kPrevious = 0x1004, kNext = 0x1005, kConstants = 0x3000;
constexpr std::uint32_t kCellPicture = 2, kCellButton = 3;
// Capped so a broken script can't load an unbounded page of cells.
constexpr int kMostRows = 16, kMostColumns = 16;

} // namespace

bool LeftoversDialog::open(ts2::ui::Screen& screen, int width, int height, std::size_t dishes, bool contest) {
    close(screen);
    const std::uint32_t script = contest ? kFoodContest : kLeftovers;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    const auto constants = screen.childTexts(screen.find(root_, kConstants));
    rows_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 2), 1, kMostRows));
    columns_ = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 3), 1, kMostColumns));
    dishes_ = dishes;
    chosen_ = dishes_ == 1 ? std::optional<std::size_t>(0) : std::nullopt;
    page_ = 0;
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, script);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    showPage(screen);
    return true;
}

void LeftoversDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    cells_.clear();
}

void LeftoversDialog::showPage(ts2::ui::Screen& screen) {
    for (const Cell& cell : cells_) {
        screen.remove(cell.window);
    }
    cells_.clear();
    // The cells lie over the middle of the grid's area and can be larger than it, so they aren't inside it.
    const int area = screen.find(root_, kGrid), parent = area >= 0 ? screen.parent(area) : -1;
    const std::size_t size = rows_ * columns_;
    const std::size_t first = page_ * size, last = std::min(dishes_, first + size);
    for (std::size_t i = first; parent >= 0 && i < last; ++i) {
        const int cell = screen.load(kScripts, kCell, 0, 0, parent);
        if (cell < 0) {
            break;
        }
        const int w = screen.width(cell), h = screen.height(cell);
        const int left = screen.x(area) + (screen.width(area) - static_cast<int>(columns_) * w) / 2;
        const int top = screen.y(area) + (screen.height(area) - static_cast<int>(rows_) * h) / 2;
        screen.move(cell, left + static_cast<int>((i - first) % columns_) * w, top + static_cast<int>((i - first) / columns_) * h);
        screen.setVisible(screen.find(cell, kCellPicture), false);
        screen.setChecked(screen.find(cell, kCellButton), chosen_ == i);
        cells_.push_back({cell});
    }
    screen.setVisible(screen.find(root_, kPrevious), page_ > 0);
    screen.setVisible(screen.find(root_, kNext), last < dishes_);
}

void LeftoversDialog::updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf) {
    const std::size_t first = page_ * rows_ * columns_;
    for (std::size_t i = 0; i < cells_.size(); ++i) {
        const int window = cells_[i].pictured ? -1 : screen.find(cells_[i].window, kCellPicture);
        const ts2::tga::Pixels* picture = window >= 0 ? pictureOf(first + i) : nullptr;
        if (picture != nullptr) {
            screen.setImage(window, *picture);
            screen.setVisible(window, true);
            cells_[i].pictured = true;
        }
    }
}

std::optional<LeftoversDialog::Answer> LeftoversDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return Answer{id == kOk, chosen_};
    }
    const std::size_t size = rows_ * columns_;
    const auto cell = std::ranges::find(cells_, screen.parent(window), &Cell::window);
    if (id == kCellButton && cell != cells_.end()) {
        chosen_ = page_ * size + static_cast<std::size_t>(cell - cells_.begin());
        for (const Cell& other : cells_) {
            screen.setChecked(screen.find(other.window, kCellButton), other.window == cell->window);
        }
    } else if (id == kNext && (page_ + 1) * size < dishes_) {
        ++page_;
        showPage(screen);
    } else if (id == kPrevious && page_ > 0) {
        --page_;
        showPage(screen);
    }
    return std::nullopt;
}

} // namespace app
