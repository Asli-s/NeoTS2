#include "create_sim_tie_chooser.hpp"

#include "dialog_fills.hpp"

#include <algorithm>
#include <array>

namespace app {

namespace {

using ts2::sim::castie::Choice;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0x2C054EF3;
constexpr std::uint32_t kTitle = 0xECDDA449, kAccept = 0x1000, kCancel = 0x1001;
constexpr std::array<Choice, 5> kChoices{Choice::Roomie, Choice::Sibling, Choice::Spouse, Choice::ChildOf, Choice::ParentOf};

std::string filled(std::string text, const std::string& name) {
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, name);
    }
    return text;
}

} // namespace

bool CreateSimTieChooser::open(ts2::ui::Screen& screen, int over, const std::string& source, const std::string& target,
                               const std::vector<Choice>& offered, Choice preselected) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    paintFills(screen, root_, kScripts, kScript);
    if (const int title = screen.find(root_, kTitle); title >= 0) {
        screen.setText(title, filled(screen.text(title), source));
    }
    // The script holds one row. Each further one goes a row lower and makes the window as much taller.
    offered_.clear();
    int top = -1, rows = 0, frame = -1, rowHeight = 0;
    for (const Choice choice : kChoices) {
        const int button = screen.find(root_, static_cast<std::uint32_t>(choice));
        if (button < 0) {
            continue;
        }
        const bool shown = std::find(offered.begin(), offered.end(), choice) != offered.end();
        screen.setVisible(button, shown);
        if (!shown) {
            continue;
        }
        if (top < 0) {
            top = screen.y(button);
            frame = screen.parent(button);
            rowHeight = screen.height(button);
        }
        screen.setText(button, filled(screen.text(button), target));
        screen.move(button, screen.x(button), top + rows * rowHeight);
        offered_.push_back(choice);
        ++rows;
    }
    const int grow = std::max(rows - 1, 0) * rowHeight;
    screen.resize(root_, screen.width(root_), screen.height(root_) + grow);
    if (frame >= 0 && frame != root_) {
        screen.resize(frame, screen.width(frame), screen.height(frame) + grow);
    }
    for (const std::uint32_t id : {kAccept, kCancel}) {
        if (const int button = screen.find(root_, id); button >= 0) {
            screen.move(button, screen.x(button), screen.y(button) + grow);
        }
    }
    choose(screen, std::find(offered_.begin(), offered_.end(), preselected) != offered_.end() ? preselected : Choice::Roomie);
    modalBefore_ = screen.modal();
    const int overX = over >= 0 ? screen.x(over) : 0, overY = over >= 0 ? screen.y(over) : 0;
    const int overW = over >= 0 ? screen.width(over) : screen.width(root_), overH = over >= 0 ? screen.height(over) : screen.height(root_);
    screen.move(root_, overX + (overW - screen.width(root_)) / 2, overY + (overH - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void CreateSimTieChooser::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    offered_.clear();
    chosen_ = Choice::None;
}

void CreateSimTieChooser::choose(ts2::ui::Screen& screen, Choice choice) {
    chosen_ = choice;
    for (const Choice c : offered_) {
        screen.setChecked(screen.find(root_, static_cast<std::uint32_t>(c)), c == choice);
    }
}

std::optional<Choice> CreateSimTieChooser::clicked(ts2::ui::Screen& screen, int window) {
    int top = window;
    while (top >= 0 && top != root_) {
        top = screen.parent(top);
    }
    if (root_ < 0 || top != root_) {
        return std::nullopt;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept || id == kCancel) {
        return id == kAccept ? chosen_ : Choice::None;
    }
    if (const auto it = std::find(offered_.begin(), offered_.end(), static_cast<Choice>(id)); it != offered_.end()) {
        choose(screen, *it);
    }
    return std::nullopt;
}

} // namespace app
