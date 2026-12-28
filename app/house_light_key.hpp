#pragma once

#include "lot_light.hpp"
#include "scene/season_look.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace app {

// Empty when the light can't be kept: a file can't be read, or a lot whose shadow falls on this one was
// changed while it is played.
std::string houseLightKey(const std::filesystem::path& install, const std::filesystem::path& lotPackage, const LotStanding& standing, const std::string& state,
                          const ts2::scene::SeasonLook& season, bool poolStylePonds, std::optional<std::uint8_t> beachSide, const std::array<float, 4>& own,
                          const std::vector<std::array<float, 4>>& taken);

} // namespace app
