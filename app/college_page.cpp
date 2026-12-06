#include "college_page.hpp"

#include "content/college_marks.hpp"
#include "content/ui_meters.hpp"
#include "content/ui_text.hpp"

#include <algorithm>

namespace app {

namespace {

constexpr std::uint32_t kImages = 0x499DB772, kLiveText = 0x7F96C284;
// Live text tables: job texts, school texts (the letter grades) and college texts.
constexpr std::uint16_t kJobTexts = 0x89, kSchoolTexts = 0x8B, kCollegeTexts = 0xC8;

// The page's windows.
constexpr std::uint32_t kInfo = 0x2EA70169, kMajorIcon = 0x2EA70170, kMajorTitle = 0x2EA70171, kSchoolYear = 0x2EA70172,
                        kGpa = 0x2EA70173, kClassTitle = 0x2EA70174, kClassHours = 0x2EA70175, kProbationBack = 0x2EA70176,
                        kProbation = 0x2EA70177, kLetterGrade = 0x2EA70178, kMeter = 0x2EA70180;
// The class performance meter's parts.
constexpr std::uint32_t kMeterBack = 0x2EA70181, kEmpty = 0x2EA70182, kFill = 0x2EA70183, kOverlay = 0x2EA70184, kDivider = 0x2EA70185,
                        kGlow = 0x2EA70187, kEmptyOther = 0x2EA70188, kOverlayOther = 0x2EA70189, kFillOther = 0x2EA7018A,
                        kPassLine = 0x2ECD4029;
constexpr std::uint32_t kFillPicture = 3;
// The fill's pictures for a performance at or below the passing grade and above it, and a gate's
// divider.
constexpr std::uint32_t kFailingImage = 0xAB201848, kPassingImage = 0xAB201850, kDividerImage = 0xAB201860;

// Person data.
constexpr std::size_t kPerformance = 0x04, kGrade = 0x53, kHoursLeft = 0xAC, kCollegeFlags = 0xAD, kSemester = 0xAE, kMajorLow = 0xAA,
                      kMajorHigh = 0xAB;
constexpr std::int16_t kProbationFlag = 0x20, kGraduatedFlag = 0x40;

// The majors' shared constants (MajorGlobals): class generals (entry 1 the passing grade), honors
// and letter grade values.
constexpr std::uint32_t kMajorGlobals = 0x7F17E3A4;
constexpr std::uint16_t kClassGenerals = 0x2002, kHonors = 0x2004, kLetterGrades = 0x2008;
// A major's constants by semester: class start hour, class hours, then the skill gates (0x1021 to
// 0x1029, the ceiling for n gates opened is 0x1020 + n) and its strings (class names).
constexpr std::uint16_t kStartHour = 0x1002, kClassLength = 0x1003, kGateTables = 0x1020, kClassNames = 0x93;
constexpr std::uint32_t kMajorPicture = 1, kMaxPictureSide = 256;

std::int16_t at(std::span<const std::int16_t> data, std::size_t index) { return index < data.size() ? data[index] : 0; }

int constant(ts2::sim::CodeSource& code, std::uint32_t group, std::uint16_t table, std::size_t index) {
    const auto* values = code.constants(group, table);
    return values && index < values->size() ? (*values)[index] : 0;
}

std::span<const std::int16_t> constants(ts2::sim::CodeSource& code, std::uint32_t group, std::uint16_t table) {
    const auto* values = code.constants(group, table);
    return values ? std::span<const std::int16_t>(*values) : std::span<const std::int16_t>{};
}

std::string text(ts2::ui::Screen& screen, std::uint16_t table, std::uint32_t entry) {
    return screen.data().text(kLiveText, static_cast<std::uint32_t>(table) << 16 | entry);
}

void setText(ts2::ui::Screen& screen, int parent, std::uint32_t id, const std::string& value) {
    const int window = screen.find(parent, id);
    if (window >= 0 && screen.text(window) != value) {
        screen.setText(window, value);
    }
}

void place(ts2::ui::Screen& screen, int window, int x, int y, int width, int height, bool shown) {
    if (window < 0) {
        return;
    }
    screen.move(window, x, y);
    screen.resize(window, width, height);
    screen.setVisible(window, shown);
}

} // namespace

void CollegePage::show(ts2::ui::Screen& s, int page, std::span<const std::int16_t> personData, ts2::sim::CodeSource& code, const Sim& sim) {
    const int info = s.find(page, kInfo);
    if (info < 0) {
        return;
    }
    const int semester = std::clamp<int>(at(personData, kSemester), 1, 8);
    const int year = (semester + 1) / 2;
    const std::int16_t flags = at(personData, kCollegeFlags);
    const bool graduated = (flags & kGraduatedFlag) != 0;
    const auto majorGuid = static_cast<std::uint32_t>(static_cast<std::uint16_t>(at(personData, kMajorHigh))) << 16 |
                           static_cast<std::uint16_t>(at(personData, kMajorLow));
    const ts2::sim::ObjectType* major = majorGuid != 0 ? code.objectType(majorGuid) : nullptr;
    const std::uint32_t group = major ? major->group : 0;
    const auto majorValue = [&](std::uint16_t table) { return major ? constant(code, group, table, static_cast<std::size_t>(semester)) : 0; };

    // The major's picture, hidden when it has none.
    const int icon = s.find(info, kMajorIcon);
    if (icon >= 0 && iconShown_ != group) {
        iconShown_ = group;
        auto picture = major ? code.image(group, kMajorPicture, kMaxPictureSide) : std::nullopt;
        s.setVisible(icon, picture.has_value());
        if (picture) {
            s.setImage(icon, std::move(*picture));
        }
    }
    std::string majorName;
    if (major) {
        const auto set = static_cast<std::uint16_t>(major->definition.field(ts2::objd::field::kCatalogStringsId));
        majorName = code.catalogString(group, set, 0).value_or("");
    }
    setText(s, info, kMajorTitle, ts2::content::formatted(text(s, kCollegeTexts, 0x16), {majorName}));

    // Freshman to Senior by year, or the graduation with its honors.
    std::string yearText;
    if (!graduated) {
        yearText = text(s, kCollegeTexts, year < 2 ? 1 : year == 2 ? 3 : year == 3 ? 5 : 7);
    } else if (const int h = ts2::content::honors(at(personData, kGrade), constants(code, kMajorGlobals, kHonors)); h == 0) {
        yearText = text(s, kCollegeTexts, 0x1A);
    } else {
        yearText = ts2::content::formatted(text(s, kCollegeTexts, 0x0E), {text(s, kCollegeTexts, static_cast<std::uint32_t>(0x0A + h))});
    }
    setText(s, info, kSchoolYear, yearText);

    const int passing = constant(code, kMajorGlobals, kClassGenerals, 1);
    const auto gpa = ts2::content::gpaTenths(at(personData, kGrade), sim.gpaToken, passing,
                                             ts2::content::gpaRange(text(s, kCollegeTexts, 0x22)));
    setText(s, info, kGpa,
            gpa ? ts2::content::formatted(text(s, kCollegeTexts, 9), {std::to_string(*gpa / 10), std::to_string(*gpa % 10)})
                : text(s, kCollegeTexts, 0x25));

    // A graduate's page shows only the major, year and GPA.
    for (const std::uint32_t id : {kClassTitle, kProbation, kProbationBack, kLetterGrade, kMeter}) {
        s.setVisible(s.find(info, id), !graduated);
    }
    s.setVisible(s.find(info, kClassHours), !graduated && !sim.finalText);
    if (graduated) {
        return;
    }

    // The class: its name from the major's strings (two a semester, the name first) and its hours.
    setText(s, info, kClassTitle, sim.finalText ? *sim.finalText : major ? code.string(group, kClassNames, static_cast<std::size_t>(2 * semester)).value_or("") : "");
    const int start = majorValue(kStartHour), end = start + majorValue(kClassLength);
    const std::string from = ts2::content::hourText(start), to = ts2::content::hourText(end);
    setText(s, info, kClassHours, ts2::content::formatted(text(s, kJobTexts, 0x0C), {from, to}));
    s.setTip(s.find(info, kClassHours), ts2::content::formatted(text(s, kCollegeTexts, 0x15), {from, to}));

    // Academic probation, its badge fitted to the text's button.
    const bool probation = (flags & kProbationFlag) != 0;
    const int badge = s.find(info, kProbation), back = s.find(info, kProbationBack);
    s.setVisible(badge, probation);
    s.setVisible(back, probation);
    if (probation && badge >= 0) {
        setText(s, info, kProbation, text(s, kCollegeTexts, 0x0A));
        const auto grade = ts2::content::letterGrade(passing, constants(code, kMajorGlobals, kLetterGrades));
        s.setTip(badge, ts2::content::formatted(text(s, kCollegeTexts, 0x19), {text(s, kSchoolTexts, ts2::content::letterGradeText(grade))}));
        if (back >= 0) {
            s.resize(back, s.width(badge), s.height(badge));
        }
    }
    setText(s, info, kLetterGrade,
            text(s, kSchoolTexts, ts2::content::letterGradeText(ts2::content::letterGrade(at(personData, kPerformance),
                                                                                           constants(code, kMajorGlobals, kLetterGrades)))));
    if (major) {
        showMeter(s, s.find(info, kMeter), personData, code, group);
    }
}

// The class performance meter: one part a skill gate, filled up to the gates the Sim has opened, and
// the performance shown against the ceiling those gates allow, failing below the passing line.
void CollegePage::showMeter(ts2::ui::Screen& s, int bar, std::span<const std::int16_t> personData, ts2::sim::CodeSource& code,
                            std::uint32_t majorGroup) {
    const int back = s.find(bar, kMeterBack);
    if (bar < 0 || back < 0) {
        return;
    }
    const int semester = std::clamp<int>(at(personData, kSemester), 1, 8);
    std::array<int, 9> gates{};
    for (std::size_t i = 0; i < gates.size(); ++i) {
        gates[i] = constant(code, majorGroup, static_cast<std::uint16_t>(kGateTables + 1 + i), static_cast<std::size_t>(semester));
    }
    const int opened = ts2::content::gatesOpened(at(personData, kCollegeFlags));
    const int count = ts2::content::gateCount(gates);
    const int ceiling = constant(code, majorGroup, static_cast<std::uint16_t>(kGateTables + opened), static_cast<std::size_t>(semester));
    const int performance = std::min<int>(at(personData, kPerformance), ceiling);
    // The game divides the meter by the gate count unguarded, so a major with no gate at 1000 leaves
    // it as it was.
    if (count == 0) {
        return;
    }
    const Meter now{opened, count, performance, ceiling};
    if (now == meter_) {
        return;
    }
    meter_ = now;
    const int shownGates = std::min(opened, count);
    const int height = s.height(back), width = s.width(back), left = s.x(back), top = s.y(back);
    const int segment = height / count, rest = height % count;
    const int reach = shownGates * segment + rest;
    const int reachTop = top + height - reach;
    for (const auto& [shown, hidden] : {std::pair{kOverlay, kOverlayOther}, std::pair{kEmpty, kEmptyOther}, std::pair{kFill, kFillOther}}) {
        place(s, s.find(bar, shown), left, reachTop, width, reach, true);
        place(s, s.find(bar, hidden), left, reachTop, width, reach, false);
    }
    // The fill picture is stretched over the reach, and the bar shows its bottom part.
    const int fill = s.find(s.find(bar, kFill), kFillPicture);
    const int filled = ceiling > 0 ? reach * std::clamp(performance, 0, ceiling) / ceiling : 0;
    const int passing = constant(code, kMajorGlobals, kClassGenerals, 1);
    if (fill >= 0) {
        s.setVisible(fill, filled > 0);
        const auto picture = s.data().image(kImages, performance <= passing ? kFailingImage : kPassingImage);
        if (filled > 0 && picture) {
            const auto stretched = ts2::content::thirdsStretched(*picture, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(reach));
            s.move(fill, 0, reach - filled);
            s.resize(fill, width, filled);
            s.setImage(fill, ts2::content::placed(stretched, static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(filled), 0, filled - reach));
        }
    }
    // The white line marks the passing grade.
    if (const int line = s.find(bar, kPassLine); line >= 0) {
        s.move(line, s.x(line), s.height(bar) * (1000 - passing) / 1000 - 2);
    }
    // A divider between each pair of gates.
    const int divider = s.find(bar, kDivider);
    const auto mark = s.data().image(kImages, kDividerImage);
    // A broken UI script's huge meter would ask for a picture too large to hold.
    const bool sized = width > 0 && height > 0 && static_cast<std::uint32_t>(width) <= ts2::tga::kMaxSide &&
                       static_cast<std::uint32_t>(height) <= ts2::tga::kMaxSide;
    if (divider >= 0 && mark && sized) {
        place(s, divider, left, top, width, height, true);
        ts2::tga::Pixels lines{static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height),
                               std::vector<std::uint8_t>(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4, 0)};
        for (int j = 1; j < count; ++j) {
            const auto one = ts2::content::placed(*mark, lines.width, lines.height, 0, j * segment - 1);
            for (std::size_t i = 0; i + 3 < one.rgba.size(); i += 4) {
                if (one.rgba[i + 3] != 0) {
                    std::copy(one.rgba.begin() + static_cast<std::ptrdiff_t>(i), one.rgba.begin() + static_cast<std::ptrdiff_t>(i + 4),
                              lines.rgba.begin() + static_cast<std::ptrdiff_t>(i));
                }
            }
        }
        s.setImage(divider, std::move(lines));
    }
    // The glow plays when a gate opens, which is not shown yet.
    s.setVisible(s.find(bar, kGlow), false);
}

} // namespace app
