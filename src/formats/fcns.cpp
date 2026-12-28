#include "formats/fcns.hpp"

#include "formats/binary_reader.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace ts2::fcns {

namespace {

constexpr std::uint32_t kSignature = 0x46434E53;  // "SNCF" in the file

char lowered(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

bool sameName(std::string_view a, std::string_view b) {
    return std::ranges::equal(a, b, [](char x, char y) { return lowered(x) == lowered(y); });
}

} // namespace

std::optional<float> Tunings::find(std::string_view valueName) const {
    for (const auto& v : values) {
        if (sameName(v.name, valueName)) {
            return v.value;
        }
    }
    return std::nullopt;
}

Tunings parse(std::span<const std::uint8_t> data) {
    BinaryReader r(data);
    Tunings t;
    const auto nameBytes = r.bytes(64);
    const auto nameEnd = std::find(nameBytes.begin(), nameBytes.end(), std::uint8_t{0});
    t.name.assign(nameBytes.begin(), nameEnd);
    if (r.u32() != kSignature) {
        throw std::runtime_error("FCNS: bad signature");
    }
    t.version = r.u32();
    r.u32();
    // Each value takes at least a length byte, a float and the length byte of its description.
    const std::size_t count = r.u32Count(6);
    t.values.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        Tunings::Value v;
        v.name = r.varString();
        v.value = r.f32();
        r.varString();  // a description
        t.values.push_back(std::move(v));
    }
    return t;
}

float finiteOr(const Tunings* tunings, std::string_view valueName, float missing) {
    const float value = tunings != nullptr ? tunings->find(valueName).value_or(missing) : missing;
    return std::isfinite(value) ? value : missing;
}

float positiveOr(const Tunings* tunings, std::string_view valueName, float missing) {
    constexpr float kMost = 1.0e6f;
    const float value = finiteOr(tunings, valueName, missing);
    return value > 0 && value <= kMost ? value : missing;
}

std::uint64_t messageBoxMs(const Tunings* tunings, std::size_t textBytes) {
    // The game's own list has 13000 and 250.
    constexpr float kMissingBase = 4000, kMissingPerByte = 40;
    constexpr float kMost = 1.0e9f;
    constexpr std::size_t kMostBytes = 1'000'000;
    constexpr std::uint64_t kLongest = 1'000'000'000'000;  // still fits in nanoseconds
    const auto whole = [&](std::string_view name, float missing) {
        const float value = finiteOr(tunings, name, missing);
        return static_cast<std::uint64_t>(value >= 0 && value <= kMost ? value : missing);
    };
    return std::min(whole("dialog TimeOut Default Milliseconds", kMissingBase) +
                        whole("dialog TimeOut Multipler Milliseconds", kMissingPerByte) * std::min(textBytes, kMostBytes),
                    kLongest);
}

} // namespace ts2::fcns
