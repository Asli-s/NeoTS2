#include "spellbook_dialog.hpp"

#include "content/ui_meters.hpp"
#include "dialog_fills.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xC11F0008, kImages = 0x499DB772;
constexpr std::uint32_t kAccept = 0xAAAA, kName = 0x1000, kPortraitFrame = 0x9000, kPortrait = 0x9002, kPortraitShape = 0xA9590995;
constexpr std::uint32_t kTabPanel = 0x30, kList = 0x7000, kNewSpellIcon = 0xC11F3016;
// The name has no id of its own.
constexpr std::uint32_t kEntryPanel = 0x40, kEntryName = 0, kEntryDescription = 1, kReagentsCaption = 5;
constexpr std::uint32_t kReagents = 0xECCDF759, kReagentCell = 0xFEED0001, kCellPictures[] = {1, 2}, kCellButton = 3, kCellCount = 0x2000;
constexpr std::uint32_t kSkillBar = 0x5098330A, kGoodBar = 0x1001, kEvilBar = 0x1002, kBarFill = 3;
constexpr std::uint32_t kSkillFill = 0xAB201945, kGoodFill = 0xC11F300A, kEvilFill = 0xC11F300B;
constexpr std::uint32_t kEvilMost = 0x0ABCDEF8, kGoodMost = 0x0ABCDEF9, kBalanced = 0x0ABCDEF0;
constexpr std::uint32_t kEmblems[] = {0xDEADBEEF, 0xDEBEEFAD, 0xBEEFDEAD};  // window ids by side, leakcheck: ok
constexpr std::uint32_t kFirstRow = 0x00C4C000;                             // window ids, leakcheck: ok
constexpr int kRowHeight = 20, kIconGutter = 5, kMostSkill = 1000, kSkillSteps = 10, kMostAlignment = 1000;
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

} // namespace

bool SpellbookDialog::open(ts2::ui::Screen& screen, int width, int height, Contents contents) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    contents_ = std::move(contents);
    portrayed_ = false;
    paintFills(screen, root_, kScripts, kScript);
    screen.setVisible(screen.find(root_, kPortraitFrame), false);
    reagents_.attach(screen, screen.find(root_, kReagents), kReagentCell, CellList::Place::TopLeft);
    showWitch(screen);
    showTab(screen, kGood);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void SpellbookDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    rows_.clear();
    wanted_.clear();
    list_ = {};
    contents_ = {};
}

void SpellbookDialog::showWitch(ts2::ui::Screen& screen) {
    screen.setText(screen.find(root_, kName), contents_.name);
    for (std::size_t i = 0; i < std::size(kEmblems); ++i) {
        screen.setVisible(screen.find(root_, kEmblems[i]), i == static_cast<std::size_t>(contents_.side));
    }
    const auto bar = [&](std::uint32_t meter, std::uint32_t picture, int most, bool fromRight) {
        const int window = screen.find(root_, meter);
        return MeterBar(screen, window >= 0 ? screen.find(window, kBarFill) : -1, picture, false, most, fromRight);
    };
    const int alignment = contents_.alignment;
    skill_ = bar(kSkillBar, kSkillFill, kMostSkill, false);
    skill_.show(contents_.skill, kSkillSteps);
    good_ = bar(kGoodBar, kGoodFill, kMostAlignment, false);
    good_.show(std::max(alignment, 0), kMostAlignment);
    evil_ = bar(kEvilBar, kEvilFill, kMostAlignment, true);
    evil_.show(std::max(-alignment, 0), kMostAlignment);
    screen.setVisible(screen.find(root_, kBalanced), contents_.balanced);
    screen.setVisible(screen.find(root_, kGoodMost), alignment >= kMostAlignment);
    screen.setVisible(screen.find(root_, kEvilMost), alignment <= -kMostAlignment);
}

void SpellbookDialog::showTab(ts2::ui::Screen& screen, Tab tab) {
    tab_ = tab;
    const int tabs = screen.find(root_, kTabPanel), list = screen.find(root_, kList);
    for (std::uint32_t i = 0; i < kTabs; ++i) {
        screen.setChecked(screen.find(tabs, i + 1), i == tab);
    }
    for (const int row : rows_) {
        screen.remove(row);
    }
    rows_.clear();
    const auto icon = screen.data().image(kImages, kNewSpellIcon);
    const int iconWidth = icon ? static_cast<int>(icon->width) : 0, iconHeight = icon ? static_cast<int>(icon->height) : 0;
    list_.attach(screen, list, kRowHeight, kBar);
    const auto& entries = contents_.tabs[tab];
    for (std::size_t i = 0; list >= 0 && i < entries.size(); ++i) {
        const int top = (kRowHeight - iconHeight) / 2;
        ts2::ui::Window mark{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"id", "0x1"},
                              {"area", std::format("(0,{},{},{})", top, iconWidth, top + iconHeight)}},
                             {}};
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRow + i)},
                             {"area", std::format("(0,0,{},{})", list_.width(), kRowHeight)}, {"showcaption", "yes"},
                             {"font", "PhoneBooksListBox"}, {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"},
                             {"gutters", std::format("({},0,0,0)", iconWidth + kIconGutter)}, {"align", "left"}},
                            {}};
        if (entries[i].fresh && icon) {
            row.children.push_back(std::move(mark));
        }
        const int made = screen.addWindows({row}, 0, 0, list);
        screen.setText(made, entries[i].name);
        if (entries[i].fresh && icon) {
            screen.setImage(screen.find(made, 1), *icon);
        }
        rows_.push_back(made);
    }
    list_.setRows(rows_);
    screen.setVisible(screen.find(root_, kEntryPanel), !entries.empty());
    screen.setVisible(screen.find(root_, kReagents), !entries.empty());
    pick(screen, 0);
}

void SpellbookDialog::pick(ts2::ui::Screen& screen, std::size_t entry) {
    picked_ = entry;
    const auto& entries = contents_.tabs[tab_];
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == picked_ ? kPickedRowColor : kRowColor);
    }
    if (picked_ < entries.size()) {
        const int panel = screen.find(root_, kEntryPanel);
        screen.setText(screen.find(panel, kEntryName), entries[picked_].name);
        screen.setText(screen.find(panel, kEntryDescription), entries[picked_].description);
        screen.setVisible(screen.find(panel, kReagentsCaption), tab_ != kCraftables);
    }
    reagents_.toFirstPage();
    showReagents(screen);
}

void SpellbookDialog::showReagents(ts2::ui::Screen& screen) {
    static const std::vector<Reagent> kNone;
    const auto& entries = contents_.tabs[tab_];
    const auto& needed = picked_ < entries.size() ? entries[picked_].reagents : kNone;
    wanted_.clear();
    reagents_.show(needed.size(), [&](int cell, std::size_t index) {
        const Reagent& reagent = needed[index];
        for (const std::uint32_t picture : kCellPictures) {
            const int window = screen.find(cell, picture);
            screen.setVisible(window, false);
            wanted_.push_back({window, reagent.guid});
        }
        screen.setTip(screen.find(cell, kCellButton), reagent.name);
        const int count = screen.find(cell, kCellCount);
        screen.setText(count, std::format("x{}", reagent.count));
        screen.setVisible(count, true);
    });
}

void SpellbookDialog::updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& simPicture,
                                     const std::function<const ts2::tga::Pixels*(std::uint32_t, std::uint32_t)>& objectPicture) {
    if (root_ < 0) {
        return;
    }
    if (const auto* picture = portrayed_ ? nullptr : simPicture(contents_.neighbor)) {
        portrayed_ = true;
        const auto shape = screen.data().image(kImages, kPortraitShape);
        screen.setImage(screen.find(root_, kPortrait),
                        shape ? ts2::content::fadedToShape(ts2::content::scaled(*picture, shape->width, shape->height), *shape) : *picture);
        screen.setVisible(screen.find(root_, kPortraitFrame), true);
    }
    std::erase_if(wanted_, [&](const Wanted& w) {
        const auto* picture = w.window >= 0 ? objectPicture(w.guid, static_cast<std::uint32_t>(screen.width(w.window))) : nullptr;
        if (picture != nullptr) {
            screen.setImage(w.window, *picture);
            screen.setVisible(w.window, true);
        }
        return picture != nullptr;
    });
}

bool SpellbookDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    if (reagents_.clicked(window)) {
        showReagents(screen);
        return false;
    }
    if (const auto row = std::ranges::find(rows_, window); row != rows_.end()) {
        const auto index = static_cast<std::size_t>(row - rows_.begin());
        list_.playerPicked(index != picked_);
        pick(screen, index);
        return false;
    }
    if (screen.parent(window) == screen.find(root_, kTabPanel)) {
        if (const std::uint32_t id = screen.id(window); id >= 1 && id <= kTabs) {
            showTab(screen, static_cast<Tab>(id - 1));
        }
        return false;
    }
    return window == screen.find(root_, kAccept);
}

} // namespace app
