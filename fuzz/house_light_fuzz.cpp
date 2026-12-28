#include "scene/house_light.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    constexpr std::string_view kMadeFrom = "k";
    if (const auto light = ts2::scene::readHouseLight(std::span(data, size), kMadeFrom)) {
        const auto again = ts2::scene::readHouseLight(ts2::scene::writeHouseLight(*light, kMadeFrom), kMadeFrom);
        if (!again || again->maps.size() != light->maps.size() || again->sun != light->sun) {
            std::abort();
        }
    }
    return 0;
}
