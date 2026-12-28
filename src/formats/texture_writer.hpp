#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::texture {

// The game's own object textures reach 1024.
constexpr std::uint32_t kMostSide = 2048;

struct Levels {
    std::uint32_t width = 0, height = 0;
    std::uint32_t format = 0;  // 1 raw 32-bit, 2 raw 24-bit, 3 alpha only, 4 DXT1, 5 DXT3, 6 a bump map's heights, 8 DXT5
    std::vector<std::vector<std::uint8_t>> levels;  // the largest first
    std::uint32_t word = 0xFFFFFFFF;  // not known yet
    float bumpHeight = 10.0f;

    bool operator==(const Levels&) const = default;
};

using LargeLevels = std::function<std::optional<std::vector<std::uint8_t>>(const std::string& name)>;

// Starts at the largest level there is. Throws for a cube map, a broken texture or one that is too large.
[[nodiscard]] Levels readLevels(std::span<const std::uint8_t> txtr, const LargeLevels& large = {});

// `secondName` is empty in all but the pictures the game makes on a lot.
[[nodiscard]] std::vector<std::uint8_t> write(std::string_view name, const Levels& texture, std::string_view secondName = {});

[[nodiscard]] std::uint32_t levelSide(std::uint32_t side, std::size_t level);

// RGBA rows from the top.
[[nodiscard]] std::vector<std::uint8_t> levelPixels(const Levels& texture, std::size_t level);

[[nodiscard]] bool storesColours(std::uint32_t format);

// RGBA rows. Blocks without a changed pixel keep their bytes.
void replaceLevel(Levels& texture, std::size_t level, std::span<const std::uint8_t> before, std::span<const std::uint8_t> after);

// `after` is the largest level as RGBA rows. Alpha stays as stored.
void replaceColours(Levels& texture, std::span<const std::uint8_t> after);

} // namespace ts2::texture
