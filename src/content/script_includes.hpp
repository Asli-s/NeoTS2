#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::content {

// The game ignores its letter case.
struct ScriptCommand {
    std::string name;
    [[nodiscard]] bool operator==(std::string_view other) const;
};

// Only the last part of `pattern` may hold wildcards. Empty when the path leaves the script's folder.
[[nodiscard]] std::vector<std::filesystem::path> wildIncludes(const std::filesystem::path& script, std::string_view pattern, bool subfolders);

// With the text of the included files in place of the include lines.
[[nodiscard]] std::string readScript(const std::filesystem::path& path);

} // namespace ts2::content
