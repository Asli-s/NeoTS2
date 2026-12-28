#include "formats/camera_config.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    try {
        ts2::camera::Config merged;
        for (const auto& camera : ts2::camera::parse(text)) {
            ts2::camera::merge(merged, camera);
        }
    } catch (const std::exception&) {
    }
    return 0;
}
