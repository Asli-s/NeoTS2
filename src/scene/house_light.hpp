// The light of a neighbor's real house, kept between runs in NeoTS2's cache folder: a file per lot, lighting
// state and season. Not in the original game.
#pragma once

#include "scene/scene.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::scene {

struct HouseLight {
    std::vector<Image> maps;
    // The house's sun shadow, 0 to 255, rows from the lot's low y.
    int margin = 0, width = 0, height = 0;
    std::vector<std::uint8_t> sun;
};

[[nodiscard]] std::vector<int> houseLightImages(const Scene& scene);

[[nodiscard]] std::vector<std::uint8_t> writeHouseLight(const HouseLight& light, std::string_view madeFrom);
[[nodiscard]] std::optional<HouseLight> readHouseLight(std::span<const std::uint8_t> bytes, std::string_view madeFrom);

[[nodiscard]] std::filesystem::path houseLightFile(const std::filesystem::path& folder, const std::filesystem::path& lotPackage,
                                                   std::string_view state, std::int32_t season);

// Both mark the file as used now, for trimHouseLight.
[[nodiscard]] std::optional<HouseLight> loadHouseLight(const std::filesystem::path& file, std::string_view madeFrom);
[[nodiscard]] bool houseLightKept(const std::filesystem::path& file, std::string_view madeFrom);
bool saveHouseLight(const std::filesystem::path& file, const HouseLight& light, std::string_view madeFrom);

void trimHouseLight(const std::filesystem::path& folder, std::uintmax_t mostBytes);

} // namespace ts2::scene
