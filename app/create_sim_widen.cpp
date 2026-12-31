#include "create_sim_widen.hpp"

#include <algorithm>
#include <cstdint>
#include <charconv>
#include <iterator>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace app {

namespace {

// The clothes page lays its items out on a plain window, not a script grid.
constexpr std::uint32_t kClothesGrid = 0x0BD73DA0;
constexpr std::uint32_t kCollectionTabs[] = {0x6CFD0000, 0x6CFD0001};
constexpr std::uint32_t kFirstHairColor = 0x8800, kLastHairColor = 0x8805;
// A child that ends this close to its parent's right edge, and starts in its left half, spans it.
constexpr int kSpanSlack = 64;
constexpr std::string_view kColumns = "Columns=", kPerPage = "PerPage=", kRows = "Rows=";
// A grid constant above this is broken and left as it is.
constexpr int kMostCount = 1000;

// The number at the start of `text`, or -1 when there is none or it is broken.
int count(std::string_view text) {
    int value = -1;
    const bool read = std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
    return read && value >= 0 && value <= kMostCount ? value : -1;
}

bool isGrid(const ts2::ui::Screen& screen, int window) {
    return screen.isGrid(window) || screen.id(window) == kClothesGrid;
}

bool spans(const ts2::ui::Screen& screen, int child, int parentWidth) {
    const int left = screen.x(child), width = screen.width(child);
    return left < parentWidth / 2 && left + width >= parentWidth - kSpanSlack && width >= parentWidth / 2;
}

bool isLabel(const ts2::ui::Screen& screen, int window) {
    return !screen.text(window).empty() && screen.imageSize(window)[0] == 0 && screen.children(window).empty() &&
           !isGrid(screen, window);
}

// A hair color's button, or the window that holds it with its picture.
bool isHairColor(const ts2::ui::Screen& screen, int window) {
    constexpr int kHolderBorder = 8;
    const auto named = [&](int w) { return screen.id(w) >= kFirstHairColor && screen.id(w) <= kLastHairColor; };
    const auto held = [&](int c) { return named(c) && screen.width(window) <= screen.width(c) + kHolderBorder; };
    return named(window) || std::ranges::any_of(screen.children(window), held);
}

} // namespace

void PageWidening::grow(ts2::ui::Screen& screen, int window, int by) {
    changes_.push_back({window, 0, 0, screen.width(window), screen.height(window), {}, Change::Kind::Size});
    screen.resize(window, screen.width(window) + by, screen.height(window));
}

void PageWidening::shift(ts2::ui::Screen& screen, int window, int by) {
    changes_.push_back({window, screen.x(window), screen.y(window), 0, 0, {}, Change::Kind::Place});
    screen.move(window, screen.x(window) + by, screen.y(window));
}

void PageWidening::setText(ts2::ui::Screen& screen, int window, const std::string& text) {
    changes_.push_back({window, 0, 0, 0, 0, screen.text(window), Change::Kind::Text});
    screen.setText(window, text);
}

void PageWidening::undo(ts2::ui::Screen& screen) {
    for (auto it = changes_.rbegin(); it != changes_.rend(); ++it) {
        switch (it->kind) {
        case Change::Kind::Size: screen.resize(it->window, it->w, it->h); break;
        case Change::Kind::Place: screen.move(it->window, it->x, it->y); break;
        case Change::Kind::Text: screen.setText(it->window, it->caption); break;
        }
    }
    changes_.clear();
}

void PageWidening::centreHairColors(ts2::ui::Screen& screen, int window) {
    std::vector<int> colors;
    std::ranges::copy_if(screen.children(window), std::back_inserter(colors), [&](int c) { return isHairColor(screen, c); });
    if (colors.empty()) {
        return;
    }
    int left = screen.x(colors.front()), right = left;
    for (const int color : colors) {
        left = std::min(left, screen.x(color));
        right = std::max(right, screen.x(color) + screen.width(color));
    }
    for (const int color : colors) {
        shift(screen, color, (screen.width(window) - left - right) / 2);
    }
}

void PageWidening::widen(ts2::ui::Screen& screen, int window, int by, int room, std::set<int>& widened) {
    const int width = std::min(screen.width(window), room);
    widened.insert(window);
    // A picture as wide as its window stretches its middle. The corners stay no taller than half
    // the picture, as its height doesn't change.
    if (const auto image = screen.imageSize(window); image[0] > 0 && std::abs(image[0] - screen.width(window)) <= 2) {
        screen.setImageMargin(window, std::max(1, std::min(image[0] / 3, image[1] / 2)));
    }
    grow(screen, window, by);
    const auto& children = screen.children(window);
    const bool laidOut = std::any_of(children.begin(), children.end(),
                                     [&](int c) { return spans(screen, c, width) && !isLabel(screen, c); });
    // What is beside the grid stays beside it.
    int leftPart = width / 4;
    for (const int child : children) {
        if (isGrid(screen, child) && spans(screen, child, width)) {
            leftPart = std::max(leftPart, screen.x(child));
        }
    }
    for (const int child : children) {
        if (widened.contains(child) || isHairColor(screen, child)) {
            continue;
        }
        const int centre = screen.x(child) + screen.width(child) / 2;
        if (std::ranges::find(kCollectionTabs, screen.id(child)) != std::end(kCollectionTabs)) {
            continue;
        }
        if (spans(screen, child, width)) {
            widen(screen, child, by, width - screen.x(child), widened);
        } else if (laidOut && centre < leftPart) {
            for (const int inner : screen.children(child)) {
                const int left = screen.x(child) + screen.x(inner), right = left + screen.width(inner);
                if (left < width / 2 && right >= width - kSpanSlack && screen.width(inner) >= width / 2) {
                    widen(screen, inner, by, screen.width(inner), widened);
                }
            }
        } else if (laidOut && centre > width * 3 / 4) {
            shift(screen, child, by);
        } else {
            shift(screen, child, by / 2);
        }
    }
    centreHairColors(screen, window);
}

namespace {

int findGrid(const ts2::ui::Screen& screen, int window) {
    if (isGrid(screen, window)) {
        return window;
    }
    for (const int child : screen.children(window)) {
        if (const int grid = findGrid(screen, child); grid >= 0) {
            return grid;
        }
    }
    return -1;
}

int gridOf(const ts2::ui::Screen& screen, int constant) {
    for (int w = screen.parent(constant); w >= 0; w = screen.parent(w)) {
        if (const int grid = findGrid(screen, w); grid >= 0) {
            return grid;
        }
    }
    return -1;
}

// The constant "<prefix><name>N" among a table's lines, or -1.
int tableValue(const ts2::ui::Screen& screen, int table, const std::string& prefix, std::string_view name, int& window) {
    const std::string key = prefix + std::string(name);
    for (const int line : screen.children(table)) {
        if (const std::string& text = screen.text(line); text.starts_with(key)) {
            window = line;
            return count(std::string_view(text).substr(key.size()));
        }
    }
    window = -1;
    return -1;
}

} // namespace

void PageWidening::addColumns(ts2::ui::Screen& screen, int window, int by, const std::set<int>& widened) {
    for (const int child : screen.children(window)) {
        addColumns(screen, child, by, widened);
    }
    const std::string text = screen.text(window);
    const auto at = text.find(kColumns);
    if (at == std::string::npos || text.find("Collections") != std::string::npos) {
        return;
    }
    const int columns = count(std::string_view(text).substr(at + kColumns.size()));
    const int grid = gridOf(screen, window);
    constexpr int kMostColumns = 64;
    if (columns <= 0 || columns > kMostColumns || !widened.contains(grid) || screen.width(grid) <= by) {
        return;
    }
    // A grid with more than one set of sizes, as the clothes page's, is measured and centred once.
    const auto [first, added] = gridWidths_.try_emplace(grid, screen.width(grid));
    const int cell = (first->second - by) / columns;
    if (cell <= 0) {
        return;
    }
    const int more = std::min(by / cell, kMostColumns - columns);
    if (added) {
        const int used = (columns + more) * cell;
        shift(screen, grid, (screen.width(grid) - used) / 2);
        grow(screen, grid, used - screen.width(grid));
    }
    if (more <= 0) {
        return;
    }
    const std::string prefix = text.substr(0, at);
    setText(screen, window, prefix + std::string(kColumns) + std::to_string(columns + more));
    const int table = screen.parent(window);
    int perPageLine = -1, rowsLine = -1;
    const int perPage = tableValue(screen, table, prefix, kPerPage, perPageLine);
    const int rows = tableValue(screen, table, prefix, kRows, rowsLine);
    if (perPageLine >= 0 && perPage > 0) {
        const int pageRows = rows > 0 ? rows : std::max(1, perPage / columns);
        setText(screen, perPageLine, prefix + std::string(kPerPage) + std::to_string(pageRows * (columns + more)));
    }
}

void PageWidening::widenPage(ts2::ui::Screen& screen, int page, int by, const std::set<int>& kept) {
    if (page < 0 || by <= 0) {
        return;
    }
    gridWidths_.clear();
    std::set<int> widened = kept;
    widen(screen, page, by, screen.width(page), widened);
    addColumns(screen, page, by, widened);
}

} // namespace app
