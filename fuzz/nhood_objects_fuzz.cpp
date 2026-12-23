#include "formats/nhood_objects.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <span>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> bytes(data, size);
    try {
        ts2::nhood::parseObjects(bytes);
    } catch (const std::exception&) {
    }
    // A record the writer reads writes back to the very same bytes, but for the version it starts with.
    if (const auto record = ts2::nhood::readObjectsRecord(bytes)) {
        constexpr std::size_t kVersionBytes = 4;
        const std::vector<std::uint8_t> written = ts2::nhood::writeObjectsRecord(*record);
        if (written.size() != size || !std::ranges::equal(std::span(written).subspan(kVersionBytes), bytes.subspan(kVersionBytes))) {
            std::abort();
        }
    }
    return 0;
}
