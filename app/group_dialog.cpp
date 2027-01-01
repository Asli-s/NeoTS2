#include "group_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "names.hpp"
#include "phone_book_dialog.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kImages = 0x499DB772;
constexpr std::uint32_t kManager = 0xCAFE0050, kPhoneBook = 0xCAFE0056, kNameScript = 0xCAFE0053;
constexpr std::uint32_t kKnownHeading = 0xD001, kGroupsHeading = 0xD002, kMembersHeading = 0xD003, kMost = 0xC000;
constexpr std::uint32_t kAdd = 0x2000, kRemove = 0x1000, kCreate = 0xF001, kDelete = 0xF002, kOk = 0xAAAA, kCancel = 0xBBBB;
constexpr std::uint32_t kPortraitFrame = 0x9000, kPortrait = 0x9002;
constexpr std::uint32_t kPortraitShape = 0xA9B30355, kPlumbob = 0xCCB00147;
constexpr std::uint32_t kNameEdit = 1, kNameOk = 0xA000, kNameCancel = 0xA001;
constexpr std::size_t kMostNameCharacters = 18;
constexpr std::array<std::uint32_t, 3> kLists{0x7000, 0x5000, 0x6000};
constexpr std::array<std::uint32_t, 3> kFirstRowIds{0x00C40000, 0x00C48000, 0x00C50000};  // window ids, leakcheck: ok
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
constexpr int kRowHeight = 20, kPictureRowHeight = 42, kPictureSide = 40, kMarkColumn = 15, kRowTextX = 4;
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};
constexpr std::uint32_t kYesButton = 2, kNoButton = 3;

} // namespace

bool GroupDialog::open(ts2::ui::Screen& screen, int width, int height, ts2::sim::SimGroups groups, Setup setup) {
    close(screen);
    const std::uint32_t script = setup.picks ? kPhoneBook : kManager;
    root_ = screen.load(kScripts, script, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    setup_ = std::move(setup);
    groups_.emplace(std::move(groups));
    std::ranges::stable_sort(setup_.sims, [](const Sim& a, const Sim& b) {
        const auto entry = [](const Sim& s) {
            PhoneBookDialog::Entry e;
            e.first = s.first;
            e.last = s.last;
            return e;
        };
        return PhoneBookDialog::compare(entry(a), entry(b), PhoneBookDialog::Sort::Name) < 0;
    });
    paintFills(screen, root_, kScripts, script);
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (const int list = screen.find(root_, kLists[i]); list >= 0) {
            rows_[i].list.attach(screen, list, setup_.picks && i == kMembers ? kPictureRowHeight : kRowHeight, kBar);
        }
    }
    screen.setText(screen.find(root_, kGroupsHeading), ts2::content::formatted(setup_.texts.groups, {setup_.asker.first}));
    if (!setup_.picks) {
        screen.setText(screen.find(root_, kKnownHeading), ts2::content::formatted(setup_.texts.known, {setup_.asker.first}));
        const int most = screen.find(root_, kMost);
        screen.setText(most, ts2::content::formatted(setup_.texts.most, {std::to_string(setup_.limit)}));
        screen.setVisible(most, !setup_.texts.most.empty());
    }
    pickFirstGroup(screen);
    offersFirst_ = !setup_.picks && names_.empty();
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void GroupDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    question_.close(screen);
    closeNameBox(screen);
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    rows_ = {};
    known_.clear();
    members_.clear();
    shown_.clear();
    names_.clear();
    group_.clear();
    groups_.reset();
    portrait_ = nullptr;
    asked_ = Asked::Nothing;
    offersFirst_ = false;
}

const GroupDialog::Sim* GroupDialog::sim(std::int32_t guid) const {
    if (static_cast<std::uint32_t>(guid) == setup_.asker.guid) {
        return &setup_.asker;
    }
    const auto it = std::ranges::find(setup_.sims, static_cast<std::uint32_t>(guid), &Sim::guid);
    return it != setup_.sims.end() ? &*it : nullptr;
}

std::size_t GroupDialog::playableMembers() const {
    const auto* members = groups_->members(group_);
    return members == nullptr ? 0 : static_cast<std::size_t>(std::ranges::count_if(*members, [&](std::int32_t guid) {
        const Sim* s = sim(guid);
        return s != nullptr && s->playable;
    }));
}

const GroupDialog::Sim* GroupDialog::pickedSim() const {
    if (rows_[kKnown].picked) {
        return known_[*rows_[kKnown].picked];
    }
    return rows_[kMembers].picked ? members_[*rows_[kMembers].picked] : nullptr;
}

// A plumbob before the name marks a playable Sim.
void GroupDialog::makeRows(ts2::ui::Screen& screen, List which, const std::vector<std::string>& names, const std::vector<const Sim*>& sims) {
    Rows& rows = rows_[which];
    for (const int window : rows.windows) {
        screen.remove(window);
    }
    rows.windows.clear();
    const int list = screen.find(root_, kLists[which]);
    if (list < 0) {
        return;
    }
    const bool pictures = setup_.picks && which == kMembers;
    const int height = pictures ? kPictureRowHeight : kRowHeight, markX = pictures ? kPictureSide : 0;
    auto mark = sims.empty() ? std::nullopt : screen.data().image(kImages, kPlumbob);
    if (mark) {
        // The picture holds a button's four states side by side. The first is shown.
        mark = ts2::content::placed(*mark, mark->width / 4, mark->height, 0, 0);
    }
    const auto addPicture = [&](int row, const ts2::tga::Pixels& picture, int x) {
        const int w = static_cast<int>(picture.width), h = static_cast<int>(picture.height), y = (height - h) / 2;
        const int window = screen.addWindows({{{{"iid", "IGZWinBMP"}, {"winflag_visible", "yes"}, {"area", std::format("(0,0,{},{})", w, h)}}, {}}},
                                             x, y, row);
        screen.setImage(window, picture);
        screen.setPassive(window);
    };
    for (std::size_t i = 0; i < names.size(); ++i) {
        const int textX = kRowTextX + (sims.empty() ? 0 : markX + kMarkColumn);
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowIds[which] + i)},
                             {"area", std::format("(0,0,{},{})", rows.list.width(), height)}, {"showcaption", "yes"},
                             {"font", "PhoneBooksListBox"}, {"colorfontnormal", "(5,6,113)"},
                             {"colorfonthilited", pictures ? "(5,6,113)" : "(204,214,255)"},
                             {"gutters", std::format("({},0,0,0)", textX)}, {"align", "left"}},
                            {}};
        const int made = screen.addWindows({row}, 0, 0, list);
        screen.setText(made, names[i]);
        if (mark && i < sims.size() && sims[i]->playable) {
            addPicture(made, *mark, markX);
        }
        const ts2::tga::Pixels* portrait = pictures && i < shown_.size() ? shown_[i] : nullptr;
        if (portrait != nullptr) {
            addPicture(made, ts2::content::scaled(*portrait, kPictureSide, kPictureSide), 0);
        }
        rows.windows.push_back(made);
    }
    rows.list.setRows(rows.windows);
}

void GroupDialog::showGroups(ts2::ui::Screen& screen) {
    names_ = groups_->namesWith(setup_.asker.guid);
    std::ranges::stable_sort(names_, [](const std::string& a, const std::string& b) { return compareNames(a, b) < 0; });
    makeRows(screen, kGroups, names_, {});
    const auto it = std::ranges::find(names_, group_);
    rows_[kGroups].picked = it != names_.end() ? std::optional(static_cast<std::size_t>(it - names_.begin())) : std::nullopt;
    if (rows_[kGroups].picked) {
        rows_[kGroups].list.showRow(static_cast<int>(*rows_[kGroups].picked));
    } else {
        group_.clear();
    }
    screen.setText(screen.find(root_, kMembersHeading),
                   group_.empty() ? ts2::content::formatted(setup_.texts.noGroups, {setup_.asker.first}) : ts2::content::formatted(setup_.texts.members, {group_}));
}

void GroupDialog::showSims(ts2::ui::Screen& screen) {
    const auto* members = groups_->members(group_);
    const auto isMember = [&](const Sim& s) { return members != nullptr && members->contains(static_cast<std::int32_t>(s.guid)); };
    known_.clear();
    members_.clear();
    const auto sort = [&](const Sim& s) {
        if (isMember(s)) {
            members_.push_back(&s);
        } else if (s.known) {
            known_.push_back(&s);
        }
    };
    sort(setup_.asker);
    std::ranges::for_each(setup_.sims, sort);
    rows_[kKnown].picked.reset();
    rows_[kMembers].picked.reset();
    shown_.clear();
    if (setup_.picks) {
        for (const Sim* s : members_) {
            shown_.push_back(setup_.picture(s->neighbor));
        }
    }
    const auto namesOf = [](const std::vector<const Sim*>& sims) {
        std::vector<std::string> names;
        for (const Sim* s : sims) {
            names.push_back(fullName(s->first, s->last));
        }
        return names;
    };
    makeRows(screen, kKnown, namesOf(known_), known_);
    makeRows(screen, kMembers, namesOf(members_), members_);
}

void GroupDialog::showPicked(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        for (std::size_t row = 0; row < rows_[i].windows.size(); ++row) {
            screen.setTextColor(rows_[i].windows[row], row == rows_[i].picked ? kPickedRowColor : kRowColor);
        }
    }
    if (setup_.picks) {
        return;
    }
    const auto* members = groups_->members(group_);
    const bool any = !names_.empty();
    screen.setEnabled(screen.find(root_, kAdd), any && rows_[kKnown].picked && members != nullptr && members->size() < static_cast<std::size_t>(std::max(setup_.limit, 0)));
    screen.setEnabled(screen.find(root_, kRemove), any && rows_[kMembers].picked);
    screen.setEnabled(screen.find(root_, kDelete), any);
    const Sim* chosen = pickedSim();
    portrait_ = chosen != nullptr ? setup_.picture(chosen->neighbor) : nullptr;
    const int frame = screen.find(root_, kPortraitFrame);
    screen.setVisible(frame, portrait_ != nullptr);
    if (portrait_ != nullptr) {
        const ts2::tga::Pixels shape = screen.data().image(kImages, kPortraitShape).value_or(ts2::tga::Pixels{});
        screen.setImage(screen.find(frame, kPortrait),
                        shape.width > 0 ? ts2::content::fadedToShape(ts2::content::scaled(*portrait_, shape.width, shape.height), shape) : *portrait_);
    }
}

void GroupDialog::pickGroup(ts2::ui::Screen& screen, const std::string& name) {
    group_ = name;
    showGroups(screen);
    showSims(screen);
    pickSim(screen, kMembers, 0);
}

void GroupDialog::pickFirstGroup(ts2::ui::Screen& screen) {
    const auto names = groups_->namesWith(setup_.asker.guid);
    pickGroup(screen, names.empty() ? std::string{} : names.front());
}

void GroupDialog::pickSim(ts2::ui::Screen& screen, List which, std::size_t row) {
    rows_[kKnown].picked.reset();
    rows_[kMembers].picked.reset();
    if (!setup_.picks) {
        if (rows_[which].windows.empty()) {
            which = which == kKnown ? kMembers : kKnown;
            row = 0;
        }
        if (!rows_[which].windows.empty()) {
            rows_[which].picked = std::min(row, rows_[which].windows.size() - 1);
            rows_[which].list.showRow(static_cast<int>(*rows_[which].picked));
        }
    }
    showPicked(screen);
}

// The row taking the moved Sim's place is picked next.
void GroupDialog::move(ts2::ui::Screen& screen, List from) {
    const auto row = rows_[from].picked;
    const Sim* moved = pickedSim();
    if (!row || moved == nullptr || group_.empty()) {
        return;
    }
    if (from == kKnown) {
        groups_->add(group_, moved->guid);
    } else {
        groups_->remove(group_, moved->guid);
    }
    showSims(screen);
    pickSim(screen, from, *row);
}

// The asker leaving asks first. The group goes with them when no other member is playable.
void GroupDialog::removePicked(ts2::ui::Screen& screen) {
    const Sim* chosen = rows_[kMembers].picked ? pickedSim() : nullptr;
    if (chosen == nullptr) {
        return;
    }
    if (chosen->guid != setup_.asker.guid) {
        move(screen, kMembers);
        return;
    }
    const std::string& name = chosen->first;
    ask(screen, Asked::RemoveSelf, group_,
        playableMembers() > 1 ? ts2::content::formatted(setup_.texts.removeSelf, {name, group_, group_})
                              : ts2::content::formatted(setup_.texts.removeLast, {name, group_, group_, name, group_}));
}

void GroupDialog::deleteGroup(ts2::ui::Screen& screen) {
    if (group_.empty()) {
        return;
    }
    if (playableMembers() > 1) {
        ask(screen, Asked::Delete, group_, ts2::content::formatted(setup_.texts.deleteShared, {group_, group_}));
    } else {
        groups_->erase(group_);
        pickFirstGroup(screen);
    }
}

void GroupDialog::ask(ts2::ui::Screen& screen, Asked what, const std::string& title, const std::string& text) {
    asked_ = what;
    if (what == Asked::Message) {
        question_.open(screen, screen.size()[0], screen.size()[1], title, text, {{kYesButton, setup_.texts.ok}});
    } else {
        question_.open(screen, screen.size()[0], screen.size()[1], title, text, {{kYesButton, setup_.texts.yes}, {kNoButton, setup_.texts.no}});
    }
}

void GroupDialog::openNameBox(ts2::ui::Screen& screen) {
    closeNameBox(screen);
    nameRoot_ = screen.load(kScripts, kNameScript, 0, 0);
    if (nameRoot_ < 0) {
        return;
    }
    nameModalBefore_ = screen.modal();
    paintFills(screen, nameRoot_, kScripts, kNameScript);
    screen.move(nameRoot_, (screen.size()[0] - screen.width(nameRoot_)) / 2, (screen.size()[1] - screen.height(nameRoot_)) / 2);
    screen.raise(nameRoot_);
    screen.setModalQuietly(nameRoot_);
    name_.attach(screen, screen.find(nameRoot_, kNameEdit), kMostNameCharacters, true);
    name_.setText(screen, setup_.texts.newName);
    name_.selectAll(screen);
}

void GroupDialog::closeNameBox(ts2::ui::Screen& screen) {
    if (nameRoot_ < 0) {
        return;
    }
    name_.unfocus(screen);
    screen.remove(nameRoot_);
    screen.setModal(nameModalBefore_);
    nameRoot_ = nameModalBefore_ = -1;
}

// A new group has the asker in it, and the first Sim who could join is picked.
void GroupDialog::acceptName(ts2::ui::Screen& screen) {
    const std::string name = name_.text();
    closeNameBox(screen);
    if (name.empty()) {
        return;
    }
    if (groups_->create(name, setup_.asker.guid)) {
        pickGroup(screen, name);
        pickSim(screen, kKnown, 0);
    } else {
        ask(screen, Asked::Message, {}, setup_.texts.nameUsed);
    }
}

GroupDialog::Answer GroupDialog::clicked(ts2::ui::Screen& screen, int window) {
    if (root_ < 0 || window < 0) {
        return Answer::None;
    }
    if (question_.isOpen()) {
        const auto button = question_.clicked(screen, window);
        if (button) {
            question_.close(screen);
            const Asked asked = std::exchange(asked_, Asked::Nothing);
            if (*button == kYesButton && (asked == Asked::Delete || (asked == Asked::RemoveSelf && playableMembers() < 2))) {
                groups_->erase(group_);
                pickFirstGroup(screen);
            } else if (*button == kYesButton && asked == Asked::RemoveSelf) {
                groups_->remove(group_, setup_.asker.guid);
                pickFirstGroup(screen);
            }
        }
        return Answer::None;
    }
    const std::uint32_t id = screen.id(window);
    if (nameRoot_ >= 0) {
        if (id == kNameOk) {
            acceptName(screen);
        } else if (id == kNameCancel) {
            closeNameBox(screen);
        }
        return Answer::None;
    }
    switch (id) {
    case kOk:     return Answer::Ok;
    case kCancel: return Answer::Cancel;
    case kAdd:    move(screen, kKnown); return Answer::None;
    case kRemove: removePicked(screen); return Answer::None;
    case kCreate: openNameBox(screen); return Answer::None;
    case kDelete: deleteGroup(screen); return Answer::None;
    default: break;
    }
    for (const List which : {kGroups, kKnown, kMembers}) {
        const auto& windows = rows_[which].windows;
        const auto row = std::ranges::find(windows, window);
        if (row == windows.end()) {
            continue;
        }
        const auto at = static_cast<std::size_t>(row - windows.begin());
        // Members show no pick in the window that only picks a group.
        rows_[which].list.playerPicked((which == kGroups || !setup_.picks) && rows_[which].picked != at);
        if (which == kGroups) {
            pickGroup(screen, std::string(names_[at]));
        } else {
            pickSim(screen, which, at);
        }
        break;
    }
    return Answer::None;
}

bool GroupDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    using ts2::platform::Key;
    if (root_ < 0 || question_.isOpen()) {
        return false;
    }
    const std::uint64_t ms = ts2::platform::ticksNs() / 1'000'000;
    const bool left = e.button == ts2::platform::MouseButton::Left;
    if (nameRoot_ >= 0) {
        switch (e.type) {
        case Type::MouseDown:   return left && name_.mouseDown(screen, x, y, ms, e.shift);
        case Type::MouseMotion: name_.mouseMove(screen, x, y); return name_.holdsMouse();
        case Type::MouseUp: {
            const bool held = name_.holdsMouse();
            name_.mouseUp(screen, x, y);
            return held;
        }
        case Type::Text: name_.type(screen, e.text); return true;
        case Type::KeyDown:
            if (e.key == Key::Return) {
                acceptName(screen);
            } else if (e.key == Key::Escape) {
                closeNameBox(screen);
            } else {
                name_.key(screen, e.key, e.shift, e.ctrl);
            }
            return true;
        default: return false;
        }
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        ListBoxRows& list = rows_[i].list;
        if (screen.find(root_, kLists[i]) < 0) {
            continue;
        }
        switch (e.type) {
        case Type::MouseDown:
            if (left && list.mouseDown(x, y, ms)) {
                return true;
            }
            break;
        case Type::MouseMotion: {
            const bool held = list.holdsMouse();
            list.mouseMove(x, y);
            if (held) {
                return true;
            }
            break;
        }
        case Type::MouseUp:
            if (list.holdsMouse()) {
                list.mouseUp(x, y);
                return true;
            }
            break;
        case Type::MouseWheel:
            if (e.wheel != 0 && list.wheel(x, y, e.wheel < 0 ? -1 : 1)) {
                return true;
            }
            break;
        default: break;
        }
    }
    return false;
}

void GroupDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ < 0) {
        return;
    }
    if (std::exchange(offersFirst_, false)) {
        openNameBox(screen);
    }
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (screen.find(root_, kLists[i]) >= 0) {
            rows_[i].list.tick(ms);
        }
    }
    if (const Sim* chosen = setup_.picks ? nullptr : pickedSim(); chosen != nullptr && setup_.picture(chosen->neighbor) != portrait_) {
        showPicked(screen);
    }
    const auto drawn = [&](std::size_t i) { return setup_.picture(members_[i]->neighbor) == shown_[i]; };
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        if (!drawn(i)) {
            showSims(screen);
            showPicked(screen);
            break;
        }
    }
}

} // namespace app
