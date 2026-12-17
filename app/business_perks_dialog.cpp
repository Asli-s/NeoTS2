#include "business_perks_dialog.hpp"

#include "benefit_cell.hpp"
#include "content/ui_text.hpp"

#include <utility>

namespace app {

namespace {

namespace bp = ts2::sim::business_perks;

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xABBA4020, kCellScript = 0xABBA4023;
// The tracks' columns, the points left, whose points they are, Accept and Cancel.
constexpr std::uint32_t kFirstTrack = 0xAB01, kPoints = 0xAB07, kWhose = 0xA6006, kAccept = 0xA6002, kCancel = 0xA6003;
constexpr std::size_t kTracks = 5;
constexpr int kLevels = 5;

} // namespace

bool BusinessPerksDialog::open(ts2::ui::Screen& screen, int width, int height, bp::State state, bp::Tables tables, const std::string& name,
                               Looks looks) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    state_ = std::move(state);
    tables_ = std::move(tables);
    looks_ = std::move(looks);
    shape_ = benefitShape(screen);
    const int whose = screen.find(root_, kWhose);
    screen.setText(whose, ts2::content::formatted(screen.text(whose), {name}));
    for (std::size_t track = 0; track < kTracks; ++track) {
        const int column = screen.find(root_, kFirstTrack + static_cast<std::uint32_t>(track));
        int y = 0;
        for (int level = kLevels - 1; level >= 0 && column >= 0; --level) {
            const int cell = screen.load(kScripts, kCellScript, 0, y, column);
            if (cell < 0) {
                break;
            }
            y += screen.height(cell);
            cells_.push_back({cell, track, level});
        }
    }
    refresh(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    popup_.attach(screen);
    return true;
}

void BusinessPerksDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    popup_.remove(screen);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    cells_.clear();
    looks_ = {};
}

void BusinessPerksDialog::refresh(ts2::ui::Screen& screen) {
    for (const Cell& cell : cells_) {
        const int perk = bp::perkAt(tables_, cell.track, cell.level);
        showBenefitCell(screen, cell.window,
                        {bp::owned(state_, cell.track, cell.level), bp::chosen(state_, cell.track, cell.level),
                         bp::canChoose(state_, cell.track, cell.level), cell.level == 0, perk > 0 ? looks_.picture(perk) : nullptr},
                        shape_);
    }
    screen.setText(screen.find(root_, kPoints), std::to_string(state_.points));
}

void BusinessPerksDialog::mouseAt(ts2::ui::Screen& screen, int x, int y) {
    if (root_ < 0) {
        return;
    }
    int button = -1, perk = 0;
    for (const Cell& cell : cells_) {
        if (button = benefitButtonAt(screen, cell.window, x, y); button >= 0) {
            perk = bp::perkAt(tables_, cell.track, cell.level);
            break;
        }
    }
    if (button == popup_.button()) {
        return;
    }
    popup_.hide();
    if (button >= 0 && perk > 0) {
        popup_.show(screen, button, looks_.text(perk), looks_.picture(perk), shape_);
    }
}

bool BusinessPerksDialog::clicked(ts2::ui::Screen& screen, int window, bool& accepted) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept || id == kCancel) {
        accepted = id == kAccept;
        return true;
    }
    for (const Cell& cell : cells_) {
        if (window == screen.find(cell.window, BenefitCell::kChoiceButton) && bp::canChoose(state_, cell.track, cell.level)) {
            bp::choose(state_, cell.track, cell.level, !bp::chosen(state_, cell.track, cell.level));
            refresh(screen);
            break;
        }
    }
    return false;
}

} // namespace app
