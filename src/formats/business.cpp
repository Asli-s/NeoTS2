#include "formats/business.hpp"

#include "formats/binary_reader.hpp"
#include "formats/binary_writer.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace ts2::business {
namespace {

constexpr std::size_t kMostPeriods = 7;
constexpr std::uint16_t kAmountsVersion = 1;

std::int32_t wrappingAdd(std::int32_t a, std::int32_t b) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) + static_cast<std::uint32_t>(b));
}

// The game always writes ten. Entries past the tenth in a broken file are dropped.
void readUsed(BinaryReader& r, UsedList& out) {
    const std::size_t count = r.i32Count(4);
    for (std::size_t i = 0; i < count; ++i) {
        const std::int32_t id = r.i32();
        if (i < out.ids.size()) {
            out.ids[i] = id;
        }
    }
}

Customer readCustomer(BinaryReader& r) {
    Customer out;
    out.loyalty = r.i32();
    readUsed(r, out.objects);
    readUsed(r, out.services);
    out.objects.next = r.i32();
    out.services.next = r.i32();
    out.loyaltyStars = r.i32();
    return out;
}

ProfitAndLoss readPeriod(BinaryReader& r) {
    ProfitAndLoss out;
    out.hours = r.u32();
    if (const std::uint16_t version = r.u16(); version != kAmountsVersion) {
        throw std::runtime_error("business: amounts of version " + std::to_string(version) + " can't be read");
    }
    const std::size_t amounts = r.u8();
    for (std::size_t i = 0; i < amounts; ++i) {
        const std::int32_t amount = r.i32();
        if (i < out.amounts.size()) {
            out.amounts[i] = amount;
        }
    }
    const std::size_t ranges = r.u8();
    for (std::size_t i = 0; i < ranges; ++i) {
        const std::int32_t lowest = r.i32(), highest = r.i32();
        if (i < out.ranges.size()) {
            out.ranges[i] = {lowest, highest};
        }
    }
    return out;
}

void writeUsed(BinaryWriter& w, const UsedList& list) {
    w.count(list.ids.size());
    for (const std::int32_t id : list.ids) {
        w.i32(id);
    }
}

void writePeriod(BinaryWriter& w, const ProfitAndLoss& period) {
    w.u32(period.hours);
    w.u16(kAmountsVersion);
    w.u8(static_cast<std::uint8_t>(period.amounts.size()));
    for (const std::int32_t amount : period.amounts) {
        w.i32(amount);
    }
    w.u8(static_cast<std::uint8_t>(period.ranges.size()));
    for (const ProfitAndLoss::Range& range : period.ranges) {
        w.i32(range.lowest);
        w.i32(range.highest);
    }
}

} // namespace

std::int32_t ProfitAndLoss::amount(std::int32_t category) const {
    return category >= 0 && static_cast<std::size_t>(category) < kCategories ? amounts[static_cast<std::size_t>(category)] : 0;
}

void ProfitAndLoss::set(std::int32_t category, std::int32_t amount) {
    if (category >= 0 && static_cast<std::size_t>(category) < kCategories) {
        amounts[static_cast<std::size_t>(category)] = amount;
        widenRanges();
    }
}

void ProfitAndLoss::add(std::int32_t category, std::int32_t amount) {
    set(category, wrappingAdd(this->amount(category), amount));
}

std::int32_t ProfitAndLoss::total(Total which) const {
    const auto sum = [&](std::initializer_list<std::size_t> categories) {
        std::uint32_t out = 0;
        for (const std::size_t category : categories) {
            out += static_cast<std::uint32_t>(amounts[category]);
        }
        return out;
    };
    const std::uint32_t income = 0u - sum({1, 2, 8, 9}), expenses = sum({0, 3, 4, 5, 6});
    switch (which) {
        case Total::Income: return static_cast<std::int32_t>(income);
        case Total::Expenses: return static_cast<std::int32_t>(expenses);
        case Total::Profit: break;
    }
    return static_cast<std::int32_t>(income - expenses);
}

void ProfitAndLoss::widenRanges() {
    for (std::size_t i = 0; i < kTotals; ++i) {
        const std::int32_t now = total(static_cast<Total>(i));
        ranges[i] = {std::min(ranges[i].lowest, now), std::max(ranges[i].highest, now)};
    }
}

void ProfitAndLoss::merge(const ProfitAndLoss& other) {
    hours += other.hours;
    for (std::size_t i = 0; i < kCategories; ++i) {
        add(static_cast<std::int32_t>(i), other.amounts[i]);
    }
    for (std::size_t i = 0; i < kTotals; ++i) {
        ranges[i] = {std::min(ranges[i].lowest, other.ranges[i].lowest), std::max(ranges[i].highest, other.ranges[i].highest)};
    }
}

void UsedList::add(std::int32_t id) {
    // A place outside the list, as a broken file could give, starts over.
    const std::size_t at = next >= 0 && static_cast<std::size_t>(next) < kSize ? static_cast<std::size_t>(next) : 0;
    ids[at] = id;
    next = static_cast<std::int32_t>((at + 1) % kSize);
}

std::array<std::int32_t, UsedList::kSize> UsedList::newestFirst() const {
    std::array<std::int32_t, kSize> out{};
    std::size_t at = next >= 0 && static_cast<std::size_t>(next) < kSize ? static_cast<std::size_t>(next) : 0;
    for (std::int32_t& id : out) {
        at = (at + kSize - 1) % kSize;
        id = ids[at];
    }
    return out;
}

void Business::startPeriod() {
    periods.emplace_back();
    if (periods.size() <= kMostPeriods) {
        return;
    }
    // A broken file can hold very many periods, so they are merged in one pass.
    const std::size_t surplus = periods.size() - kMostPeriods;
    for (std::size_t i = 0; i < surplus; ++i) {
        periods[i + 1].merge(periods[i]);
    }
    periods.erase(periods.begin(), periods.begin() + static_cast<std::ptrdiff_t>(surplus));
    mergedPeriods += static_cast<decltype(mergedPeriods)>(surplus);
}

std::int32_t Business::total(ProfitAndLoss::Total which) const {
    std::int32_t out = 0;
    for (const ProfitAndLoss& period : periods) {
        out = wrappingAdd(out, period.total(which));
    }
    return out;
}

std::uint32_t Business::hours() const {
    std::uint32_t out = 0;
    for (const ProfitAndLoss& period : periods) {
        out += period.hours;
    }
    return out;
}

const ProfitAndLoss* Business::dayBefore(std::size_t daysAgo) const {
    return daysAgo < periods.size() ? &periods[periods.size() - 1 - daysAgo] : nullptr;
}

ProfitAndLoss::Range Business::range(ProfitAndLoss::Total which, std::size_t days) const {
    const std::size_t kept = periods.size() - (mergedPeriods > 0 && !periods.empty() ? 1 : 0);
    ProfitAndLoss::Range out;
    for (std::size_t day = 0; day < std::min(days, kept); ++day) {
        const ProfitAndLoss::Range& range = dayBefore(day)->ranges[static_cast<std::size_t>(which)];
        out.lowest = std::min(out.lowest, range.lowest);
        out.highest = std::max(out.highest, range.highest);
    }
    return out;
}

std::int32_t panelProfitRange(const Business& business, std::int32_t step) {
    constexpr std::int64_t kLeast = 1000, kMost = std::numeric_limits<std::int32_t>::max();
    const ProfitAndLoss::Range profit = business.range(ProfitAndLoss::Total::Profit, kPanelDays);
    std::int64_t out = kLeast;
    if (profit.lowest <= profit.highest) {
        out = std::max({out, std::abs(std::int64_t{profit.lowest}), std::abs(std::int64_t{profit.highest})});
    }
    if (step > 1 && out % step != 0) {
        out = (out / step + 1) * step;
    }
    return static_cast<std::int32_t>(std::min(out, kMost));
}

std::vector<std::int16_t> panelOrder(std::vector<std::int16_t> neighbors, const std::function<bool(std::int16_t neighbor)>& onLot) {
    std::sort(neighbors.begin(), neighbors.end(), std::greater<>());
    std::stable_partition(neighbors.begin(), neighbors.end(), onLot);
    return neighbors;
}

Review review(const Business& business) {
    const bool positive = (business.flags & 2) != 0, negative = (business.flags & 4) != 0;
    return positive == negative ? Review::None : positive ? Review::Positive : Review::Negative;
}

Business parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    constexpr std::uint32_t kOldestVersion = 3, kMergedVersion = 4;
    const std::uint32_t version = r.u32();
    // A newer one could hold more than is written back.
    if (version < kOldestVersion || version > kWrittenVersion) {
        throw std::runtime_error("business: version " + std::to_string(version) + " can't be read");
    }
    Business out;
    out.rank = r.i32();
    out.highestRank = r.i32();
    out.remoteIncomeDecay = r.i32();
    out.wholesaleMultiplier = r.f32();
    out.flags = r.u32();
    constexpr std::size_t kSmallestCustomer = 2 + 4 + 4 + 4 + 3 * 4;
    const std::size_t customers = r.i32Count(kSmallestCustomer);
    for (std::size_t i = 0; i < customers; ++i) {
        const std::int16_t neighbor = r.i16();
        out.customers.insert_or_assign(neighbor, readCustomer(r));
    }
    const std::size_t employees = r.i32Count(2 + 4 + 4);
    for (std::size_t i = 0; i < employees; ++i) {
        const std::int16_t neighbor = r.i16();
        const std::int32_t wageLevel = r.i32();
        out.employees.insert_or_assign(neighbor, Employee{wageLevel, r.i32()});
    }
    constexpr std::size_t kSmallestPeriod = 4 + 2 + 1 + 1;
    const std::size_t periods = r.i32Count(kSmallestPeriod);
    if (periods > 0) {
        out.periods.clear();
        out.periods.reserve(periods);
        for (std::size_t i = 0; i < periods; ++i) {
            out.periods.push_back(readPeriod(r));
        }
    }
    if (version >= kMergedVersion) {
        out.mergedPeriods = r.u32();
    }
    return out;
}

std::vector<std::uint8_t> write(const Business& business) {
    BinaryWriter w;
    w.u32(kWrittenVersion);
    w.i32(business.rank);
    w.i32(business.highestRank);
    w.i32(business.remoteIncomeDecay);
    w.f32(business.wholesaleMultiplier);
    w.u32(business.flags);
    w.count(business.customers.size());
    for (const auto& [neighbor, customer] : business.customers) {
        w.u16(static_cast<std::uint16_t>(neighbor));
        w.i32(customer.loyalty);
        writeUsed(w, customer.objects);
        writeUsed(w, customer.services);
        w.i32(customer.objects.next);
        w.i32(customer.services.next);
        w.i32(customer.loyaltyStars);
    }
    w.count(business.employees.size());
    for (const auto& [neighbor, employee] : business.employees) {
        w.u16(static_cast<std::uint16_t>(neighbor));
        w.i32(employee.wageLevel);
        w.i32(employee.fairWage);
    }
    w.count(business.periods.size());
    for (const ProfitAndLoss& period : business.periods) {
        writePeriod(w, period);
    }
    w.u32(business.mergedPeriods);
    return w.take();
}

std::int32_t value(const Business& business, const fcns::Tunings* tunings) {
    // 1 is the game's own multiplier when the tuning lacks one.
    const auto tuning = [&](const char* name) { return tunings != nullptr ? tunings->find(name).value_or(1.0f) : 1.0f; };
    double wages = 0;
    for (const auto& [neighbor, employee] : business.employees) {
        wages += employee.fairWage;
    }
    const double sum = static_cast<double>(business.rank) * tuning("BusinessRankValue_RankMultiplier") +
                       wages * tuning("BusinessRankValue_EmployeeWageMultiplier");
    // A sum that is not a number, as a broken tuning file could give, is worth 0 too.
    return sum >= 1 ? static_cast<std::int32_t>(std::min<double>(sum, std::numeric_limits<std::int32_t>::max())) : 0;
}

} // namespace ts2::business
