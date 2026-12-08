#include "formats/lot_description.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <span>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::span<const std::uint8_t> bytes(data, size);
    try {
        ts2::nhood::parseLotDescription(bytes);
    } catch (const std::exception&) {
    }
    // A record with the lot info version the game writes writes back to the very same bytes. An older
    // one is upgraded, so what it writes must read and write back to the same bytes.
    const std::vector<std::uint8_t> input(bytes.begin(), bytes.end());
    const auto infoVersionAt = [&](std::size_t at) { return at + 2 <= size && (data[at] | data[at + 1] << 8) == ts2::nhood::kLotInfoWrittenVersion; };
    if (const auto record = ts2::nhood::readLotInfo(bytes)) {
        const auto written = ts2::nhood::writeLotInfo(*record);
        const auto again = ts2::nhood::readLotInfo(written);
        if ((infoVersionAt(64) && written != input) || !again || ts2::nhood::writeLotInfo(*again) != written) {
            std::abort();
        }
    }
    if (const auto record = ts2::nhood::readLotDescriptionRecord(bytes)) {
        const auto written = ts2::nhood::writeLotDescriptionRecord(*record);
        const auto again = ts2::nhood::readLotDescriptionRecord(written);
        if ((infoVersionAt(2) && written != input) || !again || ts2::nhood::writeLotDescriptionRecord(*again) != written) {
            std::abort();
        }
    }
    return 0;
}
