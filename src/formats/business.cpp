#include "formats/business.hpp"

#include "formats/binary_reader.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <string>

namespace ts2::business {

Business parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    constexpr std::uint32_t kOldestVersion = 3;
    if (const std::uint32_t version = r.u32(); version < kOldestVersion) {
        throw std::runtime_error("business: version " + std::to_string(version) + " can't be read");
    }
    Business out;
    out.rank = r.i32();
    r.skip(4 * 4);  // two numbers, a float and another number
    // A customer is a neighbor id, a number, two counted lists and three numbers.
    constexpr std::size_t kCustomer = 2 + 4 + 4 + 4 + 3 * 4;
    const std::size_t customers = r.i32Count(kCustomer);
    for (std::size_t i = 0; i < customers; ++i) {
        r.skip(2 + 4);
        for (int list = 0; list < 2; ++list) {
            r.skip(4 * r.i32Count(4));
        }
        r.skip(3 * 4);
    }
    const std::size_t employees = r.i32Count(2 + 4 + 4);
    for (std::size_t i = 0; i < employees; ++i) {
        const std::int16_t neighbor = r.i16();
        r.skip(4);
        out.wages.insert_or_assign(neighbor, r.i32());
    }
    return out;
}

std::int32_t value(const Business& business, const fcns::Tunings* tunings) {
    // 1 is the game's own multiplier when the tuning lacks one.
    const auto tuning = [&](const char* name) { return tunings != nullptr ? tunings->find(name).value_or(1.0f) : 1.0f; };
    double wages = 0;
    for (const auto& [neighbor, wage] : business.wages) {
        wages += wage;
    }
    const double sum = static_cast<double>(business.rank) * tuning("BusinessRankValue_RankMultiplier") +
                       wages * tuning("BusinessRankValue_EmployeeWageMultiplier");
    // A sum that is not a number, as a broken tuning file could give, is worth 0 too.
    return sum >= 1 ? static_cast<std::int32_t>(std::min<double>(sum, std::numeric_limits<std::int32_t>::max())) : 0;
}

} // namespace ts2::business
