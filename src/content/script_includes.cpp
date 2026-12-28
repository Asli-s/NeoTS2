#include "content/script_includes.hpp"

#include "diag/log.hpp"
#include "paths/any_case.hpp"
#include "paths/names.hpp"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <set>
#include <span>
#include <system_error>

namespace ts2::content {

namespace fs = std::filesystem;

namespace {

// Limits for scripts changed by mods. The game's own take a few files of 50 KB.
constexpr int kMostDepth = 16;
constexpr std::size_t kMostFiles = 10000;
constexpr std::size_t kMostBytes = 32u << 20;

char lower(char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

std::string lowered(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), lower);
    return text;
}

// "*.*" matches names without a dot too, as on Windows.
bool matches(std::string_view name, std::string_view pattern) {
    if (pattern == "*.*") {
        return true;
    }
    std::size_t n = 0, p = 0, star = std::string_view::npos, resume = 0;
    while (n < name.size()) {
        if (p < pattern.size() && pattern[p] == '*') {
            star = p++;
            resume = n;
        } else if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == name[n])) {
            ++p;
            ++n;
        } else if (star != std::string_view::npos) {
            p = star + 1;
            n = ++resume;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') {
        ++p;
    }
    return p == pattern.size();
}

std::vector<fs::path> sortedEntries(const fs::path& folder) {
    std::vector<fs::path> entries;
    std::error_code error;
    for (fs::directory_iterator it(folder, fs::directory_options::skip_permission_denied, error), end;
         !error && it != end && entries.size() < kMostFiles; it.increment(error)) {
        entries.push_back(it->path());
    }
    std::sort(entries.begin(), entries.end(),
              [](const fs::path& a, const fs::path& b) { return paths::foldedName(a.filename()) < paths::foldedName(b.filename()); });
    return entries;
}

void gather(const fs::path& folder, const std::string& pattern, bool subfolders, int depth, std::vector<fs::path>& found) {
    const auto entries = sortedEntries(folder);
    std::error_code error;
    for (const auto& entry : entries) {
        if (found.size() < kMostFiles && fs::is_regular_file(entry, error) && matches(paths::foldedName(entry.filename()), pattern)) {
            found.push_back(entry);
        }
    }
    if (subfolders && depth < kMostDepth) {
        for (const auto& entry : entries) {
            if (fs::is_directory(entry, error) && !fs::is_symlink(entry, error)) {
                gather(entry, pattern, true, depth + 1, found);
            }
        }
    }
}

// None for a path that leaves the folder. The game refuses any part that starts with a dot.
std::optional<std::vector<std::string>> partsOf(std::string_view text) {
    std::vector<std::string> parts(1);
    for (const char c : text) {
        if (c == '\\' || c == '/') {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    for (const std::string& part : parts) {
        if (part.empty() || part.front() == '.' || part.find(':') != std::string::npos) {
            return std::nullopt;
        }
    }
    return parts;
}

std::optional<fs::path> entryNamed(const fs::path& folder, const std::string& name) {
    const auto exact = paths::pathFromUtf8(name);
    std::error_code error;
    if (exact && fs::exists(folder / *exact, error)) {
        return folder / *exact;
    }
    const std::string wanted = exact ? paths::foldedName(*exact) : std::string();
    for (fs::directory_iterator it(folder, error), end; !wanted.empty() && !error && it != end; it.increment(error)) {
        if (paths::foldedName(it->path().filename()) == wanted) {
            return it->path();
        }
    }
    return std::nullopt;
}

std::optional<fs::path> resolved(const fs::path& script, std::span<const std::string> parts) {
    std::optional<fs::path> path = script.parent_path();
    for (const std::string& part : parts) {
        path = entryNamed(*path, part);
        if (!path) {
            return std::nullopt;
        }
    }
    return path;
}

std::vector<std::string> wordsOf(std::string_view line) {
    std::vector<std::string> words;
    constexpr std::string_view kSpace = " \t\r";
    for (std::size_t at = line.find_first_not_of(kSpace); at != std::string_view::npos; at = line.find_first_not_of(kSpace, at)) {
        const bool quoted = line[at] == '"';
        const std::size_t from = quoted ? at + 1 : at;
        const std::size_t to = std::min(quoted ? line.find('"', from) : line.find_first_of(kSpace, from), line.size());
        words.emplace_back(line.substr(from, to - from));
        at = std::min(quoted ? to + 1 : to, line.size());
    }
    return words;
}

struct Expander {
    std::string out;
    std::set<std::string> reading;
    std::size_t files = 0;

    void file(const fs::path& path, int depth) {
        std::error_code error;
        const std::string name = paths::foldedName(path.lexically_normal());
        if (depth > kMostDepth || !fs::is_regular_file(path, error) || reading.contains(name)) {
            return;
        }
        if (++files > kMostFiles || out.size() + fs::file_size(path, error) > kMostBytes || error) {
            diag::warnOnce("build scripts: the scripts are too long, the rest is left out");
            return;
        }
        reading.insert(name);
        std::ifstream in(path, std::ios::binary);
        for (std::string text; std::getline(in, text);) {
            line(text, path, depth);
        }
        reading.erase(name);
    }

    void line(const std::string& text, const fs::path& path, int depth) {
        const auto words = wordsOf(std::string_view(text).substr(0, text.find('#')));
        const std::string command = words.size() < 2 ? std::string() : lowered(words[0]);
        if (command == "wildinclude") {
            for (const auto& found : wildIncludes(path, words[1], words.size() > 2 && lowered(words[2]) == "subfolders")) {
                file(found, depth + 1);
            }
        } else if (command == "include" || command == "sinclude") {
            const auto parts = partsOf(words[1]);
            if (const auto found = parts ? resolved(path, *parts) : std::nullopt) {
                file(*found, depth + 1);
            }
        } else {
            out += text;
            out += '\n';
        }
    }
};

} // namespace

bool ScriptCommand::operator==(std::string_view other) const {
    return std::equal(name.begin(), name.end(), other.begin(), other.end(), [](char a, char b) { return lower(a) == lower(b); });
}

std::vector<fs::path> wildIncludes(const fs::path& script, std::string_view pattern, bool subfolders) {
    std::vector<fs::path> found;
    const auto parts = partsOf(pattern);
    const auto folder = parts ? resolved(script, std::span(*parts).first(parts->size() - 1)) : std::nullopt;
    if (folder) {
        gather(*folder, lowered(parts->back()), subfolders, 0, found);
    }
    return found;
}

std::string readScript(const fs::path& path) {
    Expander expander;
    expander.file(paths::anyCase(path), 0);
    return std::move(expander.out);
}

} // namespace ts2::content
