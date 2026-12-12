#include "formats/business.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        ts2::business::value(ts2::business::parse(std::span<const std::uint8_t>(data, size)), nullptr);
    } catch (const std::exception&) {
    }
    return 0;
}
