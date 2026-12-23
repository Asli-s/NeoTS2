#include "formats/city_file.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> bytes(data, size);
    (void)ts2::city::readRoadTiles(bytes);
    (void)ts2::city::readBridgeTiles(bytes);
    (void)ts2::city::readTreeGroups(bytes);
    (void)ts2::city::checkCity(bytes);
    (void)ts2::city::readCity(bytes);
    return 0;
}
