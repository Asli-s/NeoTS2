#pragma once

#include "formats/tga.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

namespace ts2::content {

// How the live panel shows a college student's marks. Grades and class performance run 0..1000.

// The GPA range as Live text 0xC8 entry 0x22 gives it ("0,4"): the lowest and highest GPA and the
// GPA the passing grade gives. Without a third number the passing point is one below the range, so
// the GPA follows the grade in a straight line.
struct GpaRange {
    float min = 0, max = 4, pass = -1;
};
GpaRange gpaRange(std::string_view text);

// The GPA in tenths for the grade (person data 0x53), or none for "GPA -": a grade of 0 shows a GPA
// only when the Sim holds the GPA token. `passing` is the passing grade (MajorGlobals constant 0x2002
// entry 1).
std::optional<int> gpaTenths(int grade, bool hasToken, int passing, const GpaRange& range);

// The letter grade code of a value 0..1000: 13 (A+) down to 2 (D-) for the first of the 12 Letter
// Grade Values (MajorGlobals constant 0x2008) it reaches, 0 (F) below them all.
int letterGrade(int value, std::span<const std::int16_t> thresholds);
// The school text (Live text 0x8B, counted from 1) that names a letter grade code.
std::uint32_t letterGradeText(int code);

// The honors a final grade earns against the Honors constants (MajorGlobals 0x2004): 3 summa,
// 2 magna, 1 cum laude, 0 none.
int honors(int grade, std::span<const std::int16_t> thresholds);

// By the college flags (person data 0xAD). Honors don't show on one who dropped out or was expelled.
struct CollegeMarks {
    bool honors = false, expelled = false, droppedOut = false;
    bool operator==(const CollegeMarks&) const = default;
};
CollegeMarks collegeMarks(std::int16_t collegeFlags, int grade, std::span<const std::int16_t> honorsThresholds);

// How many skill gates of the class performance meter the Sim has opened, from the college flags
// (person data 0xAD bits 8 to 11, read in reverse): 1 to 16.
int gatesOpened(std::int16_t collegeFlags);
// The number of parts the class performance meter has this semester: one more than the first Skill
// Gate (major constants 0x1021 to 0x1029) at 1000, or 0 when none is.
int gateCount(std::span<const int> skillGates);

// A picture stretched to `width` x `height` in thirds: its corners kept, its edges and middle
// stretched, as the meters' edge pictures are drawn.
tga::Pixels thirdsStretched(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height);

// The college timer's tooltip (Live text 0xC8, counted from 1) for `hours` left: before the final
// exam or, after graduation, before the Sim leaves campus.
struct CollegeTimerText {
    std::uint32_t entry = 0;
    bool withHours = false;
};
CollegeTimerText collegeTimerText(int hours, bool graduated);

} // namespace ts2::content
