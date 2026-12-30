#pragma once

#include "content/college_marks.hpp"
#include "content/ui_meters.hpp"
#include "formats/tga.hpp"
#include "sim/vacation_days.hpp"
#include "ui/screen.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace app {

// The live panel's age display under the portrait: the picture of the selected Sim's life stage
// with a bar that fills as the stage goes by, and a tooltip with the days left.
class AgeMeter {
public:
    // `panel` is the loaded live panel script's root window.
    void attach(ts2::ui::Screen& screen, int panel);
    // The same for a panel with other stage pictures, `stageWindows` their ids in the ages container.
    void attach(ts2::ui::Screen& screen, int panel, std::span<const std::uint32_t> stageWindows);

    // `stageWindow` 0 shows no picture.
    void showStage(std::uint32_t stageWindow, int lived, int length, const ts2::content::AgeTip& tip);

    void showMarks(const ts2::content::CollegeMarks& marks);

    // A young adult with a major shows the college timer in place of the stage pictures: the year
    // with its two semesters' bars, or after graduation the time left on campus.
    struct College {
        int year = 1, semester = 1;  // 1..4 and 1..8
        int hoursLeft = 0;           // person data 0xAC, hours left in the semester or on campus
        bool graduated = false, probation = false;
        int semesterHours = 0, stayHours = 0;  // MajorGlobals constant 0x2002 entries 0 and 4
        std::string tip;
        bool operator==(const College&) const = default;
    };
    void showCollege(const College& college);

    void showVacation(const ts2::sim::VacationDays& days, const std::string& tip);

private:
    enum class Container { Ages, College, Vacation };
    struct Stage {
        int window = -1;
        int fill = -1;
    };

    void showContainer(Container container);
    void setBar(int bar, int value, int length);

    ts2::ui::Screen* screen_ = nullptr;
    int ages_ = -1, college_ = -1, collegeTip_ = -1, vacation_ = -1;
    std::optional<Container> container_;
    std::optional<ts2::sim::VacationDays> vacationShown_;
    std::optional<College> collegeShown_;
    std::vector<std::pair<std::uint32_t, Stage>> stages_;
    ts2::tga::Pixels fill_, collegeFill_;
    std::optional<ts2::content::CollegeMarks> marks_;
    int tooltip_ = -1;
    ts2::content::AgeTip tip_;
    std::optional<std::uint32_t> stage_;  // the stage window shown, none until set
    std::uint32_t filled_ = UINT32_MAX;
};

} // namespace app
