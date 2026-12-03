#include "formats/pe_version.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    if (const auto version = ts2::pe::fileVersion(std::span<const std::uint8_t>(data, size))) {
        (void)ts2::pe::versionText(*version);
    }
    return 0;
}
