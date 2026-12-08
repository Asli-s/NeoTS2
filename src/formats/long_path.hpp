#pragma once

#include <filesystem>
#include <string>
#include <system_error>

namespace ts2::files {

// A path Windows opens past its old limit of 260 characters, which the game keeps (its Downloads
// packages on longer paths are left out). A path this long becomes a full path with the \\?\
// prefix, which the wide file calls take on every Windows version without a setting. Shorter
// paths, and every path elsewhere, are returned as they are.
inline std::filesystem::path longPath(const std::filesystem::path& path) {
#ifdef _WIN32
    // Below the limit, with room for a folder listing's "\*" and for the shorter limit on folders.
    constexpr std::size_t kPrefixFrom = 240;
    if (path.native().size() < kPrefixFrom && path.is_absolute()) {
        return path;
    }
    std::error_code error;
    std::wstring full = std::filesystem::absolute(path, error).lexically_normal().make_preferred().native();
    // A path that already has the prefix, or names a device, is left as it is.
    if (error || full.size() < kPrefixFrom || full.starts_with(L"\\\\?\\") || full.starts_with(L"\\\\.\\")) {
        return path;
    }
    if (full.starts_with(L"\\\\")) {
        return L"\\\\?\\UNC\\" + full.substr(2);
    }
    return L"\\\\?\\" + full;
#else
    return path;
#endif
}

// The path without the prefix longPath adds, as players know it.
inline std::filesystem::path plainPath(const std::filesystem::path& path) {
#ifdef _WIN32
    const std::wstring& text = path.native();
    if (text.starts_with(L"\\\\?\\UNC\\")) {
        return L"\\\\" + text.substr(8);
    }
    if (text.starts_with(L"\\\\?\\")) {
        return text.substr(4);
    }
#endif
    return path;
}

} // namespace ts2::files
