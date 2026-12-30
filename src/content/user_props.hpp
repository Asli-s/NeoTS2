#pragma once

#include "settings/props_file.hpp"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ts2::content {

using settings::parseUserProps;
using settings::readNeoProps;
using settings::readPropsFile;
using settings::readUserProps;
using settings::saveNeoProps;
using settings::saveUserProps;
using settings::saveUserString;
using settings::setUserProp;
using settings::setUserString;
using settings::UserProps;

// The install's globalProps.xml settings that shape pagoda roofs. A setting the file doesn't hold
// keeps the game's own fallback, which differs between the roof's layout and its heights.
struct PagodaTuning {
    float slopeControlY = 1;  // pagodaSlopeControlY, which bends the heights' curve (1 starts it flat)
    std::optional<float> eaveX, eaveY;  // pagodaEaveX and pagodaEaveY
    std::optional<float> diagonalEaveX, diagonalEaveY;
    // Where the heights' curve is pinned (a hip's by X, a gable's and a shed's by Y): 3 without the
    // file's value.
    [[nodiscard]] float curveEaveX() const { return eaveX.value_or(3.0f); }
    [[nodiscard]] float curveEaveY() const { return eaveY.value_or(3.0f); }
    // How far a straight pagoda's grid reaches past its walls, in tiles: 1.5 without the file's value.
    [[nodiscard]] float overhangX() const { return eaveX.value_or(1.5f); }
    [[nodiscard]] float overhangY() const { return eaveY.value_or(1.5f); }
    // How far a diagonal pagoda's grid reaches past its walls, in tiles: 1.5 without the file's value.
    [[nodiscard]] float diagonalOverhangX() const { return diagonalEaveX.value_or(1.5f); }
    [[nodiscard]] float diagonalOverhangY() const { return diagonalEaveY.value_or(1.5f); }
};

// The pagoda settings among a globalProps.xml's. Values that aren't numbers, or are past 64, are
// left at the fallback, as no roof reaches that far.
PagodaTuning pagodaTuning(const UserProps& props);

// How loud TVs play their movies, from 0 to 1: tvVolume in the newest globalProps.xml, 1 without it.
float tvVolume(const std::filesystem::path& install);

// One settings group of the game's options panels. The group window's caption names it as
// "<kind>:<setting>:<bool or int>:<value of button 1>:<value of button 2>...", such as
// "radio:edgeScrolling:bool:0:1". The buttons inside the group have ids 1, 2 and so on.
struct OptionControl {
    // A radio setting is saved under its own name. A radiooption one picks a setting of a Graphics
    // Rules option and is saved as "option" + its name, holding the setting's number.
    enum class Kind { Radio, RadioOption, Slider };
    Kind kind = Kind::Radio;
    std::string key;
    bool isBool = false;
    std::vector<std::string> values;  // button n's value is values[n - 1]

    [[nodiscard]] std::string savedKey() const;
    // The value as userProps.xml keeps it: "true" or "false" for a radio true or false setting,
    // the number for the rest.
    [[nodiscard]] std::string savedValue(std::size_t button) const;
    // The button (from 1) whose value a saved text holds, nothing when none does.
    [[nodiscard]] std::optional<std::size_t> buttonFor(std::string_view saved) const;
};

// Reads a group's caption. Nothing for other captions, or ones with a setting name or value that
// isn't letters and digits.
std::optional<OptionControl> parseOptionCaption(std::string_view caption);

// The names in a list setting of userProps.xml's text (an AnyStringSet), such as visitedNeighborhoods,
// the neighborhoods whose story album has opened. Empty when the file has no such list.
std::vector<std::string> stringSet(std::string_view xml, std::string_view key);
// Adds a name to such a list, making the list before the file's closing tag when there is none, as
// the game writes it. False when the text has no closing tag, or the key or name holds anything but
// letters, digits and underscores.
bool addToStringSet(std::string& xml, std::string_view key, std::string_view name);
void removeFromStringSet(std::string& xml, std::string_view key, std::string_view name);
// The same for the user folder's Config/userProps.xml.
std::vector<std::string> readUserStringSet(const std::filesystem::path& userFolder, std::string_view key);
bool saveToUserStringSet(const std::filesystem::path& userFolder, std::string_view key, std::string_view name);
// Takes neighborhood packages, by name without their ending, out of every list of visited neighborhoods:
// the one for the story album and those for each pack's offer to add a place. False when it can't be saved.
bool forgetVisitedNeighborhoods(const std::filesystem::path& userFolder, const std::vector<std::string>& names);

// The settings Graphics Rules.sgr's option `option` gives for its setting number `setting`: each
// property its "setting" block sets (such as lotSkirtSizeIncrease from setting 0 of
// LotSkirtSizeIncrease) and the value as written. A setting named by a variable ($On) takes the
// number a "seti" line gives it. Empty when the option or setting isn't there.
std::map<std::string, std::string> graphicsOptionProps(std::string_view rules, std::string_view option, int setting);

// The newest Graphics Rules.sgr of an install's products, empty when there is none or it can't be read.
std::string readGraphicsRules(const std::filesystem::path& install);

// What a Graphics Rules option sets as the game starts: its saved setting (userProps.xml's
// "option" + name) looked up in the rules. Nothing when no setting is saved, as the game then
// takes the setting its hardware level picks.
std::optional<std::string> savedOptionProp(const UserProps& saved, std::string_view rules, std::string_view option, std::string_view prop);

} // namespace ts2::content
