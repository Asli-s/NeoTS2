#include "paths/free_space.hpp"

#include <system_error>

namespace ts2::paths {

namespace fs = std::filesystem;

std::optional<std::uintmax_t> freeBytes(const fs::path& folder) {
    std::error_code error;
    fs::path there = folder.empty() ? fs::path() : fs::absolute(folder, error);
    while (!there.empty() && !fs::exists(there, error)) {
        const fs::path parent = there.parent_path();
        if (parent == there) {
            return std::nullopt;
        }
        there = parent;
    }
    if (there.empty()) {
        return std::nullopt;
    }
    const fs::space_info room = fs::space(there, error);
#ifdef _WIN32
    const std::uintmax_t bytes = room.free;
#else
    const std::uintmax_t bytes = room.available;
#endif
    constexpr auto kNotTold = static_cast<std::uintmax_t>(-1);
    return error || bytes == kNotTold ? std::nullopt : std::optional(bytes);
}

bool nearlyFull(const std::optional<std::uintmax_t>& bytes) {
    constexpr std::uintmax_t kLeast = 2'000'000'000;
    return bytes && *bytes < kLeast;
}

} // namespace ts2::paths
