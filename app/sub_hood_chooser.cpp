#include "sub_hood_chooser.hpp"

#include "content/ui_data.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <array>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kNeighborhoodText = 0x7F3A262A;
// The Sub-NBH Preview Constants Table's Script_<type>_<product> and TitleText_<type>_<product>.
struct Chooser {
    std::uint32_t type, script, title;
};
constexpr Chooser kChoosers[] = {
    {2, 0x49000017, 0x00C80004}, {3, 0xCAFE5050, 0x00CD0004}, {4, 0xABBA5050, 0x00D30017}, {5, 0xACDC5050, 0x00DD0003}};  // string ids, leakcheck: ok
constexpr std::uint32_t kList = 0x00002007, kPicture = 0x00002001, kDescription = 0x00002002, kTitle = 0x00002003, kPlay = 0x000000c2,
                        kClose = 0x000000c3;
// What the picture shows for a college without one.
constexpr std::uint32_t kNoPicture = 0xCCC30155;
// The list's rows and scroll bar, from the script's constants table. Where the game puts the text
// in a row is not known yet (UI-57).
constexpr int kRowHeight = 24, kRowTextX = 4;
constexpr ListBoxRows::BarImages kBar{kImages, 0xCCC30020, 0xCCC30015};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};
constexpr std::array<std::uint8_t, 4> kListColor{109, 165, 182, 255}, kPickedRowFill{80, 123, 143, 255};

ts2::tga::Pixels colorPixel(const std::array<std::uint8_t, 4>& c) {
    return {1, 1, {c[0], c[1], c[2], c[3]}};
}

} // namespace

bool SubHoodChooser::open(ts2::ui::Screen& screen, ts2::content::UiData& data, int parent, const std::string& hoodName, std::vector<Item> items,
                          std::uint32_t type) {
    close(screen);
    const auto chooser = std::ranges::find(kChoosers, type, &Chooser::type);
    if (items.empty() || chooser == std::end(kChoosers)) {
        return false;
    }
    root_ = screen.load(kScripts, chooser->script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    paintFills(screen, root_, kScripts, chooser->script);
    items_ = std::move(items);
    std::string title = data.text(kNeighborhoodText, chooser->title);
    if (const auto at = title.find("%s"); at != std::string::npos) {
        title.replace(at, 2, hoodName);
    }
    screen.setText(screen.find(root_, kTitle), title);
    const int list = screen.find(root_, kList);
    list_.attach(screen, list, kRowHeight, kBar);
    const int rowWidth = list_.width();
    // The list box paints its background in its normal colour.
    const ts2::ui::Window background{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", rowWidth, screen.height(list))}}, {}};
    const int fill = screen.addWindows({background}, 0, 0, list);
    screen.setImage(fill, colorPixel(kListColor));
    screen.setPassive(fill);
    std::vector<int> containers;
    for (const Item& item : items_) {
        const std::string area = std::format("(0,0,{},{})", rowWidth, kRowHeight);
        const ts2::ui::Window row{
            {{"iid", "IGZWinGen"}, {"winflag_visible", "yes"}, {"area", area}},
            {{{{"iid", "IGZWinBMP"}, {"winflag_visible", "no"}, {"area", area}}, {}},
             {{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"area", area}, {"showcaption", "yes"}, {"font", "0x6c17c8fd"},
               {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)}, {"align", "left"}},
              {}}}};
        const int made = screen.addWindows({row}, 0, 0, list);
        const auto parts = screen.children(made);
        rowMarks_.push_back(parts.at(0));
        rows_.push_back(parts.at(1));
        screen.setImage(parts.at(0), colorPixel(kPickedRowFill));
        screen.setText(parts.at(1), item.name);
        containers.push_back(made);
    }
    list_.setRows(containers);
    pick(screen, 0);
    const int x = parent >= 0 ? screen.x(parent) + (screen.width(parent) - screen.width(root_)) / 2 : 0;
    const int y = parent >= 0 ? screen.y(parent) + (screen.height(parent) - screen.height(root_)) / 2 : 0;
    screen.move(root_, x, y);
    modalBefore_ = screen.modal();
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

// Picking a row shows its college's picture, fitted to the picture's window, and its description
// from the top.
void SubHoodChooser::pick(ts2::ui::Screen& screen, std::size_t row) {
    if (row >= items_.size()) {
        return;
    }
    picked_ = row;
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == row ? kPickedRowColor : kRowColor);
        screen.setVisible(rowMarks_[i], i == row);
    }
    const int picture = screen.find(root_, kPicture);
    if (items_[row].picture) {
        screen.setImage(picture, *items_[row].picture);
    } else {
        screen.setImage(picture, kImages, kNoPicture);
    }
    screen.setVisible(picture, true);
    const int description = screen.find(root_, kDescription);
    screen.setText(description, items_[row].description);
    screen.setTopLine(description, 0);
}

void SubHoodChooser::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    items_.clear();
    rows_.clear();
    rowMarks_.clear();
    picked_ = 0;
}

SubHoodChooser::Answer SubHoodChooser::clicked(ts2::ui::Screen& screen, int window) {
    using Kind = Answer::Kind;
    if (window < 0 || root_ < 0) {
        return {};
    }
    const std::uint32_t id = screen.id(window);
    if (id == kClose && screen.parent(window) == root_) {
        return {Kind::Closed};
    }
    if (id == kPlay && screen.parent(window) == root_) {
        return {Kind::Play, picked_};
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (window == rows_[i]) {
            list_.playerPicked(i != picked_);
            pick(screen, i);
        }
    }
    return {};
}

SubHoodChooser::Answer SubHoodChooser::key(ts2::ui::Screen& screen, bool play) {
    if (root_ < 0) {
        return {};
    }
    return clicked(screen, screen.find(root_, play ? kPlay : kClose));
}

} // namespace app
