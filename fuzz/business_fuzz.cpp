#include "formats/business.hpp"

#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    try {
        ts2::business::Business business = ts2::business::parse(std::span<const std::uint8_t>(data, size));
        ts2::business::value(business, nullptr);
        business.startPeriod();
        ts2::business::parse(ts2::business::write(business));
    } catch (const std::exception&) {
    }
    return 0;
}
