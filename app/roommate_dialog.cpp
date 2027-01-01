#include "roommate_dialog.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"
#include "dialog_fills.hpp"
#include "names.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xC11F0006, kImages = 0x499DB772;
constexpr std::uint32_t kName = 0x1000, kJob = 0x1002, kList = 0x7000, kOk = 0xAAAA, kCancel = 0xBBBB;
constexpr std::uint32_t kPortraitFrame = 0x9000, kPortrait = 0x9002, kPortraitShape = 0xABBA7410;
constexpr std::array<std::uint32_t, RoommateDialog::kTraits.size()> kTraitBars{0x4BDEFF03, 0x4BDEFF00, 0x4BDEFF04, 0x4BDEFF02, 0x4BDEFF01};
// A skill's bar has the skill's person data field in its id.
constexpr std::uint32_t kSkillPanel = 0x50983300, kFirstSkillBar = 0x50983300, kSkillFill = 3, kSkillPicture = 0xAB201945;
constexpr int kSkillSteps = 10;
constexpr ListBoxRows::BarImages kBar{kImages, 0xA9591035, 0xA9591040};
// The names stand past a column for an icon that this list leaves empty.
constexpr int kRowHeight = 20, kRowTextX = 20;
constexpr std::uint32_t kFirstRowId = 0x00C58000;  // window id, leakcheck: ok
constexpr std::array<float, 4> kRowColor{5 / 255.0f, 6 / 255.0f, 113 / 255.0f, 1}, kPickedRowColor{0, 1, 0, 1};

} // namespace

bool RoommateDialog::open(ts2::ui::Screen& screen, int width, int height, std::vector<Candidate> candidates, Picture picture) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    candidates_ = std::move(candidates);
    picture_ = std::move(picture);
    std::ranges::stable_sort(candidates_, [](const Candidate& a, const Candidate& b) { return compareNames(a.name, b.name) < 0; });
    paintFills(screen, root_, kScripts, kScript);
    jobFormat_ = screen.text(screen.find(root_, kJob));
    for (std::size_t i = 0; i < traits_.size(); ++i) {
        traits_[i].attach(screen, screen.find(root_, kTraitBars[i]));
    }
    const int skills = screen.find(root_, kSkillPanel);
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        const int bar = screen.find(skills, kFirstSkillBar + static_cast<std::uint32_t>(kSkills[i]));
        skills_[i] = MeterBar(screen, screen.find(bar, kSkillFill), kSkillPicture, false);
    }
    const int list = screen.find(root_, kList);
    list_.attach(screen, list, kRowHeight, kBar);
    for (std::size_t i = 0; i < candidates_.size(); ++i) {
        ts2::ui::Window row{{{"iid", "IGZWinBtn"}, {"winflag_visible", "yes"}, {"id", std::format("0x{:08x}", kFirstRowId + i)},
                             {"area", std::format("(0,0,{},{})", list_.width(), kRowHeight)}, {"showcaption", "yes"}, {"font", "PhoneBooksListBox"},
                             {"colorfontnormal", "(5,6,113)"}, {"colorfonthilited", "(204,214,255)"}, {"gutters", std::format("({},0,0,0)", kRowTextX)},
                             {"align", "left"}},
                            {}};
        rows_.push_back(screen.addWindows({row}, 0, 0, list));
        screen.setText(rows_.back(), candidates_[i].name);
    }
    list_.setRows(rows_);
    showPicked(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void RoommateDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    screen.remove(root_);
    screen.setModal(modalBefore_);
    *this = {};
}

void RoommateDialog::showPicked(ts2::ui::Screen& screen) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        screen.setTextColor(rows_[i], i == picked_ ? kPickedRowColor : kRowColor);
    }
    const Candidate* picked = picked_ < candidates_.size() ? &candidates_[picked_] : nullptr;
    screen.setText(screen.find(root_, kName), picked != nullptr ? picked->name : std::string{});
    screen.setText(screen.find(root_, kJob), picked != nullptr ? ts2::content::formatted(jobFormat_, {picked->job}) : std::string{});
    for (std::size_t i = 0; i < traits_.size(); ++i) {
        traits_[i].show(picked != nullptr ? picked->traits[i] : 0, TraitSlider::kMost);
    }
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        skills_[i].show(picked != nullptr ? picked->skills[i] : 0, kSkillSteps);
    }
    showPortrait(screen);
}

void RoommateDialog::showPortrait(ts2::ui::Screen& screen) {
    portrait_ = picked_ < candidates_.size() ? picture_(candidates_[picked_].neighbor) : nullptr;
    const int frame = screen.find(root_, kPortraitFrame);
    screen.setVisible(frame, portrait_ != nullptr);
    if (portrait_ != nullptr) {
        const ts2::tga::Pixels shape = screen.data().image(kImages, kPortraitShape).value_or(ts2::tga::Pixels{});
        screen.setImage(screen.find(frame, kPortrait),
                        shape.width > 0 ? ts2::content::fadedToShape(ts2::content::scaled(*portrait_, shape.width, shape.height), shape) : *portrait_);
    }
}

void RoommateDialog::tick(ts2::ui::Screen& screen, std::uint64_t ms) {
    if (root_ < 0) {
        return;
    }
    list_.tick(ms);
    if (picked_ < candidates_.size() && picture_(candidates_[picked_].neighbor) != portrait_) {
        showPortrait(screen);
    }
}

bool RoommateDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::int16_t>& answer) {
    if (root_ < 0 || window < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kOk || id == kCancel) {
        answer = id == kOk && picked_ < candidates_.size() ? std::optional(candidates_[picked_].neighbor) : std::nullopt;
        return true;
    }
    if (const auto row = std::ranges::find(rows_, window); row != rows_.end()) {
        const auto index = static_cast<std::size_t>(row - rows_.begin());
        list_.playerPicked(index != picked_);
        picked_ = index;
        showPicked(screen);
    }
    return false;
}

bool RoommateDialog::event(ts2::ui::Screen& screen, const ts2::platform::Event& e, int x, int y) {
    using Type = ts2::platform::Event::Type;
    if (root_ < 0 || screen.find(root_, kList) < 0) {
        return false;
    }
    switch (e.type) {
    case Type::MouseDown: return e.button == ts2::platform::MouseButton::Left && list_.mouseDown(x, y, ts2::platform::ticksNs() / 1'000'000);
    case Type::MouseMotion: list_.mouseMove(x, y); return list_.holdsMouse();
    case Type::MouseUp: {
        const bool held = list_.holdsMouse();
        list_.mouseUp(x, y);
        return held;
    }
    case Type::MouseWheel: return e.wheel != 0 && list_.wheel(x, y, e.wheel < 0 ? -1 : 1);
    default: return false;
    }
}

} // namespace app
