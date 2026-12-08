#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

namespace ts2::paths {

// The game's languages by the number its string tables give them (1 is US English, 5 is Italian).

// The game's English name for a language, which is also its folder under TSData/Res/Locale. Empty
// for a number the game has no name for.
std::string_view languageName(std::uint8_t language);
// The language with that name, or 0 when there is none.
std::uint8_t languageNamed(std::string_view name);

// The language a value of the game's "Language" record stands for (1 to 24, its installers'
// numbers), or 0 when it stands for none.
std::uint8_t languageFromRecord(std::uint32_t value);

// The languages an install is translated into: those with a folder under any product's
// TSData/Res/Locale, by number. The game's Ultimate Collection has such a folder for exactly the
// languages its text tables hold translations of.
std::vector<std::uint8_t> installLanguages(const std::filesystem::path& root);
// The languages a save folder has fan translations for: packages anywhere in its Downloads named
// "Translation - <language>.package" by the game's name for the language, ignoring case, by number.
// US English is the source and isn't one of them.
std::vector<std::uint8_t> translationLanguages(const std::filesystem::path& saveFolder);

// The value of the game's language record: DWORD "Language" in the "1.0" key under the key the
// newest pack's App Paths entry names as its "Game Registry". Empty off Windows or when there is
// none.
std::optional<std::uint32_t> recordedLanguage();

} // namespace ts2::paths
