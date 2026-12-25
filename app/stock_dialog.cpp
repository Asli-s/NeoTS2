#include "stock_dialog.hpp"

#include "dialog_fills.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kFridgeScript = 0xFEEDEABF, kJuicerScript = 0xDAFEAA01, kCell = 0xFEED0001;
constexpr std::uint32_t kOk = 0x11111111, kCancel = 0x22222222, kToLeft = 0x1000, kToRight = 0x2000;
constexpr std::uint32_t kLeftGrid = 0xA001, kRightGrid = 0xB001, kArea = 0x1006, kBar = 0x1008, kConstants = 0x3000;
constexpr std::uint32_t kBarImages = 0x499DB772, kBarTrack = 0xAC990555, kBarThumb = 0xAC990550;
constexpr std::uint32_t kCellPicture = 2, kCellButton = 3;
// Capped so a broken script can't load an unbounded page of cells.
constexpr int kMostRows = 16, kMostColumns = 16;

} // namespace

bool StockDialog::open(ts2::ui::Screen& screen, int width, int height, Kind kind, std::size_t goods, std::size_t room) {
    close(screen);
    const std::uint32_t script = kind == Kind::Fridge ? kFridgeScript : kJuicerScript;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    kind_ = kind;
    room_ = room;
    left_ = {};
    right_ = {};
    left_.window = screen.find(root_, kLeftGrid);
    right_.window = screen.find(root_, kRightGrid);
    for (Grid* grid : {&left_, &right_}) {
        const auto constants = screen.childTexts(screen.find(grid->window, kConstants));
        grid->rows = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedRows", 4), 1, kMostRows));
        grid->columns = static_cast<std::size_t>(std::clamp(ts2::ui::Screen::constantOf(constants, "kCollapsedColumns", 2), 1, kMostColumns));
        grid->bar.attach(screen, screen.find(grid->window, kBar), kBarImages, kBarTrack, kBarThumb);
    }
    auto& first = kind == Kind::TakeOut ? right_.goods : left_.goods;
    first.resize(goods);
    std::iota(first.begin(), first.end(), std::size_t{0});
    modalBefore_ = screen.modal();
    paintFills(screen, root_, kScripts, script);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    showGrid(screen, left_);
    showGrid(screen, right_);
    enableButtons(screen);
    return true;
}

void StockDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    left_ = {};
    right_ = {};
}

void StockDialog::showGrid(ts2::ui::Screen& screen, Grid& grid) {
    for (const Cell& cell : grid.cells) {
        screen.remove(cell.window);
    }
    grid.cells.clear();
    const std::size_t size = grid.pageSize(), pages = (grid.goods.size() + size - 1) / size;
    grid.page = std::min(grid.page, pages == 0 ? 0 : pages - 1);
    const int area = screen.find(grid.window, kArea);
    const std::size_t first = grid.page * size, last = std::min(grid.goods.size(), first + size);
    for (std::size_t i = first; area >= 0 && i < last; ++i) {
        const int cell = screen.load(kScripts, kCell, 0, 0, grid.window);
        if (cell < 0) {
            break;
        }
        const int w = screen.width(cell), h = screen.height(cell);
        const int left = screen.x(area) + (screen.width(area) - static_cast<int>(grid.columns) * w) / 2;
        const int top = screen.y(area) + (screen.height(area) - static_cast<int>(grid.rows) * h) / 2;
        const std::size_t at = i - first;
        screen.move(cell, left + static_cast<int>(at % grid.columns) * w, top + static_cast<int>(at / grid.columns) * h);
        screen.setVisible(screen.find(cell, kCellPicture), false);
        screen.setChecked(screen.find(cell, kCellButton), grid.chosen == i);
        grid.cells.push_back({cell});
    }
    grid.bar.set(screen, static_cast<int>(pages), 1, static_cast<int>(grid.page));
}

void StockDialog::enableButtons(ts2::ui::Screen& screen) {
    const bool full = kind_ == Kind::Juicer && right_.goods.size() >= room_;
    screen.setEnabled(screen.find(root_, kToRight), left_.chosen && !full);
    screen.setEnabled(screen.find(root_, kToLeft), right_.chosen.has_value());
    screen.setEnabled(screen.find(root_, kOk), !(kind_ == Kind::TakeOut ? left_ : right_).goods.empty());
}

// The next one is chosen then, or the last one when none follows.
void StockDialog::move(ts2::ui::Screen& screen, Grid& from, Grid& to) {
    const std::size_t at = *from.chosen;
    to.goods.push_back(from.goods[at]);
    from.goods.erase(from.goods.begin() + static_cast<std::ptrdiff_t>(at));
    if (from.goods.empty()) {
        from.chosen.reset();
    } else {
        from.chosen = std::min(at, from.goods.size() - 1);
        from.page = *from.chosen / from.pageSize();
    }
    showGrid(screen, from);
    showGrid(screen, to);
    enableButtons(screen);
}

void StockDialog::updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::size_t)>& pictureOf) {
    for (Grid* grid : {&left_, &right_}) {
        const std::size_t first = grid->page * grid->pageSize();
        for (std::size_t i = 0; i < grid->cells.size(); ++i) {
            Cell& cell = grid->cells[i];
            const int window = cell.pictured ? -1 : screen.find(cell.window, kCellPicture);
            const ts2::tga::Pixels* picture = window >= 0 ? pictureOf(grid->goods[first + i]) : nullptr;
            if (picture != nullptr) {
                screen.setImage(window, *picture);
                screen.setVisible(window, true);
                cell.pictured = true;
            }
        }
    }
}

std::optional<StockDialog::Answer> StockDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        return Answer{id == kOk, (kind_ == Kind::TakeOut ? left_ : right_).goods};
    }
    if (id == kToRight && left_.chosen && !(kind_ == Kind::Juicer && right_.goods.size() >= room_)) {
        move(screen, left_, right_);
    } else if (id == kToLeft && right_.chosen) {
        move(screen, right_, left_);
    } else if (id == kCellButton) {
        // One is chosen in the two grids together.
        for (Grid* grid : {&left_, &right_}) {
            const auto cell = std::ranges::find(grid->cells, screen.parent(window), &Cell::window);
            grid->chosen.reset();
            if (cell != grid->cells.end()) {
                grid->chosen = grid->page * grid->pageSize() + static_cast<std::size_t>(cell - grid->cells.begin());
            }
            for (const Cell& other : grid->cells) {
                screen.setChecked(screen.find(other.window, kCellButton), cell != grid->cells.end() && other.window == cell->window);
            }
        }
        enableButtons(screen);
    }
    return std::nullopt;
}

bool StockDialog::mouseEvent(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    bool took = false;
    for (Grid* grid : {&left_, &right_}) {
        const bool held = grid->bar.holdsMouse();
        if (grid->bar.mouseEvent(screen, e, x, y, ts2::platform::ticksNs() / 1'000'000)) {
            grid->page = static_cast<std::size_t>(grid->bar.value());
            showGrid(screen, *grid);
        }
        took = took || held || grid->bar.holdsMouse();
    }
    return took;
}

void StockDialog::tick(ts2::ui::Screen& screen) {
    for (Grid* grid : {&left_, &right_}) {
        if (isOpen() && grid->bar.tick(screen, ts2::platform::ticksNs() / 1'000'000)) {
            grid->page = static_cast<std::size_t>(grid->bar.value());
            showGrid(screen, *grid);
        }
    }
}

} // namespace app
