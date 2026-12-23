#include "major_popup.hpp"

namespace app {

namespace {

constexpr std::uint32_t kScript = 0x4906502F;
// In the skills and career script, the college page's major title and the anchor under it. The
// graduate page repeats both ids, and the popup takes the first, as the game does.
constexpr std::uint32_t kMajorTitle = 0x2EA70171, kAnchor = 0x2EA70186;
// The popup's windows: the name, the description, then everything below it (0xA3 to 0xB5), of which
// the six career icons and the four focused skill lines.
constexpr std::uint32_t kName = 0xA1, kDescription = 0xA2, kBelowFirst = 0xA3, kBelowLast = 0xB5;
constexpr std::uint32_t kFirstCareer = 0xA5, kFirstSkill = 0xB2;
constexpr int kCareers = 6, kSkills = 4;
// Live text table 0x88 names the skills: entry 1 cleaning, 2 cooking, 3 mechanical, 4 charisma,
// 5 body, 6 logic, 7 creativity.
constexpr std::uint32_t kLiveText = 0x7F96C284, kSkillNames = 0x88;

std::uint32_t skillEntry(int flag) {
    switch (flag) {
    case 0x01: return 2;
    case 0x02: return 3;
    case 0x04: return 4;
    case 0x08: return 5;
    case 0x10: return 6;
    case 0x20: return 7;
    case 0x40: return 1;
    default: return 0;
    }
}

} // namespace

std::string focusedSkillName(ts2::ui::Screen& screen, int flag) {
    const std::uint32_t entry = skillEntry(flag);
    return entry != 0 ? screen.data().text(kLiveText, kSkillNames << 16 | entry) : std::string();
}

void MajorPopup::attach(ts2::ui::Screen& screen, int content) {
    screen_ = &screen;
    popup_.attach(screen, content, kScript, kFirstSkill + kSkills - 1);
    popup_.setPlace(kMajorTitle, kAnchor);
}

void MajorPopup::update(const std::function<Content()>& make) {
    popup_.update([&](int popup) { return fill(popup, make()); });
}

// The description is made as high as its text and moves everything below it. A focused skill line
// with no skill hides, and the popup loses its height.
int MajorPopup::fill(int popup, const Content& content) {
    auto& s = *screen_;
    auto part = [&](std::uint32_t id) { return s.find(popup, id); };
    s.setText(part(kName), content.title);

    int shift = 0;
    if (const int description = part(kDescription); description >= 0) {
        if (!descriptionHeight_) {
            descriptionHeight_ = s.height(description);
        }
        s.setWrapped(description, true);
        s.setText(description, content.description);
        s.fitHeightToText(description);
        shift = s.height(description) - *descriptionHeight_;
    }
    for (std::uint32_t id = kBelowFirst; id <= kBelowLast; ++id) {
        if (const int w = part(id); w >= 0) {
            if (!placed_.contains(id)) {
                placed_[id] = s.y(w);
            }
            s.move(w, s.x(w), placed_[id] + shift);
        }
    }

    for (int i = 0; i < kCareers; ++i) {
        const int icon = part(kFirstCareer + static_cast<std::uint32_t>(i));
        if (icon < 0) {
            continue;
        }
        const bool shown = i < static_cast<int>(content.careers.size());
        s.setVisible(icon, shown);
        if (shown) {
            const Career& career = content.careers[static_cast<std::size_t>(i)];
            if (career.icon) {
                s.setImage(icon, *career.icon);
            }
            s.setTip(icon, career.name);
        }
    }

    int hidden = 0;
    for (int i = 0; i < kSkills; ++i) {
        const int line = part(kFirstSkill + static_cast<std::uint32_t>(i));
        if (line < 0) {
            continue;
        }
        const std::string name = i < static_cast<int>(content.skills.size()) ? focusedSkillName(s, content.skills[static_cast<std::size_t>(i)]) : std::string();
        s.setVisible(line, !name.empty());
        if (!name.empty()) {
            s.setText(line, name);
        } else {
            hidden += s.height(line);
        }
    }
    const int last = part(kFirstSkill + kSkills - 1);
    return last >= 0 ? s.y(last) + s.height(last) - hidden : 0;
}

} // namespace app
