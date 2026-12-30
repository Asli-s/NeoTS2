#include "age_meter.hpp"

#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>
#include <string>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772;
constexpr std::uint32_t kAges = 0x2E9AF844;
// A button over the pictures that only carries the tooltip.
constexpr std::uint32_t kTooltip = 0xAD8A9F10;
// The tooltip texts: Live text table 0x83.
constexpr std::uint32_t kLiveText = 0x7F96C284;
// Toddler, child, teen, adult and elder, the adult and elder who left college, Servo, PlantSim toddler, adult and elder.
constexpr std::uint32_t kStageWindows[] = {0xAD8A9F0B, 0xAD8A9F0C, 0xAD8A9F0D, 0xAD8A9F0E, 0xAD8A9F0F, 0xAD8A9F1A,
                                           0xAD8A9F1B, 0xAD8A9F1C, 0xAD8A9F1D, 0xAD8A9F1E, 0xAD8A9F1F};
constexpr std::uint32_t kProgressBar = 1, kFill = 3;
// The stage figure's glow and the bar's, beside the bar (the bar's fill is also numbered 3).
constexpr std::uint32_t kGlow = 2, kBarGlow = 3;
constexpr std::uint32_t kFillPicture = 0x000B1180, kCollegeFillPicture = 0x000B1230;  // image ids, leakcheck: ok
constexpr std::uint32_t kHonorsMark = 0xB, kExpelledMark = 0xC, kDroppedOutMark = 0xD;
// The college timer: its container, the four years' windows and the one after graduation, and its
// tooltip button. A year holds its first and second semesters' bars, normal and on probation.
constexpr std::uint32_t kCollegeTimer = 0x2E9AF849, kFirstYear = 0xEE9AF901, kAfterGraduation = 0xEE9AF905, kCollegeTooltip = 0xEE9758C0;
constexpr std::uint32_t kFirstSemester = 0x101, kFirstOnProbation = 0x102, kSecondSemester = 0x201, kSecondOnProbation = 0x202;
constexpr std::uint32_t kVacation = 0x1320BD2F, kVacationBar = 0x1320BD2B, kVacationOverlay = 0x1320BD2C, kVacationTooltip = 0x1320BD3A;

} // namespace

void AgeMeter::attach(ts2::ui::Screen& screen, int panel) { attach(screen, panel, kStageWindows); }

void AgeMeter::attach(ts2::ui::Screen& screen, int panel, std::span<const std::uint32_t> stageWindows) {
    screen_ = &screen;
    const int ages = screen.find(panel, kAges);
    ages_ = ages;
    college_ = screen.find(panel, kCollegeTimer);
    collegeTip_ = screen.find(college_, kCollegeTooltip);
    collegeShown_.reset();
    vacation_ = screen.find(panel, kVacation);
    vacationShown_.reset();
    container_.reset();
    screen.setVisible(vacation_, false);
    tooltip_ = screen.find(ages, kTooltip);
    stages_.clear();
    for (const std::uint32_t id : stageWindows) {
        Stage stage;
        stage.window = screen.find(ages, id);
        stage.fill = screen.find(screen.find(stage.window, kProgressBar), kFill);
        stages_.emplace_back(id, stage);
        // The glows only play when the Sim ages, at 6 pm.
        if (stage.window >= 0) {
            for (const int part : screen.children(stage.window)) {
                if (screen.id(part) == kGlow || screen.id(part) == kBarGlow) {
                    screen.setVisible(part, false);
                }
            }
        }
    }
    fill_ = screen.data().image(kImages, kFillPicture).value_or(ts2::tga::Pixels{});
    collegeFill_ = screen.data().image(kImages, kCollegeFillPicture).value_or(ts2::tga::Pixels{});
    marks_.reset();
}

void AgeMeter::showMarks(const ts2::content::CollegeMarks& marks) {
    if (screen_ == nullptr || marks_ == marks) {
        return;
    }
    marks_ = marks;
    for (const auto& [id, stage] : stages_) {
        if (ts2::content::isCollegeAgeWindow(id) && stage.window >= 0) {
            screen_->setVisible(screen_->find(stage.window, kHonorsMark), marks.honors);
            screen_->setVisible(screen_->find(stage.window, kExpelledMark), marks.expelled);
            screen_->setVisible(screen_->find(stage.window, kDroppedOutMark), marks.droppedOut);
        }
    }
}

void AgeMeter::showStage(std::uint32_t stageWindow, int lived, int length, const ts2::content::AgeTip& tip) {
    if (screen_ == nullptr) {
        return;
    }
    showContainer(Container::Ages);
    if (tip != tip_) {
        tip_ = tip;
        const std::string text = tip.entry != 0 ? screen_->data().text(kLiveText, static_cast<std::uint32_t>(tip.table) << 16 | tip.entry) : std::string();
        screen_->setTip(tooltip_, ts2::content::formatted(text, {std::to_string(tip.days)}));
    }
    const ts2::tga::Pixels& bar = ts2::content::isCollegeAgeWindow(stageWindow) ? collegeFill_ : fill_;
    const std::uint32_t filled = ts2::content::barFill(lived, length, bar.width);
    if (stage_ == stageWindow && filled == filled_) {
        return;
    }
    int fill = -1;
    for (const auto& [id, stage] : stages_) {
        screen_->setVisible(stage.window, id == stageWindow);
        if (id == stageWindow) {
            fill = stage.fill;
        }
    }
    if (fill >= 0) {
        // The bar's fill is cut at the filled width.
        screen_->setVisible(fill, filled > 0);
        if (filled > 0) {
            screen_->setImage(fill, ts2::content::placed(bar, filled, bar.height, 0, 0));
            screen_->resize(fill, static_cast<int>(filled), static_cast<int>(bar.height));
        }
    }
    stage_ = stageWindow;
    filled_ = filled;
}

void AgeMeter::showContainer(Container container) {
    if (container_ == container) {
        return;
    }
    container_ = container;
    screen_->setVisible(ages_, container == Container::Ages);
    screen_->setVisible(college_, container == Container::College);
    screen_->setVisible(vacation_, container == Container::Vacation);
}

// A semester bar fills from the left, `value` of `length` hours.
void AgeMeter::setBar(int bar, int value, int length) {
    const int fill = screen_->find(bar, kFill);
    if (fill < 0) {
        return;
    }
    const int width = screen_->width(bar), height = screen_->height(fill);
    const int filled = length > 0 ? width * std::clamp(value, 0, length) / length : 0;
    screen_->setVisible(fill, filled > 0);
    if (filled > 0) {
        screen_->resize(fill, filled, height);
        screen_->setImagePart(fill, {0, 0, filled, height});
    }
}

void AgeMeter::showCollege(const College& college) {
    if (screen_ == nullptr || college_ < 0) {
        return;
    }
    showContainer(Container::College);
    if (collegeShown_ == college) {
        return;
    }
    collegeShown_ = college;
    for (int year = 1; year <= 4; ++year) {
        screen_->setVisible(screen_->find(college_, kFirstYear + static_cast<std::uint32_t>(year - 1)), year == college.year && !college.graduated);
    }
    const int after = screen_->find(college_, kAfterGraduation);
    screen_->setVisible(after, college.graduated);
    screen_->setTip(collegeTip_, college.tip);
    if (college.graduated) {
        const int length = college.stayHours;
        setBar(screen_->find(after, kFirstSemester), length - std::clamp(college.hoursLeft, 0, length), length);
        return;
    }
    // The current semester fills as its hours run out. The year's first semester shows full once
    // the second has begun, and the second empty until then. On probation the current semester's
    // bar takes the probation picture.
    const int year = screen_->find(college_, kFirstYear + static_cast<std::uint32_t>(std::clamp(college.year, 1, 4) - 1));
    const int length = college.semesterHours;
    const int gone = length - std::clamp(college.hoursLeft, 0, length);
    const bool first = (college.semester & 1) != 0;
    const bool firstProbation = college.probation && first, secondProbation = college.probation && !first;
    const int firstBar = screen_->find(year, firstProbation ? kFirstOnProbation : kFirstSemester);
    const int secondBar = screen_->find(year, secondProbation ? kSecondOnProbation : kSecondSemester);
    screen_->setVisible(screen_->find(year, kFirstOnProbation), firstProbation);
    screen_->setVisible(screen_->find(year, kFirstSemester), !firstProbation);
    screen_->setVisible(screen_->find(year, kSecondOnProbation), secondProbation);
    screen_->setVisible(screen_->find(year, kSecondSemester), !secondProbation);
    setBar(firstBar, first ? gone : length, length);
    setBar(secondBar, first ? 0 : gone, length);
}

void AgeMeter::showVacation(const ts2::sim::VacationDays& days, const std::string& tip) {
    if (screen_ == nullptr || vacation_ < 0) {
        return;
    }
    showContainer(Container::Vacation);
    if (vacationShown_ == days) {
        return;
    }
    vacationShown_ = days;
    const int bar = screen_->find(vacation_, kVacationBar);
    screen_->setVisible(bar, days.bar);
    screen_->setVisible(screen_->find(vacation_, kVacationOverlay), days.bar);
    if (days.bar) {
        setBar(bar, days.gone, days.length);
    }
    screen_->setTip(screen_->find(vacation_, kVacationTooltip), tip);
}

} // namespace app
