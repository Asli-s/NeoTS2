#include "sim/witch_lots.hpp"

#include "sim/world.hpp"

#include <array>
#include <optional>
#include <string>

namespace ts2::sim {

WitchLot playedWitchLot(const World& world) {
    constexpr std::uint8_t kWitchLotType = 10;
    const auto number = world.lotNumber();
    if (!number || world.placedLotType(*number) != kWitchLotType) {
        return WitchLot::None;
    }
    const std::string name = world.lotName(*number);
    const std::array<std::string, 2> witches = world.witchLotNames();
    // The game's names are empty too when its text can't be read.
    if (name.empty()) {
        return WitchLot::None;
    }
    return name == witches[0] ? WitchLot::Evil : name == witches[1] ? WitchLot::Good : WitchLot::None;
}

bool setWitchLotWeather(World& world, std::uint32_t installedPacks) {
    using weather::Weather;
    constexpr std::uint32_t kSeasonsPack = 1u << 7, kApartmentLifePack = 1u << 16;
    constexpr std::uint32_t kPacks = kSeasonsPack | kApartmentLifePack;
    constexpr std::int32_t kSpecialWorld = 0x04;  // identity flag
    constexpr std::int32_t kSpring = 0, kFall = 2, kRain = 2, kHeaviest = 3, kLying = 2, kOvercast = 1;
    const std::optional<std::int32_t> open = world.openNeighborhood();
    const nhoodid::NeighborhoodId* identity = open ? world.neighborhoodById(*open) : nullptr;
    if ((installedPacks & kPacks) != kPacks || identity == nullptr || (identity->flags & kSpecialWorld) == 0) {
        return false;
    }
    const WitchLot witches = playedWitchLot(world);
    if (witches == WitchLot::None) {
        return false;
    }
    const bool evil = witches == WitchLot::Evil;
    const std::int32_t season = evil ? kFall : kSpring;
    auto& values = world.weather().values;
    values[Weather::kAccumulationLevel] = evil ? kLying : 0;
    values[Weather::kAccumulationType] = evil ? kRain : 0;
    values[Weather::kPrecipitationType] = evil ? kRain : 0;
    values[Weather::kPrecipitationIntensity] = evil ? kHeaviest : 0;
    values[Weather::kSkyClarity] = evil ? kOvercast : 0;
    values[Weather::kSeason] = season;
    world.setNeighborhoodSeasons(*open, {season, season, season, season});
    return true;
}

} // namespace ts2::sim
