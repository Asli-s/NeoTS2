#include "sim_picker_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "names.hpp"

#include <algorithm>
#include <format>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kTitle = 0xD000, kAvailableHeading = 0xA000, kPickedHeading = 0xB000, kMost = 0xC000;
constexpr std::uint32_t kAdd = 0x2000, kRemove = 0x1000;
constexpr std::uint32_t kPortraitFrame = 0x9000;
constexpr std::uint32_t kSkillBar = 0xB09994C6, kSkillFill = 3, kSkillPicture = 0xAB201945;
constexpr int kMostSkill = 10;
constexpr std::array<std::uint32_t, 2> kLists{0x5000, 0x6000};
constexpr int kRowHeight = 20, kRowTextX = 4, kMarkColumn = 15;
constexpr std::array<std::uint32_t, 2> kFirstRowIds{0x00C30000, 0x00C38000};  // window ids, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

PhoneBookDialog::Sort sortOf(std::size_t button) {
    return button == 0 ? PhoneBookDialog::Sort::Name : button == 1 ? PhoneBookDialog::Sort::Relationship : PhoneBookDialog::Sort::Chemistry;
}

} // namespace

SimPickerDialog::Style SimPickerDialog::giveUpPets(std::map<std::int16_t, std::uint32_t> marks) {
    Style style;
    style.script = 0xFEED8000;
    style.sorts = {};
    style.ownTexts = true;
    style.endMarks = std::move(marks);
    style.ok = 0x11111111;
    style.cancel = 0x22222222;
    style.portrait = 1;
    style.needsPicked = true;
    style.firstAfterMove = true;
    return style;
}

std::uint32_t SimPickerDialog::petMark(int relationshipFlags, bool askerIsPet) {
    struct Mark {
        int flag;
        std::uint32_t picture;
    };
    const std::array<Mark, 8> marks{{{0x02, 0xA9590171},                               // love
                                     {0x01, 0xA9590166},                               // crush
                                     {0x400, 0xFEED7F00},                              // master
                                     {0x800, 0xFEED7F05},                              // mine
                                     {0x20, 0},                                        // best friend
                                     {0x10, askerIsPet ? 0xA9590161 : 0xFEED7F20},     // friend
                                     {0x200, 0xFEED7F15},                              // pack
                                     {0x80, 0xA9590157}}};                             // enemy
    const auto mark = std::ranges::find_if(marks, [&](const Mark& m) { return (relationshipFlags & m.flag) != 0; });
    return mark != marks.end() ? mark->picture : 0;
}

bool SimPickerDialog::open(ts2::ui::Screen& screen, int width, int height, const Texts& texts, int limit, std::vector<Entry> entries, Style style) {
    close(screen);
    style_ = std::move(style);
    root_ = screen.load(kScripts, style_.script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    limit_ = limit;
    paintFills(screen, root_, kScripts, style_.script);
    const auto set = [&](std::uint32_t id, const std::string& text) {
        if (!text.empty()) {
            screen.setText(screen.find(root_, id), text);
        }
    };
    set(kTitle, texts.title);
    set(kAvailableHeading, texts.available);
    set(kPickedHeading, texts.picked);
    if (!style_.ownTexts) {
        const int most = screen.find(root_, kMost);
        screen.setText(most, ts2::content::formatted(texts.most, {std::to_string(limit)}));
        screen.setVisible(most, !texts.most.empty());
    }
    for (std::size_t s = 0; s < side_.size(); ++s) {
        side_[s].list.attach(screen, screen.find(root_, kLists[s]), kRowHeight, kBar);
    }
    for (Entry& entry : entries) {
        side_[style_.starting.contains(entry.neighbor) ? 1 : 0].entries.push_back(std::move(entry));
    }
    skill_ = MeterBar(screen, style_.skills.empty() ? -1 : screen.find(screen.find(root_, kSkillBar), kSkillFill), kSkillPicture, false, kMostSkill);
    sortSide(screen, 0, style_.sort);
    sortSide(screen, 1, style_.sort);
    pick(screen, 0, side_[0].entries.empty() ? std::nullopt : std::optional<std::size_t>(0));
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void SimPickerDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = -1;
    modalBefore_ = -1;
    for (Side& side : side_) {
        side.entries.clear();
        side.rows.clear();
        side.picked.reset();
        side.sort = Sort::Name;
    }
}

void SimPickerDialog::makeRows(ts2::ui::Screen& screen, std::size_t s) {
    Side& side = side_[s];
    for (const int row : side.rows) {
        screen.remove(row);
    }
    side.rows.clear();
    const int list = screen.find(root_, kLists[s]);
    // The picture holds a button's four states side by side. The first is shown.
    auto mark = style_.mark != 0 ? screen.data().image(kImages, style_.mark) : std::nullopt;
    if (mark) {
        mark = ts2::content::placed(*mark, mark->width / 4, mark->height, 0, 0);
    }
    const int textX = style_.mark != 0 ? kMarkColumn + kRowTextX : kRowTextX;
    for (std::size_t i = 0; i < side.entries.size(); ++i) {
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowIds[s] + i)},
                             {"area", std::format("(0,0,{},{})", side.list.width(), kRowHeight)}, {"showcaption", "yes"},
                             {"font", "PhoneBooksListBox"}, {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"},
                             {"gutters", std::format("({},0,0,0)", textX)}, {"align", "left"}},
                            {}};
        const int made = screen.addWindows({row}, 0, 0, list);
        screen.setText(made, fullName(side.entries[i].first, side.entries[i].last));
        if (mark && style_.marked.contains(side.entries[i].neighbor)) {
            const int width = static_cast<int>(mark->width), height = static_cast<int>(mark->height), y = (kRowHeight - height) / 2;
            const int picture = screen.addWindows({{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", std::format("(0,{},{},{})", y, width, y + height)}}, {}}},
                                                  0, 0, made);
            screen.setImage(picture, *mark);
            screen.setPassive(picture);
        }
        if (style_.relationMarks) {
            PhoneBookDialog::addRowMarks(screen, made, side.entries[i], side.list.width() - 2 * kMarkColumn, side.list.width() - kMarkColumn);
        }
        if (const auto end = style_.endMarks.find(side.entries[i].neighbor); end != style_.endMarks.end() && end->second != 0) {
            PhoneBookDialog::addRowMark(screen, made, end->second, side.list.width() - kMarkColumn);
        }
        side.rows.push_back(made);
    }
    side.list.setRows(side.rows);
    if (style_.needsPicked) {
        screen.setEnabled(screen.find(root_, style_.ok), !side_[1].entries.empty());
    }
}

void SimPickerDialog::sortSide(ts2::ui::Screen& screen, std::size_t s, Sort sort) {
    Side& side = side_[s];
    side.sort = sort;
    const std::optional<std::int16_t> picked = side.picked ? std::optional(side.entries[*side.picked].neighbor) : std::nullopt;
    std::stable_sort(side.entries.begin(), side.entries.end(),
                     [&](const Entry& a, const Entry& b) { return PhoneBookDialog::compare(a, b, sort) < 0; });
    if (picked) {
        const auto it = std::ranges::find_if(side.entries, [&](const Entry& e) { return e.neighbor == *picked; });
        side.picked = static_cast<std::size_t>(it - side.entries.begin());
    }
    makeRows(screen, s);
    for (std::size_t b = 0; b < style_.sorts[s].size(); ++b) {
        if (style_.sorts[s][b] != 0) {
            screen.setChecked(screen.find(root_, style_.sorts[s][b]), sortOf(b) == sort);
        }
    }
    showPicked(screen);
}

bool SimPickerDialog::hasRoom() const {
    return limit_ <= 0 || side_[1].entries.size() < static_cast<std::size_t>(limit_);
}

void SimPickerDialog::pick(ts2::ui::Screen& screen, std::size_t s, std::optional<std::size_t> row) {
    side_[s].picked = row;
    side_[1 - s].picked.reset();
    screen.setEnabled(screen.find(root_, kAdd), side_[0].picked.has_value() && hasRoom());
    screen.setEnabled(screen.find(root_, kRemove), side_[1].picked.has_value());
    if (row) {
        side_[s].list.showRow(static_cast<int>(*row));
    }
    showPicked(screen);
}

// The row taking the moved Sim's place is picked, or the other list's first row when the list is
// left empty.
void SimPickerDialog::move(ts2::ui::Screen& screen, std::size_t from) {
    Side& side = side_[from];
    if (!side.picked || (from == 0 && !hasRoom())) {
        return;
    }
    const std::size_t at = *side.picked;
    side_[1 - from].entries.push_back(std::move(side.entries[at]));
    side.entries.erase(side.entries.begin() + static_cast<std::ptrdiff_t>(at));
    side.picked.reset();
    makeRows(screen, from);
    sortSide(screen, 1 - from, side_[1 - from].sort);
    if (!side.entries.empty()) {
        pick(screen, from, style_.firstAfterMove ? 0 : std::min(at, side.entries.size() - 1));
    } else {
        pick(screen, 1 - from, side_[1 - from].entries.empty() ? std::nullopt : std::optional<std::size_t>(0));
    }
}

void SimPickerDialog::showPicked(ts2::ui::Screen& screen) {
    const Entry* shown = nullptr;
    for (const Side& side : side_) {
        for (std::size_t i = 0; i < side.rows.size(); ++i) {
            screen.setTextColor(side.rows[i], i == side.picked ? kPickedRowColor : kRowColor);
        }
        if (side.picked) {
            shown = &side.entries[*side.picked];
        }
    }
    if (shown != nullptr && style_.skills.contains(shown->neighbor)) {
        skill_.show(style_.skills.at(shown->neighbor), kMostSkill);
    }
    const int frame = screen.find(root_, kPortraitFrame);
    screen.setVisible(frame, shown != nullptr && shown->picture != nullptr);
    if (shown != nullptr && shown->picture != nullptr) {
        const ts2::tga::Pixels shape = screen.data().image(kImages, style_.portraitShape).value_or(ts2::tga::Pixels{});
        const ts2::tga::Pixels& picture = *shown->picture;
        screen.setImage(screen.find(frame, style_.portrait),
                        shape.width > 0 ? ts2::content::fadedToShape(ts2::content::scaled(picture, shape.width, shape.height), shape) : picture);
    }
}

const SimPickerDialog::Entry* SimPickerDialog::chosen() const {
    for (const Side& side : side_) {
        if (side.picked) {
            return &side.entries[*side.picked];
        }
    }
    return nullptr;
}

std::vector<std::int16_t> SimPickerDialog::picked() const {
    std::vector<std::int16_t> out;
    for (const Entry& e : side_[1].entries) {
        out.push_back(e.neighbor);
    }
    return out;
}

void SimPickerDialog::updatePictures(ts2::ui::Screen& screen, const std::function<const ts2::tga::Pixels*(std::int16_t)>& pictureOf) {
    if (root_ < 0) {
        return;
    }
    bool changed = false;
    for (Side& side : side_) {
        for (Entry& e : side.entries) {
            const ts2::tga::Pixels* picture = pictureOf(e.neighbor);
            changed = changed || picture != e.picture;
            e.picture = picture;
        }
    }
    if (changed) {
        showPicked(screen);
    }
}

bool SimPickerDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::vector<std::int16_t>>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == style_.ok) {
        answer = picked();
        return true;
    }
    if (id == style_.cancel) {
        answer.reset();
        return true;
    }
    if (id == kAdd || id == kRemove) {
        move(screen, id == kAdd ? 0 : 1);
        return false;
    }
    for (std::size_t s = 0; s < side_.size(); ++s) {
        for (std::size_t b = 0; b < style_.sorts[s].size(); ++b) {
            if (id != 0 && id == style_.sorts[s][b]) {
                sortSide(screen, s, sortOf(b));
                return false;
            }
        }
        const auto row = std::ranges::find(side_[s].rows, window);
        if (row != side_[s].rows.end()) {
            const auto index = static_cast<std::size_t>(row - side_[s].rows.begin());
            side_[s].list.playerPicked(index != side_[s].picked);
            pick(screen, s, index);
            return false;
        }
    }
    return false;
}

} // namespace app
