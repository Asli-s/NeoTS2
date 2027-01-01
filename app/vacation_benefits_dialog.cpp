#include "vacation_benefits_dialog.hpp"

#include "benefit_cell.hpp"
#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xACDC6000, kCellScript = 0xACDC6001, kImages = 0x499DB772;
constexpr std::uint32_t kList = 0x5000, kCells = 0x1359B998, kPointsLeft = 0xAB07, kForEveryone = 0x2000, kAccept = 0xAAAA;
constexpr std::uint32_t kPortraitFrame = 0x9000, kPortrait = 0x9002, kPortraitShape = 0xA9590995;
constexpr std::uint32_t kFirstRowId = 0x00C38000;  // a window id, leakcheck: ok
constexpr int kRowHeight = 20, kRowTextX = 4, kCellsInRow = 3, kFirstCellX = -11, kCellOverlap = 12;
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

} // namespace

bool VacationBenefitsDialog::open(ts2::ui::Screen& screen, int width, int height, Texts texts, int points, std::vector<Traveller> travellers,
                                  PictureOf pictureOf) {
    close(screen);
    if (travellers.empty()) {
        return false;
    }
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    texts_ = std::move(texts);
    points_ = points;
    travellers_ = std::move(travellers);
    pictureOf_ = std::move(pictureOf);
    picked_ = 0;
    shape_ = benefitShape(screen);
    paintFills(screen, root_, kScripts, kScript);
    const int area = screen.find(root_, kCells);
    int x = kFirstCellX, y = 0;
    for (std::size_t i = 0; i < kBenefits; ++i) {
        const int cell = screen.load(kScripts, kCellScript, x, y, area);
        cells_[i] = cell;
        x += (cell >= 0 ? screen.width(cell) : 0) - kCellOverlap;
        if ((i + 1) % kCellsInRow == 0) {
            x = kFirstCellX;
            y += cell >= 0 ? screen.height(cell) : 0;
        }
    }
    const int list = screen.find(root_, kList);
    list_.attach(screen, list, kRowHeight, kBar);
    for (std::size_t i = 0; i < travellers_.size(); ++i) {
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowId + i)},
                             {"area", std::format("(0,0,{},{})", list_.width(), kRowHeight)}, {"showcaption", "yes"}, {"font", "PhoneBooksListBox"},
                             {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)},
                             {"align", "left"}},
                            {}};
        const int made = screen.addWindows({row}, 0, 0, list);
        screen.setText(made, travellers_[i].name);
        rows_.push_back(made);
    }
    list_.setRows(rows_);
    screen.setEnabled(screen.find(root_, kForEveryone), travellers_.size() > 1);
    refresh(screen);
    showPortrait(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    popup_.attach(screen);
    return true;
}

void VacationBenefitsDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    popup_.remove(screen);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    cells_ = {};
    travellers_.clear();
    rows_.clear();
    pictureOf_ = nullptr;
}

int VacationBenefitsDialog::pointsLeft(const Traveller& sim) const {
    return points_ - static_cast<int>(std::ranges::count(sim.chosen, true));
}

void VacationBenefitsDialog::refresh(ts2::ui::Screen& screen) {
    const Traveller& sim = travellers_[picked_];
    const int left = pointsLeft(sim);
    for (std::size_t i = 0; i < kBenefits; ++i) {
        if (cells_[i] >= 0) {
            showBenefitCell(screen, cells_[i], {false, sim.chosen[i], left > 0 || sim.chosen[i], true, pictureOf_ ? pictureOf_(i) : nullptr}, shape_);
        }
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == picked_ ? kPickedRowColor : kRowColor);
    }
    screen.setText(screen.find(root_, kPointsLeft), std::to_string(left));
    const bool ready = std::ranges::all_of(travellers_, [&](const Traveller& t) { return pointsLeft(t) <= 0; });
    const int accept = screen.find(root_, kAccept);
    screen.setEnabled(accept, ready);
    screen.setTip(accept, ready ? texts_.accept : texts_.notYet);
}

void VacationBenefitsDialog::showPortrait(ts2::ui::Screen& screen) {
    const ts2::tga::Pixels* picture = travellers_[picked_].picture;
    screen.setVisible(screen.find(root_, kPortraitFrame), picture != nullptr);
    if (picture != nullptr) {
        const ts2::tga::Pixels shape = screen.data().image(kImages, kPortraitShape).value_or(ts2::tga::Pixels{});
        screen.setImage(screen.find(root_, kPortrait),
                        shape.width > 0 ? ts2::content::fadedToShape(ts2::content::scaled(*picture, shape.width, shape.height), shape) : *picture);
    }
}

void VacationBenefitsDialog::updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& pictureOf) {
    if (root_ < 0) {
        return;
    }
    const ts2::tga::Pixels* before = travellers_[picked_].picture;
    for (Traveller& t : travellers_) {
        t.picture = pictureOf(t.neighbor);
    }
    if (travellers_[picked_].picture != before) {
        showPortrait(screen);
    }
}

void VacationBenefitsDialog::mouseAt(ts2::ui::Screen& screen, int x, int y) {
    if (root_ < 0) {
        return;
    }
    int button = -1;
    std::size_t benefit = 0;
    for (std::size_t i = 0; i < kBenefits && button < 0; ++i) {
        if (cells_[i] >= 0) {
            button = benefitButtonAt(screen, cells_[i], x, y);
            benefit = i;
        }
    }
    if (button == popup_.button()) {
        return;
    }
    popup_.hide();
    if (button >= 0) {
        popup_.show(screen, button, benefit < texts_.benefits.size() ? texts_.benefits[benefit] : std::string{},
                    pictureOf_ ? pictureOf_(benefit) : nullptr, shape_);
    }
}

bool VacationBenefitsDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kAccept) {
        return true;
    }
    if (id == kForEveryone) {
        const Chosen chosen = travellers_[picked_].chosen;
        for (Traveller& t : travellers_) {
            t.chosen = chosen;
        }
        refresh(screen);
        return false;
    }
    if (const auto row = std::ranges::find(rows_, window); row != rows_.end()) {
        const auto index = static_cast<std::size_t>(row - rows_.begin());
        list_.playerPicked(index != picked_);
        picked_ = index;
        refresh(screen);
        showPortrait(screen);
        return false;
    }
    Traveller& sim = travellers_[picked_];
    for (std::size_t i = 0; i < kBenefits; ++i) {
        if (cells_[i] >= 0 && window == screen.find(cells_[i], BenefitCell::kChoiceButton) && (sim.chosen[i] || pointsLeft(sim) > 0)) {
            sim.chosen[i] = !sim.chosen[i];
            refresh(screen);
            break;
        }
    }
    return false;
}

} // namespace app
