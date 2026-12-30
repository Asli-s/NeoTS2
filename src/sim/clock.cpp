#include "sim/clock.hpp"

#include "content/ui_text.hpp"

#include <algorithm>

namespace ts2::sim {

namespace {

constexpr std::int16_t kMonthDays = 30;

bool leapYear(int year) { return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0; }

int daysInMonth(int month, int year) {
    constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && leapYear(year) ? 29 : kDays[(month >= 1 && month <= 12 ? month : 1) - 1];
}

} // namespace

TimeOfDay timeOfDay(int hour) {
    if (hour < 6) return TimeOfDay::Night;
    if (hour < 7) return TimeOfDay::Morning;
    if (hour < 18) return TimeOfDay::Day;
    if (hour < 19) return TimeOfDay::Evening;
    return TimeOfDay::Night;
}

void setSpeed(std::span<std::int16_t> g, std::int16_t speed) {
    if (g.size() <= global::kHeldSpeed) {
        return;
    }
    g[global::kSpeed] = speed;
    if (g[global::kHeldSpeed] >= 0) {
        g[global::kHeldSpeed] = speed;
    }
}

void checkHeldSpeed(std::span<std::int16_t> g) {
    if (g.size() <= global::kHeldSpeed) {
        return;
    }
    std::int16_t& held = g[global::kHeldSpeed];
    if (held < static_cast<std::int16_t>(Speed::Normal) || held > static_cast<std::int16_t>(Speed::Ultra)) {
        held = -1;
    }
}

void setClock(std::span<std::int16_t> g, int hour, int minute, int dayOfWeek, int dayOfMonth, int month, int year) {
    if (g.size() <= global::kDayOfWeek) {
        return;
    }
    const bool newHour = hour >= 0 && hour < 24;
    if (newHour) {
        g[global::kHour] = static_cast<std::int16_t>(hour);
    }
    if (minute >= 0 && minute < 60) {
        g[global::kMinute] = static_cast<std::int16_t>(minute);
    }
    if (dayOfWeek >= 0 && dayOfWeek < 7) {
        // Counts on one day at a time as the game does, so a negative count climbs to 0 first. A
        // count past the int16 range wraps, and the bound stops a broken save from looping on.
        std::int16_t days = g[global::kDayCount];
        for (int step = 0; step < 0x10000 && days % 7 != dayOfWeek; ++step) {
            days = static_cast<std::int16_t>(days + 1);
        }
        g[global::kDayCount] = days;
        g[global::kDayOfWeek] = static_cast<std::int16_t>(dayOfWeek);
    }
    if (month >= 1 && month <= 12) {
        g[global::kMonth] = static_cast<std::int16_t>(month);
    }
    if (year > 0) {
        g[global::kYear] = static_cast<std::int16_t>(year);
    }
    g[global::kDaysPerMonth] = kMonthDays;
    if (dayOfMonth >= 1) {
        g[global::kDayOfMonth] = static_cast<std::int16_t>(std::min(dayOfMonth, int{kMonthDays}));
    }
    if (newHour) {
        updateTimeOfDay(g);
    }
}

void updateTimeOfDay(std::span<std::int16_t> g) {
    if (g.size() > global::kTimeOfDay) {
        g[global::kTimeOfDay] = static_cast<std::int16_t>(timeOfDay(g[global::kHour]));
    }
}

namespace {

void stepClock(std::span<std::int16_t> g, const std::function<void()>& midnight) {
    if (g.size() <= global::kYear) {
        return;
    }
    g[global::kSecond] = static_cast<std::int16_t>(g[global::kSecond] + kSecondsPerTick);
    if (g[global::kSecond] < 60) {
        return;
    }
    g[global::kSecond] = static_cast<std::int16_t>(g[global::kSecond] - 60);
    if (++g[global::kMinute] < 60) {
        return;
    }
    g[global::kMinute] = 0;
    if (++g[global::kHour] < 24) {
        return;
    }
    g[global::kHour] = 0;
    if (g.size() > global::kDayOfWeek) {
        g[global::kDayCount] = static_cast<std::int16_t>(g[global::kDayCount] + 1);
        g[global::kDayOfWeek] = static_cast<std::int16_t>(g[global::kDayCount] % 7);
    }
    ++g[global::kDayOfMonth];
    if (midnight) {
        midnight();
    }
    if (g[global::kDayOfMonth] <= kMonthDays) {
        return;
    }
    g[global::kDayOfMonth] = 1;
    if (g.size() > global::kDaysPerMonth) {
        g[global::kDaysPerMonth] = kMonthDays;
    }
    if (++g[global::kMonth] <= 12) {
        return;
    }
    g[global::kMonth] = 1;
    ++g[global::kYear];
}

} // namespace

bool timeFrozen(std::span<const std::int16_t> g) {
    return g.size() > global::kScriptSwitches && (g[global::kScriptSwitches] & 2) != 0;
}

void advanceClock(std::span<std::int16_t> g, const std::function<void()>& midnight) {
    if (timeFrozen(g)) {
        return;
    }
    stepClock(g, midnight);
    updateTimeOfDay(g);
}

int weekday(std::span<const std::int16_t> g) {
    if (g.size() > global::kDayOfWeek && g[global::kDayOfWeek] >= 0 && g[global::kDayOfWeek] < 7) {
        return g[global::kDayOfWeek];
    }
    // Days since Monday 1 January 1900 (proleptic Gregorian calendar), modulo 7.
    const int year = g[global::kYear], month = g[global::kMonth], day = g[global::kDayOfMonth];
    long days = 0;
    for (int y = 1900; y < year; ++y) {
        days += leapYear(y) ? 366 : 365;
    }
    for (int m = 1; m < month; ++m) {
        days += daysInMonth(m, year);
    }
    days += day - 1;
    return static_cast<int>(((days % 7) + 7) % 7);
}

std::string clockText(std::span<const std::int16_t> g, std::span<const std::string> days) {
    if (g.size() <= global::kYear) {
        return {};
    }
    const auto day = static_cast<std::size_t>(weekday(g));
    return (day < days.size() ? days[day] : std::string()) + " " + content::timeText(g[global::kHour], g[global::kMinute]);
}

std::int32_t funds(std::span<const std::int16_t> g) {
    return g.size() > global::kBudgetHigh ? static_cast<std::int32_t>(g[global::kBudgetHigh]) * 10000 + g[global::kBudgetLow] : 0;
}

std::uint32_t gameEdition(std::span<const std::int16_t> g) {
    if (g.size() <= global::kGameEditionHigh) {
        return 0;
    }
    return static_cast<std::uint32_t>(static_cast<std::uint16_t>(g[global::kGameEditionHigh])) << 16 |
           static_cast<std::uint16_t>(g[global::kGameEdition]);
}

void setGameEdition(std::span<std::int16_t> g, std::uint32_t installedPacks) {
    if (g.size() > global::kGameEditionHigh) {
        g[global::kGameEdition] = static_cast<std::int16_t>(installedPacks & 0xFFFF);
        g[global::kGameEditionHigh] = static_cast<std::int16_t>(installedPacks >> 16);
    }
}

void setFunds(std::span<std::int16_t> g, std::int64_t funds) {
    constexpr std::int64_t kMost = std::int64_t{32767} * 10000 + 9999;
    if (g.size() <= global::kBudgetHigh) {
        return;
    }
    // A household can be in debt.
    funds = std::clamp<std::int64_t>(funds, -kMost, kMost);
    g[global::kBudgetHigh] = static_cast<std::int16_t>(funds / 10000);
    g[global::kBudgetLow] = static_cast<std::int16_t>(funds % 10000);
}

} // namespace ts2::sim
