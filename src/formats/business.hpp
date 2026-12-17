#pragma once

#include "formats/fcns.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <map>
#include <span>
#include <vector>

namespace ts2::business {

constexpr std::uint32_t kType = 0x104F6A6E;
constexpr std::uint32_t kWrittenVersion = 4;

// The profit and loss of one period, by category. Money spent is above 0, money earned below.
struct ProfitAndLoss {
    static constexpr std::size_t kCategories = 10;
    enum class Total { Income, Expenses, Profit };
    static constexpr std::size_t kTotals = 3;
    // The lowest and highest a total has been. A period nothing was booked in has them the wrong way round.
    struct Range {
        std::int32_t lowest = std::numeric_limits<std::int32_t>::max();
        std::int32_t highest = std::numeric_limits<std::int32_t>::min();
        bool operator==(const Range&) const = default;
    };
    std::uint32_t hours = 0;
    std::array<std::int32_t, kCategories> amounts{};
    std::array<Range, kTotals> ranges{};  // by Total
    bool operator==(const ProfitAndLoss&) const = default;

    // Any category outside the list is ignored, or 0 when asked for. Sums wrap as 32-bit numbers do.
    std::int32_t amount(std::int32_t category) const;
    void set(std::int32_t category, std::int32_t amount);
    void add(std::int32_t category, std::int32_t amount);
    // Income counts categories 1, 2, 8 and 9, expenses 0 and 3 to 6. Category 7 is in neither.
    std::int32_t total(Total which) const;
    // Adds another period's hours and amounts to this one.
    void merge(const ProfitAndLoss& other);

private:
    void widenRanges();
};

// What a customer used last, newest written at `next`, which goes round.
struct UsedList {
    static constexpr std::size_t kSize = 10;
    std::array<std::int32_t, kSize> ids{};
    std::int32_t next = 0;
    bool operator==(const UsedList&) const = default;

    void add(std::int32_t id);
    // All of them, the newest first.
    std::array<std::int32_t, kSize> newestFirst() const;
};

struct Customer {
    std::int32_t loyalty = 0;
    std::int32_t loyaltyStars = 0;
    UsedList objects;   // object GUIDs
    UsedList services;  // service ids
    bool operator==(const Customer&) const = default;
};

struct Employee {
    std::int32_t wageLevel = 0;
    std::int32_t fairWage = 0;
    bool operator==(const Employee&) const = default;
};

// A household's business. Kept in the package of the neighborhood that places its lot, instance = lot id.
struct Business {
    std::int32_t rank = 0;
    std::int32_t highestRank = 0;
    std::int32_t remoteIncomeDecay = 0;
    float wholesaleMultiplier = 1;
    std::uint32_t flags = 0;
    std::map<std::int16_t, Customer> customers = {};  // by neighbor id
    std::map<std::int16_t, Employee> employees = {};  // by neighbor id
    std::vector<ProfitAndLoss> periods = {ProfitAndLoss{}};  // the days kept, the oldest first, never empty
    std::uint32_t mergedPeriods = 0;  // how many days were folded into the oldest one
    bool operator==(const Business&) const = default;

    ProfitAndLoss& current() { return periods.back(); }
    // A new day. Days past the seventh are folded into the one after them.
    void startPeriod();
    // Over every period.
    std::int32_t total(ProfitAndLoss::Total which) const;
    std::uint32_t hours() const;
    // The books of the day `daysAgo` days back, 0 today's, or null before they start.
    const ProfitAndLoss* dayBefore(std::size_t daysAgo) const;
    // The lowest and highest a total has been over the last `days` days. A day that others were folded
    // into doesn't count.
    ProfitAndLoss::Range range(ProfitAndLoss::Total which, std::size_t days) const;
};

// Throws for a record cut short or of a version before 3, whose layout isn't read yet.
Business parse(std::span<const std::uint8_t> data);
std::vector<std::uint8_t> write(const Business& business);

// Its rank and its employees' fair wages, each times its "BusinessRankValue_..." tuning (FCNS instance 4 of
// the global group), the fraction dropped and never below 0.
std::int32_t value(const Business& business, const fcns::Tunings* tunings);

// The days the business panel has bars for, and the profit a full bar stands for (an empty one for as
// big a loss): the furthest the profit has been from 0 over those days, at least 1000, rounded up to a
// whole number of `step`s.
constexpr std::size_t kPanelDays = 6;
std::int32_t panelProfitRange(const Business& business, std::int32_t step);

// The order the business panel lists customers and employees in: those on the lot before the others,
// and the highest neighbor id first within each.
std::vector<std::int16_t> panelOrder(std::vector<std::int16_t> neighbors, const std::function<bool(std::int16_t neighbor)>& onLot);

// The review the business panel tells of, from the record's flags. With both kinds marked it tells of none.
enum class Review { None, Positive, Negative };
Review review(const Business& business);

} // namespace ts2::business
