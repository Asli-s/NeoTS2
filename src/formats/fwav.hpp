#pragma once

#include <algorithm>
#include <cstdint>
#include <span>
#include <string>

namespace ts2::fwav {

// The sound an FWAV resource names: 64 bytes for the resource's own name, then the sound's, ended by a zero.
// Empty when the file is too short.
inline std::string soundName(std::span<const std::uint8_t> data) {
    constexpr std::size_t kOwnName = 64;
    constexpr std::size_t kLongestName = 255;  // no real name comes near it, a broken file may hold no end
    if (data.size() <= kOwnName) {
        return {};
    }
    const auto text = data.subspan(kOwnName, std::min(data.size() - kOwnName, kLongestName));
    return {text.begin(), std::ranges::find(text, std::uint8_t{0})};
}

} // namespace ts2::fwav
