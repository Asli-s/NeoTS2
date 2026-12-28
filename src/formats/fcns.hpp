#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::fcns {

// A list of named tuning values (FCNS): the game reads its autonomy tunings ("random selection
// count", "high attenuation"...) from one, by name, and keeps its built-in value for a missing name.
struct Tunings {
    std::string name;
    std::uint32_t version = 0;
    struct Value {
        std::string name;
        float value = 0;
    };
    std::vector<Value> values;

    // The first with this name, ignoring case.
    [[nodiscard]] std::optional<float> find(std::string_view valueName) const;
};

Tunings parse(std::span<const std::uint8_t> data);

[[nodiscard]] float finiteOr(const Tunings* tunings, std::string_view valueName, float missing);
// For a value the game divides by: `missing` for 0, a negative or one over a million too.
[[nodiscard]] float positiveOr(const Tunings* tunings, std::string_view valueName, float missing);

// The time before a message box answers itself. Letters of several bytes give more.
[[nodiscard]] std::uint64_t messageBoxMs(const Tunings* tunings, std::size_t textBytes);

} // namespace ts2::fcns
