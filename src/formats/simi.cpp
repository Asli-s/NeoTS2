#include "formats/simi.hpp"

#include "formats/binary_reader.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <stdexcept>

namespace ts2::simi {

SimulatorState parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    r.bytes(64);
    if (r.u32() != 0x53494D49) {  // "IMIS"
        throw std::runtime_error("SIMI: no magic");
    }
    SimulatorState s;
    s.version = r.u32();
    r.u32();
    s.globals.resize(kGlobalCount);
    const std::size_t saved = savedGlobalCount(s.version);
    for (std::size_t i = 0; i < saved; ++i) {
        s.globals[i] = r.i16();
    }
    // The ticks' random state is taken only from version 0xD4 on. Whether the game takes it from
    // older versions is not known yet.
    constexpr std::uint32_t kWithRandomState = 0xD4;
    constexpr std::size_t kBeforeRandomState = 2 + 4;
    if (r.remaining() >= 4) {
        s.ticks = std::max(static_cast<std::int32_t>(r.u32()), 0);
    }
    if (s.version >= kWithRandomState && r.remaining() >= kBeforeRandomState + 4) {
        r.skip(kBeforeRandomState);
        s.randomState = r.u32();
    }
    return s;
}

std::size_t savedGlobalCount(std::uint32_t version) {
    // Each entry: the first version that saves more, and how many the versions before it save.
    constexpr std::pair<std::uint32_t, std::size_t> kCounts[] = {
        {0x40, 32},  {0x70, 33},  {0x75, 34},  {0x79, 35},  {0x7C, 36},  {0x7D, 37},  {0x8C, 40},
        {0x8D, 43},  {0x8E, 44},  {0x92, 45},  {0xA1, 46},  {0xA3, 50},  {0xA7, 51},  {0xAA, 52},
        {0xAB, 53},  {0xAF, 54},  {0xC5, 55},  {0xCA, 56},  {0xCB, 57},  {0xD4, 58}};
    if (version < 0x12) {
        return 0;
    }
    for (const auto& [below, count] : kCounts) {
        if (version < below) {
            return count;
        }
    }
    return kGlobalCount;
}

std::optional<LotValue> readLotValue(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    // Before the parts: the name, magic, version and a reserved word, the globals, ten bytes, and from
    // version 0x0E the two random states, then one more value.
    constexpr std::size_t kHeader = 64 + 4 + 4 + 4, kBetween = 10, kRandomStates = 8;
    constexpr std::uint32_t kWithParts = 0x25, kWithThird = 0xAD;
    constexpr std::size_t kGlobal15 = 0x15;
    if (data.size() < kHeader) {
        return std::nullopt;
    }
    r.skip(64);
    const std::uint32_t magic = r.u32(), version = r.u32();
    const std::size_t globals = savedGlobalCount(version);
    const std::size_t parts = version >= kWithThird ? 4 : 3;
    const std::size_t needed = kHeader + 2 * globals + kBetween + kRandomStates + 4 + 4 * parts;
    if (magic != 0x53494D49 || version < kWithParts || data.size() < needed) {
        return std::nullopt;
    }
    r.u32();
    LotValue out;
    for (std::size_t i = 0; i < globals; ++i) {
        const std::int16_t value = r.i16();
        if (i == kGlobal15) {
            out.global15 = value;
        }
    }
    r.skip(kBetween + kRandomStates + 4);
    out.first = r.i32();
    out.second = r.i32();
    if (parts == 4) {
        out.third = r.i32();
    }
    out.fourth = r.i32();
    return out;
}

std::optional<std::int32_t> readFunds(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    constexpr std::size_t kHeader = 64 + 4 + 4 + 4, kBeforeFunds = 4 + 2, kRandomStates = 8;
    constexpr std::uint32_t kWithParts = 0x25;
    if (data.size() < kHeader) {
        return std::nullopt;
    }
    r.skip(64);
    const std::uint32_t magic = r.u32(), version = r.u32();
    const std::size_t globals = savedGlobalCount(version);
    if (magic != 0x53494D49 || version < kWithParts || data.size() < kHeader + 2 * globals + kBeforeFunds + 4 + kRandomStates + 4) {
        return std::nullopt;
    }
    r.skip(4 + 2 * globals + kBeforeFunds);
    const std::uint32_t first = r.u32();
    r.skip(kRandomStates);
    const std::uint32_t second = r.u32();
    return static_cast<std::int32_t>(first + second);  // wraps as the game's 32-bit sum does
}

std::int32_t lotValue(const LotValue& parts, bool leaveOutSecond) {
    constexpr float kFourthShare = 0.8f;
    const auto fourth = static_cast<std::int64_t>(static_cast<float>(parts.fourth) * kFourthShare);
    const std::int64_t sum = std::int64_t{parts.first} + (leaveOutSecond ? 0 : parts.second) + parts.third + fourth;
    return static_cast<std::int32_t>(std::clamp<std::int64_t>(sum, INT32_MIN, INT32_MAX));
}

std::int32_t collegeLotValue(std::int32_t value, std::uint8_t lotType, const fcns::Tunings* tunings) {
    constexpr std::uint8_t kHouse = 0, kDorm = 2, kType3 = 3;
    constexpr float kDefaultFactor = 0.25f;  // the game's own value when the tuning lacks one
    if (lotType == kDorm) {
        return 0;
    }
    if (lotType != kHouse && lotType != kType3) {
        return value;
    }
    const float factor = tunings != nullptr
        ? tunings->find("ResidentialLotInUniversity_AsRentalPropertyDepositFactor").value_or(kDefaultFactor)
        : kDefaultFactor;
    const double part = static_cast<double>(value) * factor;
    // A part that is not a number, as a broken tuning file could give, is worth nothing.
    return part == part ? static_cast<std::int32_t>(std::clamp<double>(part, INT32_MIN, INT32_MAX)) : 0;
}

namespace {

constexpr std::uint32_t kMagic = 0x53494D49;  // "IMIS" in the file
constexpr std::size_t kBudgetAt = 20;          // past the five values
constexpr std::uint32_t kBudgetBlockVersion = 2;

void putU32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

} // namespace

std::optional<Record> readRecord(std::span<const std::uint8_t> data) {
    try {
        BinaryReader r(data);
        Record record;
        const auto name = r.bytes(record.name.size());
        std::copy(name.begin(), name.end(), record.name.begin());
        if (r.u32() != kMagic) {
            return std::nullopt;
        }
        const std::uint32_t version = r.u32();
        if (version < kOldestReadVersion || version > kWrittenVersion || r.u32() != 0) {
            return std::nullopt;
        }
        const std::size_t saved = savedGlobalCount(version);
        for (std::size_t i = 0; i < saved; ++i) {
            record.globals[i] = r.i16();
        }
        constexpr std::uint32_t kSetsFlagGlobal = 0xCB;
        constexpr std::size_t kFlagGlobal = 0x39;
        if (version < kSetsFlagGlobal) {
            record.globals[kFlagGlobal] = 1;
        }
        record.ticks = r.u32();
        const auto before = r.bytes(record.beforeRandomStates.size());
        std::copy(before.begin(), before.end(), record.beforeRandomStates.begin());
        record.tickRandomState = r.u32();
        record.otherRandomState = r.u32();
        // A value and the lot value's four parts. Before 0xAD the third part is not saved.
        constexpr std::uint32_t kWithThirdPart = 0xAD;
        constexpr std::size_t kValues = 20, kPart = 4, kThirdPartAt = 12, kBlocks = 6, kOldBlock = 36, kNewBlock = 44;
        if (version < kWithThirdPart) {
            const auto first = r.bytes(kThirdPartAt);
            const auto last = r.bytes(kPart);
            std::copy(first.begin(), first.end(), record.rest.begin());
            std::copy(last.begin(), last.end(), record.rest.begin() + kThirdPartAt + kPart);
        } else {
            const auto values = r.bytes(kValues);
            std::copy(values.begin(), values.end(), record.rest.begin());
        }
        // Each block keeps its own version: 1 holds the version and eight values, 2 two more. The
        // game writes every one as version 2, the two newer values 0.
        for (std::size_t b = 0; b < kBlocks; ++b) {
            auto* out = record.rest.data() + kValues + b * kNewBlock;
            const std::uint32_t blockVersion = r.u32();
            if (blockVersion != 1 && blockVersion != 2) {
                return std::nullopt;
            }
            const auto body = r.bytes((blockVersion == 1 ? kOldBlock : kNewBlock) - 4);
            out[0] = 2;
            std::copy(body.begin(), body.end(), out + 4);
        }
        // The version 2 blocks fill the record's rest, so nothing may follow them.
        if (r.remaining() != 0) {
            return std::nullopt;
        }
        return record;
    } catch (const std::runtime_error&) {
        return std::nullopt;
    }
}

void Budget::add(std::int32_t category, std::int32_t amount) {
    if (category >= 0 && static_cast<std::size_t>(category) < kCategories) {
        std::int32_t& booked = amounts[0][static_cast<std::size_t>(category)];
        booked = static_cast<std::int32_t>(static_cast<std::uint32_t>(booked) + static_cast<std::uint32_t>(amount));
    }
}

// BUGFIX: the original loses the day that just ended and leaves the days before it all the same.
void Budget::startDay() {
    std::copy_backward(amounts.begin(), amounts.end() - 1, amounts.end());
    amounts[0].fill(0);
}

Budget budgetOf(const Record& record) {
    BinaryReader r(std::span<const std::uint8_t>(record.rest).subspan(kBudgetAt));
    Budget budget;
    for (auto& day : budget.amounts) {
        r.u32();  // the block's version
        for (std::int32_t& amount : day) {
            amount = r.i32();
        }
    }
    return budget;
}

void setBudget(Record& record, const Budget& budget) {
    std::vector<std::uint8_t> out;
    out.reserve(record.rest.size() - kBudgetAt);
    for (const auto& day : budget.amounts) {
        putU32(out, kBudgetBlockVersion);
        for (const std::int32_t amount : day) {
            putU32(out, static_cast<std::uint32_t>(amount));
        }
    }
    static_assert(kBudgetAt + Budget::kDays * (1 + Budget::kCategories) * 4 == std::tuple_size_v<decltype(Record::rest)>);
    std::copy(out.begin(), out.end(), record.rest.begin() + kBudgetAt);
}

std::vector<std::uint8_t> writeRecord(const Record& record) {
    std::vector<std::uint8_t> out(record.name.begin(), record.name.end());
    out.reserve(kRecordSize);
    putU32(out, kMagic);
    putU32(out, kWrittenVersion);
    putU32(out, 0);
    for (const std::int16_t g : record.globals) {
        const auto bits = static_cast<std::uint16_t>(g);
        out.push_back(static_cast<std::uint8_t>(bits));
        out.push_back(static_cast<std::uint8_t>(bits >> 8));
    }
    putU32(out, record.ticks);
    out.insert(out.end(), record.beforeRandomStates.begin(), record.beforeRandomStates.end());
    putU32(out, record.tickRandomState);
    putU32(out, record.otherRandomState);
    out.insert(out.end(), record.rest.begin(), record.rest.end());
    return out;
}

} // namespace ts2::simi
