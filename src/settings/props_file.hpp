#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace ts2::settings {

namespace props {

// The game's file holds about 50 settings in 8 KB. These limits keep a broken or tampered file from
// taking much memory.
inline constexpr std::uintmax_t kMaxBytes = 1 << 20;
inline constexpr std::size_t kMaxSettings = 4096;
inline constexpr std::size_t kMaxText = 1024;
inline constexpr std::string_view kClosingTag = "</cGZPropertySetString>";

bool plainWord(std::string_view text);

} // namespace props

// The game's options as it saves them in the user folder's Config/userProps.xml: each setting's key
// and its text, such as rotateCameraSims1Mode (the Camera Rotation option) and "true".
struct UserProps {
    std::map<std::string, std::string> values;

    // A true or false setting, nothing when it is missing or holds something else.
    [[nodiscard]] std::optional<bool> flag(std::string_view key) const;
};

// Reads the settings from the file's text. Only single-value settings are kept (not lists such as
// the visited neighborhoods), and a broken file gives what was read before the break.
UserProps parseUserProps(std::string_view xml);

// Reads a file of settings laid out as userProps.xml is, such as the install's globalProps.xml.
// Empty when there is none or it can't be read.
UserProps readPropsFile(const std::filesystem::path& file);

// Reads the user folder's Config/userProps.xml. Empty when there is none or it can't be read.
UserProps readUserProps(const std::filesystem::path& userFolder);

// Sets a setting in userProps.xml's text: its value when the setting is there, otherwise a new
// element before the file's closing tag. False when the text has no closing tag, or the key or
// value holds anything but letters and digits.
bool setUserProp(std::string& xml, std::string_view key, std::string_view value, bool isBool);

// The same for a text setting, such as SoundOutputMode: letters, digits and dots, written as the game
// writes its text settings (an AnyString element).
bool setUserString(std::string& xml, std::string_view key, std::string_view value);

// Saves settings to the user folder's Config/userProps.xml, keeping the rest of the file as it is.
// The new file replaces the old one only once it is fully written. False when it can't be saved.
bool saveUserProps(const std::filesystem::path& userFolder, const std::map<std::string, std::pair<std::string, bool>>& settings);

// Saves one text setting the same way.
bool saveUserString(const std::filesystem::path& userFolder, std::string_view key, std::string_view value);

bool savePropsFile(const std::filesystem::path& userFolder, const std::string& name, const std::function<bool(std::string&)>& edit);

// NeoTS2's own settings, which the game has none of: Config/neots2Props.xml in the user folder, kept
// the way userProps.xml is. Separate so the game's file holds only what the game knows.
UserProps readNeoProps(const std::filesystem::path& userFolder);
bool saveNeoProps(const std::filesystem::path& userFolder, const std::map<std::string, std::pair<std::string, bool>>& settings);
bool saveNeoString(const std::filesystem::path& userFolder, std::string_view key, std::string_view value);

} // namespace ts2::settings
