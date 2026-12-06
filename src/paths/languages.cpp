#include "paths/languages.hpp"

#include "paths/names.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <system_error>

namespace ts2::paths {

namespace {

namespace fs = std::filesystem;

// The game's names, by language - 1, spelled as the game spells them.
constexpr std::array<std::string_view, 44> kNames{
    "English",   "UK English", "French",     "German",     "Italian",   "Spanish",   "Dutch",
    "Danish",    "Swedish",    "Norwegian",  "Finnish",    "Hebrew",    "Russian",   "Portuguese",
    "Japanese",  "Polish",     "Simplified Chinese",       "Traditional Chinese",    "Thai",
    "Korean",    "Hindi",      "Arabic",     "Bulgarian",  "Cyrillic",  "Ukranian",  "Czech",
    "Greek",     "Hungarian",  "Icelandic",  "Romanian",   "Latin",     "Slovak",    "Albanian",
    "Turkish",   "Brazilian Portuguese",     "Swiss French",            "Canadian French",
    "Belgian French",          "Swiss German",            "Swiss Italian",           "Belgian Dutch",
    "Mexican Spanish",         "Tagalog",    "Vietnamese"};

// The game's installers number languages their own way. Record values 1 to 24 stand for these, by
// value - 1. Values 12 and 13 stand for none.
constexpr std::array<std::uint8_t, 24> kRecordLanguages{1,  3,  4,  5,  6, 9,  11, 7,  8,  35, 26, 0,
                                                        0,  15, 20, 13, 17, 18, 2, 16, 19, 10, 14, 28};

// A complete install has a few thousand folders a few levels deep. The limits stop the walk early
// when the player picks a whole drive or a folder that only links back to itself.
constexpr int kMaxEntries = 200000;
constexpr int kMaxDepth = 10;

} // namespace

std::string_view languageName(std::uint8_t language) {
    return language >= 1 && language <= kNames.size() ? kNames[language - 1u] : std::string_view{};
}

std::uint8_t languageNamed(std::string_view name) {
    const auto found = std::find(kNames.begin(), kNames.end(), name);
    return found == kNames.end() ? std::uint8_t{0} : static_cast<std::uint8_t>(found - kNames.begin() + 1);
}

std::uint8_t languageFromRecord(std::uint32_t value) {
    return value >= 1 && value <= kRecordLanguages.size() ? kRecordLanguages[value - 1] : std::uint8_t{0};
}

std::vector<std::uint8_t> installLanguages(const fs::path& root) {
    std::vector<std::uint8_t> out;
    std::error_code error;
    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, error);
    int entries = 0;
    for (; !error && it != fs::recursive_directory_iterator() && ++entries <= kMaxEntries; it.increment(error)) {
        const fs::directory_entry& entry = *it;
        std::error_code typeError;
        if (!entry.is_directory(typeError)) {
            continue;
        }
        if (entry.is_symlink(typeError) || it.depth() >= kMaxDepth) {
            it.disable_recursion_pending();
            continue;
        }
        const fs::path& path = entry.path();
        const fs::path locale = path.parent_path();
        if (foldedName(locale.filename()) != "locale" || foldedName(locale.parent_path().filename()) != "res" ||
            foldedName(locale.parent_path().parent_path().filename()) != "tsdata") {
            continue;
        }
        it.disable_recursion_pending();
        const std::string folder = foldedName(path.filename());
        for (std::size_t i = 0; i < kNames.size(); ++i) {
            if (foldedName(fs::path(std::string(kNames[i]))) == folder) {
                const auto language = static_cast<std::uint8_t>(i + 1);
                if (std::find(out.begin(), out.end(), language) == out.end()) {
                    out.push_back(language);
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::uint8_t> translationLanguages(const fs::path& saveFolder) {
    std::vector<std::uint8_t> out;
    std::error_code error;
    fs::recursive_directory_iterator it(saveFolder / "Downloads", fs::directory_options::skip_permission_denied, error);
    int entries = 0;
    for (; !error && it != fs::recursive_directory_iterator() && ++entries <= kMaxEntries; it.increment(error)) {
        const fs::directory_entry& entry = *it;
        std::error_code typeError;
        if (entry.is_symlink(typeError) || it.depth() >= kMaxDepth) {
            it.disable_recursion_pending();
            continue;
        }
        const std::string name = foldedName(entry.path().filename());
        constexpr std::string_view kStart = "translation - ", kEnd = ".package";
        if (!entry.is_regular_file(typeError) || name.size() <= kStart.size() + kEnd.size() || !name.starts_with(kStart) ||
            !name.ends_with(kEnd)) {
            continue;
        }
        const std::string language = name.substr(kStart.size(), name.size() - kStart.size() - kEnd.size());
        for (std::size_t i = 1; i < kNames.size(); ++i) {
            if (foldedName(fs::path(std::string(kNames[i]))) == language) {
                const auto number = static_cast<std::uint8_t>(i + 1);
                if (std::find(out.begin(), out.end(), number) == out.end()) {
                    out.push_back(number);
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

#ifndef _WIN32
std::optional<std::uint32_t> recordedLanguage() {
    return std::nullopt;
}
#endif

} // namespace ts2::paths
