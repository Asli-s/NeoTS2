#include "sim/cheat_history.hpp"

#include "sim/cheats.hpp"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <utility>

namespace ts2::sim {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kFirstLine = "# Lines typed in the cheat window, kept by NeoTS2";
constexpr std::uintmax_t kMaxFileBytes = 2 * 1024 * 1024;
constexpr std::uint32_t kMostLines = 1000;
constexpr std::size_t kLongestName = 64;

// Windows opens a device for these names, whatever follows the first dot.
bool isDeviceName(std::string_view name) {
    std::string_view base = name.substr(0, name.find('.'));
    base = base.substr(0, base.find_last_not_of(' ') + 1);
    const std::string_view start = base.substr(0, 3);
    if (base.size() == 4 && base[3] >= '0' && base[3] <= '9') {
        return sameNoCase(start, "com") || sameNoCase(start, "lpt");
    }
    return sameNoCase(base, "con") || sameNoCase(base, "prn") || sameNoCase(base, "aux") || sameNoCase(base, "nul");
}

bool isNameLetter(char c) {
    return isLetterOrDigit(c) || c == ' ' || c == '.' || c == '_' || c == '-';
}

} // namespace

CheatResult runHistory(const CheatScript& script, const CheatWords& words, const CheatNames& names) {
    static constexpr std::string_view kSwitches[] = {"-file", "-max", "-dos", "-unix"};
    const bool known = std::all_of(words.all.begin() + 1, words.all.end(), [](std::string_view word) {
        return !isSwitch(word) || std::ranges::any_of(kSwitches, [&](std::string_view s) { return sameNoCase(s, word); });
    });
    const auto file = switchWords(words, "-file"), most = switchWords(words, "-max");
    if (!known || words.arguments != 0 || (file && file->size() != 1) || (most && most->size() != 1)) {
        return {};
    }
    CheatResult result;
    HistoryRequest request;
    if (most) {
        const auto number = cheatWholeNumber(most->front(), names);
        if (!number) {
            return {};
        }
        // The original takes a number below 0 for a huge one.
        request.most = std::clamp(static_cast<std::uint32_t>(*number), 1u, kMostLines);
    }
    if (file) {
        if (!script.isTyped()) {
            result.output.emplace_back("history -file works only when it is typed.");
            return result;
        }
        request.file = std::string(file->front());
    }
    result.ok = true;
    if (request.most || request.file) {
        result.history = std::move(request);
    }
    return result;
}

std::optional<fs::path> historyFile(const fs::path& folder, std::string_view name) {
    if (folder.empty() || name.empty() || name.size() > kLongestName || !std::ranges::all_of(name, isNameLetter) || !isLetterOrDigit(name.front()) ||
        isDeviceName(name)) {
        return std::nullopt;
    }
    std::string full(name);
    if (full.size() <= 4 || !sameNoCase(std::string_view(full).substr(full.size() - 4), ".txt")) {
        full += ".txt";
    }
    return folder / full;
}

std::optional<std::vector<std::string>> readHistory(const fs::path& file) {
    std::error_code error;
    const auto status = fs::status(file, error);
    if (status.type() == fs::file_type::not_found) {
        return std::vector<std::string>{};
    }
    if (error || !fs::is_regular_file(status)) {
        return std::nullopt;
    }
    if (const auto size = fs::file_size(file, error); error || size > kMaxFileBytes) {
        return std::nullopt;
    }
    std::ifstream in(file);
    std::string line;
    const auto next = [&] {
        const bool read = static_cast<bool>(std::getline(in, line));
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        return read;
    };
    if (!next() || line != kFirstLine) {
        return std::nullopt;
    }
    std::vector<std::string> lines;
    while (next()) {
        lines.push_back(line);
    }
    return lines;
}

bool writeHistory(const fs::path& file, std::span<const std::string> lines) {
    if (!readHistory(file)) {
        return false;
    }
    std::error_code error;
    fs::create_directories(file.parent_path(), error);
    fs::path written = file;
    written += ".neots2-new";
    bool saved = false;
    {
        std::ofstream out(written, std::ios::trunc);
        out << kFirstLine << '\n';
        for (const auto& line : lines) {
            out << line << '\n';
        }
        saved = static_cast<bool>(out.flush());
    }
    if (saved) {
        fs::rename(written, file, error);
        saved = !error;
    }
    if (!saved) {
        fs::remove(written, error);
    }
    return saved;
}

} // namespace ts2::sim
