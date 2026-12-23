#include "major_dialog.hpp"

#include "aspiration_panel.hpp"

#include <utility>

namespace app {

namespace {

constexpr std::uint32_t kScripts = 0xA99D8A11, kScript = 0xCC16A50A;
constexpr std::uint32_t kClip = 0xA000, kPanel = 0xB000, kTitle = 0xB001, kDescription = 0xB002, kFirstCareer = 0xB003, kFirstSkill = 0xBA06;
constexpr std::uint32_t kMajorButton = 0xC000;  // plus the major's ID
constexpr std::uint32_t kAccept = 0xD000, kCancel = 0x10000, kQuestion = 0xE000, kPortraitHolder = 0xF000, kPortraitShape = 0xA1220020;
constexpr std::size_t kCareers = 6, kSkills = 4;

} // namespace

bool MajorDialog::open(ts2::ui::Screen& screen, int width, int height, Inputs inputs) {
    close(screen);
    root_ = screen.load(kScripts, kScript, 0, 0);
    if (root_ < 0) {
        return false;
    }
    modalBefore_ = screen.modal();
    majors_ = std::move(inputs.majors);
    picked_ = shown_ = 0;
    for (int id = 1; id <= kMajors; ++id) {
        const Major& major = majors_[static_cast<std::size_t>(id - 1)];
        screen.setTip(screen.find(root_, kMajorButton + static_cast<std::uint32_t>(id)), major.name);
        if (major.guid != 0 && major.guid == inputs.major) {
            picked_ = id;
        }
    }
    screen.setText(screen.find(root_, kQuestion), inputs.question);
    showPortrait(screen, screen.find(root_, kPortraitHolder), kPortraitShape, inputs.portrait);
    panel_.attach(screen, root_, kClip, kPanel);
    check(screen);
    screen.move(root_, (width - screen.width(root_)) / 2, (height - screen.height(root_)) / 2);
    screen.raise(root_);
    screen.setModal(root_);
    return true;
}

void MajorDialog::close(ts2::ui::Screen& screen) {
    if (root_ < 0) {
        return;
    }
    panel_.detach();
    screen.remove(root_);
    screen.setModal(modalBefore_);
    root_ = modalBefore_ = -1;
    majors_ = {};
}

void MajorDialog::check(ts2::ui::Screen& screen) {
    for (int id = 1; id <= kMajors; ++id) {
        screen.setChecked(screen.find(root_, kMajorButton + static_cast<std::uint32_t>(id)), id == picked_);
    }
    screen.setEnabled(screen.find(root_, kAccept), picked_ != 0);
}

void MajorDialog::fill(ts2::ui::Screen& screen) {
    const auto& content = majors_[static_cast<std::size_t>(picked_ - 1)].content;
    const int panel = screen.find(root_, kPanel);
    screen.setText(screen.find(panel, kTitle), content.title);
    const int description = screen.find(panel, kDescription);
    screen.setWrapped(description, true);
    screen.setText(description, content.description);
    for (std::size_t i = 0; i < kCareers; ++i) {
        const int icon = screen.find(panel, kFirstCareer + static_cast<std::uint32_t>(i));
        const bool shown = i < content.careers.size();
        screen.setVisible(icon, shown);
        if (shown && icon >= 0) {
            if (content.careers[i].icon) {
                screen.setImage(icon, *content.careers[i].icon);
            }
            screen.setTip(icon, content.careers[i].name);
        }
    }
    for (std::size_t i = 0; i < kSkills; ++i) {
        const int line = screen.find(panel, kFirstSkill + static_cast<std::uint32_t>(i));
        const std::string name = i < content.skills.size() ? focusedSkillName(screen, content.skills[i]) : std::string();
        screen.setVisible(line, !name.empty());
        screen.setText(line, name);
    }
}

bool MajorDialog::clicked(ts2::ui::Screen& screen, int window, std::optional<std::uint32_t>& answer) {
    if (root_ < 0) {
        return false;
    }
    const std::uint32_t id = screen.id(window);
    if (id == kCancel || (id == kAccept && picked_ != 0)) {
        answer = id == kAccept ? std::optional(majors_[static_cast<std::size_t>(picked_ - 1)].guid) : std::nullopt;
        return true;
    }
    if (id <= kMajorButton || id > kMajorButton + kMajors) {
        return false;
    }
    const int major = static_cast<int>(id - kMajorButton);
    if (majors_[static_cast<std::size_t>(major - 1)].guid == 0) {
        return false;
    }
    // Clicking the picked major again slides its panel in or out.
    if (major == shown_) {
        panel_.toggle();
    } else {
        picked_ = shown_ = major;
        fill(screen);
        panel_.slideOut();
    }
    check(screen);
    return false;
}

void MajorDialog::tick(ts2::ui::Screen& screen) {
    if (root_ >= 0) {
        panel_.tick(screen);
    }
}

} // namespace app
