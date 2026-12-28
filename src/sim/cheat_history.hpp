#pragma once

#include "sim/cheat_script.hpp"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::sim {

struct HistoryRequest {
    std::optional<std::size_t> most;
    std::optional<std::string> file;
};

// What -dos and -unix do is not known yet.
CheatResult runHistory(const CheatScript& script, const CheatWords& words, const CheatNames& names);

// Not in the original game: only a plain name is taken, so a pasted cheat can't write elsewhere.
std::optional<std::filesystem::path> historyFile(const std::filesystem::path& folder, std::string_view name);

// None for a file this history didn't write.
std::optional<std::vector<std::string>> readHistory(const std::filesystem::path& file);

bool writeHistory(const std::filesystem::path& file, std::span<const std::string> lines);

} // namespace ts2::sim
