#pragma once

#include "settings/launcher_settings.hpp"

#include <cstdint>
#include <string>

struct SDL_Process;

namespace ts2::launcher {

// Starts NeoTS2 (neots2 beside the launcher) with the chosen settings, first adding the install's
// neighborhoods with `addNeighborhoods`. Null when it couldn't start, with the reason in `error`.
// `language` is the string tables' number for the language to show text in, or 0 for the game's own.
SDL_Process* startGame(const settings::LauncherSettings& settings, bool addNeighborhoods, std::uint8_t language, std::string& error);

// Has neots2 send what the player wrote about a problem, with the log of its last run and how they can
// be reached, if they said. It shows how that went itself. False when it couldn't start, with the
// reason in `error`.
bool reportProblem(const std::string& wrote, const std::string& contact, std::string& error);

} // namespace ts2::launcher
