#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// How shiny a material is and how much it mirrors a room, both from 0 to 1.
namespace ts2::content {

struct Shine {
    float gloss = 0;
    float mirror = 0;
    bool operator==(const Shine&) const = default;
};
struct ShineChange {
    std::optional<float> gloss, mirror;
    bool operator==(const ShineChange&) const = default;
    [[nodiscard]] bool any() const { return gloss || mirror; }
    [[nodiscard]] Shine on(const Shine& own) const { return {gloss.value_or(own.gloss), mirror.value_or(own.mirror)}; }
};

[[nodiscard]] std::optional<Shine> shineOf(std::span<const std::uint8_t> txmt);
[[nodiscard]] std::vector<std::uint8_t> withShine(std::span<const std::uint8_t> txmt, const ShineChange& change);
[[nodiscard]] std::string_view shineName(const Shine& shine);

} // namespace ts2::content
