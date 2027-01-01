#include "text_list.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>

namespace app {

namespace {

constexpr int kRowHeight = 20, kRowTextX = 3;
constexpr std::uint32_t kFirstRowId = 0x00C60000;  // window id, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

} // namespace

void TextList::attach(ts2::ui::Screen& screen, int list) {
    list_ = list;
    rows_.clear();
    picked_ = -1;
    box_.attach(screen, list, kRowHeight, kBar);
}

void TextList::setRows(ts2::ui::Screen& screen, const std::vector<std::string>& texts) {
    for (const int row : rows_) {
        screen.remove(row);
    }
    rows_.clear();
    picked_ = -1;
    for (const std::string& text : texts) {
        rows_.push_back(makeRow(screen, text, rows_.size()));
    }
    box_.setRows(rows_);
}

void TextList::addRow(ts2::ui::Screen& screen, const std::string& text) {
    rows_.push_back(makeRow(screen, text, rows_.size()));
    box_.addRow(rows_.back());
}

int TextList::makeRow(ts2::ui::Screen& screen, const std::string& text, std::size_t place) {
    const ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowId + place)},
                               {"area", std::format("(0,0,{},{})", box_.width(), kRowHeight)}, {"showcaption", "yes"}, {"font", "0x8de3d64f"},
                               {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"},
                               {"gutters", std::format("({},0,0,0)", kRowTextX)}, {"align", "left"}},
                              {}};
    const int made = screen.addWindows({row}, 0, 0, list_);
    screen.setText(made, text);
    return made;
}

void TextList::pick(ts2::ui::Screen& screen, int row) {
    picked_ = row >= 0 && row < static_cast<int>(rows_.size()) ? row : -1;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], static_cast<int>(i) == picked_ ? kPickedRowColor : kRowColor);
    }
    if (picked_ >= 0) {
        box_.showRow(picked_);
    }
}

bool TextList::clicked(ts2::ui::Screen& screen, int window) {
    const auto found = std::ranges::find(rows_, window);
    if (window < 0 || found == rows_.end()) {
        return false;
    }
    const int row = static_cast<int>(found - rows_.begin());
    box_.playerPicked(row != picked_);
    pick(screen, row);
    return true;
}

} // namespace app
