#include "command_list.hpp"

#include "content/ui_text.hpp"

#include <format>

namespace app {

namespace {

constexpr ListBoxRows::BarImages kBar{0x499DB772, 0xA9591035, 0xA9591040};
constexpr std::uint32_t kFirstRowId = 0x00C30000;  // window id, leakcheck: ok

} // namespace

void CommandList::attach(ts2::ui::Screen& screen, int list, int emptyText, Look look) {
    screen_ = &screen;
    list_ = list;
    emptyText_ = emptyText;
    look_ = look;
    emptyFormat_ = emptyText >= 0 ? screen.text(emptyText) : std::string();
    rows_.clear();
    names_.clear();
    rowsList_.attach(screen, list, look.rowHeight, kBar);
}

void CommandList::show(const std::vector<std::string>& names, const std::string& petName) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    s.setVisible(list_, !names.empty());
    if (emptyText_ >= 0) {
        s.setVisible(emptyText_, names.empty());
        s.setText(emptyText_, ts2::content::formatted(emptyFormat_, {petName}));
    }
    if (names == names_ || list_ < 0) {
        return;
    }
    names_ = names;
    for (const int row : rows_) {
        s.remove(row);
    }
    rows_.clear();
    for (const std::string& name : names_) {
        const auto id = kFirstRowId + static_cast<std::uint32_t>(rows_.size());
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", id)},
                             {"area", std::format("(0,0,{},{})", rowsList_.width(), look_.rowHeight)}, {"showcaption", "yes"}, {"font", look_.font},
                             {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(5,6,113)"}, {"align", "left"}},
                            {}};
        const int made = s.addWindows({row}, 0, 0, list_);
        s.setText(made, name);
        rows_.push_back(made);
    }
    rowsList_.setRows(rows_);
}

} // namespace app
