#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ts2::settings {

// What the launcher remembers between starts. Every path is absolute.
struct LauncherSettings {
    std::filesystem::path install;     // the chosen install, empty for the first one found
    std::filesystem::path saveFolder;  // the chosen save folder, empty for the install's first
    std::vector<std::filesystem::path> addedInstalls;     // installs the player picked by hand
    std::vector<std::filesystem::path> addedSaveFolders;  // save folders the player picked by hand
    bool backupReminderSeen = false;  // the player was reminded to back up their saves and went on
    // What draws the game: "sdlgpu" (Direct3D 12 or Vulkan), "gl2" (OpenGL 2.1), or empty for the game's own choice.
    std::string renderer;
    // The camera glides after a followed Sim instead of moving in the game's steps. Not in the
    // original game, so off unless the player turns it on.
    bool smoothFollow = false;
    // Lots joined to the ground around them without the game's seams: the skirt follows the lot's
    // edge between its tile corners, and the lot's paints reach its far edges. Not in the original
    // game, so off unless the player turns it on.
    bool smoothLotSkirts = false;
    // Sims' skin lit softly: light reaches a little past where the skin turns from it, warmed as
    // light through skin is. Not in the original game, so off unless the player turns it on.
    bool softSkinLight = false;
    // Tiny glints in the snow that twinkle as the camera moves. Not in the original game, so off unless
    // the player turns it on.
    bool snowShimmer = false;
    // Sims' bodies and faces built smoother, each triangle split in four. Not in the original game,
    // so off unless the player turns it on.
    bool smoothSims = false;
    // The Design tool's brush, which opens Create a Recolor. Not in the original game, so off unless
    // the player turns it on.
    bool colourWheel = false;
    // Every lot's shadows fall the same way in a neighborhood. The original game lights each lot by
    // its own front, so this is off by default.
    bool neighborhoodSun = false;
    // The launcher's "Lighting improvements": a spot lamp lights the floor and walls only inside its
    // beam, night light is a dim grey moonlight, and rooms with no lamp on are dark. The original game
    // does none of this, so it is off by default.
    bool lightingImprovements = false;
    bool gamepad = false;  // game controllers work
    // The language the game's text is shown in, by the game's English name for it ("Italian"), or
    // empty for the language the game itself would use.
    std::string language;

    bool operator==(const LauncherSettings&) const = default;
};

// Reads the settings file's text: a version line, then one "key=value" line each, values in UTF-8.
// Unknown keys and unusable values are skipped. Nullopt when the text isn't a settings file this
// version can read.
std::optional<LauncherSettings> parseLauncherSettings(std::string_view text);

std::string formatLauncherSettings(const LauncherSettings& settings);

struct LoadedSettings {
    LauncherSettings settings;
    std::string problem;  // why the file was set aside, for the player. Empty when it was read or missing.
};

// Reads the settings file. A missing file gives the defaults. A file that can't be read gives the
// defaults with a problem, and the next save replaces it.
LoadedSettings loadLauncherSettings(const std::filesystem::path& file);

// Writes the settings file in one step: a temporary file beside it is written, then put in its
// place, so a stop part way never leaves half a file. False when it couldn't be written.
bool saveLauncherSettings(const std::filesystem::path& file, const LauncherSettings& settings);

} // namespace ts2::settings
