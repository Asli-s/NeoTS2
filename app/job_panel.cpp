#include "job_panel.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>
#include <optional>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;

// The skill rows (windows 0x4BDEFF01 on), the person data each shows and the career table of the
// skill each job level needs: cooking, mechanical, charisma, body, logic, creativity, cleaning.
constexpr std::uint32_t kFirstSkill = 0x4BDEFF01;
constexpr std::size_t kSkills[] = {0x0A, 0x0C, 0x0B, 0x11, 0x12, 0x0F, 0x09};
constexpr std::uint16_t kSkillNeeds[] = {0x1004, 0x1005, 0x1007, 0x1006, 0x1009, 0x1008, 0x100B};
// A major's table of the skill each semester needs, for each career table above. The game maps
// career table 0x100A to none, which no skill row uses.
constexpr std::uint16_t majorSkillNeeds(std::uint16_t careerTable) {
    switch (careerTable) {
    case 0x1004: return 0x1005;
    case 0x1005: return 0x1007;
    case 0x1006: return 0x100B;
    case 0x1007: return 0x1009;
    case 0x1008: return 0x100F;
    case 0x1009: return 0x100D;
    case 0x100B: return 0x1011;
    default: return 0;
    }
}
constexpr std::uint32_t kSkillFill = 3, kSkillMarker = 5;
constexpr std::uint32_t kSkillPicture = 0xAB201945;
constexpr int kSkillMax = 1000, kSkillSteps = 10;

// The pages: toddler, child, teen, adult (and elders without a pension), elder with a pension,
// unemployed, young adult in college and graduated. Then the performance bar and the friends a
// promotion needs.
constexpr std::uint32_t kToddlerPage = 0xA1, kChildPage = 0xA2, kTeenPage = 0xA3, kAdultPage = 0xA4, kElderPage = 0xA9;
constexpr std::uint32_t kUnemployedPage = 0xA5, kCollegePage = 0xAA, kGraduatePage = 0xAB;
constexpr std::uint32_t kFriends = 0xA8;
constexpr std::uint32_t kPages[] = {kToddlerPage, kChildPage, kTeenPage, kAdultPage, kElderPage, kUnemployedPage, kCollegePage, kGraduatePage};
// The teen's parts: school without a job, school, job, and the school and job buttons.
// The elder's parts: retired without a job, retired, job, and the retired and job buttons.
constexpr std::uint32_t kTeenParts[] = {0xB1, 0xB2, 0xB3, 0xB4, 0xB5};
constexpr std::uint32_t kElderParts[] = {0xC1, 0xC2, 0xC3, 0xC4, 0xC5};

// The skills page and the talent badges page, and the buttons that pick them.
constexpr std::uint32_t kSkillsPage = 0xA6, kBadgesPage = 0xAE, kSkillsButton = 0x506E0940, kBadgesButton = 0x506E0941;
// The badges page's texts for a Sim too young for badges and for one with none, and the script of a
// badge in its list.
constexpr std::uint32_t kTooYoungText = 0xF0AEAB42, kNoBadgesText = 0xF0AEAB43;
constexpr std::uint32_t kBadgeScript = 0xABBA4550;

// The backgrounds: expanded (wants open) and minimized, each with its skills tab.
constexpr std::uint32_t kExpanded[] = {0x8CB609AB, 0xD06E0E91, 0x306E0EF1};
constexpr std::uint32_t kMinimized[] = {0x8CB609AC, 0xD06E0E90, 0x306E0EF0};

// The button over a school's picture, whose tip names the school.
constexpr std::uint32_t kSchoolIconButton = 0x0DB4B9D7;
// The family friends: those the Sim has, and how many more the next level needs.
constexpr std::uint32_t kFriendsHave = 0x4C3CC65C, kFriendsNeed = 0x4C3CC65D;
// The picture of a career or school on the teen's and elder's school and job buttons.
constexpr std::uint32_t kButtonPicture = 2;
// School's windows.
constexpr std::uint32_t kSchoolName = 0x0DB4B9D5, kGrade = 0xEC2D3BBA, kSchoolHours = 0xAC2D3A85, kSchoolIcon = 0x0DB4B9D6;

// Person data.
constexpr std::size_t kJobLevel = 0x39, kLifeStage = 0x3A, kSpecies = 0xBA;
constexpr std::size_t kSchoolLow = 0x6B, kSchoolHigh = 0x6C;
constexpr std::size_t kJobPerformance = 0x3F, kGradePoints = 0x38, kPensionAmount = 0x7B;
constexpr std::size_t kInCollege = 0xAF, kCollegeFlags = 0xAD, kSemester = 0xAE, kMajorLow = 0xAA, kMajorHigh = 0xAB;
// Life stages.
constexpr std::int16_t kToddler = 2, kChild = 3, kTeen = 16, kAdult = 19, kElderAbove = 50;
// A career's number of levels.
constexpr std::uint16_t kLevels = 0x1019;
// Live text tables (1-based entries): job and school texts.
constexpr std::uint16_t kJobTexts = 0x89, kSchoolTexts = 0x8B;
constexpr std::size_t kSchoolHoursTip = 0x12;
// The family friends' texts and the performance bar's tips for a job and for school.
constexpr std::size_t kFriendsHaveText = 0x14, kFriendsNeedText = 0x15, kJobPerformanceTip = 0x16, kSchoolPerformanceTip = 3;

std::int16_t at(std::span<const std::int16_t> data, std::size_t index) { return index < data.size() ? data[index] : 0; }

std::uint32_t guid(std::span<const std::int16_t> data, std::size_t low, std::size_t high) {
    return static_cast<std::uint32_t>(static_cast<std::uint16_t>(at(data, high))) << 16 | static_cast<std::uint16_t>(at(data, low));
}

} // namespace

std::string JobPanel::jobTitle(std::span<const std::int16_t> personData, ts2::sim::CodeSource& code) {
    const ObjectData career = careerOf(personData, code);
    return career.text(0x93, career.titleLine(personData));
}

void JobPanel::attach(ts2::ui::Screen& screen, int content) {
    attachView(screen, content);
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        const int row = screen.find(content, kFirstSkill + static_cast<std::uint32_t>(i));
        skills_[i].fill = screen.find(row, kSkillFill);
        skills_[i].marker = screen.find(row, kSkillMarker);
        screen.setVisible(skills_[i].marker, false);
        rowWidth_ = row >= 0 ? screen.width(row) : rowWidth_;
    }
    width_ = skills_[0].fill >= 0 ? screen.width(skills_[0].fill) : 0;
    height_ = skills_[0].fill >= 0 ? screen.height(skills_[0].fill) : 0;
    picture_ = screen.data().image(kImages, kSkillPicture).value_or(ts2::tga::Pixels{});
    screen.setVisible(screen.find(content, kFriends), false);
    badges_.attach(screen, screen.find(content, kBadgesPage), kBadgeScript);
    showSkillsPage(true);
}

bool JobPanel::clicked(int window) {
    if (screen_ == nullptr) {
        return false;
    }
    const std::uint32_t id = screen_->id(window);
    const int parent = screen_->parent(window);
    if (parent == content_ && (id == kSkillsButton || id == kBadgesButton)) {
        showSkillsPage(id == kSkillsButton);
        return true;
    }
    if (parent == screen_->find(content_, kTeenPage) && (id == kTeenParts[3] || id == kTeenParts[4])) {
        teenMode_ = id == kTeenParts[3] ? 1 : 2;
        return true;
    }
    if (parent == screen_->find(content_, kElderPage) && (id == kElderParts[3] || id == kElderParts[4])) {
        elderMode_ = id == kElderParts[3] ? 3 : 4;
        return true;
    }
    return badges_.clicked(window);
}

void JobPanel::showBadges(std::span<const std::int16_t> personData, const std::vector<ts2::sim::TalentBadge>& badges,
                          const BadgeList::Picture& picture) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    const int page = s.find(content_, kBadgesPage);
    // Babies and toddlers get the text saying toddlers can't learn badges and no list.
    const bool tooYoung = at(personData, kLifeStage) < kChild;
    s.setVisible(s.find(page, kTooYoungText), tooYoung);
    s.setVisible(s.find(page, kNoBadgesText), !tooYoung && badges.empty());
    badges_.show(tooYoung ? std::vector<ts2::sim::TalentBadge>() : badges, picture);
}

void JobPanel::showSkillsPage(bool skills) {
    screen_->setVisible(screen_->find(content_, kSkillsPage), skills);
    screen_->setVisible(screen_->find(content_, kBadgesPage), !skills);
    screen_->setChecked(screen_->find(content_, kSkillsButton), skills);
    screen_->setChecked(screen_->find(content_, kBadgesButton), !skills);
}

void JobPanel::setExpanded(bool expanded) {
    if (screen_ == nullptr) {
        return;
    }
    for (std::size_t i = 0; i < std::size(kExpanded); ++i) {
        screen_->setVisible(screen_->find(content_, kExpanded[i]), expanded);
        screen_->setVisible(screen_->find(content_, kMinimized[i]), !expanded);
    }
}

void JobPanel::show(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code,
                    const Friends& friends, const CollegePage::Sim& college) {
    if (screen_ == nullptr) {
        return;
    }
    auto& s = *screen_;
    const bool person = at(personData, kSpecies) == 0;
    const std::int16_t stage = at(personData, kLifeStage);
    const bool toddler = person && stage == kToddler, child = person && stage >= kChild && stage < kTeen;
    const bool teen = person && stage >= kTeen && stage < kAdult, adult = person && stage >= kAdult && stage <= kElderAbove;
    const bool elder = person && stage > kElderAbove, youngAdult = adult && at(personData, kInCollege) != 0;
    const bool pension = elder && at(personData, kPensionAmount) >= 1;
    const bool graduated = (at(personData, kCollegeFlags) & 0x40) != 0;

    const ObjectData career = careerOf(personData, code), school{&code, code.objectType(guid(personData, kSchoolLow, kSchoolHigh))};
    const bool job = career.type != nullptr;

    // Adults and elders without a pension see the job page, or the unemployed one.
    const bool jobPage = (adult && !youngAdult) || (elder && !pension);
    std::uint32_t page = 0;
    if (toddler) page = kToddlerPage;
    else if (child) page = kChildPage;
    else if (teen) page = kTeenPage;
    else if (youngAdult) page = graduated ? kGraduatePage : kCollegePage;
    else if (jobPage) page = job ? kAdultPage : kUnemployedPage;
    else if (pension) page = kElderPage;
    for (const std::uint32_t p : kPages) {
        s.setVisible(s.find(content_, p), p == page);
    }

    // The performance bar shows a job's performance (-100..100) or the school grade (0..13).
    struct Performance {
        int value, min, max;
    };
    std::optional<Performance> performance;
    const ObjectData* markerCareer = nullptr;
    if (child) {
        showSchool(s.find(content_, kChildPage), personData, globals, school);
        performance = Performance{at(personData, kGradePoints), 0, 13};
    } else if (teen) {
        const int p = s.find(content_, kTeenPage);
        const bool atJob = job && teenMode_ == 2;
        s.setVisible(s.find(p, kTeenParts[0]), !job);
        s.setVisible(s.find(p, kTeenParts[1]), job && !atJob);
        s.setVisible(s.find(p, kTeenParts[2]), atJob);
        s.setVisible(s.find(p, kTeenParts[3]), job);
        s.setVisible(s.find(p, kTeenParts[4]), job);
        s.setChecked(s.find(p, kTeenParts[3]), !atJob);
        s.setChecked(s.find(p, kTeenParts[4]), atJob);
        if (job) {
            showIcon(s.find(p, kTeenParts[3]), school, kButtonPicture, false);
            showIcon(s.find(p, kTeenParts[4]), career, kButtonPicture, false);
        }
        if (atJob) {
            showJob(s.find(p, kTeenParts[2]), personData, globals, career);
            markerCareer = &career;
            performance = Performance{at(personData, kJobPerformance), -100, 100};
        } else {
            showSchool(s.find(p, job ? kTeenParts[1] : kTeenParts[0]), personData, globals, school);
            performance = Performance{at(personData, kGradePoints), 0, 13};
        }
    } else if (page == kAdultPage) {
        showJob(s.find(content_, kAdultPage), personData, globals, career);
        markerCareer = &career;
        performance = Performance{at(personData, kJobPerformance), -100, 100};
    } else if (page == kElderPage) {
        const int p = s.find(content_, kElderPage);
        const bool atJob = job && elderMode_ == 4;
        s.setVisible(s.find(p, kElderParts[0]), !job);
        s.setVisible(s.find(p, kElderParts[1]), job && !atJob);
        s.setVisible(s.find(p, kElderParts[2]), atJob);
        s.setVisible(s.find(p, kElderParts[3]), job);
        s.setVisible(s.find(p, kElderParts[4]), job);
        s.setChecked(s.find(p, kElderParts[3]), !atJob);
        s.setChecked(s.find(p, kElderParts[4]), atJob);
        if (job) {
            showIcon(s.find(p, kElderParts[4]), career, kButtonPicture, false);
        }
        if (atJob) {
            showJob(s.find(p, kElderParts[2]), personData, globals, career);
            markerCareer = &career;
            performance = Performance{at(personData, kJobPerformance), -100, 100};
        } else {
            showPension(s.find(p, job ? kElderParts[1] : kElderParts[0]), personData);
        }
    } else if (youngAdult) {
        college_.show(s, s.find(content_, page), personData, code, college);
    }

    s.setVisible(s.find(content_, kPerformance), performance.has_value());
    if (performance) {
        showPerformance(performance->value, performance->min, performance->max);
        // A job's bar runs from -100 and school's from 0, and each has its own tip.
        s.setTip(s.find(content_, kPerformance),
                 performance->min < 0 ? liveText(kJobTexts, kJobPerformanceTip) : liveText(kSchoolTexts, kSchoolPerformanceTip));
    }
    // A job shows the family friends while there is a level above: those the Sim has, and in brackets
    // how many more the next level needs.
    const bool friendsShown = markerCareer != nullptr && at(personData, kJobLevel) < markerCareer->value(kLevels, 0);
    s.setVisible(s.find(content_, kFriends), friendsShown);
    if (friendsShown) {
        const int holder = s.find(content_, kFriends);
        auto text = [&](std::uint32_t id, const std::string& value) {
            const int w = s.find(holder, id);
            if (w >= 0 && s.text(w) != value) {
                s.setText(w, value);
            }
        };
        text(kFriendsHave, ts2::content::formatted(liveText(kJobTexts, kFriendsHaveText), {std::to_string(friends.have)}));
        text(kFriendsNeed, ts2::content::formatted(liveText(kJobTexts, kFriendsNeedText),
                                                   {std::to_string(friends.need > friends.have ? friends.need - friends.have : 0)}));
    }
    // The game leaves the skills as they were for babies and animals.
    if (person && stage >= kToddler) {
        showSkills(personData);
        // A young adult in college with a major sees what the semester needs instead, until graduated.
        ObjectData major{&code, youngAdult ? code.objectType(guid(personData, kMajorLow, kMajorHigh)) : nullptr};
        if (major.type != nullptr) {
            showCollegeMarkers(personData, graduated ? nullptr : &major);
        } else {
            showMarkers(personData, markerCareer);
        }
    }
}

void JobPanel::showSkills(std::span<const std::int16_t> personData) {
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        Skill& skill = skills_[i];
        const int pixels = ts2::content::barPixels(at(personData, kSkills[i]), 0, kSkillMax, kSkillSteps, width_);
        if (skill.fill < 0 || pixels == skill.pixels) {
            continue;
        }
        skill.pixels = pixels;
        screen_->setVisible(skill.fill, pixels > 0);
        if (pixels > 0) {
            screen_->setImage(skill.fill, ts2::content::placed(picture_, static_cast<std::uint32_t>(pixels), static_cast<std::uint32_t>(height_), 0, 0));
            screen_->resize(skill.fill, pixels, height_);
        }
    }
}

void JobPanel::showMarkers(std::span<const std::int16_t> personData, const ObjectData* career) {
    // Each skill's marker sits on the pip the next job level needs.
    const int level = at(personData, kJobLevel);
    const bool next = career != nullptr && level < career->value(kLevels, 0);
    const int pip = rowWidth_ / kSkillSteps;
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        int x = -1;
        if (next) {
            const int needed = career->value(kSkillNeeds[i], static_cast<std::size_t>(level) + 1);
            x = (needed / (kSkillMax / kSkillSteps) - 1) * pip;
        }
        const bool shown = x >= 0 && x <= rowWidth_ - pip;
        screen_->setVisible(skills_[i].marker, shown);
        if (shown) {
            screen_->move(skills_[i].marker, x, screen_->y(skills_[i].marker));
        }
    }
}

void JobPanel::showCollegeMarkers(std::span<const std::int16_t> personData, const ObjectData* major) {
    const auto semester = static_cast<std::size_t>(std::clamp<int>(at(personData, kSemester), 1, 8));
    const int pip = rowWidth_ / kSkillSteps;
    for (std::size_t i = 0; i < skills_.size(); ++i) {
        int x = -1;
        if (major != nullptr) {
            const std::uint16_t table = majorSkillNeeds(kSkillNeeds[i]);
            const int needed = table != 0 ? major->value(table, semester) : 0;
            x = (needed / (kSkillMax / kSkillSteps) - 1) * pip;
        }
        const bool shown = x >= 0 && x <= rowWidth_ - pip;
        screen_->setVisible(skills_[i].marker, shown);
        if (shown) {
            screen_->move(skills_[i].marker, x, screen_->y(skills_[i].marker));
        }
    }
}

void JobPanel::showSchool(int page, std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, const ObjectData& school) {
    // Children read the school's first entries, teens the second.
    const std::size_t entry = at(personData, kLifeStage) >= kTeen ? 1 : 0;
    setText(page, kSchoolName, school.text(0x93, 0));
    showIcon(screen_->find(page, kSchoolIcon), school, kPagePicture);
    screen_->setTip(screen_->find(page, kSchoolIconButton), school.name());
    // Grades 1..13 are F up to A+ (entries 0x12 down to 6). Grade 0 counts as 1.
    const int grade = at(personData, kGradePoints);
    const std::size_t gradeText = grade <= 1 ? 0x12 : grade >= 13 ? 6 : static_cast<std::size_t>(0x13 - grade);
    setText(page, kGrade, liveText(kSchoolTexts, gradeText));
    showTimes(page, kSchoolHours, kSchoolHoursTip, school, entry, globals);
}

} // namespace app
