#include "launcher/game_start.hpp"

#include "paths/names.hpp"

#include <SDL3/SDL.h>

#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace ts2::launcher {

namespace {

// A path exactly as UTF-8, for the game's command line. Nullopt for a name with no UTF-8 form,
// which the game couldn't be given.
std::optional<std::string> exactUtf8(const std::filesystem::path& path) {
    try {
        const std::u8string text = path.u8string();
        return std::string(text.begin(), text.end());
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

// neots2 beside the launcher, or nothing with the reason in `error`.
std::optional<std::filesystem::path> findGame(std::string& error) {
    const char* base = SDL_GetBasePath();
    const auto baseFolder = base ? paths::pathFromUtf8(base) : std::nullopt;
    if (!baseFolder) {
        error = base ? "The launcher's own folder has a name the game can't be started from." : SDL_GetError();
        return std::nullopt;
    }
#ifdef _WIN32
    const std::filesystem::path game = *baseFolder / "neots2.exe";
#else
    const std::filesystem::path game = *baseFolder / "neots2";
#endif
    std::error_code missing;
    if (!std::filesystem::is_regular_file(game, missing)) {
        error = "neots2 isn't beside the launcher (" + paths::utf8Text(game) + ").";
        return std::nullopt;
    }
    return game;
}

} // namespace

SDL_Process* reportProblem(const std::string& wrote, const std::string& contact, const std::vector<std::filesystem::path>& attachments,
                           std::string& error) {
    const auto game = findGame(error);
    if (!game) {
        return nullptr;
    }
    const auto gameText = exactUtf8(*game);
    if (!gameText) {
        error = "The launcher's own folder has a name the game can't be started from.";
        return nullptr;
    }
    std::vector<std::string> files;
    for (const auto& attachment : attachments) {
        auto text = exactUtf8(attachment);
        if (!text) {
            error = "A file you added has a name the game can't be given. Rename it, or send the report without it.";
            return nullptr;
        }
        files.push_back(std::move(*text));
    }
#ifdef _WIN32
    AllowSetForegroundWindow(ASFW_ANY);  // its windows can come to the front, as the launcher can now
#endif
    std::vector<const char*> args = {gameText->c_str(), "--contact", contact.c_str()};
    for (const std::string& file : files) {
        args.insert(args.end(), {"--attach", file.c_str()});
    }
    args.insert(args.end(), {"--report-problem", wrote.c_str(), nullptr});
    SDL_Process* process = SDL_CreateProcess(args.data(), false);
    if (!process) {
        error = SDL_GetError();
    }
    return process;
}

SDL_Process* startGame(const settings::LauncherSettings& settings, bool addNeighborhoods, std::uint8_t language, std::string& error) {
    const auto game = findGame(error);
    if (!game) {
        return nullptr;
    }
    const auto gameText = exactUtf8(*game);
    const auto installText = exactUtf8(settings.install);
    const auto saveText = exactUtf8(settings.saveFolder);
    if (!gameText || !installText || !saveText) {
        error = "A folder has a name the game can't be given. Rename it, or choose another folder.";
        return nullptr;
    }
    // The same arguments the game takes when started by hand, so a launcher-made start can always
    // be repeated from a command line. The list ends at the first null.
    std::vector<const char*> args = {gameText->c_str(), installText->c_str(), "--menu", "--user", saveText->c_str()};
    if (addNeighborhoods) {
        args.push_back("--add-neighborhoods");
    }
    if (!settings.renderer.empty()) {
        args.push_back("--renderer");
        args.push_back(settings.renderer.c_str());
    }
    const std::pair<bool, const char*> options[] = {
        {settings.smoothFollow, "--smooth-follow"},
        {settings.smoothLotSkirts, "--smooth-lot-skirts"},
        {settings.softSkinLight, "--soft-skin-light"},
        {settings.snowShimmer, "--snow-shimmer"},
        {settings.smoothSims, "--smooth-sims"},
        {settings.colourWheel, "--color-wheel"},
        {settings.neighborhoodSun, "--neighborhood-sun"},
        {settings.lightingImprovements, "--lights-by-type"},
        {settings.lightingImprovements, "--realistic-nights"},
        {settings.gamepad, "--gamepad"},
    };
    for (const auto& [on, option] : options) {
        if (on) {
            args.push_back(option);
        }
    }
    // Without one, the game takes its own language.
    const std::string languageText = std::to_string(language);
    if (language != 0) {
        args.push_back("--language");
        args.push_back(languageText.c_str());
    }
    args.push_back(nullptr);
    SDL_Process* process = SDL_CreateProcess(args.data(), false);
    if (!process) {
        error = SDL_GetError();
    }
    return process;
}

} // namespace ts2::launcher
