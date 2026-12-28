#include "content/college_marks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace ts2::content {

namespace {

float number(std::string_view text) { return static_cast<float>(std::atof(std::string(text).c_str())); }

// A number cut to 16 bits as the game keeps it. A broken range text can give a number no integer
// holds, which is taken as 0 so the conversion stays defined.
int asShort(double value) {
    if (!(value > -2147483648.0 && value < 2147483648.0)) {
        return 0;
    }
    return static_cast<std::int16_t>(static_cast<std::int32_t>(value));
}

// The source column (or row) a stretched picture takes for `at` of `size`, keeping `corner` at
// each end.
std::uint32_t thirdsSource(std::uint32_t at, std::uint32_t size, std::uint32_t source, std::uint32_t corner) {
    if (size <= 2 * corner) {
        return at < size / 2 ? std::min(at, source - 1) : source - std::min(size - at, source);
    }
    if (at < corner) {
        return at;
    }
    if (at >= size - corner) {
        return source - (size - at);
    }
    const std::uint32_t middle = source - 2 * corner;
    return corner + (at - corner) * middle / (size - 2 * corner);
}

} // namespace

GpaRange gpaRange(std::string_view text) {
    GpaRange range;
    const std::size_t first = text.find(',');
    if (const auto low = text.substr(0, first); !low.empty()) {
        range.min = number(low);
    }
    bool passGiven = false;
    if (first != std::string_view::npos) {
        const std::string_view rest = text.substr(first + 1);
        const std::size_t second = rest.find(',');
        if (const auto high = rest.substr(0, second); !high.empty()) {
            range.max = number(high);
        }
        if (second != std::string_view::npos) {
            range.pass = number(rest.substr(second + 1));
            passGiven = true;
        }
    }
    if (!passGiven) {
        range.pass = std::min(range.min, range.max) - 1.0f;
    }
    return range;
}

std::optional<int> gpaTenths(int grade, bool hasToken, int passing, const GpaRange& range) {
    // A grade of 0 is a GPA of 0.0 only once the Sim has been graded, which the GPA token marks.
    if (grade == 0 && !hasToken) {
        return std::nullopt;
    }
    const double v = grade, low = range.min, high = range.max, pass = range.pass;
    std::optional<double> gpa;
    if (low <= pass && pass <= high) {
        if (grade < passing && passing != 0) {
            gpa = low + (pass - low) * v / passing;
        } else if (grade >= passing && passing != 1000) {
            gpa = pass + (v - passing) * (high - pass) / (1000 - passing);
        }
    }
    if (!gpa) {
        gpa = low + (high - low) * v * static_cast<double>(0.001f);
    }
    const double tenths = *gpa * 10.0;
    const int shown = asShort(low <= high ? std::floor(tenths) : std::ceil(tenths));
    const int a = asShort(range.min * 10.0f), b = asShort(range.max * 10.0f);
    return std::clamp(shown, std::min(a, b), std::max(a, b));
}

int letterGrade(int value, std::span<const std::int16_t> thresholds) {
    for (std::size_t i = 0; i < thresholds.size() && i < 12; ++i) {
        if (value >= thresholds[i]) {
            return 13 - static_cast<int>(i);
        }
    }
    return 0;
}

std::uint32_t letterGradeText(int code) {
    if (code <= 1) {
        return 0x12;
    }
    return code > 13 ? 6 : static_cast<std::uint32_t>(0x13 - code);
}

int honors(int grade, std::span<const std::int16_t> thresholds) {
    for (int level = 3; level >= 1; --level) {
        if (static_cast<std::size_t>(level) <= thresholds.size() && grade >= thresholds[static_cast<std::size_t>(level - 1)]) {
            return level;
        }
    }
    return 0;
}

CollegeMarks collegeMarks(std::int16_t collegeFlags, int grade, std::span<const std::int16_t> honorsThresholds) {
    constexpr std::int16_t kDroppedOut = 0x1000, kExpelled = 0x2000;
    CollegeMarks marks;
    marks.expelled = (collegeFlags & kExpelled) != 0;
    marks.droppedOut = (collegeFlags & kDroppedOut) != 0;
    marks.honors = !marks.expelled && !marks.droppedOut && honors(grade, honorsThresholds) != 0;
    return marks;
}

int gatesOpened(std::int16_t collegeFlags) {
    const auto bit = [&](int n) { return (collegeFlags >> n) & 1; };
    return 1 + bit(11) + 2 * bit(10) + 4 * bit(9) + 8 * bit(8);
}

int gateCount(std::span<const int> skillGates) {
    for (std::size_t i = 0; i < skillGates.size() && i < 9; ++i) {
        if (skillGates[i] >= 1000) {
            return static_cast<int>(i) + 1;
        }
    }
    return 0;
}

tga::Pixels thirdsStretched(const tga::Pixels& picture, std::uint32_t width, std::uint32_t height) {
    if (width > tga::kMaxSide || height > tga::kMaxSide || picture.width == 0 || picture.height == 0 ||
        picture.rgba.size() != static_cast<std::size_t>(picture.width) * picture.height * 4) {
        return {};
    }
    tga::Pixels out{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4, 0)};
    const std::uint32_t cw = picture.width / 3, ch = picture.height / 3;
    for (std::uint32_t y = 0; y < height; ++y) {
        const std::uint32_t sy = thirdsSource(y, height, picture.height, ch);
        for (std::uint32_t x = 0; x < width; ++x) {
            const std::uint32_t sx = thirdsSource(x, width, picture.width, cw);
            const auto from = picture.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(sy) * picture.width + sx) * 4);
            std::copy(from, from + 4, out.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(y) * width + x) * 4));
        }
    }
    return out;
}

CollegeTimerText collegeTimerText(int hours, bool graduated) {
    if (hours < 1) {
        return {graduated ? 0x1Fu : 0x1Eu, false};
    }
    if (hours == 1) {
        return {graduated ? 0x12u : 0x10u, true};
    }
    return {graduated ? 0x11u : 0x0Fu, true};
}

} // namespace ts2::content
