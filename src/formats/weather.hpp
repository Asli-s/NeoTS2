#pragma once

#include "formats/dbpf.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace ts2::weather {

constexpr std::uint32_t kType = 0xB21BE28B;
// The game reads only these records and ignores others of the type.
constexpr dbpf::ResourceKey kNeighborhoodKey{kType, 0xFFFFFFFF, 1, 1};
constexpr dbpf::ResourceKey kLotKey{kType, 0xFFFFFFFF, 1, 2};

// A neighborhood's weather and season (Seasons), as scripts read them through WeatherInfo: a
// version, then (version 3 on) the record's name, then the values below in this order. The pond
// value is there only from version 2 on. A version 0 record holds nothing and means spring-like defaults.
struct Weather {
    enum Value {
        kSeason,
        kSeasonQuadrant,
        kSeasonDaysStandard,
        kSeasonDaysAdditional,
        kPrecipitationType,
        kPrecipitationIntensity,
        kAccumulationLevel,
        kAccumulationType,
        kTemperature,
        kSkyClarity,
        kPondFrozenState,
        kValueCount
    };
    std::array<std::int32_t, kValueCount> values{1};
    std::uint32_t version = 0;  // the record's version as read
    std::string name;           // the record's name, which only version 3 holds
};

Weather parse(std::span<const std::uint8_t> data);

// The record as the game saves it: version 3, the name, then every value in order.
constexpr std::uint32_t kWrittenVersion = 3;
std::vector<std::uint8_t> write(const Weather& weather);

} // namespace ts2::weather
