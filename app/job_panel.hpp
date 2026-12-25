#pragma once

#include "badge_list.hpp"
#include "career_view.hpp"
#include "college_page.hpp"
#include "formats/tga.hpp"
#include "sim/code_source.hpp"
#include "ui/screen.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace app {

// The live panel's skills and career: the Sim's seven skills, and a page for its life stage
// (toddler, school, job or unemployed, college, retirement) with a performance bar.
class JobPanel : private CareerView {
public:
    // `content` is the loaded skills and career script's root window.
    void attach(ts2::ui::Screen& screen, int content);

    // Handles a click on the teen's or elder's school, job or retirement buttons. Returns whether it
    // was one.
    bool clicked(int window);

    // Shows the expanded background (wants open) or the minimized one.
    void setExpanded(bool expanded);

    // Shows a Sim from its person data, the Sim globals (the day of the week) and the game's objects
    // (career and school tables and strings).
    // The family friends a job's promotion counts: those the Sim has and those the next level needs.
    struct Friends {
        int have = 0, need = 0;
    };
    void show(std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, ts2::sim::CodeSource& code,
              const Friends& friends, const CollegePage::Sim& college);

    // Shows a Sim's badges on the talent badges page, with their pictures from `picture`.
    void showBadges(std::span<const std::int16_t> personData, const std::vector<ts2::sim::TalentBadge>& badges,
                    const BadgeList::Picture& picture);

    // The title of a Sim's job, empty without one.
    static std::string jobTitle(std::span<const std::int16_t> personData, ts2::sim::CodeSource& code);

private:
    void showSkillsPage(bool skills);
    void showSkills(std::span<const std::int16_t> personData);
    void showMarkers(std::span<const std::int16_t> personData, const ObjectData* career);
    // Each skill's marker on the pip the Sim's semester of `major` needs, all hidden for none.
    void showCollegeMarkers(std::span<const std::int16_t> personData, const ObjectData* major);
    void showSchool(int page, std::span<const std::int16_t> personData, std::span<const std::int16_t> globals, const ObjectData& school);

    struct Skill {
        int fill = -1, marker = -1;
        int pixels = -1;  // how much of the bar is shown
    };

    std::array<Skill, 7> skills_;
    int width_ = 0, height_ = 0;  // a skill bar's fill
    int rowWidth_ = 0;            // a skill row
    ts2::tga::Pixels picture_;
    int teenMode_ = 1, elderMode_ = 3;  // teen: 1 school, 2 job. Elder: 3 retired, 4 job
    BadgeList badges_;
    CollegePage college_;
};

} // namespace app
